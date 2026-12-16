// Key presses for DCT.key, without Lua on a second thread.
//
// UE4SS 4.0.0 runs RegisterKeyBind callbacks on its own thread, in the Lua state that hooks use on the
// game thread (UE4SS issue #1445), which can crash the game. Here a thread of this DLL asks Windows
// every 5 ms which of the watched keys went down while the game window is in front, like UE4SS does,
// and keeps the presses. Lua asks once a frame on the game thread:
//   dctmk_keys(true)  -> true if presses are waiting (a cheap call, no files)
//   "keys"            -> "vk:mods vk:mods ..." and forgets them; mods: 1 Ctrl, 2 Shift, 4 Alt
//   "keys_watch\t17,117,..." -> the keys to watch (replaces the list), starts the thread
#include <windows.h>
#include <cstdlib>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace {

CRITICAL_SECTION g_keys_lock;  // leaf lock: nothing else is locked while it is held
std::vector<int> g_watch;
bool g_down[256] = {};
std::deque<std::pair<int, int>> g_presses;
volatile LONG g_pending = 0;
HANDLE g_thread = nullptr;
const size_t kMaxPresses = 64;

struct KeysLock {
  KeysLock() { EnterCriticalSection(&g_keys_lock); }
  ~KeysLock() { LeaveCriticalSection(&g_keys_lock); }
};

bool game_in_front() {
  HWND w = GetForegroundWindow();
  DWORD pid = 0;
  if (w) GetWindowThreadProcessId(w, &pid);
  return pid == GetCurrentProcessId();
}

// One look at the keys. state(vk) works like GetAsyncKeyState: 0x8000 down, 1 pressed since the last look.
void scan(bool front, SHORT (*state)(int)) {
  KeysLock l;
  if (g_watch.empty()) return;
  int mods = 0;
  if (front) {
    if (state(VK_CONTROL) & 0x8000) mods |= 1;
    if (state(VK_SHIFT) & 0x8000) mods |= 2;
    if (state(VK_MENU) & 0x8000) mods |= 4;
  }
  for (int vk : g_watch) {
    SHORT s = front ? state(vk) : 0;
    bool down = (s & 0x8000) != 0;
    bool tapped = !down && (s & 1) && !g_down[vk];  // down and up again between two looks
    if ((down && !g_down[vk]) || tapped) {
      if (g_presses.size() >= kMaxPresses) g_presses.pop_front();
      g_presses.emplace_back(vk, mods);
      InterlockedExchange(&g_pending, 1);
    }
    g_down[vk] = down;
  }
}

DWORD WINAPI watcher(void*) {
  for (;;) {
    Sleep(5);
    scan(game_in_front(), [](int vk) { return GetAsyncKeyState(vk); });
  }
}

// "17,117" -> {17, 117}; false for anything else.
bool parse_list(const std::string& s, std::vector<int>& out) {
  size_t i = 0;
  while (i < s.size()) {
    char* end = nullptr;
    long v = strtol(s.c_str() + i, &end, 10);
    size_t j = static_cast<size_t>(end - s.c_str());
    if (j == i || v < 1 || v > 255) return false;
    out.push_back(static_cast<int>(v));
    if (j < s.size() && s[j] != ',') return false;
    i = j + 1;
  }
  return true;
}

#ifdef DCTMK_TEST
std::vector<int> g_fake;  // keys that are down in a test
bool g_fake_tap = false;
SHORT fake_state(int vk) {
  for (int k : g_fake)
    if (k == vk) return g_fake_tap ? 1 : static_cast<SHORT>(0x8000);
  return 0;
}
#endif

}  // namespace

void dctmk_keys_init() { InitializeCriticalSection(&g_keys_lock); }

bool dctmk_keys_command(const std::vector<std::string>& a, std::string& msg, std::string& err) {
  if (a[0] == "keys_watch" && a.size() <= 2) {
    std::vector<int> list;
    if (a.size() == 2 && !parse_list(a[1], list)) { err = "bad key list"; return true; }
    {
      KeysLock l;
      g_watch = list;
      g_presses.clear();
      InterlockedExchange(&g_pending, 0);
      // Keys that are down now count only after they were let go.
      for (int vk : list) g_down[vk] = game_in_front() && (GetAsyncKeyState(vk) & 0x8000);
    }
#ifndef DCTMK_TEST  // tests scan with test_keys only
    if (!g_thread) g_thread = CreateThread(nullptr, 0, watcher, nullptr, 0, nullptr);
    if (!g_thread) { err = "could not start the key thread"; return true; }
#endif
    msg = std::to_string(list.size()) + " keys";
    return true;
  }
  if (a[0] == "keys") {
    KeysLock l;
    msg = std::to_string(g_presses.size());
    for (auto& p : g_presses) msg += " " + std::to_string(p.first) + ":" + std::to_string(p.second);
    g_presses.clear();
    InterlockedExchange(&g_pending, 0);
    return true;
  }
#ifdef DCTMK_TEST
  if (a[0] == "test_keys" && a.size() == 4) {  // test_keys <front 0/1> <tap 0/1> <down keys or 0>
    g_fake.clear();
    if (a[3] != "0" && !parse_list(a[3], g_fake)) { err = "bad key list"; return true; }
    g_fake_tap = a[2] == "1";
    scan(a[1] == "1", fake_state);
    msg = "scanned";
    return true;
  }
#endif
  return false;
}

// Signature-compatible with lua_CFunction. Lua calls it with one argument (true): returning 1 hands that
// argument back, returning 0 gives nil. So Lua learns whether presses wait without reading a file.
extern "C" __declspec(dllexport) int dctmk_keys(void*) { return InterlockedCompareExchange(&g_pending, 0, 0) ? 1 : 0; }
