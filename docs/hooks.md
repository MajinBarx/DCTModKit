# Native hooks (experimental)

A DLL of your mod can take over a function of the game: every call of that function then runs your code first. Your
code calls the game's original function, so the game keeps working, and can look at or change the arguments and the
result. Needs `"min_modkit": "0.7.0"` and a [DLL mod](../README.md#dll-mods-dlldll-experimental).

Use native hooks only where Lua can't reach. Much of the game's logic, for example saving, cables and power, is C++ code
without reflection: `DCT.hook` doesn't see it. For reflected functions (`UFUNCTION`s), `DCT.hook` in Lua is simpler and
safer.

## Status

| Part | State |
|---|---|
| Inline hook (start of a function) | Works in game: `DCTServerRack:GetRackTier`, see ExampleHooks |
| vtable hook (virtual function of a class) | Works in game: `ProcessEvent` of a rack class |
| Events from the DLL to Lua (`DCT.on_native`) | Works in game |
| Removing hooks | Works in game |
| Co-op | Not tested |

## Two kinds of hooks

| Kind | What changes | Applies to | Good for |
|---|---|---|---|
| **inline** | The first bytes of the function jump to your function. Built on [MinHook](https://github.com/TsudaKageyu/minhook) | Every call of the function, from everywhere | Functions you find by a byte pattern or through a `UFunction` |
| **vtable** | One entry in a class's table of virtual functions points to your function. Only data changes, no code | Objects whose C++ class is exactly that class, not subclasses with their own table | Virtual functions such as `ProcessEvent`, `BeginPlay`, `Tick` |

Blueprint classes use the table of their C++ parent. A vtable hook through one `BP_DCT_ServerRackT4_C` object therefore
applies to all objects whose C++ class is `ADCTServerRack`, but not to `ADCTStorageRack`, which has its own table.

## The C API

Copy [`native/dctmk_hooks.h`](../native/dctmk_hooks.h) into your DLL project. It loads the functions from
`dctmk_native.dll`, which the ModKit loads before any DLL of a mod.

```cpp
#include "dctmk_hooks.h"

static dctmk_api dctmk;

// The original function, filled in by the ModKit. Same signature as the game's function.
using Fn = int (*)(void* self, int value);
static Fn original = nullptr;

static int detour(void* self, int value) {
  int result = original(self, value);       // the game's behaviour
  dctmk.event("my_event", "something happened");
  return result;
}

extern "C" __declspec(dllexport) const char* start(const char*) {
  if (!dctmk_hooks_load(&dctmk)) return "error: the ModKit has no native hooks (older than 0.7.0?)";
  if (!dctmk.hook_pattern("MyMod", "Something", "48 89 5C 24 ?? 57 48 83 EC 20 8B FA", 0,
                          (void*)detour, (void**)&original))
    return dctmk.last_error();               // for example "pattern not found (other game version?)"
  return "hooked";
}
```

| Function | Does |
|---|---|
| `hook_inline(owner, name, target, detour, &original)` | Hooks the function that starts at `target` |
| `hook_pattern(owner, name, pattern, offset, detour, &original)` | Hooks the function at the one match of `pattern` in the game's code, plus `offset` |
| `hook_vtable(owner, name, object, slot, detour, &original)` | Hooks entry `slot` of the table of `object`'s class |
| `hook_remove(owner, name)` | Takes the hook away |
| `find(pattern)` | Address of the one match of `pattern` in the game's code, or `NULL` |
| `event(name, text)` | Posts an event for Lua, from any thread |
| `last_error()` | Why the last call on this thread failed |
| `api_version()` | 1 |

All `hook_*` functions return 1 on success and 0 on failure. `original` is set before the hook goes on.

- `owner` is your mod id, `name` your name for the hook: English letters, digits, `_`, `-` and `.`, up to 64 each.
- Patterns are written like those of [code patches](../README.md#code-patches-patchesjson-experimental): hex bytes with
  `??` for any byte, at least 6 fixed bytes, exactly one match in the game's code.

## Rules

- **One hook per place.** A second hook on the same function or vtable entry is refused with the name of the first,
  for example `place is used by hook 'OtherMod/Save'`. So are hooks on the bytes of a code patch or of longer cables, and
  code patches on a hooked function. A pattern that matches a hooked function still finds it and reports the hook.
- **The detour runs on the game's thread for that call**, which may be a worker thread. Keep it short, always call the
  original unless you mean to replace the function, and never call Lua or UE4SS from it.
- **Tell Lua with events**, not with calls: `dctmk.event(name, text)` queues the event, Lua gets it on the game thread.
- **Exactly the game's signature.** A wrong signature crashes the game. Catch C++ exceptions in the detour.
- **Game updates.** After an update a pattern may be gone or a vtable slot may move. The hook call then fails and the
  game runs unchanged. Check the result and log `last_error()`.
- **Your DLL stays loaded** while the game runs. The ModKit never unloads DLLs of mods.
- **Restart of the Lua mods** (UE4SS): the ModKit removes all native hooks, and your `main.lua` runs again and hooks
  again. Don't keep an "already hooked" flag in your DLL; ask the API instead.
- **Co-op** is untested. A hook changes only the PC it runs on.

## Events in Lua

```lua
DCT.on_native("my_event", function(text)
  DCT.log("the DLL says: %s", text)
end)
```

- `DCT.on_native(name, fn)`: `fn(text)` runs on the game thread. The ModKit collects events every 100 ms, once a mod
  listens. At most 1000 wait at a time; older ones are dropped with one warning in the log.
- `DCT.native_hooks()`: the hooks that are on, as `{ { owner, name, kind = "inline"|"vtable", at = "exe+0x..." } }`, or
  `nil` and the reason.

## Finding a target

Hooking needs the address or a pattern of the function, and its exact signature.

**Through a reflected function.** Every native `UFUNCTION` has a pointer to its "exec" function, which the engine calls
for Blueprints, Lua and the network. Its signature is always `void (void* context, void* stack, void* result)`, and
after the original call `result` holds the return value. ExampleHooks finds this pointer by comparing two `UFunction`
objects of the same class: the pointer is at the same place in both and points into the game's code. Only the first
0x100 bytes count, because `UFunction` objects lie close together. Calls from the game's own C++ code go to the C++
function directly and don't pass the exec function.

**A virtual function.** Find the slot by its address: take an object of a class that does not override the function,
look for the address in that object's table, and use the same slot in your class. The UE4SS log names the address of
`ProcessEvent` ("ProcessEvent address 0x..."). Its signature is `void (void* self, void* function, void* params)`, and
an `AActor` has its own override in the same slot.

**By a pattern.** Find the function with a disassembler, and take enough bytes from its start that they match only
once. Use `??` for addresses and offsets inside the bytes, because they change with every game update. `find(pattern)`
tests a pattern without hooking.

UE4SS can write C++ headers of all reflected classes (`GenerateSDK()` in Lua, or its GUI). They name classes, fields and
`UFUNCTION`s, not the code inside, but they show where to look. Don't publish such a dump.

## Example

ExampleHooks hooks the exec function of `DCTServerRack:GetRackTier` and posts every result to Lua. Run `src\build.ps1`
in its folder (Visual Studio 2022 C++ Build Tools), then set `"enabled": true` in its `mod.json`. The log then shows
`hooked GetRackTier, native code at exe+0x...` and one line for the first call and every 100th.

## Players

Native hooks come only with DLL mods, and the same applies as for any DLL: only install mods from people you trust.
Ctrl+F9 and the UE4SS log show which DLLs are loaded. To keep a mod's hooks off, disable the mod in `load_order.txt`.
