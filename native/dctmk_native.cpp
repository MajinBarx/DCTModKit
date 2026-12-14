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
//   list    <dir|file> <path>      (names separated by "/"; "?name" = unusable for Lua)
//   mkdir   <path>
//   dll_hash <folder>              (checksum over all *.dll directly in the folder)
//   dll_load <folder> <file> <checksum>   (refused if the checksum is another one)
//   dll_call <folder> <file> <function> <argument as hex>   (result: "s" + text as hex, or "n" for NULL)
// Byte fields are hex ("84 C0 74"); <find> may contain ?? wildcards.
// Result, one line per command:  <id> TAB ok|error TAB <message>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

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

// Searches the executable sections of the main module.
std::string find_unique(const std::vector<PatByte>& pat, uint8_t*& result) {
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

  auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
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
  return fmt("exe+0x%llX", static_cast<unsigned long long>(
      p - reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr))));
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
    } else if (a[0] == "selftest") {
      e = do_selftest(msg);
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
    DisableThreadLibraryCalls(m);
  }
  return TRUE;
}
