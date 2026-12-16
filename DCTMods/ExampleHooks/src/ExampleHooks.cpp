// Example DLL for the DCT ModKit: hooks native code of the game (dctmk_hooks.h, needs ModKit 0.7.0).
//
// A reflected function (UFUNCTION) of the game has a pointer to its native code, the "exec" function the engine calls
// for Blueprints, Lua and the network. Lua passes the addresses of two UFunction objects of the same class; the pointer
// is at the same place in both and points into the game's code. This DLL hooks that code. The detour calls the
// original and posts the result to Lua as an event.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "dctmk_hooks.h"

#define DCT_EXPORT extern "C" __declspec(dllexport)

namespace {

dctmk_api g_dctmk;
bool g_loaded = false;
// UE's exec signature: void (UObject* Context, FFrame& Stack, void* Result)
using Exec = void (*)(void*, void*, void*);
Exec g_original = nullptr;
volatile LONG g_calls = 0;

void detour(void* context, void* stack, void* result) {
  g_original(context, stack, result);  // the game's behaviour stays the same
  InterlockedIncrement(&g_calls);
  char text[32];
  snprintf(text, sizeof text, "%d", result ? *static_cast<int32_t*>(result) : -1);
  g_dctmk.event("rack_tier", text);
}

// True if p points into executable code of the game's exe.
bool in_game_code(void* p) {
  MEMORY_BASIC_INFORMATION mbi;
  if (!p || !VirtualQuery(p, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return false;
  if (mbi.AllocationBase != GetModuleHandleW(nullptr)) return false;
  return (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

// The pointer to native code: at the same place in both UFunctions, into the game's code, different functions.
// Only the first 0x100 bytes: UFunction objects lie close together, further on is the next object.
void* exec_of(void* ufunction, void* other, std::string& err) {
  void* found = nullptr;
  int n = 0;
  for (size_t off = 0x30; off < 0x100; off += 8) {
    void* p = *reinterpret_cast<void**>(static_cast<char*>(ufunction) + off);
    void* q = *reinterpret_cast<void**>(static_cast<char*>(other) + off);
    if (p != q && in_game_code(p) && in_game_code(q)) { found = p; ++n; }
  }
  if (n != 1) { err = n ? "more than one place for native code in the UFunction" : "no native code (hooked by UE4SS?)"; return nullptr; }
  return found;
}

bool readable(void* p) {
  MEMORY_BASIC_INFORMATION mbi;
  return p && VirtualQuery(p, &mbi, sizeof mbi) && mbi.State == MEM_COMMIT;
}

const char* answer(std::string s) {
  static std::string out;
  out = std::move(s);
  return out.c_str();
}

}  // namespace

// hook("<UFunction to hook> <another UFunction of the same class>", addresses in hex) -> "hooked ..." or "error: ...".
DCT_EXPORT const char* hook(const char* text) {
  if (!g_loaded && !(g_loaded = dctmk_hooks_load(&g_dctmk) != 0)) return answer("error: the ModKit has no native hooks (older than 0.7.0?)");
  // No "already hooked" flag of our own: when UE4SS restarts the Lua mods, the ModKit removes all native hooks and main.lua calls hook() again.
  char* rest = nullptr;
  void* ufunction = reinterpret_cast<void*>(strtoull(text, &rest, 16));
  void* other = reinterpret_cast<void*>(strtoull(rest, nullptr, 16));
  if (!readable(ufunction) || !readable(other) || ufunction == other) return answer("error: bad addresses");
  std::string err;
  void* exec = exec_of(ufunction, other, err);
  if (!exec) return answer("error: " + err);
  if (!g_dctmk.hook_inline("ExampleHooks", "GetRackTier", exec, reinterpret_cast<void*>(&detour),
                           reinterpret_cast<void**>(&g_original)))
    return answer(std::string("error: ") + g_dctmk.last_error());
  char buf[96];
  snprintf(buf, sizeof buf, "hooked GetRackTier, native code at exe+0x%llX",
           static_cast<unsigned long long>(static_cast<char*>(exec) - reinterpret_cast<char*>(GetModuleHandleW(nullptr))));
  return answer(buf);
}

DCT_EXPORT const char* unhook(const char*) {
  if (!g_loaded) return answer("not hooked");
  if (!g_dctmk.hook_remove("ExampleHooks", "GetRackTier")) return answer(std::string("error: ") + g_dctmk.last_error());
  return answer("removed");
}

DCT_EXPORT const char* calls(const char*) { return answer(std::to_string(g_calls)); }
