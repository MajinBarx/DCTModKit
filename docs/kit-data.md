# Kit mods: mod files, tweaks and scripts

Part of the [cooked mods](cooked-mods.md) docs. This page is about everything in a kit mod that is not a model:
`mod.json`, the data files in `Mod/`, and the Blueprint script the game starts with your mod.

| Status | |
|---|---|
| Tested in game | `mod.json`, tweaks with `set` (also whole arrays in export text), `buildables/*.json` with `price` and `picture`, `OnModStarted`, `GetGameValue`, `SetGameValue`, `SetObjectValue`, `GetBuiltActors` |
| Not tested | Co-op and the `multiplayer` values, `mul`/`add`/`clamp` in game, settings on the Mods page |

## mod.json

`Mod/mod.json` describes the mod. "New mod..." writes a first one; you can edit it by hand. A real example:

```json
{
  "id": "LongerCables",
  "name": "Longer Cables",
  "version": "2.0.0",
  "author": "MajinBarx",
  "description": "Raises the maximum cable length from 20 m to 50 m. You can choose 20 to 100 m.",
  "descriptions": { "de": "Erhöht die maximale Kabellänge von 20 m auf 50 m. Wählbar sind 20 bis 100 m." },
  "game_version": "1.0.3",
  "gameplay": true,
  "multiplayer": "host_only",
  "scripts": [ "/LongerCables/BP_LongerCables_Script.BP_LongerCables_Script_C" ],
  "content": "LongerCables",
  "settings": [
    {
      "key": "max_length", "type": "number", "default": 50, "min": 20, "max": 100, "step": 5, "unit": "m",
      "label": { "en": "Maximum cable length", "de": "Maximale Kabellänge" },
      "help":  { "en": "The game itself allows 20 m. Takes effect when a save is loaded." }
    }
  ]
}
```

- `scripts`: the class paths of your `DCTModScript` Blueprints (note the `_C`). A mod without code has none.
- `content`: the mod's content root. Leave it out when the mod has no assets; such a mod still packages fine.
- `settings`: shown on the game's Mods page. The script reads them with `GetModSettingNumber`, `GetModSettingBool`
  and `GetModSettingString`.
- `multiplayer`: `"all"` (every player needs the mod) or `"host_only"`. Data-only mods default to host only, mods with
  cooked content to "every player needs it".
- "Package mod" adds `"modkit_release": "1.0.3"` to the packaged copy.
- `preview.png` next to it is the mod's picture on the Mods page.

## Tweaks: changing the game's values

A file `Mod/tweaks/<name>.json` changes values of game assets and settings when a save loads:

```json
{
  "tweaks": [
    {
      "target": "asset:/Game/DCT/Data/DA_DCT_HardwareCatalog.DA_DCT_HardwareCatalog",
      "set": { "MaxCableLength": 5000 }
    }
  ]
}
```

- Targets: `asset:<object path>` for a data asset, `settings:<class>` for a settings object such as
  `settings:DCTSupplySettings`, `all:<class>` for every object of a class.
- Operations: `set`, `mul`, `add`, `clamp` (`[min, max]`). Paths can go into structs and arrays: `A.B[2].C`.
- Plain JSON: no `//` comments.
- Values are read as **Unreal export text**, the way the editor copies a property. Numbers and strings are simple. A
  whole array or struct must be written as export text, not as a JSON array; a JSON array is refused with
  `'[...]' is no valid value`. Example, an array of structs with one entry:

  ```
  "HallStages": "((DisplayName=INVTEXT(\"Campus\"),Description=INVTEXT(\"...\"),Cost=1635000000,RequiredLevel=11,MainsFlowLPerMin=600.000000))"
  ```

  To change one entry of an array of structs, write the whole array: the game's entries first, then yours. The
  easiest way to get the game's entries is `GetGameValue` in a script (it returns export text), or copying the
  property in the editor. Fields at their default value may be left out.
- Check the game's current value before you write a `set`: a value the game changed in an update can make a tweak
  do nothing (BetterBots' "set 4" did nothing once the game itself had 4; `mul 2` keeps working).
- Do not run a kit mod and the Lua ModKit version of the same mod together: `mul` tweaks would apply twice.

## Buildables

`Mod/buildables/<name>.json` registers buildables before a save loads (see the step-by-step way in
[cooked mods](cooked-mods.md)). Fields used so far:

```json
{
  "buildables": [
    { "id": "ServerCube", "asset": "/ServerCube/DA_Build_ServerCube", "price": 5000,
      "picture": "pictures/server_cube.png", "unlock_level": 1 }
  ]
}
```

- `asset`: your `BaquBuildableDefinition` under `/<Id>/`.
- `price` overrides the definition's cost. Name, description, price, refund and picture are read for `asset` entries too.
- `picture`: the card picture, a path inside the mod folder; png, jpg or bmp, at most 2048 x 2048. The game's own pictures
  are 256 x 256 with a transparent background. The build menu does **not** use the definition's `Icon`: without
  `picture` the card has no picture.
- `unlock_level` only greys the card out, also with 99. Things only your script places need no entry here at all, see
  [things your script places by itself](kit-blueprints.md#things-your-script-places-by-itself).
- The id is tied to the mod id. Renaming the mod changes the ids, and saves lose what was built with the old ones.

## The script (DCTModScript)

`BP_<Id>_Script` is a child of `DCTModScript`. The game makes one per script class while a game with the mod runs,
on the host; with `bRunOnClients` also on guests.

Events: `OnModStarted (bLoadedSave)`, `OnModStopped`, `OnTick` (every `TickInterval`), `OnSaving`, `OnBuilt`, `OnRemoved`,
`OnLevelUp`, `OnMoneyChanged`, `OnProjectFinished`, `OnMachineCondition`, `OnPlayerJoined`.

Nodes of the mod library (category `DCT|Mods`), among others:

| Node | What it does |
|---|---|
| `GetGameValue(Target, Path)` | A value as export text, e.g. `HallStages[3].Cost` |
| `SetGameValue(Target, Path, Value, Op)` | Like a tweak, at run time |
| `SetObjectValue(Object, Path, Value, Op)` | Sets a property of any object by name, also ones without a Blueprint setter; returns true on success |
| `GetModSettingNumber/Bool/String` | The player's choice on the Mods page |
| `GetModData` / `SetModData` | Data of your mod |
| `AddCompanyMoney`, `SpendCompanyMoney`, `AddCompanyXP`, `GetCompanyMoney`, `GetCompanyLevel` | Company values |
| `GetBuiltActors(Definition)` | Everything built from a definition |
| `ShowModToast(Text, bWarning, bAllPlayers)` | A message in the game's style |
| `RegisterBuildable` | Registers a buildable at run time, only for things that never end up in a save |
| `HasAuthority`, `IsModActive`, `GetActiveMods`, `GetGameVersion`, `LoadModImage`, `GetModText` | Helpers |

Everything else a Blueprint can do is allowed: spawn actors, add widgets, timers.

`SetObjectValue` is the way to values that have no Blueprint setter. Two examples from real mods:
the walking speed `SprintSpeed` (E-Scooter) and a location's `BuildZone` (Area Extension).

### Example: a setting that changes a value

LongerCables reads its setting and writes the cable length when a save starts (built and checked in the editor, not yet in game):

1. `OnModStarted` -> `GetModSettingNumber("max_length")` x 100 (metres to cm).
2. `SetGameValue(asset:.../DA_DCT_HardwareCatalog, "MaxCableLength", <value>, "set")`.
3. Again with op `clamp` and `"2000,10000"`, so a value from an old setting stays in range.
