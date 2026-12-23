// cpVICE - Player > Character > "Stats & daily activities": Muscle / Cardio / Focus levels, today's
// Strength and Cardio workouts, and Focus points. EXPERIMENTAL - mapping, expectations and risks in
// docs/features/stats.md.
//
// How the game keeps these (1.0.2.1, mapped statically and confirmed with the in-game watch log):
//  * Each protagonist has a "needs" object N (0xA0 bytes; Jason and Lucia sit next to each other):
//    [N+0x0C] character id (Jason 0x072B3FF4, Lucia 0xD058819F), [N+0x14] character hash
//    (Jason 0x25350E5C, Lucia 0xB3634B85), [N+0x50] -> skills block S. In S the saved levels
//    (0-based, LVL 1..4) are Muscle +0x1C, Cardio +0x28, Focus +0x34; workout counters Muscle
//    +0x20/+0x24 (progress, sessions), Cardio +0x2C/+0x30, Focus points +0x38; timer list [S+0x70]
//    {u32 time, u32 type} (seen: 0/1 cardio/strength pending, 2 strength +12 h, 3/4 strength/cardio
//    done today +16 h, 8/9/10 meals). No pointer path is known yet: we remember the
//    address between sessions, look next to the other character, and otherwise search memory
//    (nearest regions first, in place, stopping as soon as both are verified).
//  * Level getter RVA 0x2ACABB0 int(charHash, skillHash) = the game's UI data store query.
//  * UI data store at [image+0xA922F98]: keys {type, sub, char} (char 0xD609028B = "current").
//  * Native 0xEBAF6C9480F85AE3 (charHash, skillHash, level0) raises the "skill level changed" event.
//  * In-game clock image+0xAB5CDC0 (proven by the game's read at RVA 0x5DCD46).
#include "../features.hpp"
#include "../shared.hpp"
#include "../../game/ent.hpp"
#include "../../game/watch.hpp"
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
constexpr uint32_t kDeadlineSpan = 0xE100;   // 16 in-game hours: what the game adds after a session
constexpr int kFocusMax = 100000;

// ---- state -------------------------------------------------------------------------------------
std::atomic<int> g_proof{0};
uintptr_t g_getLevel = 0;
std::atomic<int> g_cur{-1};
std::atomic<int> g_level[2][3];
int g_ui[3] = {1, 1, 1};
std::atomic<uint64_t> g_hold[3];
int g_focusUi = 0;                           // Focus points row (current character)
std::atomic<bool> g_focusKnown{false};       // the row shows a value read from the game
std::atomic<uint64_t> g_focusHold{0};
// A Focus write is checked 6 s later: the game may put its own value back. Meanwhile a hardware
// write watch on S+0x38 records which game code writes it (and with which pointers).
struct FocusCheck { uint64_t at = 0; int c = -1; uint32_t want = 0, before = 0; uintptr_t s = 0; };
FocusCheck g_focusCheck;

std::atomic<uintptr_t> g_needs[2];
std::atomic<int> g_scan{0};                  // 0 idle, 1 running, 2 finished
std::atomic<bool> g_stop{false};
std::thread g_worker;
std::mutex g_mx;
int g_expect[2][3];
uintptr_t g_hint = kDefaultHint;             // under g_mx

// focusSet: points to write (-1 none); focusAdd: points to add.
struct Pending { int level[2][3]; bool daily[2]; int focusSet[2], focusAdd[2]; bool any; };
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
  if (found[0] || found[1]) SaveCache();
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

// ---- writes (script thread) --------------------------------------------------------------------
bool Put32(uintptr_t a, uint32_t v, const char* what) {
  const bool ok = mem::Put<uint32_t>(a, v);
  if (!ok) Log("stats: write %s failed", what);
  return ok;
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

// ---- today's workouts (what the game itself writes when a workout finishes) ----------------------
// Watched in game (1.0.2.1, test 2): finishing a Strength session set S+0x20 = 0, S+0x24 += 1, removed
// the type-1 list entry and appended a type-3 entry at now + 16 h. Finishing a Cardio session set
// S+0x2C = 0, S+0x30 += 1 and replaced the type-0 entry by a type-4 entry at now + 16 h. Entries are
// kept in the order they were added (not by time); a removal moves the later ones down.
struct Workout { uint32_t progress, sessions, pendingType, doneType; };
constexpr Workout kWorkout[2] = {{0x20, 0x24, 1, 3}, {0x2C, 0x30, 0, 4}};   // muscle, cardio
constexpr uint32_t kFocusPoints = 0x38;   // rises by 2 per Focus action (9 -> 19 in one session)
constexpr int kFocusSession = 10;         // what one watched Focus session earned

// Focus points have no daily entry and no limit: they are simply set.
bool SetFocus(int c, uintptr_t s, int64_t want) {
  const uint32_t v = mem::GetOr<uint32_t>(s + kFocusPoints, 0xFFFFFFFF);
  if (v > (uint32_t)kFocusMax) { Log("stats: %s focus points unreadable (%u) - nothing changed", kChars[c].name, v); return false; }
  const uint32_t to = (uint32_t)std::clamp<int64_t>(want, 0, kFocusMax);
  const bool ok = Put32(s + kFocusPoints, to, "focus points");
  const bool watching = ok && watch::Start(s + kFocusPoints, 6000);   // after our own write
  Log("stats: %s focus points %u -> %u at %p%s%s", kChars[c].name, v, to, (void*)(s + kFocusPoints), ok ? "" : " - WRITE FAILED",
      watching ? " (watching for 6 s who writes it)" : "");
  if (ok) g_focusCheck = {NowMs() + 6500, c, to, v, s};
  return ok;
}

struct DeadlineList {
  uintptr_t x = 0, z = 0;
  uint32_t count = 0, cap = 0;
  uint32_t e[0x40][2] = {};
  bool Load(uintptr_t s) {
    x = ent::RdPtr(s + 0x70);
    z = x ? ent::RdPtr(x + 8) : 0;
    if (!x || !z || !ent::RdPtr(x)) return false;
    count = mem::GetOr<uint32_t>(x + 0x10, 0xFFFFFFFF);
    cap = mem::GetOr<uint32_t>(z + 8, 0);
    const uint32_t esz = mem::GetOr<uint32_t>(z + 0x10, 0);
    if (esz != 8 || count > 0x3F || count > cap || cap > 0x400) return false;
    return mem::Read(z + 0x28, e, count * 8);
  }
  int Find(uint32_t type) const {
    for (uint32_t i = 0; i < count; ++i) if (e[i][1] == type) return (int)i;
    return -1;
  }
  void Remove(int i) {
    for (uint32_t j = (uint32_t)i; j + 1 < count; ++j) { e[j][0] = e[j + 1][0]; e[j][1] = e[j + 1][1]; }
    --count;
    e[count][0] = e[count][1] = 0;
  }
  bool Save(uint32_t oldCount) {
    const uint32_t n = std::max(count, oldCount);   // clears the slot a removal freed
    return mem::Write(z + 0x28, e, n * 8) && Put32(x + 0x10, count, "deadline count");
  }
};

// ---- why the level circle is not moved -------------------------------------------------------------
// v1.1.0 test 3/4: the circle, the "+X%" banner and the level-up belong to a game script. The hardware
// write watch caught that script (script interpreter store at RVA 0x3DE551C, "[ptr + u8] = int", ptr =
// S+8) rewriting S+0x38 from its own variable about every 1.5 s; raising the level event after writing
// S left the game's own level reading unchanged ("THE GAME DID NOT FOLLOW"). S is the script's output,
// not its state, so only the done-today marks and the session counters are written here.
// Marks today's session done for Strength (k 0) or Cardio (k 1) of character c (fitness app) and counts
// it in S. Returns false if it was already done today (its 16-hour entry is still running) or nothing
// could be written.
bool CompleteToday(int c, uintptr_t n, int k, int64_t now) {
  const uintptr_t s = SkillsOf(n);
  const Workout& w = kWorkout[k];
  DeadlineList dl;
  if (now <= 0 || !dl.Load(s)) {
    Log("stats: %s %s - workout list not recognised (count %u cap %u) - nothing changed", kChars[c].name,
        kSkills[k].name, dl.count, dl.cap);
    return false;
  }
  const uint32_t until = (uint32_t)(now + kDeadlineSpan);
  const int done = dl.Find(w.doneType);
  if (done >= 0 && (int64_t)dl.e[done][0] > now) {
    Log("stats: %s %s already done today (entry runs until %u, now %lld) - not credited again", kChars[c].name,
        kSkills[k].name, dl.e[done][0], (long long)now);
    return false;
  }
  const uint32_t before = dl.count;
  int removed = 0;
  for (int i; (i = dl.Find(w.pendingType)) >= 0; ++removed) dl.Remove(i);
  const int again = dl.Find(w.doneType);   // an expired entry of ours: refresh it in place
  if (again >= 0) dl.e[again][0] = until;
  else if (dl.count < dl.cap && dl.count < 0x3F) { dl.e[dl.count][0] = until; dl.e[dl.count][1] = w.doneType; ++dl.count; }
  else { Log("stats: %s %s - workout list full (%u) - nothing changed", kChars[c].name, kSkills[k].name, dl.count); return false; }
  const uint32_t sessions = mem::GetOr<uint32_t>(s + w.sessions, 0);
  const bool ok = Put32(s + w.progress, 0, "progress") && Put32(s + w.sessions, sessions + 1, "sessions") && dl.Save(before);
  Log("stats: %s %s session credited%s: sessions %u -> %u, %d pending entr%s removed, done-today entry until %u "
      "(list %u -> %u, now %lld)", kChars[c].name, kSkills[k].name, ok ? "" : " - A WRITE FAILED", sessions, sessions + 1,
      removed, removed == 1 ? "y" : "ies", until, before, dl.count, (long long)now);
  return ok;
}

bool ApplyPending(bool finalPass) {
  if (!g_pend.any) return true;
  bool left = false, applied = false, missing = false, already = false;
  const int64_t now = GameNow();
  for (int c = 0; c < 2; ++c) {
    bool has = g_pend.daily[c] || g_pend.focusSet[c] >= 0 || g_pend.focusAdd[c];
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
      if (g_pend.daily[c] || g_pend.focusSet[c] >= 0 || g_pend.focusAdd[c])
        Log("stats: %s workouts / focus points - training data not found, nothing changed", kChars[c].name);
      missing = true;
    } else {
      int credited = 0;
      for (int k = 0; k < 3; ++k) {
        if (g_pend.level[c][k] >= 0) SetLevelNow(c, k, g_pend.level[c][k], n);
        if (g_pend.daily[c] && k < 2 && CompleteToday(c, n, k, now)) ++credited;
      }
      if (g_pend.daily[c] && !credited) already = true;
      if (g_pend.focusSet[c] >= 0 || g_pend.focusAdd[c]) {
        const uintptr_t s = SkillsOf(n);
        const int64_t base = g_pend.focusSet[c] >= 0 ? g_pend.focusSet[c] : (int64_t)mem::GetOr<uint32_t>(s + kFocusPoints, 0);
        SetFocus(c, s, base + g_pend.focusAdd[c]);
      }
      applied = true;
    }
    g_pend.daily[c] = false;
    g_pend.focusSet[c] = -1;
    g_pend.focusAdd[c] = 0;
    for (int k = 0; k < 3; ++k) g_pend.level[c][k] = -1;
  }
  if (left) return false;
  g_pend.any = false;
  if (missing) ui::NotifyKey("stats.msg.notfound");
  else if (already) ui::NotifyKey("stats.msg.already");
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
    if (!g_pend.any) {
      for (auto& r : g_pend.level) for (int& v : r) v = -1;
      for (int c = 0; c < 2; ++c) { g_pend.focusSet[c] = -1; g_pend.focusAdd[c] = 0; }
    }
    fill(g_pend);
    g_pend.any = true;
    QuickFind();
    if (ApplyPending(false)) return;
    if (g_scan != 1) StartScan();
    ui::NotifyKey("stats.msg.searching");
  });
}

bool g_quickTried[2] = {false, false};

// The Focus points are rewritten by the game's script interpreter (store "[ptr + u8] = int", the
// instruction after it at RVA 0x3DE5520). rbp = the running script thread, rsi = its next bytecode.
// The dump lets the script's own variable be decoded offline: bytecode around rsi, the thread
// context, its program header and the program object.
constexpr uint32_t kRvaScriptStoreNext = 0x3DE5520;
void Dump(const char* what, uintptr_t a, size_t n) {
  uint8_t b[0x200];
  n = std::min(n, sizeof b);
  if (!a || !mem::Read(a, b, n)) { Log("stats: script %s %p unreadable", what, (void*)a); return; }
  for (size_t o = 0; o < n; o += 32) {
    char line[160];
    int k = snprintf(line, sizeof line, "stats: script %s %p+%03zX:", what, (void*)a, o);
    for (size_t i = o; i < o + 32 && i < n; ++i) k += snprintf(line + k, sizeof line - k, " %02X", b[i]);
    Log("%s", line);
  }
}
void LogScriptContext(const watch::Hit& h) {
  const uintptr_t ip = h.reg[6], ctx = h.reg[5];   // rsi, rbp
  Log("stats: script store: thread context %p, bytecode at %p, game image %p", (void*)ctx, (void*)ip, (void*)game::Base());
  Dump("bytecode", ip - 0x80, 0xA0);
  Dump("thread", ctx, 0x100);
  const uintptr_t hdr = mem::GetOr<uintptr_t>(ctx + 0x48, 0);
  Dump("header", hdr, 0x40);
  Dump("program", mem::GetOr<uintptr_t>(hdr + 8, 0), 0x180);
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
  if (!Needs(c) && !g_quickTried[c]) { g_quickTried[c] = true; QuickFind(); }   // remembered address only
  if (const uintptr_t n = Needs(c); n && now >= g_focusHold) {
    const uint32_t f = mem::GetOr<uint32_t>(SkillsOf(n) + kFocusPoints, 0xFFFFFFFF);
    if (f <= (uint32_t)kFocusMax) { g_focusUi = (int)f; g_focusKnown = true; }
  } else if (!Needs(c)) {
    g_focusKnown = false;
  }
  if (g_focusCheck.at && now >= g_focusCheck.at) {
    const FocusCheck fc = g_focusCheck;
    g_focusCheck = {};
    const bool ours = watch::Address() == fc.s + kFocusPoints;   // the Debug lab may be watching something else
    if (ours) watch::Stop();
    const uintptr_t n = Needs(fc.c);
    const uintptr_t s = n ? SkillsOf(n) : 0;
    const uint32_t f = s ? mem::GetOr<uint32_t>(s + kFocusPoints, 0xFFFFFFFF) : 0xFFFFFFFF;
    const uint32_t atOld = mem::GetOr<uint32_t>(fc.s + kFocusPoints, 0xFFFFFFFF);
    if (f == fc.want) {
      Log("stats: %s focus points still %u after 6 s", kChars[fc.c].name, f);
      const char* name = i18n::T("stats.focus");
      if (fc.want > fc.before) ui::NotifyKey("stats.msg.fgain", name, (int)(fc.want - fc.before));
    } else {
      Log("stats: %s focus points now %u (wrote %u, was %u); training data %s (%p -> %p), old place holds %u", kChars[fc.c].name,
          f, fc.want, fc.before, s == fc.s ? "same" : "MOVED", (void*)fc.s, (void*)s, atOld);
      ui::NotifyKey("stats.msg.reverted");
    }
    watch::Hit hits[8];
    const int nh = ours ? watch::Hits(hits, 8) : 0;
    if (ours && !nh) Log("stats: watch: nothing wrote the focus points while watched");
    for (int i = 0; i < nh; ++i) {
      Log("stats: watch: focus points written by %s", watch::Describe(hits[i]).c_str());
      if (hits[i].rip == game::Rva(kRvaScriptStoreNext)) LogScriptContext(hits[i]);
    }
  }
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
    {"stats.max.d", "Puts Muscle, Cardio and Focus at LVL 4 for both characters. Saved with your game. Experimental.",
     "Coloca Músculo, Cardio e Foco no LVL 4 para os dois personagens. Fica salvo no jogo. Experimental.",
     "Pone Músculo, Cardio y Enfoque en LVL 4 para los dos personajes. Se guarda con la partida. Experimental."},
    {"stats.sec.daily", "Today", "Hoje", "Hoy"},
    {"stats.daily", "Complete today's workouts", "Concluir treinos de hoje", "Completar entrenamientos de hoy"},
    {"stats.daily.d", "Marks today's Strength and Cardio sessions as done in the fitness app for the character you play and moves the level circle. Once per in-game day. The level-up at the end of the circle and the game's +X% message do not happen: when the circle is full, use the level rows above. Saved with your game. Experimental.",
     "Marca as sessões de hoje de Força e Cardio como feitas no app de fitness do personagem atual e avança o círculo de nível. Uma vez por dia do jogo. A subida de nível no fim do círculo e a mensagem +X% do jogo não acontecem: quando o círculo encher, use as linhas de nível acima. Fica salvo no jogo. Experimental.",
     "Marca las sesiones de hoy de Fuerza y Cardio como hechas en la app de fitness del personaje actual y avanza el círculo de nivel. Una vez por día del juego. La subida de nivel al final del círculo y el mensaje +X% del juego no ocurren: cuando el círculo esté lleno, usa las filas de nivel de arriba. Se guarda con la partida. Experimental."},
    {"stats.sec.focus", "Focus points", "Pontos de Foco", "Puntos de Enfoque"},
    {"stats.fpts", "Focus points", "Pontos de Foco", "Puntos de Enfoque"},
    {"stats.fpts.d", "The points you earn in Focus activities (meditation, yoga and the like). They count towards your Focus level and have no daily limit. Shows your points now. Changing them (Left/Right by 10, or type a number) does not stick yet: a game script puts its own value back within seconds. Experimental.",
     "Os pontos que você ganha em atividades de Foco (meditação, ioga e parecidas). Eles contam para o seu nível de Foco e não têm limite por dia. Mostra seus pontos agora. Mudá-los (Esquerda/Direita de 10 em 10, ou digitando) ainda não fica: um script do jogo volta o próprio valor em segundos. Experimental.",
     "Los puntos que ganas en actividades de Enfoque (meditación, yoga y similares). Cuentan para tu nivel de Enfoque y no tienen límite diario. Muestra tus puntos ahora. Cambiarlos (Izquierda/Derecha de 10 en 10, o escribiendo) aún no se queda: un script del juego devuelve su propio valor en segundos. Experimental."},
    {"stats.fadd", "Add a Focus session (+10)", "Somar uma sessão de Foco (+10)", "Sumar una sesión de Enfoque (+10)"},
    {"stats.fadd.d", "Adds the 10 points one Focus session gives you. Does not stick yet (the game puts its value back); each try notes in log.txt where the game keeps it.",
     "Soma os 10 pontos que uma sessão de Foco dá. Ainda não fica (o jogo volta o valor); cada tentativa anota no log.txt onde o jogo o guarda.",
     "Suma los 10 puntos que da una sesión de Enfoque. Aún no se queda (el juego devuelve su valor); cada intento anota en log.txt dónde lo guarda el juego."},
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
    {"stats.msg.already", "Today's workouts are already done. Try again tomorrow (in-game).",
     "Os treinos de hoje já foram feitos. Tente de novo amanhã (no jogo).",
     "Los entrenamientos de hoy ya están hechos. Vuelve a intentarlo mañana (en el juego)."},
    {"stats.msg.notfound", "Training data not found; only the screen was told (may not stick).",
     "Dados de treino não encontrados; só a tela foi avisada (pode não ficar).",
     "No se encontraron los datos de entrenamiento; solo se avisó a la pantalla (puede no quedarse)."},
    {"stats.msg.reverted", "The game put its own Focus points back. The trainer noted where (log.txt) so this can be fixed.",
     "O jogo voltou os próprios pontos de Foco. O trainer anotou onde (log.txt) para isso ser corrigido.",
     "El juego devolvió sus propios puntos de Enfoque. El trainer anotó dónde (log.txt) para poder corregirlo."},
    {"stats.msg.fgain", "%s +%d%%", "%s +%d%%", "%s +%d%%"},
    {"stats.msg.noped", "Play as Jason or Lucia first.", "Jogue com Jason ou Lucia primeiro.", "Juega con Jason o Lucía primero."},
};
}  // namespace

namespace cpv::stats {
uintptr_t SkillsBlock() {
  const int c = g_cur.load();
  const uintptr_t n = c >= 0 ? Needs(c) : 0;
  return n ? SkillsOf(n) : 0;
}
void Locate() {
  if (!Prove() || g_cur.load() < 0) return;
  if (!QuickFind() && g_scan != 1 && !Needs(g_cur.load())) StartScan();
}
}  // namespace cpv::stats

CPV_GROUP(PlayerStats, 8) {
  i18n::Add(kStrings);
  for (auto& r : g_level) for (auto& v : r) v = -1;
  for (auto& h : g_hold) h = 0;
  for (auto& n : g_needs) n = 0;
  auto ready = [] { return game::Ready() && g_proof.load() != 2; };
  auto known = [ready] { return ready() && g_cur.load() >= 0; };

  auto& p = ui::Tab("player").Sub("pl.x.stats");
  p.Info("stats.status", [] {
    const int c = g_cur.load();
    if (c < 0) return std::string("-");
    const char* st = g_needs[c].load() ? "stats.st.ready"
                     : g_scan.load() == 1 ? "stats.st.search"
                     : g_scan.load() == 2 ? "stats.st.missing"
                                          : "stats.st.notyet";
    return std::string(kChars[c].name) + " \xC2\xB7 " + i18n::T(st);
  });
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
      for (int c = 0; c < 2; ++c)
        for (int k = 0; k < 3; ++k) pd.level[c][k] = kLevels - 1;
    });
  }).When(known, "common.unavailable");

  p.Separator("stats.sec.daily");
  p.Action("stats.daily", [] {
    Queue([](Pending& pd) {
      const int c = g_cur.load();
      if (c >= 0) pd.daily[c] = true;
    });
  }).When(known, "common.unavailable");

  // Focus points: the game's script rewrites them (work in progress) - shown in debug mode only.
  auto notDebug = [] { return !ui::DebugMode(); };
  p.Separator("stats.sec.focus").Hidden(notDebug);
  p.Int("stats.fpts", &g_focusUi, 0, kFocusMax, kFocusSession)
      .NoSave()
      .NoBind()
      .OnChange([] {
        const int want = std::clamp(g_focusUi, 0, kFocusMax);
        g_focusHold = NowMs() + 4000;
        Queue([want](Pending& pd) {
          const int c = g_cur.load();
          if (c >= 0) { pd.focusSet[c] = want; pd.focusAdd[c] = 0; }
        });
      })
      .When([known] { return known() && g_focusKnown.load(); }, "stats.st.notyet")
      .Hidden(notDebug);
  p.Action("stats.fadd", [] {
    g_focusUi = std::min(g_focusUi + kFocusSession, kFocusMax);
    g_focusHold = NowMs() + 4000;
    Queue([](Pending& pd) {
      const int c = g_cur.load();
      if (c >= 0) pd.focusAdd[c] += kFocusSession;
    });
  }).When([known] { return known() && g_focusKnown.load(); }, "stats.st.notyet").Hidden(notDebug);

  script::Every("player.stats", &Tick);
  features::OnShutdown([] {
    g_stop = true;
    if (g_worker.joinable()) g_worker.join();
  });
}
