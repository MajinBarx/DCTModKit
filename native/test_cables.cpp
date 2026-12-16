// Offline test of the cable length rule (cables_* commands of dctmk_native.dll).
//
// The game exe is mapped as an image (LoadLibraryExW + DONT_RESOLVE_DLL_REFERENCES: no game code runs, the file is
// never changed). A test build of the helper (DCTMK_TEST) searches and patches that mapping exactly as in the game,
// then the stubs are called with made-up routes and lengths.
// Usage: test_cables.exe <dctmk_native_test.dll> <AITycoon-Win64-Shipping.exe>
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static int (*run_)(void*);
static std::string dir;
static int fails = 0;

static std::string call(const std::string& req) {
  DeleteFileA((dir + "result.txt").c_str());
  { std::ofstream(dir + "request.txt", std::ios::binary) << req << "\n"; }
  run_(nullptr);
  std::stringstream s; s << std::ifstream(dir + "result.txt", std::ios::binary).rdbuf();
  std::string r = s.str();
  while (!r.empty() && (r.back() == '\n' || r.back() == '\r')) r.pop_back();
  return r;
}
static void check(const char* name, bool ok, const std::string& got = "") {
  printf("%s  %s  %s\n", ok ? "PASS" : "FAIL", name, got.c_str());
  if (!ok) ++fails;
}
static bool has(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }

// Thunks that set up the registers the game has at each place and call the stub (r8).
static const unsigned char kThunkP[] = {  // float f(route, float* value, stub): rsi = route, r15 = value
    0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE, 0x49, 0x89, 0xD7, 0x41, 0xFF, 0xD0,
    0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5E, 0xC3};
static const unsigned char kThunkV[] = {  // rsi = route, rax = value, xmm1 = 0; result xmm2
    0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCE, 0x48, 0x89, 0xD0, 0x0F, 0x57, 0xC9, 0x41, 0xFF, 0xD0,
    0x0F, 0x28, 0xC2, 0x48, 0x83, 0xC4, 0x20, 0x5E, 0xC3};
static const unsigned char kThunkH[] = {  // r14 = route, rcx = infrastructure object for the game's getter
    0x41, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x49, 0x89, 0xCE, 0x48, 0x89, 0xD1, 0x41, 0xFF, 0xD0,
    0x48, 0x83, 0xC4, 0x20, 0x41, 0x5E, 0xC3};
using Thunk = float (*)(void*, void*, void*);

struct FName { int index, number; };
struct Route {  // only the fields the stubs read: ComponentTags at +0x68 (data), +0x70 (count)
  unsigned char pad[0x68] = {};
  FName* tags = nullptr;
  int num = 0, max = 0;
};

int main(int argc, char** argv) {
  setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc < 3) { printf("usage: test_cables <dll> <game exe>\n"); return 2; }
  std::string dll = argv[1];
  dir = dll.substr(0, dll.find_last_of("\\/") + 1);
  wchar_t wexe[1024];
  MultiByteToWideChar(CP_UTF8, 0, argv[2], -1, wexe, 1024);
  if (GetFileAttributesW(wexe) == INVALID_FILE_ATTRIBUTES) { printf("SKIP  game exe not found: %s\n", argv[2]); return 0; }
  HMODULE game = LoadLibraryExW(wexe, nullptr, DONT_RESOLVE_DLL_REFERENCES);
  if (!game) { printf("FAIL  could not map the exe (%lu)\n", GetLastError()); return 1; }
  auto* base = reinterpret_cast<unsigned char*>(game);
  HMODULE m = LoadLibraryA(dll.c_str());
  run_ = m ? reinterpret_cast<int (*)(void*)>(GetProcAddress(m, "dctmk_run")) : nullptr;
  if (!run_) { printf("FAIL  load %lu\n", GetLastError()); return 1; }
  char buf[64];
  snprintf(buf, sizeof buf, "test_module\t%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(base)));
  check("use the mapped exe", has(call(buf), "\tok\t"));

  {  // Key presses for DCT.key (dctmk_keys.cpp); the test build scans only on test_keys.
    auto pending = reinterpret_cast<int (*)(void*)>(GetProcAddress(m, "dctmk_keys"));
    std::string r = call("keys_watch\t117,36,1");
    check("keys_watch", has(r, "keys_watch\tok\t3 keys") && pending && pending(nullptr) == 0, r);
    check("keys_watch bad list", has(call("keys_watch\t117,x"), "\terror\tbad key list"));
    check("keys_watch out of range", has(call("keys_watch\t300"), "\terror\t"));
    call("test_keys\t1\t0\t117");
    check("press waits", pending(nullptr) == 1);
    call("test_keys\t1\t0\t117");
    r = call("keys");
    check("held key once", has(r, "keys\tok\t1 117:0"), r);
    check("taken", pending(nullptr) == 0 && has(call("keys"), "keys\tok\t0"));
    call("test_keys\t1\t0\t0"); call("test_keys\t1\t0\t17,117");
    r = call("keys"); check("with Ctrl", has(r, "\tok\t1 117:1"), r);
    call("test_keys\t1\t0\t0"); call("test_keys\t1\t1\t36");
    r = call("keys"); check("short tap", has(r, "\tok\t1 36:0"), r);
    call("test_keys\t0\t0\t0"); call("test_keys\t0\t0\t36,16");
    r = call("keys"); check("game not in front: nothing", has(r, "\tok\t0"), r);
    call("test_keys\t1\t0\t36");
    r = call("keys_watch\t117"); r = call("keys");
    check("new list forgets old presses", has(r, "\tok\t0"), r);
    for (int i = 0; i < 70; ++i) { call("test_keys\t1\t0\t0"); call("test_keys\t1\t0\t117"); }
    r = call("keys"); check("at most 64 kept", has(r, "\tok\t64 "), r.substr(0, 20));
    call("keys_watch");
  }

  std::string r = call("cables_probe");
  check("probe finds the seven places unchanged", has(r, "\tok\tfound") && !has(r, "(ours)") && !has(r, "(foreign)"), r);
  struct Site { const char* key; unsigned long long rva; unsigned char orig[8]; size_t len; } sites[7] = {
      {"planner"}, {"planner_limit"}, {"check"}, {"display"}, {"aim"}, {"plug"}, {"info"}};
  for (auto& s : sites) {
    std::string k = std::string(" ") + s.key + "=exe+0x";
    size_t at = r.find(k);
    s.rva = at == std::string::npos ? 0 : strtoull(r.c_str() + at + k.size(), nullptr, 16);
    s.len = !strcmp(s.key, "check") ? 7 : 5;
    if (s.rva) memcpy(s.orig, base + s.rva, s.len);
  }
  check("all places have an address", sites[0].rva && sites[1].rva && sites[2].rva && sites[3].rva && sites[4].rva);
  check("aim is the place found by measuring", sites[4].rva == 0x4DEB2EC);
  check("plug and info are the places found by measuring", sites[5].rva == 0x4D774A0 && sites[6].rva == 0x4EFDE27);
  if (fails) return 1;

  r = call("cables_on\t777");
  check("on", has(r, "cables_on\tok\ton at"), r);
  if (fails) return 1;
  unsigned long long block = strtoull(call("test_block").c_str() + strlen("test_block\tok\t"), nullptr, 16);
  auto target = [&](const Site& s) { int rel; memcpy(&rel, base + s.rva + 1, 4); return reinterpret_cast<unsigned long long>(base + s.rva + 5 + rel); };
  check("planner calls stub P", base[sites[0].rva] == 0xE8 && target(sites[0]) == block);
  check("planner limit calls stub P", base[sites[1].rva] == 0xE8 && target(sites[1]) == block);
  check("check calls stub V, two nops", base[sites[2].rva] == 0xE8 && target(sites[2]) == block + 0x100 &&
                                            base[sites[2].rva + 5] == 0x90 && base[sites[2].rva + 6] == 0x90);
  check("display calls stub H", base[sites[3].rva] == 0xE8 && target(sites[3]) == block + 0x200);
  check("aim calls stub A", base[sites[4].rva] == 0xE8 && target(sites[4]) == block + 0x300);
  check("plug calls stub C, info stub D", target(sites[5]) == block + 0x500 && target(sites[6]) == block + 0x580);
  check("stubs are near the game", block && (block > (unsigned long long)base ? block - (unsigned long long)base : (unsigned long long)base - block) < 0x7FF00000ull);

  auto* code = static_cast<unsigned char*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
  memcpy(code, kThunkP, sizeof kThunkP);
  memcpy(code + 0x100, kThunkV, sizeof kThunkV);
  memcpy(code + 0x200, kThunkH, sizeof kThunkH);
  auto P = reinterpret_cast<Thunk>(code), V = reinterpret_cast<Thunk>(code + 0x100), H = reinterpret_cast<Thunk>(code + 0x200);
  void* sP = reinterpret_cast<void*>(block);
  void* sV = reinterpret_cast<void*>(block + 0x100);
  void* sH = reinterpret_cast<void*>(block + 0x200);

  FName tags[70] = {{5, 0}, {777, 61}};
  Route plain, marked, bare, many, odd;
  marked.tags = tags; marked.num = 2; marked.max = 2;
  FName only[1] = {{777, 0}};
  bare.tags = only; bare.num = 1;  // DCTMK_MaxCable without a number
  for (auto& t : tags) if (!t.index) t = {9, 0};
  many.tags = tags; many.num = 65;  // too many tags: not looked at
  FName big[1] = {{777, 1002}};
  odd.tags = big; odd.num = 1;
  float v;
  char line[128];
  auto eqf = [](float a, float b) { return a == b; };
  v = 2000; check("P: no tags, 20 m stays", eqf(P(&plain, &v, sP), 2000));
  v = 2000; float got = P(&marked, &v, sP);
  snprintf(line, sizeof line, "%g", got);
  check("P: tag DCTMK_MaxCable_60 -> 60 m", eqf(got, 6000), line);
  v = 7000; check("P: never shorter than the game's value", eqf(P(&marked, &v, sP), 7000));
  v = 0; check("P: 0 (no limit) stays", eqf(P(&marked, &v, sP), 0));
  v = 2000; check("P: no route, 20 m stays", eqf(P(nullptr, &v, sP), 2000));
  v = 2000; check("P: name without number is ignored", eqf(P(&bare, &v, sP), 2000));
  v = 2000; check("P: more than 1000 m is ignored", eqf(P(&odd, &v, sP), 2000));
  v = 2000; check("P: more than 64 tags are not read", eqf(P(&many, &v, sP), 2000));
  v = 2000; check("V: no tags", eqf(V(&plain, &v, sV), 2000));
  v = 2000; check("V: 60 m", eqf(V(&marked, &v, sV), 6000));
  v = 0; check("V: no limit stays", eqf(V(&marked, &v, sV), 0));
  struct { unsigned char pad[0x64]; float max; } catalog{};
  catalog.max = 2000;
  struct { unsigned char pad[0x130]; void* cat; } infra{};
  infra.cat = &catalog;
  check("H: game getter, 20 m", eqf(H(&plain, &infra, sH), 2000));
  check("H: 60 m for the marked device", eqf(H(&marked, &infra, sH), 6000));
  check("H: no route", eqf(H(nullptr, &infra, sH), 2000));
  catalog.max = 5000;
  check("H: a longer game value wins (LongerCables)", eqf(H(&plain, &infra, sH), 5000) && eqf(H(&marked, &infra, sH), 6000));

  // A (aim): rcx = infrastructure, rbp+0C8h = device aimed at, r13+968h = device whose input the cable comes from.
  // Devices carry the tag in AActor::Tags (+1E8h data, +1F0h count).
  {
    static const unsigned char kThunkA[] = {  // float f(infra, void** regs {rbp, r13}, stub)
        0x55, 0x41, 0x55, 0x48, 0x83, 0xEC, 0x28,  // push rbp, r13; sub rsp,28h
        0x48, 0x8B, 0x2A, 0x4C, 0x8B, 0x6A, 0x08,  // rbp = regs[0], r13 = regs[1]
        0x41, 0xFF, 0xD0,                          // call r8
        0x48, 0x83, 0xC4, 0x28, 0x41, 0x5D, 0x5D, 0xC3};
    memcpy(code + 0x300, kThunkA, sizeof kThunkA);
    auto A = reinterpret_cast<Thunk>(code + 0x300);
    void* sA = reinterpret_cast<void*>(block + 0x300);
    struct Device { unsigned char pad[0x1E8] = {}; FName* tags = nullptr; int num = 0, max = 0; };
    Device dmarked, dplain;
    dmarked.tags = tags + 0; dmarked.num = 2;
    FName t2[2] = {{5, 0}, {777, 61}};
    dmarked.tags = t2;
    alignas(16) static unsigned char frame[0x200], player[0x1000];
    void* regs[2] = {frame, player};
    auto at = [](unsigned char* p, size_t off, void* v) { memcpy(p + off, &v, sizeof v); };
    catalog.max = 2000;
    at(frame, 0xC8, &dplain); at(player, 0x968, nullptr);
    check("A: plain device, 20 m", eqf(A(&infra, regs, sA), 2000));
    at(frame, 0xC8, &dmarked);
    got = A(&infra, regs, sA);
    snprintf(line, sizeof line, "%g", got);
    check("A: aimed at a marked device, 60 m", eqf(got, 6000), line);
    at(frame, 0xC8, &dplain); at(player, 0x968, &dmarked);
    check("A: cable from a marked device's input, 60 m", eqf(A(&infra, regs, sA), 6000));
    at(frame, 0xC8, nullptr); at(player, 0x968, nullptr);
    check("A: nothing aimed at, 20 m", eqf(A(&infra, regs, sA), 2000));
    catalog.max = 0; at(frame, 0xC8, &dmarked);
    check("A: 0 (no limit) stays", eqf(A(&infra, regs, sA), 0));
    catalog.max = 7000;
    check("A: never shorter than the game's value", eqf(A(&infra, regs, sA), 7000));
    catalog.max = 2000;

    // C (plug, player in rbp) and D (info, player in rsi): the larger of the game's value and the cable in hand.
    static const unsigned char kThunkD[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xD6, 0x41, 0xFF, 0xD0,
                                            0x48, 0x83, 0xC4, 0x20, 0x5E, 0xC3};  // rsi = rdx
    memcpy(code + 0x400, kThunkD, sizeof kThunkD);
    auto D = reinterpret_cast<Thunk>(code + 0x400);
    void* sC = reinterpret_cast<void*>(block + 0x500);
    void* sD = reinterpret_cast<void*>(block + 0x580);
    alignas(16) static unsigned char hand[0x1000];
    float lim = 6000;
    memcpy(hand + 0x5C0, &lim, 4);
    void* pregs[2] = {player, nullptr};
    at(player, 0x838, hand);
    got = A(&infra, pregs, sC);
    snprintf(line, sizeof line, "%g", got);
    check("C: cable in hand with 60 m", eqf(got, 6000), line);
    check("D: cable in hand with 60 m", eqf(D(&infra, player, sD), 6000));
    at(player, 0x838, nullptr);
    check("C: no cable in hand, 20 m", eqf(A(&infra, pregs, sC), 2000));
    check("D: no cable in hand, 20 m", eqf(D(&infra, player, sD), 2000));
    at(player, 0x838, hand);
    lim = 1000; memcpy(hand + 0x5C0, &lim, 4);
    check("C, D: never shorter than the game's value", eqf(A(&infra, pregs, sC), 2000) && eqf(D(&infra, player, sD), 2000));
    catalog.max = 0; lim = 6000; memcpy(hand + 0x5C0, &lim, 4);
    check("C, D: 0 (no limit) stays", eqf(A(&infra, pregs, sC), 0) && eqf(D(&infra, player, sD), 0));
    catalog.max = 2000;
  }

  r = call("cables_on\t778");
  check("on again with another name", has(r, "\tok\t"), r);
  v = 2000; check("P: the old name does nothing now", eqf(P(&marked, &v, sP), 2000));
  call("cables_on\t777");

  for (DWORD64 pc : {block + 3, block + 0x105, block + 0x210}) {
    DWORD64 img = 0;
    auto* f = RtlLookupFunctionEntry(pc, &img, nullptr);
    snprintf(line, sizeof line, "pc block+0x%llx", static_cast<unsigned long long>(pc - block));
    check("unwind data for the stub", f && img == block, line);
  }

  r = call("cables_off");
  bool restored = true;
  for (auto& s : sites) restored = restored && !memcmp(base + s.rva, s.orig, s.len);
  check("off restores every byte", has(r, "\tok\toff, 7 places restored") && restored, r);
  r = call("cables_off");
  check("off twice", has(r, "\tok\toff, 0"), r);
  r = call("cables_on\t777");
  check("on again", has(r, "\tok\ton at"), r);
  call("cables_off");

  // Someone else changed a place: nothing is written.
  DWORD old;
  VirtualProtect(base + sites[2].rva, 8, PAGE_EXECUTE_READWRITE, &old);
  base[sites[2].rva] = 0xCC;
  r = call("cables_on\t777");
  bool untouched = !memcmp(base + sites[0].rva, sites[0].orig, 5) && !memcmp(base + sites[3].rva, sites[3].orig, 5);
  check("a changed place: refused, nothing written", has(r, "\terror\t") && has(r, "someone else") && untouched, r);
  base[sites[2].rva] = sites[2].orig[0];
  check("bad name index refused", has(call("cables_on\tabc"), "\terror\t"));

  printf("RESULT %s\n", fails ? "FAILED" : "all passed");
  return fails ? 1 : 0;
}
