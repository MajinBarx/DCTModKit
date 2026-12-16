# AI assistants in the game (MCP)

The ModKit comes with `dctmk_mcp.exe`, an [MCP](https://modelcontextprotocol.io) server. With it an AI assistant
such as Claude Code can look into the running game while you build a mod: read objects and their values, run Lua
code in the game, start your mod's tests and read the log.

It is a developer tool. **It is off** until you switch it on, and it only works on your own PC.

## Switching it on

1. Write `on` into `DCTMods/mcp.txt` (create the file).
2. Start the game. The log says `MCP bridge on`.
3. Tell your assistant where the server is. For Claude Code:

```powershell
claude mcp add dctmk -- "C:\Program Files (x86)\Steam\steamapps\common\DataCenter Tycoon\AITycoon\Binaries\Win64\ue4ss\Mods\DCTModKit\mcp\dctmk_mcp.exe"
```

Use your own game folder. `dctmk_mcp.exe --where` shows which game, mods folder and log it uses.

Without the `claude` command, put a `.mcp.json` into your project folder; Claude Code asks once whether to use it:

```json
{ "mcpServers": { "dctmk": { "type": "stdio", "command": "C:\\...\\DCTModKit\\mcp\\dctmk_mcp.exe" } } }
```

To switch it off, write `off` into `mcp.txt` (or delete it) and restart the game.

**Careful:** while it is on, every program on your PC that can write into `DCTMods/_mcp` can run code in the game,
and the assistant can change your running game, also your save once the game saves. Back up your saves, and switch
it off when you play normally. Since 0.8.3 the server gives `_mcp` rights for your own Windows account only (and the
system), so other accounts on the PC can't use the bridge; the folder `DCTMods` itself keeps the rights of the game
folder.

**Updating the ModKit:** your assistant keeps `dctmk_mcp.exe` running as long as it is open, also without the game,
and Windows does not let anyone replace or remove the ModKit folder while it runs. Close the assistant (or switch its
`dctmk` server off) before you update, repair or remove the ModKit. `install.ps1` stops with a message and changes
nothing while the server runs, and the DCT Launcher does not update or remove the ModKit while it runs either.

## Tools

| Tool | What it does |
|---|---|
| `game_status` | ModKit version, world, whether a save is loaded, every mod with its state, buildables and tests |
| `run_lua` | Runs Lua in the game, on the game thread, with the UE4SS functions and a `DCT` table. `print(...)` and `show(value)` collect output; the value of a single expression or of `return` is shown |
| `find_objects` | Objects of a class in the current world, e.g. `DCTServerRack` |
| `inspect_object` | Reflected properties of an object and their values. `first:DCTServerRack`, `DCTServerRack#3` or a full path |
| `run_tests` | Runs the tests of mods (see below) and reports PASS/FAIL |
| `read_log` | The last lines of `UE4SS.log`, optionally only lines with a word. Works without the game |

Only one request runs at a time, and the game waits while Lua code runs: keep it short. Lua code and tests stop with
"time limit" after the wait of the request less a second (`timeout_seconds`, default 10), so a loop that never ends
does not hang the game. The limit counts Lua steps: one long call into the game itself is not stopped.

When the game is not running or the bridge is off, the tools say so at once. A request the game can't read comes
back as "bad request" at once, too. Requests are at most 1 MB; `read_log` reads the last 8 MB of the log.

## Tests in your mod

```lua
DCT.test("every fiber switch has 14 outputs", function(check)
  for _, a in ipairs(DCT.placed("FiberSwitch")) do
    check.equal(DCT.ports.count(a), 14, DCT.get(a, "DeviceName"))
  end
end)
```

`check.ok(condition, message)`, `check.equal(got, want, message)` and `check.note(message)`. An error fails the test.
Tests only run when someone asks for them (`run_tests`), never by themselves.

## How it works

The server and the game talk through two files in `DCTMods/_mcp`: the server writes `request.json`, the ModKit
looks for it ten times a second and answers with `response.json`. Both are written to a `.tmp` file first and then
renamed. Nothing is sent over the network.
