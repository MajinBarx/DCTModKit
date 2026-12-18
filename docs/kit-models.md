# Kit mods: models from Blender

Part of the [cooked mods](cooked-mods.md) docs. How models made in Blender get into a kit mod and look and collide
right in the game. Everything here was used for Area Extension, Server Cube and E-Scooter and checked in game.

## Building models with Blender Python

Models can be made by hand or by a Python script that Blender runs without a window:

```
blender --background --factory-startup --python build_model.py -- <input> <output folder>
```

- Give absolute paths: Blender resolves relative output paths against the .blend file.
- A script makes the model reproducible: change a number, run it again, import again.
- One material per colour is enough for the game's low-poly look. Store the exact colour in a custom property of the
  material, so the import step can make matching material instances.

## Axes and scale

| | Blender | Unreal |
|---|---|---|
| Unit | 1 m | 100 cm |
| Axes (FBX export `axis_forward = -Z`, `axis_up = Y`) | x, y, z | x, -y, z |

- With that export setting nothing is mirrored and no faces need turning.
- If your script mirrors Y itself (Blender = x, -y, z of game coordinates), every face ends up inside out: run
  `bmesh.ops.reverse_faces` on the mesh before export. Symptom in game: walls you can see through from one side, a line
  trace hitting the underside of a roof.
- Put the mesh origin where the actor's origin should be: for a buildable on the floor at the bottom centre, for a door
  leaf at its hinge.

## Collision

- Simple collision comes from extra meshes named `UBX_<MeshName>_NN` (boxes) in the same FBX. Unreal turns each into a
  box and does not draw them.
- **A mesh imported without any `UBX_` box gets an automatic hull.** For a thin wall piece or door frame that hull
  can cover the whole wall and swallow aiming, cable traces and doorways. Rule: a mesh without `UBX_` boxes gets
  `NoCollision` on its component, or you give it boxes.
- For buildables: thin parts are hard to aim at. One box on the focus channel around the whole thing works better
  than many exact ones.
- Floors of your own that the player builds on must not lie higher than the game's floor plus 2 cm (placement may
  overlap 2 cm). A floor 3.5 cm up gave "Space is blocked" everywhere.

## Import into the kit

Ways:

- The editor's import dialog: drag the FBX into the content browser, into your `/<Id>/` folder.
- The editor's Python, `AssetImportTask` with `automated`, `replace_existing` and `save`. Run the full editor with
  `-ExecutePythonScript=<file>`: a `-run=pythonscript` commandlet does not mount mod plugins and fails with
  "... is not a valid package path".
- The Unreal MCP (see [tools](kit-tools.md)): `StaticMeshTools.import_file`. It refuses an existing asset: delete it first
  (`AssetTools.delete`), then set the mesh again everywhere it was used, the delete clears those references.

After every import:

- **Turn Nanite off** for low-poly flat-colour meshes. The importer turns it on, and the fallback mesh looks worse.
- **Save the new assets.** An import leaves them unsaved; a package without saving has no mesh, and in game every
  component that uses it is empty.
- Vertex colours: the MCP import drops them. Area Extension splits such a mesh by colour into material slots in
  Blender instead, with one material instance per colour.

## Materials

Without textures, material instances of engine materials give the game's look:

| Look | Parent | Parameter |
|---|---|---|
| Plain colour | `/Engine/BasicShapes/BasicShapeMaterial` | `Color` |
| Glowing | `/Engine/EngineMaterials/EmissiveMeshMaterial` | `Color` |
| Game low-poly (vertex colours) | the game's `M_DCT_LowPoly` | `Color`, `EmissiveStrength`, `Roughness`, `Metallic`, `Specular` |

- Make the instances in your mod folder, one per colour, and share them between meshes.
- After a re-import the mesh's slots point at new imported materials again; set them back to your instances.
- Skeletal meshes need materials with `used_with_skeletal_mesh`. Engine materials do not have it: copy them into your mod.

## Skeletal meshes (characters)

- Before export, scale mesh, armature and location keys by 100 and set the scene's `scale_length` to 0.01, so the bones
  come in with scale 1.
- Dots in bone names become `_` (`thigh.L` -> `thigh_L`).
- An Animation Blueprint with only the default slot plus `PlaySlotAnimationAsDynamicMontage` is enough to play clips from
  a Blueprint.

## Meshes made in the editor by script

GeometryScript can build a static mesh from your own data. The mesh needs a UV channel even with plain colour
materials, or the editor crashes with `Assertion failed: NumUVs > 0`.

## Parts of a model that change

Server Cube swaps its face: every eye and mouth shape is a small mesh with the cube's origin, and the Blueprint changes
the mesh of three components with `SetStaticMesh`. Cheaper and simpler than moving bones.

## Components added to a Blueprint

- A static mesh component that is attached to another component at run time must be **Movable**. A Static component
  cannot attach to a Movable root and stays at the world origin.
- On a Blueprint whose root is a native component of the game (for example a location), components added in the editor
  were not attached in the packaged game, even after setting the parent. Attach them in `BeginPlay`:
  `AttachComponentToComponent(component, GetRootComponent())` with the default rule Keep Relative.
