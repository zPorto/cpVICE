#include "common.hpp"
#include <windows.h>
#include <shlobj.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace cpv {

float Vec3::Len() const { return std::sqrt(x * x + y * y + z * z); }
Vec3 Vec3::Norm() const { float l = Len(); return l > 1e-6f ? Vec3{x / l, y / l, z / l} : Vec3{}; }

const std::wstring& DataDir() {
  static std::wstring dir = [] {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    std::wstring d = (n && n < MAX_PATH) ? std::wstring(buf) : std::wstring(L".");
    d += L"\\cpVICE\\";
    SHCreateDirectoryExW(nullptr, d.c_str(), nullptr);
    return d;
  }();
  return dir;
}

uint64_t NowMs() { return GetTickCount64(); }

static std::mutex g_logMx;
static FILE* g_log = nullptr;

void Log(const char* fmt, ...) {
  char msg[2048];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof msg, fmt, ap);
  va_end(ap);
  SYSTEMTIME t;
  GetLocalTime(&t);
  char line[2200];
  snprintf(line, sizeof line, "[%02d:%02d:%02d.%03d] %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, msg);
  std::lock_guard lk(g_logMx);
  if (!g_log) {
    std::wstring p = DataDir() + L"log.txt";
    std::wstring prev = DataDir() + L"log.prev.txt";
    MoveFileExW(p.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);
    g_log = _wfsopen(p.c_str(), L"w", _SH_DENYWR);
  }
  if (g_log) { fputs(line, g_log); fflush(g_log); }
  OutputDebugStringA(line);
}

}  // namespace cpv
