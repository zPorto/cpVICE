#pragma once
// cpVICE - "who writes this value": a hardware write watch (CPU debug register DR3) on one 4-byte
// value, set on every thread of the game that exists when it starts. Each distinct instruction that
// writes the value is kept with the registers at that moment, so the game code (and the pointers it
// used) can be read afterwards. Runs for a limited time; cleared on Stop() and at unload.
#include <cstdint>
#include <string>

namespace cpv::watch {
struct Hit {
  uintptr_t rip = 0;        // instruction AFTER the write (data watches trap after the access)
  uint64_t reg[16] = {};    // rax rcx rdx rbx rsp rbp rsi rdi r8..r15
  uint32_t value = 0;       // the value just written
  uint32_t count = 0;       // times this instruction wrote it
};
// Starts watching `addr` (4-byte aligned) for `ms` milliseconds. False if a watch is running.
bool Start(uintptr_t addr, uint32_t ms);
bool Active();
uintptr_t Address();
// Copies the hits so far (most frequent first). Returns how many.
int Hits(Hit* out, int max);
// Clears the watch on every thread (waits for it). Safe to call when nothing runs.
void Stop();
// Stop() and remove the exception handler (DLL unload).
void Shutdown();
// One log line for a hit: "game+0xRVA (n x, value v) rax=... ..." plus the 16 code bytes before it.
std::string Describe(const Hit& h);
}  // namespace cpv::watch
