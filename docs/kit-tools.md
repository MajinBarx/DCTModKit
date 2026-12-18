# Kit mods: tools for the editor

Part of the [cooked mods](cooked-mods.md) docs. Optional tools that made kit work faster: packaging from the
command line, and Epic's Unreal MCP so an AI assistant can build Blueprints in the editor.

## Packaging without the button

"Package mod" runs a DLC cook with Unreal's BuildCookRun. The same from PowerShell (adjust the two paths):

```powershell
$UE  = 'C:\Program Files\Epic Games\UE_5.8'
$Kit = 'C:\DCTModKit'
$Id  = 'MyMod'
& "$UE\Engine\Build\BatchFiles\RunUAT.bat" "-ScriptsForProject=$Kit\AITycoon.uproject" BuildCookRun `
  "-project=$Kit\AITycoon.uproject" -noP4 -platform=Win64 -clientconfig=Shipping -cook -stage -pak -iostore `
  "-DLCName=$Id" "-BasedOnReleaseVersion=1.0.3" -DLCIncludeEngineContent -DLCPakPluginFile -skipbuild `
  -nocompileeditor -nocompile -nocompileuat -unattended -utf8output "-stagingdirectory=$Kit\Saved\ModStaging\$Id" `
  "-unrealexe=$UE\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
```

Then copy like the button does, into `%LOCALAPPDATA%\AITycoon\Saved\Mods\<Id>\`:

- `Saved\ModStaging\<Id>\Windows\AITycoon\Plugins\Mods\<Id>\Content\Paks\Windows\*` to `Paks\Windows\`;
- `<Id>.uplugin` to the mod folder and to `Paks\Windows\`;
- everything in `Plugins\Mods\<Id>\Mod\`;
- and add `"modkit_release": "1.0.3"` to the copied `mod.json`, as the button does.

Save your assets first, close the game, and run one cook at a time (`-WaitForUATMutex` queues a second one).

## Unreal MCP (an AI assistant in the editor)

Unreal Engine 5.8 ships Epic's experimental plugins `ModelContextProtocol` and `EditorToolset`. Started with them, the
editor offers its tools to an MCP client such as Claude Code:

```
UnrealEditor.exe "<kit>\AITycoon.uproject" -EnablePlugins=ModelContextProtocol,EditorToolset,PythonScriptPlugin,EditorScriptingUtilities -ExecCmds="ModelContextProtocol.StartServer 8000"
```

and in the client's MCP config: `"unreal": { "type": "http", "url": "http://localhost:8000/mcp" }`.

Toolsets that were useful: `BlueprintTools` (create, read and write graphs in a text form, compile, add variables,
functions and events), `ObjectTools` (read and set properties), `ActorTools` (components), `AssetTools` (save, delete),
`StaticMeshTools` (import, collision), `LogsToolset` (the editor log).

Things to know:

- Property names are lower camel case as `list_properties` shows them (`staticMesh`, `capacityKW`, `actorClass`).
  Class defaults: `get_default_object`, then `set_properties`; components of a Blueprint are
  `<BP>_C:<Name>_GEN_VARIABLE`, native ones `Default__<BP>_C:<Name>`.
- Graph text: node names are the ones `read_graph_dsl` prints and `find_node_types` finds, but some printed names
  can't be written. A `|Parent:...` call can't be created. `bind` names are single use per scope. Event parameters keep
  their real names (`DeltaSeconds`). Writing an empty event does not delete old nodes: delete them first.
  `get_node_type_pins` leaves temporary nodes behind. Own functions named like engine functions get mixed up:
  give them a prefix.
- Imported assets stay unsaved: call `save_assets` before packaging.
- New mod folders are only mounted when the editor starts. A second editor on another port works
  (`ModelContextProtocol.StartServer 8001`), but an editor in the background runs at about 3 fps, so every call is slow.

## Testing in the editor

Play In Editor in the game level `/Game/DCT/Maps/L_StarterDatacenter` (an empty template level can hang on a dialog;
start the editor with `-unattended`). Keys can be pressed with the console commands `Input.+key W` / `Input.-key W`,
pictures taken with `HighResShot 1280x720 filename=x`. Load errors of single assets are only visible here, in the
Output Log and the Message Log, not in the game's mod log.
