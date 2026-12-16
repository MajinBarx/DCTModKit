// Example DLL for the DCT ModKit: hooks native code of the game (dctmk_hooks.h, needs ModKit 0.7.0).
//
// A reflected function (UFUNCTION) of the game has a pointer to its native code, the "exec" function the engine calls
// for Blueprints, Lua and the network. Lua passes the address of the UFunction object; this DLL finds that pointer in
// it and hooks the code. The detour calls the original and posts the result to Lua as an event.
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
void* g_target = nullptr;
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

// The one pointer to game code inside the UFunction object (its vtable is data, not code).
void* exec_of(void* ufunction, std::string& err) {
  void* found = nullptr;
  int n = 0;
  for (size_t off = 0x30; off < 0x200; off += 8) {
    void* p = *reinterpret_cast<void**>(static_cast<char*>(ufunction) + off);
    if (in_game_code(p)) { found = p; ++n; }
  }
  if (n != 1) { err = n ? "more than one code pointer in the UFunction" : "no native code (hooked by UE4SS?)"; return nullptr; }
  return found;
}

const char* answer(std::string s) {
  static std::string out;
  out = std::move(s);
  return out.c_str();
}

}  // namespace

// hook("<UFunction address in hex>") -> "hooked ..." or nullptr (Lua: nil). Lua reads the reason from the log.
DCT_EXPORT const char* hook(const char* text) {
  if (!g_loaded && !(g_loaded = dctmk_hooks_load(&g_dctmk) != 0)) return answer("error: the ModKit has no native hooks (older than 0.7.0?)");
  if (g_target) return answer("already hooked");
  void* ufunction = reinterpret_cast<void*>(strtoull(text, nullptr, 16));
  MEMORY_BASIC_INFORMATION mbi;
  if (!ufunction || !VirtualQuery(ufunction, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return answer("error: bad address");
  std::string err;
  void* exec = exec_of(ufunction, err);
  if (!exec) return answer("error: " + err);
  if (!g_dctmk.hook_inline("ExampleHooks", "GetRackTier", exec, reinterpret_cast<void*>(&detour),
                           reinterpret_cast<void**>(&g_original)))
    return answer(std::string("error: ") + g_dctmk.last_error());
  g_target = exec;
  char buf[96];
  snprintf(buf, sizeof buf, "hooked GetRackTier, native code at exe+0x%llX",
           static_cast<unsigned long long>(static_cast<char*>(exec) - reinterpret_cast<char*>(GetModuleHandleW(nullptr))));
  return answer(buf);
}

DCT_EXPORT const char* unhook(const char*) {
  if (!g_target) return answer("not hooked");
  if (!g_dctmk.hook_remove("ExampleHooks", "GetRackTier")) return answer(std::string("error: ") + g_dctmk.last_error());
  g_target = nullptr;
  return answer("removed");
}

DCT_EXPORT const char* calls(const char*) { return answer(std::to_string(g_calls)); }
