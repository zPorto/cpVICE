// cpVICE - Debug lab (shown only with Settings > Debug mode). Finds the game data behind a new
// feature while the user simply plays; everything goes to %LOCALAPPDATA%\cpVICE\capture.txt.
// Docs: docs/features/debug_lab.md.
//
//  * Discover while I play (one toggle): samples the game data the trainer already reaches (player
//    entity and every component, vehicle, health, training data, live button prompts, the picked
//    address), notices events by itself (prompt started / ended, damage, healing, vehicle in/out,
//    wanted level, training data change, the user's "Something happened" key) and, when turned
//    off, writes a REPORT: the changes around each event, the rare values, the continuous ones,
//    and where the game keeps its own copies of the training values (whole-memory follow-up
//    scans, then fixed pointer paths from the game image).
//  * Advanced: value scanner (first / next scan, int / float / byte, known data or all memory),
//    picked address (live value, freeze, pointer finder), recorder settings and sources.
// Reads only, except Freeze (restored by turning it off). Idle cost when nothing runs: one check.
#include "../features.hpp"
#include "../shared.hpp"
#include "../../core/version.hpp"
#include "../../game/ent.hpp"
#include "../../game/watch.hpp"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <thread>
#include <unordered_map>

using namespace cpv;

namespace {
// ---- capture file --------------------------------------------------------------------------------
std::mutex g_outMx;
std::string g_out;

void Out(const char* fmt, ...) {
  char b[768];
  SYSTEMTIME st;
  GetLocalTime(&st);
  int n = snprintf(b, sizeof b, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
  va_list ap;
  va_start(ap, fmt);
  n += vsnprintf(b + n, sizeof b - n, fmt, ap);
  va_end(ap);
  std::lock_guard l(g_outMx);
  g_out.append(b, std::min<size_t>(n, sizeof b - 1));
  g_out += "\r\n";
}
// Report lines, no time stamp.
void Raw(const char* fmt, ...) {
  char b[768];
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  std::lock_guard l(g_outMx);
  g_out.append(b, std::min<size_t>(std::max(n, 0), sizeof b - 1));
  g_out += "\r\n";
}
void Flush() {
  std::string chunk;
  {
    std::lock_guard l(g_outMx);
    chunk.swap(g_out);
  }
  if (chunk.empty()) return;
  HANDLE f = CreateFileW((DataDir() + L"capture.txt").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  DWORD w = 0;
  WriteFile(f, chunk.data(), (DWORD)chunk.size(), &w, nullptr);
  CloseHandle(f);
}

float F(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }
bool IntLike(uint32_t v) { const int32_t i = (int32_t)v; return i > -10000000 && i < 10000000; }
bool FloatLike(uint32_t v) {
  const float f = F(v), af = std::fabs(f);
  return std::isfinite(f) && af >= 1e-4f && af <= 1e7f && !IntLike(v);
}
std::string ValText(uint32_t v) {
  char b[96];
  if (v && FloatLike(v)) snprintf(b, sizeof b, "%.5g", F(v));
  else if (IntLike(v)) snprintf(b, sizeof b, "%d", (int32_t)v);
  else snprintf(b, sizeof b, "0x%08X", v);
  return b;
}
std::string Both(uint32_t v) {
  char b[96];
  const float f = F(v), af = std::fabs(f);
  if (std::isfinite(f) && (v == 0 || (af >= 1e-4f && af <= 1e7f))) snprintf(b, sizeof b, "%d / %.4g", (int32_t)v, f);
  else snprintf(b, sizeof b, "%d", (int32_t)v);
  return b;
}

// Our own copies of game values are kept masked, so a whole-memory search never finds them.
constexpr uint32_t kMask = 0x5A3C96E1;

// Allocations of ours that whole-memory searches must skip (result store, follow-up lists).
std::mutex g_ownMx;
std::vector<void*> g_own;
void* OwnAlloc(size_t bytes) {
  void* p = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  if (p) { std::lock_guard l(g_ownMx); g_own.push_back(p); }
  return p;
}
void OwnFree(void* p) {
  if (!p) return;
  { std::lock_guard l(g_ownMx); g_own.erase(std::remove(g_own.begin(), g_own.end(), p), g_own.end()); }
  VirtualFree(p, 0, MEM_RELEASE);
}

// ---- known game data (script thread) -------------------------------------------------------------
struct Range { std::string name; uintptr_t addr; uint32_t size; };
std::mutex g_rangeMx;
std::vector<Range> g_ranges;   // last collected, for naming addresses on other threads

bool g_srcPed = true, g_srcComp = true, g_srcVeh = true, g_srcHealth = true, g_srcStats = true, g_srcPrompt = true;
std::atomic<uintptr_t> g_pick{0};

void AddEntity(std::vector<Range>& out, const char* tag, uintptr_t e, bool comps) {
  if (!e) return;
  out.push_back({tag, e, 0x800});
  if (!comps) return;
  const int n = ent::ComponentCount(e);
  for (int c = 0; c < n; ++c) {
    uint32_t sz = 0;
    const uintptr_t a = ent::Component(e, c, &sz);
    if (!a || !sz) continue;
    char name[48];
    snprintf(name, sizeof name, "%s comp 0x%02X", tag, c);
    out.push_back({name, a, std::min<uint32_t>(sz, 0x1000)});
  }
}

std::vector<Range> Collect(bool all) {
  std::vector<Range> out;
  const uintptr_t me = ent::LocalPlayer();
  if (all || g_srcPed || g_srcComp) AddEntity(out, "player", me, all || g_srcComp);
  if (all || g_srcVeh) {
    const world::Snapshot s = world::Snap();
    if (s.valid && s.inVehicle) AddEntity(out, "vehicle", world::Ptr(s.veh), true);
  }
  if (all || g_srcHealth) {
    if (const uintptr_t r = health::Record()) out.push_back({"health record", r, 0xC0});
    if (const uintptr_t v = health::Values()) out.push_back({"health values", v, 0x80});
  }
  if (all || g_srcStats)
    if (const uintptr_t s = stats::SkillsBlock()) out.push_back({"training data", s, 0x80});
  if (all || g_srcPrompt) {
    qte::LivePrompt lp[16];
    const int n = qte::Recent(lp, 16, 1500);
    for (int i = 0; i < n; ++i) {
      char name[80];
      snprintf(name, sizeof name, "prompt %s vt+0x%X", lp[i].kind, lp[i].vt);
      out.push_back({name, lp[i].self, 0x80});
    }
  }
  if (const uintptr_t p = g_pick.load()) out.push_back({"picked", p & ~(uintptr_t)3, 0x40});
  {
    std::lock_guard l(g_rangeMx);
    g_ranges = out;
  }
  return out;
}

// "player comp 0x25 +0x38", "game image +0x1234", or "memory". Any thread.
std::string Describe(uintptr_t a) {
  {
    std::lock_guard l(g_rangeMx);
    for (const Range& r : g_ranges)
      if (a >= r.addr && a < r.addr + r.size) {
        char b[128];
        snprintf(b, sizeof b, "%s +0x%X", r.name.c_str(), (unsigned)(a - r.addr));
        return b;
      }
  }
  if (game::InImage(a)) {
    char b[48];
    snprintf(b, sizeof b, "game image +0x%X", (unsigned)(a - game::Base()));
    return b;
  }
  return "memory";
}

// What we already know a field is (shown next to it in the report).
const char* Known(const std::string& block, uint32_t off) {
  if (block == "training data") {
    switch (off) {
      case 0x18: return "energy/hunger-like float (meals raise, workouts lower)";
      case 0x1C: return "Muscle level (0-based)";
      case 0x20: return "Muscle workout progress";
      case 0x24: return "Muscle sessions";
      case 0x28: return "Cardio level (0-based)";
      case 0x2C: return "Cardio workout progress";
      case 0x30: return "Cardio sessions";
      case 0x34: return "Focus level (0-based)";
      case 0x38: return "Focus points (mirror: writes revert)";
      case 0x3C: return "rises about once a minute (time?)";
    }
  }
  if (block == "health values") { if (off == 0x38) return "max health"; if (off == 0x40) return "health"; }
  if (block == "health record" && off == 0xA8) return "health state (0 ok, 1-5 hurt, 6 dead)";
  return nullptr;
}

// ---- value scanner store (worker thread) ---------------------------------------------------------
struct Store {
  uintptr_t* a = nullptr;
  uint32_t* v = nullptr;
  size_t n = 0, committed = 0;
  void* base = nullptr;
  static constexpr size_t kMax = 4'000'000;
  bool Init() {
    if (base) return true;
    base = VirtualAlloc(nullptr, kMax * 12, MEM_RESERVE, PAGE_READWRITE);
    if (!base) return false;
    { std::lock_guard l(g_ownMx); g_own.push_back(base); }
    a = (uintptr_t*)base;
    v = (uint32_t*)((uint8_t*)base + kMax * 8);
    return true;
  }
  bool Push(uintptr_t addr, uint32_t val) {
    if (n >= kMax) return false;
    if (n >= committed) {  // commit both arrays in 64k-entry steps
      const size_t to = std::min(kMax, committed + 65536);
      if (!VirtualAlloc(a + committed, (to - committed) * 8, MEM_COMMIT, PAGE_READWRITE) ||
          !VirtualAlloc(v + committed, (to - committed) * 4, MEM_COMMIT, PAGE_READWRITE))
        return false;
      committed = to;
    }
    a[n] = addr;
    v[n] = val;
    ++n;
    return true;
  }
  void Clear() {
    if (base && committed) {
      VirtualFree(a, committed * 8, MEM_DECOMMIT);
      VirtualFree(v, committed * 4, MEM_DECOMMIT);
    }
    n = committed = 0;
  }
};

struct Region { uintptr_t base, size; };
// Committed writable memory of the process, without our own allocations and module.
std::vector<Region> Writable() {
  std::vector<Region> out;
  HMODULE self = nullptr;
  GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                     (LPCWSTR)&Writable, &self);
  std::vector<void*> own;
  { std::lock_guard l(g_ownMx); own = g_own; }
  MEMORY_BASIC_INFORMATION mbi{};
  for (uintptr_t a = 0x10000; a < 0x7FFFFFFF0000ull && VirtualQuery((void*)a, &mbi, sizeof mbi) == sizeof mbi;) {
    const uintptr_t base = (uintptr_t)mbi.BaseAddress;
    const DWORD pr = mbi.Protect & 0xFF;
    const bool rw = pr == PAGE_READWRITE || pr == PAGE_EXECUTE_READWRITE || pr == PAGE_WRITECOPY;
    // Not: guard pages, uncached / write-combined memory (GPU upload heaps, very slow to read),
    // file mappings, our own allocations and module.
    if (mbi.State == MEM_COMMIT && rw && !(mbi.Protect & (PAGE_GUARD | PAGE_NOCACHE | PAGE_WRITECOMBINE)) &&
        mbi.Type != MEM_MAPPED && mbi.AllocationBase != (void*)self &&
        std::find(own.begin(), own.end(), mbi.AllocationBase) == own.end())
      out.push_back({base, (uintptr_t)mbi.RegionSize});
    a = base + mbi.RegionSize;
  }
  return out;
}

// ---- worker (one background thread, a queue of jobs) ----------------------------------------------
std::mutex g_jobMx;
std::deque<std::function<void()>> g_jobs;
std::thread g_worker;
std::atomic<bool> g_busy{false}, g_stopScan{false}, g_quit{false};
std::atomic<int> g_progress{0};

void WorkerLoop() {
  for (;;) {
    std::function<void()> job;
    {
      std::lock_guard l(g_jobMx);
      if (g_jobs.empty() || g_quit) { g_busy = false; return; }
      job = std::move(g_jobs.front());
      g_jobs.pop_front();
    }
    g_progress = 0;
    g_stopScan = false;
    job();
    Flush();
  }
}
void Queue(std::function<void()> job) {
  std::lock_guard l(g_jobMx);
  g_jobs.push_back(std::move(job));
  if (!g_busy.exchange(true)) {
    if (g_worker.joinable()) g_worker.join();
    g_worker = std::thread(WorkerLoop);
  }
}
size_t Pending() { std::lock_guard l(g_jobMx); return g_jobs.size() + (g_busy ? 1 : 0); }

// Every qword in [a, a+len) that falls inside one of `ranges` ({lo, hi}, sorted by lo, each at most
// 0x1000 wide): calls hit(where, value, range index) until it returns false.
template <class Hit>
void ScanQwords(uintptr_t a, size_t len, const std::vector<std::pair<uintptr_t, uintptr_t>>& ranges, Hit hit) {
  if (ranges.empty()) return;
  const uintptr_t lo = ranges.front().first;
  uintptr_t hi = 0;
  for (auto& r : ranges) hi = std::max(hi, r.second);
  std::vector<uint64_t> buf(1 << 17);
  for (uintptr_t p = a; p < a + len && !g_stopScan && !g_quit; p += buf.size() * 8) {
    const size_t n = std::min<uintptr_t>(buf.size() * 8, a + len - p) / 8;
    if (!mem::Read(p, buf.data(), n * 8)) continue;
    for (size_t i = 0; i < n; ++i) {
      const uintptr_t v = (uintptr_t)buf[i];
      if (v < lo || v > hi) continue;
      auto it = std::upper_bound(ranges.begin(), ranges.end(), v, [](uintptr_t x, const auto& r) { return x < r.first; });
      while (it != ranges.begin()) {
        --it;
        if (v <= it->second) { if (!hit(p + i * 8, v, (size_t)(it - ranges.begin()))) return; }
        if (v - it->first > 0x1000) break;
      }
    }
  }
}

// Fixed paths from the game image to `target`: image+X -> target-off (static) and
// image+X -> holder (+A) -> target (+B). Returns how many were found. Worker thread.
int FindPointers(uintptr_t target, const char* indent) {
  const uint64_t t0 = NowMs();
  const uintptr_t ib = game::Base(), ie = ib + game::Size();
  const std::vector<std::pair<uintptr_t, uintptr_t>> below{{target - 0x1000, target}};
  std::vector<std::pair<uintptr_t, uintptr_t>> stat, heap;
  g_progress = 5;
  ScanQwords(ib, ie - ib, below, [&](uintptr_t at, uintptr_t v, size_t) { stat.push_back({at, v}); return stat.size() < 200; });
  int shown = 0;
  for (auto& [at, v] : stat)
    if (shown++ < 12) Raw("%sSTATIC  [image+0x%X] + 0x%X", indent, (unsigned)(at - ib), (unsigned)(target - v));
  g_progress = 20;
  const auto regs = Writable();
  for (size_t i = 0; i < regs.size() && heap.size() < 2000 && !g_stopScan && !g_quit; ++i) {
    if (regs[i].base >= ib && regs[i].base < ie) continue;
    ScanQwords(regs[i].base, regs[i].size, below, [&](uintptr_t at, uintptr_t v, size_t) { heap.push_back({at, v}); return heap.size() < 2000; });
    g_progress = 20 + (int)(i * 60 / std::max<size_t>(1, regs.size()));
  }
  std::sort(heap.begin(), heap.end(), [target](auto& x, auto& y) { return target - x.second < target - y.second; });
  if (heap.size() > 64) heap.resize(64);
  std::vector<std::pair<uintptr_t, uintptr_t>> holders;
  std::vector<size_t> owner;
  {
    std::vector<size_t> idx(heap.size());
    for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
    std::sort(idx.begin(), idx.end(), [&](size_t x, size_t y) { return heap[x].first < heap[y].first; });
    for (size_t i : idx) { holders.push_back({heap[i].first - 0x800, heap[i].first}); owner.push_back(i); }
  }
  g_progress = 85;
  int paths = 0;
  ScanQwords(ib, ie - ib, holders, [&](uintptr_t at, uintptr_t v, size_t r) {
    const auto& h = heap[owner[r]];
    Raw("%sPATH    [[image+0x%X] + 0x%X] + 0x%X", indent, (unsigned)(at - ib), (unsigned)(h.first - v), (unsigned)(target - h.second));
    return ++paths < 16;
  });
  if (stat.empty() && !paths)
    for (size_t i = 0; i < heap.size() && i < 6; ++i)
      Raw("%sholder  %p (%s) + 0x%X", indent, (void*)heap[i].first, Describe(heap[i].first).c_str(), (unsigned)(target - heap[i].second));
  Raw("%s(%zu static, %d two-step paths, %zu heap holders, %llu ms)", indent, stat.size(), paths, heap.size(),
      (unsigned long long)(NowMs() - t0));
  return (int)stat.size() + paths;
}

// ---- discover: recorder state (script thread) ---------------------------------------------------
bool g_rec = false, g_noise = true;
int g_rateMs = 100;
bool g_recActive = false;
uint64_t g_t0 = 0, g_learnUntil = 0, g_lastSample = 0, g_lastFlush = 0;
uint32_t g_lines = 0, g_dropped = 0;
uint64_t g_lineWindow = 0;
constexpr uint64_t kLearnMs = 3000;
constexpr uint32_t kLinesPerSecond = 200;
constexpr uint32_t kContinuous = 40;   // a field that changed more often than this is "continuous"

struct Block {
  uintptr_t addr = 0;
  uint32_t size = 0;
  std::vector<uint32_t> prev;   // masked
  std::vector<uint8_t> noise;
};
std::unordered_map<std::string, Block> g_blocks;

struct Field {
  std::string block;
  uint32_t off = 0;
  uintptr_t addr = 0;
  uint32_t n = 0, ints = 0, floats = 0;
  uint32_t first = 0, last = 0;          // masked
  uint32_t hist[8] = {};                 // masked distinct values in order seen
  int nh = 0;
  int32_t mn = INT32_MAX, mx = INT32_MIN;
  float fmn = 1e30f, fmx = -1e30f;
};
std::vector<Field> g_fields;
std::unordered_map<std::string, int> g_fieldId;
struct Change { uint32_t t; int field; uint32_t from, to; };   // masked values, t = ms since start
std::vector<Change> g_changes;
constexpr size_t kMaxChanges = 200000;
struct Event { uint32_t t; std::string what; };
std::vector<Event> g_events;
uint32_t g_noiseCount = 0;
std::atomic<int> g_nEvents{0}, g_nFields{0};   // for the status row (render thread)

// auto events
int g_prevPrompts = 0;
std::string g_prevKind;
float g_prevHealth = -1;
int g_prevVeh = -1, g_prevWanted = -1;
uint64_t g_lastHurt = 0;

uint32_t Rel(uint64_t now) { return (uint32_t)(now - g_t0); }
void AddEvent(uint64_t now, const std::string& what) {
  if (g_events.size() >= 400) return;
  g_events.push_back({Rel(now), what});
  g_nEvents = (int)g_events.size();
  Out("==== EVENT %zu: %s ====", g_events.size(), what.c_str());
}

int FieldOf(const std::string& block, uint32_t off, uintptr_t addr) {
  char key[112];
  snprintf(key, sizeof key, "%s +0x%03X", block.c_str(), off);
  auto it = g_fieldId.find(key);
  if (it != g_fieldId.end()) return it->second;
  Field f;
  f.block = block;
  f.off = off;
  f.addr = addr;
  g_fields.push_back(f);
  g_nFields = (int)g_fields.size();
  return g_fieldId[key] = (int)g_fields.size() - 1;
}
std::string FieldName(const Field& f) {
  char b[128];
  snprintf(b, sizeof b, "%s +0x%03X", f.block.c_str(), f.off);
  return b;
}

// ---- discover: follow-up of training values (find the game's own copies) -------------------------
// When a training value changes to V, all writable memory is searched for V (as int and as float);
// each later change keeps only the places that changed the same way. What is left after two or more
// changes are the game's other copies of that value; at the end their fixed paths are looked up.
struct Follow {
  int field = -1;
  std::string label;
  uintptr_t self = 0;
  uint32_t want = 0;              // masked: the value to match next
  bool asFloat = false;           // the field itself holds a float
  uint64_t due = 0;               // run the next step at this time (0 = nothing to do)
  int rounds = 0;                 // successful narrowing steps
  int state = 0;                  // 0 wait, 1 job queued, 2 has places, 3 value too common, 4 lost
  uintptr_t* place = nullptr;     // bit 0 set = stored as float
  size_t n = 0;
  uint32_t vals[8] = {};          // masked values followed
  int nv = 0;
};
constexpr int kMaxFollow = 10;
std::atomic<int> g_nFound{0};   // values whose copies are narrowed down (status row)
constexpr size_t kFollowCap = 1u << 20;   // places kept per value (8 MB)
std::mutex g_followMx;                   // g_follow entries while a job works on them
Follow g_follow[kMaxFollow];
int g_nFollow = 0;

uint32_t AsFloatBits(int32_t i) { const float f = (float)i; uint32_t u; std::memcpy(&u, &f, 4); return u; }

void CountFound() {   // under g_followMx
  int n = 0;
  for (int i = 0; i < g_nFollow; ++i) n += g_follow[i].state == 2 && g_follow[i].rounds >= 1 && g_follow[i].n <= 16;
  g_nFound = n;
}

// Worker: first search (no places yet) or narrowing.
void FollowStep(int idx) {
  std::unique_lock l(g_followMx);
  Follow& fw = g_follow[idx];
  const uint32_t v = fw.want ^ kMask;
  const uint32_t fv = !fw.asFloat && IntLike(v) ? AsFloatBits((int32_t)v) : 0xFFFFFFFF;
  const uintptr_t self = fw.self;
  if (!fw.place) {
    fw.place = (uintptr_t*)OwnAlloc(kFollowCap * sizeof(uintptr_t));
    if (!fw.place) { fw.state = 4; return; }
    l.unlock();
    // First search over all writable memory.
    const uint64_t t0 = NowMs();
    size_t n = 0;
    bool full = false;
    std::vector<uint32_t> buf(1 << 18);
    const auto regs = Writable();
    uint64_t total = 0, done = 0;
    for (const Region& r : regs) total += r.size;
    for (const Region& r : regs) {
      for (uintptr_t p = r.base; p < r.base + r.size && !full && !g_quit; p += buf.size() * 4) {
        const size_t len = std::min<uintptr_t>(buf.size() * 4, r.base + r.size - p);
        done += len;
        g_progress = total ? (int)(done * 100 / total) : 100;
        if (!mem::Read(p, buf.data(), len)) continue;
        for (size_t i = 0; i < len / 4; ++i) {
          const uint32_t x = buf[i];
          if (x != v && x != fv) continue;
          const uintptr_t at = p + i * 4;
          if (at == self) continue;
          if (n >= kFollowCap) { full = true; break; }
          fw.place[n++] = at | (x == v ? 0 : 1);
        }
      }
    }
    l.lock();
    if (full) {
      OwnFree(fw.place);
      fw.place = nullptr;
      fw.n = 0;
      fw.state = 3;
      Out("discover: %s = %s is too common to follow yet (over %zu places) - waiting for a rarer value", fw.label.c_str(),
          ValText(v).c_str(), kFollowCap);
      return;
    }
    fw.n = n;
    fw.rounds = 0;
    fw.state = n ? 2 : 4;
    Out("discover: %s = %s found in %zu places (%llu ms) - narrowing at the next change", fw.label.c_str(),
        ValText(v).c_str(), n, (unsigned long long)(NowMs() - t0));
    if (!n) { OwnFree(fw.place); fw.place = nullptr; }
    return;
  }
  // Narrowing: keep the places that now hold the new value (in the same form as before).
  size_t keep = 0;
  for (size_t i = 0; i < fw.n; ++i) {
    const uintptr_t at = fw.place[i] & ~(uintptr_t)1;
    const bool isF = fw.place[i] & 1;
    uint32_t x = 0;
    if (!mem::Read(at, &x, 4)) continue;
    if (isF ? x == fv : x == v) fw.place[keep++] = fw.place[i];
  }
  const size_t before = fw.n;
  fw.n = keep;
  if (keep) {
    ++fw.rounds;
    fw.state = 2;
    CountFound();
    Out("discover: %s -> %s: %zu of %zu places followed", fw.label.c_str(), ValText(v).c_str(), keep, before);
  } else {
    Out("discover: %s -> %s: no place followed - searching again", fw.label.c_str(), ValText(v).c_str());
    OwnFree(fw.place);
    fw.place = nullptr;
    fw.state = 0;
    fw.due = NowMs();   // search again for this value
  }
}

void FollowChange(int field, const Field& f, uint32_t toMasked, uint64_t now) {
  if (f.block != "training data") return;
  if (f.off == 0x18 || f.off == 0x3C) return;   // energy float and the minute counter: common, not useful
  const uint32_t v = toMasked ^ kMask;
  if (v == 0) return;
  int idx = -1;
  for (int i = 0; i < g_nFollow; ++i) if (g_follow[i].field == field) idx = i;
  if (idx < 0) {
    if (g_nFollow >= kMaxFollow || f.n > 20) return;
    idx = g_nFollow++;
    Follow& fw = g_follow[idx];
    fw = Follow{};
    fw.field = field;
    const char* k = Known(f.block, f.off);
    fw.label = FieldName(f) + (k ? std::string(" (") + k + ")" : "");
    fw.self = f.addr;
    fw.asFloat = FloatLike(v);
  }
  std::lock_guard l(g_followMx);
  Follow& fw = g_follow[idx];
  fw.want = toMasked;
  if (fw.nv < 8) fw.vals[fw.nv++] = toMasked;
  if (fw.state != 1) fw.due = now + 1500;   // let the game finish updating its other copies first
}

void FollowTick(uint64_t now) {
  for (int i = 0; i < g_nFollow; ++i) {
    Follow& fw = g_follow[i];
    if (!fw.due || now < fw.due || fw.state == 1) continue;
    fw.due = 0;
    fw.state = 1;
    Queue([i] { FollowStep(i); });
  }
}

void FollowReset() {
  std::lock_guard l(g_followMx);
  for (int i = 0; i < g_nFollow; ++i) { OwnFree(g_follow[i].place); g_follow[i] = Follow{}; }
  g_nFollow = 0;
  g_nFound = 0;
}

// ---- discover: sampling (script thread) ----------------------------------------------------------
void AutoEvents(uint64_t now) {
  if (g_srcPrompt) {
    qte::LivePrompt lp[8];
    const int n = qte::Recent(lp, 8, 600);
    if (n && !g_prevPrompts) { g_prevKind = lp[0].kind; AddEvent(now, std::string("button prompt started (") + lp[0].kind + ")"); }
    if (!n && g_prevPrompts) AddEvent(now, "button prompt ended (" + g_prevKind + ")");
    g_prevPrompts = n;
  }
  if (g_srcHealth) {
    if (const uintptr_t v = health::Values()) {
      const float h = mem::GetOr<float>(v + 0x40, -1.f);
      if (g_prevHealth >= 0 && std::isfinite(h)) {
        char b[96];
        if (h < g_prevHealth - 0.5f && now - g_lastHurt > 2000) {
          g_lastHurt = now;
          snprintf(b, sizeof b, "took damage (health %.0f -> %.0f)", g_prevHealth, h);
          AddEvent(now, b);
        } else if (h > g_prevHealth + 5.f) {
          snprintf(b, sizeof b, "healed (health %.0f -> %.0f)", g_prevHealth, h);
          AddEvent(now, b);
        }
      }
      g_prevHealth = std::isfinite(h) ? h : -1.f;
    }
  }
  const world::Snapshot s = world::Snap();
  if (s.valid) {
    const int veh = s.inVehicle ? 1 : 0;
    if (g_prevVeh >= 0 && veh != g_prevVeh) AddEvent(now, veh ? "got in a vehicle" : "got out of the vehicle");
    g_prevVeh = veh;
    if (g_prevWanted >= 0 && s.wanted != g_prevWanted)
      AddEvent(now, "wanted level " + std::to_string(g_prevWanted) + " -> " + std::to_string(s.wanted));
    g_prevWanted = s.wanted;
  }
}

void Sample(uint64_t now) {
  const bool learning = now < g_learnUntil;
  if (now - g_lineWindow >= 1000) {
    if (g_dropped) Out("   (%u more changes in that second not written: too many)", g_dropped);
    g_lineWindow = now;
    g_lines = g_dropped = 0;
  }
  if (!learning) AutoEvents(now);
  std::string statsEvent;
  std::vector<uint32_t> cur;
  for (const Range& r : Collect(false)) {
    // Prompts come and go: their blocks are named by kind, so a new prompt of the same kind
    // continues the same fields.
    Block& b = g_blocks[r.name];
    cur.assign(r.size / 4, 0);
    if (!mem::Read(r.addr, cur.data(), cur.size() * 4)) continue;
    for (uint32_t& x : cur) x ^= kMask;
    if (b.addr != r.addr || b.size != r.size) {  // new or moved: start over for this block
      if (b.addr && !learning && r.name.rfind("prompt", 0) != 0) Out("%s moved %p -> %p", r.name.c_str(), (void*)b.addr, (void*)r.addr);
      b.addr = r.addr;
      b.size = r.size;
      b.prev.swap(cur);
      if (b.noise.size() != b.prev.size()) b.noise.assign(b.prev.size(), 0);
      continue;
    }
    for (size_t i = 0; i < cur.size(); ++i) {
      if (cur[i] == b.prev[i]) continue;
      if (learning && g_noise) {
        if (!b.noise[i]) { b.noise[i] = 1; ++g_noiseCount; }
        continue;
      }
      if (b.noise[i]) continue;
      const int id = FieldOf(r.name, (uint32_t)(i * 4), r.addr + i * 4);
      Field& f = g_fields[id];
      f.addr = r.addr + i * 4;
      const uint32_t from = b.prev[i] ^ kMask, to = cur[i] ^ kMask;
      if (!f.n) { f.first = b.prev[i]; f.hist[f.nh++] = b.prev[i]; }
      ++f.n;
      f.last = cur[i];
      if (f.nh < 8 && std::find(f.hist, f.hist + f.nh, cur[i]) == f.hist + f.nh) f.hist[f.nh++] = cur[i];
      for (uint32_t x : {from, to}) {
        if (IntLike(x)) { ++f.ints; f.mn = std::min(f.mn, (int32_t)x); f.mx = std::max(f.mx, (int32_t)x); }
        else if (FloatLike(x)) { ++f.floats; f.fmn = std::min(f.fmn, F(x)); f.fmx = std::max(f.fmx, F(x)); }
      }
      if (g_changes.size() < kMaxChanges) g_changes.push_back({Rel(now), id, b.prev[i], cur[i]});
      if (r.name == "training data") {
        if (statsEvent.empty()) {
          const char* k = Known(r.name, (uint32_t)(i * 4));
          statsEvent = std::string("training data changed: ") + (k ? k : FieldName(f).c_str()) + " " + ValText(from) + " -> " + ValText(to);
        }
        FollowChange(id, f, cur[i], now);
      }
      if (f.n <= kContinuous) {
        if (g_lines < kLinesPerSecond) {
          ++g_lines;
          Out("%s  %08X -> %08X  (%s -> %s)", FieldName(f).c_str(), from, to, Both(from).c_str(), Both(to).c_str());
        } else {
          ++g_dropped;
        }
      }
    }
    b.prev.swap(cur);
  }
  if (!statsEvent.empty()) AddEvent(now, statsEvent);
  FollowTick(now);
}

void StartRec(uint64_t now) {
  g_blocks.clear();
  g_fields.clear();
  g_fieldId.clear();
  g_changes.clear();
  g_events.clear();
  FollowReset();
  g_noiseCount = 0;
  g_t0 = now;
  g_learnUntil = g_noise ? now + kLearnMs : 0;
  g_lineWindow = now;
  g_lines = g_dropped = 0;
  g_prevPrompts = 0;
  g_prevHealth = -1;
  g_prevVeh = g_prevWanted = -1;
  qte::Trace(g_srcPrompt);
  if (g_srcStats) stats::Locate();
  Out("==== discover started (cpVICE %s, game image %p, sample every %d ms) ====", CPV_VERSION, (void*)game::Base(), g_rateMs);
  ui::NotifyKey("lab.msg.rec");
}

// ---- report ------------------------------------------------------------------------------------
std::string FieldValues(const Field& f) {
  const bool fl = f.floats > f.ints;
  std::string s;
  for (int i = 0; i < f.nh; ++i) {
    const uint32_t v = f.hist[i] ^ kMask;
    char b[48];
    if (fl && FloatLike(v)) snprintf(b, sizeof b, "%.4g", F(v));
    else snprintf(b, sizeof b, "%s", ValText(v).c_str());
    if (i) s += ", ";
    s += b;
  }
  if (f.nh == 8) s += ", ...";
  return s;
}
const char* TypeGuess(const Field& f) { return f.floats > f.ints ? "float" : "int"; }

void Report(uint64_t now) {
  qte::Trace(false);
  const double secs = (now - g_t0) / 1000.0;
  Raw("");
  Raw("==================== REPORT ====================");
  Raw("cpVICE %s, game 1.0.2.1 image %p, %.1f s recorded, %zu values changed, %u background values ignored, %zu events.",
      CPV_VERSION, (void*)game::Base(), secs, g_fields.size(), g_noiseCount, g_events.size());
  Raw("Names: 'player comp 0xNN +0xOFF' = ent::Component(local player, 0xNN) + OFF; 'player +0xOFF' = the player entity;");
  Raw("'vehicle ...' the same for the vehicle; 'training data' = stats::SkillsBlock(); 'health values/record' = health::Values()/Record();");
  Raw("'prompt <kind> vt+0xRVA' = a live button-prompt behaviour (vtable RVA). Values: int, or float when the bits look like one.");

  // 1. Events with the changes around them.
  Raw("");
  Raw("## Events (changes from 0.5 s before to 3 s after; continuous values left out)");
  for (size_t e = 0; e < g_events.size(); ++e) {
    const Event& ev = g_events[e];
    Raw("[%7.1f s] %s", ev.t / 1000.0, ev.what.c_str());
    const uint32_t lo = ev.t > 500 ? ev.t - 500 : 0, hi = ev.t + 3000;
    std::unordered_map<int, std::pair<uint32_t, uint32_t>> win;   // field -> first from, last to
    std::vector<int> order;
    auto c = std::lower_bound(g_changes.begin(), g_changes.end(), lo, [](const Change& x, uint32_t t) { return x.t < t; });
    for (; c != g_changes.end() && c->t <= hi; ++c) {
      if (g_fields[c->field].n > kContinuous) continue;
      auto it = win.find(c->field);
      if (it == win.end()) { win[c->field] = {c->from, c->to}; order.push_back(c->field); }
      else it->second.second = c->to;
    }
    int shown = 0;
    for (int id : order) {
      if (shown++ >= 24) { Raw("      ... %zu more", order.size() - 24); break; }
      const Field& f = g_fields[id];
      const char* k = Known(f.block, f.off);
      const auto [a, b] = win[id];
      Raw("      %-36s %s -> %s  [%s, %ux in total]%s%s", FieldName(f).c_str(), ValText(a ^ kMask).c_str(),
          ValText(b ^ kMask).c_str(), TypeGuess(f), f.n, k ? "  = " : "", k ? k : "");
    }
    if (order.empty()) Raw("      (nothing else changed)");
  }

  // 2. Rare values.
  std::vector<int> ids(g_fields.size());
  for (size_t i = 0; i < ids.size(); ++i) ids[i] = (int)i;
  std::sort(ids.begin(), ids.end(), [](int a, int b) { return g_fields[a].n < g_fields[b].n; });
  Raw("");
  Raw("## Rare values (changed %u times or less), rarest first", kContinuous);
  int shown = 0;
  for (int id : ids) {
    const Field& f = g_fields[id];
    if (f.n > kContinuous) break;
    if (shown++ >= 80) { Raw("  ..."); break; }
    const char* k = Known(f.block, f.off);
    Raw("  %-36s %3ux %-5s values: %s%s%s", FieldName(f).c_str(), f.n, TypeGuess(f), FieldValues(f).c_str(), k ? "  = " : "", k ? k : "");
  }

  // 3. Continuous values.
  Raw("");
  Raw("## Continuous values (changed more than %u times), most active first", kContinuous);
  shown = 0;
  for (auto it = ids.rbegin(); it != ids.rend(); ++it) {
    const Field& f = g_fields[*it];
    if (f.n <= kContinuous) break;
    if (shown++ >= 40) { Raw("  ..."); break; }
    char range[96];
    if (f.floats > f.ints) snprintf(range, sizeof range, "float %.4g .. %.4g", f.fmn, f.fmx);
    else snprintf(range, sizeof range, "int %d .. %d", f.mn, f.mx);
    const char* k = Known(f.block, f.off);
    Raw("  %-36s %5ux  %s%s%s", FieldName(f).c_str(), f.n, range, k ? "  = " : "", k ? k : "");
  }
}

// After the report (worker): where the game keeps its own copies of the training values.
void ReportCopies() {
  std::lock_guard l(g_followMx);
  Raw("");
  Raw("## Game copies of the training values (followed through every change)");
  if (!g_nFollow) Raw("  (no training value changed - open the Stats page once, then work out / eat / do a Focus activity)");
  int lookups = 0;
  for (int i = 0; i < g_nFollow; ++i) {
    const Follow& fw = g_follow[i];
    std::string vals;
    for (int k = 0; k < fw.nv; ++k) vals += (k ? " -> " : "") + ValText(fw.vals[k] ^ kMask);
    Raw("  %s: values %s", fw.label.c_str(), vals.c_str());
    if (fw.state == 3) { Raw("      value too common to follow (needs a rarer value)"); continue; }
    if (fw.state == 4 || !fw.place) { Raw("      no other copy kept up with it"); continue; }
    if (!fw.rounds && fw.n > 64) { Raw("      %zu places, not narrowed yet (needs one more change)", fw.n); continue; }
    if (fw.rounds) Raw("      %zu place(s) followed %d change(s):", fw.n, fw.rounds);
    else Raw("      %zu place(s) hold the value (not narrowed yet):", fw.n);
    for (size_t k = 0; k < fw.n && k < 12; ++k) {
      const uintptr_t at = fw.place[k] & ~(uintptr_t)1;
      MEMORY_BASIC_INFORMATION mbi{};
      VirtualQuery((void*)at, &mbi, sizeof mbi);
      Raw("      %p  %s  %s (allocation %p +0x%llX)", (void*)at, fw.place[k] & 1 ? "float" : "int", Describe(at).c_str(),
          mbi.AllocationBase, (unsigned long long)(at - (uintptr_t)mbi.AllocationBase));
      if (fw.n <= 16 && k < 2 && lookups < 6 && !g_quit) { ++lookups; FindPointers(at, "          "); }
    }
  }
  Raw("==================== END OF REPORT ====================");
  Raw("");
}

void StopRec(uint64_t now) {
  Out("==== discover stopped ====");
  Report(now);
  Flush();
  g_blocks.clear();
  g_changes.clear();
  g_changes.shrink_to_fit();
  Queue([] {
    ReportCopies();
    Flush();
    {
      std::lock_guard l(g_followMx);
      for (int i = 0; i < g_nFollow; ++i) { OwnFree(g_follow[i].place); g_follow[i].place = nullptr; }
    }
    ui::NotifyKey("lab.msg.saved");
  });
  ui::NotifyKey("lab.msg.writing");
}

// ---- value scanner -------------------------------------------------------------------------------
enum Type { kInt, kFloat, kByte };
enum Mode { kExact, kUnknown, kEq, kChanged, kSame, kUp, kDown };
int g_type = kInt, g_scope = 0, g_ival = 100;
float g_fval = 100.f;
Store g_store;
std::mutex g_storeMx;          // the store, while a scan runs or the list reads it
std::atomic<int> g_scanType{kInt};
std::atomic<bool> g_full{false};
std::atomic<uint32_t> g_version{0};

int Width(int t) { return t == kByte ? 1 : 4; }
uint32_t Load(const uint8_t* p, int t) { uint32_t x = 0; std::memcpy(&x, p, Width(t)); return x; }
bool Equal(uint32_t raw, int t, uint32_t want, float wantF) {
  if (t != kFloat) return raw == want;
  const float x = F(raw);
  const float tol = wantF == std::round(wantF) ? 0.5f : 0.005f;
  return std::isfinite(x) && std::fabs(x - wantF) < tol;
}
bool Keep(int mode, int t, uint32_t now, uint32_t old, uint32_t want, float wantF) {
  switch (mode) {
    case kEq: return Equal(now, t, want, wantF);
    case kChanged: return now != old;
    case kSame: return now == old;
    case kUp: return t == kFloat ? F(now) > F(old) : t == kByte ? now > old : (int32_t)now > (int32_t)old;
    case kDown: return t == kFloat ? F(now) < F(old) : t == kByte ? now < old : (int32_t)now < (int32_t)old;
    default: return false;
  }
}

void Finish(const char* what, uint64_t t0) {
  Out("scan: %s - %zu results (%llu ms)%s", what, g_store.n, (unsigned long long)(NowMs() - t0),
      g_full ? " - result limit reached, scan again with a value to narrow it" : "");
  ++g_version;
}

void FirstScan(std::vector<Region> regs, int mode, int t, uint32_t want, float wantF) {
  const uint64_t t0 = NowMs();
  std::lock_guard l(g_storeMx);
  g_store.Clear();
  g_full = false;
  g_scanType = t;
  uint64_t total = 0, done = 0;
  for (const Region& r : regs) total += r.size;
  const int w = Width(t), step = t == kByte ? 1 : 4;
  std::vector<uint8_t> buf(1 << 20);
  for (const Region& r : regs) {
    for (uintptr_t p = r.base; p < r.base + r.size && !g_stopScan && !g_full && !g_quit; p += buf.size()) {
      const size_t len = std::min<uintptr_t>(buf.size(), r.base + r.size - p);
      done += len;
      g_progress = total ? (int)(done * 100 / total) : 100;
      if (!mem::Read(p, buf.data(), len)) continue;
      for (size_t o = 0; o + w <= len; o += step) {
        const uint32_t x = Load(buf.data() + o, t);
        if (mode == kUnknown || Equal(x, t, want, wantF))
          if (!g_store.Push(p + o, x)) { g_full = true; break; }
      }
    }
  }
  Finish(mode == kUnknown ? "first scan (unknown value)" : "first scan", t0);
}

void NextScan(int mode, uint32_t want, float wantF) {
  const uint64_t t0 = NowMs();
  std::lock_guard l(g_storeMx);
  const int t = g_scanType;
  size_t keep = 0;
  for (size_t i = 0; i < g_store.n && !g_stopScan && !g_quit; ++i) {
    if ((i & 0xFFFF) == 0) g_progress = (int)(i * 100 / std::max<size_t>(1, g_store.n));
    uint32_t now = 0;
    if (!mem::Read(g_store.a[i], &now, Width(t))) continue;
    if (!Keep(mode, t, now, g_store.v[i], want, wantF)) continue;
    g_store.a[keep] = g_store.a[i];
    g_store.v[keep] = now;
    ++keep;
  }
  g_store.n = keep;
  g_full = false;
  Finish("next scan", t0);
}

uint32_t WantRaw(int t) {
  if (t == kFloat) { uint32_t u; std::memcpy(&u, &g_fval, 4); return u; }
  return t == kByte ? (uint32_t)(g_ival & 0xFF) : (uint32_t)g_ival;
}

void StartFirst(int mode) {
  if (Pending()) { ui::NotifyKey("lab.msg.busy"); return; }
  if (!g_store.Init()) { ui::NotifyKey("common.failed"); return; }
  const int t = g_type, scope = g_scope;
  if (mode == kUnknown && scope == 1) { ui::NotifyKey("lab.msg.unknownall"); return; }
  const uint32_t want = WantRaw(t);
  const float wantF = g_fval;
  // The known blocks are gathered on the script thread; the scan itself runs on the worker.
  script::Run([mode, t, scope, want, wantF] {
    std::vector<Region> regs;
    if (scope == 0)
      for (const Range& r : Collect(true)) regs.push_back({r.addr, r.size});
    else
      regs = Writable();
    if (regs.empty()) { ui::NotifyKey("lab.msg.nodata"); return; }
    Out("scan: first scan %s for %s over %s (%zu regions)", mode == kUnknown ? "(unknown value)" : "",
        t == kFloat ? ("float " + std::to_string(wantF)).c_str() : std::to_string((int32_t)want).c_str(),
        scope == 0 ? "known game data" : "all game memory", regs.size());
    Queue([regs = std::move(regs), mode, t, want, wantF] { FirstScan(regs, mode, t, want, wantF); });
  });
}

void StartNext(int mode) {
  if (Pending()) { ui::NotifyKey("lab.msg.busy"); return; }
  if (!g_store.n) { ui::NotifyKey("lab.msg.first"); return; }
  const uint32_t want = WantRaw(g_scanType);
  const float wantF = g_fval;
  Queue([mode, want, wantF] { NextScan(mode, want, wantF); });
}

// ---- result list (render thread) ------------------------------------------------------------------
std::vector<ui::ListEntry> g_list;
uint32_t g_listVersion = ~0u;
uint64_t g_listAt = 0;

std::string Shown(uintptr_t a, int t) {
  uint32_t raw = 0;
  if (!mem::Read(a, &raw, Width(t))) return "?";
  char b[48];
  if (t == kFloat) snprintf(b, sizeof b, "%.4g", F(raw));
  else if (t == kByte) snprintf(b, sizeof b, "%u", raw & 0xFF);
  else snprintf(b, sizeof b, "%d", (int32_t)raw);
  return b;
}

const std::vector<ui::ListEntry>& Results() {
  const uint64_t now = NowMs();
  if (g_listVersion == g_version.load() && now - g_listAt < 500) return g_list;
  std::unique_lock l(g_storeMx, std::try_to_lock);
  if (!l.owns_lock()) return g_list;   // a scan is running: keep the old list
  g_listVersion = g_version.load();
  g_listAt = now;
  g_list.clear();
  const int t = g_scanType;
  for (size_t i = 0; i < g_store.n && i < 300; ++i) {
    char name[64];
    snprintf(name, sizeof name, "%llX = %s", (unsigned long long)g_store.a[i], Shown(g_store.a[i], t).c_str());
    g_list.push_back({name, Describe(g_store.a[i]), t == kFloat ? "float" : t == kByte ? "byte" : "int", g_store.a[i]});
  }
  return g_list;
}

// ---- picked address --------------------------------------------------------------------------------
int g_pickType = kInt;
bool g_freeze = false, g_freezeOn = false;
uint32_t g_freezeVal = 0;

// ---- who writes the picked value (hardware write watch) -------------------------------------------
std::atomic<uint64_t> g_whoUntil{0};
uintptr_t g_whoAt = 0;
void WhoTick(uint64_t now) {
  const uint64_t until = g_whoUntil.load();
  if (!until || now < until) return;
  g_whoUntil = 0;
  watch::Stop();
  watch::Hit h[16];
  const int n = watch::Hits(h, 16);
  Out("who writes %p (%s): %d instruction(s) in 15 s", (void*)g_whoAt, Describe(g_whoAt).c_str(), n);
  for (int i = 0; i < n; ++i) Out("  %s", watch::Describe(h[i]).c_str());
  Flush();
  ui::NotifyKey(n ? "lab.msg.who" : "lab.msg.nowho", n);
}

// ---- tick (script thread) -------------------------------------------------------------------------
void Tick() {
  const bool want = g_rec && ui::DebugMode();
  const uint64_t now = NowMs();
  WhoTick(now);
  if (want != g_recActive && !(want && Pending())) {   // a new session waits for the last report
    g_recActive = want;
    if (want) StartRec(now); else StopRec(now);
  }
  if (g_recActive && now - g_lastSample >= (uint64_t)std::max(0, g_rateMs)) {
    g_lastSample = now;
    Sample(now);
  }
  const uintptr_t pick = g_pick.load();
  if (g_freeze && pick && ui::DebugMode()) {
    if (!g_freezeOn) { g_freezeVal = mem::GetOr<uint32_t>(pick, 0); g_freezeOn = true; Out("freeze: %p held at %s", (void*)pick, Both(g_freezeVal).c_str()); }
    mem::Write(pick, &g_freezeVal, Width(g_pickType));
  } else if (g_freezeOn) {
    g_freezeOn = false;
    if (!g_freeze) Out("freeze: released");
    g_freeze = false;
  }
  if (now - g_lastFlush >= 1000) { g_lastFlush = now; Flush(); }
}

std::string Status() {
  if (g_recActive) {
    const uint32_t s = (uint32_t)((NowMs() - g_t0) / 1000);
    if (NowMs() < g_learnUntil) return std::string(i18n::T("lab.st.learn"));
    return i18n::F("lab.st.rec", s / 60, s % 60, g_nEvents.load(), g_nFields.load(), g_nFound.load());
  }
  if (Pending()) return i18n::F("lab.st.work", g_progress.load());
  return std::string(i18n::T("lab.st.idle"));
}

// ---- strings ---------------------------------------------------------------------------------------
CPV_STRINGS(kStrings) = {
    {"lab.sec.auto", "Discover", "Descobrir", "Descubrir"},
    {"lab.auto", "Discover while I play", "Descobrir enquanto jogo", "Descubrir mientras juego"},
    {"lab.auto.d", "Turn on, then just play: work out, fight, drive, shop, do an activity. The trainer notices what happens on its own, notes which game values change at each moment and looks for where the game keeps its own copies. Turn off when done: a report is written to capture.txt. Send it with log.txt.",
     "Ligue e simplesmente jogue: treine, lute, dirija, compre, faça uma atividade. O trainer percebe sozinho o que acontece, anota quais valores do jogo mudam em cada momento e procura onde o jogo guarda as próprias cópias. Desligue ao terminar: um relatório é gravado no capture.txt. Envie junto com o log.txt.",
     "Actívalo y simplemente juega: entrena, pelea, conduce, compra, haz una actividad. El trainer nota solo lo que pasa, apunta qué valores del juego cambian en cada momento y busca dónde guarda el juego sus propias copias. Apágalo al terminar: se escribe un informe en capture.txt. Envíalo con log.txt."},
    {"lab.mark", "Something happened!", "Algo aconteceu!", "¡Algo pasó!"},
    {"lab.mark.d", "Optional: press it the moment something you care about happens that the trainer cannot see (a notification, a reward, a level up). Press F11 on this row to give it a key.",
     "Opcional: aperte no momento em que acontecer algo que importa e o trainer não vê (uma notificação, uma recompensa, um nível novo). Aperte F11 nesta linha para dar uma tecla a ela.",
     "Opcional: púlsalo en el momento en que pase algo que te importa y el trainer no ve (una notificación, una recompensa, una subida de nivel). Pulsa F11 en esta fila para asignarle una tecla."},
    {"lab.status", "Status", "Estado", "Estado"},
    {"lab.status.d", "What the lab is doing: recording time, events noticed, values changed, and game copies found so far.",
     "O que o laboratório está fazendo: tempo de gravação, eventos percebidos, valores que mudaram e cópias do jogo achadas até agora.",
     "Qué hace el laboratorio: tiempo de grabación, eventos detectados, valores cambiados y copias del juego encontradas hasta ahora."},
    {"lab.st.idle", "off", "desligado", "apagado"},
    {"lab.st.learn", "getting ready (3 s)...", "preparando (3 s)...", "preparando (3 s)..."},
    {"lab.st.rec", "%d:%02d · %d events · %d values · %d copies", "%d:%02d · %d eventos · %d valores · %d cópias",
     "%d:%02d · %d eventos · %d valores · %d copias"},
    {"lab.st.work", "working... %d%%", "trabalhando... %d%%", "trabajando... %d%%"},
    {"lab.file", "Report file", "Arquivo do relatório", "Archivo del informe"},
    {"lab.file.d", "Send this file together with log.txt.", "Envie este arquivo junto com o log.txt.", "Envía este archivo junto con log.txt."},
    {"lab.clear", "Clear report file", "Limpar arquivo do relatório", "Vaciar archivo del informe"},
    {"lab.clear.d", "Empties capture.txt before a new session.", "Esvazia o capture.txt antes de uma nova sessão.", "Vacía capture.txt antes de una nueva sesión."},

    {"lab.sec.adv", "Advanced", "Avançado", "Avanzado"},
    {"lab.adv", "Advanced tools", "Ferramentas avançadas", "Herramientas avanzadas"},
    {"lab.adv.d", "Value scanner, freeze, pointer finder and recorder settings, for when you know what number you are looking for.",
     "Busca de valores, congelar, localizador de ponteiros e ajustes do gravador, para quando você sabe qual número procura.",
     "Buscador de valores, congelar, buscador de punteros y ajustes del grabador, para cuando sabes qué número buscas."},
    {"lab.sec.rec", "Recorder settings", "Ajustes do gravador", "Ajustes del grabador"},
    {"lab.noise", "Ignore background changes", "Ignorar mudanças de fundo", "Ignorar cambios de fondo"},
    {"lab.noise.d", "The first 3 seconds learn which values change on their own (timers, animation) and leave them out.",
     "Os 3 primeiros segundos aprendem quais valores mudam sozinhos (cronômetros, animação) e os deixam de fora.",
     "Los 3 primeros segundos aprenden qué valores cambian solos (temporizadores, animación) y los dejan fuera."},
    {"lab.rate", "Sample every", "Amostrar a cada", "Muestrear cada"},
    {"lab.rate.d", "How often the game data is looked at. 0 = every frame (catches the fastest changes, bigger file).",
     "Com que frequência os dados do jogo são olhados. 0 = todo quadro (pega as mudanças mais rápidas, arquivo maior).",
     "Cada cuánto se miran los datos del juego. 0 = cada fotograma (capta los cambios más rápidos, archivo más grande)."},
    {"lab.sec.src", "What to watch", "O que observar", "Qué observar"},
    {"lab.src.ped", "Player character", "Personagem", "Personaje"},
    {"lab.src.ped.d", "The player entity itself.", "A própria entidade do jogador.", "La propia entidad del jugador."},
    {"lab.src.comp", "Player components", "Componentes do jogador", "Componentes del jugador"},
    {"lab.src.comp.d", "Every component of the player (health, stamina, inventory, flags...), each named by its number.",
     "Todos os componentes do jogador (vida, fôlego, inventário, flags...), cada um pelo seu número.",
     "Todos los componentes del jugador (salud, resistencia, inventario, flags...), cada uno por su número."},
    {"lab.src.veh", "Vehicle", "Veículo", "Vehículo"},
    {"lab.src.veh.d", "The vehicle you sit in and its components.", "O veículo em que você está e seus componentes.", "El vehículo en el que vas y sus componentes."},
    {"lab.src.health", "Health record", "Registro de vida", "Registro de salud"},
    {"lab.src.health.d", "Health, maximum health and the health state.", "Vida, vida máxima e o estado de saúde.", "Salud, salud máxima y el estado de salud."},
    {"lab.src.stats", "Training data", "Dados de treino", "Datos de entrenamiento"},
    {"lab.src.stats.d", "Muscle, Cardio and Focus data of the character you play (once the Stats page has found it). Its changes are followed through all memory to find the game's own copies.",
     "Dados de Músculo, Cardio e Foco do personagem atual (depois que a página de Atributos os achar). As mudanças são seguidas por toda a memória para achar as cópias do próprio jogo.",
     "Datos de Músculo, Cardio y Enfoque del personaje actual (cuando la página de Atributos los haya encontrado). Sus cambios se siguen por toda la memoria para encontrar las copias del propio juego."},
    {"lab.src.prompt", "Button prompts", "Comandos de botão", "Indicaciones de botón"},
    {"lab.src.prompt.d", "Hold and button-mash prompts while they are on screen (gym, activities, minigames).",
     "Comandos de segurar e apertar botões enquanto aparecem na tela (academia, atividades, minijogos).",
     "Indicaciones de mantener y pulsar botones mientras están en pantalla (gimnasio, actividades, minijuegos)."},
    {"lab.sec.scan", "Value scanner", "Busca de valores", "Buscador de valores"},
    {"lab.type", "Value type", "Tipo de valor", "Tipo de valor"},
    {"lab.type.d", "How the value is stored. Whole numbers (money, ammo) are usually 4-byte integers; bars and meters are usually floats.",
     "Como o valor é guardado. Números inteiros (dinheiro, munição) costumam ser inteiros de 4 bytes; barras e medidores costumam ser float.",
     "Cómo se guarda el valor. Los números enteros (dinero, munición) suelen ser enteros de 4 bytes; barras y medidores suelen ser float."},
    {"lab.type.o.int", "4-byte integer", "Inteiro de 4 bytes", "Entero de 4 bytes"},
    {"lab.type.o.float", "Float", "Float", "Float"},
    {"lab.type.o.byte", "Byte", "Byte", "Byte"},
    {"lab.scope", "Search in", "Procurar em", "Buscar en"},
    {"lab.scope.d", "Known game data is instant and covers the player, vehicle, health, training and prompts. All memory finds anything but takes a few seconds.",
     "Dados conhecidos é instantâneo e cobre jogador, veículo, vida, treino e comandos. Toda a memória acha qualquer coisa, mas leva alguns segundos.",
     "Datos conocidos es instantáneo y cubre jugador, vehículo, salud, entrenamiento e indicaciones. Toda la memoria encuentra cualquier cosa, pero tarda unos segundos."},
    {"lab.scope.o.known", "Known game data", "Dados conhecidos do jogo", "Datos conocidos del juego"},
    {"lab.scope.o.all", "All game memory", "Toda a memória do jogo", "Toda la memoria del juego"},
    {"lab.ival", "Value (integer / byte)", "Valor (inteiro / byte)", "Valor (entero / byte)"},
    {"lab.ival.d", "The number to look for when the type is integer or byte. Type it in.", "O número a procurar quando o tipo é inteiro ou byte. Digite.", "El número a buscar cuando el tipo es entero o byte. Escríbelo."},
    {"lab.fval", "Value (float)", "Valor (float)", "Valor (float)"},
    {"lab.fval.d", "The number to look for when the type is float. Whole numbers also match nearby values (100 finds 99.6 to 100.4).",
     "O número a procurar quando o tipo é float. Números inteiros também acham valores próximos (100 acha de 99,6 a 100,4).",
     "El número a buscar cuando el tipo es float. Los enteros también encuentran valores cercanos (100 encuentra de 99,6 a 100,4)."},
    {"lab.first", "New scan: exact value", "Nova busca: valor exato", "Nueva búsqueda: valor exacto"},
    {"lab.first.d", "Starts over and keeps every place that holds the value above.", "Recomeça e guarda todo lugar que tem o valor acima.", "Empieza de nuevo y guarda cada sitio que tiene el valor de arriba."},
    {"lab.firstu", "New scan: unknown value", "Nova busca: valor desconhecido", "Nueva búsqueda: valor desconocido"},
    {"lab.firstu.d", "Starts over keeping every value in the known game data; then narrow it with changed / increased / decreased. Known game data only.",
     "Recomeça guardando todos os valores dos dados conhecidos; depois filtre com mudou / aumentou / diminuiu. Só em dados conhecidos.",
     "Empieza de nuevo guardando todos los valores de los datos conocidos; luego filtra con cambió / aumentó / disminuyó. Solo en datos conocidos."},
    {"lab.eq", "Next: equals value", "Próxima: igual ao valor", "Siguiente: igual al valor"},
    {"lab.eq.d", "Keeps the results that now hold the value above.", "Mantém os resultados que agora têm o valor acima.", "Mantiene los resultados que ahora tienen el valor de arriba."},
    {"lab.chg", "Next: changed", "Próxima: mudou", "Siguiente: cambió"},
    {"lab.chg.d", "Keeps the results that changed since the last scan.", "Mantém os resultados que mudaram desde a última busca.", "Mantiene los resultados que cambiaron desde la última búsqueda."},
    {"lab.same", "Next: unchanged", "Próxima: não mudou", "Siguiente: sin cambios"},
    {"lab.same.d", "Keeps the results that did not change since the last scan.", "Mantém os resultados que não mudaram desde a última busca.", "Mantiene los resultados que no cambiaron desde la última búsqueda."},
    {"lab.up", "Next: increased", "Próxima: aumentou", "Siguiente: aumentó"},
    {"lab.up.d", "Keeps the results that went up since the last scan.", "Mantém os resultados que subiram desde a última busca.", "Mantiene los resultados que subieron desde la última búsqueda."},
    {"lab.down", "Next: decreased", "Próxima: diminuiu", "Siguiente: disminuyó"},
    {"lab.down.d", "Keeps the results that went down since the last scan.", "Mantém os resultados que desceram desde a última busca.", "Mantiene los resultados que bajaron desde la última búsqueda."},
    {"lab.stop", "Stop scan", "Parar busca", "Detener búsqueda"},
    {"lab.stop.d", "Stops a scan that is still running.", "Para uma busca que ainda está rodando.", "Detiene una búsqueda que sigue en marcha."},
    {"lab.count", "Results", "Resultados", "Resultados"},
    {"lab.count.d", "How many places match so far.", "Quantos lugares batem até agora.", "Cuántos sitios coinciden hasta ahora."},
    {"lab.results", "Show results", "Ver resultados", "Ver resultados"},
    {"lab.results.d", "The first 300 results with their live value and where they are. Enter picks one.",
     "Os 300 primeiros resultados com o valor atual e onde estão. Enter escolhe um.",
     "Los 300 primeros resultados con su valor actual y dónde están. Enter elige uno."},
    {"lab.sec.pick", "Picked address", "Endereço escolhido", "Dirección elegida"},
    {"lab.pick", "Picked", "Escolhido", "Elegida"},
    {"lab.pick.d", "The result you picked, its live value and where it lives. Discover watches it too.",
     "O resultado escolhido, o valor atual e onde ele fica. O Descobrir também o observa.",
     "El resultado elegido, su valor actual y dónde está. Descubrir también lo observa."},
    {"lab.freeze", "Freeze value", "Congelar valor", "Congelar valor"},
    {"lab.freeze.d", "Holds the picked value where it is now, to test whether it is the right one. Turn off to let the game change it again.",
     "Mantém o valor escolhido como está agora, para testar se é o certo. Desligue para o jogo voltar a mudá-lo.",
     "Mantiene el valor elegido como está ahora, para probar si es el correcto. Apágalo para que el juego vuelva a cambiarlo."},
    {"lab.ptr", "Find pointers to it", "Achar ponteiros para ele", "Buscar punteros hacia él"},
    {"lab.ptr.d", "Looks for fixed paths from the game image to the picked value ([[image+X]+A]+B), so a feature can find it again after a restart. Written to capture.txt.",
     "Procura caminhos fixos da imagem do jogo até o valor escolhido ([[imagem+X]+A]+B), para uma função achá-lo de novo depois de reiniciar. Vai para o capture.txt.",
     "Busca caminos fijos desde la imagen del juego hasta el valor elegido ([[imagen+X]+A]+B), para que una función lo encuentre tras reiniciar. Se escribe en capture.txt."},
    {"lab.who", "Who writes it? (15 s)", "Quem escreve nele? (15 s)", "¿Quién lo escribe? (15 s)"},
    {"lab.who.d", "Watches the picked value for 15 seconds and notes every piece of game code that writes it, with the pointers it used. Play normally meanwhile. Written to capture.txt.",
     "Observa o valor escolhido por 15 segundos e anota cada trecho de código do jogo que escreve nele, com os ponteiros usados. Jogue normalmente enquanto isso. Vai para o capture.txt.",
     "Observa el valor elegido durante 15 segundos y anota cada parte del código del juego que lo escribe, con los punteros que usó. Juega con normalidad mientras tanto. Se escribe en capture.txt."},
    {"lab.msg.watching", "Watching for 15 s - play normally.", "Observando por 15 s - jogue normalmente.", "Observando 15 s - juega con normalidad."},
    {"lab.msg.who", "%d writer(s) noted in capture.txt.", "%d escritor(es) anotado(s) no capture.txt.", "%d escritor(es) anotado(s) en capture.txt."},
    {"lab.msg.nowho", "Nothing wrote it in 15 s.", "Nada escreveu nele em 15 s.", "Nada lo escribió en 15 s."},
    {"lab.msg.rec", "Discovering - just play normally. Turn it off when done.", "Descobrindo - jogue normalmente. Desligue ao terminar.", "Descubriendo - juega con normalidad. Apágalo al terminar."},
    {"lab.msg.writing", "Writing the report - a few seconds.", "Gravando o relatório - alguns segundos.", "Escribiendo el informe - unos segundos."},
    {"lab.msg.saved", "Report ready in capture.txt.", "Relatório pronto no capture.txt.", "Informe listo en capture.txt."},
    {"lab.msg.mark", "Noted (%d).", "Anotado (%d).", "Anotado (%d)."},
    {"lab.msg.notrec", "Turn on Discover while I play first.", "Ligue Descobrir enquanto jogo primeiro.", "Activa Descubrir mientras juego primero."},
    {"lab.msg.busy", "Still working - try again in a moment.", "Ainda trabalhando - tente de novo em instantes.", "Aún trabajando - inténtalo de nuevo en un momento."},
    {"lab.msg.first", "Do a new scan first.", "Faça uma nova busca primeiro.", "Haz una nueva búsqueda primero."},
    {"lab.msg.unknownall", "Unknown-value scans work on known game data only.", "Buscas de valor desconhecido só funcionam em dados conhecidos.", "Las búsquedas de valor desconocido solo funcionan en datos conocidos."},
    {"lab.msg.nodata", "No game data to search yet - load into the game first.", "Ainda não há dados do jogo - entre no jogo primeiro.", "Aún no hay datos del juego - entra en la partida primero."},
    {"lab.msg.picked", "Picked %s.", "Escolhido %s.", "Elegida %s."},
    {"lab.msg.nopick", "Pick a result first.", "Escolha um resultado primeiro.", "Elige un resultado primero."},
    {"lab.msg.ptr", "%d pointer paths found - see capture.txt.", "%d caminhos de ponteiro achados - veja o capture.txt.", "%d caminos de puntero encontrados - mira capture.txt."},
    {"lab.msg.noptr", "No fixed path found (see capture.txt for the nearest holders).", "Nenhum caminho fixo achado (veja os mais próximos no capture.txt).", "No se encontró un camino fijo (mira los más cercanos en capture.txt)."},
    {"lab.msg.cleared", "capture.txt emptied.", "capture.txt esvaziado.", "capture.txt vaciado."},
    {"lab.st.scanning", "scanning... %d%%", "buscando... %d%%", "buscando... %d%%"},
};
}  // namespace

CPV_GROUP(DebugLab, 90) {
  i18n::Add(kStrings);
  auto ready = [] { return game::Ready(); };
  auto idle = [] { return game::Ready() && !Pending(); };
  auto& p = ui::Tab("debug");

  p.Separator("lab.sec.auto");
  p.Toggle("lab.auto", &g_rec).NoSave().When(ready, "ui.notready");
  p.Action("lab.mark", [] {
    if (!g_rec) { ui::NotifyKey("lab.msg.notrec"); return; }
    script::Run([] {
      if (!g_recActive) return;
      int n = 0;
      for (const Event& e : g_events) n += e.what.rfind("you pressed", 0) == 0;
      AddEvent(NowMs(), "you pressed Something happened (" + std::to_string(n + 1) + ")");
      ui::NotifyKey("lab.msg.mark", n + 1);
    });
  }).When(ready, "ui.notready");
  p.Info("lab.status", [] { return Status(); });
  p.Info("lab.file", [] { return std::string("%LOCALAPPDATA%\\cpVICE\\capture.txt"); });
  p.Action("lab.clear", [] {
    std::lock_guard l(g_outMx);
    g_out.clear();
    DeleteFileW((DataDir() + L"capture.txt").c_str());
    ui::NotifyKey("lab.msg.cleared");
  }).NoBind();

  p.Separator("lab.sec.adv");
  auto& a = p.Sub("lab.adv");
  a.Separator("lab.sec.scan");
  a.Choice("lab.type", &g_type, {"lab.type.o.int", "lab.type.o.float", "lab.type.o.byte"}).NoBind();
  a.Choice("lab.scope", &g_scope, {"lab.scope.o.known", "lab.scope.o.all"}).NoBind();
  a.Int("lab.ival", &g_ival, -2000000000, 2000000000, 1).NoBind();
  a.Float("lab.fval", &g_fval, -10000000.f, 10000000.f, 1.f, "%.3f").NoBind();
  a.Action("lab.first", [] { StartFirst(kExact); }).NoBind().When(idle, "lab.msg.busy");
  a.Action("lab.firstu", [] { StartFirst(kUnknown); }).NoBind().When(idle, "lab.msg.busy");
  a.Action("lab.eq", [] { StartNext(kEq); }).NoBind().When(idle, "lab.msg.busy");
  a.Action("lab.chg", [] { StartNext(kChanged); }).NoBind().When(idle, "lab.msg.busy");
  a.Action("lab.same", [] { StartNext(kSame); }).NoBind().When(idle, "lab.msg.busy");
  a.Action("lab.up", [] { StartNext(kUp); }).NoBind().When(idle, "lab.msg.busy");
  a.Action("lab.down", [] { StartNext(kDown); }).NoBind().When(idle, "lab.msg.busy");
  a.Action("lab.stop", [] { g_stopScan = true; }).NoBind().Hidden([] { return !g_busy.load(); });
  a.Info("lab.count", [] {
    if (g_busy) return i18n::F("lab.st.scanning", g_progress.load());
    return std::to_string(g_store.n) + (g_full ? "+" : "");
  });
  a.List("lab.results", &Results, [](const ui::ListEntry& e) {
    g_pick = (uintptr_t)e.data;
    g_pickType = g_scanType;
    g_freeze = false;
    Out("picked %p (%s), %s", (void*)e.data, e.sub.c_str(), e.name.c_str());
    ui::NotifyKey("lab.msg.picked", e.name.c_str());
  });

  a.Separator("lab.sec.pick");
  a.Info("lab.pick", [] {
    const uintptr_t at = g_pick.load();
    if (!at) return std::string("-");
    char b[48];
    snprintf(b, sizeof b, "%llX = ", (unsigned long long)at);
    return b + Shown(at, g_pickType);
  });
  a.Toggle("lab.freeze", &g_freeze).NoSave().NoBind().When([] { return g_pick.load() != 0; }, "lab.msg.nopick");
  a.Action("lab.ptr", [] {
    const uintptr_t at = g_pick.load();
    if (!at) { ui::NotifyKey("lab.msg.nopick"); return; }
    if (Pending()) { ui::NotifyKey("lab.msg.busy"); return; }
    Queue([at] {
      Out("pointers: looking for paths to %p (%s)", (void*)at, Describe(at).c_str());
      const int n = FindPointers(at, "  ");
      ui::NotifyKey(n ? "lab.msg.ptr" : "lab.msg.noptr", n);
    });
  }).NoBind().When([] { return g_pick.load() != 0 && !Pending(); }, "lab.msg.nopick");
  a.Action("lab.who", [] {
    const uintptr_t at = g_pick.load() & ~(uintptr_t)3;
    if (!at) { ui::NotifyKey("lab.msg.nopick"); return; }
    if (g_whoUntil.load() || !watch::Start(at, 15000)) { ui::NotifyKey("lab.msg.busy"); return; }
    g_whoAt = at;
    g_whoUntil = NowMs() + 15200;
    Out("who writes %p: watching for 15 s", (void*)at);
    ui::NotifyKey("lab.msg.watching");
  }).NoBind().When([] { return g_pick.load() != 0; }, "lab.msg.nopick");

  a.Separator("lab.sec.rec");
  a.Toggle("lab.noise", &g_noise).NoBind();
  a.Int("lab.rate", &g_rateMs, 0, 2000, 50, "%d ms").NoBind();
  a.Separator("lab.sec.src");
  a.Toggle("lab.src.ped", &g_srcPed).NoBind();
  a.Toggle("lab.src.comp", &g_srcComp).NoBind();
  a.Toggle("lab.src.veh", &g_srcVeh).NoBind();
  a.Toggle("lab.src.health", &g_srcHealth).NoBind();
  a.Toggle("lab.src.stats", &g_srcStats).NoBind();
  a.Toggle("lab.src.prompt", &g_srcPrompt).NoBind();

  script::Every("debug.lab", &Tick);
  features::OnShutdown([] {
    g_rec = false;
    g_freeze = false;
    script::RunSync([] { if (g_recActive) { g_recActive = false; Out("==== discover stopped (unload) ===="); } qte::Trace(false); Tick(); }, 800);
    g_quit = true;
    g_stopScan = true;
    {
      std::lock_guard l(g_jobMx);
      g_jobs.clear();
    }
    if (g_worker.joinable()) g_worker.join();
    FollowReset();
    Flush();
  });
}
