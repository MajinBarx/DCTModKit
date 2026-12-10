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

function Get-ModsRoot {
  # UE4SS 4.x keeps its files in Win64\ue4ss, 3.x directly in Win64.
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

# 1. UE4SS
if (-not (Get-ModsRoot)) {
  if (-not $UE4SSZip) {
    throw "UE4SS is not installed. Download UE4SS v4.0.0+ (github.com/UE4SS-RE/RE-UE4SS/releases) and pass the zip with -UE4SSZip."
  }
  if (-not (Test-Path $UE4SSZip)) { throw "Zip not found: $UE4SSZip" }
  Write-Host "Extracting UE4SS to $win64 ..."
  Expand-Archive -Path $UE4SSZip -DestinationPath $win64 -Force
  if (-not (Get-ModsRoot)) { throw 'UE4SS was extracted, but no Mods folder was found. Check the zip layout.' }
}
$modsRoot = Get-ModsRoot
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
