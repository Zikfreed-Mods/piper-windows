# piper-windows

Builds a standalone `piper.exe` for Windows (x64, no Python) from
[OHF-Voice/piper1-gpl](https://github.com/OHF-Voice/piper1-gpl) with GitHub Actions.

- `cli/`: the command line, a drop-in replacement for the `piper.exe` of
  [rhasspy/piper](https://github.com/rhasspy/piper) 2023.11.14-2. It replaces
  `libpiper/src/main` at build time; libpiper itself is not modified.
- `package.ps1`: gathers the program, its DLLs, `espeak-ng-data` and the licenses.
- `.github/workflows/build.yml`: the recipe. The zip is the artifact of each run.

```
piper.exe --model voice.onnx --output_file out.wav < text.txt
```

Text is UTF-8. With `--json-input`, the program stays open and reads one request
per line: `{"text": "...", "output_file": "out.wav"}`. It prints the path of the
WAV file once it is complete. Japanese voices also need `--openjtalk_dict`.

License: GPL-3.0-or-later, like Piper.
