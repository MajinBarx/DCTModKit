<#
.SYNOPSIS
  Installs (or removes) DCT ModKit for DataCenter Tycoon.

.EXAMPLE
  .\install.ps1 -GamePath "C:\Program Files (x86)\Steam\steamapps\common\DataCenter Tycoon" -UE4SSZip "$HOME\Downloads\UE4SS_v4.0.0.zip"
.EXAMPLE
  .\install.ps1 -GamePath "C:\Program Files (x86)\Steam\steamapps\common\DataCenter Tycoon" -Uninstall
#>
param(
  [Parameter(Mandatory = $true)][string]$GamePath,
  [string]$UE4SSZip,
  [switch]$Uninstall
)
$ErrorActionPreference = 'Stop'

$win64 = Join-Path $GamePath 'AITycoon\Binaries\Win64'
if (-not (Test-Path (Join-Path $win64 'AITycoon-Win64-Shipping.exe'))) {
  throw "AITycoon-Win64-Shipping.exe not found below '$GamePath'. Is this the DataCenter Tycoon folder?"
}

# Windows locks the folder of a running program. The MCP server of the ModKit runs as long as an AI assistant
# uses it, also without the game, so check before anything is deleted.
$win64Full = [IO.Path]::GetFullPath($win64).TrimEnd('\') + '\'
$running = @(Get-Process -Name 'dctmk_mcp' -ErrorAction SilentlyContinue | Where-Object {
  $_.Path -and $_.Path.StartsWith($win64Full, [StringComparison]::OrdinalIgnoreCase)
})
if ($running.Count -gt 0) {
  throw "dctmk_mcp.exe of this game is running ($($running.Count)x), started by an AI assistant such as Claude Code. Close the assistant (or switch its dctmk server off), then run this again. Nothing was changed."
}

function Get-ModsRoot {
  # For -Uninstall: UE4SS 4.x keeps its files in Win64\ue4ss, 3.x directly in Win64.
  $v4 = Join-Path $win64 'ue4ss'
  if (Test-Path (Join-Path $v4 'Mods')) { return (Join-Path $v4 'Mods') }
  if (Test-Path (Join-Path $win64 'Mods')) { return (Join-Path $win64 'Mods') }
  return $null
}

if ($Uninstall) {
  $root = Get-ModsRoot
  if ($root -and (Test-Path (Join-Path $root 'DCTModKit'))) {
    Remove-Item -Recurse -Force (Join-Path $root 'DCTModKit') -Confirm:$false
    Write-Host "DCT ModKit removed. Your mods in '$GamePath\DCTMods' were kept; UE4SS itself was not touched."
  } else {
    Write-Host 'DCT ModKit is not installed.'
  }
  return
}

# 1. UE4SS (4.0.0 or newer, always in Win64\ue4ss)
function Assert-UE4SSVersion {
  $tooOld = 'The DCT ModKit needs UE4SS 4.0.0 or newer. Remove the old UE4SS first, then run this again with -UE4SSZip. Nothing was changed.'
  if (-not (Test-Path (Join-Path $v4Root 'Mods'))) {
    if (Test-Path (Join-Path $win64 'UE4SS.dll')) { throw "UE4SS 3.x is installed in '$win64'. $tooOld" }
    return
  }
  # UE4SS writes its version into the first lines of its log. No log: not started yet.
  $log = Join-Path $v4Root 'UE4SS.log'
  if (-not (Test-Path $log)) { return }
  $found = Get-Content $log -TotalCount 10 | Select-String 'UE4SS - v(\d+\.\d+\.\d+)' | Select-Object -First 1
  if ($found) {
    $version = $found.Matches[0].Groups[1].Value
    if ([version]$version -lt [version]'4.0.0') { throw "UE4SS $version is installed in '$v4Root'. $tooOld" }
  }
}

$v4Root = Join-Path $win64 'ue4ss'
Assert-UE4SSVersion
$modsRoot = Join-Path $v4Root 'Mods'
if (-not (Test-Path $modsRoot)) {
  if (-not $UE4SSZip) {
    throw "UE4SS is not installed. Download UE4SS v4.0.0+ (github.com/UE4SS-RE/RE-UE4SS/releases) and pass the zip with -UE4SSZip."
  }
  if (-not (Test-Path $UE4SSZip)) { throw "Zip not found: $UE4SSZip" }
  Add-Type -AssemblyName System.IO.Compression.FileSystem
  $zip = [IO.Compression.ZipFile]::OpenRead((Resolve-Path $UE4SSZip).ProviderPath)
  try { $names = @($zip.Entries | ForEach-Object { $_.FullName.Replace('\', '/') }) } finally { $zip.Dispose() }
  if ($names -notcontains 'ue4ss/UE4SS.dll') {
    throw "'$UE4SSZip' is not a UE4SS 4.0.0+ download (ue4ss/UE4SS.dll is missing in it). Nothing was changed."
  }
  Write-Host "Extracting UE4SS to $win64 ..."
  Expand-Archive -Path $UE4SSZip -DestinationPath $win64 -Force
  if (-not (Test-Path $modsRoot)) { throw 'UE4SS was extracted, but no Mods folder was found. Check the zip layout.' }
}
Write-Host "UE4SS mods folder: $modsRoot"

# 2. ModKit itself (always replaced, it holds no user data)
$src = Join-Path $PSScriptRoot 'ue4ss\Mods\DCTModKit'
$dst = Join-Path $modsRoot 'DCTModKit'
if (Test-Path $dst) { Remove-Item -Recurse -Force $dst -Confirm:$false }
Copy-Item -Recurse $src $dst

# 3. Enable it in mods.txt if UE4SS uses one
$modsTxt = Join-Path $modsRoot 'mods.txt'
if (Test-Path $modsTxt) {
  $lines = @(Get-Content $modsTxt)
  if ($lines | Where-Object { $_ -match '^\s*DCTModKit\s*:' }) {
    $lines = $lines -replace '^\s*DCTModKit\s*:\s*\d', 'DCTModKit : 1'
  } else {
    # UE4SS wants its built-in "Keybinds" entry (and its comment) to stay last.
    $idx = [Array]::FindIndex([string[]]$lines, [Predicate[string]]{ param($l) $l -match '^\s*;\s*Built-in keybinds' -or $l -match '^\s*Keybinds\s*:' })
    if ($idx -lt 0) { $lines += 'DCTModKit : 1' }
    elseif ($idx -eq 0) { $lines = @('DCTModKit : 1') + $lines }  # $lines[0..-1] would be the first and the last line
    else { $lines = @($lines[0..($idx - 1)]) + 'DCTModKit : 1' + @($lines[$idx..($lines.Count - 1)]) }
  }
  $lines | Set-Content -Path $modsTxt -Encoding ascii
}

# 4. DCTMods folder: copy examples, never overwrite existing files
$userMods = Join-Path $GamePath 'DCTMods'
$exSrc = Join-Path $PSScriptRoot 'DCTMods'
Get-ChildItem -Recurse -File $exSrc | ForEach-Object {
  $rel = $_.FullName.Substring($exSrc.Length).TrimStart('\')
  $target = Join-Path $userMods $rel
  if (-not (Test-Path $target)) {
    New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
    Copy-Item $_.FullName $target
  }
}

Write-Host ''
Write-Host 'DCT ModKit installed.'
Write-Host "  Your mods:  $userMods"
Write-Host '  In game:    Ctrl+F8 dump values, Ctrl+F7 reload tweaks, Ctrl+F9 mod status'
Write-Host "  Log:        $(Split-Path $modsRoot)\UE4SS.log"
