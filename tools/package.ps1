# Packs a built GW Companion into dist/GWCompanion.zip, the download for a release: extract and run.
# Build first (see README), then:  powershell -ExecutionPolicy Bypass -File tools/package.ps1
param([string]$Config = "RelWithDebInfo")

$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
$bin = Join-Path $root "build\bin\$Config"
$version = [regex]::Match((Get-Content (Join-Path $root "CMakeLists.txt") -Raw), 'set\(GW_COMPANION_VERSION "([^"]+)"\)').Groups[1].Value
$dist = Join-Path $root "dist"
$stage = Join-Path $dist "stage"
$folder = Join-Path $stage "GWCompanion"
$zip = Join-Path $dist "GWCompanion.zip"   # the same name every release, so one link always fetches the newest

if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
New-Item -ItemType Directory -Force (Join-Path $folder "assets") | Out-Null

foreach ($file in "GWCompanionLauncher.exe", "GWCompanion.dll", "gwca.dll") {
    Copy-Item -LiteralPath (Join-Path $bin $file) $folder
}
# the art and the map data come straight from the source tree, so nothing left over in the build folder gets in
Copy-Item (Join-Path $root "assets\*") (Join-Path $folder "assets") -Recurse -Exclude ".gitkeep"
Copy-Item (Join-Path $root "resources\*") (Join-Path $folder "assets") -Recurse
Copy-Item (Join-Path $root "LICENSE"), (Join-Path $root "NOTICE.md") $folder

@"
GW Companion $version
https://github.com/Inspired2150/GWReforgedCompanion

1. Extract this whole folder somewhere (do not run the launcher from inside the zip).
2. Start Guild Wars.
3. Double-click GWCompanionLauncher.exe and press Load.

Windows may say it "protected your PC" the first time, because the program is not code-signed:
choose More info, then Run anyway.

Disabled in PvP: it unloads itself when you join a PvP match and will not load during one.

To update: unload, then replace this folder with the new one. Your settings are kept in Documents\GWReforgedCompanion.
GW Companion is used at your own risk; it is not endorsed by ArenaNet. See NOTICE.md and LICENSE.
"@ | Set-Content -Encoding ascii (Join-Path $folder "Read me.txt")

if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory($stage, $zip, [System.IO.Compression.CompressionLevel]::Optimal, $false)
Remove-Item -LiteralPath $stage -Recurse -Force
"$zip  ($([math]::Round((Get-Item -LiteralPath $zip).Length / 1MB, 2)) MB)"
