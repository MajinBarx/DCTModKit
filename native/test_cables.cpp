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

  std::string r = call("cables_probe");
  check("probe finds the four places unchanged", has(r, "\tok\tfound") && !has(r, "(ours)") && !has(r, "(foreign)"), r);
  struct Site { const char* key; unsigned long long rva; unsigned char orig[8]; size_t len; } sites[4] = {
      {"planner"}, {"planner_limit"}, {"check"}, {"display"}};
  for (auto& s : sites) {
    std::string k = std::string(" ") + s.key + "=exe+0x";
    size_t at = r.find(k);
    s.rva = at == std::string::npos ? 0 : strtoull(r.c_str() + at + k.size(), nullptr, 16);
    s.len = !strcmp(s.key, "check") ? 7 : 5;
    if (s.rva) memcpy(s.orig, base + s.rva, s.len);
  }
  check("all places have an address", sites[0].rva && sites[1].rva && sites[2].rva && sites[3].rva);
  if (fails) return 1;

  r = call("cables_on\t777");
  check("on", has(r, "cables_on\tok\ton at"), r);
  unsigned long long block = strtoull(call("test_block").c_str() + strlen("test_block\tok\t"), nullptr, 16);
  auto target = [&](const Site& s) { int rel; memcpy(&rel, base + s.rva + 1, 4); return reinterpret_cast<unsigned long long>(base + s.rva + 5 + rel); };
  check("planner calls stub P", base[sites[0].rva] == 0xE8 && target(sites[0]) == block);
  check("planner limit calls stub P", base[sites[1].rva] == 0xE8 && target(sites[1]) == block);
  check("check calls stub V, two nops", base[sites[2].rva] == 0xE8 && target(sites[2]) == block + 0x100 &&
                                            base[sites[2].rva + 5] == 0x90 && base[sites[2].rva + 6] == 0x90);
  check("display calls stub H", base[sites[3].rva] == 0xE8 && target(sites[3]) == block + 0x200);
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
  check("off restores every byte", has(r, "\tok\toff, 4 places restored") && restored, r);
  r = call("cables_off");
  check("off twice", has(r, "\tok\toff, 0"), r);
  r = call("cables_on\t777");
  check("on again", has(r, "\tok\ton at"), r);
  // The trace finds the game's getter calls also while the hooks are on, and gives every byte back.
  r = call("cables_trace\ton");
  check("trace on with hooks on", has(r, "\tok\t6 of 6 calls traced"), r);
  {
    // Call the stub of the first traced site the way the game would: it must reach the getter and count.
    uint8_t* site = base + 0x4D683B6;
    int32_t rel;
    memcpy(&rel, site + 1, 4);
    auto stub = reinterpret_cast<float (*)(void*)>(site + 5 + rel);
    alignas(16) static uint8_t cat[0x100] = {};
    alignas(16) static uint8_t obj[0x200] = {};
    float want = 1234.5f;
    memcpy(cat + 0x64, &want, 4);
    *reinterpret_cast<void**>(obj + 0x130) = cat;
    float got = (site[0] == 0xE8) ? stub(obj) : -1.0f;
    check("a traced call reaches the getter", got == want, std::to_string(got));
    // The aim site's stub with its snapshot, called with the registers the game has there.
    uint8_t* aim = base + 0x4DEB2EC;
    memcpy(&rel, aim + 1, 4);
    static const uint8_t thunk_code[] = {
        0x53, 0x56, 0x57, 0x55, 0x41, 0x55, 0x48, 0x83, 0xEC, 0x20,        // push rbx,rsi,rdi,rbp,r13; sub rsp,20h
        0x48, 0x8B, 0x1A, 0x48, 0x8B, 0x72, 0x08, 0x4C, 0x8B, 0x6A, 0x10,  // rbx,rsi,r13 from [rdx]
        0x48, 0x8B, 0x6A, 0x18, 0x48, 0x8B, 0x7A, 0x20,                    // rbp,rdi
        0x41, 0xFF, 0xD0,                                                  // call r8
        0x48, 0x83, 0xC4, 0x20, 0x41, 0x5D, 0x5D, 0x5F, 0x5E, 0x5B, 0xC3}; // restore, ret
    auto* thunk = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    memcpy(thunk, thunk_code, sizeof thunk_code);
    alignas(16) static uint8_t frame[0x200] = {}, player[0x1000] = {}, carried[0x10] = {};
    *reinterpret_cast<void**>(frame + 0xC8) = reinterpret_cast<void*>(0x1111);
    *reinterpret_cast<void**>(player + 0x968) = reinterpret_cast<void*>(0x2222);
    *reinterpret_cast<void**>(carried) = reinterpret_cast<void*>(0x3333);
    void* regs[5] = {reinterpret_cast<void*>(0x4444), reinterpret_cast<void*>(0x5555), player, frame, carried};
    auto run = reinterpret_cast<float (*)(void*, void**, void*)>(thunk);
    float got2 = (aim[0] == 0xE8) ? run(obj, regs, aim + 5 + rel) : -1.0f;
    check("the aim stub reaches the getter", got2 == want, std::to_string(got2));
    r = call("cables_trace\treport");
    char snap[200];
    snprintf(snap, sizeof snap, "aim: rbx 4444 rsi 5555 player %llx hit 1111 input_owner 2222 carried 3333",
             reinterpret_cast<unsigned long long>(player));
    check("the aim snapshot", has(r, snap) && has(r, "exe+0x4DEB2EC calls 1 last"), r);
    VirtualFree(thunk, 0, MEM_RELEASE);
    r = call("cables_trace\treport");
    char addr[32];
    snprintf(addr, sizeof addr, "calls 1 last %llx", reinterpret_cast<unsigned long long>(obj));
    check("trace report counts it", has(r, ("exe+0x4D683B6 " + std::string(addr)).c_str()), r);
  }
  r = call("cables_trace\toff");
  check("trace off", has(r, "\tok\t6 calls restored"), r);
  call("cables_off");
  restored = true;
  for (auto& s : sites) restored = restored && !memcmp(base + s.rva, s.orig, s.len);
  check("after trace and off: every byte restored", restored);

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
