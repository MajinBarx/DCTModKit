# Kit mods: Blueprints that work with the game

Part of the [cooked mods](cooked-mods.md) docs. Patterns for buildables and actors that use the game's own systems:
machines, cable connections, interaction, things that move, a character that follows the player.

## Use the game's C++ class as parent

Most machines get their behaviour from a C++ class of the game; the game's Blueprint on top often only sets a mesh or a
widget. Make your Blueprint a child of the C++ class (for example `DCTTransformerLarge`, `DCTWaterMain`,
`DCTNetworkHub`) when you bring your own model, and a child of the game's Blueprint (`BP_DCT_PowerRepeater`) when you
want its look and only change values.

- Native components of a child are set on the class defaults' sub-objects (`Default__BP_X_C:CablePort`).
- Some values are put back by the game's code when the actor starts, whatever the class defaults say. Set those in the
  Construction Script, or a short time after `BeginPlay`. Examples found: a transformer's service kit (Construction
  Script works), the drain repeater's port marks (0.5 s after BeginPlay works), a transformer's start button (put back
  all the time, cannot be moved).
- The Blueprint `Event Tick` of some machine classes is never called. Use a timer, or the tick of another actor.
- A definition can place a native class directly (`Actor Class` = `/Script/AITycoon.DCTWaterMain`), no Blueprint needed.

### A transformer with your own model

Tested: built, 400 kW, cable ports and service work, survives save and load.

1. Your static mesh, on the ground at Z = 0, front (screen side) towards +X, with collision.
2. Blueprint with parent `DCTTransformerLarge` (not `BP_DCT_TransformerLarge`). Components: `ArtMesh` > your mesh;
   `Screen` > Widget Class `WBP_DCT_MachineScreen`, or the screen stays empty. The grey placeholder boxes `Body`,
   `Skid` and `Fins` are hidden by the game once `ArtMesh` has a mesh.
3. Class defaults: `Capacity KW`.
4. `Screen` can be moved in the components. The service kit (`ServiceKit`, hatch `SvcHatch`) must be moved in the
   Construction Script.
5. Your own hatch: your door mesh as a child of `SvcHatch`; in the Construction Script `Render in Main Pass` and
   `Cast Shadow` of `SvcHatch` off. The hatch keeps working and your door opens with it.
6. Duplicate `DA_Build_TransformerLarge` into your folder, set `Actor Class`, name, description, cost; register it.

The start button `SvcStartButton` stays where the game puts it.

## Things your script places by itself

Area Extension places 100 wall connections, water mains and network hubs without the player:

- Spawn the actor, then register it with the game's build manager (`BaquBuildManager` > `RegisterExistingActor`, cost 0).
  The game then saves it like anything the player built, cables included. Registering does not ask the build grid.
- Before spawning, look for one already there (`GetBuiltActors(definition)` within a few cm) so a reload does not
  make doubles. Put things found a little off back on their place: loads can move them.
- Their definitions: `bRemovable` and `bMovable` false, so "Sell all" and moving leave them alone. Leave them out of
  `Mod/buildables/*.json`: without an entry there is no card in the build menu, and saving and loading still work.
  Reference the definitions from one of your Blueprints, so they get into the package.
- Do it on the host only (`HasAuthority`) and once per load, a few seconds after the start.

Wall connections are children of the game's power/water/drain repeaters with the body hidden (`bHiddenInGame`,
`NoCollision` on the art parts) and the two ports moved to both sides of the wall. Check with a line trace that the ports'
catch boxes (`CablePort_Catch`, `InputPort_Catch`) are what a player aiming at the wall hits.

Where the game keeps links: power devices in `InputSource` / `PowerSource`; water stages in
`DCTWaterStage.Inputs` (`States[]` with Kind, Source, Points, Outlet).

## Interaction (E)

The game's interaction plugin has `/Script/InteractionSystem.InteractableComponent`:

1. Add the component; set `interactionOptions` (action text, object name, cooldown).
2. Add its `OnInteract` event to the graph.
3. It runs on the server: change a replicated variable there, and let every machine react to it.

The interaction trace ignores actors attached to the player. E-Scooter needed an invisible helper actor (not attached,
owned by the scooter, copying its transform every tick) with a box on the focus channel to offer "Get off".

## Things that move

Doors that open for players and lorries (Area Extension):

- Per door a float `Open` (0..1) and a bool `Want`. Tick:
  `Open = FInterpToConstant(Open, Want ? 1 : 0, DeltaSeconds, speed)`, smoothed `s = Open² × (3 − 2 Open)`, then set the
  leaf's relative location or rotation from `s`.
- Every 0.15 s rebuild `Want` from all Pawns (or `DCTFreightTruck` actors) near the door, in the door's local space
  (`InverseTransformLocation`).
- Solid while shut: object responses all Ignore except Pawn = Block, so aiming, cables and building are not affected;
  `Can Ever Affect Navigation` off so staff paths stay open. Collision `QueryOnly` while `Open < 0.5`, `NoCollision`
  above, so a swinging leaf does not trap a player.

Adding `Event Tick` to a Blueprint whose parent has ticking off turns ticking on when you compile.

## A character that follows the player

Server Buddy (a `Character` with an AI controller):

- A replicated `State` (idle, walk, run, stumble, wave, sit); faces, animations and play rates in arrays on the class
  defaults.
- `MoveToActor` every 0.4 s. If it fails (no nav mesh there) or the character is stuck for 0.9 s, walk straight on; stuck
  for 4 s or more than 25 m away: teleport behind the player if no wall is between.
- The buildable is a small dock that spawns the character on the server and destroys it with itself. After a load the
  character starts at the dock again.

## Speeds and other player values

E-Scooter changes `MaxWalkSpeed` (Blueprint setter) and `SprintSpeed` (no setter: `SetObjectValue`). Store the old values
and put them back when the player gets off and in `EndPlay`.

## Saves

- Saves keep built objects by class path and buildable id. Keep old Blueprints in your mod when you add new ones, and
  never rename the mod after release.
- A save loaded without the mod loses the mod's built objects and the cables on them, and the game writes the save
  at once. Tell players on your mod's page to copy their save before removing the mod.
- Replicated variables are not saved by themselves (Server Cube's mood is neutral after a load).
