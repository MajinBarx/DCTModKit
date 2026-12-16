# Own 3D models

Placed objects can look different from the game's own models: the ModKit reads a Wavefront OBJ file from your mod and
draws it in place of the object's meshes. Needs `"min_modkit": "0.6.0"`.

## Status

| Part | State |
|---|---|
| Model on placed objects | Works in game |
| Model on the build ghost | Works in game |
| Colours from the `.mtl` file | Works in game |
| Showing and hiding groups | Works in game |
| `glow` materials (LEDs) | Coloured in game, not really glowing |
| Co-op | Not tested |

## The file

Export from Blender (or any other program) as **Wavefront OBJ** with its `.mtl` file:

- Y up and metres, as Blender writes it by default. The origin of the file is the origin of the object, usually the
  middle of its floor.
- Each material becomes one colour: its `Kd` value in the `.mtl` file. Textures are not used. Faces look flat, like the
  game's own low-poly models.
- Names of objects or groups (`o` / `g`) are the groups you can show and hide.
- Materials whose name starts with `glow` get the object's own LED material in their colour.
- At most 60,000 triangles.

```
MyMod/
  models/cabinet.obj
  models/cabinet.mtl
```

## For a new buildable

```json
{ "buildables": [ { "id": "FiberCabinet", "base": "NetworkSwitch8", "name": "Fiber cabinet",
    "model": { "file": "models/cabinet.obj", "keep": ["StatusLed"] } } ] }
```

| Field of `model` | Meaning |
|---|---|
| `file` | Required. The `.obj` file in the mod folder. `"model": "models/cabinet.obj"` is short for `{ "file": ... }` |
| `up` | `"y"` (default) or `"z"` if the file is Z-up |
| `scale` | Units of the file in centimetres. Default `100`: the file is in metres |
| `flip` | `true` if the model looks inside out |
| `keep` | Names of the object's own parts that stay visible, e.g. `["StatusLed", "Screen"]` |
| `move` | Moves the object's own parts so they fit the model. Needs `"min_modkit": "0.8.1"`, see below |
| `follow` | Groups of the model that move with a part of the object, e.g. `{ "service_door": "SvcHatch" }`. Needs `"min_modkit": "0.8.1"`, see below |
| `invisible` | Parts of the object that are no longer drawn but still work, e.g. `["SvcBay"]` when the model draws its own. Needs `"min_modkit": "0.8.1"` |

Placed objects and the ghost while placing show the model. The object's own meshes, its screen and its texts are hidden,
except those in `keep`. Cable sockets always stay visible, so cables can be plugged in; place the model so that they
sit on its surface. The sockets and the collision the player walks against stay those of the base.

For a model bigger than the base, add `"footprint": "model"` to the buildable (next to `model`, not inside it):
building then keeps the space of the model free, so nothing can be built into it. See the README.

### Moving parts to the model

A bigger model can cover the object's own screen or its repair parts. `move` puts them where the model needs them:

```json
"model": { "file": "models/NOX400.obj", "keep": ["StatusLed"],
  "move": { "Screen":     { "by": [18, 0, 0] },
            "ServiceKit": { "at": [60, -20, 5], "rot": [0, 90, 0], "scale": 1.5 } } }
```

| Field | Meaning |
|---|---|
| `by` | Moves the part by `[x, y, z]` cm from its own place. X is the object's front |
| `at` | Puts the part at `[x, y, z]` cm, relative to what it hangs on (for most parts the object itself). Not with `by` |
| `rot` | Turns the part to `[pitch, yaw, roll]` degrees |
| `scale` | Size of the part: one number or `[x, y, z]` |

The names are the names of the parts (components) of the object; `inspect_object` with the MCP server or the
Ctrl+F8 dump shows them. `ServiceKit` holds the repair parts of power devices, so it moves them all at once.
A moved part stays visible, as if it were in `keep`. The ModKit puts the parts back in place once a second, so also
after loading a save.

Cable sockets move the same way: `"InputPort"` is the input, `"CablePort"` the output of a transformer, switches have
`"Outlet1"`, `"Outlet2"`, ...; racks have `"DataPort"`, `"PowerPort"` and `"CoolingPort"` (0.8.3). The game lays a cable
to where the socket was when it built the cable, so after a socket moved the ModKit checks the cables into and out of
the object after 1, 3, 8 and 20 seconds and has the game lay any
cable again whose end is more than 15 cm from its socket. Tested with game build 27393617: a transformer's input moved
from 22 to 80 cm, the cable stays at the socket after saving and loading.

```json
"move": { "InputPort": { "at": [-50, 0, 80] }, "CablePort": { "at": [50, 0, 80] } }
```

### Doors that open: repair parts

Power devices are repaired through their own parts: the service hatch `SvcHatch`, the frame `SvcBay`, the breaker,
the fuses, the start button `SvcStartButton` and its lamp, all held by `ServiceKit`. The game shows and hides them,
and the player can only use the ones that are drawn where they can be aimed at, so a model never hides them.

To make a door of the model open with the hatch, give the door its own group in the OBJ file (`o service_door`) and
let it follow the hatch. The hatch turns on its hinge (by 110 degrees on the large transformer), so put the
`ServiceKit` where the hatch's hinge lies on the door's hinges:

```json
"model": { "file": "models/NOX400.obj",
  "move": { "ServiceKit": { "at": [10.5, 63, 40] } },
  "follow": { "service_door": "SvcHatch" },
  "invisible": ["SvcBay"] }
```

The group is fastened to the part where both are when the model is put on, so the hatch should be closed then; the
part it follows is no longer drawn, but the player still opens it. `invisible` does the same for parts that the
model draws itself. Parts that are not found are logged once, and their groups stay on the model.

## From Lua

```lua
local model = DCT.mesh.load("models/cabinet.obj")          -- at load time; errors if the file is bad
DCT.on("game_ready", function()
  for _, actor in ipairs(DCT.placed("FiberCabinet")) do
    local look = DCT.mesh.look_of(actor)                    -- the model a buildable gave it, or nil
    if look then look:show("door", false) end
  end
end)
```

| Function | |
|---|---|
| `DCT.mesh.load(file, opts)` | Reads an OBJ file of the mod. `opts`: `up`, `scale`, `flip` as above |
| `DCT.mesh.apply(actor, model, opts)` | Puts a model on any object and returns its look. `opts.keep`: parts that stay visible |
| `DCT.mesh.look_of(actor)` | The look of an object, or `nil` |
| `look:groups()` | Names of the groups |
| `look:show(group, on)` | Shows or hides a group |
| `look:remove()` | Removes the model and shows the object's own meshes again |

The game builds objects again when a save is loaded, so looks from `DCT.mesh.apply` are gone after a load. Apply them
again in `game_ready`. Models of new buildables come back by themselves.

## What is missing

- Real glow: the LED material of the game has only a colour value, so `glow` parts are coloured but don't shine.
- Collision and the build footprint of the model: placing and aiming use the shape of the base.
- Textures.
