// cpVICE - Vehicle tab, Driving aids: Infinite nitro and Fit nitro kit. EXPERIMENTAL.
// The nitro tank is in the vehicle's component 0x12: infinite flag byte +0xA0, float level +0xA4,
// float capacity +0xA8 (0 = no kit fitted). The game has natives for the kit, the level, the flag and
// "has a tank"; only those write here, memory is just read. Notes in docs/features/vehicle.md.
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <atomic>
#include <cmath>

using namespace cpv;

namespace {
constexpr uint64_t kFitPart = 0xF8D9720AB9633C40;       // (Handle veh, int part)
constexpr const char* kPFitPart =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 48 8D 4C 24 20 C5 F8 10 00 8B 50 10 C5 F8 29";
constexpr uint64_t kSetLevel = 0xF8608BD96BB7A1E7;      // (Handle veh, float fraction)
constexpr const char* kPSetLevel =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 48 8D 4C 24 20 C5 FA 10 48 10 C5 F8 10 00 C5";
constexpr uint64_t kSetInfinite = 0xB45E11C68DBF9030;   // (Handle veh, bool)
constexpr const char* kPSetInfinite =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 48 8D 4C 24 20 C5 F8 10 00 83 78 10 00 0F 95 C2 C5 F8 29";
constexpr uint64_t kHasTank = 0xCAC43A3DF62352DD;       // (Handle veh) -> bool, capacity > 0
constexpr const char* kPHasTank =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 48 8D 4C 24 20 C5 F8 10 00 C5 F8 29 01 E8";
constexpr int kNitroKit = 0x587B20F4;

constexpr int kComp = 0x12, kCompSeat = 0x47;
constexpr uint32_t kOffInfinite = 0xA0, kOffLevel = 0xA4, kOffCapacity = 0xA8;

CPV_STRINGS(kStrings) = {
    {"vnitro.sec", "Nitro", "Nitro", "Nitro"},
    {"veh.nitro", "Infinite nitro", "Nitro infinito", "Nitro infinito"},
    {"veh.nitro.d", "The nitro of the vehicle you're in never runs out. Use it with the game's own nitro button. The vehicle needs a nitro kit: if it has none, use Fit nitro kit below. Experimental.",
     "O nitro do veículo em que você está nunca acaba. Use com o botão de nitro do próprio jogo. O veículo precisa de um kit de nitro: se não tiver, use Instalar kit de nitro abaixo. Experimental.",
     "El nitro del vehículo en el que vas nunca se acaba. Úsalo con el botón de nitro del propio juego. El vehículo necesita un kit de nitro: si no tiene, usa Instalar kit de nitro abajo. Experimental."},
    {"veh.nitro.fit", "Fit nitro kit", "Instalar kit de nitro", "Instalar kit de nitro"},
    {"veh.nitro.fit.d", "Fits the game's nitro kit to the vehicle you're in and fills it. Not every vehicle can take one. On a vehicle you own it may be saved with your game. Experimental.",
     "Instala o kit de nitro do jogo no veículo em que você está e o enche. Nem todo veículo aceita. Em um veículo seu, pode ficar salvo no jogo. Experimental.",
     "Instala el kit de nitro del juego en el vehículo en el que vas y lo llena. No todos los vehículos lo admiten. En un vehículo tuyo puede guardarse con la partida. Experimental."},
    {"vnitro.msg.noveh", "Get in a vehicle first.", "Entre em um veículo primeiro.", "Sube primero a un vehículo."},
    {"vnitro.msg.nokit", "This vehicle has no nitro. Use Fit nitro kit.", "Este veículo não tem nitro. Use Instalar kit de nitro.", "Este vehículo no tiene nitro. Usa Instalar kit de nitro."},
    {"vnitro.msg.has", "This vehicle already has nitro - filled it up.", "Este veículo já tem nitro - tanque cheio.", "Este vehículo ya tiene nitro - depósito lleno."},
    {"vnitro.msg.done", "Nitro kit fitted and filled.", "Kit de nitro instalado e cheio.", "Kit de nitro instalado y lleno."},
    {"vnitro.msg.cant", "This vehicle can't take a nitro kit.", "Este veículo não aceita kit de nitro.", "Este vehículo no admite kit de nitro."},
};

bool g_on = false;
std::atomic<int> g_state{0};      // 0 not checked yet, 1 usable, 2 off
Handle g_veh;                     // vehicle being handled
bool g_flagOurs = false;          // we switched its infinite flag on
bool g_loggedVeh = false, g_loggedFill = false;
Handle g_fitVeh;                  // kit just requested on this vehicle
uint64_t g_fitUntil = 0;

void Prove() {
  if (g_state || !game::Ready()) return;
  const bool fit = native::Proven(kFitPart, kPFitPart) != 0, level = native::Proven(kSetLevel, kPSetLevel) != 0;
  const bool inf = native::Proven(kSetInfinite, kPSetInfinite) != 0, has = native::Proven(kHasTank, kPHasTank) != 0;
  g_state = fit && level && inf && has ? 1 : 2;
  Log("nitro: route %s (kit %d, level %d, infinite %d, tank %d)", g_state == 1 ? "ready" : "OFF", fit, level, inf, has);
}

struct Tank { bool ok = false; uint8_t infinite = 0; float level = 0, capacity = 0; };

// The nitro fields of the vehicle the player sits in.
Tank ReadTank() {
  Tank t;
  const uintptr_t lp = ent::LocalPlayer();
  const uintptr_t seat = lp ? ent::Component(lp, kCompSeat) : 0;
  if (!seat || !(ent::Rd<uint32_t>(seat + 0x10) & 0x20)) return t;
  const uintptr_t v = ent::RdPtr(seat + 0x898);
  if (!v || (ent::Id(v) & 0x3E0000) != 0x40000) return t;
  const uintptr_t c = ent::Component(v, kComp);
  t.ok = c && mem::Read(c + kOffInfinite, &t.infinite, 1) && mem::Read(c + kOffLevel, &t.level, 4) &&
         mem::Read(c + kOffCapacity, &t.capacity, 4) && std::isfinite(t.level) && std::isfinite(t.capacity);
  return t;
}

bool HasTank(Handle v) { return native::Call<bool>(kHasTank, v); }

// Gives the infinite flag back on the vehicle we set it on.
void Release() {
  if (g_flagOurs && world::Exists(g_veh)) {
    native::Call(kSetInfinite, g_veh, false);
    Log("nitro: infinite flag cleared");
  }
  g_flagOurs = false;
}

void FitTick(Handle cur) {
  if (!g_fitUntil) return;
  if (cur != g_fitVeh) { g_fitUntil = 0; return; }
  if (HasTank(cur)) {
    g_fitUntil = 0;
    native::Call(kSetLevel, cur, 1.0f);
    const Tank t = ReadTank();
    Log("nitro: kit fitted (level %.2f, capacity %.2f)", t.level, t.capacity);
    ui::NotifyKey("vnitro.msg.done");
  } else if (NowMs() > g_fitUntil) {
    g_fitUntil = 0;
    Log("nitro: the kit did not take on this vehicle (model %08X)", world::Model(cur));
    ui::NotifyKey("vnitro.msg.cant");
  }
}

void Tick() {
  Prove();
  if (g_state != 1) return;
  const world::Snapshot s = world::Snap();
  const Handle v = s.valid && s.inVehicle ? s.veh : Handle{};
  if (v != g_veh) {
    Release();
    g_veh = v;
    g_loggedVeh = g_loggedFill = false;
  }
  FitTick(v);
  if (!g_on || !v) { Release(); return; }
  const Tank t = ReadTank();
  if (!t.ok) return;
  if (!g_loggedVeh) {
    g_loggedVeh = true;
    Log("nitro: vehicle %08X level %.2f capacity %.2f infinite %d", world::Model(v), t.level, t.capacity, t.infinite);
  }
  if (t.capacity <= 0.f) return;
  if (!t.infinite) { native::Call(kSetInfinite, v, true); g_flagOurs = true; }
  if (t.level < t.capacity * 0.999f) {
    native::Call(kSetLevel, v, 1.0f);
    if (!g_loggedFill) { g_loggedFill = true; Log("nitro: refilled %.2f -> %.2f (logged once per vehicle)", t.level, t.capacity); }
  }
}

void Fit() {
  script::Run([] {
    if (g_state != 1) { ui::NotifyKey("common.unavailable"); return; }
    const world::Snapshot s = world::Snap();
    if (!s.valid || !s.inVehicle) { ui::NotifyKey("vnitro.msg.noveh"); return; }
    if (HasTank(s.veh)) {
      native::Call(kSetLevel, s.veh, 1.0f);
      ui::NotifyKey("vnitro.msg.has");
      return;
    }
    native::Call(kFitPart, s.veh, kNitroKit);
    g_fitVeh = s.veh;
    g_fitUntil = NowMs() + 2000;
  });
}
}  // namespace

CPV_GROUP(VehicleNitro, 37) {
  i18n::Add(kStrings);
  auto ready = [] { return g_state.load() == 1; };
  auto& drive = ui::Tab("vehicle").Sub("veh.x.drive");
  drive.Separator("vnitro.sec");
  drive.Toggle("veh.nitro", &g_on, [](bool on) {
    if (!on) return;
    script::Run([] {
      const world::Snapshot s = world::Snap();
      if (g_state == 1 && s.valid && s.inVehicle && !HasTank(s.veh)) ui::NotifyKey("vnitro.msg.nokit");
    });
  }).When(ready, "common.unavailable");
  drive.Action("veh.nitro.fit", &Fit).When(ready, "common.unavailable");
  script::Every("veh.nitro", &Tick);
  features::OnShutdown([] { script::RunSync(&Release, 800); });
}
