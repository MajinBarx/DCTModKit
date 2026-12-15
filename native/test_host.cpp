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
  printf("%d failed\n", fails);
  return fails != 0;
}
