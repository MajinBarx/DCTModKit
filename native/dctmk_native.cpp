// DCT ModKit native helper: lists folders, reversible in-memory code patches, and DLLs of mods.
//
// Loaded from Lua with package.loadlib(path, "dctmk_run"). It does not use the
// Lua API: Lua writes native/request.txt, calls dctmk_run, reads native/result.txt.
// Only the running process is changed, never a file of the game.
//
// Request, one command per line, fields separated by tabs:
//   apply   <id> <offset> <find> <expect> <replace>
//   probe   <id> <find>            (search only, changes nothing)
//   revert  <id>
//   revert_all
//   selftest                       (patches a private test page, not the game)
//   cables_probe                   (finds the places of the cable length rule, changes nothing)
//   cables_on <name index>         (longer cables at devices tagged DCTMK_MaxCable_<m> on the input route and the
//                                   device itself; name index of DCTMK_MaxCable)
//   cables_off
//   list    <dir|file> <path>      (names separated by "/"; "?name" = unusable for Lua)
//   mkdir   <path>
//   dll_hash <folder>              (checksum over all *.dll directly in the folder)
//   dll_load <folder> <file> <checksum>   (refused if the checksum is another one)
//   dll_call <folder> <file> <function> <argument as hex>   (result: "s" + text as hex, or "n" for NULL)
//   hooks                          (native hooks of mods: count, then owner/name=kind@place)
//   events                         (takes the events hooks posted: dropped count, then name:data in hex)
//   keys_watch\t17,117,...          (keys for DCT.key, Windows key codes; starts the key thread, dctmk_keys.cpp)
//   keys                           (key presses since the last call: count, then vk:mods)
//   hook_remove <owner> <name>
//   hook_remove_owner <owner>
//   hook_remove_all                (after UE4SS restarted the Lua mods; they hook again when they load)
// DLLs of mods hook functions with the C API in dctmk_hooks.h (dctmk_hooks.cpp).
// Byte fields are hex ("84 C0 74"); <find> may contain ?? wildcards.
// Result, one line per command:  <id> TAB ok|error TAB <message>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#pragma comment(lib, "user32.lib")
#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

void dctmk_hooks_init();
bool dctmk_hook_overlaps(const uint8_t* p, size_t n, std::string& out);
bool dctmk_hooks_command(const std::vector<std::string>& a, std::string& msg, std::string& err);
void dctmk_hooked_bytes(std::vector<std::pair<std::string, std::vector<uint8_t>>>& out);
void dctmk_keys_init();
bool dctmk_keys_command(const std::vector<std::string>& a, std::string& msg, std::string& err);

namespace {

constexpr size_t kMaxPatch = 64;
constexpr size_t kMinFixed = 6;   // fixed bytes a search pattern must have
constexpr size_t kMaxThreads = 2048;

struct Patch {
  std::string id;
  uint8_t* addr;
  std::vector<uint8_t> original, replacement;
};
struct PatByte { uint8_t value; bool any; };

#ifdef DCTMK_TEST
uint8_t* g_test_module = nullptr;  // offline test: a mapped copy of the game
#endif
uint8_t* main_module();
std::vector<Patch> g_patches;     // currently applied
HANDLE g_threads[kMaxThreads];
CRITICAL_SECTION g_lock;
HMODULE g_self;

std::string fmt(const char* f, ...) {
  char buf[512];
  va_list a; va_start(a, f);
  vsnprintf(buf, sizeof buf, f, a);
  va_end(a);
  return buf;
}

int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool parse_bytes(const std::string& s, bool wildcards, std::vector<PatByte>& out) {
  out.clear();
  for (size_t i = 0; i < s.size();) {
    if (s[i] == ' ') { ++i; continue; }
    if (i + 1 >= s.size()) return false;
    if (s[i] == '?' && s[i + 1] == '?') {
      if (!wildcards) return false;
      out.push_back({0, true});
    } else {
      int h = hexval(s[i]), l = hexval(s[i + 1]);
      if (h < 0 || l < 0) return false;
      out.push_back({static_cast<uint8_t>(h * 16 + l), false});
    }
    i += 2;
    if (i < s.size() && s[i] != ' ') return false;
  }
  return !out.empty();
}

std::vector<uint8_t> plain(const std::vector<PatByte>& p) {
  std::vector<uint8_t> v;
  for (auto& b : p) v.push_back(b.value);
  return v;
}

// Scans one readable range; stops once `hits` holds two matches.
void scan_range(uint8_t* begin, uint8_t* end, const std::vector<PatByte>& pat,
                size_t anchor, std::vector<uint8_t*>& hits) {
  size_t n = pat.size();
  if (static_cast<size_t>(end - begin) < n) return;
  uint8_t* p = begin + anchor;
  uint8_t* last = end - n + anchor;  // last valid anchor position
  while (p <= last && hits.size() < 2) {
    p = static_cast<uint8_t*>(memchr(p, pat[anchor].value, last - p + 1));
    if (!p) return;
    uint8_t* s = p - anchor;
    size_t i = 0;
    while (i < n && (pat[i].any || s[i] == pat[i].value)) ++i;
    if (i == n) hits.push_back(s);
    ++p;
  }
}

bool readable(DWORD protect) {
  if (protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
  return (protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                     PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

std::string find_unique_raw(const std::vector<PatByte>& pat, uint8_t*& result);

// Searches the executable sections of the main module. A place that a native hook changed is found in the bytes the
// hook saved, and reported as used by that hook.
std::string find_unique(const std::vector<PatByte>& pat, uint8_t*& result) {
  std::string e = find_unique_raw(pat, result);
  if (e.rfind("pattern not found", 0) != 0) return e;
  std::vector<std::pair<std::string, std::vector<uint8_t>>> saved;
  dctmk_hooked_bytes(saved);
  for (auto& w : saved)
    for (size_t at = 0; at + pat.size() <= w.second.size(); ++at) {
      size_t i = 0;
      while (i < pat.size() && (pat[i].any || w.second[at + i] == pat[i].value)) ++i;
      if (i == pat.size()) return "place is used by " + w.first;
    }
  return e;
}

std::string find_unique_raw(const std::vector<PatByte>& pat, uint8_t*& result) {
  size_t fixed = 0, anchor = 0, best = SIZE_MAX;
  for (size_t i = 0; i < pat.size(); ++i) {
    if (pat[i].any) continue;
    ++fixed;
    // Prefer an anchor byte that is rare in x64 code.
    uint8_t v = pat[i].value;
    size_t cost = (v == 0x00 || v == 0x48 || v == 0xFF || v == 0x8B || v == 0xCC) ? 2
                : (v == 0x89 || v == 0x24 || v == 0x0F || v == 0x01 || v == 0x8D) ? 1 : 0;
    if (cost < best) { best = cost; anchor = i; }
  }
  if (fixed < kMinFixed) return fmt("pattern needs at least %zu fixed bytes", kMinFixed);

  auto* base = main_module();
  auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
  auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
  auto* sec = IMAGE_FIRST_SECTION(nt);
  std::vector<uint8_t*> hits;
  for (int i = 0; i < nt->FileHeader.NumberOfSections && hits.size() < 2; ++i) {
    if (!(sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
    uint8_t* p = base + sec[i].VirtualAddress;
    uint8_t* end = p + sec[i].Misc.VirtualSize;
    // Merge neighbouring readable regions so matches across them are found.
    uint8_t* run = nullptr;
    while (p < end && hits.size() < 2) {
      MEMORY_BASIC_INFORMATION mbi;
      if (!VirtualQuery(p, &mbi, sizeof mbi)) break;
      uint8_t* next = static_cast<uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
      if (next > end) next = end;
      bool ok = mbi.State == MEM_COMMIT && readable(mbi.Protect);
      if (ok && !run) run = p;
      if (!ok && run) { scan_range(run, p, pat, anchor, hits); run = nullptr; }
      p = next;
    }
    if (run && hits.size() < 2) scan_range(run, p, pat, anchor, hits);
  }
  if (hits.empty()) return "pattern not found (other game version?)";
  if (hits.size() > 1) return "pattern is not unique";
  result = hits[0];
  return "";
}

// Writes code while all other threads are paused. No heap use while paused:
// a paused thread may own the heap lock.
std::string write_code(uint8_t* addr, const uint8_t* bytes, size_t len) {
  if (len == 0 || len > kMaxPatch) return "patch length must be 1..64 bytes";
  DWORD old;
  if (!VirtualProtect(addr, len, PAGE_EXECUTE_READWRITE, &old))
    return fmt("VirtualProtect failed (%lu)", GetLastError());

  const DWORD pid = GetCurrentProcessId(), me = GetCurrentThreadId();
  bool written = false, snapshot_ok = true, pause_ok = true;
  for (int attempt = 0; attempt < 50 && !written && snapshot_ok && pause_ok; ++attempt) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) { snapshot_ok = false; break; }
    size_t n = 0;
    THREADENTRY32 te; te.dwSize = sizeof te;
    for (BOOL more = Thread32First(snap, &te); more; more = Thread32Next(snap, &te)) {
      if (te.th32OwnerProcessID != pid || te.th32ThreadID == me) continue;
      if (n == kMaxThreads) { pause_ok = false; break; }
      HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, te.th32ThreadID);
      if (h) g_threads[n++] = h;
      else if (GetLastError() != ERROR_INVALID_PARAMETER) pause_ok = false;  // not just exited
    }
    CloseHandle(snap);

    bool busy = !pause_ok;
    size_t paused = 0;
    for (; paused < n && !busy; ++paused) {
      if (SuspendThread(g_threads[paused]) == static_cast<DWORD>(-1)) {
        CloseHandle(g_threads[paused]);  // thread has ended
        g_threads[paused] = nullptr;
        continue;
      }
      alignas(16) CONTEXT ctx;
      ctx.ContextFlags = CONTEXT_CONTROL;
      if (!GetThreadContext(g_threads[paused], &ctx)) busy = true;
      else {
        auto ip = reinterpret_cast<uint8_t*>(ctx.Rip);
        if (ip > addr && ip < addr + len) busy = true;  // inside the patched bytes
      }
    }
    if (!busy) {
      memcpy(addr, bytes, len);
      FlushInstructionCache(GetCurrentProcess(), addr, len);
      written = true;
    }
    for (size_t i = 0; i < paused; ++i) if (g_threads[i]) ResumeThread(g_threads[i]);
    for (size_t i = 0; i < n; ++i) if (g_threads[i]) CloseHandle(g_threads[i]);
    if (!written && pause_ok) Sleep(1);
  }
  DWORD tmp;
  VirtualProtect(addr, len, old, &tmp);
  if (!snapshot_ok) return "could not list threads";
  if (!pause_ok) return "could not pause all threads";
  if (!written) return "code is busy, not patched";
  if (memcmp(addr, bytes, len) != 0) return "readback mismatch";
  return "";
}

std::string rva(const uint8_t* p) {
  const uint8_t* m = main_module();
  if (p < m || p >= m + 0x20000000) return fmt("%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(p)));
  return fmt("exe+0x%llX", static_cast<unsigned long long>(p - m));
}

std::string do_apply(const std::vector<std::string>& f, std::string& msg) {
  if (f.size() != 6) return "malformed request";
  for (auto& p : g_patches) if (p.id == f[1]) { msg = "already active at " + rva(p.addr); return ""; }
  std::vector<PatByte> find, expect, repl;
  if (!parse_bytes(f[3], true, find)) return "bad 'find' bytes";
  if (!parse_bytes(f[4], false, expect)) return "bad 'expect' bytes";
  if (!parse_bytes(f[5], false, repl)) return "bad 'replace' bytes";
  if (expect.size() != repl.size()) return "'expect' and 'replace' differ in length";
  if (expect.size() > kMaxPatch) return "patch is longer than 64 bytes";
  char* tail = nullptr;
  unsigned long off = strtoul(f[2].c_str(), &tail, 10);
  if (f[2].empty() || *tail || off > find.size() || off + expect.size() > find.size())
    return "patch must lie inside the 'find' pattern";

  uint8_t* hit = nullptr;
  std::string e = find_unique(find, hit);
  if (!e.empty()) return e;
  uint8_t* addr = hit + off;
  auto want = plain(expect), repb = plain(repl);
  for (auto& p : g_patches)
    if (addr < p.addr + p.original.size() && p.addr < addr + want.size())
      return "overlaps active patch '" + p.id + "'";
  std::string hook;
  if (dctmk_hook_overlaps(addr, want.size(), hook)) return "overlaps " + hook;
  if (memcmp(addr, want.data(), want.size()) != 0) return "original bytes differ from 'expect'";

  // Recorded first, so that nothing can fail between writing and remembering.
  g_patches.push_back({f[1], addr, want, repb});
  e = write_code(addr, repb.data(), repb.size());
  if (!e.empty()) {
    if (memcmp(addr, want.data(), want.size()) == 0) g_patches.pop_back();
    return e;
  }
  msg = "patched " + fmt("%zu", repb.size()) + " bytes at " + rva(addr);
  return "";
}

std::string revert_at(size_t i, std::string& msg) {
  Patch& p = g_patches[i];
  if (memcmp(p.addr, p.replacement.data(), p.replacement.size()) != 0)
    return "bytes were changed by someone else, left as they are";
  std::string e = write_code(p.addr, p.original.data(), p.original.size());
  if (!e.empty()) return e;
  msg = "restored at " + rva(p.addr);
  g_patches.erase(g_patches.begin() + i);
  return "";
}

// Runs the real write path on a private page: a function returning 1 becomes 2.
std::string do_selftest(std::string& msg) {
  static const uint8_t code[] = {0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3};  // mov eax,1; ret
  auto* page = static_cast<uint8_t*>(
      VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
  if (!page) return "VirtualAlloc failed";
  memcpy(page, code, sizeof code);
  DWORD old;
  VirtualProtect(page, 4096, PAGE_EXECUTE_READ, &old);
  auto fn = reinterpret_cast<int (*)()>(page);
  const uint8_t two = 2, one = 1;
  int before = fn();
  std::string e = write_code(page + 1, &two, 1);
  int patched = fn();
  if (e.empty()) e = write_code(page + 1, &one, 1);
  int after = fn();
  VirtualFree(page, 0, MEM_RELEASE);
  if (!e.empty()) return e;
  if (before != 1 || patched != 2 || after != 1)
    return fmt("wrong results %d/%d/%d", before, patched, after);
  msg = "patch and restore work (1 -> 2 -> 1)";
  return "";
}

// Lua passes the bytes it got from UE4SS: UTF-8, or else the Windows code page.
std::wstring widen(const std::string& s) {
  for (UINT cp : {static_cast<UINT>(CP_UTF8), static_cast<UINT>(CP_ACP)}) {
    DWORD flags = MB_ERR_INVALID_CHARS;
    int n = MultiByteToWideChar(cp, flags, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) continue;
    std::wstring w(n, L'\0');
    MultiByteToWideChar(cp, flags, s.data(), static_cast<int>(s.size()), w.data(), n);
    for (auto& c : w) if (c == L'/') c = L'\\';
    return w;
  }
  return L"";
}

// Lua's io.open takes names in the Windows code page. Names that do not fit into it are
// returned as "?name", so that Lua can tell the player instead of ignoring the folder.
std::string narrow(const wchar_t* w) {
  BOOL lossy = FALSE;
  UINT cp = GetACP();
  bool utf8 = cp == CP_UTF8;
  int n = WideCharToMultiByte(cp, utf8 ? 0 : WC_NO_BEST_FIT_CHARS, w, -1, nullptr, 0, nullptr, utf8 ? nullptr : &lossy);
  if (n <= 1) return "?";
  std::string s(n - 1, '\0');
  WideCharToMultiByte(cp, utf8 ? 0 : WC_NO_BEST_FIT_CHARS, w, -1, s.data(), n, nullptr, utf8 ? nullptr : &lossy);
  return lossy ? "?" + s : s;
}

std::string do_list(const std::vector<std::string>& a, std::string& msg) {
  bool dirs = a[1] == "dir";
  if (!dirs && a[1] != "file") return "malformed request";
  std::wstring path = widen(a[2]);
  if (path.empty()) return "bad path";
  WIN32_FIND_DATAW d;
  HANDLE h = FindFirstFileW((path + L"\\*").c_str(), &d);
  if (h == INVALID_HANDLE_VALUE) {
    DWORD e = GetLastError();
    // A folder that does not exist is simply empty, for example a mod without tweaks.
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return "";
    return fmt("Windows error %lu", e);
  }
  do {
    if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
    if (((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != dirs) continue;
    if (!msg.empty()) msg += '/';
    msg += narrow(d.cFileName);
  } while (FindNextFileW(h, &d));
  DWORD e = GetLastError();
  FindClose(h);
  return e == ERROR_NO_MORE_FILES ? "" : fmt("Windows error %lu", e);
}

std::string do_mkdir(const std::string& path) {
  std::wstring w = widen(path);
  if (w.empty()) return "bad path";
  if (CreateDirectoryW(w.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS) return "";
  return fmt("Windows error %lu", GetLastError());
}

// DLLs of mods -------------------------------------------------------------------

constexpr size_t kMaxDllText = 16 * 1024 * 1024;  // longest text a mod function may return

struct ModDll { std::wstring path; HMODULE module; };
std::vector<ModDll> g_dlls;  // stay loaded until the game ends

// Files stay open for reading only, so nobody can change them between check and loading.
struct OpenFiles {
  std::vector<HANDLE> h;
  ~OpenFiles() { for (HANDLE x : h) CloseHandle(x); }
};
struct Sha256 {
  BCRYPT_HASH_HANDLE h = nullptr;
  bool ok = BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, nullptr, 0, nullptr, 0, 0) >= 0;
  ~Sha256() { if (h) BCryptDestroyHash(h); }
  void add(const void* p, size_t n) {
    ok = ok && BCryptHashData(h, static_cast<PUCHAR>(const_cast<void*>(p)), static_cast<ULONG>(n), 0) >= 0;
  }
};

std::string to_hex(const void* data, size_t n) {
  static const char d[] = "0123456789abcdef";
  auto* p = static_cast<const uint8_t*>(data);
  std::string s;
  s.reserve(n * 2);
  for (size_t i = 0; i < n; ++i) { s += d[p[i] >> 4]; s += d[p[i] & 15]; }
  return s;
}

bool from_hex(const std::string& s, std::string& out) {
  if (s.size() % 2) return false;
  for (size_t i = 0; i < s.size(); i += 2) {
    int h = hexval(s[i]), l = hexval(s[i + 1]);
    if (h < 0 || l < 0) return false;
    out += static_cast<char>(h * 16 + l);
  }
  return true;
}

// SHA-256 over all *.dll in the folder, sorted by lower-case name:
// name in lower case, LF, size in bytes, LF, content.
std::string hash_dlls(const std::wstring& dir, OpenFiles& files, std::string& hash) {
  std::vector<std::string> names;
  WIN32_FIND_DATAW d;
  HANDLE f = FindFirstFileW((dir + L"\\*").c_str(), &d);
  if (f != INVALID_HANDLE_VALUE) {
    do {
      if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
        FindClose(f);  // the checksum would not cover DLLs in there
        return "folders inside the dll folder are not allowed";
      }
      std::string n;
      bool ascii = true;
      for (const wchar_t* c = d.cFileName; *c; ++c) {
        if (*c > 126) ascii = false;
        n += static_cast<char>(*c >= L'A' && *c <= L'Z' ? *c + 32 : *c);
      }
      if (n.size() < 5 || n.compare(n.size() - 4, 4, ".dll") != 0) continue;
      if (!ascii) { FindClose(f); return "use only English letters and digits in the names of DLLs"; }
      names.push_back(n);
    } while (FindNextFileW(f, &d));
    FindClose(f);
  }
  if (names.empty()) return "no DLL found";
  std::sort(names.begin(), names.end());

  Sha256 sha;
  for (auto& n : names) {
    HANDLE h = CreateFileW((dir + L"\\" + std::wstring(n.begin(), n.end())).c_str(), GENERIC_READ,
                           FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    // A DLL that is already loaded can only be opened if deleting is shared too.
    if (h == INVALID_HANDLE_VALUE)
      h = CreateFileW((dir + L"\\" + std::wstring(n.begin(), n.end())).c_str(), GENERIC_READ,
                      FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return n + " can't be read" + fmt(" (Windows error %lu)", GetLastError());
    files.h.push_back(h);
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size)) return n + " can't be read";
    std::string head = n + "\n" + std::to_string(size.QuadPart) + "\n";
    sha.add(head.data(), head.size());
    std::vector<uint8_t> buf(1 << 16);
    long long total = 0;
    DWORD got = 0;
    BOOL read;
    while ((read = ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr)) && got) {
      sha.add(buf.data(), got);
      total += got;
    }
    if (!read || total != size.QuadPart) return n + " can't be read completely";
  }
  uint8_t out[32];
  if (!sha.ok || BCryptFinishHash(sha.h, out, sizeof out, 0) < 0) return "Windows could not compute the checksum";
  hash = to_hex(out, sizeof out);
  return "";
}

std::string dll_path(const std::string& folder, const std::string& file, std::wstring& dir, std::wstring& path) {
  dir = widen(folder);
  if (dir.empty() || file.empty() || file.find_first_of("\\/:") != std::string::npos) return "bad path";
  path = dir + L"\\" + widen(file);
  return "";
}

HMODULE loaded_dll(const std::wstring& path) {
  for (auto& d : g_dlls) if (!_wcsicmp(d.path.c_str(), path.c_str())) return d.module;
  return nullptr;
}

std::string do_dll_load(const std::vector<std::string>& a) {
  std::wstring dir, path;
  std::string hash, e = dll_path(a[1], a[2], dir, path);
  if (!e.empty()) return e;
  OpenFiles files;
  e = hash_dlls(dir, files, hash);
  if (!e.empty()) return e;
  if (hash != a[3]) return "the checksum does not match, the DLL was changed";
  if (loaded_dll(path)) return "";
  // Other DLLs are only looked for in the mod's folder and in Windows itself.
  HMODULE m = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!m) {
    DWORD err = GetLastError();
    if (err == ERROR_BAD_EXE_FORMAT) return "not a 64-bit DLL";
    if (err == ERROR_MOD_NOT_FOUND) return "the DLL or another DLL it needs is missing (link the C++ runtime with /MT)";
    return fmt("Windows error %lu", err);
  }
  g_dlls.push_back({path, m});
  return "";
}

std::string do_dll_call(const std::vector<std::string>& a, std::string& msg) {
  std::wstring dir, path;
  std::string arg, e = dll_path(a[1], a[2], dir, path);
  if (!e.empty()) return e;
  HMODULE m = loaded_dll(path);
  if (!m) return "the DLL is not loaded";
  if (!from_hex(a[4], arg)) return "bad argument";
  auto fn = reinterpret_cast<const char* (*)(const char*)>(GetProcAddress(m, a[3].c_str()));
  if (!fn) return "the DLL has no function '" + a[3] + "'";
  const char* r;
  try { r = fn(arg.c_str()); }
  catch (const std::exception& x) {
    std::string what = x.what();
    for (auto& c : what) if (static_cast<unsigned char>(c) < 32) c = ' ';
    return "'" + a[3] + "' threw an exception: " + what;
  }
  catch (...) { return "'" + a[3] + "' threw an exception"; }
  if (!r) { msg = "n"; return ""; }
  size_t n = strnlen(r, kMaxDllText + 1);
  if (n > kMaxDllText) return "'" + a[3] + "' returned more than 16 MB";
  msg = "s" + to_hex(r, n);
  return "";
}


// ---------------------------------------------------------------------------------------------------------------
// Cable rules: a longer maximum for cables that end at a marked device.
//
// The game has one maximum (DCTHardwareCatalog.MaxCableLength). Four places read it: the route planner (twice),
// the check when a cable is laid, and the cable tool's display. Each of them is replaced by a call to a small stub
// that loads the game's value as before and then looks at the route component of the cable's end (rsi or r14):
// if its ComponentTags hold the name DCTMK_MaxCable_<metres>, the larger of the two values is used.
// So a mod can only make cables longer, and only at the devices it marks. Without a marked device nothing changes.
//
// The places and the idea come from GlasfaserSchrankNative by shinobiofgloom (MIT License).

struct CableSite {
  const char* key;
  const char* find;
  size_t offset;
  const char* expect;
  int stub;  // 0 planner, 1 check, 2 display, 3 aim, 4 plug, 5 info
  uint8_t* addr = nullptr;
  size_t len = 0;
  uint8_t orig[8] = {};
  uint8_t ours[8] = {};
};

CableSite g_cable_sites[] = {
    {"planner", "4C 8D 4C 24 60 F3 41 0F 10 07 48 8D 55 60 33 C0 48 89 7C 24 40 48", 5, "F3 41 0F 10 07", 0},
    {"planner_limit", "F3 41 0F 10 07 41 0F 2F C5 76 11 F3 0F 58 05 ?? ?? ?? ?? 0F 2F 47 04 73 03 C6 07 0C", 0,
     "F3 41 0F 10 07", 0},
    {"check", "F3 41 0F 11 44 24 04 F3 0F 10 10 0F 2F D1 76 0F F3 41 0F 58 D0 0F 2F C2 76 05 41 C6 04 24 0C", 7,
     "F3 0F 10 10 0F 2F D1", 1},
    {"display", "48 85 DB 74 0B 48 8B CB E8 ?? ?? ?? ?? 0F 28 F0 45 33 C0 F3 0F 11", 8, "E8 ?? ?? ?? ??", 2},
    // While the player aims a carried cable at a socket, the game copies the limit into the carried cable
    // (+5C0h) and checks the length against it. rbp+0C8h: the device aimed at; r13: the player.
    {"aim", "4D 85 F6 74 11 49 8B CE E8 ?? ?? ?? ?? 48 8B 85 A0 01 00 00 EB 03", 8, "E8 ?? ?? ?? ??", 3},
    // Pressing E with a cable in hand: the length is checked once more against the game's limit. rbp: the player.
    // The limit of the carried cable (set at "aim") is used too.
    {"plug", "0F 28 F0 E8 ?? ?? ?? ?? 0F 2F F0 0F 28 B4 24 90 00 00 00 77 0D", 3, "E8 ?? ?? ?? ??", 4},
    // The cable tool's info window ("28.2 m / 20.0 m"). rsi: the player.
    {"info", "4D 85 FF 74 0A 49 8B CF E8 ?? ?? ?? ?? EB 03 0F 57 C0 0F 29 B4 24 D0 00 00 00", 8, "E8 ?? ?? ?? ??", 5},
};
constexpr size_t kCableSites = sizeof g_cable_sites / sizeof g_cable_sites[0];
constexpr int kMaxMetres = 1000;

// The getter the display calls: sub rsp,28h; mov rax,[rcx+130h]; test rax,rax ... movss xmm0,[rax+64h]; add rsp,28h; ret
const char* kGetterHead = "48 83 EC 28 48 8B 81 30 01 00 00 48 85 C0";
const char* kGetterTail = "F3 0F 10 40 64 48 83 C4 28 C3";

// Block of 3 pages near the game: code, data, table of lengths (index = FName number = metres + 1).
constexpr size_t kStubP = 0x000, kStubV = 0x100, kStubH = 0x200, kStubA = 0x300, kStubC = 0x500, kStubD = 0x580;
// The player's cable in hand (UPROPERTY CarriedCable) and the limit the game copies into it (native field).
constexpr int32_t kCarriedCable = 0x838, kCarriedLimit = 0x5C0;
constexpr size_t kData = 0x1000, kDName = 0x00, kDTable = 0x08, kDGetter = 0x10, kDZero = 0x18, kDFuncs = 0x200,
                 kDUnwP = 0x80, kDUnwV = 0xA0, kDUnwH = 0xC0, kDUnwA = 0xE0, kDUnwC = 0x100, kDUnwD = 0x120, kDSeenP = 0x20, kDSeenV = 0x28,
                 kDSeenH = 0x30, kDSeenA = 0x38, kDSeenA2 = 0x78;
// Where the tags are: UActorComponent::ComponentTags and AActor::Tags (TArray<FName>: data, count).
constexpr int32_t kComponentTags = 0x68, kActorTags = 0x1E8;
constexpr size_t kTable = 0x2000;
uint8_t* g_cable_block = nullptr;
bool g_cable_found = false;
std::string g_cable_found_error;

uint8_t* main_module() {
#ifdef DCTMK_TEST
  if (g_test_module) return g_test_module;
#endif
  return reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
}

bool bytes_eq(const uint8_t* p, const char* hex) {
  std::vector<PatByte> pat;
  if (!parse_bytes(hex, true, pat)) return false;
  for (size_t i = 0; i < pat.size(); ++i) if (!pat[i].any && p[i] != pat[i].value) return false;
  return true;
}

bool in_code(const uint8_t* p, size_t n) {
  auto* base = main_module();
  auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
  auto* sec = IMAGE_FIRST_SECTION(nt);
  for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
    uint8_t* lo = base + sec[i].VirtualAddress;
    if ((sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) && p >= lo && p + n <= lo + sec[i].Misc.VirtualSize) return true;
  }
  return false;
}

void put32(uint8_t* p, int64_t v) { int32_t x = static_cast<int32_t>(v); memcpy(p, &x, 4); }
bool near32(const uint8_t* a, const uint8_t* b) {
  long long d = static_cast<long long>(a - b);
  return d > -0x7FF00000LL && d < 0x7FF00000LL;
}

// Finds all places once per process. Changes nothing.
std::string cable_find() {
  if (g_cable_found) return "";
  if (!g_cable_found_error.empty()) return g_cable_found_error;
  for (auto& s : g_cable_sites) {
    std::vector<PatByte> pat, exp;
    parse_bytes(s.find, true, pat);
    parse_bytes(s.expect, true, exp);
    uint8_t* hit = nullptr;
    std::string e = find_unique(pat, hit);
    if (!e.empty()) {
      // Changed by someone else? The same place with a call in it.
      std::vector<PatByte> alt = pat;
      for (size_t k = 0; k < exp.size(); ++k) alt[s.offset + k] = {0, true};
      alt[s.offset] = {0xE8, false};
      uint8_t* h2 = nullptr;
      if (find_unique(alt, h2).empty())
        return g_cable_found_error = std::string(s.key) + " at " + rva(h2 + s.offset) +
                                     " was already changed by another mod (a code patch for cable lengths?)";
      return g_cable_found_error = std::string(s.key) + ": " + e;
    }
    s.addr = hit + s.offset;
    s.len = exp.size();
    memcpy(s.orig, s.addr, s.len);
  }
  auto& h = g_cable_sites[3];
  int32_t rel;
  memcpy(&rel, h.addr + 1, 4);
  uint8_t* getter = h.addr + 5 + rel;
  bool tail = false;
  if (in_code(getter, 0x60))
    for (int k = 0; k < 0x50 && !tail; ++k) tail = bytes_eq(getter + k, kGetterTail);
  if (!in_code(getter, 0x60) || !bytes_eq(getter, kGetterHead) || !tail)
    return g_cable_found_error = "display: the call does not go to the game's cable length getter";
  auto& a = g_cable_sites[4];
  memcpy(&rel, a.addr + 1, 4);
  if (a.addr + 5 + rel != getter) return g_cable_found_error = "aim: the call does not go to the game's cable length getter";
  for (int k = 5; k <= 6; ++k) {
    memcpy(&rel, g_cable_sites[k].addr + 1, 4);
    if (g_cable_sites[k].addr + 5 + rel != getter)
      return g_cable_found_error = std::string(g_cable_sites[k].key) + ": the call does not go to the game's cable length getter";
  }
  g_cable_found = true;
  return "";
}

uint8_t* alloc_near(uint8_t* lo_site, uint8_t* hi_site) {
  SYSTEM_INFO si;
  GetSystemInfo(&si);
  const uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
  auto fits = [&](uint8_t* p) {
    return near32(p, lo_site) && near32(p, hi_site) && near32(p + 0x3000, lo_site) && near32(p + 0x3000, hi_site);
  };
  for (int dir = 0; dir < 2; ++dir) {
    uintptr_t start = dir == 0 ? (reinterpret_cast<uintptr_t>(lo_site) & ~(gran - 1))
                               : ((reinterpret_cast<uintptr_t>(hi_site) + gran - 1) & ~(gran - 1));
    for (uintptr_t step = 1; step < 0x7FF00000 / gran; ++step) {
      uintptr_t a = dir == 0 ? start - step * gran : start + step * gran;
      if (dir == 0 && a > start) break;
      auto* p = reinterpret_cast<uint8_t*>(a);
      if (!fits(p)) break;
      MEMORY_BASIC_INFORMATION mbi;
      if (!VirtualQuery(p, &mbi, sizeof mbi) || mbi.State != MEM_FREE) continue;
      void* r = VirtualAlloc(p, 0x3000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
      if (r == p) return p;
      if (r) VirtualFree(r, 0, MEM_RELEASE);
    }
  }
  return nullptr;
}

struct Emit {
  uint8_t* p;
  std::vector<uint8_t*> to_done;  // rel32 fields that jump to "done"
  void b(std::initializer_list<uint8_t> l) { for (uint8_t x : l) *p++ = x; }
  void rip(const uint8_t* target) { put32(p, target - (p + 4)); p += 4; }
  void jcc_done(uint8_t cc) { b({0x0F, cc}); to_done.push_back(p); p += 4; }
  void done() { for (auto* f : to_done) put32(f, p - (f + 4)); to_done.clear(); }
};

// The lookup. rax, rcx, rdx are saved by the stub. reg: 0 = rsi, 1 = r14. xmm: 0 or 2.
// tags: where the TArray<FName> is in the object (kComponentTags for routes, kActorTags for devices).
//   test reg,reg / je done              no route
//   comiss xmmN,[zero] / jbe done        0 means "no limit" in the game: leave it so
//   mov rax,[reg+68h]; mov ecx,[reg+70h] ComponentTags data and count
//   cmp ecx,40h / ja done; test ecx,ecx / jle done
//   mov edx,[name] / test edx,edx / je done
// loop: cmp [rax],edx / jne next; mov edx,[rax+4] / cmp edx,1001 / ja done; cmp edx,1 / jbe done
//   mov rax,[table] / maxss xmmN,[rax+rdx*4] / jmp done
// next: add rax,8 / dec ecx / jne loop
void emit_lookup(Emit& e, uint8_t* data, int reg, int xmm, size_t seen, int32_t tags = kComponentTags) {
  // Remembers the route it was asked about (for logs): mov [rip+seen],rsi|r14
  if (reg == 0) e.b({0x48, 0x89, 0x35}); else e.b({0x4C, 0x89, 0x35});
  e.rip(data + seen);
  if (reg == 0) e.b({0x48, 0x85, 0xF6}); else e.b({0x4D, 0x85, 0xF6});
  e.jcc_done(0x84);
  e.b({0x0F, 0x2F, static_cast<uint8_t>(xmm == 0 ? 0x05 : 0x15)});
  e.rip(data + kDZero);
  e.jcc_done(0x86);
  // mov rax,[reg+tags]; mov ecx,[reg+tags+8] (disp32)
  if (reg == 0) e.b({0x48, 0x8B, 0x86}); else e.b({0x49, 0x8B, 0x86});
  put32(e.p, tags); e.p += 4;
  if (reg == 0) e.b({0x8B, 0x8E}); else e.b({0x41, 0x8B, 0x8E});
  put32(e.p, tags + 8); e.p += 4;
  e.b({0x83, 0xF9, 0x40});
  e.jcc_done(0x87);
  e.b({0x85, 0xC9});
  e.jcc_done(0x8E);
  e.b({0x8B, 0x15});
  e.rip(data + kDName);
  e.b({0x85, 0xD2});
  e.jcc_done(0x84);
  uint8_t* loop = e.p;
  e.b({0x39, 0x10, 0x75, 0x00});
  uint8_t* jne_next = e.p - 1;
  e.b({0x8B, 0x50, 0x04, 0x81, 0xFA});
  put32(e.p, kMaxMetres + 1); e.p += 4;
  e.jcc_done(0x87);
  e.b({0x83, 0xFA, 0x01});
  e.jcc_done(0x86);
  e.b({0x48, 0x8B, 0x05});
  e.rip(data + kDTable);
  e.b({0xF3, 0x0F, 0x5F, static_cast<uint8_t>(xmm == 0 ? 0x04 : 0x14), 0x90, 0xE9});
  e.to_done.push_back(e.p); e.p += 4;
  *jne_next = static_cast<uint8_t>(e.p - (jne_next + 1));
  e.b({0x48, 0x83, 0xC0, 0x08, 0xFF, 0xC9, 0x0F, 0x85});
  put32(e.p, loop - (e.p + 4)); e.p += 4;
}

// UNWIND_INFO version 1 with the given codes, listed from the last prolog step to the first.
void unwind_info(uint8_t* u, uint8_t prolog, std::initializer_list<std::pair<int, int>> codes) {
  u[0] = 1; u[1] = prolog; u[2] = static_cast<uint8_t>(codes.size()); u[3] = 0;
  size_t i = 4;
  for (auto& c : codes) { u[i++] = static_cast<uint8_t>(c.first); u[i++] = static_cast<uint8_t>(c.second); }
}

std::string cable_build() {
  if (g_cable_block) return "";
  uint8_t* lo = nullptr;
  uint8_t* hi = nullptr;
  for (auto& s : g_cable_sites) {
    if (!lo || s.addr < lo) lo = s.addr;
    if (!hi || s.addr > hi) hi = s.addr;
  }
  uint8_t* b = alloc_near(lo, hi);
  if (!b) return "no free memory within 2 GB of the game code";
  uint8_t* d = b + kData;
  auto* table = reinterpret_cast<float*>(b + kTable);
  for (int n = 0; n <= kMaxMetres + 1; ++n) table[n] = n >= 2 ? static_cast<float>((n - 1) * 100) : 0.f;
  *reinterpret_cast<uint64_t*>(d + kDTable) = reinterpret_cast<uint64_t>(table);
  int32_t rel;
  memcpy(&rel, g_cable_sites[3].addr + 1, 4);
  *reinterpret_cast<uint64_t*>(d + kDGetter) = reinterpret_cast<uint64_t>(g_cable_sites[3].addr + 5 + rel);

  // P (planner): movss xmm0,[r15]; push rax; push rcx; push rdx; <lookup rsi xmm0>; pop rdx; pop rcx; pop rax; ret
  Emit e{b + kStubP};
  e.b({0xF3, 0x41, 0x0F, 0x10, 0x07, 0x50, 0x51, 0x52});
  emit_lookup(e, d, 0, 0, kDSeenP);
  e.done();
  e.b({0x5A, 0x59, 0x58, 0xC3});
  uint8_t* endP = e.p;
  // V (check): movss xmm2,[rax]; push rax/rcx/rdx; <lookup rsi xmm2>; comiss xmm2,xmm1; pop rdx/rcx/rax; ret
  e = Emit{b + kStubV};
  e.b({0xF3, 0x0F, 0x10, 0x10, 0x50, 0x51, 0x52});
  emit_lookup(e, d, 0, 2, kDSeenV);
  e.done();
  e.b({0x0F, 0x2F, 0xD1, 0x5A, 0x59, 0x58, 0xC3});
  uint8_t* endV = e.p;
  // H (display): push rax/rcx/rdx; sub rsp,20h; call [getter]; <lookup r14 xmm0>; add rsp,20h; pop rdx/rcx/rax; ret
  e = Emit{b + kStubH};
  e.b({0x50, 0x51, 0x52, 0x48, 0x83, 0xEC, 0x20, 0xFF, 0x15});
  e.rip(d + kDGetter);
  emit_lookup(e, d, 1, 0, kDSeenH);
  e.done();
  e.b({0x48, 0x83, 0xC4, 0x20, 0x5A, 0x59, 0x58, 0xC3});
  uint8_t* endH = e.p;
  // A (aim): push rax/rcx/rdx/rsi; sub rsp,28h; call [getter];
  //   mov rsi,[rbp+0C8h]; <lookup rsi actor tags xmm0>; mov rsi,[r13+968h]; <lookup rsi actor tags xmm0>;
  //   add rsp,28h; pop rsi/rdx/rcx/rax; ret
  e = Emit{b + kStubA};
  e.b({0x50, 0x51, 0x52, 0x56, 0x48, 0x83, 0xEC, 0x28, 0xFF, 0x15});
  e.rip(d + kDGetter);
  e.b({0x48, 0x8B, 0xB5, 0xC8, 0x00, 0x00, 0x00});
  emit_lookup(e, d, 0, 0, kDSeenA, kActorTags);
  e.done();
  e.b({0x49, 0x8B, 0xB5, 0x68, 0x09, 0x00, 0x00});
  emit_lookup(e, d, 0, 0, kDSeenA2, kActorTags);
  e.done();
  e.b({0x48, 0x83, 0xC4, 0x28, 0x5E, 0x5A, 0x59, 0x58, 0xC3});
  uint8_t* endA = e.p;
  // C (plug, player in rbp) and D (info, player in rsi):
  //   sub rsp,28h; call [getter]; mov rax,[player+838h]; test rax,rax; je done; comiss xmm0,[zero]; jbe done;
  //   maxss xmm0,[rax+5C0h]; done: add rsp,28h; ret
  auto carried = [&](size_t at, uint8_t modrm) {
    e = Emit{b + at};
    e.b({0x48, 0x83, 0xEC, 0x28, 0xFF, 0x15});
    e.rip(d + kDGetter);
    e.b({0x48, 0x8B, modrm});
    put32(e.p, kCarriedCable); e.p += 4;
    e.b({0x48, 0x85, 0xC0});
    e.jcc_done(0x84);
    e.b({0x0F, 0x2F, 0x05});
    e.rip(d + kDZero);
    e.jcc_done(0x86);
    e.b({0xF3, 0x0F, 0x5F, 0x80});
    put32(e.p, kCarriedLimit); e.p += 4;
    e.done();
    e.b({0x48, 0x83, 0xC4, 0x28, 0xC3});
    return e.p;
  };
  uint8_t* endC = carried(kStubC, 0x85);  // [rbp+disp32]
  uint8_t* endD = carried(kStubD, 0x86);  // [rsi+disp32]
  if (endP > b + kStubV || endV > b + kStubH || endH > b + kStubA || endA > b + kStubC || endC > b + kStubD ||
      endD > b + kData)
    return "internal: stub too long";

  // UWOP_PUSH_NONVOL = 0, UWOP_ALLOC_SMALL = 2; register numbers rax 0, rcx 1, rdx 2.
  unwind_info(d + kDUnwP, 8, {{8, 0x20}, {7, 0x10}, {6, 0x00}});
  unwind_info(d + kDUnwV, 7, {{7, 0x20}, {6, 0x10}, {5, 0x00}});
  unwind_info(d + kDUnwH, 7, {{7, 0x02 | (3 << 4)}, {3, 0x20}, {2, 0x10}, {1, 0x00}});
  unwind_info(d + kDUnwA, 8, {{8, 0x02 | (4 << 4)}, {4, 0x60}, {3, 0x20}, {2, 0x10}, {1, 0x00}});
  unwind_info(d + kDUnwC, 4, {{4, 0x02 | (4 << 4)}});
  unwind_info(d + kDUnwD, 4, {{4, 0x02 | (4 << 4)}});
  auto* rf = reinterpret_cast<RUNTIME_FUNCTION*>(d + kDFuncs);
  rf[0] = {static_cast<DWORD>(kStubP), static_cast<DWORD>(endP - b), static_cast<DWORD>(kData + kDUnwP)};
  rf[1] = {static_cast<DWORD>(kStubV), static_cast<DWORD>(endV - b), static_cast<DWORD>(kData + kDUnwV)};
  rf[2] = {static_cast<DWORD>(kStubH), static_cast<DWORD>(endH - b), static_cast<DWORD>(kData + kDUnwH)};
  rf[3] = {static_cast<DWORD>(kStubA), static_cast<DWORD>(endA - b), static_cast<DWORD>(kData + kDUnwA)};
  rf[4] = {static_cast<DWORD>(kStubC), static_cast<DWORD>(endC - b), static_cast<DWORD>(kData + kDUnwC)};
  rf[5] = {static_cast<DWORD>(kStubD), static_cast<DWORD>(endD - b), static_cast<DWORD>(kData + kDUnwD)};
  DWORD old;
  if (!VirtualProtect(b, 0x1000, PAGE_EXECUTE_READ, &old)) return fmt("VirtualProtect failed (%lu)", GetLastError());
  if (!VirtualProtect(b + kTable, 0x1000, PAGE_READONLY, &old)) return fmt("VirtualProtect failed (%lu)", GetLastError());
  FlushInstructionCache(GetCurrentProcess(), b, 0x1000);
  if (!RtlAddFunctionTable(rf, 6, reinterpret_cast<DWORD64>(b))) return "RtlAddFunctionTable failed";
  g_cable_block = b;
  for (auto& s : g_cable_sites) {
    static const size_t at[] = {kStubP, kStubV, kStubH, kStubA, kStubC, kStubD};
    uint8_t* stub = b + at[s.stub];
    s.ours[0] = 0xE8;
    put32(s.ours + 1, stub - (s.addr + 5));
    for (size_t i = 5; i < s.len; ++i) s.ours[i] = 0x90;
  }
  return "";
}

const char* cable_state(const CableSite& s) {
  if (!memcmp(s.addr, s.orig, s.len)) return "original";
  if (g_cable_block && !memcmp(s.addr, s.ours, s.len)) return "ours";
  return "foreign";
}

std::string set_cable_name(const std::string& v) {
  char* tail = nullptr;
  unsigned long n = strtoul(v.c_str(), &tail, 10);
  if (v.empty() || *tail || n == 0 || n > 0x7FFFFFFF) return "bad name index";
  uint8_t* d = g_cable_block + kData;
  InterlockedExchange(reinterpret_cast<volatile LONG*>(d + kDName), static_cast<LONG>(n));
  return "";
}

std::string cables_off(std::string& msg) {
  if (!g_cable_found || !g_cable_block) { msg = "off"; return ""; }
  std::string err;
  size_t n = 0;
  for (auto& s : g_cable_sites) {
    const char* st = cable_state(s);
    if (!strcmp(st, "original")) continue;
    if (!strcmp(st, "foreign")) { err += std::string(err.empty() ? "" : "; ") + s.key + " was changed by someone else"; continue; }
    std::string e = write_code(s.addr, s.orig, s.len);
    if (!e.empty()) err += std::string(err.empty() ? "" : "; ") + s.key + ": " + e;
    else ++n;
  }
  msg = fmt("off, %zu places restored", n);
  return err;
}

// cables_on <name index>: hooks all seven places (or none).
std::string cables_on(const std::string& name, std::string& msg) {
  std::string e = cable_find();
  if (e.empty()) e = cable_build();
  if (!e.empty()) return e;
  e = set_cable_name(name);
  if (!e.empty()) return e;
  for (auto& s : g_cable_sites)
    if (!strcmp(cable_state(s), "foreign")) return std::string(s.key) + " at " + rva(s.addr) + " was changed by someone else";
  for (auto& s : g_cable_sites) {
    std::string hook;
    if (dctmk_hook_overlaps(s.addr, s.len, hook)) return std::string(s.key) + " at " + rva(s.addr) + " is used by " + hook;
  }
  for (auto& s : g_cable_sites) {
    if (!strcmp(cable_state(s), "ours")) continue;
    e = write_code(s.addr, s.ours, s.len);
    if (!e.empty()) {
      std::string m;
      cables_off(m);
      return std::string(s.key) + ": " + e;
    }
  }
  msg = "on at";
  for (auto& s : g_cable_sites) msg += std::string(" ") + s.key + "=" + rva(s.addr);
  return "";
}

// cables_peek <route address>: what the stubs see at a route component (for logs). Reads safely.
std::string cables_peek(const std::string& addr, std::string& msg, int32_t off = kComponentTags) {
  uintptr_t r = static_cast<uintptr_t>(strtoull(addr.c_str(), nullptr, 16));
  struct { uint64_t data; int32_t num, max; } arr{};
  SIZE_T got = 0;
  if (!r || !ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(r + off), &arr, sizeof arr, &got) || got != sizeof arr)
    return "cannot read the route";
  std::string seen = "";
  if (g_cable_block) {
    auto* d = g_cable_block + kData;
    seen = fmt(" | last seen: planner %llx, check %llx, display %llx, aim %llx, aim_from %llx",
               *reinterpret_cast<unsigned long long*>(d + kDSeenP), *reinterpret_cast<unsigned long long*>(d + kDSeenV),
               *reinterpret_cast<unsigned long long*>(d + kDSeenH), *reinterpret_cast<unsigned long long*>(d + kDSeenA),
               *reinterpret_cast<unsigned long long*>(d + kDSeenA2));
  }
  msg = fmt("name index %ld, tags %d (max %d):", g_cable_block ? *reinterpret_cast<volatile LONG*>(g_cable_block + kData + kDName) : 0L,
            arr.num, arr.max);
  for (int i = 0; i < arr.num && i < 16; ++i) {
    int32_t n[2] = {};
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(arr.data + 8ull * i), n, sizeof n, &got)) { msg += " ?"; break; }
    msg += fmt(" %d/%d", n[0], n[1]);
  }
  msg += seen;
  return "";
}

std::string cables_probe(std::string& msg) {
  std::string e = cable_find();
  if (!e.empty()) return e;
  msg = "found";
  for (auto& s : g_cable_sites) msg += std::string(" ") + s.key + "=" + rva(s.addr) + "(" + cable_state(s) + ")";
  return "";
}

// Puts text (UTF-8, one line) on the Windows clipboard. A message-only window owns it: without an
// owner, SetClipboardData fails after EmptyClipboard.
std::string do_clipboard(const std::string& text, std::string& msg) {
  std::wstring w = widen(text);
  HWND owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
  if (!owner) return "no window for the clipboard";
  std::string e;
  bool open = false;
  for (int i = 0; i < 10 && !(open = OpenClipboard(owner) != 0); ++i) Sleep(10);  // another program may hold it
  if (!open) {
    e = "the clipboard is in use by another program";
  } else {
    EmptyClipboard();
    size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    void* p = mem ? GlobalLock(mem) : nullptr;
    if (!p) {
      e = "out of memory";
      if (mem) GlobalFree(mem);
    } else {
      memcpy(p, w.c_str(), bytes);
      GlobalUnlock(mem);
      if (!SetClipboardData(CF_UNICODETEXT, mem)) { e = "SetClipboardData failed"; GlobalFree(mem); }
    }
    CloseClipboard();
  }
  DestroyWindow(owner);
  if (e.empty()) msg = fmt("%zu characters", w.size());
  return e;
}

std::wstring own_dir() {
  wchar_t buf[2048];
  DWORD n = GetModuleFileNameW(g_self, buf, 2048);
  std::wstring s(buf, n);
  return s.substr(0, s.find_last_of(L"\\/") + 1);
}

void run() {
  std::wstring dir = own_dir();
  std::string in, out;
  FILE* f = nullptr;
  if (_wfopen_s(&f, (dir + L"request.txt").c_str(), L"rb") == 0 && f) {
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) in.append(buf, n);
    fclose(f);
  }
  size_t pos = 0;
  while (pos < in.size()) {
    size_t nl = in.find('\n', pos);
    if (nl == std::string::npos) nl = in.size();
    std::string line = in.substr(pos, nl - pos);
    pos = nl + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) continue;
    std::vector<std::string> a;
    for (size_t s = 0;;) {
      size_t t = line.find('\t', s);
      a.push_back(line.substr(s, t == std::string::npos ? t : t - s));
      if (t == std::string::npos) break;
      s = t + 1;
    }
    std::string id = a.size() > 1 ? a[1] : a[0], msg, e;
    if (a[0] == "apply") {
      e = do_apply(a, msg);
    } else if (a[0] == "probe" && a.size() == 3) {
      std::vector<PatByte> pat;
      uint8_t* hit = nullptr;
      e = parse_bytes(a[2], true, pat) ? find_unique(pat, hit) : "bad 'find' bytes";
      if (e.empty()) msg = "found once at " + rva(hit);
    } else if (a[0] == "revert" && a.size() == 2) {
      e = "not active";
      for (size_t i = 0; i < g_patches.size(); ++i)
        if (g_patches[i].id == id) { e = revert_at(i, msg); break; }
    } else if (a[0] == "revert_all") {
      size_t n = 0;
      for (size_t i = g_patches.size(); i-- > 0;) {
        std::string m, pid = g_patches[i].id, r = revert_at(i, m);
        if (r.empty()) ++n; else e += (e.empty() ? "" : "; ") + pid + ": " + r;
      }
      msg = fmt("%zu restored", n);
    } else if (a[0] == "list" && a.size() == 3) {
      e = do_list(a, msg);
    } else if (a[0] == "mkdir" && a.size() == 2) {
      id = "mkdir";
      e = do_mkdir(a[1]);
    } else if (a[0] == "dll_hash" && a.size() == 2) {
      OpenFiles files;
      e = hash_dlls(widen(a[1]), files, msg);
    } else if (a[0] == "dll_load" && a.size() == 4) {
      e = do_dll_load(a);
    } else if (a[0] == "dll_call" && a.size() == 5) {
      e = do_dll_call(a, msg);
    } else if (a[0] == "cables_probe") {
      e = cables_probe(msg);
    } else if (a[0] == "cables_on" && a.size() == 2) {
      id = "cables_on";
      e = cables_on(a[1], msg);
    } else if (a[0] == "cables_peek" && a.size() == 2) {
      e = cables_peek(a[1], msg);
    } else if (a[0] == "cables_peek_device" && a.size() == 2) {
      e = cables_peek(a[1], msg, kActorTags);
    } else if (a[0] == "cables_off") {
      e = cables_off(msg);
#ifdef DCTMK_TEST
    } else if (a[0] == "test_module" && a.size() == 2) {
      g_test_module = reinterpret_cast<uint8_t*>(strtoull(a[1].c_str(), nullptr, 16));
      msg = "module set";
    } else if (a[0] == "test_block") {
      msg = fmt("%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_cable_block)));
#endif
    } else if (a[0] == "clipboard" && a.size() == 2) {
      id = "clipboard";
      e = do_clipboard(a[1], msg);
    } else if (a[0] == "selftest") {
      e = do_selftest(msg);
    } else if (dctmk_hooks_command(a, msg, e)) {
      if (a[0] == "hooks" || a[0] == "events" || a[0] == "hook_remove_all") id = a[0];
    } else if (dctmk_keys_command(a, msg, e)) {
      id = a[0];
    } else {
      e = "unknown command";
    }
    out += id + "\t" + (e.empty() ? "ok\t" + msg : "error\t" + e) + "\n";
  }
  if (_wfopen_s(&f, (dir + L"result.txt").c_str(), L"wb") == 0 && f) {
    fwrite(out.data(), 1, out.size(), f);
    fclose(f);
  }
}

}  // namespace

// For dctmk_hooks.cpp.
std::string dctmk_find_unique(const char* pattern, uint8_t*& result) {
  std::vector<PatByte> pat;
  if (!parse_bytes(pattern, true, pat)) return "bad pattern";
  return find_unique(pat, result);
}
bool dctmk_patch_overlaps(const uint8_t* p, size_t n, std::string& who) {
  for (auto& q : g_patches)
    if (p < q.addr + q.original.size() && q.addr < p + n) { who = "code patch '" + q.id + "'"; return true; }
  if (g_cable_found)
    for (auto& s : g_cable_sites)
      if (strcmp(cable_state(s), "original") && p < s.addr + s.len && s.addr < p + n) {
        who = std::string("longer cables (") + s.key + ")";
        return true;
      }
  return false;
}
std::string dctmk_rva(const uint8_t* p) { return rva(p); }
bool dctmk_in_code(const uint8_t* p, size_t n) { return in_code(p, n); }
CRITICAL_SECTION& dctmk_lock() { return g_lock; }

// Signature-compatible with lua_CFunction; returns no Lua values.
extern "C" __declspec(dllexport) int dctmk_run(void*) {
  EnterCriticalSection(&g_lock);
  try { run(); } catch (...) {}  // a missing result.txt tells Lua it failed
  LeaveCriticalSection(&g_lock);
  return 0;
}

BOOL APIENTRY DllMain(HMODULE m, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    g_self = m;
    InitializeCriticalSection(&g_lock);
    dctmk_hooks_init();
    dctmk_keys_init();
    DisableThreadLibraryCalls(m);
  }
  return TRUE;
}
