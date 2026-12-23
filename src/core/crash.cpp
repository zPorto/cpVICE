// Crash diagnostics: a vectored exception handler that records serious exceptions (with the
// module+offset of the fault and return addresses found on the stack) to crash.txt, plus
// one-shot stage markers and the debug.ini switches used to isolate a faulty subsystem.
// Writes go through a raw file handle with no locks, so it is safe inside the handler.
#include "common.hpp"
#include "../game/game.hpp"
#include <cstdio>

namespace cpv {
namespace {
HANDLE g_file = INVALID_HANDLE_VALUE;
PVOID g_veh = nullptr;
std::atomic<int> g_count{0};
constexpr int kMaxReports = 24;

void Write(const char* s) {
  if (g_file == INVALID_HANDLE_VALUE) return;
  DWORD n = 0;
  WriteFile(g_file, s, (DWORD)strlen(s), &n, nullptr);
}

// "module.dll+0x1234", "title+0x4F677A0" or the raw address.
void Where(uintptr_t a, char* out, size_t cap) {
  if (game::InImage(a)) { snprintf(out, cap, "title+0x%llX", (unsigned long long)(a - game::Base())); return; }
  HMODULE m = nullptr;
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(a), &m) && m) {
    char path[MAX_PATH] = {};
    GetModuleFileNameA(m, path, MAX_PATH);
    const char* name = strrchr(path, '\\');
    snprintf(out, cap, "%s+0x%llX", name ? name + 1 : path, (unsigned long long)(a - (uintptr_t)m));
    return;
  }
  snprintf(out, cap, "%p", (void*)a);
}

bool IsCode(uintptr_t a) {
  if (a < 0x10000 || a > 0x7FFFFFFFFFFF) return false;
  MEMORY_BASIC_INFORMATION mbi;
  if (!VirtualQuery((void*)a, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return false;
  return (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

bool Serious(DWORD code) {
  switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: case EXCEPTION_ILLEGAL_INSTRUCTION: case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO: case EXCEPTION_STACK_OVERFLOW: case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_BREAKPOINT: case 0xC0000374 /*heap corruption*/: case 0xC0000409 /*stack buffer overrun*/:
      return true;
    default:
      return false;
  }
}

LONG CALLBACK Handler(EXCEPTION_POINTERS* ep) {
  const EXCEPTION_RECORD* er = ep->ExceptionRecord;
  if (!Serious(er->ExceptionCode)) return EXCEPTION_CONTINUE_SEARCH;
  if (g_probeDepth > 0 && er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;   // fault-safe read
  int n = g_count.fetch_add(1);
  if (n >= kMaxReports) return EXCEPTION_CONTINUE_SEARCH;
  char line[512], at[160];
  SYSTEMTIME t;
  GetLocalTime(&t);
  Where((uintptr_t)er->ExceptionAddress, at, sizeof at);
  snprintf(line, sizeof line, "[%02d:%02d:%02d.%03d] #%d exception 0x%08lX at %s, thread %lu", t.wHour, t.wMinute,
           t.wSecond, t.wMilliseconds, n + 1, er->ExceptionCode, at, GetCurrentThreadId());
  Write(line);
  if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
    snprintf(line, sizeof line, " (%s %p)", er->ExceptionInformation[0] == 8 ? "execute" : er->ExceptionInformation[0] ? "write" : "read",
             (void*)er->ExceptionInformation[1]);
    Write(line);
  }
  Write("\r\n    stack:");
  // Return addresses on the stack that point into executable memory, nearest first.
  auto* sp = reinterpret_cast<uintptr_t*>(ep->ContextRecord->Rsp);
  int found = 0;
  for (int i = 0; i < 512 && found < 12; i++) {
    uintptr_t v = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), sp + i, &v, sizeof v, nullptr)) break;
    if (!IsCode(v)) continue;
    Where(v, at, sizeof at);
    snprintf(line, sizeof line, " %s", at);
    Write(line);
    found++;
  }
  Write("\r\n");
  return EXCEPTION_CONTINUE_SEARCH;
}
}  // namespace

void InstallCrashLog() {
  if (g_veh) return;
  std::wstring p = DataDir() + L"crash.txt";
  g_file = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  Write("cpVICE " CPV_VERSION " exception log. Exceptions the game recovers from are listed too; the last\r\n"
        "entries before a crash are the interesting ones.\r\n");
  g_veh = AddVectoredExceptionHandler(1, &Handler);
}

void RemoveCrashLog() {
  if (g_veh) RemoveVectoredExceptionHandler(g_veh);
  g_veh = nullptr;
  if (g_file != INVALID_HANDLE_VALUE) CloseHandle(g_file);
  g_file = INVALID_HANDLE_VALUE;
}

void Crumb(const char* stage) {
  static std::mutex mx;
  static std::vector<std::string> seen;
  {
    std::lock_guard lk(mx);
    for (auto& s : seen) if (s == stage) return;
    seen.emplace_back(stage);
  }
  Log("stage: %s", stage);
}

bool DebugFlag(const char* key) {
  std::wstring p = DataDir() + L"debug.ini";
  std::wstring k(key, key + strlen(key));
  if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) {
    const wchar_t* text =
        L"; cpVICE troubleshooting switches. Set one to 0 and restart the game to turn that part off.\r\n"
        L"[debug]\r\noverlay=1\r\nscript=1\r\ninput=1\r\nworldtick=1\r\n";
    HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
      DWORD n;
      WriteFile(f, "\xFF\xFE", 2, &n, nullptr);
      WriteFile(f, text, (DWORD)(wcslen(text) * sizeof(wchar_t)), &n, nullptr);
      CloseHandle(f);
    }
  }
  return GetPrivateProfileIntW(L"debug", k.c_str(), 1, p.c_str()) != 0;
}
}  // namespace cpv
