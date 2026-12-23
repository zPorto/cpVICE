#pragma once
// cpVICE - shared basics. Included by every module.
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include <functional>
#include <atomic>
#include <mutex>
#include <optional>
#include <type_traits>
#include <initializer_list>
#include <memory>

#define CPV_NAME    "cpVICE"
#include "version.hpp"  // CPV_VERSION

namespace cpv {

// Matches the game's Vec3V / Vec4V (16 bytes, w unused for positions).
struct Vec3 {
  float x = 0, y = 0, z = 0, w = 0;
  Vec3() = default;
  Vec3(float X, float Y, float Z) : x(X), y(Y), z(Z), w(0) {}
  Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
  Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
  Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
  float Dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
  float Len() const;
  Vec3 Norm() const;
};
static_assert(sizeof(Vec3) == 16);

// Script entity handle. GTA VI natives pass entities (peds, vehicles, objects, players...)
// as 16-byte opaque values built by the game (see native 0x2DFE46C8D8A0DAA1).
struct Handle {
  uint64_t lo = 0, hi = 0;
  bool Valid() const { return lo != 0 || hi != 0; }
  explicit operator bool() const { return Valid(); }
  bool operator==(const Handle& o) const { return lo == o.lo && hi == o.hi; }
  bool operator!=(const Handle& o) const { return !(*this == o); }
};
static_assert(sizeof(Handle) == 16);

// Logging (written to %LOCALAPPDATA%\cpVICE\log.txt and OutputDebugString).
void Log(const char* fmt, ...);
#define CPV_LOG(...) ::cpv::Log(__VA_ARGS__)

// Folder for settings / saves: %LOCALAPPDATA%\cpVICE\ (with trailing backslash).
const std::wstring& DataDir();

// Diagnostics (crash.cpp). InstallCrashLog() registers a vectored handler that writes the
// faulting module+offset and a short stack to crash.txt. Crumb() logs a named stage once.
void InstallCrashLog();
void RemoveCrashLog();
// Set while a fault-safe read/write (mem::Read/Write) runs on this thread: its access violations are
// expected (memory freed under a scan) and the crash log does not list them.
inline thread_local int g_probeDepth = 0;
void Crumb(const char* stage);
// debug.ini switches (default 1): overlay, script, input, worldtick.
bool DebugFlag(const char* key);

// Monotonic milliseconds.
uint64_t NowMs();

}  // namespace cpv
