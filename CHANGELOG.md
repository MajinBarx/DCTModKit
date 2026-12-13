# Changelog

## Unreleased

- `install.ps1` refuses UE4SS older than 4.0.0 and wrong UE4SS downloads before it changes anything
- README: all `mod.json` fields, how the load order is decided, and what runs without permission for code patches

## v0.2.1 – 2026-12-12

- Fixed: sometimes no mods were loaded at game start, without any message. The ModKit listed folders through `cmd.exe`
  and treated a failed call like an empty folder. It now reads folders directly with `dctmk_native.dll`
- If the native helper can't be used, `cmd.exe` is the fallback. Failed calls are noticed, repeated and logged
- Mod folders with umlauts or accents are found. Folders with names that Lua can't open are named in the log
- Mods load faster, because no `cmd.exe` is started any more

## v0.2.0 – 2026-12-12

- Code patches: mods can change game code in memory with `patches/*.json` (byte pattern search, original bytes are
  checked first, reversible, all-or-nothing per file). Off until the player lists the mod in `DCTMods/code_patches.txt`
- New native helper `dctmk_native.dll` (source, build script and offline test in `native/`)
- Ctrl+F9 also tests the native helper

## v0.1.0 – 2026-12-10

First public release. Tested with DataCenter Tycoon (UE 5.8) and UE4SS v4.0.0.

- Mod loader for `DCTMods/<Mod>/mod.json` with load order, dependencies, version checks and a per-mod
  multiplayer policy (`host_only` / `any`)
- Data mods via `tweaks/*.json`: `settings:`, `asset:` (with `*` wildcards) and `all:` targets;
  `set`, `mul`, `add`, `clamp`; originals are restored before every re-apply, so values never stack
- Lua API (`DCT`): events, spawn notifications, function hooks, timers, key binds, config, mod-to-mod exports
- Ctrl+F8 dumps all 32 settings classes and 190 data assets with their tweakable values
- Ctrl+F7 hot-reloads tweak files, Ctrl+F9 prints mod status
- PowerShell installer/uninstaller
- Example mods: ExampleHello, ExampleTweaks, ModKitSelfTest
