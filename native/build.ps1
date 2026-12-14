<#
.SYNOPSIS
  Builds dctmk_native.dll (needs Visual Studio 2022 C++ Build Tools) and runs its offline test.
#>
$ErrorActionPreference = 'Stop'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio C++ Build Tools (x64) not found.' }
$out = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$cmd = @"
@echo off
call "$vs\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "$out"
cl /nologo /std:c++17 /O2 /W4 /EHsc /MT /LD ..\dctmk_native.cpp bcrypt.lib /link /Brepro /OUT:dctmk_native.dll || exit /b 1
mkdir dll_test 2>nul & cl /nologo /std:c++17 /O2 /W4 /EHsc /MT /LD ..\test_mod.cpp /link /OUT:dll_test\TestMod.dll || exit /b 1
cl /nologo /std:c++17 /O2 /W3 /EHsc /MT ..\test_host.cpp /Fe:test_host.exe || exit /b 1
.\test_host.exe "$out\dctmk_native.dll" || exit /b 1
"@
$bat = Join-Path $out 'build.cmd'
Set-Content $bat $cmd -Encoding ascii
& cmd /c $bat
if ($LASTEXITCODE) { throw "Build or test failed ($LASTEXITCODE)" }
$dst = Join-Path $PSScriptRoot '..\ue4ss\Mods\DCTModKit\Scripts\native'
New-Item -ItemType Directory -Force $dst | Out-Null
Copy-Item (Join-Path $out 'dctmk_native.dll') $dst -Force
Write-Host 'dctmk_native.dll built, tested and copied.'
