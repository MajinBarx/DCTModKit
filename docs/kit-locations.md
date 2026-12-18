# Kit mods: a new location

Part of the [cooked mods](cooked-mods.md) docs. How Area Extension 1.0.0 adds a fifth location after the Datacenter
Hall, and what such a location needs so building, staff, lights and freight work.

| Status | |
|---|---|
| Tested in game | The fifth location with its own model, building, save and load, staff paths, power/water/drain/network through walls, freight, Ultra and low graphics, loading a save without the mod |
| Not possible yet | **Players buying it.** The Locations page shows a fixed number of cards, and the game's buy call is not reachable from Blueprints. |
| Not tested | Co-op |

## How locations work

- Stage 0 is the garage, stages 1 to 3 are the locations bought on the Locations page. Their names, prices and levels
  are `HallStages` in `/Game/DCT/Data/DA_DCT_Progression`.
- Every location is an actor of the class `DCTLocation` (`Stage`, `LocationName`, `Size`, `Height`, `Entrance`,
  `WallThickness`, `LightGrid`, `BuildZone`, `BuildGrid`, the `Shell` mesh). Its origin is the middle of the wall with the
  ops screen at floor height; the room reaches `Size.X` back along -X and `Size.Y / 2` to both sides.
- Only the location of the company's stage is shown and collides. It sets the level's build zone and build grid to its
  floor. Everything built stays where it is when the company moves.

## The way

1. **A fourth HallStages entry** (the garage has none). A tweak on `asset:/Game/DCT/Data/DA_DCT_Progression.DA_DCT_Progression`, path
   `HallStages`, op `set`, the whole array in export text: the game's three entries plus yours (see
   [tweaks](kit-data.md#tweaks-changing-the-games-values)).
2. **Your location.** A Blueprint child of the game's `BP_DCT_Location_Datacenter` with `Stage` 4, your `LocationName`,
   `Size`, `Height`, `Entrance` (local, inside your door) and your model as `Shell`. The shell collides with simple box
   collision only.
3. **Spawn it** from the mod script's `OnModStarted`, at the place you want (it may stand away from the other
   halls, for example in front of them).
4. **Build zone.** At the start of the location's `BeginPlay` point its `BuildZone` and `BuildGrid` at the level's
   `BaquBuildZone` / `BaquBuildGrid` actors with `SetObjectValue`. The location applies the stage right after, so the
   script would be too late after a load.

The stage is kept in the save. A loaded stage-4 save spawns your location again and makes it the active one.

## What else a big location needs

- **Lights.** The location spreads its `LightGrid` over the whole room; for a big room most lamps end up in the wrong
  place. With Lumen (Ultra) the rooms were almost black. Set `LightGrid` 1 x 1, hide the location's own lights in
  `BeginPlay`, and add your own RectLights where the rooms are (the game's hall: 60 cd, radius 2400, pointing down).
  Always check Ultra and a low setting.
- **Sky.** The level has no sky and its sun is off (the game is played indoors), so everything outside is black. Add
  a `SkyAtmosphere`, `VolumetricCloud` and your own `DirectionalLight` (intensity about 1.5, Atmosphere Sun Light on) to
  your location; the game's exposure is set for rooms, a brighter sun washes everything out. They exist only with your
  location.
- **Staff paths.** Staff walk on the nav mesh, and the level's one `NavMeshBoundsVolume` covers the old hall only:
  "No walkway to the seat". Make the volume Movable, scale it over your location, then call
  `OnNavigationBoundsUpdated`. The nav mesh then builds in 20 to 80 s. Invisible blocking pieces in doorways close
  paths too.
- **Building on an upper floor.** The build grid snaps to the floor of its box: cut the grid box below your upper floor.
  The upper floor must be ground for the builder: object type `WorldStatic`.
- **Floor height.** The location's own floor is at 0.6 cm; anything you lay on it may be at most 2 cm higher.
- **The level's floor.** Hide the level's `floor_0` mesh if it shows through your floor (collision can stay).
- **Freight.** Lorries deliver to a dock per stage (`DCTSupplySettings.FreightSpots`: stage, transform relative to the
  level, gate distance). Add your stage with a tweak on `settings:DCTSupplySettings` (whole array in export text) and
  spawn a `BP_DCT_FreightDock` at stage 4 from your script with `Stage` 4 set: the game spawns its docks before mods start.

## Without the mod

A stage-4 save loaded without the mod has no active location at all, so nothing can be built; the mod's built objects
and the cables on them are gone, and the game writes the save while loading. Tell players to copy the save first.
