<#
.SYNOPSIS
  Builds dctmk_native.dll (needs Visual Studio 2022 C++ Build Tools) and runs its offline test.
#>
param(
  # The game exe for the offline test of the cable rule. Skipped if it is not there.
  [string]$Game = 'D:\SteamLibrary\steamapps\common\DataCenter Tycoon\AITycoon\Binaries\Win64\AITycoon-Win64-Shipping.exe'
)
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
mkdir obj 2>nul & cl /nologo /std:c++17 /O2 /W4 /EHsc /MT /LD /Fo:obj\ ..\dctmk_native.cpp ..\dctmk_hooks.cpp ..\dctmk_keys.cpp ..\third_party\minhook\src\hook.c ..\third_party\minhook\src\buffer.c ..\third_party\minhook\src\trampoline.c ..\third_party\minhook\src\hde\hde64.c bcrypt.lib /link /Brepro /OUT:dctmk_native.dll || exit /b 1
mkdir dll_test 2>nul & cl /nologo /std:c++17 /O2 /W4 /EHsc /MT /LD ..\test_mod.cpp /link /OUT:dll_test\TestMod.dll || exit /b 1
cl /nologo /std:c++17 /O2 /W3 /EHsc /MT ..\test_host.cpp /Fe:test_host.exe || exit /b 1
.\test_host.exe "$out\dctmk_native.dll" || exit /b 1
mkdir cable_test 2>nul & cl /nologo /std:c++17 /O2 /W4 /EHsc /MT /LD /DDCTMK_TEST ..\dctmk_native.cpp ..\dctmk_hooks.cpp ..\dctmk_keys.cpp ..\third_party\minhook\src\hook.c ..\third_party\minhook\src\buffer.c ..\third_party\minhook\src\trampoline.c ..\third_party\minhook\src\hde\hde64.c bcrypt.lib /Fo:cable_test\ /link /Brepro /OUT:cable_test\dctmk_native_test.dll || exit /b 1
cl /nologo /std:c++17 /O2 /W3 /EHsc /MT ..\test_cables.cpp /Fe:test_cables.exe || exit /b 1
.\test_cables.exe "$out\cable_test\dctmk_native_test.dll" "$Game" || exit /b 1
cl /nologo /std:c++17 /O2 /W4 /EHsc /MT ..\dctmk_mcp.cpp advapi32.lib /link /Brepro /OUT:dctmk_mcp.exe || exit /b 1
"@
$bat = Join-Path $out 'build.cmd'
Set-Content $bat $cmd -Encoding ascii
& cmd /c $bat
if ($LASTEXITCODE) { throw "Build or test failed ($LASTEXITCODE)" }
$dst = Join-Path $PSScriptRoot '..\ue4ss\Mods\DCTModKit\Scripts\native'
New-Item -ItemType Directory -Force $dst | Out-Null
Copy-Item (Join-Path $out 'dctmk_native.dll') $dst -Force
$mcp = Join-Path $PSScriptRoot '..\ue4ss\Mods\DCTModKit\mcp'
New-Item -ItemType Directory -Force $mcp | Out-Null
Copy-Item (Join-Path $out 'dctmk_mcp.exe') $mcp -Force
Write-Host 'dctmk_native.dll and dctmk_mcp.exe built, tested and copied.'
