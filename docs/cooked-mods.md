# Cooked mods: own models and buildables with the game's Unreal ModKit

DataCenter Tycoon can load cooked Unreal content from mods: meshes, materials with textures, Blueprints and
buildables. You make these with the game's own ModKit, an Unreal Engine 5.8 project, not with this Lua ModKit.
Cooked mods are chosen per save on the game's Mods page.

This page is the way we tested end to end: a pink cube as a buildable that is built, paid, saved and loaded again.

| Status | |
|---|---|
| Tested | Game 1.0.3, the game's ModKit 1.0.3, Unreal Engine 5.8.4 from the Epic Games Launcher, single player |
| Not tested | Co-op, textures of our own |

## What you need

- Unreal Engine 5.8 from the Epic Games Launcher. The game is built with 5.8.3; a later 5.8 hotfix with the same
  build id works (we used 5.8.4).
- The game's ModKit (the folder with `AITycoon.uproject`). Unzip it to a short path. The first start compiles
  shaders and can take more than 30 minutes.
- No Visual Studio: mods are Blueprint only.

## The way, step by step

1. **New mod.** In the editor: main menu "DataCenter Tycoon Mods" (or the "Mods" toolbar button) > "New mod...".
   Enter an id, a name and the author. The mod is a plugin in `Plugins/Mods/<Id>/`:
   - your assets live under the content root `/<Id>/`, never under `/Game/`;
   - the mod files live in `Mod/`: `mod.json`, `preview.png`, and data folders such as `buildables/`;
   - `BP_<Id>_Script` is started by the game with your mod. Use its events for your own systems.
2. **The model.** A static mesh and its material under `/<Id>/`. A material instance of a game or engine material
   is the easy way. If you use a game material in a way the game never compiled it for, make an instance or a copy
   in your mod folder, or the mesh shows the grey default material.
3. **The actor.** A Blueprint under `/<Id>/`, for example with `StaticMeshActor` as parent and your mesh in its
   component. Tick "Replicates" so other players see it.
4. **The buildable.** A `BaquBuildableDefinition` data asset under `/<Id>/`. The easy way: duplicate a game
   buildable of the same kind (for decoration `/Game/DCT/Data/DA_Build_Plant`) into your folder, then set
   `Actor Class` to your Blueprint, and change `Display Name`, `Description` and `Cost`. The copy keeps the
   menu tab and the placement rules of the original.
5. **Register it.** A file `Mod/buildables/<name>.json`:

   ```json
   {
     "buildables": [
       { "id": "PinkCube", "asset": "/PakProbe/DA_Build_PinkCube", "unlock_level": 1 }
     ]
   }
   ```

   The game registers it before a save loads. That matters: saves store built things by path, and scripts only
   start after the world is restored. Use `RegisterBuildable` in a script only for things that never end up in a save.
6. **Package mod.** "Package mod" > your id. It cooks the mod (a few minutes) into
   `%LOCALAPPDATA%\AITycoon\Saved\Mods\<Id>\`: `mod.json`, the `.uplugin`, `preview.png`, your data folders and
   `Paks\Windows\<Id>AITycoon-Windows.pak/.utoc/.ucas`.
7. **Play.** Start the game, open the Mods page, enable your mod for a **new** save and start it. The buildable is
   in the build menu in the tab of the definition you copied.

## More pages

| Page | What it covers |
|---|---|
| [Mod files, tweaks and scripts](kit-data.md) | `mod.json` and settings, tweaks in export text, buildable fields such as `price` and `picture`, the script's events and nodes |
| [Models from Blender](kit-models.md) | Axes and scale, collision boxes, import, Nanite, materials without textures, skeletal meshes |
| [Blueprints that work with the game](kit-blueprints.md) | Machines on the game's C++ classes (a transformer), things your script places, interaction, moving doors, a follower, saves |
| [A new location](kit-locations.md) | A fifth location after the Datacenter Hall: build zone, lights, sky, staff paths, freight |
| [Kit mods by example](kit-examples.md) | Server Cube, Server Buddy, E-Scooter and Mega Power: every function explained, from the model to the finished buildable, plus short recipes |
| [Tools for the editor](kit-tools.md) | Packaging from the command line, the Unreal MCP, testing in the editor |

## Checking it

The game writes `%LOCALAPPDATA%\AITycoon\Saved\Logs\DCTMods.log`. It shows each pak that was mounted, whether
the content mounted, buildables that could not be found, scripts that could not be loaded, and data errors.
A working mod looks like this:

```
Mods: mounted .../Saved/Mods/PakProbe/Paks/Windows/PakProbeAITycoon-Windows.pak at ../../../
Mods: content of PakProbe mounted (/PakProbe/, ../../../AITycoon/Plugins/Mods/PakProbe/PakProbe.uplugin)
Mods: active PakProbe (0 values changed)
Mods: 1 scripts started (host)
```

The log does not say why a single asset failed to load. Inside the editor, Play In Editor shows load errors in the
Output Log and the Message Log.

## Pitfalls

- **Only `/<Id>/` is packaged.** Changes to `/Game/` assets in the editor are not part of your mod. Copy an asset
  into your folder to change it.
- **A mod is off until you enable it for a save.** Without that its pak is not even mounted, and nothing of it loads.
- **Loose paks are not the way.** Paks put straight into `AITycoon\Content\Paks\` are not supported: no choice per
  save, no co-op check. Use a mod folder.
- **Loading mod assets from Lua.** UE4SS' `LoadAsset` does not load assets of a cooked mod. This does:

  ```lua
  local K = StaticFindObject("/Script/Engine.Default__KismetSystemLibrary")
  local function load(path)
    return K:LoadAsset_Blocking(K:Conv_SoftObjPathToSoftObjRef(K:MakeSoftObjectPath(path)))
  end
  local mesh = load("/PakProbe/Probe/SM_Probe.SM_Probe")
  ```

  The mod must be active in the save that is loaded.
- **Meshes made by script need UVs.** A static mesh without a UV channel makes the editor crash when it builds the
  mesh (`Assertion failed: NumUVs > 0`), even with plain colour materials.
- **Card pictures come from the json.** The build menu ignores the definition's `Icon`. Give
  `"picture": "pictures/x.png"` in `Mod/buildables/*.json` (see [kit-data](kit-data.md#buildables)).
- **Removing a mod from a save.** Its built objects and their cables are lost, and the game writes the save while
  loading. Tell players to copy the save before they remove your mod.
- **Close the game before packaging.** While the game runs it keeps the mod's files open, and "Package mod" ends with
  `Copying ... .utoc failed`, leaving a mix of old and new files.
- **Scripts in the editor's command line.** The mod plugins are only mounted in the full editor. A Python
  commandlet (`-run=pythonscript`) does not see `/<Id>/`; run the editor with `-ExecutePythonScript=` instead.

## Lua mods and cooked mods together

The game lists mods in the `DCTMods` folder next to the game as mods of the community ModKit, and says of a mod
with a `main.lua`: "a Lua mod: it runs only with the community DCT ModKit installed". Both kinds run side by side. Use a cooked mod for
models, materials and buildables that should work for everyone, and a Lua mod for what needs code.
