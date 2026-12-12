# Changelog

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
