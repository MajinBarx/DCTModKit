<#
.SYNOPSIS
  Builds dll\ExampleHooks.dll (needs Visual Studio 2022 C++ Build Tools).
  Run it in a copy of this folder to start your own mod, and change the two names below.
#>
$ErrorActionPreference = 'Stop'
$source = 'ExampleHooks.cpp'
$dll = 'ExampleHooks.dll'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { throw 'Visual Studio C++ Build Tools (x64) not found.' }
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio C++ Build Tools (x64) not found.' }
$out = Join-Path (Split-Path $PSScriptRoot) 'dll'
$tmp = Join-Path ([IO.Path]::GetTempPath()) "dctmod-$([guid]::NewGuid())"
New-Item -ItemType Directory -Force $out, $tmp | Out-Null
try {
  # /MT: the DLL needs no extra runtime on the player's PC.
  Set-Content "$tmp\build.cmd" -Encoding oem -Value @"
@echo off
call "$vs\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "$tmp"
cl /nologo /std:c++17 /O2 /W4 /EHsc /MT /LD /I "$PSScriptRoot" "$PSScriptRoot\$source" /link /Brepro /OUT:"$out\$dll" /IMPLIB:"$tmp\x.lib" || exit /b 1
"@
  & cmd /c "$tmp\build.cmd"
  if ($LASTEXITCODE) { throw "Build failed ($LASTEXITCODE)" }
} finally { Remove-Item -Recurse -Force $tmp -Confirm:$false }
Write-Host "$out\$dll built. At the next game start the UE4SS log shows the line for DCTMods\dll_mods.txt."
