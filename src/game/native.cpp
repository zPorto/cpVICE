// Native handler table and invoker.
//
// The title registers ~6800 script natives. Each handler is a small function:
//     cmp dword ptr [rcx+10h], 0     ; status
//     js  err
//     ...                            ; read args from [rcx], write result to [rcx+8]
//  err:
//     mov rax, [rsi] ; mov rcx, <64-bit hash> ; mov [rax], rcx ; jmp back
// Walking .pdata and fingerprinting that shape recovers hash -> handler without any table
// offsets, so it survives rebuilds of the title.
#include "engine.hpp"
#include <windows.h>
#include <unordered_map>

namespace cpv {
namespace {
std::unordered_map<uint64_t, native::Handler> g_table;
std::mutex g_faultMx;
std::unordered_map<uint64_t, int> g_faults;

uint8_t B(uintptr_t a) { uint8_t v = 0; mem::Read(a, &v, 1); return v; }

bool Classify(uintptr_t fn, uint32_t len, uint64_t& hash) {
  uint32_t lim = len < 0x40 ? len : 0x40;
  if (lim < 12) return false;
  uint8_t code[0x40] = {};
  if (!mem::Read(fn, code, lim)) return false;
  uint32_t i = 0;
  for (; i + 0xb < lim; i++)
    if (code[i] == 0x83 && code[i + 1] == 0x79 && code[i + 2] == 0x10 && code[i + 3] == 0) break;
  if (i + 0xb >= lim) return false;
  uint32_t end = (i + 0x10 < lim) ? i + 0x10 : lim;
  uintptr_t tgt = 0;
  for (uint32_t k = i + 4; k + 3 <= end; k++) {
    if (code[k] == 0x78) { tgt = fn + k + 2 + (int8_t)code[k + 1]; break; }
    if (k + 6 <= lim && code[k] == 0x0F && code[k + 1] == 0x88) {
      int32_t d; memcpy(&d, code + k + 2, 4); tgt = fn + k + 6 + d; break;
    }
  }
  if (!tgt || !game::InText(tgt)) return false;
  uint8_t stub[0x20] = {};
  if (!mem::Read(tgt, stub, sizeof stub)) return false;
  for (int d = 0; d < 0x10; d++) {
    if (stub[d] == 0x48 && stub[d + 1] >= 0xB8 && stub[d + 1] <= 0xBF) {
      memcpy(&hash, stub + d + 2, 8);
      return hash != 0;
    }
  }
  return false;
}

int SafeInvoke(native::Handler h, native::Context* c) {
  __try {
    h(c);
    return 1;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}

// The global native lock every handler takes: a recursive lock whose 64-bit word holds the
// owner's title thread id in its high half; recursion count at +0x10. Thread id lives at
// TLS[0] + 0x1454. Located through a known handler (0x2DFE46C8D8A0DAA1).
uintptr_t g_lock = 0;
using UnlockFn = void(__fastcall*)(uintptr_t);
UnlockFn g_unlock = nullptr;

void FindNativeLock() {
  uintptr_t h = (uintptr_t)native::Get(0x2DFE46C8D8A0DAA1ull);
  if (!h || !mem::Match(h, "56 57 53 48 83 EC 30 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8")) return;
  g_lock = mem::RelTarget(h + 0x10, 3, 7);
  for (int i = 0x20; i < 0x60; i++) {
    if (B(h + i) == 0xE9) {
      uintptr_t t = mem::CallTarget(h + i);
      if (game::InText(t) && mem::Match(t, "48 8B 01 FF 49 10 75")) { g_unlock = (UnlockFn)t; break; }
    }
  }
  Log("natives: native lock %p, release %p", (void*)g_lock, (void*)g_unlock);
}

void ReleaseLockIfOwned() {
  if (!g_lock || !g_unlock) return;
  uintptr_t tls = __readgsqword(0x58), blk = 0;
  uint32_t me = 0;
  uint64_t word = 0;
  int32_t depth = 0;
  if (!mem::Read(tls, &blk, 8) || !mem::Read(blk + 0x1454, &me, 4)) return;
  if (!mem::Read(g_lock, &word, 8) || !mem::Read(g_lock + 0x10, &depth, 4)) return;
  if ((uint32_t)(word >> 32) == me && depth > 0) {
    __try { g_unlock(g_lock); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    Log("natives: released the native lock after a fault");
  }
}
}  // namespace

size_t engine::BuildNatives() {
  uintptr_t base = game::Base();
  if (!base) return 0;
  IMAGE_DOS_HEADER dos{};
  IMAGE_NT_HEADERS64 nt{};
  if (!mem::Read(base, &dos, sizeof dos) || !mem::Read(base + dos.e_lfanew, &nt, sizeof nt)) return 0;
  auto& dir = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
  if (!dir.VirtualAddress || dir.Size < 12) return 0;
  size_t count = dir.Size / sizeof(RUNTIME_FUNCTION);
  std::vector<RUNTIME_FUNCTION> rf(count);
  if (!mem::Read(base + dir.VirtualAddress, rf.data(), count * sizeof(RUNTIME_FUNCTION))) return 0;
  g_table.clear();
  g_table.reserve(8192);
  for (auto& f : rf) {
    if (f.EndAddress <= f.BeginAddress) continue;
    uint64_t h = 0;
    uintptr_t fn = base + f.BeginAddress;
    if (Classify(fn, f.EndAddress - f.BeginAddress, h)) g_table.emplace(h, reinterpret_cast<native::Handler>(fn));
  }
  Log("natives: %zu handlers resolved from %zu functions", g_table.size(), count);
  FindNativeLock();
  return g_table.size();
}

native::Handler native::Get(uint64_t hash) {
  auto it = g_table.find(hash);
  return it == g_table.end() ? nullptr : it->second;
}
size_t native::Count() { return g_table.size(); }

uintptr_t native::Proven(uint64_t hash, std::string_view pattern) {
  uintptr_t h = (uintptr_t)Get(hash);
  if (!h) { Log("natives: %016llX is missing", (unsigned long long)hash); return 0; }
  if (!pattern.empty() && !mem::Match(h, pattern)) {
    Log("natives: %016llX at %p changed shape (proof failed)", (unsigned long long)hash, (void*)h);
    return 0;
  }
  return h;
}

uintptr_t native::Inner(uint64_t hash, int offset, std::string_view pattern) {
  uintptr_t h = Proven(hash, pattern);
  if (!h) return 0;
  uint8_t op = B(h + offset);
  if (op != 0xE8 && op != 0xE9) {
    Log("natives: %016llX +0x%X is not a call (0x%02X)", (unsigned long long)hash, offset, op);
    return 0;
  }
  uintptr_t t = mem::CallTarget(h + offset);
  return game::InText(t) ? t : 0;
}

bool native::InvokeRaw(uint64_t hash, uint64_t* args, int argc, void* ret) {
  (void)argc;
  Handler h = Get(hash);
  if (!h) return false;
  {
    std::lock_guard lk(g_faultMx);
    auto it = g_faults.find(hash);
    if (it != g_faults.end() && it->second >= 3) return false;
  }
  Context c{};
  c.args = args;
  c.ret = ret;
  c.status = 0;
  if (SafeInvoke(h, &c)) return true;
  ReleaseLockIfOwned();
  std::lock_guard lk(g_faultMx);
  int n = ++g_faults[hash];
  Log("natives: %016llX faulted (%d)%s", (unsigned long long)hash, n, n >= 3 ? " - disabled for this session" : "");
  return false;
}
}  // namespace cpv
