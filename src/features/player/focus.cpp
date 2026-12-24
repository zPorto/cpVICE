// cpVICE - Player > Survival: Infinite focus (the R3 + L3 focus ability). EXPERIMENTAL.
//
// Two halves, each byte-proven on its own (docs/features/focus.md):
//  * Meter: focus is an ability slot of the player's component 0x41. The game's own natives add to
//    the meter and refill its segments; while the toggle is on, slots 0 and 1 are refilled every
//    script tick.
//  * Tracking: a target you look at in focus is kept for a time that drains faster the faster it
//    moves. The drain rates are plain floats in a static tunables object (image+0x78B1EA0): held at
//    zero while the toggle is on, put back when it goes off and at unload.
// Script thread only, except Ready().
#include "../features.hpp"
#include "../shared.hpp"
#include "../../game/ent.hpp"
#include <atomic>
#include <cmath>
#include <iterator>

using namespace cpv;

namespace {
constexpr uint64_t kAbilityAdd = 0x8C63A2329E25363C;    // (Handle ped, int slot, float fraction, bool, bool)
constexpr const char* kPAbilityAdd =
    "56 57 53 48 83 EC 50 C5 F8 29 74 24 40 83 79 10 00 48 89 CE 78 ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8B 06 C5 FA 10 70 18 8B 78 28 8B 58 20 8B 70 10 48 8B 08 48 8B 40 08";
constexpr uint64_t kAbilityGet = 0xCB46515410D66217;    // (Handle ped, int slot) -> float
constexpr const char* kPAbilityGet =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8B 06 8B 78 10 48 8B 08 48 8B 40 08";
constexpr uint64_t kAbilitySegment = 0xFBAEC2554BC03245;  // (Handle ped, int slot, int segment 0..2)
constexpr const char* kPAbilitySegment =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8B 06 8B 70 18 8B 78 10 48 8B 08 48 8B 40 08";

constexpr uint32_t kRvaRate = 0x2805EC0;       // float(target): drain rate by the target's speed
constexpr const char* kPRate =
    "48 83 EC 28 48 85 C9 74 3C 8B 89 9C 00 00 00 E8 ?? ?? ?? ?? C5 FA 10 0D ?? ?? ?? ?? C5 F8 2E C8 "
    "76 2D C5 FA 10 15 ?? ?? ?? ?? C5 FA 10 1D";
constexpr uint32_t kRvaTunables = 0x78B1EA0, kRvaTunablesVt = 0x62F94A0;

// Each drain rate with one game instruction (vmovss xmm, [rip+disp32]) that reads it.
struct Rate { uint32_t off, load; };
constexpr Rate kRates[] = {
    {0x148, 0x2805EEA}, {0x14C, 0x2805EE2}, {0x150, 0x2805F29}, {0x154, 0x2805F4C},   // still, walk, run, sprint
    {0x180, 0x2805BB2}, {0x184, 0x2805BA6}, {0x188, 0x2805C2D},                       // target in a vehicle
};
constexpr int kRateCount = (int)std::size(kRates);

std::atomic<int> g_state{0};   // 0 not checked yet, 1 usable, 2 off
bool g_meter = false, g_track = false;
bool g_held = false, g_waitLogged = false, g_dropLogged = false;
float g_orig[kRateCount] = {};
uint64_t g_tTrack = 0;

void Prove() {
  if (g_state || !game::Ready()) return;
  g_meter = native::Proven(kAbilityAdd, kPAbilityAdd) && native::Proven(kAbilityGet, kPAbilityGet) &&
            native::Proven(kAbilitySegment, kPAbilitySegment);
  g_track = ent::Fn("focus.rate", kRvaRate, kPRate) != 0;
  for (const Rate& r : kRates) {
    const uintptr_t at = game::Rva(r.load);
    g_track = g_track && mem::Match(at, "C5 FA 10") && mem::RelTarget(at, 4, 8) == game::Rva(kRvaTunables + r.off);
  }
  Log("focus: meter %s, target tracking %s", g_meter ? "ready" : "OFF (natives changed)",
      g_track ? "ready" : "OFF (code changed)");
  g_state = g_meter || g_track ? 1 : 2;
}

// Reads the seven rates. False unless the object is live and every value is sane.
bool ReadRates(float (&v)[kRateCount]) {
  const uintptr_t t = game::Rva(kRvaTunables);
  if (mem::GetOr<uintptr_t>(t, 0) != game::Rva(kRvaTunablesVt)) return false;
  for (int i = 0; i < kRateCount; ++i)
    if (!mem::Read(t + kRates[i].off, &v[i], 4) || !std::isfinite(v[i]) || v[i] < 0.f || v[i] > 1000.f) return false;
  return true;
}

void HoldTracking() {
  float v[kRateCount];
  if (!ReadRates(v)) {
    if (!g_waitLogged) { g_waitLogged = true; Log("focus: tracking values not loaded or not recognised - left alone for now"); }
    return;
  }
  // First time, or the game loaded its own values again: remember what is there, then zero it.
  bool any = false;
  for (int i = 0; i < kRateCount; ++i) {
    if (v[i] == 0.f) continue;
    any = true;
    g_orig[i] = v[i];
    if (!mem::Put<float>(game::Rva(kRvaTunables + kRates[i].off), 0.f)) Log("focus: could not write tracking value %d", i);
  }
  if (any && !g_held)
    Log("focus: tracking drain held at 0 (was still %.3f walk %.3f run %.3f sprint %.3f, vehicle %.3f %.3f %.3f)",
        v[0], v[1], v[2], v[3], v[4], v[5], v[6]);
  g_held = g_held || any;
}

void ReleaseTracking() {
  if (!g_held) return;
  g_held = false;
  float v[kRateCount];
  if (ReadRates(v))
    for (int i = 0; i < kRateCount; ++i)
      if (v[i] == 0.f && g_orig[i] != 0.f) mem::Put<float>(game::Rva(kRvaTunables + kRates[i].off), g_orig[i]);
  for (float& f : g_orig) f = 0.f;
  g_tTrack = 0;
  Log("focus: tracking drain restored");
}
}  // namespace

bool focus::Ready() { return g_state.load() == 1; }

void focus::Hold(bool on, Handle ped) {
  Prove();
  if (!on || g_state != 1) { ReleaseTracking(); return; }
  if (g_meter) {
    for (int slot = 0; slot < 2; ++slot) native::Call(kAbilityAdd, ped, slot, 1.0f, true, false);
    const float left = native::Call<float>(kAbilityGet, ped, 0);
    if (left < 0.95f) {
      if (!g_dropLogged) { g_dropLogged = true; Log("focus: meter reads %.3f after a refill - refilling its segments (logged once)", left); }
      for (int seg = 0; seg < 3; ++seg) native::Call(kAbilitySegment, ped, 0, seg);
    }
  }
  const uint64_t now = NowMs();
  if (g_track && now - g_tTrack >= 500) { g_tTrack = now; HoldTracking(); }
}

void focus::Release() { ReleaseTracking(); }
