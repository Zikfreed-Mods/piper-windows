# Range piper.exe, ses DLL, espeak-ng-data et les licences dans un dossier, puis
# vérifie que chaque DLL nécessaire y est, ou fait partie de Windows.
param(
    [Parameter(Mandatory)] [string]$Source,
    [Parameter(Mandatory)] [string]$Destination,
    [Parameter(Mandatory)] [string]$Version,
    [Parameter(Mandatory)] [string]$Commit
)
$ErrorActionPreference = 'Stop'
$bin = Join-Path $Source 'libpiper/install/bin'
New-Item -ItemType Directory -Force $Destination, "$Destination/licenses" | Out-Null

foreach ($file in 'piper.exe', 'piper.dll', 'onnxruntime.dll') {
    Copy-Item (Join-Path $bin $file) $Destination
}
Copy-Item (Join-Path $bin 'espeak-ng-data') $Destination -Recurse

# Bibliothèques Visual C++, pour ne rien avoir à installer
$vs = & "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe" -latest -products * -property installationPath
$crt = Get-ChildItem "$vs/VC/Redist/MSVC/*/x64/Microsoft.VC*.CRT" -Directory |
    Sort-Object { [version]$_.Parent.Parent.Name } | Select-Object -Last 1
foreach ($file in 'msvcp140.dll', 'msvcp140_1.dll', 'vcruntime140.dll', 'vcruntime140_1.dll') {
    Copy-Item (Join-Path $crt.FullName $file) $Destination
}

# Licences
Copy-Item "$Source/COPYING" "$Destination/licenses/piper-GPL-3.0.txt"
$build = "$Source/libpiper/build"
Copy-Item "$build/espeak_ng/src/espeak_ng_external/COPYING*" "$Destination/licenses" -Force
Get-ChildItem "$Destination/licenses/COPYING*" | ForEach-Object { Rename-Item $_ ("espeak-ng-" + $_.Name + ".txt") }
$jtalk = Get-ChildItem "$build/open_jtalk/src/openjtalk_external/src" -Filter 'COPYING' | Select-Object -First 1
if ($jtalk) { Copy-Item $jtalk.FullName "$Destination/licenses/open_jtalk-COPYING.txt" }
$ort = Get-ChildItem "$Source/libpiper/lib" -Directory -Filter 'onnxruntime-*' | Select-Object -First 1
Copy-Item "$($ort.FullName)/LICENSE" "$Destination/licenses/onnxruntime-LICENSE.txt"
Copy-Item "$($ort.FullName)/ThirdPartyNotices.txt" "$Destination/licenses/onnxruntime-ThirdPartyNotices.txt"

@"
Piper $Version pour Windows (64 bits), sans Python. Compilation non officielle.

Licence : GPL-3.0 ou plus récente (voir le dossier licenses).
Code source de libpiper : https://github.com/OHF-Voice/piper1-gpl/tree/$Commit
Ligne de commande et recette : $env:GITHUB_SERVER_URL/$env:GITHUB_REPOSITORY/tree/$env:GITHUB_SHA
"@ | Set-Content "$Destination/SOURCE.txt" -Encoding utf8

# Dépendances
$dumpbin = Get-ChildItem "$vs/VC/Tools/MSVC/*/bin/Hostx64/x64/dumpbin.exe" | Select-Object -Last 1
$missing = @()
foreach ($file in Get-ChildItem "$Destination/*" -Include *.exe, *.dll) {
    $needs = & $dumpbin.FullName /nologo /dependents $file.FullName |
        Where-Object { $_ -match '^\s+(\S+\.dll)\s*$' } | ForEach-Object { $_.Trim() }
    Write-Host "$($file.Name): $($needs -join ', ')"
    foreach ($dll in $needs) {
        $here = Test-Path (Join-Path $Destination $dll)
        $runtime = $dll -match '^(msvcp|vcruntime|concrt|vcomp)'
        $windows = $dll -match '^api-ms-win-' -or (Test-Path "$env:SystemRoot/System32/$dll")
        if (-not $here -and ($runtime -or -not $windows)) { $missing += "$($file.Name) -> $dll" }
    }
}
if ($missing) { throw "Missing DLLs: $($missing -join '; ')" }

# Le programme démarre
$found = (& "$Destination/piper.exe" --version | Out-String).Trim()
if ($LASTEXITCODE -ne 0 -or $found -ne $Version) { throw "piper.exe --version: '$found' (exit code $LASTEXITCODE)" }
if (-not (Test-Path "$Destination/espeak-ng-data/ko_dict")) { throw 'espeak-ng-data is incomplete' }
Write-Host "piper.exe $found is ready"
