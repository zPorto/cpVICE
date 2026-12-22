// cpVICE - Vehicle tab, Driving aids: Unlimited fuel.
// The vehicle's fuel lives in its component 0x12: float level at +0xA4, float tank capacity at
// +0xA8. The game's own getter (RVA 0x49A7360, level / capacity) and setter (inside RVA 0x4AA0F10,
// level = fraction * capacity, the handler of native 0xF8608BD96BB7A1E7) read and write exactly
// these two fields; both are byte-proven before anything is touched, together with the vehicle
// component-0x12 lookup (RVA 0x50572A0). While the toggle is on, the tank of the vehicle you sit
// in is topped back up to capacity every script frame, so it never runs dry and the engine never
// cuts out from an empty tank. Nothing is changed when the toggle goes off (the tank simply
// drains normally again). Full notes in docs/features/vehicle.md.
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <cmath>

using namespace cpv;

namespace {
// ---- proofs (1.0.2.1) -----------------------------------------------------------------------------
constexpr uint32_t kRvaFuelGet = 0x49A7360;    // float(u32 vehId): [c12+0xA4] / [c12+0xA8]
constexpr const char* kProofFuelGet =
    "48 83 EC 28 E8 ?? ?? ?? ?? 48 85 C0 74 20 C5 FA 10 88 A8 00 00 00 C5 F8 57 C0 C5 F8 2E C8 "
    "76 12 C5 FA 10 80 A4 00 00 00 C5 FA 5E C1";
constexpr uint32_t kRvaFuelSet = 0x4AA0F43;    // tail of the setter: [c12+0xA4] = frac * [c12+0xA8]
constexpr const char* kProofFuelSet =
    "8B 88 9C 00 00 00 E8 ?? ?? ?? ?? 48 85 C0 74 10 C5 CA 59 80 A8 00 00 00 C5 FA 11 80 A4 00 00 00";
constexpr uint32_t kRvaComp12 = 0x50572A0;     // vehicle (kind 2) component 0x12 lookup
constexpr const char* kProofComp12 =
    "89 C8 25 00 00 3E 00 3D 00 00 04 00 75 3A 81 E1 FF FF 01 00 0F AF 0D ?? ?? ?? ?? "
    "48 8B 05 ?? ?? ?? ?? 83 C1 12";

constexpr int kCompFuel = 0x12, kCompSeat = 0x47;
constexpr uint32_t kOffLevel = 0xA4, kOffCapacity = 0xA8;

CPV_STRINGS(kStrings) = {
    {"vfuel.sec", "Fuel", "Combustível", "Combustible"},
    {"veh.fuel", "Unlimited fuel", "Combustível infinito", "Combustible infinito"},
    {"veh.fuel.d", "The tank of the vehicle you're in stays full, so it never runs dry or stalls. Experimental.",
     "O tanque do veículo em que você está fica sempre cheio, sem secar nem morrer o motor. Experimental.",
     "El depósito del vehículo en el que vas se mantiene lleno, sin vaciarse ni calarse. Experimental."},
};

bool g_on = false;

struct State {
  bool proved = false, ok = false;
  uintptr_t veh = 0;           // vehicle last logged
  int fails = 0;
  bool loggedNoTank = false, loggedRange = false, loggedFill = false;
} S;

void Prove() {
  if (S.proved || !game::Ready()) return;
  S.proved = true;
  const bool get = ent::Fn("vfuel.get", kRvaFuelGet, kProofFuelGet) != 0;
  const bool set = ent::Fn("vfuel.set", kRvaFuelSet, kProofFuelSet) != 0;
  const bool comp = ent::Fn("vfuel.comp", kRvaComp12, kProofComp12) != 0;
  S.ok = get && set && comp;
  Log("vehfuel: route %s (getter %s, setter %s, component %s)", S.ok ? "ready" : "OFF",
      get ? "ok" : "MISMATCH", set ? "ok" : "MISMATCH", comp ? "ok" : "MISMATCH");
}

// Engine pointer of the vehicle the local player sits in (0 on foot). Same route as vehicle_mods.
uintptr_t VehEnt() {
  const uintptr_t lp = ent::LocalPlayer();
  if (!lp) return 0;
  const uintptr_t seat = ent::Component(lp, kCompSeat);
  if (!seat || !(ent::Rd<uint32_t>(seat + 0x10) & 0x20)) return 0;
  const uintptr_t v = ent::RdPtr(seat + 0x898);
  if (!v || (ent::Id(v) & 0x3E0000) != 0x40000) return 0;
  return v;
}

bool Finite(float f) { return std::isfinite(f); }

void Tick() {
  Prove();
  if (!g_on || !S.ok) return;
  const uintptr_t v = VehEnt();
  if (v != S.veh) { S.veh = v; S.loggedNoTank = S.loggedRange = S.loggedFill = false; }
  if (!v) return;
  const uintptr_t c = ent::Component(v, kCompFuel);
  if (!c) {
    if (!S.loggedNoTank) { Log("vehfuel: vehicle %p has no fuel component", (void*)v); S.loggedNoTank = true; }
    return;
  }
  float level = NAN, cap = NAN;
  if (!mem::Read(c + kOffLevel, &level, 4) || !mem::Read(c + kOffCapacity, &cap, 4)) {
    if (++S.fails >= 64) {
      S.ok = false;
      Log("vehfuel: 64 failed reads in a row - unlimited fuel switched off for this session");
    }
    return;
  }
  S.fails = 0;
  // Same sanity limits as the reference: a real tank, and a level inside it.
  if (!Finite(level) || !Finite(cap) || cap <= 0.5f || cap >= 100000.f) {
    if (!S.loggedNoTank) { Log("vehfuel: no fuel tank on this vehicle (capacity %.2f)", cap); S.loggedNoTank = true; }
    return;
  }
  if (level < 0.f || level > cap * 1.01f) {
    if (!S.loggedRange) { Log("vehfuel: level %.2f outside tank %.2f - left alone", level, cap); S.loggedRange = true; }
    return;
  }
  if (level < cap - 0.01f) {
    if (mem::Put<float>(c + kOffLevel, cap) && !S.loggedFill) {
      Log("vehfuel: holding tank full (%.2f -> %.2f)", level, cap);
      S.loggedFill = true;
    }
  }
}
}  // namespace

CPV_GROUP(VehicleFuel, 36) {
  i18n::Add(kStrings);
  auto ready = [] { return game::Ready() && S.proved && S.ok; };
  auto& drive = ui::Tab("vehicle").Sub("veh.x.drive");
  drive.Separator("vfuel.sec");
  drive.Toggle("veh.fuel", &g_on).When(ready, "common.unavailable");
  script::Every("veh.fuel", &Tick);
}
