// DCT ModKit native hooks: lets DLLs of mods replace functions of the game in the running process.
//
// Three kinds, all removable:
//   inline   the start of a function jumps to the mod's function (MinHook); found by address or by a unique pattern
//   vtable   one slot of a class's table of virtual functions points to the mod's function; only data changes
// The mod gets the original function back and calls it to keep the game's behaviour.
//
// Every hook has an owner (the mod id) and a name. A place can have one hook only; a second one is refused with the
// name of the first. Places with code patches or longer cables are refused too, and the other way round.
//
// Hooks can also post events for Lua: dctmk_event(name, data) from any thread; Lua fetches them with "events".
// The C API is in dctmk_hooks.h. Request commands (see dctmk_native.cpp): hooks, events, hook_remove, hook_remove_owner.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "third_party/minhook/include/MinHook.h"

// From dctmk_native.cpp.
std::string dctmk_find_unique(const char* pattern, uint8_t*& result);
bool dctmk_patch_overlaps(const uint8_t* p, size_t n, std::string& who);
std::string dctmk_rva(const uint8_t* p);
bool dctmk_in_code(const uint8_t* p, size_t n);
CRITICAL_SECTION& dctmk_lock();  // the one lock for code changes (recursive), so patches and hooks never race

namespace {

constexpr int kApiVersion = 1;
constexpr size_t kMaxEvents = 1000;
constexpr size_t kMaxEventText = 4096;
// Bytes an inline hook may change or copy: MinHook's hot-patch jump starts 5 bytes before the function, and the
// trampoline copies whole instructions that cover at least the first 5 bytes.
constexpr int kInlineBefore = 5, kInlineAfter = 20;

enum class Kind { Inline, Vtable };
struct Hook {
  std::string owner, name;
  Kind kind;
  void* target;    // inline: the function; vtable: the slot
  void* detour;
  void* original;  // what the mod calls
  std::vector<uint8_t> before;  // inline: the original bytes from target - kWindow to target + kWindow
};
constexpr size_t kWindow = 128;  // patterns up to this long still match a hooked place (see dctmk_hooked_bytes)

CRITICAL_SECTION g_event_lock;  // a leaf lock, hooks post events from any thread
std::vector<Hook> g_hooks;
bool g_mh_ready = false;
// Removed inline hooks are only switched off: a thread may still run in the trampoline. The place is freed for good
// when a new hook wants it.
std::vector<void*> g_parked;
struct Event { std::string name, data; };
std::deque<Event> g_events;
size_t g_dropped = 0;
thread_local std::string t_error;

struct Lock {
  CRITICAL_SECTION& c;
  explicit Lock(CRITICAL_SECTION& x) : c(x) { EnterCriticalSection(&c); }
  ~Lock() { LeaveCriticalSection(&c); }
};

int fail(const std::string& e) { t_error = e; return 0; }

bool good_id(const char* s) {
  if (!s || !*s || strlen(s) > 64) return false;
  for (const char* p = s; *p; ++p)
    if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-' || *p == '.'))
      return false;
  return true;
}

Hook* find(const char* owner, const char* name) {
  for (auto& h : g_hooks) if (h.owner == owner && h.name == name) return &h;
  return nullptr;
}

std::string who(const Hook& h) { return "'" + h.owner + "/" + h.name + "'"; }

// Range [lo, hi) that the hook changes or depends on.
void range(const Hook& h, const uint8_t*& lo, const uint8_t*& hi) {
  auto* t = static_cast<const uint8_t*>(h.target);
  if (h.kind == Kind::Inline) { lo = t - kInlineBefore; hi = t + kInlineAfter; }
  else { lo = t; hi = t + sizeof(void*); }
}

std::string check_common(const char* owner, const char* name, void* detour, void** original) {
  if (!good_id(owner)) return "bad owner (letters, digits, _ - . up to 64)";
  if (!good_id(name)) return "bad name (letters, digits, _ - . up to 64)";
  if (!detour) return "no detour function";
  if (!original) return "no place for the original function";
  if (find(owner, name)) return "a hook " + std::string(owner) + "/" + name + " already exists";
  return "";
}

const char* mh_text(MH_STATUS s) {
  switch (s) {
    case MH_ERROR_ALREADY_CREATED: return "already hooked";
    case MH_ERROR_NOT_EXECUTABLE: return "target is not executable code";
    case MH_ERROR_UNSUPPORTED_FUNCTION: return "the start of this function cannot be moved (too short or a jump into it)";
    case MH_ERROR_MEMORY_ALLOC: return "no free memory near the function";
    case MH_ERROR_MEMORY_PROTECT: return "could not change page protection";
    default: return MH_StatusToString(s);
  }
}

int hook_inline(const char* owner, const char* name, void* target, void* detour, void** original) {
  Lock l(dctmk_lock());
  std::string e = check_common(owner, name, detour, original);
  if (!e.empty()) return fail(e);
  auto* t = static_cast<uint8_t*>(target);
  if (!t || !dctmk_in_code(t, 1)) return fail("target is not in the game's code");
  std::string other;
  if (dctmk_patch_overlaps(t - kInlineBefore, kInlineBefore + kInlineAfter, other)) return fail("place is used by " + other);
  for (auto& h : g_hooks) {
    const uint8_t *lo, *hi;
    range(h, lo, hi);
    if (t - kInlineBefore < hi && lo < t + kInlineAfter) return fail("place is used by hook " + who(h));
  }
  if (!g_mh_ready) {
    MH_STATUS s = MH_Initialize();
    if (s != MH_OK && s != MH_ERROR_ALREADY_INITIALIZED) return fail(std::string("MinHook: ") + mh_text(s));
    g_mh_ready = true;
  }
  for (size_t i = 0; i < g_parked.size(); ++i)
    if (g_parked[i] == t) { MH_RemoveHook(t); g_parked.erase(g_parked.begin() + static_cast<long>(i)); break; }
  std::vector<uint8_t> before;
  for (uint8_t* p = t - kWindow; p < t + kWindow; ++p) before.push_back(dctmk_in_code(p, 1) ? *p : 0);
  void* orig = nullptr;
  MH_STATUS s = MH_CreateHook(t, detour, &orig);
  if (s != MH_OK) return fail(mh_text(s));
  *original = orig;  // set before the hook can run
  s = MH_EnableHook(t);
  if (s != MH_OK) { MH_RemoveHook(t); *original = nullptr; return fail(mh_text(s)); }
  g_hooks.push_back({owner, name, Kind::Inline, t, detour, orig, before});
  return 1;
}

int hook_vtable(const char* owner, const char* name, void* object, int slot, void* detour, void** original) {
  Lock l(dctmk_lock());
  std::string e = check_common(owner, name, detour, original);
  if (!e.empty()) return fail(e);
  if (!object) return fail("no object");
  if (slot < 0 || slot >= 1024) return fail("slot must be 0..1023");
  void** vtable = nullptr;
  MEMORY_BASIC_INFORMATION mbi;
  if (!VirtualQuery(object, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return fail("object is not readable");
  vtable = *static_cast<void***>(object);
  // The table is in the game's read-only data, the entry points into the game's code (or another hook).
  if (!VirtualQuery(vtable + slot, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || mbi.Type != MEM_IMAGE)
    return fail("the object has no table of virtual functions in the game");
  void** at = vtable + slot;
  for (auto& h : g_hooks) if (h.target == at) return fail("slot is used by hook " + who(h));
  void* old = *at;
  if (!dctmk_in_code(static_cast<uint8_t*>(old), 1)) return fail("slot " + std::to_string(slot) + " does not point into the game's code");
  *original = old;
  DWORD prot;
  if (!VirtualProtect(at, sizeof(void*), PAGE_READWRITE, &prot)) return fail("could not change page protection");
  InterlockedExchangePointer(at, detour);
  DWORD tmp;
  VirtualProtect(at, sizeof(void*), prot, &tmp);
  g_hooks.push_back({owner, name, Kind::Vtable, at, detour, old, {}});
  return 1;
}

std::string remove_at(size_t i) {
  Hook& h = g_hooks[i];
  if (h.kind == Kind::Inline) {
    MH_STATUS s = MH_DisableHook(h.target);
    if (s != MH_OK) return mh_text(s);
    g_parked.push_back(h.target);
  } else {
    void** at = static_cast<void**>(h.target);
    if (*at != h.detour) return "slot was changed by someone else, left as it is";
    DWORD prot, tmp;
    if (!VirtualProtect(at, sizeof(void*), PAGE_READWRITE, &prot)) return "could not change page protection";
    InterlockedExchangePointer(at, h.original);
    VirtualProtect(at, sizeof(void*), prot, &tmp);
  }
  g_hooks.erase(g_hooks.begin() + static_cast<long>(i));
  return "";
}

std::string hex(const std::string& s) {
  static const char* d = "0123456789abcdef";
  std::string r;
  for (unsigned char c : s) { r += d[c >> 4]; r += d[c & 15]; }
  return r;
}

}  // namespace

// ---- for dctmk_native.cpp ----

void dctmk_hooks_init() {
  InitializeCriticalSection(&g_event_lock);
}

bool dctmk_hook_overlaps(const uint8_t* p, size_t n, std::string& out) {
  Lock l(dctmk_lock());
  for (auto& h : g_hooks) {
    const uint8_t *lo, *hi;
    range(h, lo, hi);
    if (p < hi && lo < p + n) { out = "hook " + who(h); return true; }
  }
  return false;
}

// The original bytes around each inline hook, so that a pattern for a hooked place says who hooked it.
void dctmk_hooked_bytes(std::vector<std::pair<std::string, std::vector<uint8_t>>>& out) {
  Lock l(dctmk_lock());
  for (auto& h : g_hooks) if (h.kind == Kind::Inline) out.push_back({"hook " + who(h), h.before});
}

// hooks | events | hook_remove <owner> <name> | hook_remove_owner <owner> | hook_remove_all. Returns false if it is none of these.
bool dctmk_hooks_command(const std::vector<std::string>& a, std::string& msg, std::string& err) {
  if (a[0] == "hooks") {
    Lock l(dctmk_lock());
    msg = std::to_string(g_hooks.size());
    for (auto& h : g_hooks)
      msg += " " + h.owner + "/" + h.name + "=" + (h.kind == Kind::Inline ? "inline@" : "vtable@") +
             dctmk_rva(static_cast<uint8_t*>(h.target));
    return true;
  }
  if (a[0] == "events") {
    Lock l(g_event_lock);
    msg = std::to_string(g_dropped);
    for (auto& e : g_events) msg += " " + hex(e.name) + ":" + hex(e.data);
    g_events.clear();
    g_dropped = 0;
    return true;
  }
  if (a[0] == "hook_remove" && a.size() == 3) {
    Lock l(dctmk_lock());
    for (size_t i = 0; i < g_hooks.size(); ++i)
      if (g_hooks[i].owner == a[1] && g_hooks[i].name == a[2]) {
        err = remove_at(i);
        if (err.empty()) msg = "removed";
        return true;
      }
    err = "no such hook";
    return true;
  }
  if ((a[0] == "hook_remove_owner" && a.size() == 2) || a[0] == "hook_remove_all") {
    Lock l(dctmk_lock());
    size_t n = 0;
    for (size_t i = g_hooks.size(); i-- > 0;) {
      if (a[0] == "hook_remove_owner" && g_hooks[i].owner != a[1]) continue;
      std::string id = who(g_hooks[i]), e = remove_at(i);
      if (e.empty()) ++n; else err += (err.empty() ? "" : "; ") + id + ": " + e;
    }
    msg = std::to_string(n) + " removed";
    return true;
  }
  return false;
}

// ---- C API for DLLs of mods (dctmk_hooks.h) ----

extern "C" {

__declspec(dllexport) int dctmk_api_version(void) { return kApiVersion; }

__declspec(dllexport) const char* dctmk_last_error(void) { return t_error.c_str(); }

__declspec(dllexport) void* dctmk_find(const char* pattern) {
  uint8_t* hit = nullptr;
  std::string e = pattern ? dctmk_find_unique(pattern, hit) : "no pattern";
  if (!e.empty()) { t_error = e; return nullptr; }
  return hit;
}

__declspec(dllexport) int dctmk_hook_inline(const char* owner, const char* name, void* target, void* detour,
                                           void** original) {
  try { return hook_inline(owner, name, target, detour, original); } catch (...) { return fail("internal error"); }
}

__declspec(dllexport) int dctmk_hook_pattern(const char* owner, const char* name, const char* pattern, int offset,
                                            void* detour, void** original) {
  Lock l(dctmk_lock());
  std::string e = check_common(owner, name, detour, original);
  if (!e.empty()) return fail(e);
  uint8_t* hit = nullptr;
  e = pattern ? dctmk_find_unique(pattern, hit) : "no pattern";
  if (!e.empty()) return fail(e);
  return dctmk_hook_inline(owner, name, hit + offset, detour, original);
}

__declspec(dllexport) int dctmk_hook_vtable(const char* owner, const char* name, void* object, int slot, void* detour,
                                           void** original) {
  try { return hook_vtable(owner, name, object, slot, detour, original); } catch (...) { return fail("internal error"); }
}

__declspec(dllexport) int dctmk_hook_remove(const char* owner, const char* name) {
  Lock l(dctmk_lock());
  for (size_t i = 0; i < g_hooks.size(); ++i)
    if (owner && name && g_hooks[i].owner == owner && g_hooks[i].name == name) {
      std::string e = remove_at(i);
      return e.empty() ? 1 : fail(e);
    }
  return fail("no such hook");
}

__declspec(dllexport) void dctmk_event(const char* name, const char* data) {
  if (!good_id(name)) return;
  try {
    Lock l(g_event_lock);
    if (g_events.size() >= kMaxEvents) { g_events.pop_front(); ++g_dropped; }
    std::string d = data ? data : "";
    if (d.size() > kMaxEventText) d.resize(kMaxEventText);
    g_events.push_back({name, d});
  } catch (...) {}
}

}  // extern "C"
