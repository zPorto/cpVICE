// cpVICE - Vehicle tab, Driving aids: Unlimited fuel.
// A vehicle's petrol tanks are an array in its component 0x12: count +0xC4, pointer +0xC8, one record of
// 0x14 bytes per tank with float capacity +0 and float level +4 (capacity comes from the vehicle's
// fPetrolTankVolume; the engine update at RVA 0x49AC0 burns the level every frame). While the toggle is
// on, every tank of the vehicle you sit in is put back to its capacity every script tick. Nothing to undo:
// switched off, the tank simply drains again. Memory layout proofs and notes in docs/features/vehicle.md.
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <cmath>

using namespace cpv;

namespace {
// ---- proofs (1.0.2.1) -----------------------------------------------------------------------------
constexpr uint32_t kRvaFraction = 0x4E68600;   // float(u32 count, tank*): sum of levels / sum of capacities
constexpr const char* kProofFraction =
    "85 C9 74 3A 89 C8 C5 F8 57 C0 31 C9 C5 F0 57 C9 48 C1 E0 02 48 8D 04 80 C5 FA 58 44 0A 04 "
    "C5 F2 58 0C 0A 48 83 C1 14 48 39 C8 75 EC C5 FA 5E C1";
constexpr uint32_t kRvaSetLevel = 0x4A980;     // void(tank*, float): [tank+4] = level clamped to 0..[tank]
constexpr const char* kProofSetLevel =
    "C5 FA 10 01 C5 E8 57 D2 C5 FA 5D C1 C5 F2 C2 CA 01 C5 F0 55 C0 C5 F8 2E 41 04 0F 97 41 11 "
    "C5 FA 11 41 04 C3";
constexpr uint32_t kRvaTanks = 0x4AA1354;      // inside the petrol native: tanks = component 0x12 +0xC4 / +0xC8
constexpr const char* kProofTanks =
    "8B B0 9C 00 00 00 89 F1 E8 ?? ?? ?? ?? 84 C0 74 28 89 F1 E8 ?? ?? ?? ?? C5 F8 28 D6 "
    "C5 F8 28 74 24 30 8B 88 C4 00 00 00 48 8B 90 C8 00 00 00";
constexpr uint32_t kTanksLookup = 0x13;        // its call to the component lookup
constexpr uint32_t kRvaComp12 = 0x50572A0;     // vehicle (kind 2) component 0x12 lookup
constexpr const char* kProofComp12 =
    "89 C8 25 00 00 3E 00 3D 00 00 04 00 75 3A 81 E1 FF FF 01 00 0F AF 0D ?? ?? ?? ?? "
    "48 8B 05 ?? ?? ?? ?? 83 C1 12";

constexpr int kCompFuel = 0x12, kCompSeat = 0x47;
constexpr uint32_t kOffCount = 0xC4, kOffTanks = 0xC8;
constexpr uint32_t kTankSize = 0x14, kTankLevel = 4, kMaxTanks = 8;

CPV_STRINGS(kStrings) = {
    {"vfuel.sec", "Fuel", "Combustível", "Combustible"},
    {"veh.fuel", "Unlimited fuel", "Combustível infinito", "Combustible infinito"},
    {"veh.fuel.d", "The fuel tank of the vehicle you're in stays full, so it never runs dry or stalls. Experimental.",
     "O tanque de combustível do veículo em que você está fica sempre cheio, sem secar nem morrer o motor. Experimental.",
     "El depósito de combustible del vehículo en el que vas se mantiene lleno, sin vaciarse ni calarse. Experimental."},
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
  const bool frac = ent::Fn("vfuel.fraction", kRvaFraction, kProofFraction) != 0;
  const bool set = ent::Fn("vfuel.set", kRvaSetLevel, kProofSetLevel) != 0;
  const bool comp = ent::Fn("vfuel.comp", kRvaComp12, kProofComp12) != 0;
  const uintptr_t at = ent::Fn("vfuel.tanks", kRvaTanks, kProofTanks);
  const bool tanks = at && mem::CallTarget(at + kTanksLookup) == game::Rva(kRvaComp12);
  S.ok = frac && set && comp && tanks;
  Log("vehfuel: petrol route %s (record %s, level %s, component %s, tank list %s)", S.ok ? "ready" : "OFF",
      frac ? "ok" : "MISMATCH", set ? "ok" : "MISMATCH", comp ? "ok" : "MISMATCH", tanks ? "ok" : "MISMATCH");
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

void Failed() {
  if (++S.fails < 64) return;
  S.ok = false;
  Log("vehfuel: 64 failed reads in a row - unlimited fuel switched off for this session");
}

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
  uint32_t count = 0;
  uintptr_t tanks = 0;
  if (!mem::Read(c + kOffCount, &count, 4) || !mem::Read(c + kOffTanks, &tanks, 8)) { Failed(); return; }
  if (!count || count > kMaxTanks || !ent::Ok(tanks)) {
    if (!S.loggedNoTank) { Log("vehfuel: no petrol tank on this vehicle (count %u)", count); S.loggedNoTank = true; }
    return;
  }
  for (uint32_t i = 0; i < count; ++i) {
    const uintptr_t t = tanks + i * kTankSize;
    float cap = NAN, level = NAN;
    if (!mem::Read(t, &cap, 4) || !mem::Read(t + kTankLevel, &level, 4)) { Failed(); return; }
    S.fails = 0;
    // Only a real tank with a level inside it is touched.
    if (!std::isfinite(cap) || !std::isfinite(level) || cap <= 0.f || cap >= 100000.f || level < 0.f || level > cap * 1.01f) {
      if (!S.loggedRange) { Log("vehfuel: tank %u level %.2f capacity %.2f not plausible - left alone", i, level, cap); S.loggedRange = true; }
      continue;
    }
    if (level < cap && mem::Put<float>(t + kTankLevel, cap) && !S.loggedFill) {
      Log("vehfuel: tank %u of %u held full (%.3f -> %.3f)", i + 1, count, level, cap);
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
