// cpVICE - hardware write watch (see watch.hpp).
// DR3 is used (the last debug register, least likely to be taken by anything else). The registers
// are set from a thread of our own, so every game thread - including the one that runs the scripts
// and our script jobs - can be suspended briefly and given the watch. A vectored handler catches the
// single-step trap, records the writer and continues the game at once.
#include "watch.hpp"
#include "engine.hpp"
#include <windows.h>
#include <tlhelp32.h>
#include <atomic>
#include <thread>
#include <algorithm>
#include <cstdio>

namespace cpv::watch {
namespace {
constexpr int kMaxHits = 16;
constexpr DWORD64 kDr7Mask = (3ull << 6) | (0xFull << 28);              // L3/G3, RW3, LEN3
constexpr DWORD64 kDr7Write4 = (1ull << 6) | (1ull << 28) | (3ull << 30);  // local, write, 4 bytes

std::atomic<uintptr_t> g_addr{0};
std::atomic<bool> g_running{false}, g_stop{false};
std::thread g_thread;
PVOID g_veh = nullptr;
SRWLOCK g_lock = SRWLOCK_INIT;
Hit g_hits[kMaxHits];
int g_nHits = 0;

LONG CALLBACK OnTrap(EXCEPTION_POINTERS* ep) {
  if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
  CONTEXT* c = ep->ContextRecord;
  if (!(c->Dr6 & 8)) return EXCEPTION_CONTINUE_SEARCH;   // not DR3
  c->Dr6 = 0;
  const uintptr_t a = g_addr.load();
  if (!a) return EXCEPTION_CONTINUE_EXECUTION;
  const uint64_t regs[16] = {c->Rax, c->Rcx, c->Rdx, c->Rbx, c->Rsp, c->Rbp, c->Rsi, c->Rdi,
                             c->R8,  c->R9,  c->R10, c->R11, c->R12, c->R13, c->R14, c->R15};
  AcquireSRWLockExclusive(&g_lock);
  int i = 0;
  while (i < g_nHits && g_hits[i].rip != c->Rip) ++i;
  if (i == g_nHits && g_nHits < kMaxHits) ++g_nHits;
  if (i < g_nHits) {
    Hit& h = g_hits[i];
    h.rip = c->Rip;
    std::copy(regs, regs + 16, h.reg);
    h.value = *(volatile uint32_t*)a;   // the watched value is mapped: it was just written
    ++h.count;
  }
  ReleaseSRWLockExclusive(&g_lock);
  return EXCEPTION_CONTINUE_EXECUTION;
}

// Sets (addr != 0) or clears DR3 on every other thread of the process. Returns threads changed.
int Apply(uintptr_t addr) {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snap == INVALID_HANDLE_VALUE) return 0;
  const DWORD pid = GetCurrentProcessId(), self = GetCurrentThreadId();
  THREADENTRY32 te{sizeof te};
  int n = 0;
  for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
    if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
    HANDLE t = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
    if (!t) continue;
    if (SuspendThread(t) != (DWORD)-1) {
      alignas(16) CONTEXT c{};
      c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
      if (GetThreadContext(t, &c)) {
        c.Dr7 &= ~kDr7Mask;
        if (addr) { c.Dr3 = addr; c.Dr7 |= kDr7Write4; }
        else c.Dr3 = 0;
        n += SetThreadContext(t, &c) ? 1 : 0;
      }
      ResumeThread(t);
    }
    CloseHandle(t);
  }
  CloseHandle(snap);
  return n;
}

void Run(uintptr_t addr, uint32_t ms) {
  const int n = Apply(addr);
  Log("watch: watching %p for writes on %d threads for %u ms", (void*)addr, n, ms);
  const ULONGLONG end = GetTickCount64() + ms;
  while (!g_stop && GetTickCount64() < end) Sleep(20);
  Apply(0);
  g_running = false;
}
}  // namespace

bool Start(uintptr_t addr, uint32_t ms) {
  if (!addr || (addr & 3) || g_running.exchange(true)) return false;
  if (g_thread.joinable()) g_thread.join();
  AcquireSRWLockExclusive(&g_lock);
  g_nHits = 0;
  ReleaseSRWLockExclusive(&g_lock);
  g_addr = addr;
  g_stop = false;
  if (!g_veh) g_veh = AddVectoredExceptionHandler(1, &OnTrap);
  g_thread = std::thread(Run, addr, ms);
  return true;
}

bool Active() { return g_running.load(); }
uintptr_t Address() { return g_addr.load(); }

int Hits(Hit* out, int max) {
  AcquireSRWLockShared(&g_lock);
  const int n = std::min(max, g_nHits);
  Hit tmp[kMaxHits];
  std::copy(g_hits, g_hits + g_nHits, tmp);
  const int all = g_nHits;
  ReleaseSRWLockShared(&g_lock);
  std::sort(tmp, tmp + all, [](const Hit& a, const Hit& b) { return a.count > b.count; });
  std::copy(tmp, tmp + n, out);
  return n;
}

void Stop() {
  g_stop = true;
  if (g_thread.joinable()) g_thread.join();
  // The handler stays registered while the process lives a little longer than the watch: a trap
  // already raised on another core must still find it. It is removed at unload (Stop from shutdown).
}

std::string Describe(const Hit& h) {
  static const char* kNames[16] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
                                   "r8",  "r9",  "r10", "r11", "r12", "r13", "r14", "r15"};
  char b[1024];
  int o;
  if (game::InImage(h.rip)) o = snprintf(b, sizeof b, "game+0x%llX", (unsigned long long)(h.rip - game::Base()));
  else {
    HMODULE m = nullptr;
    char name[64] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)h.rip, &m)) {
      char path[MAX_PATH];
      GetModuleFileNameA(m, path, MAX_PATH);
      const char* s = strrchr(path, '\\');
      snprintf(name, sizeof name, "%s", s ? s + 1 : path);
    }
    o = snprintf(b, sizeof b, "%s+0x%llX", name, (unsigned long long)(h.rip - (uintptr_t)m));
  }
  o += snprintf(b + o, sizeof b - o, " (%u x, value %u)", h.count, h.value);
  for (int i = 0; i < 16 && o < (int)sizeof b - 32; ++i)
    if (i != 4) o += snprintf(b + o, sizeof b - o, " %s=%llX", kNames[i], (unsigned long long)h.reg[i]);
  uint8_t code[16];
  if (mem::Read(h.rip - 16, code, 16) && o < (int)sizeof b - 60) {
    o += snprintf(b + o, sizeof b - o, " | code before:");
    for (uint8_t c : code) o += snprintf(b + o, sizeof b - o, " %02X", c);
  }
  return b;
}

void Shutdown() {
  Stop();
  if (g_veh) { RemoveVectoredExceptionHandler(g_veh); g_veh = nullptr; }
}
}  // namespace cpv::watch
