// DCT ModKit native hooks for DLLs of mods. Copy this file into your DLL project.
//
// The functions live in dctmk_native.dll, which the ModKit loads before any DLL of a mod. Call dctmk_hooks_load()
// once, then use the function pointers. Every call returns 1 on success and 0 on failure; dctmk.last_error() then
// says why. Hook from the game thread (for example in a function Lua calls with lib.call(...), lib from DCT.dll).
//
//   static int (*g_original)(void* self, int value);
//   static int my_detour(void* self, int value) { return g_original(self, value) * 2; }
//
//   dctmk_api dctmk;
//   if (dctmk_hooks_load(&dctmk) &&
//       dctmk.hook_pattern("MyMod", "Doubler", "48 89 5C 24 ?? 57 48 83 EC 20 8B FA", 0,
//                          (void*)my_detour, (void**)&g_original)) { ... }
//
// Rules
// - owner is your mod id, name is your name for the hook (letters, digits, _ - . up to 64 each).
// - A place has one hook only; a second hook there, or a code patch or longer cables on the same bytes, is refused.
// - The detour runs on whatever thread the game calls the function on. Keep it short, call the original, and do not
//   call Lua or UE4SS from it. To tell Lua something, call dctmk.event(name, text): Lua gets it on the game thread.
// - Patterns must match exactly once in the game's code, like code patches. After a game update a pattern may be
//   gone: the hook call then fails with "pattern not found" and the game runs unchanged.
// - vtable hooks change one slot of a class's table, so they apply to every object of exactly that class.
// - Your DLL must stay loaded while a hook is on (the ModKit never unloads DLLs of mods).
#pragma once
#include <windows.h>

typedef struct dctmk_api {
  int (*api_version)(void);
  const char* (*last_error)(void);
  // Address of the one place in the game's code that matches the pattern ("48 8B ?? 05"), or NULL.
  void* (*find)(const char* pattern);
  // Hooks the function that starts at target.
  int (*hook_inline)(const char* owner, const char* name, void* target, void* detour, void** original);
  // Hooks the function at (unique match of pattern) + offset.
  int (*hook_pattern)(const char* owner, const char* name, const char* pattern, int offset, void* detour,
                      void** original);
  // Hooks virtual function number slot of the object's class.
  int (*hook_vtable)(const char* owner, const char* name, void* object, int slot, void* detour, void** original);
  int (*hook_remove)(const char* owner, const char* name);
  // Posts an event for Lua (name: letters, digits, _ - . up to 64; text up to 4096 bytes). Any thread.
  void (*event)(const char* name, const char* text);
} dctmk_api;

static inline int dctmk_hooks_load(dctmk_api* api) {
  HMODULE m = GetModuleHandleW(L"dctmk_native.dll");
  if (!m) return 0;
#define DCTMK_GET(field, symbol) *(FARPROC*)&api->field = GetProcAddress(m, symbol); if (!api->field) return 0;
  DCTMK_GET(api_version, "dctmk_api_version")
  DCTMK_GET(last_error, "dctmk_last_error")
  DCTMK_GET(find, "dctmk_find")
  DCTMK_GET(hook_inline, "dctmk_hook_inline")
  DCTMK_GET(hook_pattern, "dctmk_hook_pattern")
  DCTMK_GET(hook_vtable, "dctmk_hook_vtable")
  DCTMK_GET(hook_remove, "dctmk_hook_remove")
  DCTMK_GET(event, "dctmk_event")
#undef DCTMK_GET
  return api->api_version() >= 1;
}
