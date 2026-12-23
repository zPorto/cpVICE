// cpVICE - engine entities and components (see ent.hpp for the layout).
#include "ent.hpp"
#include <cstdio>
#include <map>
#include <string>

namespace cpv::ent {
namespace {
// Game globals (RVAs, game 1.0.2.1).
constexpr uint32_t kLocalPlayer = 0xAB56E38;
// Component directory per entity kind: {kind, u32 count, u16* index map, pair* {array, stride}}.
struct Dir { int kind; uint32_t count, map, pairs; };
constexpr Dir kDirs[] = {
    {2, 0xABBDFE4, 0xABBDFF0, 0xABBE000},
    {3, 0xABBEECC, 0xABBEED8, 0xABBEEE8},
    {4, 0xABBE024, 0xABBE030, 0xABBE040},
};

using Fn8 = uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
bool RawCall(uintptr_t fn, const uint64_t* a, uint64_t* ret) {
  __try {
    uint64_t r = reinterpret_cast<Fn8>(fn)(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
    if (ret) *ret = r;
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}
using Fn10 = uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
bool RawCall10(uintptr_t fn, const uint64_t* a, uint64_t* ret) {
  __try {
    uint64_t r = reinterpret_cast<Fn10>(fn)(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9]);
    if (ret) *ret = r;
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}
}  // namespace

uint32_t Id(uintptr_t e) { return Ok(e) ? Rd<uint32_t>(e + 0x9C) : 0; }

uintptr_t LocalPlayer() {
  if (!game::Base()) return 0;
  uintptr_t p = RdPtr(game::Rva(kLocalPlayer));
  if (!p) return 0;
  uint32_t id = Id(p);
  if (Kind(id) != kKindPlayer || Slot(id) == 0x1FFFF) return 0;
  return p;
}

static const Dir* DirOf(uintptr_t e) {
  const uint32_t id = Id(e);
  if (!game::Base() || !id || Slot(id) == 0x1FFFF) return nullptr;
  for (auto& k : kDirs) if (k.kind == Kind(id)) return &k;
  return nullptr;
}

int ComponentCount(uintptr_t e) {
  const Dir* d = DirOf(e);
  const uint32_t count = d ? Rd<uint32_t>(game::Rva(d->count)) : 0;
  return count <= 0x100 ? (int)count : 0;
}

uintptr_t Component(uintptr_t e, int c) { return Component(e, c, nullptr); }

uintptr_t Component(uintptr_t e, int c, uint32_t* size) {
  if (size) *size = 0;
  if (!game::Base() || c < 0 || c > 0xFF) return 0;
  const uint32_t id = Id(e);
  if (!id) return 0;
  const Dir* d = nullptr;
  for (auto& k : kDirs) if (k.kind == Kind(id)) d = &k;
  if (!d || Slot(id) == 0x1FFFF) return 0;
  const uint32_t count = Rd<uint32_t>(game::Rva(d->count));
  if (count == 0 || count > 0x100 || (uint32_t)c >= count) return 0;
  const uintptr_t map = RdPtr(game::Rva(d->map)), pairs = RdPtr(game::Rva(d->pairs));
  if (!map || !pairs) return 0;
  const uint16_t row = Rd<uint16_t>(map + ((uint64_t)Slot(id) * count + c) * 2, 0xFFFF);
  if (row == 0xFFFF) return 0;
  const uintptr_t arr = RdPtr(pairs + (uint64_t)c * 16);
  const uint64_t stride = Rd<uint64_t>(pairs + (uint64_t)c * 16 + 8);
  if (!arr || stride == 0 || stride > 0x40000) return 0;
  const uintptr_t comp = arr + row * stride;
  if (!Ok(comp)) return 0;
  if (size) *size = (uint32_t)stride;
  return comp;
}

uintptr_t Fn(const char* name, uint32_t rva, std::string_view proof) {
  static std::mutex mx;
  static std::map<std::string, uintptr_t> cache;
  std::lock_guard lk(mx);
  auto it = cache.find(name);
  if (it != cache.end()) return it->second;
  uintptr_t a = game::Rva(rva);
  if (!a) return 0;  // not mapped yet: try again later
  if (!game::InText(a) || (!proof.empty() && !mem::Match(a, proof))) {
    // Dump what is really there, so a host that rewrites code at load time shows up in the log.
    uint8_t got[32] = {};
    char hex[32 * 3 + 1] = {};
    if (mem::Read(a, got, sizeof got))
      for (size_t i = 0; i < sizeof got; i++) snprintf(hex + i * 3, 4, "%02X ", got[i]);
    Log("ent: %s at +0x%X does not match this game build - left off (bytes: %s)", name, rva,
        hex[0] ? hex : "unreadable");
    a = 0;
  }
  cache[name] = a;
  return a;
}

bool Call(uintptr_t fn, uint64_t* ret, std::initializer_list<uint64_t> args) {
  if (!fn || args.size() > 8) return false;
  uint64_t a[8] = {};
  size_t i = 0;
  for (uint64_t v : args) a[i++] = v;
  if (!RawCall(fn, a, ret)) {
    Log("ent: call to %p faulted", (void*)fn);
    return false;
  }
  return true;
}
bool Call10(uintptr_t fn, uint64_t* ret, const uint64_t (&args)[10]) {
  if (!fn) return false;
  if (!RawCall10(fn, args, ret)) {
    Log("ent: call to %p faulted", (void*)fn);
    return false;
  }
  return true;
}
}  // namespace cpv::ent
