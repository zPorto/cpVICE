// Mid-function hooks (see midhook.hpp). Own stub generator + instruction relocation;
// MinHook only does whole-function detours, its bundled hde64 length decoder is reused here.
#include "midhook.hpp"
#include <windows.h>
#include <intrin.h>
#include <map>
#include "../../third_party/minhook/src/hde/hde64.h"

namespace cpv::midhook {
namespace {

constexpr size_t kStubSize = 0x1000;
constexpr size_t kFlagOff = 0xF00;   // byte inside the stub page: 1 = call the callback
constexpr int kMaxFaults = 16;

struct Entry {
  std::string name;
  uintptr_t site = 0;
  size_t stolen = 0;
  uint8_t orig[32]{};
  uint8_t* stub = nullptr;
  Callback cb = nullptr;
  std::atomic<bool> on{true};
  std::atomic<int> faults{0};
};

std::mutex g_mx;
std::map<std::string, Entry*> g_hooks;
std::atomic<long> g_inflight{0};

// ---- instruction decoding ----------------------------------------------------------------
struct Insn {
  size_t len = 0;
  int ripDisp = -1;        // offset of a rip-relative disp32, or -1
  int rel = -1;            // offset of a relative branch immediate, or -1
  int relSize = 0;         // 1 or 4
  uint8_t op0 = 0, op1 = 0;  // first opcode byte(s) after prefixes (for branch widening)
  int opOff = 0;           // offset of the opcode byte
};

size_t ModrmTail(const uint8_t* p, int* ripDispAt, size_t base) {
  // p points at the modrm byte; returns bytes used by modrm+sib+disp.
  uint8_t modrm = p[0];
  uint8_t mod = modrm >> 6, rm = modrm & 7;
  size_t n = 1;
  if (mod == 3) return n;
  if (rm == 4) {
    uint8_t sib = p[1];
    n++;
    if (mod == 0 && (sib & 7) == 5) return n + 4;
  } else if (mod == 0 && rm == 5) {
    if (ripDispAt) *ripDispAt = (int)(base + n);
    return n + 4;
  }
  if (mod == 1) n += 1;
  else if (mod == 2) n += 4;
  return n;
}

// VEX (C4/C5) instructions are not understood by hde64.
bool DecodeVex(const uint8_t* p, Insn& out) {
  size_t i = 0;
  if (p[0] == 0x67) i++;   // address-size prefix is the only legal one before VEX
  uint8_t map = 1;
  if (p[i] == 0xC5) { i += 2; }
  else if (p[i] == 0xC4) { map = p[i + 1] & 0x1F; i += 3; }
  else return false;
  if (map < 1 || map > 3) return false;
  uint8_t op = p[i++];
  if (map == 1 && op == 0x77) { out.len = i; return true; }   // vzeroupper / vzeroall
  int rip = -1;
  i += ModrmTail(p + i, &rip, i);
  bool imm8 = map == 3 || (map == 1 && (op == 0x70 || op == 0x71 || op == 0x72 || op == 0x73 ||
                                        op == 0xC2 || op == 0xC4 || op == 0xC5 || op == 0xC6));
  if (imm8) i++;
  out.len = i;
  out.ripDisp = rip;
  return true;
}

bool Decode(const uint8_t* p, Insn& out) {
  out = {};
  if (p[0] == 0xC4 || p[0] == 0xC5 || (p[0] == 0x67 && (p[1] == 0xC4 || p[1] == 0xC5)))
    return DecodeVex(p, out);
  if (p[0] == 0x62) return false;   // EVEX: not expected in this title
  hde64s hs{};
  unsigned n = hde64_disasm(p, &hs);
  if (!n || (hs.flags & F_ERROR)) return false;
  out.len = n;
  size_t immSize = (hs.flags & F_IMM64) ? 8 : (hs.flags & F_IMM32) ? 4 : (hs.flags & F_IMM16) ? 2
                 : (hs.flags & F_IMM8) ? 1 : 0;
  if ((hs.flags & F_MODRM) && hs.modrm_mod == 0 && hs.modrm_rm == 5)
    out.ripDisp = (int)(n - immSize - 4);
  if (hs.flags & F_RELATIVE) {
    out.relSize = (hs.flags & F_IMM8) ? 1 : 4;
    out.rel = (int)(n - out.relSize);
    out.opOff = (int)(n - out.relSize - (hs.opcode == 0x0F ? 2 : 1));
    out.op0 = hs.opcode;
    out.op1 = hs.opcode2;
  }
  return true;
}

bool Fits32(int64_t v) { return v >= INT32_MIN && v <= INT32_MAX; }

// Copies [src, src+len) to dst (which will run at address dst), re-encoding what depends on
// the address. Returns the bytes written, or 0 if something cannot be relocated.
size_t Relocate(const uint8_t* src, size_t len, uint8_t* dst, char* why, size_t whyLen) {
  size_t i = 0, o = 0;
  uintptr_t srcLo = (uintptr_t)src, srcHi = srcLo + len;
  while (i < len) {
    Insn in;
    if (!Decode(src + i, in) || in.len == 0) {
      snprintf(why, whyLen, "cannot decode the instruction at +%zu", i);
      return 0;
    }
    if (i + in.len > len) {
      snprintf(why, whyLen, "stolen length cuts the instruction at +%zu", i);
      return 0;
    }
    uintptr_t from = (uintptr_t)(src + i), to = (uintptr_t)(dst + o);
    if (in.rel >= 0) {
      int64_t d = in.relSize == 1 ? (int8_t)src[i + in.rel] : *(const int32_t*)(src + i + in.rel);
      uintptr_t target = from + in.len + d;
      if (target > srcLo && target < srcHi) {
        snprintf(why, whyLen, "branch at +%zu jumps inside the stolen bytes", i);
        return 0;
      }
      if (in.relSize == 4) {
        memcpy(dst + o, src + i, in.len);
        int64_t nd = (int64_t)target - (int64_t)(to + in.len);
        if (!Fits32(nd)) { snprintf(why, whyLen, "branch at +%zu out of reach", i); return 0; }
        int32_t v = (int32_t)nd;
        memcpy(dst + o + in.rel, &v, 4);
        o += in.len;
      } else {
        // widen short branches
        uint8_t op = src[i + in.opOff];
        if (in.opOff != (int)0 || in.len != 2) {
          snprintf(why, whyLen, "prefixed short branch at +%zu", i);
          return 0;
        }
        size_t nl;
        if (op == 0xEB) { dst[o] = 0xE9; nl = 5; }
        else if (op >= 0x70 && op <= 0x7F) { dst[o] = 0x0F; dst[o + 1] = (uint8_t)(0x80 + (op - 0x70)); nl = 6; }
        else { snprintf(why, whyLen, "loop/jrcxz at +%zu cannot be moved", i); return 0; }
        int64_t nd = (int64_t)target - (int64_t)(to + nl);
        if (!Fits32(nd)) { snprintf(why, whyLen, "branch at +%zu out of reach", i); return 0; }
        int32_t v = (int32_t)nd;
        memcpy(dst + o + nl - 4, &v, 4);
        o += nl;
      }
    } else if (in.ripDisp >= 0) {
      memcpy(dst + o, src + i, in.len);
      int32_t d = *(const int32_t*)(src + i + in.ripDisp);
      uintptr_t target = from + in.len + d;
      int64_t nd = (int64_t)target - (int64_t)(to + in.len);
      if (!Fits32(nd)) { snprintf(why, whyLen, "rip operand at +%zu out of reach", i); return 0; }
      int32_t v = (int32_t)nd;
      memcpy(dst + o + in.ripDisp, &v, 4);
      o += in.len;
    } else {
      memcpy(dst + o, src + i, in.len);
      o += in.len;
    }
    i += in.len;
  }
  return o;
}

// ---- stub memory ---------------------------------------------------------------------------
uint8_t* AllocNear(uintptr_t site) {
  SYSTEM_INFO si;
  GetSystemInfo(&si);
  const uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
  const uintptr_t range = 0x70000000;   // stay well inside +-2 GB
  uintptr_t lo = site > range ? site - range : gran;
  uintptr_t hi = site + range;
  // Upwards first (past the image), then downwards.
  for (int dir = 0; dir < 2; dir++) {
    uintptr_t a = (site + gran) & ~(gran - 1);
    if (dir == 1) a = (site & ~(gran - 1)) - gran;
    while (a > lo && a < hi) {
      MEMORY_BASIC_INFORMATION mbi{};
      if (!VirtualQuery((void*)a, &mbi, sizeof mbi)) break;
      if (mbi.State == MEM_FREE) {
        uintptr_t start = ((uintptr_t)mbi.BaseAddress + gran - 1) & ~(gran - 1);
        uintptr_t end = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        if (dir == 1) start = (end - kStubSize) & ~(gran - 1);
        if (start >= (uintptr_t)mbi.BaseAddress && start + kStubSize <= end) {
          void* p = VirtualAlloc((void*)start, kStubSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
          if (p) return (uint8_t*)p;
        }
      }
      if (dir == 0) a = ((uintptr_t)mbi.BaseAddress + mbi.RegionSize + gran - 1) & ~(gran - 1);
      else {
        uintptr_t b = (uintptr_t)mbi.AllocationBase ? (uintptr_t)mbi.AllocationBase : (uintptr_t)mbi.BaseAddress;
        if (b < gran) break;
        a = (b - 1) & ~(gran - 1);
      }
    }
  }
  return nullptr;
}

// Writes `n` (<= 8) code bytes at `a` as one atomic store when they sit in one aligned 8/16
// byte block, so a thread running through the site sees either the old or the new code.
bool WriteCode(uintptr_t a, const uint8_t* bytes, size_t n) {
  DWORD old = 0;
  uintptr_t blk16 = a & ~(uintptr_t)15;
  if (!VirtualProtect((void*)blk16, 32, PAGE_EXECUTE_READWRITE, &old)) return false;
  bool ok = false;
  if ((a & 7) + n <= 8) {
    volatile LONG64* q = (volatile LONG64*)(a & ~(uintptr_t)7);
    LONG64 cur = *q, want;
    do {
      want = cur;
      memcpy((uint8_t*)&want + (a & 7), bytes, n);
    } while (_InterlockedCompareExchange64(q, want, cur) != cur && ((cur = *q), true));
    ok = true;
  } else if ((a & 15) + n <= 16) {
    alignas(16) LONG64 cur[2], want[2];
    volatile LONG64* q = (volatile LONG64*)blk16;
    cur[0] = q[0]; cur[1] = q[1];
    for (;;) {
      want[0] = cur[0]; want[1] = cur[1];
      memcpy((uint8_t*)want + (a & 15), bytes, n);
      if (_InterlockedCompareExchange128(q, want[1], want[0], cur)) break;   // cur refreshed on failure
    }
    ok = true;
  } else {
    memcpy((void*)a, bytes, n);
    ok = true;
  }
  VirtualProtect((void*)blk16, 32, old, &old);
  FlushInstructionCache(GetCurrentProcess(), (void*)a, n);
  return ok;
}

// ---- dispatch --------------------------------------------------------------------------------
void NoteFault(Entry* e, DWORD code) {
  int n = ++e->faults;
  Log("midhook: '%s' callback faulted (0x%08lX, %d of %d)%s", e->name.c_str(), code, n, kMaxFaults,
      n >= kMaxFaults ? " - callback switched off" : "");
  if (n >= kMaxFaults) e->on = false;
}

int Filter(DWORD code, DWORD* out) { *out = code; return EXCEPTION_EXECUTE_HANDLER; }

void CallGuarded(Entry* e, Ctx* c) {
  DWORD code = 0;
  __try {
    e->cb(c);
  } __except (Filter(GetExceptionCode(), &code)) {
    NoteFault(e, code);
  }
}

void Dispatch(Ctx* c, Entry* e) {
  g_inflight.fetch_add(1);
  if (e && e->on.load(std::memory_order_relaxed) && e->cb) CallGuarded(e, c);
  g_inflight.fetch_sub(1);
}

// ---- stub generation -------------------------------------------------------------------------
struct Emit {
  uint8_t* base;
  size_t n = 0;
  void B(std::initializer_list<uint8_t> b) { for (uint8_t x : b) base[n++] = x; }
  void Q(uint64_t v) { memcpy(base + n, &v, 8); n += 8; }
  void D(int32_t v) { memcpy(base + n, &v, 4); n += 4; }
};

void EmitSave(Emit& e) {
  e.B({0x9C});                                       // pushfq
  e.B({0x50, 0x51, 0x52, 0x53, 0x55, 0x56, 0x57});   // rax rcx rdx rbx rbp rsi rdi
  for (uint8_t r = 0; r < 8; r++) e.B({0x41, (uint8_t)(0x50 + r)});   // r8..r15
}

void EmitCall(Emit& e, Entry* entry) {
  e.B({0x48, 0x89, 0xE1});                            // mov rcx, rsp   (Ctx*)
  e.B({0x48, 0x89, 0xE5});                            // mov rbp, rsp
  e.B({0x48, 0x83, 0xE4, 0xF0});                      // and rsp, -16
  e.B({0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00});    // sub rsp, 0x80 (shadow + xmm0-5)
  for (uint8_t r = 0; r < 6; r++)                     // movdqa [rsp+0x20+r*16], xmm r
    e.B({0x66, 0x0F, 0x7F, (uint8_t)(0x44 | (r << 3)), 0x24, (uint8_t)(0x20 + r * 16)});
  // cmp byte [rip+flag], 0 ; je skip
  e.B({0x80, 0x3D});
  size_t dispAt = e.n;
  e.D(0);
  e.B({0x00});
  int32_t rel = (int32_t)((int64_t)kFlagOff - (int64_t)e.n);
  memcpy(e.base + dispAt, &rel, 4);
  e.B({0x74, 22});                                     // je +22 (over the call sequence)
  e.B({0x48, 0xBA}); e.Q((uint64_t)entry);             // mov rdx, entry     (10)
  e.B({0x48, 0xB8}); e.Q((uint64_t)&Dispatch);         // mov rax, Dispatch  (10)
  e.B({0xFF, 0xD0});                                   // call rax           (2)
  for (uint8_t r = 0; r < 6; r++)                     // movdqa xmm r, [rsp+0x20+r*16]
    e.B({0x66, 0x0F, 0x6F, (uint8_t)(0x44 | (r << 3)), 0x24, (uint8_t)(0x20 + r * 16)});
  e.B({0x48, 0x89, 0xEC});                            // mov rsp, rbp
}

void EmitRestore(Emit& e) {
  for (int r = 7; r >= 0; r--) e.B({0x41, (uint8_t)(0x58 + r)});   // r15..r8
  e.B({0x5F, 0x5E, 0x5D, 0x5B, 0x5A, 0x59, 0x58});   // rdi rsi rbp rbx rdx rcx rax
  e.B({0x9D});                                       // popfq
}

void Unhook(Entry* e) {
  if (e->stub) e->stub[kFlagOff] = 0;
  WriteCode(e->site, e->orig, 5);
  e->on = false;
}

void WaitQuiet() {
  Sleep(20);
  for (int i = 0; i < 100 && g_inflight.load() > 0; i++) Sleep(10);
}

}  // namespace

bool Install(const char* name, uintptr_t site, size_t stolen, std::string_view proof, Callback cb, Order order) {
  if (!name || !site || !cb || stolen < 5 || stolen > 32) {
    Log("midhook: '%s' bad arguments", name ? name : "?");
    return false;
  }
  std::lock_guard lk(g_mx);
  if (g_hooks.count(name)) { Log("midhook: '%s' already installed", name); return false; }
  if (!game::InText(site) || !game::InText(site + stolen - 1)) {
    Log("midhook: '%s' site %p is not inside the title's code", name, (void*)site);
    return false;
  }
  if (!proof.empty() && !mem::Match(site, proof)) {
    Log("midhook: '%s' bytes at %p differ from the expected pattern - not hooked", name, (void*)site);
    return false;
  }
  uint8_t orig[32]{};
  if (!mem::Read(site, orig, stolen)) { Log("midhook: '%s' cannot read the site", name); return false; }
  if (orig[0] == 0xE9) { Log("midhook: '%s' site already starts with a jmp (another hook?) - not hooked", name); return false; }

  uint8_t* stub = AllocNear(site);
  if (!stub) { Log("midhook: '%s' no free memory within reach of %p", name, (void*)site); return false; }

  auto* e = new Entry();
  e->name = name;
  e->site = site;
  e->stolen = stolen;
  memcpy(e->orig, orig, stolen);
  e->stub = stub;
  e->cb = cb;

  Emit em{stub};
  char why[128] = {};
  // Relocate() resolves targets relative to the buffer address, so give it the live site.
  auto emitStolenLive = [&]() -> bool {
    size_t w = Relocate(reinterpret_cast<const uint8_t*>(site), stolen, stub + em.n, why, sizeof why);
    if (!w) return false;
    em.n += w;
    return true;
  };
  bool ok = true;
  if (order == Order::OriginalFirst) ok = emitStolenLive();
  if (ok) {
    EmitSave(em);
    EmitCall(em, e);
    EmitRestore(em);
    if (order == Order::CallbackFirst) ok = emitStolenLive();
  }
  if (ok) {
    em.B({0xFF, 0x25, 0x00, 0x00, 0x00, 0x00});   // jmp [rip+0]
    em.Q(site + stolen);
    ok = em.n < kFlagOff;
    if (!ok) snprintf(why, sizeof why, "stub too large");
  }
  if (!ok) {
    Log("midhook: '%s' not hooked - %s", name, why);
    VirtualFree(stub, 0, MEM_RELEASE);
    delete e;
    return false;
  }
  stub[kFlagOff] = 1;
  FlushInstructionCache(GetCurrentProcess(), stub, kStubSize);

  int64_t rel = (int64_t)(uintptr_t)stub - (int64_t)(site + 5);
  if (!Fits32(rel)) {
    Log("midhook: '%s' stub out of reach", name);
    VirtualFree(stub, 0, MEM_RELEASE);
    delete e;
    return false;
  }
  uint8_t jmp[5] = {0xE9};
  int32_t r32 = (int32_t)rel;
  memcpy(jmp + 1, &r32, 4);
  if (!WriteCode(site, jmp, 5)) {
    Log("midhook: '%s' could not write the jump at %p", name, (void*)site);
    VirtualFree(stub, 0, MEM_RELEASE);
    delete e;
    return false;
  }
  g_hooks[name] = e;
  Log("midhook: '%s' installed at %p (%zu bytes moved, stub %p, %s)", name, (void*)site, stolen, (void*)stub,
      order == Order::OriginalFirst ? "original first" : "callback first");
  return true;
}

void Enable(const char* name, bool on) {
  std::lock_guard lk(g_mx);
  auto it = g_hooks.find(name);
  if (it == g_hooks.end()) return;
  if (on) it->second->faults = 0;
  it->second->on = on;
}

bool Has(const char* name) {
  std::lock_guard lk(g_mx);
  return g_hooks.count(name) != 0;
}

void Remove(const char* name) {
  Entry* e = nullptr;
  {
    std::lock_guard lk(g_mx);
    auto it = g_hooks.find(name);
    if (it == g_hooks.end()) return;
    e = it->second;
    g_hooks.erase(it);
    Unhook(e);
  }
  WaitQuiet();
  Log("midhook: '%s' removed", e->name.c_str());
  // The stub page and entry are kept on purpose: a thread may still be inside the stub.
}

void RemoveAll() {
  std::vector<Entry*> gone;
  {
    std::lock_guard lk(g_mx);
    for (auto& [n, e] : g_hooks) { Unhook(e); gone.push_back(e); }
    g_hooks.clear();
  }
  if (gone.empty()) return;
  WaitQuiet();
  Log("midhook: %zu hook(s) removed", gone.size());
}

}  // namespace cpv::midhook
