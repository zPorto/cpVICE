// cpVICE - Player > Character > "Stats & daily activities": Muscle / Cardio / Focus levels, today's
// workouts, and a diagnostic watch for the fitness app. EXPERIMENTAL - mapping, expectations and
// risks in docs/features/stats.md.
//
// How the game keeps these (1.0.2.1, mapped from the reference's "skills" module and the game):
//  * Each protagonist has a "needs" object N (0xA0 bytes; Jason and Lucia sit next to each other):
//    [N+0x0C] character id (Jason 0x072B3FF4, Lucia 0xD058819F), [N+0x14] character hash
//    (Jason 0x25350E5C, Lucia 0xB3634B85), [N+0x50] -> skills block S. In S the saved levels
//    (0-based, LVL 1..4) are Muscle +0x1C, Cardio +0x28, Focus +0x34; workout counters Muscle
//    +0x20/+0x24, Cardio +0x2C/+0x30, Focus +0x38; deadline list [S+0x70] {u32 time, u32 type}
//    (type 3 Muscle, 4 Cardio, 6 Muscle follow-up). No pointer path is known yet: we remember the
//    address between sessions, look next to the other character, and otherwise search memory
//    (nearest regions first, in place, stopping as soon as both are verified).
//  * Level getter RVA 0x2ACABB0 int(charHash, skillHash) = the game's UI data store query.
//  * UI data store at [image+0xA922F98]: keys {type, sub, char} (char 0xD609028B = "current").
//    Generic int read RVA 0xC3E770 (key*), key translate RVA 0x19BBB0, provider lookup RVA
//    0x5059FD0 - used read-only by the diagnostic dump/watch to learn what the fitness app shows.
//  * Native 0xEBAF6C9480F85AE3 (charHash, skillHash, level0) raises the "skill level changed" event.
//  * In-game clock image+0xAB5CDC0 (proven by the game's read at RVA 0x5DCD46).
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <windows.h>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>
#include <algorithm>
#include <cstring>
#include <cstdio>

using namespace cpv;

namespace {
// ---- proofs ------------------------------------------------------------------------------------
constexpr uint64_t kNatLevelEvent = 0xEBAF6C9480F85AE3;
constexpr const char* kPLevelEvent =
    "56 57 48 83 EC 28 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 44 8B 40 10 8B 08 8B 50 08 E8";
constexpr const char* kPRaiser =
    "48 83 EC 38 48 8D 44 24 34 4C 8D 4C 24 30 4C 8D 54 24 2C 89 08 41 89 11 45 89 02";

constexpr uint32_t kRvaGetLevel = 0x2ACABB0;  // int(u32 charHash, u32 skillHash)
constexpr const char* kPGetLevel =
    "56 48 83 EC 40 48 8D 74 24 34 41 89 D0 41 89 C9 BA EE 0D BF 29 48 89 F1 E8 ?? ?? ?? ?? "
    "8B 46 08 48 8B 0D ?? ?? ?? ?? 48 8D 54 24 28 89 42 08 48 8B 06 48 83 C1 08 48 89 02 E8";
constexpr uint32_t kRvaDataRoot = 0xA922F98;

constexpr uint32_t kRvaDsGet = 0xC3E770;      // int(Key*): exists check, then provider->getInt
constexpr const char* kPDsGet =
    "56 48 83 EC 30 48 89 CE E8 ?? ?? ?? ?? 84 C0 74 ?? 8B 46 08 48 8D 54 24 20 48 8B 0D ?? ?? ?? ?? "
    "89 42 08 48 83 C1 08 48 8B 06 48 89 02 E8";
constexpr uint32_t kRvaDsXlat = 0x19BBB0;     // (store+8, Key* out, Key* in): resolves placeholders
constexpr const char* kPDsXlat = "41 8B 40 08 3D 8A 02 09 D6 7E ?? 3D 93 F9 54 79 74 ?? 3D 7F 15 C9 1B";
constexpr uint32_t kRvaDsFind = 0x5059FD0;    // provider*(store+8, Key*) (E9 -> body)
constexpr const char* kPDsFindBody = "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 58";

constexpr uint32_t kRvaClockRead = 0x5DCD46;
constexpr uint32_t kRvaClock = 0xAB5CDC0;

struct Char { const char* name; uint32_t id, hash; };
constexpr Char kChars[2] = {{"Jason", 0x072B3FF4, 0x25350E5C}, {"Lucia", 0xD058819F, 0xB3634B85}};
constexpr uint32_t kLuciaModel = 0xE472B687;
constexpr uint32_t kNeedsStride = 0xA0;
constexpr uintptr_t kDefaultHint = 0x174BE8E50;  // where the first in-game test found Jason

struct Skill { const char* name; uint32_t hash, off; };
constexpr Skill kSkills[3] = {{"muscle", 0xBA36579A, 0x1C}, {"cardio", 0x151FA137, 0x28}, {"focus", 0xE391E9E5, 0x34}};
constexpr int kLevels = 4;
constexpr uint32_t kDeadlineSpan = 0xE100;   // 16 in-game hours (reference)
constexpr uint32_t kCur = 0xD609028B;        // data store placeholder: current character

// Data store keys the fitness/character screens bind to (from the game's screen builders at
// 0x145730600..0x145730FC0 and 0x1410D5F40). Read-only, for the diagnostic.
struct Key { uint32_t type, sub, chr; };
constexpr Key kDsKeys[] = {
    {0x29BF0DEE, 0xBA36579A, kCur}, {0x29BF0DEE, 0x151FA137, kCur}, {0x29BF0DEE, 0xE391E9E5, kCur},
    {0x53CCC733, 0xBA36579A, kCur}, {0x53CCC733, 0x151FA137, kCur}, {0x69EEA188, 0, kCur},
    {0x2984A514, 0xBA36579A, kCur}, {0x2984A514, 0x351391B1, kCur}, {0x2984A514, 0x9C5EE034, kCur},
    {0x4E653980, 0, kCur}, {0x2DBA991C, 0, kCur}, {0xD70BB3FC, 0, kCur}, {0x523F038C, 0x785B43AA, kCur},
    {0x86C74BD6, 0, kCur}, {0xFB3E1DAE, 0x6F0783F5, kCur}, {0xFB3E1DAE, 0xA49E591C, kCur},
    {0xFB3E1DAE, 0x34D90761, kCur}, {0x5E3A0C18, 0, kCur}, {0xAB0E57F4, 0, kCur}, {0x257DB572, 0, kCur},
    {0x53F5B035, 0, 0}, {0x53F5B035, 0xD94AFE36, 0}, {0x53F5B035, 0x650F93D8, 0}, {0x53F5B035, 0xE391E9E5, 0},
    {0xDEF0D42F, 0, 0}, {0xDEF0D42F, 0xD94AFE36, 0}, {0xDEF0D42F, 0x650F93D8, 0}, {0xDEF0D42F, 0xE391E9E5, 0},
};
constexpr int kDsCount = (int)(sizeof kDsKeys / sizeof kDsKeys[0]);

// ---- state -------------------------------------------------------------------------------------
std::atomic<int> g_proof{0};
uintptr_t g_getLevel = 0, g_dsGet = 0, g_dsXlat = 0, g_dsFind = 0;
std::atomic<int> g_cur{-1};
std::atomic<int> g_level[2][3];
int g_ui[3] = {1, 1, 1};
std::atomic<uint64_t> g_hold[3];
bool g_watch = false;

std::atomic<uintptr_t> g_needs[2];
std::atomic<int> g_scan{0};                  // 0 idle, 1 running, 2 finished
std::atomic<bool> g_stop{false};
std::thread g_worker;
std::mutex g_mx;
int g_expect[2][3];
uintptr_t g_hint = kDefaultHint;             // under g_mx

struct Pending { int level[2][3]; bool daily[2]; bool any; };
Pending g_pend{};

// ---- small helpers -----------------------------------------------------------------------------
uintptr_t Follow(uintptr_t at) {
  const uint8_t op = mem::GetOr<uint8_t>(at, 0);
  if (op != 0xE8 && op != 0xE9) return 0;
  const uintptr_t t = mem::CallTarget(at);
  return game::InText(t) ? t : 0;
}
uint32_t Rva(uintptr_t a) { return a && game::InImage(a) ? (uint32_t)(a - game::Base()) : 0; }

bool Prove() {
  const int s = g_proof.load();
  if (s) return s == 1;
  if (!game::Ready()) return false;
  bool ok = true;
  const char* why = "";
  const uintptr_t h = native::Proven(kNatLevelEvent, kPLevelEvent);
  const uintptr_t thunk = h ? Follow(h + 0x2A) : 0;
  const uintptr_t raiser = thunk ? Follow(thunk) : 0;
  if (!raiser || !mem::Match(raiser, kPRaiser)) { ok = false; why = "level event native"; }
  if (ok) {
    g_getLevel = ent::Fn("stats.getlevel", kRvaGetLevel, kPGetLevel);
    if (!g_getLevel || mem::RelTarget(g_getLevel + 0x20, 3, 7) != game::Rva(kRvaDataRoot)) { ok = false; why = "level getter"; }
  }
  if (ok) {
    const uintptr_t r = game::Rva(kRvaClockRead);
    if (!mem::Match(r, "44 8B 0D") || mem::RelTarget(r, 3, 7) != game::Rva(kRvaClock + 0xC)) { ok = false; why = "game clock"; }
  }
  if (ok) {  // diagnostic readers are optional: a mismatch only disables the data-store lines
    g_dsGet = ent::Fn("stats.dsget", kRvaDsGet, kPDsGet);
    if (g_dsGet && mem::RelTarget(g_dsGet + 0x19, 3, 7) != game::Rva(kRvaDataRoot)) g_dsGet = 0;
    g_dsXlat = ent::Fn("stats.dsxlat", kRvaDsXlat, kPDsXlat);
    const uintptr_t f = ent::Fn("stats.dsfind", kRvaDsFind, "E9");
    g_dsFind = f && Follow(f) && mem::Match(Follow(f), kPDsFindBody) ? f : 0;
    Log("stats: data-store readers %s/%s/%s", g_dsGet ? "ok" : "off", g_dsXlat ? "ok" : "off", g_dsFind ? "ok" : "off");
  }
  Log(ok ? "stats: proofs ok (level getter, level event, clock)" : "stats: proof failed (%s) - rows stay off", why);
  g_proof = ok ? 1 : 2;
  return ok;
}

// ---- game reads (script thread) ----------------------------------------------------------------
int CurrentChar() {
  const uintptr_t me = ent::LocalPlayer();
  if (!me) return -1;
  const uintptr_t arch = ent::RdPtr(me + 0x20);
  if (!arch) return -1;
  return ent::Rd<uint32_t>(arch + 0x68) == kLuciaModel ? 1 : 0;
}

int GetLevel(int c, int k) {
  if (!g_getLevel || !ent::RdPtr(game::Rva(kRvaDataRoot))) return -1;
  uint64_t r = 0;
  if (!ent::Invoke(g_getLevel, &r, (uint64_t)kChars[c].hash, (uint64_t)kSkills[k].hash)) return -1;
  const int v = (int)(int32_t)(uint32_t)r;
  return v >= 0 && v < kLevels ? v : -1;
}

void ReadLevels() {
  for (int c = 0; c < 2; ++c)
    for (int k = 0; k < 3; ++k) g_level[c][k] = GetLevel(c, k);
}

int DsGet(const Key& k) {
  if (!g_dsGet || !ent::RdPtr(game::Rva(kRvaDataRoot))) return INT32_MIN;
  alignas(16) Key key = k;
  uint64_t r = 0;
  if (!ent::Invoke(g_dsGet, &r, &key)) return INT32_MIN;
  return (int)(int32_t)(uint32_t)r;
}

uintptr_t DsProvider(const Key& k) {
  const uintptr_t store = ent::RdPtr(game::Rva(kRvaDataRoot));
  if (!g_dsXlat || !g_dsFind || !store) return 0;
  alignas(16) Key in = k, out{};
  if (!ent::Invoke(g_dsXlat, nullptr, store + 8, &out, &in)) return 0;
  uint64_t r = 0;
  if (!ent::Invoke(g_dsFind, &r, store + 8, &out)) return 0;
  return ent::Ok((uintptr_t)r) ? (uintptr_t)r : 0;
}

int64_t GameNow() {
  int32_t t[7] = {};
  if (!mem::Read(game::Rva(kRvaClock), t, sizeof t)) return 0;
  const int day = t[1], mon = t[2], year = t[3], hh = t[4], mm = t[5], ss = t[6];
  if (year < 1900 || year > 2100 || mon < 0 || mon > 11 || day < 1 || day > 31 || hh < 0 || hh > 23 ||
      mm < 0 || mm > 59 || ss < 0 || ss > 59)
    return 0;
  const int y = year - (mon < 2 ? 1 : 0), m = mon + 1;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const int64_t days = (int64_t)era * 146097 + doe - 719468;
  return days * 86400 + hh * 3600 + mm * 60 + ss;
}

// ---- needs objects -----------------------------------------------------------------------------
uintptr_t SkillsOf(uintptr_t n) { return ent::RdPtr(n + 0x50); }

bool LevelsOk(uintptr_t s, int out[3]) {
  for (int k = 0; k < 3; ++k) {
    const uint32_t v = mem::GetOr<uint32_t>(s + kSkills[k].off, 0xFFFFFFFF);
    if (v >= (uint32_t)kLevels) return false;
    if (out) out[k] = (int)v;
  }
  return true;
}

bool NeedsValid(int c, uintptr_t n) {
  if (!n || !ent::Ok(n) || (n & 7)) return false;
  if (mem::GetOr<uint32_t>(n + 0x0C, 0) != kChars[c].id || mem::GetOr<uint32_t>(n + 0x14, 0) != kChars[c].hash)
    return false;
  if (!ent::RdPtr(n)) return false;
  const uintptr_t s = SkillsOf(n);
  return s && LevelsOk(s, nullptr);
}

// Valid and its levels equal what the game getter reports (expect < 0 = unknown, not checked).
bool NeedsMatches(int c, uintptr_t n, const int expect[3]) {
  if (!NeedsValid(c, n)) return false;
  int lv[3];
  if (!LevelsOk(SkillsOf(n), lv)) return false;
  for (int k = 0; k < 3; ++k) if (expect[k] >= 0 && expect[k] != lv[k]) return false;
  return true;
}

uintptr_t Needs(int c) {
  const uintptr_t n = g_needs[c].load();
  if (n && NeedsValid(c, n)) return n;
  if (n) { Log("stats: %s training data moved - looking again", kChars[c].name); g_needs[c] = 0; }
  return 0;
}

void SaveCache() {
  char b[64];
  snprintf(b, sizeof b, "%llx %llx\n", (unsigned long long)g_needs[0].load(), (unsigned long long)g_needs[1].load());
  ui::WriteText(L"stats_needs.txt", b);
}

// Cheap lookups (script thread): the remembered addresses, and the slot next to the other character.
bool QuickFind() {
  std::string text;
  unsigned long long a[2] = {0, 0};
  if (ui::ReadText(L"stats_needs.txt", text)) sscanf_s(text.c_str(), "%llx %llx", &a[0], &a[1]);
  int expect[2][3];
  for (int c = 0; c < 2; ++c) for (int k = 0; k < 3; ++k) expect[c][k] = g_level[c][k];
  for (int c = 0; c < 2; ++c)
    if (!Needs(c) && a[c] && NeedsMatches(c, (uintptr_t)a[c], expect[c])) {
      g_needs[c] = (uintptr_t)a[c];
      Log("stats: %s training data at the remembered address %p", kChars[c].name, (void*)a[c]);
    }
  for (int c = 0; c < 2; ++c) {
    const uintptr_t o = g_needs[1 - c].load();
    if (Needs(c) || !o) continue;
    for (int i = 1; i <= 32; ++i)
      for (int sgn = -1; sgn <= 1; sgn += 2) {
        const uintptr_t n = o + (intptr_t)sgn * i * kNeedsStride;
        if (!Needs(c) && NeedsMatches(c, n, expect[c])) {
          g_needs[c] = n;
          Log("stats: %s training data next to %s at %p", kChars[c].name, kChars[1 - c].name, (void*)n);
        }
      }
  }
  if (g_needs[0] || g_needs[1]) SaveCache();
  return Needs(0) && Needs(1);
}

// In-place scan of [a, end) for 8-aligned objects with the id at +0xC and the hash at +0x14.
int ScanRange(uintptr_t a, uintptr_t end, uintptr_t* outN, int* outC, int max) {
  int n = 0;
  __try {
    for (uintptr_t p = a; p + 0x18 <= end; p += 8) {
      const uint32_t id = *(const volatile uint32_t*)(p + 0xC);
      if (id != kChars[0].id && id != kChars[1].id) continue;
      const int c = id == kChars[0].id ? 0 : 1;
      if (*(const volatile uint32_t*)(p + 0x14) == kChars[c].hash && n < max) { outN[n] = p; outC[n] = c; ++n; }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
  return n;
}

// Looks through the game image's data for qwords pointing near the needs objects: candidates
// for a fixed pointer path (logged for the next version).
int ImageRefs(uintptr_t lo, uintptr_t hi, uintptr_t* outAt, uintptr_t* outVal, int max) {
  const uintptr_t b = game::Base(), e = b + game::Size();
  int n = 0;
  __try {
    for (uintptr_t p = b; p + 8 <= e && n < max; p += 8) {
      const uintptr_t v = *(const volatile uintptr_t*)p;
      if (v >= lo && v <= hi) { outAt[n] = p; outVal[n] = v; ++n; }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
  return n;
}

void Worker() {
  const uint64_t t0 = NowMs();
  int expect[2][3];
  uintptr_t hint;
  {
    std::lock_guard<std::mutex> l(g_mx);
    std::memcpy(expect, g_expect, sizeof expect);
    hint = g_hint;
  }
  struct Reg { uintptr_t base, size; };
  std::vector<Reg> regs;
  MEMORY_BASIC_INFORMATION mbi{};
  for (uintptr_t a = 0x10000; a < 0x7FFFFFFF0000ull && VirtualQuery((void*)a, &mbi, sizeof mbi) == sizeof mbi;) {
    const uintptr_t base = (uintptr_t)mbi.BaseAddress;
    const DWORD pr = mbi.Protect & 0xFF;
    if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && !(mbi.Protect & PAGE_GUARD) && pr == PAGE_READWRITE)
      regs.push_back({base, (uintptr_t)mbi.RegionSize});
    a = base + mbi.RegionSize;
  }
  // Nearest to the hint first: the objects were found around there before.
  std::sort(regs.begin(), regs.end(), [hint](const Reg& x, const Reg& y) {
    auto d = [hint](const Reg& r) {
      return hint >= r.base && hint < r.base + r.size ? 0 : hint < r.base ? r.base - hint : hint - (r.base + r.size);
    };
    return d(x) < d(y);
  });
  uint64_t bytes = 0;
  int hits = 0, regionsDone = 0;
  uintptr_t found[2] = {Needs(0), Needs(1)};
  for (const Reg& r : regs) {
    if (g_stop || (found[0] && found[1])) break;
    ++regionsDone;
    for (uintptr_t p = r.base; p < r.base + r.size && !g_stop; p += (64u << 20)) {
      const uintptr_t end = std::min<uintptr_t>(r.base + r.size, p + (64u << 20) + 0x18);
      uintptr_t ns[16];
      int cs[16];
      const int n = ScanRange(p, end, ns, cs, 16);
      bytes += end - p;
      hits += n;
      for (int i = 0; i < n; ++i)
        if (!found[cs[i]] && NeedsMatches(cs[i], ns[i], expect[cs[i]])) found[cs[i]] = ns[i];
      if (found[0] && found[1]) break;
    }
  }
  for (int c = 0; c < 2; ++c) {
    if (found[c]) g_needs[c] = found[c];
    Log("stats: %s training data %s (levels %d/%d/%d expected) at %p", kChars[c].name, found[c] ? "found" : "NOT found",
        expect[c][0], expect[c][1], expect[c][2], (void*)found[c]);
  }
  Log("stats: memory search done in %llu ms (%d of %d regions, %llu MB, %d id hits, hint %p)%s",
      (unsigned long long)(NowMs() - t0), regionsDone, (int)regs.size(), (unsigned long long)(bytes >> 20), hits,
      (void*)hint, g_stop ? " - stopped" : "");
  if (found[0] || found[1]) {
    SaveCache();
    const uintptr_t lo = std::min(found[0] ? found[0] : found[1], found[1] ? found[1] : found[0]);
    const uintptr_t hi = std::max(found[0], found[1]);
    uintptr_t at[12], val[12];
    const uint64_t t1 = NowMs();
    const int n = g_stop ? 0 : ImageRefs(lo > 0x200000 ? lo - 0x200000 : 0, hi + 0x100, at, val, 12);
    for (int i = 0; i < n; ++i)
      Log("stats: image ref +0x%X -> %p (needs %+lld)", Rva(at[i]), (void*)val[i], (long long)(intptr_t)(lo - val[i]));
    Log("stats: %d image refs near the training data (%llu ms)", n, (unsigned long long)(NowMs() - t1));
  }
  g_scan = 2;
}

void StartScan() {
  if (g_scan == 1 || g_stop) return;
  if (g_worker.joinable()) g_worker.join();
  {
    std::lock_guard<std::mutex> l(g_mx);
    for (int c = 0; c < 2; ++c)
      for (int k = 0; k < 3; ++k) g_expect[c][k] = g_level[c][k].load();
    const uintptr_t known = g_needs[0] ? g_needs[0].load() : g_needs[1].load();
    if (known) g_hint = known;
    else {
      std::string text;
      unsigned long long a = 0;
      if (ui::ReadText(L"stats_needs.txt", text) && sscanf_s(text.c_str(), "%llx", &a) == 1 && a) g_hint = (uintptr_t)a;
    }
  }
  g_scan = 1;
  Log("stats: searching memory for the training data");
  g_worker = std::thread(Worker);
}

// ---- diagnostics (script thread) ---------------------------------------------------------------
struct Snap {
  bool ok = false;
  uint32_t s[0x20] = {};          // S+0x00..0x7F as dwords
  uint32_t n[0x28] = {};          // N+0x00..0x9F
  uint32_t count = 0, dl[64][2] = {};
  int ds[kDsCount] = {};
};

void Take(int c, Snap& out) {
  out = Snap{};
  const uintptr_t n = Needs(c);
  for (int i = 0; i < kDsCount; ++i) out.ds[i] = DsGet(kDsKeys[i]);
  if (!n) return;
  const uintptr_t s = SkillsOf(n);
  mem::Read(n, out.n, sizeof out.n);
  if (!s || !mem::Read(s, out.s, sizeof out.s)) return;
  const uintptr_t x = ent::RdPtr(s + 0x70), z = x ? ent::RdPtr(x + 8) : 0;
  const uint32_t count = x ? mem::GetOr<uint32_t>(x + 0x10, 0) : 0;
  if (z && count <= 64) { out.count = count; mem::Read(z + 0x28, out.dl, count * 8); }
  out.ok = true;
}

void Hex(const char* tag, const uint32_t* d, int words) {
  for (int i = 0; i < words; i += 8) {
    char b[160];
    int o = snprintf(b, sizeof b, "stats: %s +%02X:", tag, i * 4);
    for (int j = i; j < i + 8 && j < words; ++j) o += snprintf(b + o, sizeof b - o, " %08X", d[j]);
    Log("%s", b);
  }
}

void Dump() {
  const int c = g_cur.load();
  if (c < 0) return;
  ReadLevels();
  Snap sn;
  Take(c, sn);
  Log("stats: ---- dump for %s (levels %d/%d/%d, game time %lld) ----", kChars[c].name, g_level[c][0].load(),
      g_level[c][1].load(), g_level[c][2].load(), (long long)GameNow());
  if (sn.ok) {
    Hex("N", sn.n, 0x28);
    Hex("S", sn.s, 0x20);
    Log("stats: deadlines (%u):", sn.count);
    for (uint32_t i = 0; i < sn.count; ++i) Log("stats:   [%u] time %u type %u", i, sn.dl[i][0], sn.dl[i][1]);
  } else {
    Log("stats: training data not known yet (use a level row or Complete once to find it)");
  }
  for (int i = 0; i < kDsCount; ++i) {
    const uintptr_t pv = DsProvider(kDsKeys[i]);
    const uintptr_t vt = pv ? ent::RdPtr(pv) : 0;
    const uintptr_t get = vt ? ent::RdPtr(vt + 0x68) : 0;
    Log("stats: ds {%08X,%08X,%08X} = %d  provider %p vt +0x%X get +0x%X", kDsKeys[i].type, kDsKeys[i].sub,
        kDsKeys[i].chr, sn.ds[i], (void*)pv, Rva(vt), Rva(get));
  }
}

Snap g_prev;
int g_prevChar = -1;
void Watch() {
  const int c = g_cur.load();
  if (c < 0) return;
  Snap sn;
  Take(c, sn);
  if (c != g_prevChar) { g_prev = sn; g_prevChar = c; Log("stats: watch started for %s", kChars[c].name); return; }
  const long long now = (long long)GameNow();
  for (int i = 0; i < 0x20; ++i)
    if (sn.ok && g_prev.ok && sn.s[i] != g_prev.s[i])
      Log("stats: watch %s S+0x%02X %08X -> %08X (%d -> %d) at %lld", kChars[c].name, i * 4, g_prev.s[i], sn.s[i],
          (int)g_prev.s[i], (int)sn.s[i], now);
  for (int i = 0; i < 0x28; ++i)
    if (sn.ok && g_prev.ok && sn.n[i] != g_prev.n[i] && i * 4 != 0x50 && i * 4 != 0x54)
      Log("stats: watch %s N+0x%02X %08X -> %08X at %lld", kChars[c].name, i * 4, g_prev.n[i], sn.n[i], now);
  if (sn.ok && g_prev.ok && (sn.count != g_prev.count || std::memcmp(sn.dl, g_prev.dl, sizeof sn.dl) != 0)) {
    Log("stats: watch %s deadlines %u -> %u at %lld", kChars[c].name, g_prev.count, sn.count, now);
    for (uint32_t i = 0; i < sn.count; ++i) Log("stats:   [%u] time %u type %u", i, sn.dl[i][0], sn.dl[i][1]);
  }
  for (int i = 0; i < kDsCount; ++i)
    if (sn.ds[i] != g_prev.ds[i])
      Log("stats: watch ds {%08X,%08X} %d -> %d at %lld", kDsKeys[i].type, kDsKeys[i].sub, g_prev.ds[i], sn.ds[i], now);
  g_prev = sn;
}

// ---- writes (script thread) --------------------------------------------------------------------
bool Put32(uintptr_t a, uint32_t v, const char* what) {
  const bool ok = mem::Put<uint32_t>(a, v);
  if (!ok) Log("stats: write %s failed", what);
  return ok;
}

// The reference's "reset decay" for one skill, plus (new, inferred) a fresh deadline entry when the
// list has none of that type, inserted in time order.
void ResetDay(int c, uintptr_t s, int k, int64_t now) {
  int upd = 0;
  static constexpr uint32_t kZero[3][2] = {{0x20, 0x24}, {0x2C, 0x30}, {0x38, 0}};
  for (uint32_t off : kZero[k]) if (off) Put32(s + off, 0, "counter");
  if (k < 2 && now > 0) {
    const uintptr_t x = ent::RdPtr(s + 0x70);
    const uintptr_t z = x ? ent::RdPtr(x + 8) : 0;
    const uint32_t count = x ? mem::GetOr<uint32_t>(x + 0x10, 0) : 0;
    const uint32_t cap = z ? mem::GetOr<uint32_t>(z + 8, 0) : 0, esz = z ? mem::GetOr<uint32_t>(z + 0x10, 0) : 0;
    if (x && ent::RdPtr(x) && z && esz == 8 && count <= 0x40 && count <= cap && cap <= 0x400) {
      const uint32_t want = 3 + (uint32_t)k, deadline = (uint32_t)(now + kDeadlineSpan);
      bool doneType = false, done6 = false;
      for (int i = (int)count - 1; i >= 0; --i) {
        const uintptr_t e = z + 0x28 + (uintptr_t)i * 8;
        const uint32_t type = mem::GetOr<uint32_t>(e + 4, 0);
        if (!doneType && type == want) {
          if (Put32(e, deadline, "deadline")) ++upd;
          doneType = true;
        } else if (k == 0 && !done6 && type == 6) {
          if (Put32(e, 0, "deadline")) ++upd;
          done6 = true;
        }
      }
      if (!doneType && count < cap && count < 0x40) {
        // insert keeping times ascending (entries with a larger time move up one slot)
        uint32_t ents[0x41][2] = {};
        mem::Read(z + 0x28, ents, count * 8);
        uint32_t pos = count;
        while (pos > 0 && ents[pos - 1][0] > deadline) { ents[pos][0] = ents[pos - 1][0]; ents[pos][1] = ents[pos - 1][1]; --pos; }
        ents[pos][0] = deadline; ents[pos][1] = want;
        if (mem::Write(z + 0x28, ents, (count + 1) * 8) && Put32(x + 0x10, count + 1, "deadline count")) {
          ++upd;
          Log("stats: %s %s - no deadline of type %u, added one at slot %u (time %u)", kChars[c].name, kSkills[k].name,
              want, pos, deadline);
        }
      }
    } else {
      Log("stats: %s %s deadline list not recognised (count %u cap %u size %u) - counters only", kChars[c].name,
          kSkills[k].name, count, cap, esz);
    }
  }
  Log("stats: %s %s workout marked done (%d deadline change%s, now %lld)", kChars[c].name, kSkills[k].name, upd,
      upd == 1 ? "" : "s", (long long)now);
}

void Announce(int c, int k, int level) {
  native::Call(kNatLevelEvent, (int32_t)kChars[c].hash, (int32_t)kSkills[k].hash, (int32_t)level);
}

void SetLevelNow(int c, int k, int level, uintptr_t n) {
  const uintptr_t s = SkillsOf(n);
  const int before = (int)mem::GetOr<uint32_t>(s + kSkills[k].off, 0xFFFFFFFF);
  if (before != level) Put32(s + kSkills[k].off, (uint32_t)level, "level");
  Announce(c, k, level);
  const int after = GetLevel(c, k);
  g_level[c][k] = after;
  Log("stats: %s %s save level %d -> %d (LVL %d/%d), event raised, game now reads LVL %d%s", kChars[c].name,
      kSkills[k].name, before, level, level + 1, kLevels, after + 1, after == level ? "" : " - THE GAME DID NOT FOLLOW");
}

bool ApplyPending(bool finalPass) {
  if (!g_pend.any) return true;
  bool left = false, applied = false, missing = false;
  const int64_t now = GameNow();
  for (int c = 0; c < 2; ++c) {
    bool has = g_pend.daily[c];
    for (int k = 0; k < 3; ++k) has |= g_pend.level[c][k] >= 0;
    if (!has) continue;
    const uintptr_t n = Needs(c);
    if (!n) {
      if (!finalPass) { left = true; continue; }
      for (int k = 0; k < 3; ++k)
        if (g_pend.level[c][k] >= 0) {
          Announce(c, k, g_pend.level[c][k]);
          Log("stats: %s %s - training data not found, only the level event was raised (LVL %d)", kChars[c].name,
              kSkills[k].name, g_pend.level[c][k] + 1);
        }
      if (g_pend.daily[c]) Log("stats: %s daily workouts - training data not found, nothing changed", kChars[c].name);
      missing = true;
    } else {
      if (g_pend.daily[c] && c == g_cur.load()) Dump();   // before: lets us compare with the game
      for (int k = 0; k < 3; ++k) {
        if (g_pend.level[c][k] >= 0) SetLevelNow(c, k, g_pend.level[c][k], n);
        if (g_pend.daily[c] || g_pend.level[c][k] >= 0) ResetDay(c, SkillsOf(n), k, now);
      }
      applied = true;
    }
    g_pend.daily[c] = false;
    for (int k = 0; k < 3; ++k) g_pend.level[c][k] = -1;
  }
  if (left) return false;
  g_pend.any = false;
  if (missing) ui::NotifyKey("stats.msg.notfound");
  else if (applied) ui::NotifyKey("stats.msg.done");
  return true;
}

void Queue(std::function<void(Pending&)> fill) {
  script::Run([fill = std::move(fill)] {
    if (!Prove()) { ui::NotifyKey("common.unavailable"); return; }
    if (!world::Snap().valid) { ui::NotifyKey("stats.msg.noped"); return; }
    g_cur = CurrentChar();
    if (g_cur < 0) { ui::NotifyKey("stats.msg.noped"); return; }
    ReadLevels();
    if (!g_pend.any)
      for (auto& r : g_pend.level) for (int& v : r) v = -1;
    fill(g_pend);
    g_pend.any = true;
    QuickFind();
    if (ApplyPending(false)) {
      if (!Needs(g_cur.load()) && g_scan != 1) StartScan();   // lookup-only requests (watch, dump)
      return;
    }
    if (g_scan != 1) StartScan();
    ui::NotifyKey("stats.msg.searching");
  });
}

// ---- tick --------------------------------------------------------------------------------------
uint64_t g_tRead = 0;
void Tick() {
  if (!game::Ready()) return;
  const uint64_t now = NowMs();
  if (g_pend.any && g_scan == 2) ApplyPending(true);
  if (now - g_tRead < 1000) return;
  g_tRead = now;
  if (!Prove()) return;
  if (!world::Snap().valid) { g_cur = -1; return; }
  const int c = CurrentChar();
  g_cur = c;
  if (c < 0) return;
  ReadLevels();
  for (int k = 0; k < 3; ++k) {
    const int v = g_level[c][k];
    if (v >= 0 && now >= g_hold[k]) g_ui[k] = v + 1;
  }
  if (g_watch) Watch();
}

// ---- strings -----------------------------------------------------------------------------------
CPV_STRINGS(kStrings) = {
    {"pl.x.stats", "Stats & daily activities", "Atributos e atividades diárias", "Atributos y actividades diarias"},
    {"pl.x.stats.d", "Muscle, Cardio and Focus levels and today's workouts. Experimental.",
     "Níveis de Músculo, Cardio e Foco e os treinos do dia. Experimental.",
     "Niveles de Músculo, Cardio y Enfoque y los entrenamientos del día. Experimental."},
    {"stats.sec.levels", "Levels", "Níveis", "Niveles"},
    {"stats.muscle", "Muscle", "Músculo", "Músculo"},
    {"stats.muscle.d", "Your Muscle level (LVL 1-4) as the character screen shows it. Left/Right or type a value to change it. Saved with your game. Experimental.",
     "Seu nível de Músculo (LVL 1-4) como aparece na tela do personagem. Use Esquerda/Direita ou digite para mudar. Fica salvo no jogo. Experimental.",
     "Tu nivel de Músculo (LVL 1-4) tal como lo muestra la pantalla del personaje. Izquierda/Derecha o escribe un valor para cambiarlo. Se guarda con la partida. Experimental."},
    {"stats.cardio", "Cardio", "Cardio", "Cardio"},
    {"stats.cardio.d", "Your Cardio level (LVL 1-4). Left/Right or type a value to change it. Saved with your game. Experimental.",
     "Seu nível de Cardio (LVL 1-4). Use Esquerda/Direita ou digite para mudar. Fica salvo no jogo. Experimental.",
     "Tu nivel de Cardio (LVL 1-4). Izquierda/Derecha o escribe un valor para cambiarlo. Se guarda con la partida. Experimental."},
    {"stats.focus", "Focus", "Foco", "Enfoque"},
    {"stats.focus.d", "Your Focus level (LVL 1-4), not the focus meter. Left/Right or type a value to change it. Saved with your game. Experimental.",
     "Seu nível de Foco (LVL 1-4), não a barra de foco. Use Esquerda/Direita ou digite para mudar. Fica salvo no jogo. Experimental.",
     "Tu nivel de Enfoque (LVL 1-4), no la barra de enfoque. Izquierda/Derecha o escribe un valor para cambiarlo. Se guarda con la partida. Experimental."},
    {"stats.max", "Max all (Jason & Lucia)", "Maximizar tudo (Jason e Lucia)", "Todo al máximo (Jason y Lucía)"},
    {"stats.max.d", "Puts Muscle, Cardio and Focus at LVL 4 for both characters and resets their workout timers. Saved with your game. Experimental.",
     "Coloca Músculo, Cardio e Foco no LVL 4 para os dois personagens e zera os prazos de treino. Fica salvo no jogo. Experimental.",
     "Pone Músculo, Cardio y Enfoque en LVL 4 para los dos personajes y reinicia sus plazos de entrenamiento. Se guarda con la partida. Experimental."},
    {"stats.sec.daily", "Today", "Hoje", "Hoy"},
    {"stats.daily", "Complete today's activities", "Concluir atividades de hoje", "Completar actividades de hoy"},
    {"stats.daily.d", "Resets today's workout timers for the character you play. Not confirmed to fill the fitness app yet: turn on Watch training data, do one workout and send the log. Experimental.",
     "Zera os prazos de treino de hoje do personagem atual. Ainda não confirmado que preenche o app de fitness: ligue Observar dados de treino, faça um treino e envie o log. Experimental.",
     "Reinicia los plazos de entrenamiento de hoy del personaje actual. Aún no está confirmado que llene la app de fitness: activa Observar datos de entrenamiento, haz un entrenamiento y envía el log. Experimental."},
    {"stats.sec.diag", "Diagnostics", "Diagnóstico", "Diagnóstico"},
    {"stats.watch", "Watch training data", "Observar dados de treino", "Observar datos de entrenamiento"},
    {"stats.watch.d", "While on, every change to your training data and fitness-app values is written to log.txt. Turn it on, do a workout (gym, run, punching bag, basketball, fishing) and send the log. Reads only.",
     "Enquanto ligado, toda mudança nos seus dados de treino e no app de fitness vai para o log.txt. Ligue, faça um treino (academia, corrida, saco de pancada, basquete, pesca) e envie o log. Só lê.",
     "Mientras está activo, cada cambio en tus datos de entrenamiento y en la app de fitness se escribe en log.txt. Actívalo, entrena (gimnasio, correr, saco de boxeo, baloncesto, pesca) y envía el log. Solo lee."},
    {"stats.dump", "Write training data to log", "Gravar dados de treino no log", "Escribir datos de entrenamiento en el log"},
    {"stats.dump.d", "Writes your current training data and fitness-app values to log.txt once. Reads only.",
     "Grava uma vez no log.txt seus dados de treino e valores do app de fitness. Só lê.",
     "Escribe una vez en log.txt tus datos de entrenamiento y los valores de la app de fitness. Solo lee."},
    {"stats.status", "Character data", "Dados do personagem", "Datos del personaje"},
    {"stats.status.d", "Who you are playing and whether the trainer has found their training data yet (looked up on first use).",
     "Quem você está jogando e se o trainer já achou os dados de treino (busca no primeiro uso).",
     "A quién juegas y si el trainer ya encontró sus datos de entrenamiento (se buscan en el primer uso)."},
    {"stats.st.ready", "ready", "pronto", "listo"},
    {"stats.st.search", "searching...", "buscando...", "buscando..."},
    {"stats.st.notyet", "not looked up yet", "ainda não buscado", "aún sin buscar"},
    {"stats.st.missing", "not found", "não encontrado", "no encontrado"},
    {"stats.msg.searching", "Looking for your training data - one moment.",
     "Procurando seus dados de treino - um momento.",
     "Buscando tus datos de entrenamiento - un momento."},
    {"stats.msg.done", "Stats updated.", "Atributos atualizados.", "Atributos actualizados."},
    {"stats.msg.notfound", "Training data not found; only the screen was told (may not stick).",
     "Dados de treino não encontrados; só a tela foi avisada (pode não ficar).",
     "No se encontraron los datos de entrenamiento; solo se avisó a la pantalla (puede no quedarse)."},
    {"stats.msg.dumped", "Written to log.txt.", "Gravado no log.txt.", "Escrito en log.txt."},
    {"stats.msg.noped", "Play as Jason or Lucia first.", "Jogue com Jason ou Lucia primeiro.", "Juega con Jason o Lucía primero."},
};
}  // namespace

CPV_GROUP(PlayerStats, 8) {
  i18n::Add(kStrings);
  for (auto& r : g_level) for (auto& v : r) v = -1;
  for (auto& h : g_hold) h = 0;
  for (auto& n : g_needs) n = 0;
  auto ready = [] { return game::Ready() && g_proof.load() != 2; };
  auto known = [ready] { return ready() && g_cur.load() >= 0; };

  auto& p = ui::Tab("player").Sub("pl.x.stats");
  p.Separator("stats.sec.levels");
  static const char* kRow[3] = {"stats.muscle", "stats.cardio", "stats.focus"};
  for (int k = 0; k < 3; ++k) {
    p.Int(kRow[k], &g_ui[k], 1, kLevels, 1, "LVL %d")
        .NoSave()
        .NoBind()
        .OnChange([k] {
          const int want = std::clamp(g_ui[k], 1, kLevels) - 1;
          g_hold[k] = NowMs() + 4000;
          Queue([k, want](Pending& pd) {
            const int c = g_cur.load();
            if (c >= 0) pd.level[c][k] = want;
          });
        })
        .When(known, "common.unavailable");
  }
  p.Action("stats.max", [] {
    for (auto& h : g_hold) h = NowMs() + 4000;
    Queue([](Pending& pd) {
      for (int c = 0; c < 2; ++c) {
        for (int k = 0; k < 3; ++k) pd.level[c][k] = kLevels - 1;
        pd.daily[c] = true;
      }
    });
  }).When(known, "common.unavailable");

  p.Separator("stats.sec.daily");
  p.Action("stats.daily", [] {
    Queue([](Pending& pd) {
      const int c = g_cur.load();
      if (c >= 0) pd.daily[c] = true;
    });
  }).When(known, "common.unavailable");

  p.Separator("stats.sec.diag");
  p.Toggle("stats.watch", &g_watch, [](bool on) {
    Log("stats: watch %s", on ? "ON" : "OFF");
    if (on) Queue([](Pending&) {});   // makes sure the training data is looked up
    g_prevChar = -1;
  }).NoSave().NoBind().When(known, "common.unavailable");
  p.Action("stats.dump", [] {
    Queue([](Pending&) {});
    script::Run([] { Dump(); ui::NotifyKey("stats.msg.dumped"); });
  }).NoBind().When(known, "common.unavailable");
  p.Info("stats.status", [] {
    const int c = g_cur.load();
    if (c < 0) return std::string("-");
    const char* st = g_needs[c].load() ? "stats.st.ready"
                     : g_scan.load() == 1 ? "stats.st.search"
                     : g_scan.load() == 2 ? "stats.st.missing"
                                          : "stats.st.notyet";
    return std::string(kChars[c].name) + " \xC2\xB7 " + i18n::T(st);
  });

  script::Every("player.stats", &Tick);
  features::OnShutdown([] {
    g_stop = true;
    if (g_worker.joinable()) g_worker.join();
  });
}
