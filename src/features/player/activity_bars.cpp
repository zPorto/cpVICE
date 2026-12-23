// cpVICE - activity bars (button prompts / QTEs): while Unlimited stamina is on, the bars of hold
// and button-mash prompts (gym lifts, kettlebells, pull-ups...) can rise but no longer drain.
// Also feeds the debug lab with the prompts that are live. Docs: docs/features/activity_bars.md.
//
// How the game runs these prompts (1.0.2.1, mapped statically):
//  * Every prompt kind is a behaviour object with its own vtable; slot 7 is its per-frame update
//    (rcx = behaviour, rdx = frame context). All kinds keep the bar's fill (0..1) at +0x14: the
//    shared getter RVA 0x47E810 is `vmovss xmm0,[rcx+0x14]`, and the kinds with their own getter
//    (slot 4) read the same field before scaling it.
//  * The v1.1.0 build only stopped the "hold with decay" kind from draining. The user's gym log
//    showed the gym uses other kinds ("hold", "hold indefinite", "hold assist", "rapid mash"), so
//    the bar kept draining. Now each kind's update is wrapped: if the fill went down by a small
//    step (a drain: rate * frame time), the value from before the update is put back. A big drop
//    (a finished rep resetting to 0) is let through, so the activity still moves on.
//  * The shared prompt step (RVA 0x42D5D0, called first by every update with rcx = behaviour)
//    names each kind once in the log, so the next log shows the kind if a bar still drains.
#include "../features.hpp"
#include "../shared.hpp"
#include "../../game/ent.hpp"
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <utility>

using namespace cpv;

namespace {
// One update function per row; several prompt kinds can share it (all their vtables are proven).
struct Target {
  const char* name;
  uint32_t fn;             // hooked function (RVA)
  const char* proof;       // its first bytes (E8 targets left as wildcards)
  uint32_t vt[3];          // vtables whose slot 7 must lead here (0 = unused)
  uint32_t thunk;          // slot 7 holds this E9 thunk instead of fn (0 = slot 7 is fn)
};
constexpr Target kTargets[] = {
    {"hold", 0x42DCA0, "41 56 56 57 53 48 83 EC 28 48 89 D6 8A 52 0C 48 89 CF E8", {0x61A50E0, 0x61A5140, 0x61A5200}, 0x42D150},
    {"hold indefinite", 0x42D460, "56 57 55 53 48 83 EC 28 48 89 D7 8A 52 0C 48 89 CE E8", {0x61A5260}, 0},
    {"hold assist", 0x22D9710, "56 48 83 EC 20 8A 52 0C 48 89 CE E8", {0x61A56E0}, 0},
    {"rapid mash", 0x22D9740, "56 48 83 EC 20 48 89 CE E8", {0x61A5740}, 0},
    {"mash", 0x22D8AF0, "41 56 56 57 55 53 48 83 EC 30 C7 44 24 2C 00 00 00 00 31 DB 48 89 D7", {0x61A54A0, 0x61A55C0, 0x61A5620}, 0},
    {"mash indefinite", 0x22D8950, "56 57 53 48 83 EC 20 48 89 CE E8", {0x61A5560}, 0},
    {"quick hold", 0x22D7830, "56 57 48 83 EC 28 48 89 D7 B2 01 48 89 CE E8", {0x61A52C0}, 0},
    {"hold auto-fill", 0x22D7FE0, "56 57 48 83 EC 38 C5 F8 29 74 24 20 48 89 D7 8A 52 0C 48 89 CE E8", {0x61A5320}, 0},
    {"hold with decay", 0x22D8350, "56 57 55 53 48 83 EC 48 C5 F8 29 7C 24 30 C5 F8 29 74 24 20 48 89 D7 8A 52 0C 48 89 CE E8", {0x61A5380}, 0},
};
constexpr int kTargetCount = (int)(sizeof kTargets / sizeof kTargets[0]);
constexpr uint32_t kFill = 0x14;
constexpr float kMaxDrainStep = 0.2f;   // larger drops in one update are resets, not drains

constexpr uint32_t kRvaPromptStep = 0x42D5D0;
constexpr const char* kPPromptStep = "41 56 56 57 53 48 83 EC 28 48 89 CE 84 D2 74";

// Prompt behaviour vtables (game RVAs) -> readable kind, for the log and the debug lab.
struct Kind { uint32_t vt; const char* name; };
constexpr Kind kKinds[] = {
    {0x61A54A0, "mash"}, {0x61A55C0, "mash with resistance"}, {0x61A5620, "mash auto-fill"},
    {0x61A5680, "mash custom"}, {0x61A5560, "mash indefinite"}, {0x61A5740, "rapid mash"},
    {0x61A50E0, "hold"}, {0x61A5140, "hold (base)"}, {0x61A5200, "hold (2)"}, {0x61A52C0, "quick hold"},
    {0x61A5260, "hold indefinite"}, {0x61A5320, "hold auto-fill"}, {0x61A5380, "hold with decay"},
    {0x61A5080, "timed press"}, {0x61A5440, "target zone (breathing / meditation)"},
    {0x61A56E0, "hold assist"}, {0x61A53E0, "rotate"}, {0x619CE70, "pass-through"},
};

using UpdateFn = uint64_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using StepFn = uint64_t (*)(uintptr_t, uint64_t);
UpdateFn g_orig[kTargetCount] = {};
StepFn g_stepOrig = nullptr;
std::atomic<bool> g_hold{false}, g_trace{false};
std::atomic<int> g_state{0};  // 0 not tried, 1 installed, 2 refused

// Small lock-free tables written on the game thread.
constexpr int kSlots = 32;
std::atomic<uintptr_t> g_seenKind[kSlots], g_keptBar[kSlots];
struct Live { std::atomic<uintptr_t> self{0}; std::atomic<uint32_t> vt{0}, fill{0}; std::atomic<uint64_t> t{0}; };
Live g_live[kSlots];

bool FirstSight(std::atomic<uintptr_t>* set, uintptr_t v) {
  for (int i = 0; i < kSlots; ++i) {
    uintptr_t cur = set[i].load();
    if (cur == v) return false;
    if (!cur && set[i].compare_exchange_strong(cur, v)) return true;
    if (cur == v) return false;
  }
  return false;  // full: stay quiet
}
const char* KindName(uint32_t rva) {
  for (const Kind& k : kKinds) if (k.vt == rva) return k.name;
  return "unknown";
}
uint32_t VtRva(uintptr_t self) {
  const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(self);
  return game::InImage(vt) ? (uint32_t)(vt - game::Base()) : 0;
}
float AsFloat(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }

void Remember(uintptr_t self, uint32_t vt, uint32_t fill) {
  const uint64_t now = NowMs();
  int slot = -1;
  for (int i = 0; i < kSlots && slot < 0; ++i) if (g_live[i].self.load(std::memory_order_relaxed) == self) slot = i;
  if (slot < 0) {  // oldest slot
    uint64_t oldest = UINT64_MAX;
    for (int i = 0; i < kSlots; ++i) {
      const uint64_t t = g_live[i].t.load(std::memory_order_relaxed);
      if (t < oldest) { oldest = t; slot = i; }
    }
  }
  g_live[slot].self.store(self, std::memory_order_relaxed);
  g_live[slot].vt.store(vt, std::memory_order_relaxed);
  g_live[slot].fill.store(fill, std::memory_order_relaxed);
  g_live[slot].t.store(now, std::memory_order_relaxed);
}

// The fill is copied as an integer before the call so no float register is touched on the way in.
template <int I>
uint64_t Update(uintptr_t self, uintptr_t ctx, uintptr_t a3, uintptr_t a4) {
  const bool hold = g_hold.load(std::memory_order_relaxed), trace = g_trace.load(std::memory_order_relaxed);
  if (!hold && !trace) return g_orig[I](self, ctx, a3, a4);
  const uint32_t raw = *reinterpret_cast<volatile uint32_t*>(self + kFill);
  const uint64_t r = g_orig[I](self, ctx, a3, a4);
  float* fill = reinterpret_cast<float*>(self + kFill);
  const float before = AsFloat(raw), after = *fill;
  if (hold && std::isfinite(before) && std::isfinite(after) && before <= 1.5f && after < before &&
      before - after <= kMaxDrainStep) {
    *fill = before;
    if (FirstSight(g_keptBar, self))
      Log("bars: %s bar %p kept at %.2f (it would have drained to %.2f)", kTargets[I].name, (void*)self, before, after);
  }
  if (trace) {
    uint32_t now;
    std::memcpy(&now, fill, 4);
    Remember(self, VtRva(self), now);
  }
  return r;
}
template <int... I> constexpr auto MakeDetours(std::integer_sequence<int, I...>) {
  return std::array<void*, sizeof...(I)>{reinterpret_cast<void*>(&Update<I>)...};
}
const auto kDetours = MakeDetours(std::make_integer_sequence<int, kTargetCount>{});

uint64_t PromptStep(uintptr_t self, uint64_t flag) {
  if (g_hold.load(std::memory_order_relaxed) || g_trace.load(std::memory_order_relaxed)) {
    const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(self);
    if (FirstSight(g_seenKind, vt)) {
      const uint32_t rva = game::InImage(vt) ? (uint32_t)(vt - game::Base()) : 0;
      Log("bars: prompt kind seen: %s (vt +0x%X)", KindName(rva), rva);
    }
  }
  return g_stepOrig(self, flag);
}

bool Proven(const Target& t) {
  const uintptr_t fn = ent::Fn(t.name, t.fn, t.proof);
  if (!fn) return false;
  const uintptr_t slot7 = t.thunk ? game::Rva(t.thunk) : fn;
  if (t.thunk && (mem::GetOr<uint8_t>(slot7, 0) != 0xE9 || mem::CallTarget(slot7) != fn)) return false;
  for (uint32_t vt : t.vt)
    if (vt && mem::GetOr<uintptr_t>(game::Rva(vt) + 7 * 8, 0) != slot7) return false;
  return true;
}

bool Install() {
  int ok = 0;
  for (int i = 0; i < kTargetCount; ++i) {
    const Target& t = kTargets[i];
    if (!Proven(t)) { Log("bars: %s - proof failed, left alone", t.name); continue; }
    char name[64];
    snprintf(name, sizeof name, "bars %s", t.name);
    if (hook::Create(name, game::Rva(t.fn), kDetours[i], (void**)&g_orig[i])) ++ok;
  }
  const uintptr_t step = ent::Fn("bars.promptstep", kRvaPromptStep, kPPromptStep);
  const bool diag = step && hook::Create("bars prompt step", step, (void*)&PromptStep, (void**)&g_stepOrig);
  Log("bars: %d of %d prompt kinds covered (kind log %s)", ok, kTargetCount, diag ? "on" : "off");
  return ok > 0;
}

void Ensure() {
  if (g_state.load() == 0 && game::Ready()) g_state = Install() ? 1 : 2;
}
}  // namespace

namespace cpv::qte {
void HoldBars(bool on) {
  if (on) Ensure();
  g_hold = on && g_state.load() == 1;
}
void Trace(bool on) {
  if (on) Ensure();
  g_trace = on && g_state.load() == 1;
}
bool Covered() { return g_state.load() == 1; }

int Recent(LivePrompt* out, int max, uint64_t withinMs) {
  const uint64_t now = NowMs();
  int n = 0;
  for (int i = 0; i < kSlots && n < max; ++i) {
    const uint64_t t = g_live[i].t.load(std::memory_order_relaxed);
    const uintptr_t self = g_live[i].self.load(std::memory_order_relaxed);
    if (!self || now - t > withinMs) continue;
    const uint32_t vt = g_live[i].vt.load(std::memory_order_relaxed);
    out[n++] = {self, vt, AsFloat(g_live[i].fill.load(std::memory_order_relaxed)), now - t, KindName(vt)};
  }
  return n;
}
}  // namespace cpv::qte
