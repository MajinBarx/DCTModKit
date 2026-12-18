# Kit mods by example: Server Cube, Server Buddy, E-Scooter, Mega Power

How four real buildable mods are made with the game's Unreal ModKit: Blueprint only, no Lua, no C++. Each chapter names the
functions, what they do, and the game systems they use. General setup (new mod, packaging, Mods page) is in
[cooked mods](cooked-mods.md); this page adds the working examples.

| Mod | Version | What it shows | Status |
|---|---|---|---|
| Server Cube | 0.5.0 | Buildable, interaction with E, animated face, mod setting | Works in game |
| Server Buddy (in Server Cube) | 0.5.0 | Character that follows, animations, voice, own key | Works in game |
| E-Scooter | 0.1.0 | Rideable object, player speed | Tested in the editor, not yet confirmed in game |
| Mega Power | 0.3.2 | Power machines, extra outlets, upgrade steps, hiding items until a level | Tested in the editor; loads in game and its tweak was seen working there, the rest is not yet confirmed in game |

Game 1.0.3, ModKit 1.0.3, Unreal Engine 5.8. **Co-op is untested for all of them.**

Contents: [1 Files of a mod](#1-files-of-a-mod) · [2 Getting a 3D model into the game](#2-getting-a-3d-model-into-the-game) ·
[3 Making it buildable](#3-making-it-buildable) · [4 Server Cube](#4-server-cube) · [5 Server Buddy](#5-server-buddy) ·
[6 E-Scooter](#6-e-scooter) · [7 Mega Power](#7-mega-power) · [8 Recipes](#8-recipes) · [9 Testing](#9-testing) ·
[10 Pitfalls](#10-pitfalls)

---

## 1 Files of a mod

```
Plugins/Mods/MegaPower/
  MegaPower.uplugin
  Content/                          -> content root /MegaPower/
    BP_MegaReactor.uasset           the actor
    DA_Build_MegaReactor.uasset     the buildable definition
    BP_MegaPower_Script.uasset      DCTModScript, started by the game
    SM_MP_Reactor.uasset            the mesh
    Materials/MI_MP_*.uasset        one material instance per colour
  Mod/                              -> copied into the packaged mod as it is
    mod.json
    preview.png
    buildables/power.json           registers the buildables
    tweaks/distributor.json         changes game values
    pictures/mega_reactor.png       card pictures
```

`mod.json`, shortened:

```json
{
  "id": "MegaPower",
  "name": "Mega Power",
  "version": "0.3.2",
  "game_version": "1.0.3",
  "gameplay": true,
  "multiplayer": "all",
  "scripts": ["/MegaPower/BP_MegaPower_Script.BP_MegaPower_Script_C"],
  "content": "MegaPower"
}
```

Keep `version` in `mod.json` and `VersionName` in the `.uplugin` the same.

---

## 2 Getting a 3D model into the game

The way is always: **FBX -> static mesh in `/<Id>/` -> material instances -> Blueprint -> buildable definition -> json -> package.**

### 2.1 What the FBX must look like

| | Rule |
|---|---|
| Size | 1 Blender unit = 1 m = 100 Unreal units |
| Front | The model's front points to +X |
| Origin | Where the actor stands: bottom centre for floor items, the axle for a wheel, the hinge for a door |
| Axes | Export `Forward -Z`, `Up Y`. Blender (x, y, z) becomes Unreal (x, -y, z) |
| Material slots | One slot per colour, with a clear name (`shell_cream`, `glow_teal`). The slots are matched by name later |
| Faces | Triangulate first: the importer can fill n-gons with cut-outs wrongly. Normals must point outwards, Unreal does not draw back faces |
| Moving parts | Every part that moves is its own FBX with its own origin (wheel, fan, steering, eyes) |
| Collision | Extra boxes named `UBX_<MeshName>_00`, `_01`, ... in the same FBX |

Export settings in Blender's Python, as used for all static meshes here:

```python
bpy.ops.export_scene.fbx(filepath="SM_ES_Body.fbx", use_selection=True, object_types={"MESH"},
    apply_unit_scale=True, apply_scale_options="FBX_SCALE_NONE",
    mesh_smooth_type="FACE", axis_forward="-Z", axis_up="Y")
```

Select the mesh **and** its `UBX_` boxes before exporting.

### 2.2 Import

By hand: drag the FBX into the content browser, into your own `/<Id>/` folder, with "import materials" off.

By script, with the toolset of the [Unreal MCP](kit-tools.md):

```
StaticMeshTools.import_file(folder_path="/MegaPower", asset_name="SM_MP_Reactor",
                            source_file=".../SM_MP_Reactor.fbx", import_materials=False)
StaticMeshTools.set_nanite_enabled(mesh, False)
for slot in StaticMeshTools.get_material_slots(mesh):
    StaticMeshTools.set_material(mesh, slot, <material instance with that colour>)
```

Then:

1. **Nanite off.** It is on after the import and makes small flat-colour models look worse.
2. **Assign the materials** slot by slot.
3. **Check the size** (bounds) and the direction: front to +X, floor at Z = 0.
4. **Save.** Unsaved assets are missing in the package.

Importing a changed model again: `import_file` refuses an existing asset. Clear the references, delete the old mesh, import, assign
the materials and set the mesh in the Blueprint again. A freshly started editor does this most reliably.

### 2.3 Materials

No textures needed. One material instance per colour, shared by all meshes of the mod:

| Look | Parent | Parameter |
|---|---|---|
| Colour | `/Engine/BasicShapes/BasicShapeMaterial` | `Color` |
| Glowing | `/Engine/EngineMaterials/EmissiveMeshMaterial` | `Color` |

`Color` is **linear**. Convert hex colours first, or everything looks washed out:

```python
def lin(c):                       # c = 0..1 from the hex value
    return ((c + 0.055) / 1.055) ** 2.4 if c > 0.04045 else c / 12.92
```

For a skeletal mesh the engine materials do not work: copy both into your mod (`M_SB_Lit`, `M_SB_Glow`), tick
*Used with Skeletal Mesh*, and make the instances from the copies.

### 2.4 Which component gets the mesh

| Case | Parent of the Blueprint | Where the mesh goes |
|---|---|---|
| Decoration, own logic (Server Cube, docks) | `StaticMeshActor` | its static mesh component |
| Made of parts (E-Scooter) | `Actor` | one `StaticMeshComponent` per part |
| A machine of the game (Mega Power) | the game's Blueprint, e.g. `BP_DCT_MiniReactor` | the inherited component **`ArtMesh`** |
| Character (Server Buddy) | `Character` | `Mesh` (skeletal mesh) |

Tick **Replicates** on all of them.

**Collision of machines.** In the Mega Power machines `ArtMesh` has no collision. What blocks the player and catches
the aim are the parent's simple placeholder boxes (`Box`, `Plinth`, `ColumnL/R`, `Body`, `Skid`, `Fins`, `Strip`). They are moved and
scaled to fit the new model (see [7.2](#72-fitting-the-parents-parts-to-the-new-model)). So these models need no `UBX_` boxes.

**Attached parts must be Movable.** Attach them in `BeginPlay` with `AttachComponentToComponent`, default rule Keep Relative.

### 2.5 Skeletal mesh and animations (Server Buddy)

1. One FBX with mesh and armature, no animation; then one FBX per animation with only the armature.
2. Before the export scale mesh, armature and all location keys by 100 and set the scene's unit scale to 0.01, so the bones get scale 1.
   Export with *Add Leaf Bones* off.
3. Import the mesh as skeletal mesh (no materials, no physics asset), then each animation with that skeleton selected.
4. Dots in bone names become `_`: `thigh.L` -> `thigh_L`.
5. Create an Animation Blueprint for the skeleton that only contains the slot `DefaultSlot`. Clips are then started from the actor with
   `PlaySlotAnimationAsDynamicMontage`.

---

## 3 Making it buildable

1. Duplicate a definition of the game into your mod. Server Cube and E-Scooter started from `/Game/DCT/Data/DA_Build_Plant`
   (decoration); for a machine take the definition of the machine you extend, so menu tab, footprint and placement rules fit.
2. Set `Actor Class`, `Display Name`, `Description`, `Cost`.
3. Register it in `Mod/buildables/<name>.json`:

```json
{
  "buildables": [
    {
      "id": "MegaReactor",
      "asset": "/MegaPower/DA_Build_MegaReactor",
      "price": 10000000,
      "picture": "pictures/mega_reactor.png",
      "unlock_level": 12
    }
  ]
}
```

- `picture` is needed: the build menu ignores the definition's icon. 256 x 256 PNG with a transparent background fits the game.
- Set `price` and the definition's `Cost` to the same value.
- `unlock_level` only greys the card out. To hide it, see [7.6](#76-hiding-items-until-a-level).

**A buildable that spawns something.** Server Buddy and E-Scooter move around, but the save only knows things that were built.
So the shop item is a small **dock**, and the dock owns the moving actor:

| Event in the dock | What it does |
|---|---|
| `Event Tick`, server only | If the stored actor is not valid: spawn it at the dock and store it |
| `Event Destroyed` | Destroy the stored actor |

After loading, the dock simply spawns a new one. Position and state of the spawned actor are not saved.

---

## 4 Server Cube

`BP_ServerCube`, parent `StaticMeshActor`. A cube whose pixel face changes with E.

**The face.** Body = the actor's own mesh. `Eyes`, `Mouth`, `Cheeks` = three static mesh components. Each eye and mouth shape is its own
small mesh with the **same origin as the cube**, so swapping needs no positions: `SetStaticMesh` is enough.

| Variable | Meaning |
|---|---|
| `Mood` (int, replicated) | 0 neutral, 1 happy, 2 wink, 3 surprised, 4 bored, 5 sleepy, 6 sad, 7 angry, 8 error |
| `EyeMeshes`, `MouthMeshes` | All shapes |
| `MoodEyes`, `MoodMouth`, `MoodCheeks` | Per mood: which eyes, which mouth, cheeks on or off |
| `MoodCalm` | Per mood: may it blink and look around |
| `Speech` | Order of mouth shapes while "talking" |

| Function / event | What it does |
|---|---|
| `BeginPlay` | Attaches the three face parts to the root |
| `OnInteract` -> `NextMood` | `Mood = (Mood + 1) % 9`. Runs on the server, replication does the rest |
| `Event Tick` (every 0.05 s) | Picks the meshes: blinking every 2-6 s for 0.15 s, random glances every 4-9 s, looks at a player in front of it within 5 m, moves the mouth for 1.4 s after a change |

Looking at the player: `InverseTransformLocation` of the camera position gives x (front) and y (side) in the cube's own space. `y > 0.35 x`
means look to one side, `y < -0.35 x` to the other, otherwise straight on.

The mood is not saved: after loading the cube is neutral again.

### A mod setting

`mod.json` makes the slider, the game draws it on the Mods page and stores it per player:

```json
"settings": [
  { "key": "voice_volume", "type": "number", "default": 50, "min": 0, "max": 100, "step": 5, "unit": "%",
    "label": { "en": "Server Buddy voice volume", "de": "Stimme von Server Buddy" } }
]
```

Read it with `GetModSettingNumber("ServerCube", "voice_volume", 50)`.

---

## 5 Server Buddy

`BP_ServerBuddy`, parent `Character` with an AI controller. Spawned by `BP_ServerBuddyDock` (see chapter 3).

`State` (int, replicated) drives everything: 0 idle, 1 waddle, 2 run, 3 stumble, 4 wave, 5 sit. Arrays on the class defaults say which
animation, play rate, eyes and mouth belong to a state.

### Following

| Function | Runs on | What it does |
|---|---|---|
| `BudThink` | server, tick | Nearest player character = `Target`, then `BudFollow` |
| `BudFollow` | server | Decides the state. Starts to follow beyond 300 cm, stops below 170 cm. Runs from 750 cm, walks again below 450 cm. Stumbles now and then, sits after 25 s of rest |
| `BudGoAfter` | server | `MoveToActor` every 0.4 s (stops at 110 cm). If that fails or he is stuck for 0.9 s: `AddMovementInput` straight at the player |
| `BudRescue` | server | Farther than 25 m or stuck for 4 s: teleport 170 cm behind the player, only if a line trace finds no wall between |
| `BudRest` | server | `StopMovement`, turns towards the player |

Speed: 140 when waddling; when running at least 420 or 1.15 times the player's speed, so he always catches up. The two different
limits for start and stop keep him from flickering between states.

### Looks

| Function | What it does |
|---|---|
| `BudShow` | Every machine: eyes, mouth, cheeks from `State`; blinking; mouth flaps while talking. Calls `BudSwapAnim` when the state changed |
| `BudHello` | Waves for 1.4 s: after spawning and on E |
| `BudSwapAnim` | `PlaySlotAnimationAsDynamicMontage(Anims[State], "DefaultSlot", ...)`, looping except for stumble and wave |

The face meshes are attached to the bone `head`.

### Voice

25 lines as mono WAV, sound class `SC_DCT_Voice`, so the game's voice volume applies. `ATT_SB_Voice` is a copy of the game's `ATT_DCT_Small`
with inner radius 300 and falloff 1500.

| Function | What it does |
|---|---|
| `BudSay(Pool, Force)` | Server only. Talks if he is not talking and the pause is over (or `Force`) |
| `BudPick(Pool)` | Collects the lines of the pool, without the last one. With 3 % chance (`DarkChance`) it takes the special pool 8 |
| `BudStart` | Picks a random line; next unforced line 25-60 s later; sets `TalkCode` |
| `BudHear` / `BudSpeak` | Every machine: a new `TalkCode` -> `SpawnSoundAttached` on the bone `head`, volume = setting / 50 |
| `BudHush` | Stops the running line |
| `BudVoice`, `BudVoiceNew`, `BudVoiceKeep` | Lines on a state change and small talk |
| `BudWake` -> `BudGreet`, `BudPoke`, `BudSwish` | Lines after spawning, on E, after a teleport |

**A sound for everyone without a multicast.** `TalkCode = serial * 100 + line` is a replicated int. Every machine compares it with the last
value it has seen. The serial makes the same line twice in a row count as new.

The length of every line must be in `VoiceLength`.

### Own key: hitting him with H

| Function | What it does |
|---|---|
| `BudKey` | Tick: `WasInputKeyJustPressed(H)`, not `IsGameplayInputBlocked` (menus), camera at most 230 cm from his face, looking at him (dot product > 0.75), 0.6 s pause |
| `BudHit` | Plays the game's slap sound and impact effect at his face, then `BudStagger` and `BudOuch` |
| `BudStagger` | Server: 2.7 s of stumbling |
| `BudOuch` | Always the same line, cuts off a running one |

Limits: the key is fixed to H and does not follow a changed key binding; the arm swing of the game cannot be started from a Blueprint; a guest's hit is
only seen and heard by that guest.

---

## 6 E-Scooter

Shop item `BP_EScooterDock` (chapter 3), the scooter `BP_EScooter` (parent `Actor`) and a helper `BP_EScooterGrip`.

**Parts:** `Base` > `Body`, `Stand`, `RearWheel`, `SteerAxis` > `Steer` > `FrontWheel`, `Lamp`. The tilted `SteerAxis` lets the steering turn
around its real axis. All are attached in `BeginPlay`.

**Riding = the scooter is attached to the player.** No own replicated variable: every machine asks `GetAttachParentActor`.

| Function | What it does |
|---|---|
| `ScxStep(who)` | On E: get off if `who` is riding, get on if nobody is |
| `ScxGetOn(who)` | Detaches another scooter of that player, `AttachActorToActor`, relative location (28, 0, -82) |
| `ScxGetOff` | `DetachFromActor`, Keep World |
| `ScxSync` | Tick, every machine: rider changed? -> `ScxTakeOff` for the old one, `ScxPutOn` for the new one |
| `ScxPutOn` | Stores the old speeds, sets three times as much, head bob 0, stand up, lamp on |
| `ScxTakeOff` | Puts everything back; the server then calls `ScxSettle`. Also called in `EndPlay` |
| `ScxSettle` | Line trace down, puts the scooter upright on the floor |
| `ScxLook` | Turns the wheels by the distance driven, turns the steering by the change of direction |
| `ScxGrip` | Spawns the helper for getting off |
| `GripOff` (helper) | E on the helper: detaches its owner, the scooter |
| `DockRecall` (dock) | E on the dock: brings back a scooter nobody rides |

**Speed of the player.** `GetDCTMovement` of the character, then:

| Value | Normal | Riding | How |
|---|---|---|---|
| `MaxWalkSpeed` | 160 | 480 | Blueprint setter |
| `SprintSpeed` | 400 | 1200 | no setter: `SetObjectValue(movement, "SprintSpeed", "1200")` |
| `bobVertical` / `bobHorizontal` / `bobRoll` | 0.45 / 0.25 / 0.12 | 0 | `SetObjectValue` on the character |

Always read and store the old speeds and restore them in `EndPlay` too, or the player stays fast when the scooter is sold while riding. The head bob is put back
to the fixed values in the table, not to stored ones.

**Getting off needs a helper.** The interaction trace ignores everything attached to the player, so the scooter cannot be aimed at while riding.
`BP_EScooterGrip` is an invisible actor that is not attached: the scooter is its owner, it copies the scooter's transform every tick and offers "Get off". It
destroys itself when nobody rides.

**Thin models are hard to aim at.** The visible meshes have no collision. One box (`Catch`) around the scooter ignores all channels and only
blocks the game's focus channel, set in `BeginPlay`:

```
SetCollisionResponseToAllChannels(Catch, Ignore)
SetCollisionResponseToChannel(Catch, ECC_GameTraceChannel3, Block)
```

---

## 7 Mega Power

### 7.1 The machines

| Item | Blueprint's parent | Values | Price |
|---|---|---|---|
| Mega Reactor | `BP_DCT_MiniReactor` | `capacityKW` 1600 | 10,000,000 $ |
| Mega Substation | `BP_DCT_Substation` | `capacityKW` 3200 | 16,500,000 $ |
| Mega Transformer | `BP_DCT_TransformerLarge` | `capacityKW` 640, `maxConnections` 4 | 500,000 $ |
| Mega Power Distributor | `BP_DCT_PowerDistributor12` | `maxConnections` 24, 400 to 1600 kW | 100,000 $ + 100,000 $ per step |

Making a stronger version of a machine:

1. Blueprint with the game's Blueprint as parent. Cables, load, screen, service and saving come with it.
2. Set the values in the class defaults.
3. Put your mesh into `ArtMesh`.
4. Move the inherited parts so that they fit (7.2).
5. Definition and json (chapter 3).

An input takes one cable. To fill the 3200 kW substation, two Mega Reactors are joined with the game's HV combiner.

### 7.2 Fitting the parent's parts to the new model

Screen, sockets, service kit, warning signs and collision boxes sit where the old model had them. Changes to inherited components in the class defaults are
**partly lost after an editor restart**. Reliable: a function that the Construction Script calls **after** the parent's.

`MegaPlace` / `TrafoPlace` / `DistPlace`:

```
for each c in GetComponentsByClass(self, SceneComponent)
    name = GetObjectName(c)
    if name == "ServiceKit":  SetRelativeLocation(c, (95, 75, 34))
    if name == "Box":         SetRelativeLocation(c, (92.5, 0, 80));  SetRelativeScale3D(c, (1.04, 1.46, 1.4))
    ...
```

Names that occur: `ArtMesh`, `Screen`, `ScreenBezel`, `CablePort` (output), `InputPort`, `ServiceKit`, `StatusLed`, `AlarmLight`, `StatusText`,
`WarningSign0..2`, and the collision boxes from [2.4](#24-which-component-gets-the-mesh). A part you do not want: scale it to 0.01 or move it far below the floor.

### 7.3 Something that moves with the load

The reactor has four components `MegaFan0..3` with the same fan mesh. In `Event Tick`:

```
speed = GetLoadRatio() > 0 ? 240 + 900 * GetLoadRatio() : 0      (degrees per second)
AddLocalRotation(each fan, yaw = speed * DeltaSeconds)
```

### 7.4 More outlets

1. Add a `DCTCablePortComponent` per extra outlet, `Kind` = Power, and place it on the model.
2. Fill the inherited array `outletPorts`: `Clear`, then `Add` every port in the wanted order.
3. Set `maxConnections` to the number of outlets.

The array is **not saved and is empty after loading**. Fill it in the Construction Script **and** in `BeginPlay`.

The transformer uses `CablePort` + `MegaOutlet2..4`. The distributor uses 24: the 12 of the parent (`Outlet1..12`), `CablePort` as number 13 and
`MegaOut14..24`; `DistPorts` finds them by name in a loop from 1 to 24.

A new cable starts at the socket the player looks at. The transformer's screen still talks about one output; that text comes from the game.

### 7.5 Upgrade steps of a distributor

**The game has its own upgrade system** (key U). Use it instead of building one: it takes the money, saves the step and refunds it when sold.

- The limit of a distributor is its `SplitterClass`, **not** `capacityKW`.
- The steps are global lists in the settings object `DCTCableSettings`. `Mod/tweaks/distributor.json` makes them longer:

```json
{
  "tweaks": [
    {
      "target": "settings:DCTCableSettings",
      "set": {
        "SplitterSizes": "(20.0,50.0,200.0,400.0,800.0,1200.0,1600.0)",
        "SplitterUpgradeCosts": "(2500,15000,50000,100000,100000,100000)",
        "SplitterSizeLevels": "(1,3,6,9,12,12,12)"
      }
    }
  ]
}
```

| List | Meaning |
|---|---|
| `SplitterSizes` | kW of each step |
| `SplitterUpgradeCosts` | Price from one step to the next, so one entry less |
| `SplitterSizeLevels` | Company level needed for each step |

**Side effect:** the lists count for every distributor. Normal strips can also be upgraded beyond 400 kW. Another mod that sets the same lists
overwrites yours.

The Blueprint starts at 400 kW and shows the step on the model. `Stage` 1-4 = `SplitterClass` 4-7:

| Function | What it does |
|---|---|
| `DistShow` | Server: raises `SplitterClass` to `Stage + 3` if it is lower, never lowers it. All: one more power module and lamp visible per stage, redraws the screen |
| `DistSave` | Server, every 0.4 s, only for a really built device: takes over a higher `SplitterClass` as `Stage` and stores it with `SetModData` |
| `Event Tick` | Calls `DistShow` when `Stage` (replicated) changed |
| `Event Destroyed` | Deletes the stored entry. **No own refund**: the game already refunds the upgrades |

Useful tricks in it:

- **Reading a property without a getter:** `GetGameValue("asset:" + GetObjectPathString(actor), "SplitterClass")` also works on a live actor. Writing:
  `SetObjectValue(actor, "SplitterClass", "5")`.
- **Calling a function Blueprints cannot see:** `SetTimerByFunctionName(self, "OnRep_SplitterClass", 0.05)` runs any function of the object that has no
  parameters. Here it redraws the screen.
- **Is this the real device or the placement preview?** `GetBuiltActors(definition)` contains only built ones.
- **Data per device:** key from the position, `dist_<x>_<y>_<z>` with every value times 0.16 and rounded. The build grid has steps of 12.5 cm, so 0.16 gives whole
  steps; a factor such as 0.2 can land on .5 and round differently after loading. When the device is moved, the old key is cleared and a new one written.

### 7.6 Hiding items until a level

`unlock_level` greys a card out. To hide it completely the script takes the definitions out of the build catalog.

`BP_MegaPower_Script`: `bRunOnClients` on, `TickInterval` 1 s.

| Event | Function |
|---|---|
| `OnTick` | `MegaMenu` |
| `OnModStopped` | `MegaBack` |

`MegaMenu`:

```
pc      = GetPlayerController(0) as DCTPlayerController
catalog = pc.GetBuildMenu().GetCatalog()                 stop if not valid
stop if IsCompanyMenuOpen(hud) or pc.bShowMouseCursor    only while no menu is open
level   = GameState.GetProgression().GetLevel()

if level >= 12 and the first definition is missing in catalog.Entries:
    AddUnique all definitions;   pc.ClientSetHUD(class of the current HUD)
if level < 12 and it is there:
    RemoveItem all definitions;  pc.ClientSetHUD(class of the current HUD)
```

- **Why `ClientSetHUD`:** the company menu builds its list of cards once and then remembers positions in `Entries`. After a change it would show
  empty or wrong cards. Setting the HUD's own class again closes all windows and builds them new.
- **Why only with closed menus:** the reset would close the window in front of the player.
- **Why `MegaBack`:** the catalog is shared and stays in memory. It puts all definitions back when the mod stops.
- Keep `unlock_level` in the json as well: it is the real lock.
- Not tested: loading a save below the level in which such devices are already built.

---

## 8 Recipes

| I want to ... | Do this | Example |
|---|---|---|
| react to E | `InteractableComponent`, set `interactionOptions`, event `OnInteract` (runs on the server) | all |
| change the text at E | `SetPromptTexts(component, action, name)` | E-Scooter |
| show a state to everyone | replicated int, every machine compares it with the last value in `Tick` | Server Cube, Server Buddy |
| make something mobile buyable | a dock as buildable that spawns it | Server Buddy, E-Scooter |
| change a value without a setter | `SetObjectValue(object, "Property", "value")` | E-Scooter |
| read a value without a getter | `GetGameValue("asset:" + object path, "Property")` | Distributor |
| change global game values | `Mod/tweaks/*.json` | Distributor |
| store data | `SetModData` / `GetModData` with your mod id | Distributor |
| ask for a key | `WasInputKeyJustPressed` and `IsGameplayInputBlocked` | Server Buddy |
| offer a setting | `settings` in `mod.json`, `GetModSettingNumber` | Server Cube |
| hide an item | take it out of the catalog's `Entries` and reset the HUD | Mega Power |

---

## 9 Testing

In the editor: Play In Editor in `/Game/DCT/Maps/L_StarterDatacenter`. Do not save the level or other game assets afterwards.

- Keys: console command `Input.+key U`, some frames later `Input.-key U`. Pressing and releasing in the same frame does nothing. A held key is repeated.
- Pictures: `HighResShot 1280x720 filename=x` without menus, `Shot showui filename=x` with menus.
- To pick up a cable, aim at the socket itself. Plugging in also works on the body.
- Restart the editor once and check positions and values again: changes to inherited parts can be lost only then.

In the packaged game: `%LOCALAPPDATA%\AITycoon\Saved\Logs\DCTMods.log` must show `content of <Id> mounted` and `scripts started`.

Check at least: buy, place, use, move, sell (is the refund right?), save, load.

---

## 10 Pitfalls

| What you see | Reason | Solution |
|---|---|---|
| Holes in the model, grilles look broken | Faces point inwards; Blender shows both sides, Unreal does not | Recalculate normals; also check small closed boxes one by one |
| Cut-outs are filled | n-gons in the FBX | Triangulate before the export |
| Part lies at the world's origin | Component is Static | Set it to Movable |
| Part has no mesh in the game | Asset not saved before packaging | Save all, package again |
| Parts back in the old place after a restart | Changes to inherited components lost | Set them in the Construction Script after the parent's |
| Extra outlets do not work after loading | `outletPorts` is not saved | Fill it in `BeginPlay` too |
| `capacityKW` of a distributor changes nothing | The limit is `SplitterClass` | Use the splitter steps |
| Too much money back when selling | Own refund on top of the game's | Remove your own |
| Empty or wrong cards in the build menu | `Entries` changed after the menu was built | `ClientSetHUD` |
| Player stays fast | Speeds not restored | Restore in `EndPlay` too |
| Cannot aim at an object attached to the player | The trace ignores it | Helper actor that is not attached |
| Own function does nothing, another one runs | Same name as an engine function or as a function in another Blueprint of the mod (when graphs are written as text) | Give functions a prefix (`Bud...`, `Scx...`, `Dist...`) |
| Packaging ends with a copy error | The game is running | Close the game |
