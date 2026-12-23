// Image location, fault-safe memory access, patterns and byte patches.
#include "engine.hpp"
#include <windows.h>
#include <winternl.h>

namespace cpv {
namespace {
uintptr_t g_base = 0;
size_t g_size = 0;
uintptr_t g_textLo = 0, g_textHi = 0;

bool GuardedRead(uintptr_t a, void* dst, size_t n) {
  __try {
    memcpy(dst, reinterpret_cast<const void*>(a), n);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}
bool GuardedWrite(uintptr_t a, const void* src, size_t n) {
  __try {
    memcpy(reinterpret_cast<void*>(a), src, n);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}
bool RawRead(uintptr_t a, void* dst, size_t n) {
  ++g_probeDepth;
  const bool ok = GuardedRead(a, dst, n);
  --g_probeDepth;
  return ok;
}
bool RawWrite(uintptr_t a, const void* src, size_t n) {
  ++g_probeDepth;
  const bool ok = GuardedWrite(a, src, n);
  --g_probeDepth;
  return ok;
}

uintptr_t ScanRaw(const uint8_t* lo, size_t len, const int* pat, size_t n, const uint8_t* anchor, size_t aLen, size_t aOff) {
  const uint8_t* hi = lo + len - n;
  __try {
    for (const uint8_t* c = lo + aOff; c <= hi + aOff;) {
      c = static_cast<const uint8_t*>(memchr(c, anchor[0], (hi + aOff) - c + 1));
      if (!c) break;
      if (!memcmp(c, anchor, aLen)) {
        const uint8_t* s = c - aOff;
        bool ok = true;
        for (size_t k = 0; k < n; k++)
          if (pat[k] >= 0 && s[k] != (uint8_t)pat[k]) { ok = false; break; }
        if (ok) return (uintptr_t)s;
      }
      c++;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
  return 0;
}

struct Pattern {
  std::vector<int> bytes;  // -1 = wildcard
};
Pattern Parse(std::string_view s) {
  Pattern p;
  size_t i = 0;
  while (i < s.size()) {
    while (i < s.size() && s[i] == ' ') i++;
    if (i >= s.size()) break;
    if (s[i] == '?') {
      p.bytes.push_back(-1);
      while (i < s.size() && s[i] == '?') i++;
    } else {
      auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
      int v = hex(s[i]) << 4 | hex(s[i + 1]);
      p.bytes.push_back(v & 0xFF);
      i += 2;
    }
  }
  return p;
}

// Validate a mapped PE that looks like the Xbox title (has an .xbld section, big image).
bool LooksLikeTitle(uintptr_t base, size_t* sizeOut, uintptr_t* tLo, uintptr_t* tHi) {
  IMAGE_DOS_HEADER dos{};
  if (!RawRead(base, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
  if (dos.e_lfanew <= 0 || dos.e_lfanew > 0x1000) return false;
  IMAGE_NT_HEADERS64 nt{};
  if (!RawRead(base + dos.e_lfanew, &nt, sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE) return false;
  if (nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 || nt.OptionalHeader.SizeOfImage < 0x4000000) return false;
  uintptr_t sh = base + dos.e_lfanew + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + nt.FileHeader.SizeOfOptionalHeader;
  bool xbld = false;
  for (int i = 0; i < nt.FileHeader.NumberOfSections && i < 32; i++) {
    IMAGE_SECTION_HEADER s{};
    if (!RawRead(sh + i * sizeof s, &s, sizeof s)) return false;
    if (!memcmp(s.Name, ".xbld", 5)) xbld = true;
    if (!memcmp(s.Name, ".text", 5)) { *tLo = base + s.VirtualAddress; *tHi = *tLo + s.Misc.VirtualSize; }
  }
  if (!xbld || !*tLo) return false;
  *sizeOut = nt.OptionalHeader.SizeOfImage;
  return true;
}

bool TryAt(uintptr_t base, const char* how) {
  size_t sz = 0;
  uintptr_t lo = 0, hi = 0;
  if (!base || !LooksLikeTitle(base, &sz, &lo, &hi)) return false;
  // Committed? The .text must be readable.
  uint8_t probe;
  if (!RawRead(lo, &probe, 1)) return false;
  g_textLo = lo; g_textHi = hi; g_size = sz;
  g_base = base;
  Log("image: title at %p (size 0x%zX, .text %p-%p) via %s", (void*)base, sz, (void*)lo, (void*)hi, how);
  return true;
}
}  // namespace

// ---- game:: ----------------------------------------------------------------------------
uintptr_t game::Base() { return g_base; }
size_t game::Size() { return g_size; }
bool game::InImage(uintptr_t a) { return g_base && a >= g_base && a < g_base + g_size; }
bool game::InText(uintptr_t a) { return a >= g_textLo && a < g_textHi; }

bool engine::LocateImage(uint32_t timeoutMs) {
  uint64_t start = NowMs();
  for (;;) {
    // 1) Host loaded it as a module.
    if (TryAt((uintptr_t)GetModuleHandleW(L"game_scarlett_master.exe"), "loader module")) return true;
    // 2) Manually mapped hosts point the PEB image base at the title.
    PPEB peb = reinterpret_cast<PPEB>(__readgsqword(0x60));
    uintptr_t pebBase = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t*>(peb) + 0x10);
    if (TryAt(pebBase, "PEB image base")) return true;
    // 3) Virtual memory scan for a mapped title image.
    MEMORY_BASIC_INFORMATION mbi{};
    for (uintptr_t a = 0x10000; a < 0x7FFFFFFF0000ull && VirtualQuery((void*)a, &mbi, sizeof mbi); a = (uintptr_t)mbi.BaseAddress + mbi.RegionSize) {
      if (mbi.State == MEM_COMMIT && (uintptr_t)mbi.AllocationBase == (uintptr_t)mbi.BaseAddress &&
          !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && mbi.RegionSize >= 0x1000) {
        if (TryAt((uintptr_t)mbi.BaseAddress, "memory scan")) return true;
      }
      if (mbi.RegionSize == 0) break;
    }
    if (NowMs() - start > timeoutMs) return false;
    Sleep(500);
  }
}

// ---- mem:: ------------------------------------------------------------------------------
bool mem::Read(uintptr_t a, void* dst, size_t n) { return a >= 0x10000 && RawRead(a, dst, n); }

bool mem::Write(uintptr_t a, const void* src, size_t n) {
  if (a < 0x10000) return false;
  if (RawWrite(a, src, n)) return true;
  DWORD old = 0;
  if (!VirtualProtect((void*)a, n, PAGE_EXECUTE_READWRITE, &old)) return false;
  bool ok = RawWrite(a, src, n);
  VirtualProtect((void*)a, n, old, &old);
  FlushInstructionCache(GetCurrentProcess(), (void*)a, n);
  return ok;
}

uintptr_t mem::Chain(uintptr_t base, std::initializer_list<ptrdiff_t> offs) {
  uintptr_t p = base;
  size_t i = 0, n = offs.size();
  for (ptrdiff_t o : offs) {
    if (!p) return 0;
    if (++i == n) return p + o;
    uintptr_t next = 0;
    if (!Read(p + o, &next, sizeof next)) return 0;
    p = next;
  }
  return p;
}

bool mem::Match(uintptr_t addr, std::string_view pattern) {
  if (!addr) return false;
  Pattern p = Parse(pattern);
  std::vector<uint8_t> buf(p.bytes.size());
  if (!Read(addr, buf.data(), buf.size())) return false;
  for (size_t i = 0; i < buf.size(); i++)
    if (p.bytes[i] >= 0 && buf[i] != (uint8_t)p.bytes[i]) return false;
  return true;
}

uintptr_t mem::Scan(std::string_view pattern, uintptr_t start, size_t len) {
  if (!start) { start = g_textLo; len = g_textHi - g_textLo; }
  if (!start || !len) return 0;
  Pattern p = Parse(pattern);
  size_t n = p.bytes.size();
  if (!n || n > len) return 0;
  // Anchor on the longest run of fixed bytes.
  size_t bestOff = 0, bestLen = 0;
  for (size_t i = 0; i < n;) {
    if (p.bytes[i] < 0) { i++; continue; }
    size_t j = i;
    while (j < n && p.bytes[j] >= 0) j++;
    if (j - i > bestLen) { bestLen = j - i; bestOff = i; }
    i = j;
  }
  if (!bestLen) return 0;
  std::vector<uint8_t> anchor;
  for (size_t i = 0; i < bestLen; i++) anchor.push_back((uint8_t)p.bytes[bestOff + i]);
  return ScanRaw(reinterpret_cast<const uint8_t*>(start), len, p.bytes.data(), n, anchor.data(), bestLen, bestOff);
}

uintptr_t mem::RelTarget(uintptr_t insn, int dispOffset, int insnLen) {
  int32_t d = 0;
  if (!insn || !Read(insn + dispOffset, &d, 4)) return 0;
  return insn + insnLen + d;
}

// ---- mem::Patch -------------------------------------------------------------------------
bool mem::Patch::Apply(uintptr_t addr, const std::vector<uint8_t>& bytes, const char* expect) {
  if (addr_) Restore();
  if (!addr || bytes.empty()) return false;
  if (expect && !Match(addr, expect)) {
    Log("patch: bytes at %p differ from the expected pattern - not patched", (void*)addr);
    return false;
  }
  orig_.resize(bytes.size());
  if (!Read(addr, orig_.data(), orig_.size())) return false;
  if (!Write(addr, bytes.data(), bytes.size())) return false;
  addr_ = addr;
  return true;
}
void mem::Patch::Restore() {
  if (!addr_) return;
  Write(addr_, orig_.data(), orig_.size());
  addr_ = 0;
  orig_.clear();
}
mem::Patch::~Patch() { Restore(); }

}  // namespace cpv
