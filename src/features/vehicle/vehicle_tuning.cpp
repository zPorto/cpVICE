// cpVICE - Vehicle tab, mod shop: per-part options of the car you drive, random look, max
// performance, paint / livery (+ rainbow paint) and number plate parts.
//
// How it works (see docs/features/vehicle_mods.md, "Mod shop"):
//  * The car's mod component (component 0x1E of the vehicle entity) holds its kit hash at
//    +0x2E0 and the parts currently fitted at +0x304 (u32 count) / +0x308 (item pointers,
//    item+0x20 = part hash). Both are read by the game's own fitting worker (RVA 0x3D1E200).
//  * Kits and parts live in two of the game's sorted asset registries: header pointer
//    (u32 count +0x14, u32 offsets +0x18, sorted flag +0x20/+0x21) and a shared data base;
//    a record's hash is at record+0x20. Kit registry at image+0xA922F20, part registry at
//    image+0xAB83EB8, data base at image+0xAB83EC0 (proven by the game's own lookups).
//  * A kit lists its parts directly and through part-set lists; every part record points to
//    a definition whose +0xC is the slot the part goes into and +0x10 its text label.
//  * Names come from the game's own text store (image+0xAB44380, "TextMetaDataStore").
//  * Fitting/removing uses the game's natives (fit / remove / does-the-car-take-it).
// Every read is fault-safe. A route whose bytes differ is logged and the pages grey out.
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <deque>
#include <mutex>
#include <random>
#include <unordered_map>

using namespace cpv;

namespace {
namespace N {
constexpr uint64_t FIT = 0xF8D9720AB9633C40;      // (Handle veh, u32 part)
constexpr uint64_t REMOVE = 0xBAF45734DD937C4E;   // (Handle veh, u32 part)
constexpr uint64_t ACCEPTS = 0x2A3EF9B7C56C783A;  // (Handle veh, u32 part) -> bool
}  // namespace N

#define HP "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 48 8D 4C 24 20 C5 F8 10 00 8B 50 10 C5 F8 29 01 E8 ?? ?? ?? ?? "
constexpr const char* kPatFit = HP "48 89 F9 48 83 C4 38 5F 5E E9";
constexpr const char* kPatAccepts = HP "48 8B 4E 08 0F B6 C0 48 89 01";
#undef HP

// The game's fitting worker: reads the fitted list (+0x304/+0x308) and the part registry.
constexpr uint32_t kRvaFitWorker = 0x3D1E200;
constexpr const char* kProofFitWorker =
    "41 57 41 56 56 57 55 53 48 83 EC 68 48 89 CE 48 8B 49 08 44 89 C3 89 D5 E8 ?? ?? ?? ?? "
    "48 85 C0 0F 84 ?? ?? ?? ?? 8B 8E 04 03 00 00 48 8B 96 08 03 00 00 41 89 E8 E8 ?? ?? ?? ?? "
    "84 C0 0F 84 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 85 C9 0F 94 C0 85 ED 0F 94 C2 08 C2 "
    "0F 85 ?? ?? ?? ?? 80 79 20 01 75 ?? 80 79 21 01 75 ?? 8B 41 14 48 85 C0 0F 84 ?? ?? ?? ?? "
    "48 8B 49 18 48 8B 15 ?? ?? ?? ??";
// The game's kit lookup: [component+0x2E0] searched in the kit registry.
constexpr uint32_t kRvaKitSite = 0x38B2C7;
constexpr const char* kProofKitSite =
    "8B 87 E0 02 00 00 4C 8B A4 24 60 01 00 00 85 C0 74 ?? 48 8B 15 ?? ?? ?? ?? 48 85 D2 74 ?? "
    "80 7A 20 01 75 ?? 80 7A 21 01 0F 85 ?? ?? ?? ?? 8B 4A 14 48 85 C9 74 ?? 48 8B 52 18 "
    "4C 8B 05 ?? ?? ?? ?? 48 C1 E1 02 45 31 C9 46 8B 1C 0A 4F 8D 14 18 4D 85 DB 4D 0F 45 DA 41 39 43 20";
constexpr uint32_t kRvaKitReg = 0xA922F20, kRvaPartReg = 0xAB83EB8, kRvaData = 0xAB83EC0;
constexpr uint32_t kRvaTextStore = 0xAB44380, kRvaTextVt = 0x61CF6B0, kRvaTextStrVt = 0x6501A20;
constexpr int kCompMods = 0x1E;
constexpr uint32_t kOffKit = 0x2E0, kOffFitCount = 0x304, kOffFitList = 0x308;
// Slots the game uses for things that are not looks (the reference leaves them out too).
constexpr uint32_t kSkipSlots[] = {0xBCBDA116, 0x2A1B3FE0, 0x6387AEDF, 0xA9EE2698, 0xD418625E, 0xEFB569F5};

enum Kind { kLook = 0, kPerf, kPaint, kLivery, kPlate };

struct Routes {
  bool proved = false, natives = false, registry = false, text = false;
} R;

// ---- game data readers ------------------------------------------------------------------------
template <class T> std::vector<T> ReadArr(uintptr_t a, size_t n) {
  std::vector<T> v(n);
  if (n && (!ent::Ok(a) || !mem::Read(a, v.data(), n * sizeof(T)))) v.clear();
  return v;
}

struct Registry {
  uintptr_t data = 0, offs = 0;
  uint32_t count = 0;
  bool sorted = false;
  bool Open(uint32_t hdrRva) {
    const uintptr_t hdr = ent::RdPtr(game::Rva(hdrRva));
    data = ent::RdPtr(game::Rva(kRvaData));
    if (!hdr || !data) return false;
    count = ent::Rd<uint32_t>(hdr + 0x14);
    offs = ent::RdPtr(hdr + 0x18);
    sorted = ent::Rd<uint8_t>(hdr + 0x20) == 1 && ent::Rd<uint8_t>(hdr + 0x21) != 1;
    return count >= 1 && count <= 200000 && offs;
  }
  uint32_t HashAt(uint32_t i) const {
    const uint32_t off = ent::Rd<uint32_t>(offs + i * 4ull);
    return off ? ent::Rd<uint32_t>(data + off + 0x20) : 0;
  }
  uintptr_t Find(uint32_t hash) const {
    if (!hash) return 0;
    if (sorted) {
      int64_t lo = 0, hi = (int64_t)count - 1;
      while (lo <= hi) {
        const int64_t mid = (lo + hi) / 2;
        const uint32_t off = ent::Rd<uint32_t>(offs + mid * 4ull);
        if (!off) return 0;
        const uint32_t h = ent::Rd<uint32_t>(data + off + 0x20);
        if (h == hash) return data + off;
        if (h < hash) lo = mid + 1; else hi = mid - 1;
      }
      return 0;
    }
    if (!indexed) {   // unsorted registry: index it once (the game scans it linearly)
      indexed = true;
      for (uint32_t off : ReadArr<uint32_t>(offs, count))
        if (off) index.emplace(ent::Rd<uint32_t>(data + off + 0x20), data + off);
    }
    const auto it = index.find(hash);
    return it != index.end() ? it->second : 0;
  }
  mutable bool indexed = false;
  mutable std::unordered_map<uint32_t, uintptr_t> index;
};

// ---- the game's text store (labels -> text) --------------------------------------------------
struct TextTable { uintptr_t slot, table, groups; uint32_t mask; };
std::vector<TextTable> g_text;

bool LoadText() {
  g_text.clear();
  const uintptr_t s = game::Rva(kRvaTextStore);
  if (!s || ent::Rd<uintptr_t>(s) != game::Rva(kRvaTextVt)) return false;
  char name[18] = {};
  if (!mem::Read(ent::RdPtr(s + 0x18), name, sizeof name) || std::memcmp(name, "TextMetaDataStore", 18) != 0) return false;
  const uintptr_t entries = ent::RdPtr(s + 0x38), bits = ent::RdPtr(s + 0x60);
  const uint32_t esz = ent::Rd<uint32_t>(s + 0x40), cap = ent::Rd<uint32_t>(s + 0x44);
  if (!entries || !bits || esz != 0x10 || cap < 1 || cap > 0xFFFF) return false;
  const auto bm = ReadArr<uint8_t>(bits, (cap + 7) / 8);
  const auto ev = ReadArr<uint64_t>(entries, cap * 2ull);
  if (bm.empty() || ev.empty()) return false;
  for (uint32_t i = 0; i < cap; ++i) {
    if (!(bm[i >> 3] >> (i & 7) & 1)) continue;
    const uintptr_t slot = (uintptr_t)ev[i * 2ull];
    if (!ent::Ok(slot)) continue;
    const uintptr_t t = ent::RdPtr(slot);
    if (!t) continue;
    const uint32_t gc = ent::Rd<uint32_t>(t), cnt = ent::Rd<uint32_t>(t + 4);
    const uintptr_t groups = ent::RdPtr(t + 8);
    if (!gc || gc > 0x10000 || (gc & (gc - 1)) || cnt > gc * 16u || !groups) continue;
    g_text.push_back({slot, t, groups, gc - 1});
  }
  return !g_text.empty();
}

std::string Text(uint32_t h) {
  if (!h) return {};
  for (const auto& t : g_text) {
    if (ent::Rd<uintptr_t>(t.slot) != t.table) continue;
    uint32_t g = (h >> 7) & t.mask;
    const uint8_t tag = (uint8_t)(h & 0x7F);
    const uint32_t probes = std::min<uint32_t>(t.mask + 1, 64);
    bool missing = false;
    for (uint32_t p = 0; p < probes && !missing; ++p, g = (g + 1) & t.mask) {
      uint8_t grp[0x110];
      if (!mem::Read(t.groups + g * 0x110ull, grp, sizeof grp)) break;
      for (int i = 0; i < 16; ++i) {
        if (grp[i] == 0x80) missing = true;
        if (grp[i] != tag) continue;
        uint32_t eh; uint64_t ptr;
        std::memcpy(&eh, grp + 0x10 + i * 16, 4);
        std::memcpy(&ptr, grp + 0x18 + i * 16, 8);
        if (eh != h || !ent::Ok((uintptr_t)ptr)) continue;
        if (ent::Rd<uintptr_t>((uintptr_t)ptr) != game::Rva(kRvaTextStrVt)) return {};
        const uintptr_t str = ent::RdPtr((uintptr_t)ptr + 8);
        if (!str) return {};
        char buf[96] = {};
        size_t n = 0;
        for (; n < sizeof buf - 1; ++n) {
          char c = 0;
          if (!mem::Read(str + n, &c, 1) || !c) break;
          const unsigned char u = (unsigned char)c;
          if (u == '\t' || u == '\n' || u == '\r') c = ' ';
          else if (u < 0x20) return {};
          buf[n] = c;
        }
        while (n && ((unsigned char)buf[n - 1] & 0xC0) == 0x80) --n;   // cut a split UTF-8 tail
        if (n && (unsigned char)buf[n - 1] >= 0xC0) --n;
        buf[n] = 0;
        std::string s(buf);
        if (s.find('~') != std::string::npos) return {};   // markup, not a plain name
        return s;
      }
    }
  }
  return {};
}

// ---- per-car option table ---------------------------------------------------------------------
struct Opt { uint32_t hash = 0; std::string name; };
struct Group { uint32_t slot = 0; std::string name; int kind = kLook; std::vector<Opt> opts; };
struct Car {
  Handle veh;
  uintptr_t comp = 0;
  uint32_t kit = 0;
  std::vector<Group> groups;
  std::unordered_map<uint32_t, std::pair<int, int>> where;   // part -> (group, option)
  std::unordered_map<uint32_t, uint32_t> fitted;              // slot -> part
  int unnamed = 0;
} C;

std::string Lower(std::string s) {
  for (auto& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}
bool Has(const std::string& s, std::initializer_list<const char*> words) {
  for (const char* w : words) if (s.find(w) != std::string::npos) return true;
  return false;
}
int Classify(const Group& g) {
  std::string all = Lower(g.name);
  for (size_t i = 0; i < g.opts.size() && i < 4; ++i) all += " " + Lower(g.opts[i].name);
  if (Has(all, {"plate"})) return kPlate;
  if (Has(all, {"livery", "vinyl", "decal", "sticker", "wrap"})) return kLivery;
  if (Has(all, {"paint", "colour", "color", "premix", "pearl", "finish"})) return kPaint;
  if (Has(all, {"engine", "transmission", "turbo", "boost", "suspension", "brake", "induction",
                "intake", "nitrous", "armor", "armour", "power ", "handling", "ecu"}))
    return kPerf;
  return kLook;
}
std::string CommonPrefix(const std::vector<Opt>& o) {
  if (o.size() < 2) return {};
  std::string p = o[0].name;
  for (const auto& x : o) {
    size_t n = 0;
    while (n < p.size() && n < x.name.size() && p[n] == x.name[n]) ++n;
    p.resize(n);
  }
  while (!p.empty() && (p.back() == ' ' || p.back() == '-' || p.back() == ':' || p.back() == '(')) p.pop_back();
  return p.size() >= 3 ? p : std::string{};
}

std::vector<uint32_t> KitParts(uintptr_t k) {
  std::vector<uint32_t> out;
  if (ent::Rd<uint8_t>(k + 0x19) != 1) return out;
  if (const uintptr_t p = ent::RdPtr(k + 0x10)) {
    const uint32_t n = ent::Rd<uint32_t>(p + 0x2C);
    if (n <= 0x10000) { auto v = ReadArr<uint32_t>(ent::RdPtr(p + 0x30), n); out.insert(out.end(), v.begin(), v.end()); }
  }
  std::vector<uint64_t> sets;
  const uint32_t n2 = ent::Rd<uint32_t>(k + 0x5C), n3 = ent::Rd<uint32_t>(k + 0x4C);
  if (n2 && n2 <= 0x1000) sets = ReadArr<uint64_t>(ent::RdPtr(k + 0x60), n2);
  if (n3 && n3 <= 0x1000)
    for (uint64_t b : ReadArr<uint64_t>(ent::RdPtr(k + 0x50), n3)) {
      if (!ent::Ok((uintptr_t)b)) continue;
      const uint32_t n = ent::Rd<uint32_t>((uintptr_t)b + 0x2C);
      if (!n || n > 0x1000) continue;
      auto v = ReadArr<uint64_t>(ent::RdPtr((uintptr_t)b + 0x30), n);
      sets.insert(sets.end(), v.begin(), v.end());
    }
  std::sort(sets.begin(), sets.end());
  sets.erase(std::unique(sets.begin(), sets.end()), sets.end());
  for (uint64_t a : sets) {
    if (!ent::Ok((uintptr_t)a)) continue;
    const uintptr_t q = ent::RdPtr((uintptr_t)a + 0x10);
    if (!q) continue;
    const uint32_t n = ent::Rd<uint32_t>(q + 0x24);
    if (!n || n > 0x10000) continue;
    auto v = ReadArr<uint32_t>(ent::RdPtr(q + 0x28), n);
    out.insert(out.end(), v.begin(), v.end());
    if (out.size() > 120000) break;
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

uintptr_t ModComp(Handle v) {
  const uintptr_t e = world::Ptr(v);
  if (!e) return 0;
  const uintptr_t c = ent::Component(e, kCompMods);
  if (!c || (ent::Rd<uintptr_t>(c + 8) & ~(uintptr_t)0xF) != e) return 0;
  return c;
}

void ReadFitted() {
  C.fitted.clear();
  if (!C.comp) return;
  const uint32_t n = ent::Rd<uint32_t>(C.comp + kOffFitCount);
  if (n > 0x200) return;
  for (uint64_t it : ReadArr<uint64_t>(ent::RdPtr(C.comp + kOffFitList), n)) {
    if (!ent::Ok((uintptr_t)it)) continue;
    const uint32_t h = ent::Rd<uint32_t>((uintptr_t)it + 0x20);
    auto w = C.where.find(h);
    if (w != C.where.end()) C.fitted[C.groups[w->second.first].slot] = h;
  }
}

// Builds the option table of the car the player drives. Script thread.
bool Rebuild(Handle v, std::string& why) {
  C = Car{};
  C.veh = v;
  C.comp = ModComp(v);
  if (!C.comp) { why = "no mod component"; return false; }
  C.kit = ent::Rd<uint32_t>(C.comp + kOffKit);
  if (!C.kit) { why = "no kit"; return false; }
  Registry kits, parts;
  if (!kits.Open(kRvaKitReg) || !parts.Open(kRvaPartReg)) { why = "registries not loaded"; return false; }
  const uintptr_t k = kits.Find(C.kit);
  if (!k) { why = "kit not in registry"; return false; }
  const auto accepted = KitParts(k);
  if (accepted.empty()) { why = "kit lists no parts"; return false; }
  if (g_text.empty() || ent::Rd<uintptr_t>(g_text[0].slot) != g_text[0].table) R.text = LoadText();
  std::unordered_map<uint32_t, int> slotIdx;
  for (uint32_t h : accepted) {
    const uintptr_t rec = parts.Find(h);
    if (!rec || ent::Rd<uint8_t>(rec + 0x19) != 1) continue;
    const uintptr_t def = ent::RdPtr(rec + 0x10);
    if (!def) continue;
    const uint32_t slot = ent::Rd<uint32_t>(def + 0xC), label = ent::Rd<uint32_t>(def + 0x10);
    if (!slot || std::find(std::begin(kSkipSlots), std::end(kSkipSlots), slot) != std::end(kSkipSlots)) continue;
    Opt o{h, Text(label)};
    if (o.name.empty()) o.name = Text(h);
    if (o.name.empty()) { char b[24]; snprintf(b, sizeof b, "#%08X", h); o.name = b; ++C.unnamed; }
    auto it = slotIdx.find(slot);
    if (it == slotIdx.end()) {
      it = slotIdx.emplace(slot, (int)C.groups.size()).first;
      C.groups.push_back(Group{slot});
    }
    C.groups[it->second].opts.push_back(std::move(o));
  }
  for (auto& g : C.groups) {
    g.name = Text(g.slot);
    if (g.name.empty()) g.name = CommonPrefix(g.opts);
    if (g.name.empty()) { char b[24]; snprintf(b, sizeof b, "Part %08X", g.slot); g.name = b; }
    g.kind = Classify(g);
  }
  std::stable_sort(C.groups.begin(), C.groups.end(), [](const Group& a, const Group& b) {
    return a.kind != b.kind ? a.kind < b.kind : a.name < b.name;
  });
  for (int gi = 0; gi < (int)C.groups.size(); ++gi)
    for (int oi = 0; oi < (int)C.groups[gi].opts.size(); ++oi) C.where[C.groups[gi].opts[oi].hash] = {gi, oi};
  ReadFitted();
  int perf = 0;
  size_t opts = 0;
  for (auto& g : C.groups) { perf += g.kind == kPerf; opts += g.opts.size(); }
  Log("vehtune: vehicle %p kit %08X: %zu accepted parts, %zu slots with %zu options, %d without a name, %d performance slots, %zu fitted",
      (void*)world::Ptr(v), C.kit, accepted.size(), C.groups.size(), opts, C.unnamed, perf, C.fitted.size());
  return !C.groups.empty() || (why = "no part has a slot", false);
}

// ---- published lists (render thread reads copies) -------------------------------------------
std::mutex g_mx;
std::vector<ui::ListEntry> g_pub[4];   // 0 parts (look+perf), 1 paint, 2 livery, 3 plate
std::string g_pubStatus;
std::atomic<uint32_t> g_ver{0};

void Publish(const char* status = nullptr) {
  std::vector<ui::ListEntry> lists[4];
  const std::string fitTxt = i18n::T("vtune.fitted");
  for (const auto& g : C.groups) {
    const int li = g.kind == kPaint ? 1 : g.kind == kLivery ? 2 : g.kind == kPlate ? 3 : 0;
    auto f = C.fitted.find(g.slot);
    for (const auto& o : g.opts) {
      const bool on = f != C.fitted.end() && f->second == o.hash;
      char d[64]; snprintf(d, sizeof d, "%08X%s%s", o.hash, on ? " - " : "", on ? fitTxt.c_str() : "");
      lists[li].push_back({(on ? "* " : "") + o.name, g.name, d, o.hash});
    }
  }
  std::string st;
  if (status) st = status;
  else if (C.groups.empty()) st = i18n::T("vtune.st.none");
  else {
    size_t n = 0;
    for (auto& g : C.groups) n += g.opts.size();
    st = i18n::F("vtune.st.ok", (int)C.groups.size(), (int)n, (int)C.fitted.size());
  }
  std::lock_guard lk(g_mx);
  for (int i = 0; i < 4; ++i) g_pub[i] = std::move(lists[i]);
  g_pubStatus = std::move(st);
  ++g_ver;
}

template <int I> const std::vector<ui::ListEntry>& ListOf() {
  static std::vector<ui::ListEntry> local;
  static uint32_t seen = ~0u;
  if (seen != g_ver.load()) {
    std::lock_guard lk(g_mx);
    local = g_pub[I];
    seen = g_ver.load();
  }
  return local;
}
std::string Status() { std::lock_guard lk(g_mx); return g_pubStatus; }

// ---- fitting queue (one part every few ticks, like the game's own shop) -------------------------
struct Job { uint32_t hash; bool remove; };
std::deque<Job> g_queue;
uint64_t g_nextFit = 0;
int g_jobsOk = 0, g_jobsRefused = 0;
bool g_pendingRefresh = false;

void Queue(uint32_t h, bool remove = false) { g_queue.push_back({h, remove}); }

bool RunJob(const Job& j) {
  const Handle v = world::PlayerVehicle();
  if (!v.Valid() || v != C.veh) { g_queue.clear(); return false; }
  auto w = C.where.find(j.hash);
  const uint32_t slot = w != C.where.end() ? C.groups[w->second.first].slot : 0;
  const uint32_t had = C.fitted.count(slot) ? C.fitted[slot] : 0;
  if (j.remove) {
    native::Call(N::REMOVE, v, j.hash);
    Log("vehtune: remove %08X on %p, slot %08X had %08X", j.hash, (void*)world::Ptr(v), slot, had);
    return true;
  }
  if (!native::Call<bool>(N::ACCEPTS, v, j.hash)) {
    Log("vehtune: %08X refused - the game says this vehicle does not take it", j.hash);
    return false;
  }
  native::Call(N::FIT, v, j.hash);
  Log("vehtune: fit %08X on %p, slot %08X had %08X", j.hash, (void*)world::Ptr(v), slot, had);
  return true;
}

// ---- user actions --------------------------------------------------------------------------------
std::mt19937 g_rng{std::random_device{}()};
bool g_rainbow = false;
int g_rainbowMs = 700;
uint32_t g_rbSlot = 0, g_rbOrig = 0;
int g_rbIdx = 0;
uint64_t g_rbNext = 0;

bool NeedCar() {
  if (world::PlayerVehicle().Valid() && !C.groups.empty() && world::PlayerVehicle() == C.veh) return true;
  ui::NotifyKey("vtune.msg.need");
  return false;
}

int RandomFill(std::initializer_list<int> kinds) {
  int n = 0;
  for (const auto& g : C.groups) {
    if (std::find(kinds.begin(), kinds.end(), g.kind) == kinds.end() || g.opts.empty()) continue;
    const auto f = C.fitted.find(g.slot);
    const uint32_t cur = f != C.fitted.end() ? f->second : 0;
    if (g.opts.size() == 1 && g.opts[0].hash == cur) continue;
    uint32_t pick;
    do pick = g.opts[std::uniform_int_distribution<size_t>(0, g.opts.size() - 1)(g_rng)].hash;
    while (g.opts.size() > 1 && pick == cur);
    Queue(pick);
    ++n;
  }
  return n;
}

int StageOf(const std::string& name) {
  int v = -1;
  for (size_t i = 0; i < name.size(); ++i)
    if (std::isdigit((unsigned char)name[i])) {
      int x = 0;
      while (i < name.size() && std::isdigit((unsigned char)name[i])) x = x * 10 + (name[i++] - '0');
      v = x;
    }
  return v;
}

int MaxPerformance() {
  int n = 0;
  for (const auto& g : C.groups) {
    if (g.kind != kPerf || g.opts.empty()) continue;
    size_t best = g.opts.size() - 1;
    int bestStage = StageOf(g.opts[best].name);
    for (size_t i = 0; i < g.opts.size(); ++i) {
      const int s = StageOf(g.opts[i].name);
      if (s > bestStage) { bestStage = s; best = i; }
    }
    const auto f = C.fitted.find(g.slot);
    if (f != C.fitted.end() && f->second == g.opts[best].hash) continue;
    Queue(g.opts[best].hash);
    ++n;
  }
  return n;
}

const Group* RainbowGroup() {
  for (const auto& g : C.groups)
    if (g.kind == kPaint && g.opts.size() > 1 && Has(Lower(g.name), {"paint", "colour", "color", "premix"})) return &g;
  for (const auto& g : C.groups)
    if (g.kind == kPaint && g.opts.size() > 1) return &g;
  return nullptr;
}

void StopRainbow() {
  if (g_rbSlot && g_rbOrig && world::PlayerVehicle() == C.veh) Queue(g_rbOrig);
  if (g_rbSlot) Log("vehtune: rainbow paint off (slot %08X back to %08X)", g_rbSlot, g_rbOrig);
  g_rbSlot = g_rbOrig = 0;
}

// ---- tick ------------------------------------------------------------------------------------
Handle g_lastVeh;
uint64_t g_seenAt = 0, g_lastFitRead = 0;
bool g_built = false;

void Prove() {
  R.proved = true;
  R.natives = native::Proven(N::FIT, kPatFit) && native::Proven(N::REMOVE, kPatFit) && native::Proven(N::ACCEPTS, kPatAccepts);
  const uintptr_t fw = game::Rva(kRvaFitWorker), ks = game::Rva(kRvaKitSite);
  const bool fwOk = fw && mem::Match(fw, kProofFitWorker) &&
                    mem::RelTarget(fw + 0x43, 3, 7) == game::Rva(kRvaPartReg) &&
                    mem::RelTarget(fw + 0x79, 3, 7) == game::Rva(kRvaData);
  const bool ksOk = ks && mem::Match(ks, kProofKitSite) &&
                    mem::RelTarget(ks + 0x12, 3, 7) == game::Rva(kRvaKitReg) &&
                    mem::RelTarget(ks + 0x3A, 3, 7) == game::Rva(kRvaData);
  R.registry = fwOk && ksOk;
  R.text = LoadText();
  Log("vehtune: mod shop route %s (natives %s, fitting worker %s, kit lookup %s, text store %s - %zu tables)",
      R.natives && R.registry ? "proven" : "REFUSED", R.natives ? "ok" : "changed", fwOk ? "ok" : "changed",
      ksOk ? "ok" : "changed", R.text ? "ok" : "unreadable (hex names)", g_text.size());
}

void Tick() {
  if (!game::Ready()) return;
  if (!R.proved) Prove();
  if (!R.natives || !R.registry) return;
  const uint64_t now = NowMs();
  const Handle v = world::PlayerVehicle();
  if (v != g_lastVeh) {
    g_lastVeh = v;
    g_seenAt = now;
    g_built = false;
    g_queue.clear();
    g_rbSlot = g_rbOrig = 0;
    C = Car{};
    Publish();
  }
  if (!v.Valid()) return;
  // Give the game a moment to stream the car's parts in before reading them.
  if (!g_built && now - g_seenAt > 1500) {
    g_built = true;
    std::string why;
    if (!Rebuild(v, why)) {
      Log("vehtune: could not read this vehicle's parts (%s)", why.c_str());
      Publish(i18n::F("vtune.st.fail", why.c_str()).c_str());
    } else {
      Publish();
    }
    g_lastFitRead = now;
  }
  if (!g_built || C.groups.empty()) return;

  if (!g_queue.empty() && now >= g_nextFit) {
    const Job j = g_queue.front();
    g_queue.pop_front();
    if (RunJob(j)) ++g_jobsOk; else ++g_jobsRefused;
    g_nextFit = now + 120;
    g_pendingRefresh = true;
    if (g_queue.empty() && g_jobsOk + g_jobsRefused > 1) {
      ui::NotifyKey("vtune.msg.batch", g_jobsOk, g_jobsOk + g_jobsRefused);
      g_jobsOk = g_jobsRefused = 0;
    } else if (g_queue.empty()) {
      g_jobsOk = g_jobsRefused = 0;
    }
  }

  if (g_rainbow) {
    if (!g_rbSlot) {
      if (const Group* g = RainbowGroup()) {
        g_rbSlot = g->slot;
        g_rbOrig = C.fitted.count(g->slot) ? C.fitted[g->slot] : 0;
        g_rbIdx = 0;
        Log("vehtune: rainbow paint on - slot %08X (%s), %zu colours, was %08X", g->slot, g->name.c_str(), g->opts.size(), g_rbOrig);
      } else {
        g_rainbow = false;
        ui::NotifyKey("vtune.msg.nopaint");
      }
    } else if (now >= g_rbNext && g_queue.empty()) {
      for (const auto& g : C.groups)
        if (g.slot == g_rbSlot && !g.opts.empty()) {
          g_rbIdx = (g_rbIdx + 1) % (int)g.opts.size();
          Queue(g.opts[g_rbIdx].hash);
          break;
        }
      g_rbNext = now + (uint64_t)std::clamp(g_rainbowMs, 150, 5000);
    }
  } else if (g_rbSlot) {
    StopRainbow();
  }

  if ((g_pendingRefresh && g_queue.empty() && now - g_nextFit > 400) || now - g_lastFitRead > 5000) {
    g_pendingRefresh = false;
    g_lastFitRead = now;
    const size_t before = C.fitted.size();
    auto old = C.fitted;
    ReadFitted();
    if (old != C.fitted || before != C.fitted.size()) Publish();
  }
}

void OnPick(const ui::ListEntry& e) {
  const uint32_t h = (uint32_t)e.data;
  script::Run([h] {
    if (!NeedCar()) return;
    auto w = C.where.find(h);
    if (w == C.where.end()) return;
    const Group& g = C.groups[w->second.first];
    const auto f = C.fitted.find(g.slot);
    const bool on = f != C.fitted.end() && f->second == h;
    Queue(h, on);   // picking the fitted option takes it off
    ui::NotifyKey(on ? "vtune.msg.off" : "vtune.msg.fit", g.opts[w->second.second].name.c_str());
  });
}

CPV_STRINGS(kStrings) = {
    {"veh.x.tune", "Mod shop", "Oficina de modificações", "Taller de modificaciones"},
    {"veh.x.tune.d", "Every part the car you drive can take, read from the game: pick one to fit it.", "Todas as peças que o carro que você dirige aceita, lidas do jogo: escolha uma para instalar.", "Todas las piezas que admite el coche que conduces, leídas del juego: elige una para montarla."},
    {"veh.x.paint", "Paint & livery", "Pintura e adesivos", "Pintura y vinilos"},
    {"veh.x.paint.d", "The car's own paint, livery and decal options, plus a rainbow paint cycle.", "As opções de pintura, adesivos e decalques do próprio carro, mais um ciclo arco-íris.", "Las opciones de pintura, vinilos y calcomanías del coche, más un ciclo arcoíris."},
    {"veh.x.plate", "Number plate", "Placa", "Matrícula"},
    {"veh.x.plate.d", "Plate styles and texts this car offers in the game.", "Estilos e textos de placa que o jogo oferece para este carro.", "Estilos y textos de matrícula que el juego ofrece para este coche."},
    {"vtune.sec.auto", "Quick changes", "Mudanças rápidas", "Cambios rápidos"},
    {"vtune.sec.parts", "Parts", "Peças", "Piezas"},
    {"vtune.sec.rainbow", "Rainbow", "Arco-íris", "Arcoíris"},
    {"veh.tune.status", "This car", "Este carro", "Este coche"},
    {"veh.tune.status.d", "What was read from the car you are driving.", "O que foi lido do carro que você está dirigindo.", "Lo que se leyó del coche que conduces."},
    {"vtune.st.none", "Get in a vehicle", "Entre em um veículo", "Sube a un vehículo"},
    {"vtune.st.ok", "%d slots, %d options, %d fitted", "%d encaixes, %d opções, %d instaladas", "%d huecos, %d opciones, %d montadas"},
    {"vtune.st.fail", "Parts not readable (%s)", "Peças ilegíveis (%s)", "Piezas ilegibles (%s)"},
    {"vtune.fitted", "fitted", "instalada", "montada"},
    {"veh.tune.random", "Random look", "Visual aleatório", "Aspecto aleatorio"},
    {"veh.tune.random.d", "Fits a random option in every cosmetic slot (body, wheels, lights, paint...).", "Instala uma opção aleatória em cada encaixe estético (carroceria, rodas, luzes, pintura...).", "Monta una opción al azar en cada hueco estético (carrocería, ruedas, luces, pintura...)."},
    {"veh.tune.max", "Max performance", "Desempenho máximo", "Rendimiento máximo"},
    {"veh.tune.max.d", "Fits the highest stage of every performance part (engine, gearbox, turbo, brakes, suspension...).", "Instala o estágio mais alto de cada peça de desempenho (motor, câmbio, turbo, freios, suspensão...).", "Monta la etapa más alta de cada pieza de rendimiento (motor, caja, turbo, frenos, suspensión...)."},
    {"veh.tune.refresh", "Read the car again", "Ler o carro de novo", "Volver a leer el coche"},
    {"veh.tune.refresh.d", "Re-reads the parts list if it looks incomplete.", "Lê a lista de peças de novo se ela parecer incompleta.", "Vuelve a leer la lista de piezas si parece incompleta."},
    {"veh.tune.parts", "All parts", "Todas as peças", "Todas las piezas"},
    {"veh.tune.parts.d", "Type to filter by part or slot. Enter fits it; on a fitted part (*) it takes it off.", "Digite para filtrar por peça ou encaixe. Enter instala; numa peça instalada (*) remove.", "Escribe para filtrar por pieza o hueco. Enter la monta; en una montada (*) la quita."},
    {"veh.paint.list", "Paint", "Pintura", "Pintura"},
    {"veh.paint.list.d", "The paint and finish options of this car. Enter fits one.", "As opções de pintura e acabamento deste carro. Enter instala.", "Las opciones de pintura y acabado de este coche. Enter monta una."},
    {"veh.livery.list", "Livery & decals", "Adesivos e decalques", "Vinilos y calcomanías"},
    {"veh.livery.list.d", "Liveries, vinyls and decals of this car. Enter fits one.", "Adesivos, vinis e decalques deste carro. Enter instala.", "Vinilos, rotulaciones y calcomanías de este coche. Enter monta uno."},
    {"veh.paint.random", "Random paint", "Pintura aleatória", "Pintura aleatoria"},
    {"veh.paint.random.d", "Picks a random option in every paint slot.", "Escolhe uma opção aleatória em cada encaixe de pintura.", "Elige una opción al azar en cada hueco de pintura."},
    {"veh.livery.random", "Random livery", "Adesivo aleatório", "Vinilo aleatorio"},
    {"veh.livery.random.d", "Picks a random livery/decal option.", "Escolhe um adesivo/decalque aleatório.", "Elige un vinilo/calcomanía al azar."},
    {"veh.paint.rainbow", "Rainbow paint", "Pintura arco-íris", "Pintura arcoíris"},
    {"veh.paint.rainbow.d", "Cycles the car through its paint colours; the value is the time per colour in ms. Off puts the old colour back.", "Alterna o carro entre as cores de pintura; o valor é o tempo por cor em ms. Desligar volta a cor antiga.", "Cambia el coche entre sus colores de pintura; el valor es el tiempo por color en ms. Al apagar vuelve el color anterior."},
    {"veh.plate.list", "Plate options", "Opções de placa", "Opciones de matrícula"},
    {"veh.plate.list.d", "Plate styles/texts the game has for this car. Enter fits one.", "Estilos/textos de placa que o jogo tem para este carro. Enter instala.", "Estilos/textos de matrícula que el juego tiene para este coche. Enter monta uno."},
    {"veh.plate.random", "Random plate", "Placa aleatória", "Matrícula aleatoria"},
    {"veh.plate.random.d", "Picks a random plate option.", "Escolhe uma opção de placa aleatória.", "Elige una opción de matrícula al azar."},
    {"veh.plate.note", "Custom text", "Texto próprio", "Texto propio"},
    {"veh.plate.note.d", "Typing your own plate text has no known route in this game version yet; use the game's plate options above.", "Ainda não há rota conhecida para digitar o texto da placa nesta versão; use as opções do jogo acima.", "Aún no hay ruta conocida para escribir el texto de la matrícula en esta versión; usa las opciones del juego de arriba."},
    {"vtune.na", "not available", "indisponível", "no disponible"},
    {"vtune.msg.need", "Mod shop: get in a vehicle and wait a second for its parts to be read.", "Oficina: entre em um veículo e espere um segundo para as peças serem lidas.", "Taller: sube a un vehículo y espera un segundo a que se lean sus piezas."},
    {"vtune.msg.fit", "Fitting %s", "Instalando %s", "Montando %s"},
    {"vtune.msg.off", "Taking off %s", "Removendo %s", "Quitando %s"},
    {"vtune.msg.queued", "%d part(s) queued", "%d peça(s) na fila", "%d pieza(s) en cola"},
    {"vtune.msg.none", "Nothing to change on this car.", "Nada para mudar neste carro.", "Nada que cambiar en este coche."},
    {"vtune.msg.batch", "Mod shop: %d of %d parts fitted.", "Oficina: %d de %d peças instaladas.", "Taller: %d de %d piezas montadas."},
    {"vtune.msg.nopaint", "This car has no paint options to cycle.", "Este carro não tem opções de pintura para alternar.", "Este coche no tiene opciones de pintura para alternar."},
};

void QueueAction(int (*fn)()) {
  script::Run([fn] {
    if (!NeedCar()) return;
    const int n = fn();
    if (n) ui::NotifyKey("vtune.msg.queued", n); else ui::NotifyKey("vtune.msg.none");
  });
}
}  // namespace

CPV_GROUP(VehicleTuning, 35) {
  i18n::Add(kStrings);
  auto& tab = ui::Tab("vehicle");
  auto ok = [] { return game::Ready() && R.proved && R.natives && R.registry; };
  const char* U = "common.unavailable";

  auto& t = tab.Sub("veh.x.tune");
  t.Info("veh.tune.status", [] { return Status(); });
  t.Separator("vtune.sec.auto");
  t.Action("veh.tune.random", [] { QueueAction([] { return RandomFill({kLook, kPaint, kLivery}); }); }).When(ok, U);
  t.Action("veh.tune.max", [] { QueueAction([] { return MaxPerformance(); }); }).When(ok, U);
  t.Action("veh.tune.refresh", [] { script::Run([] { g_lastVeh = Handle{}; }); }).When(ok, U);
  t.Separator("vtune.sec.parts");
  t.List("veh.tune.parts", &ListOf<0>, &OnPick).When(ok, U);

  auto& p = tab.Sub("veh.x.paint");
  p.Info("veh.tune.status", [] { return Status(); });
  p.List("veh.paint.list", &ListOf<1>, &OnPick).When(ok, U);
  p.List("veh.livery.list", &ListOf<2>, &OnPick).When(ok, U);
  p.Action("veh.paint.random", [] { QueueAction([] { return RandomFill({kPaint}); }); }).When(ok, U);
  p.Action("veh.livery.random", [] { QueueAction([] { return RandomFill({kLivery}); }); }).When(ok, U);
  p.Separator("vtune.sec.rainbow");
  p.ToggleInt("veh.paint.rainbow", &g_rainbow, &g_rainbowMs, 150, 5000, 50, "%d ms").When(ok, U).NoSave();

  auto& pl = tab.Sub("veh.x.plate");
  pl.Info("veh.tune.status", [] { return Status(); });
  pl.List("veh.plate.list", &ListOf<3>, &OnPick).When(ok, U);
  pl.Action("veh.plate.random", [] { QueueAction([] { return RandomFill({kPlate}); }); }).When(ok, U);
  pl.Info("veh.plate.note", [] { return i18n::T("vtune.na"); });

  script::Every("veh.tuning", &Tick);
  features::OnShutdown([] {
    script::RunSync([] {
      g_rainbow = false;
      if (g_rbSlot && g_rbOrig && world::PlayerVehicle() == C.veh && world::PlayerVehicle().Valid()) {
        native::Call(N::FIT, C.veh, g_rbOrig);
        Log("vehtune: unload - rainbow paint put back to %08X", g_rbOrig);
      }
      g_rbSlot = g_rbOrig = 0;
      g_queue.clear();
    }, 800);
  });
}
