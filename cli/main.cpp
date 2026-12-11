// Ligne de commande autonome pour libpiper (OHF-Voice/piper1-gpl), Windows seulement.
//
// Remplace le piper.exe de rhasspy/piper 2023.11.14-2 : texte UTF-8 sur l'entrée
// standard, fichier WAV PCM 16 bits, chemin du WAV écrit sur la sortie standard,
// journal sur la sortie d'erreur.
//
// Différences avec libpiper/src/main/main.cpp : réglages lus dans le .onnx.json de
// la voix, PCM 16 bits au lieu de 32 bits flottants, silence entre les phrases,
// facteur temps réel dans le journal, et chemins accentués (le manifeste à côté de
// ce fichier met le programme en UTF-8).
//
// Licence : GPL-3.0 ou plus récente, comme libpiper.

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <io.h>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "json.hpp"
#include "piper.h"

namespace fs = std::filesystem;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace {

struct Args {
  std::string model;
  std::string config;
  std::string outputFile;
  std::string outputDir = ".";
  std::string espeakData;
  std::string dataDir;
  std::string openjtalkDict;
  std::optional<int> speaker;
  std::optional<float> lengthScale;
  std::optional<float> noiseScale;
  std::optional<float> noiseW;
  float sentenceSilence = 0.2F;
  bool jsonInput = false;
  bool quiet = false;
};

void usage() {
  std::cerr
      << "usage: piper.exe --model VOICE.onnx [options] < text.txt\n\n"
         "  -m, --model FILE          voice (.onnx)\n"
         "  -c, --config FILE         voice settings (default: model + .json)\n"
         "  -f, --output_file FILE    WAV file to write ('-' for stdout)\n"
         "  -d, --output_dir DIR      one WAV file per line of text in DIR\n"
         "  -s, --speaker NUM         speaker id (default: 0)\n"
         "      --length_scale NUM    speed, bigger is slower\n"
         "      --noise_scale NUM     generator noise\n"
         "      --noise_w NUM         phoneme width noise\n"
         "      --sentence_silence S  silence after each sentence "
         "(default: 0.2)\n"
         "      --espeak_data DIR     espeak-ng-data folder (default: next to "
         "piper.exe)\n"
         "      --openjtalk_dict DIR  OpenJTalk dictionary (Japanese voices)\n"
         "      --data_dir DIR        base folder for Chinese/Japanese data\n"
         "      --json-input          one JSON object per line: text, "
         "output_file, speaker_id,\n"
         "                            noise_scale, noise_w, length_scale\n"
         "  -q, --quiet               no log\n"
         "      --version             print the Piper version\n";
}

Args parseArgs(int argc, char *argv[]) {
  Args args;
  for (int i = 1; i < argc; i++) {
    std::string name = argv[i];
    if (name.rfind("--", 0) == 0) {
      std::replace(name.begin(), name.end(), '-', '_');
      name.replace(0, 2, "--");
    }
    const auto value = [&]() -> std::string {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing argument for " + name);
      }
      return argv[++i];
    };

    if (name == "-h" || name == "--help") {
      usage();
      std::exit(EXIT_SUCCESS);
    } else if (name == "--version") {
      std::cout << piper_version() << '\n';
      std::exit(EXIT_SUCCESS);
    } else if (name == "-m" || name == "--model") {
      args.model = value();
    } else if (name == "-c" || name == "--config") {
      args.config = value();
    } else if (name == "-f" || name == "--output_file") {
      args.outputFile = value();
    } else if (name == "-d" || name == "--output_dir") {
      args.outputDir = value();
    } else if (name == "-s" || name == "--speaker") {
      args.speaker = std::stoi(value());
    } else if (name == "--length_scale") {
      args.lengthScale = std::stof(value());
    } else if (name == "--noise_scale") {
      args.noiseScale = std::stof(value());
    } else if (name == "--noise_w") {
      args.noiseW = std::stof(value());
    } else if (name == "--sentence_silence") {
      args.sentenceSilence = std::max(0.0F, std::stof(value()));
    } else if (name == "--espeak_data") {
      args.espeakData = value();
    } else if (name == "--openjtalk_dict") {
      args.openjtalkDict = value();
    } else if (name == "--data_dir") {
      args.dataDir = value();
    } else if (name == "--json_input") {
      args.jsonInput = true;
    } else if (name == "-q" || name == "--quiet") {
      args.quiet = true;
    } else {
      throw std::runtime_error("Unknown option: " + name);
    }
  }

  if (args.model.empty()) {
    throw std::runtime_error("--model is required");
  }
  if (args.config.empty()) {
    args.config = args.model + ".json";
  }
  return args;
}

fs::path exeFolder() {
  std::vector<wchar_t> buffer(32768);
  GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  return fs::path(buffer.data()).parent_path();
}

void requireFile(const std::string &what, const std::string &path) {
  if (!fs::exists(fs::u8path(path))) {
    throw std::runtime_error(what + " not found: " + path);
  }
}

struct Audio {
  std::vector<std::int16_t> samples;
  int sampleRate = 0;
};

Audio synthesize(piper_synthesizer *synth, const std::string &text,
                 const piper_synthesize_options &options, int sampleRate,
                 float sentenceSilence) {
  if (piper_synthesize_start(synth, text.c_str(), &options) != PIPER_OK) {
    throw std::runtime_error("Could not turn the text into phonemes");
  }

  Audio audio;
  audio.sampleRate = sampleRate;
  std::vector<float> all;
  int status = PIPER_OK;
  do {
    piper_audio_chunk chunk{};
    status = piper_synthesize_next(synth, &chunk);
    if (status != PIPER_OK && status != PIPER_DONE) {
      throw std::runtime_error("Could not synthesize the audio");
    }
    if (chunk.num_samples == 0) {
      continue;
    }
    if (chunk.sample_rate > 0) {
      audio.sampleRate = chunk.sample_rate;
    }

    // Un morceau par phrase. L'ancien piper.exe mettait chaque phrase au volume
    // maximal : pareil ici, pour garder la même force de voix.
    float peak = 0.01F;
    for (std::size_t i = 0; i < chunk.num_samples; i++) {
      peak = std::max(peak, std::abs(chunk.samples[i]));
    }
    for (std::size_t i = 0; i < chunk.num_samples; i++) {
      all.push_back(chunk.samples[i] / peak);
    }
    const auto silence = static_cast<std::size_t>(
        sentenceSilence * static_cast<float>(audio.sampleRate));
    all.insert(all.end(), silence, 0.0F);
  } while (status != PIPER_DONE);

  audio.samples.reserve(all.size());
  for (const float sample : all) {
    audio.samples.push_back(static_cast<std::int16_t>(
        std::lround(std::clamp(sample, -1.0F, 1.0F) * 32767.0F)));
  }
  return audio;
}

void writeWav(std::ostream &out, const Audio &audio) {
  const auto u32 = [&](std::uint32_t v) {
    out.write(reinterpret_cast<const char *>(&v), sizeof(v));
  };
  const auto u16 = [&](std::uint16_t v) {
    out.write(reinterpret_cast<const char *>(&v), sizeof(v));
  };
  const auto bytes =
      static_cast<std::uint32_t>(audio.samples.size() * sizeof(std::int16_t));
  const auto rate = static_cast<std::uint32_t>(audio.sampleRate);

  out.write("RIFF", 4);
  u32(36 + bytes);
  out.write("WAVEfmt ", 8);
  u32(16);
  u16(1); // PCM
  u16(1); // mono
  u32(rate);
  u32(rate * 2);
  u16(2);
  u16(16);
  out.write("data", 4);
  u32(bytes);
  out.write(reinterpret_cast<const char *>(audio.samples.data()), bytes);
  out.flush();
  if (!out) {
    throw std::runtime_error("Could not write the WAV file");
  }
}

double seconds(Clock::duration d) {
  return std::chrono::duration<double>(d).count();
}

bool readLine(std::string &line) {
  if (!std::getline(std::cin, line)) {
    return false;
  }
  if (!line.empty() && line.back() == '\r') {
    line.pop_back();
  }
  if (line.rfind("\xEF\xBB\xBF", 0) == 0) { // BOM
    line.erase(0, 3);
  }
  return true;
}

int run(int argc, char *argv[]) {
  const Args args = parseArgs(argc, argv);
  requireFile("Voice", args.model);
  requireFile("Voice settings", args.config);

  const std::string espeakData =
      args.espeakData.empty() ? (exeFolder() / "espeak-ng-data").u8string()
                              : args.espeakData;
  requireFile("espeak-ng data", espeakData + "/phontab");

  int sampleRate = 22050;
  {
    std::ifstream stream(fs::u8path(args.config));
    sampleRate = json::parse(stream)
                     .value("audio", json::object())
                     .value("sample_rate", sampleRate);
  }

  const auto optional = [](const std::string &s) {
    return s.empty() ? nullptr : s.c_str();
  };
  piper_create_options create;
  piper_init_create_options(&create);
  create.model_path = args.model.c_str();
  create.config_path = args.config.c_str();
  create.espeak_data_path = espeakData.c_str();
  create.data_dir = optional(args.dataDir);
  create.openjtalk_dict_dir = optional(args.openjtalkDict);

  const auto loadStart = Clock::now();
  piper_synthesizer *synth = piper_create_with_options(&create);
  if (synth == nullptr) {
    throw std::runtime_error("Could not load the voice (Japanese voices also "
                             "need --openjtalk_dict)");
  }
  if (!args.quiet) {
    std::cerr << "Loaded voice in " << seconds(Clock::now() - loadStart)
              << " second(s)\n";
  }

  piper_synthesize_options defaults = piper_default_synthesize_options(synth);
  defaults.speaker_id = args.speaker.value_or(defaults.speaker_id);
  defaults.length_scale = args.lengthScale.value_or(defaults.length_scale);
  defaults.noise_scale = args.noiseScale.value_or(defaults.noise_scale);
  defaults.noise_w_scale = args.noiseW.value_or(defaults.noise_w_scale);

  const auto speak = [&](const std::string &text,
                         const piper_synthesize_options &options,
                         const std::string &output) {
    const auto start = Clock::now();
    const Audio audio =
        synthesize(synth, text, options, sampleRate, args.sentenceSilence);
    const double infer = seconds(Clock::now() - start);

    if (output == "-") {
      writeWav(std::cout, audio);
    } else {
      std::ofstream file(fs::u8path(output), std::ios::binary);
      if (!file) {
        throw std::runtime_error("Could not create " + output);
      }
      writeWav(file, audio);
      file.close();
      // L'appelant attend cette ligne : le fichier est alors complet.
      std::cout << output << std::endl;
    }
    if (!args.quiet) {
      const double length = static_cast<double>(audio.samples.size()) /
                            static_cast<double>(audio.sampleRate);
      std::cerr << "Real-time factor: " << (length > 0 ? infer / length : 0)
                << " (infer=" << infer << " sec, audio=" << length
                << " sec)\n";
    }
  };

  auto automaticName = [&, count = 0]() mutable {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto stamp =
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    return (fs::absolute(fs::u8path(args.outputDir)) /
            (std::to_string(stamp) + "-" + std::to_string(count++) + ".wav"))
        .u8string();
  };

  std::string line;
  if (args.jsonInput) {
    while (readLine(line)) {
      if (line.empty()) {
        continue;
      }
      const json request = json::parse(line);
      piper_synthesize_options options = defaults;
      options.speaker_id = request.value("speaker_id", options.speaker_id);
      // Ton propre à cette phrase ; sans ces clés, les réglages du lancement
      options.noise_scale = request.value("noise_scale", options.noise_scale);
      options.noise_w_scale = request.value("noise_w", options.noise_w_scale);
      options.length_scale = request.value("length_scale", options.length_scale);
      const std::string fallback =
          args.outputFile.empty() ? automaticName() : args.outputFile;
      speak(request.at("text").get<std::string>(), options,
            request.value("output_file", fallback));
    }
  } else if (!args.outputFile.empty()) {
    // Un seul fichier : toute l'entrée forme un seul texte
    std::string text;
    while (readLine(line)) {
      text += (text.empty() ? "" : " ") + line;
    }
    if (text.empty()) {
      throw std::runtime_error("No text on standard input");
    }
    speak(text, defaults, args.outputFile);
  } else {
    while (readLine(line)) {
      if (!line.empty()) {
        speak(line, defaults, automaticName());
      }
    }
  }

  piper_free(synth);
  return EXIT_SUCCESS;
}

} // namespace

int main(int argc, char *argv[]) {
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
  try {
    return run(argc, argv);
  } catch (const std::exception &e) {
    std::cerr << "Error: " << e.what() << '\n';
    return EXIT_FAILURE;
  }
}
