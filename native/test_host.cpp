// Offline test for dctmk_native.dll: patches a function of this test program.
#include <windows.h>
#pragma comment(lib, "user32.lib")
#include <cstdio>
#include <atomic>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#pragma section(".tcode", read, execute)
// mov eax,0x11223344 ; xor eax,0x55667788 ; ret
__declspec(allocate(".tcode")) extern const unsigned char target[] = {
    0xB8, 0x44, 0x33, 0x22, 0x11, 0x35, 0x88, 0x77, 0x66, 0x55, 0xC3, 0xCC};
__declspec(allocate(".tcode")) extern const unsigned char dup[] = {
    0xB9, 0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0xC3, 0xCC, 0xB9, 0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0xC3, 0xCC};

// mov eax,[rip+3] ; add eax,ecx ; ret ; dd 100   ->  f(x) = 100 + x, with a RIP-relative first instruction
__declspec(allocate(".tcode")) extern const unsigned char hookme[] = {
    0x8B, 0x05, 0x03, 0x00, 0x00, 0x00, 0x01, 0xC8, 0xC3, 0x64, 0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC};

struct Shape { virtual int sides() const { return 3; } virtual ~Shape() = default; };
static int (*g_orig)(int) = nullptr;
static int doubled(int x) { return g_orig(x) * 2; }
static int (*g_orig2)(int) = nullptr;
static int tripled(int x) { return g_orig2(x) * 3; }
static int (*g_vorig)(const Shape*) = nullptr;
static int more_sides(const Shape* s) { return g_vorig(s) + 10; }

__declspec(noinline) static int vcall(const Shape* x) { return x->sides(); }

static int (*run_)(void*);
static std::string dir;
static int fails = 0;

static std::string call(const std::string& req) {
  DeleteFileA((dir + "result.txt").c_str());
  { std::ofstream(dir + "request.txt", std::ios::binary) << req; }
  run_(nullptr);
  std::stringstream s; s << std::ifstream(dir + "result.txt", std::ios::binary).rdbuf();
  return s.str();
}
static void check(const char* name, bool ok, const std::string& got = "") {
  printf("%s  %s  %s\n", ok ? "PASS" : "FAIL", name, got.c_str());
  if (!ok) ++fails;
}
static bool has(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }

// Text on the clipboard, or nullopt-like "\x01" when there is none.
static std::wstring clipboard_text() {
  std::wstring r = L"\x01";
  if (!OpenClipboard(nullptr)) return r;
  if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
    if (const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h))) { r = p; GlobalUnlock(h); }
  }
  CloseClipboard();
  return r;
}

static void put_clipboard(const std::wstring& w) {
  HWND owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
  if (!owner || !OpenClipboard(owner)) { if (owner) DestroyWindow(owner); return; }
  EmptyClipboard();
  size_t bytes = (w.size() + 1) * sizeof(wchar_t);
  if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
    memcpy(GlobalLock(mem), w.c_str(), bytes);
    GlobalUnlock(mem);
    if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
  }
  CloseClipboard();
  DestroyWindow(owner);
}

int main(int argc, char** argv) {
  std::string dll = argv[1];
  dir = dll.substr(0, dll.find_last_of("\\/") + 1);
  HMODULE m = LoadLibraryA(dll.c_str());
  run_ = m ? reinterpret_cast<int (*)(void*)>(GetProcAddress(m, "dctmk_run")) : nullptr;
  if (!run_) { printf("FAIL load %lu\n", GetLastError()); return 1; }
  auto fn = reinterpret_cast<int (*)()>(const_cast<unsigned char*>(target));
  const int A = 0x11223344 ^ 0x55667788, B = 0x11223345 ^ 0x55667788;
  const std::string find = "B8 44 33 ?? 11 35 88 77 66 55";
  std::string r;

  // DLLs of mods.
  const std::string d = dir + "dll_test";
  r = call("dll_hash\t" + d + "\n"); check("dll_hash", has(r, "\tok\t") && r.size() == d.size() + 4 + 64 + 1, r);
  const std::string hash = r.size() > 65 ? r.substr(r.size() - 65, 64) : "";
  r = call("dll_call\t" + d + "\tTestMod.dll\techo\t6869\n"); check("dll_call before loading", has(r, "not loaded"), r);
  r = call("dll_load\t" + d + "\tTestMod.dll\t" + std::string(64, '0') + "\n"); check("dll_load wrong checksum", has(r, "does not match") && !GetModuleHandleA("TestMod.dll"), r);
  r = call("dll_load\t" + d + "\t..\\TestMod.dll\t" + hash + "\n"); check("dll_load outside the folder", has(r, "bad path"), r);
  r = call("dll_load\t" + d + "\tTestMod.dll\t" + hash + "\n"); check("dll_load", has(r, "\tok\t"), r);
  r = call("dll_load\t" + d + "\tTestMod.dll\t" + hash + "\n"); check("dll_load again", has(r, "\tok\t"), r);
  r = call("dll_call\t" + d + "\tTestMod.dll\techo\t68090ac3bc\n"); check("dll_call text", has(r, "\tok\ts68090ac3bc\n"), r);
  r = call("dll_call\t" + d + "\tTestMod.dll\techo\t\n"); check("dll_call empty text", has(r, "\tok\ts\n"), r);
  r = call("dll_call\t" + d + "\tTestMod.dll\tnothing\t\n"); check("dll_call NULL", has(r, "\tok\tn\n"), r);
  r = call("dll_call\t" + d + "\tTestMod.dll\tfails\t\n"); check("dll_call exception", has(r, "threw an exception: on purpose"), r);
  r = call("dll_call\t" + d + "\tTestMod.dll\tmissing\t\n"); check("dll_call missing function", has(r, "no function 'missing'"), r);
  // Fixed example, also in the notes for other tools: B-Two.DLL = "{}", a.dll = "abc".
  const std::string v = dir + "hash_test";
  CreateDirectoryA(v.c_str(), nullptr);
  RemoveDirectoryA((v + "\\sub").c_str());
  { std::ofstream(v + "\\B-Two.DLL", std::ios::binary) << "{}"; std::ofstream(v + "\\a.dll", std::ios::binary) << "abc"; std::ofstream(v + "\\c.txt") << "x"; }
  r = call("dll_hash\t" + v + "\n"); check("dll_hash example", has(r, "\tok\t2ef2ab94da67a059eb8c719963283cffbd3f3e2945a0f8b414ea46a064a4114f\n"), r);
  CreateDirectoryA((v + "\\sub").c_str(), nullptr);
  r = call("dll_hash\t" + v + "\n"); check("dll_hash refuses folders", has(r, "not allowed"), r);
  r = call("dll_hash\t" + dir + "no_such_folder\n"); check("dll_hash missing folder", has(r, "no DLL found"), r);

  // Folders. The test folder has a name with an umlaut and one outside the Windows code page.
  std::string t = dir + "list_test";
  std::wstring w(t.begin(), t.end());
  r = call("mkdir\t" + t + "\n"); check("mkdir", has(r, "\tok\t"), r);
  r = call("mkdir\t" + t + "\n"); check("mkdir again", has(r, "\tok\t"), r);
  CreateDirectoryW((w + L"\\Beta").c_str(), nullptr); CreateDirectoryW((w + L"\\W\u00FCrfel").c_str(), nullptr);
  CreateDirectoryW((w + L"\\\u65E5\u672C").c_str(), nullptr);
  { std::ofstream(t + "\\a.json") << "x"; }
  r = call("list\tdir\t" + t + "\n");
  check("list folders", has(r, "Beta") && has(r, GetACP() == 1252 ? "W\xFCrfel" : "rfel") && (GetACP() == CP_UTF8 || has(r, "?")) && !has(r, "a.json"), r);
  r = call("list\tfile\t" + t + "\n"); check("list files", r == "file\tok\ta.json\n", r);
  r = call("list\tdir\t" + t + "\\W\xC3\xBCrfel\n"); check("list empty, UTF-8 path", r == "dir\tok\t\n", r);
  r = call("list\tdir\t" + t + "\\missing\n"); check("list missing folder", r == "dir\tok\t\n", r);
  r = call("list\tdir\t" + t + "\\a<b\n"); check("list bad path", has(r, "\terror\t"), r);

  r = call("selftest\n"); check("selftest", has(r, "\tok\t"), r);
  {
    std::wstring before = clipboard_text();             // the user's clipboard comes back afterwards
    r = call("clipboard\t{ \"target\": \"settings:X\", \"set\": { \"W\xC3\xBCrfel\": 1.5 } }\n");
    check("clipboard", has(r, "clipboard\tok\t") && clipboard_text() == L"{ \"target\": \"settings:X\", \"set\": { \"W\u00fcrfel\": 1.5 } }", r);
    if (before != L"\x01") put_clipboard(before);
  }
  r = call("probe\tp\t" + find + "\n"); check("probe", has(r, "found once") && fn() == A, r);
  r = call("apply\tx\t1\t" + find + "\t45\t46\n"); check("wrong expect refused", has(r, "differ from") && fn() == A, r);
  r = call("apply\tx\t0\tB9 DE AD BE EF 01\tB9\tB8\n"); check("ambiguous refused", has(r, "not unique"), r);
  r = call("apply\tx\t0\tB8 44 33 ?? ?? ??\tB8\tB9\n"); check("short pattern refused", has(r, "at least"), r);
  r = call("apply\tx\t0\tB8 44 33 22 11 35 99 77 66 55\tB8\tB9\n"); check("not found", has(r, "not found"), r);
  r = call("apply\tx\t9\t" + find + "\t55 C3\t55 C3\n"); check("outside pattern refused", has(r, "inside"), r);
  r = call("apply\tx\t-1\t" + find + "\t55\t55\n"); check("negative offset refused", has(r, "inside"), r);
  r = call("apply\tx\t1\t" + find + "\t44\t45 00\n"); check("length mismatch refused", has(r, "length"), r);
  r = call("apply\tx\t1\t" + find + "\tZZ\t45\n"); check("bad hex refused", has(r, "bad 'expect'"), r);
  r = call("apply\ta\t1\t" + find + "\t44\t45\n"); check("apply", has(r, "\tok\t") && fn() == B, r);
  r = call("apply\ta\t1\t" + find + "\t44\t45\n"); check("apply twice", has(r, "already active") && fn() == B, r);
  r = call("apply\tb\t1\tB8 45 33 22 11 35 88\t45\t46\n"); check("overlap refused", has(r, "overlaps") && fn() == B, r);
  r = call("revert\ta\n"); check("revert", has(r, "restored at") && fn() == A, r);
  r = call("revert\ta\n"); check("revert twice", has(r, "not active"), r);
  r = call("apply\ta\t1\t" + find + "\t44\t45\nrevert_all\n"); check("revert_all", has(r, "1 restored") && fn() == A, r);
  MEMORY_BASIC_INFORMATION mbi; VirtualQuery(target, &mbi, sizeof mbi);
  check("page protection restored", mbi.Protect == PAGE_EXECUTE_READ);

  // Patch repeatedly while other threads run the code and use the heap.
  std::atomic<bool> stop{false}; std::atomic<long> bad{0}, calls{0};
  std::vector<std::thread> ts;
  for (int i = 0; i < 8; ++i) ts.emplace_back([&] {
    while (!stop) { int v = fn(); if (v != A && v != B) ++bad; delete[] new char[64 + (calls++ % 999)]; }
  });
  bool ok = true;
  for (int i = 0; i < 100; ++i)
    ok &= has(call("apply\ta\t1\t" + find + "\t44\t45\n"), "\tok\t") && has(call("revert\ta\n"), "\tok\t");
  stop = true; for (auto& t : ts) t.join();
  check("100x under load", ok && bad == 0 && fn() == A, std::to_string(calls.load()) + " calls");
  // Native hooks.
  {
    using F = int (*)(int);
    using HookInline = int (*)(const char*, const char*, void*, void*, void**);
    using HookPattern = int (*)(const char*, const char*, const char*, int, void*, void**);
    using HookVtable = int (*)(const char*, const char*, void*, int, void*, void**);
    using Remove = int (*)(const char*, const char*);
    using Err = const char* (*)();
    using Find = void* (*)(const char*);
    using Ev = void (*)(const char*, const char*);
    auto ver = reinterpret_cast<int (*)()>(GetProcAddress(m, "dctmk_api_version"));
    auto hi = reinterpret_cast<HookInline>(GetProcAddress(m, "dctmk_hook_inline"));
    auto hp = reinterpret_cast<HookPattern>(GetProcAddress(m, "dctmk_hook_pattern"));
    auto hv = reinterpret_cast<HookVtable>(GetProcAddress(m, "dctmk_hook_vtable"));
    auto rm = reinterpret_cast<Remove>(GetProcAddress(m, "dctmk_hook_remove"));
    auto err = reinterpret_cast<Err>(GetProcAddress(m, "dctmk_last_error"));
    auto findp = reinterpret_cast<Find>(GetProcAddress(m, "dctmk_find"));
    auto ev = reinterpret_cast<Ev>(GetProcAddress(m, "dctmk_event"));
    check("hook API exported", ver && hi && hp && hv && rm && err && findp && ev && ver() == 1);
    volatile F f = reinterpret_cast<F>(const_cast<unsigned char*>(hookme));
    const char* pat = "8B 05 03 00 00 00 01 C8 C3 64";
    check("find", findp(pat) == hookme && findp("8B 05 03 00 00 00 01 C8 C3 65") == nullptr && has(err(), "not found"), err());
    check("unhooked", f(5) == 105);
    int ok = hp("ModA", "Double", pat, 0, reinterpret_cast<void*>(&doubled), reinterpret_cast<void**>(&g_orig));
    check("hook_pattern", ok == 1 && f(5) == 210, std::to_string(f(5)) + " " + err());
    r = call("hooks\n"); check("hooks list", has(r, "hooks\tok\t1 ModA/Double=inline@"), r);
    ok = hp("ModB", "Triple", pat, 0, reinterpret_cast<void*>(&tripled), reinterpret_cast<void**>(&g_orig2));
    check("second hook on the same place refused", ok == 0 && has(err(), "ModA/Double") && f(5) == 210, err());
    ok = hp("ModA", "Double", pat, 0, reinterpret_cast<void*>(&tripled), reinterpret_cast<void**>(&g_orig2));
    check("same name refused", ok == 0 && has(err(), "already exists"), err());
    ok = hp("bad name", "x", pat, 0, reinterpret_cast<void*>(&tripled), reinterpret_cast<void**>(&g_orig2));
    check("bad owner refused", ok == 0 && has(err(), "bad owner"), err());
    ok = hi("ModB", "Stack", &ok, reinterpret_cast<void*>(&tripled), reinterpret_cast<void**>(&g_orig2));
    check("target outside the code refused", ok == 0 && has(err(), "not in the game's code"), err());
    r = call("apply\tp\t0\t8B 05 03 00 00 00 01 C8\t01 C8\t01 C8\n");
    check("code patch on a hooked place refused", has(r, "\terror\tplace is used by hook 'ModA/Double'"), r);
    r = call("hook_remove\tModA\tDouble\n"); check("hook_remove", has(r, "\tok\tremoved") && f(5) == 105, r);
    r = call("hook_remove\tModA\tDouble\n"); check("hook_remove twice", has(r, "no such hook"), r);
    ok = hp("ModB", "Triple", pat, 0, reinterpret_cast<void*>(&tripled), reinterpret_cast<void**>(&g_orig2));
    check("hook again after removing", ok == 1 && f(5) == 315, err());
    check("remove via API", rm("ModB", "Triple") == 1 && f(5) == 105 && rm("ModB", "Triple") == 0);
    r = call("apply\tp\t1\t" + find + "\t44\t45\n");
    ok = hi("ModA", "OnPatch", const_cast<unsigned char*>(target), reinterpret_cast<void*>(&tripled), reinterpret_cast<void**>(&g_orig2));
    check("hook on a code patch refused", has(r, "\tok\t") && ok == 0 && has(err(), "code patch 'p'"), err());
    call("revert\tp\n");

    // vtable
    Shape* s = new Shape();
    check("vtable before", vcall(s) == 3);
    ok = hv("ModV", "Sides", s, 0, reinterpret_cast<void*>(&more_sides), reinterpret_cast<void**>(&g_vorig));
    check("hook_vtable", ok == 1 && vcall(s) == 13, err());
    Shape* s2 = new Shape();
    check("vtable hook applies to every object of the class", vcall(s2) == 13);
    ok = hv("ModW", "Sides", s, 0, reinterpret_cast<void*>(&more_sides), reinterpret_cast<void**>(&g_vorig));
    check("second vtable hook on the slot refused", ok == 0 && has(err(), "ModV/Sides"), err());
    struct { void* vtable = nullptr; } notobj;
    ok = hv("ModV", "Bad", &notobj, 0, reinterpret_cast<void*>(&more_sides), reinterpret_cast<void**>(&g_vorig));
    check("object without vtable refused", ok == 0, err());
    r = call("hook_remove_owner\tModV\n"); check("hook_remove_owner", has(r, "1 removed") && vcall(s) == 3, r);
    ok = hv("ModV", "Sides", s, 0, reinterpret_cast<void*>(&more_sides), reinterpret_cast<void**>(&g_vorig));
    r = call("hook_remove_all\n"); check("hook_remove_all", ok == 1 && has(r, "hook_remove_all\tok\t1 removed") && vcall(s) == 3, r);
    delete s; delete s2;

    // events
    std::vector<std::thread> et;
    for (int i = 0; i < 4; ++i) et.emplace_back([&] { for (int k = 0; k < 300; ++k) ev("cable.plugged", "a\tb"); });
    for (auto& t : et) t.join();
    ev("bad name", "x");
    r = call("events\n");
    size_t n = 0; for (size_t p = 0; (p = r.find(" 6361626c652e706c7567676564:610962", p)) != std::string::npos; ++p) ++n;
    check("events", has(r, "events\tok\t200 ") && n == 1000, std::to_string(n));
    r = call("events\n"); check("events taken", r == "events\tok\t0\n", r);

    // Hook and unhook while 8 threads call the function.
    std::atomic<bool> stop2{false}; std::atomic<long> bad2{0}, calls2{0};
    std::vector<std::thread> ht;
    for (int i = 0; i < 8; ++i) ht.emplace_back([&] {
      while (!stop2) { int v = f(7); if (v != 107 && v != 214) ++bad2; ++calls2; }
    });
    bool hok = true;
    for (int i = 0; i < 50; ++i) {
      hok &= hp("ModL", "Load", pat, 0, reinterpret_cast<void*>(&doubled), reinterpret_cast<void**>(&g_orig)) == 1;
      Sleep(1);
      hok &= rm("ModL", "Load") == 1;
    }
    stop2 = true; for (auto& t : ht) t.join();
    check("hook 50x under load", hok && bad2 == 0 && f(7) == 107, std::to_string(calls2.load()) + " calls");
  }
  printf("%d failed\n", fails);
  return fails != 0;
}
