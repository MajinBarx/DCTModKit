# Changelog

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
