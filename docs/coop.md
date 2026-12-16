# Making mods work in co-op

How to write a mod that works for the host and for the players who join (guests). From game build 27358307 (1.0.1).

**Co-op support is at an early stage.** These rules come from one mod that adds a walkable area. Two players tested it once.

| What | State |
|---|---|
| Something built by Lua on every PC, players walk on it | **Works**, tested with two players, in a save that already had it |
| Storing a purchase in `XPMarks` so that guests see it | Guests see it in a save that already had it. Buying while a guest is there, and joining later, are **not confirmed** |
| Guests who build or lay cables on ground made by a mod | **Not confirmed** |
| Tweaks, new parts, code patches, DLLs and `DCT.ui` | **Not tested** in co-op |

## How it works

The host runs the game. Guests send requests to the host and get results back. Your Lua code runs on each PC on its own:
**mods share nothing by themselves.** No object, value, setting or message goes to another PC, unless it is stored in a
value that the game itself sends (replicates).

So the pattern is: **the host decides, stores the result in a replicated value, and every PC builds the same thing from it.**
Everybody needs the mod.

## Rules

### 1. Only the host decides

Only the host spends money and changes the save.

```lua
local gs = DCT.game_state()
if gs and DCT.has_authority() then
  -- single player or host
end
```

`DCT.has_authority()` is also `true` while no world is loaded, so check `DCT.game_state()` first. Don't count players to find out who is
the host: that only tells you whether somebody else is there.

### 2. Let the game carry the result

`XPMarks` is a list of names in the save, and the game sends it to all players. The host adds one name, guests only read it:

```lua
local MARK = "Mod_MyMod_Bought"

local function has_mark(gs)
  local found = false
  gs:GetProgression().XPMarks:ForEach(function(_, e)
    if e:get():ToString() == MARK then found = true end
  end)
  return found
end

local function set_mark(gs)                          -- host only
  if has_mark(gs) then return end
  local list = gs:GetProgression().XPMarks
  list[list:GetArrayNum() + 1] = FName(MARK)
end
```

Since ModKit 0.8.2 `DCT.mark("Bought")` and `DCT.has_mark("Bought")` do this for you, with the same name scheme
(`Mod_<mod id>_<name>`). A mark stays in the save, even without the mod. Use one mark with a clear prefix for a yes/no fact. Never use marks as a counter.

### 3. React to the state, not to the key press

A guest never sees the key press of the host. Check the state regularly, and wait until the data is there: a guest
gets some of it a moment after the world.

```lua
local world, built

local function build(gs) end                         -- your code, the same on every PC

DCT.on("map_loaded", function() world, built = nil, false end)
DCT.on("game_ready", function() world = true end)

DCT.every(500, function()
  if not world or built then return end
  local gs = DCT.game_state()
  if gs and has_mark(gs) then
    built = true
    build(gs)
  end
end)
```

### 4. Every PC builds its own copy

Actors that Lua creates with `SpawnActor` exist only on that PC. Build the same thing at the same place on the host and on guests. Collision has
to be the same too, because the host checks the movement of guests. If you use random numbers, use your own generator with a
fixed seed.

### 5. Ground must not be movable

Set mesh, scale and material first, then make everything that players stand on stationary:

```lua
component:SetMobility(2)   -- movable: needed to set the mesh
-- mesh, scale, material ...
component:SetMobility(1)   -- stationary: players can stand on it in co-op
```

On a movable floor, the game sends positions relative to the floor. The other PC doesn't know a floor made by Lua, so guests can
be thrown back.

### 6. Change definitions on every PC

When a guest builds something, the guest's PC checks the rules with its own copy, then the host checks again. So a changed build rule has
to be the same on both. For tweaks, that means `"multiplayer": "any"`.

### 7. Use the right player

The host has a `DCTPlayerController` for every player. `DCT.player()` returns the player at this PC (since v0.5.1).

### 8. Settings are per PC

`config.json` is not shared. If a setting matters for the game, such as a price, the host's value counts. Don't show guests their own
value as if it were the real one.

### 9. Same mods, same versions

The ModKit does not compare the mods of host and guests. Ask players to use the same mods, versions and settings.

## Which `multiplayer` for tweaks?

| Value | Effect | Use it for |
|---|---|---|
| `host_only` (default) | Tweaks and code patches apply in single player and for the host | Values that only the host reads, e.g. the simulation |
| `any` | They also apply for guests | Values that each player reads, or both sides, e.g. build rules |

None of the values in the dump is sent to other players: each PC uses its own copy. For most values nobody has checked yet who reads them.
If you don't know, use `any` and ask everyone to use the same version and settings. It only affects tweaks and code patches. Lua code,
parts and DLLs run on every PC that has the mod.

## Values the game sends to guests

Guests can read these, and only the host should change them. A change by a guest stays on that PC until the next update from the host.
The list is an excerpt, read from the game's program file. Some values may only go to certain players, and apart from `XPMarks`
they are not tested from a mod.

| Where | Values |
|---|---|
| `DCTGameState` | `CompanyMoney`, `CompanyTokens`, `TokenStorage`, `TotalAutomaticIncome`, `TotalRunningCosts` |
| `DCTProgressionComponent` | `Level`, `XP`, `XPMarks`, `HallStage` |
| `DCTInfrastructureComponent` | `PowerCapacityKW`, `PowerDemandKW`, `CoolingCapacityKW`, `HeatKW`, `RacksTotal`, `RacksRunning`, `RacksThrottled` |
| `DCTServerRack` | `RackName`, `CustomRackName`, `RackMode`, `RackGroup`, `bPoweredOn`, `NetworkState`, `Runtime` |
| `DCTUtilityActor` | `Condition`, `CustomName`, `Runtime`, `WaterPressure` |
| `DCTSupplyComponent` | `Orders`, `Restock` |

## What is missing

There is no tested way for a guest's mod to send a message to the host's mod. Plan your mod so that the host does what changes the game.

## Checklist

Test with two PCs, both with the mod:

1. The guest joins a save where everything is already set up.
2. The host buys or switches something while the guest is there.
3. The guest joins after that.
4. The guest walks, builds and lays cables where your mod changed something.
5. Both load again, and nothing happens twice.

Look into `UE4SS.log` on **both** PCs.
