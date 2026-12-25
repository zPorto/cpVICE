// cpVICE - Vehicle tab, extra tools (repair & care, driving aids).
// Every native below: layout read from the game's handler, argument values from known call
// sites (docs/features/vehicle.md). Menu callbacks run on the render
// thread, so everything that touches the game goes through script::Run / script::Every.
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <algorithm>
#include <cmath>

using namespace cpv;

namespace {
namespace N {
constexpr uint64_t SET_VEHICLE_FIXED = 0x562E51A9867EED7D;          // (Handle)
constexpr uint64_t SET_VEHICLE_ENGINE_HEALTH = 0x27AF2B2CB362AC7B;  // (Handle, float 0..1)
constexpr uint64_t SET_VEHICLE_BODY_HEALTH = 0x0D73985FAA33551B;    // (Handle, float 0..1)
constexpr uint64_t SET_VEHICLE_DIRT_LEVEL = 0xAB0EAE71BC5183FC;     // (Handle, float 0..1)
constexpr uint64_t WASH_VEHICLE = 0x64F3F1110638A77E;              // (Handle) empties every dirt layer (dust, dirt, mud)
constexpr uint64_t SET_ENTITY_ROTATION = 0x0121BBE16337CEB2;        // (Handle, Vec3 deg, int order, bool)
constexpr uint64_t SET_ENTITY_ANGULAR_VELOCITY = 0x6C024422F1CAC1EA; // (Handle, Vec3)
constexpr uint64_t SET_BOAT_SINKS_WHEN_WRECKED = 0x5FEE15E29D592CE8; // (Handle, bool) boats only
constexpr uint64_t SET_DOORS_LOCKED = 0xF8A2AA2669087595;           // (Handle, int) 1 = unlocked
constexpr uint64_t SET_NEEDS_HOTWIRE_A = 0xE0EF4FFB6A7C23C7;        // (Handle, bool)
constexpr uint64_t SET_NEEDS_HOTWIRE_B = 0xEF7185CF3B34C7C6;        // (Handle, bool)
constexpr uint64_t GET_NUMBER_OF_DOORS = 0x187C68171888220C;        // (Handle) -> int
constexpr uint64_t SET_DOOR_OPEN = 0x5B98DBEDAAF31C6D;              // (Handle, int door, bool loose, bool instantly)
constexpr uint64_t SET_DOOR_SHUT = 0xE02F15F695C3DB46;              // (Handle, int door, bool instantly)
constexpr uint64_t SET_DOORS_STATE = 0x962F0852091C2C77;            // (Handle, bool, bool, int) - see vehicle.md
constexpr uint64_t SET_DOORS_SHUT_PREP = 0xA4EE0DA55B00329B;        // (Handle, bool) - sent before shutting
constexpr uint64_t ROLL_DOWN_WINDOWS = 0x96BAA334B9DDFC73;          // (Handle)
constexpr uint64_t ROLL_UP_WINDOW = 0xDA11EA31D6B94BA3;             // (Handle, int window)
constexpr uint64_t SET_ENGINE_ON = 0x3465D18749B305EB;              // (Handle, bool on, bool instantly, bool noAutoStart)
constexpr uint64_t SET_KEEP_ENGINE_ON = 0x17C5DC7CEAB64580;         // (Handle, bool)
constexpr uint64_t SET_LIGHTS = 0x6AD351829D60F5F1;                 // (Handle, int) 0 normal, 1 off, 2 on
constexpr uint64_t SET_FULLBEAM = 0x9408EC238C9C66B2;               // (Handle, bool)
constexpr uint64_t SET_INTERIOR_LIGHT = 0x0A0EB658A09199B2;         // (Handle, bool)
constexpr uint64_t SET_SIREN = 0x1B9107B9A2DDFF65;                  // (Handle, bool)
constexpr uint64_t SET_MUTED_SIRENS = 0xA8F21F3C1960BF50;           // (Handle, bool)
constexpr uint64_t SET_INDICATOR = 0x1561A233A564614A;              // (Handle, int 1 left / 0 right, bool)
constexpr uint64_t POWER_INCREASE = 0xAD41E5E73182066B;             // (Handle, float extra power, 0 = stock)
}  // namespace N

constexpr int kDoorHood = 4, kDoorTrunk = 5;

CPV_STRINGS(kStrings) = {
    // pages
    {"veh.x.care", "Repair & care", "Reparo e cuidados", "Reparación y cuidado"},
    {"veh.x.care.d", "Repair, clean and flip the vehicle you're in.", "Conserte, limpe e desvire o veículo em que você está.", "Repara, limpia y endereza el vehículo en el que vas."},
    {"veh.x.parts", "Doors, lights & sirens", "Portas, luzes e sirenes", "Puertas, luces y sirenas"},
    {"veh.x.parts.d", "Open doors, roll windows, switch the engine, lights and siren.", "Abra portas, mexa nos vidros, motor, luzes e sirene.", "Abre puertas, sube o baja ventanillas, motor, luces y sirena."},
    {"veh.x.drive", "Driving aids", "Ajudas de direção", "Ayudas a la conducción"},
    {"veh.x.drive.d", "More power, a speed limiter, bulletproof tyres, tyre repair, infinite nitro and unlimited fuel.", "Mais potência, limitador de velocidade, pneus à prova de balas, conserto de pneus, nitro infinito e combustível infinito.", "Más potencia, limitador de velocidad, neumáticos antibalas, arreglo de neumáticos, nitro infinito y combustible infinito."},
    // repair & care
    {"veh.x.sec.repair", "Repair", "Reparo", "Reparación"},
    {"veh.repair", "Repair vehicle", "Consertar veículo", "Reparar vehículo"},
    {"veh.repair.d", "Fixes the engine, bodywork and burst tyres of the vehicle you're in. Dirt stays: use Wash vehicle for that.", "Conserta motor, lataria e pneus furados do veículo em que você está. A sujeira fica: para isso use Lavar veículo.", "Arregla el motor, la carrocería y los neumáticos reventados del vehículo en el que vas. La suciedad se queda: para eso usa Lavar vehículo."},
    {"veh.autorepair", "Auto-repair", "Reparo automático", "Reparación automática"},
    {"veh.autorepair.d", "Repairs the vehicle you're in every 10 seconds. Does not wash it.", "Conserta o veículo em que você está a cada 10 segundos. Não lava.", "Repara el vehículo en el que vas cada 10 segundos. No lo lava."},
    {"veh.flip", "Flip upright", "Desvirar", "Enderezar"},
    {"veh.flip.d", "Puts the vehicle back on its wheels, facing the way you last drove.", "Coloca o veículo de volta sobre as rodas, virado para onde você dirigia.", "Vuelve a poner el vehículo sobre sus ruedas, mirando hacia donde conducías."},
    {"veh.boatnosink", "Boat never sinks", "Barco não afunda", "El barco no se hunde"},
    {"veh.boatnosink.d", "Boats you drive stay afloat even when wrecked. Other vehicles are not affected.", "Barcos que você pilota ficam boiando mesmo destruídos. Outros veículos não mudam.", "Los barcos que llevas siguen a flote aunque estén destrozados. Otros vehículos no cambian."},
    {"veh.x.sec.clean", "Cleaning", "Limpeza", "Limpieza"},
    {"veh.clean", "Wash vehicle", "Lavar veículo", "Lavar vehículo"},
    {"veh.clean.d", "Removes the dirt from the vehicle you're in.", "Tira a sujeira do veículo em que você está.", "Quita la suciedad del vehículo en el que vas."},
    {"veh.keepclean", "Keep vehicle clean", "Manter veículo limpo", "Mantener vehículo limpio"},
    {"veh.keepclean.d", "Dirt never builds up on the vehicle you're in.", "A sujeira nunca se acumula no veículo em que você está.", "La suciedad nunca se acumula en el vehículo en el que vas."},
    {"veh.unlock", "Unlock last vehicle", "Destrancar último veículo", "Desbloquear último vehículo"},
    {"veh.unlock.d", "Unlocks the doors of the last vehicle you used and lets it start without hotwiring.", "Destranca as portas do último veículo usado e deixa ligar sem ligação direta.", "Abre las puertas del último vehículo que usaste y deja arrancarlo sin puentearlo."},
    // doors, lights & sirens
    {"veh.x.sec.doors", "Doors & windows", "Portas e vidros", "Puertas y ventanillas"},
    {"veh.doors.openall", "Open all doors", "Abrir todas as portas", "Abrir todas las puertas"},
    {"veh.doors.openall.d", "Opens every door, the hood and the trunk.", "Abre todas as portas, o capô e o porta-malas.", "Abre todas las puertas, el capó y el maletero."},
    {"veh.doors.shutall", "Close all doors", "Fechar todas as portas", "Cerrar todas las puertas"},
    {"veh.doors.shutall.d", "Closes every door, the hood and the trunk.", "Fecha todas as portas, o capô e o porta-malas.", "Cierra todas las puertas, el capó y el maletero."},
    {"veh.doors.carmeet", "Open hood & trunk", "Abrir capô e porta-malas", "Abrir capó y maletero"},
    {"veh.doors.carmeet.d", "Opens only the hood and the trunk, to show the car off.", "Abre só o capô e o porta-malas, para exibir o carro.", "Abre solo el capó y el maletero, para lucir el coche."},
    {"veh.windows.down", "Roll windows down", "Abaixar vidros", "Bajar ventanillas"},
    {"veh.windows.down.d", "Rolls down all windows.", "Abaixa todos os vidros.", "Baja todas las ventanillas."},
    {"veh.windows.up", "Roll windows up", "Subir vidros", "Subir ventanillas"},
    {"veh.windows.up.d", "Rolls up all side windows.", "Sobe todos os vidros laterais.", "Sube todas las ventanillas laterales."},
    {"veh.x.sec.engine", "Engine & lights", "Motor e luzes", "Motor y luces"},
    {"veh.engineoff", "Engine off", "Motor desligado", "Motor apagado"},
    {"veh.engineoff.d", "Keeps the engine of the vehicle you're in switched off. Turn it off to start again.", "Mantém o motor do veículo desligado. Desative para ligar de novo.", "Mantiene apagado el motor del vehículo. Desactívalo para arrancar de nuevo."},
    {"veh.keepengine", "Keep engine running", "Manter motor ligado", "Mantener motor encendido"},
    {"veh.keepengine.d", "The engine keeps running after you get out.", "O motor continua ligado depois que você sai.", "El motor sigue en marcha cuando te bajas."},
    {"veh.lights.mode", "Headlights", "Faróis", "Faros"},
    {"veh.lights.mode.d", "Normal, always off, or always on with high beams.", "Normal, sempre apagados ou sempre acesos com farol alto.", "Normal, siempre apagados o siempre encendidos con largas."},
    {"veh.lights.o.0", "Normal", "Normal", "Normal"},
    {"veh.lights.o.1", "Off", "Apagados", "Apagados"},
    {"veh.lights.o.2", "High beam", "Farol alto", "Luces largas"},
    {"veh.domelight", "Interior light", "Luz interna", "Luz interior"},
    {"veh.domelight.d", "Keeps the cabin light on.", "Mantém a luz da cabine acesa.", "Mantiene encendida la luz de la cabina."},
    {"veh.x.sec.siren", "Siren & signals", "Sirene e setas", "Sirena e intermitentes"},
    {"veh.siren", "Emergency siren", "Sirene", "Sirena"},
    {"veh.siren.d", "Turns on the siren and lights of an emergency vehicle you're in.", "Liga a sirene e as luzes do veículo de emergência em que você está.", "Enciende la sirena y las luces del vehículo de emergencia en el que vas."},
    {"veh.siren.silent", "Silent siren", "Sirene silenciosa", "Sirena silenciosa"},
    {"veh.siren.silent.d", "Mutes the siren sound; the lights keep flashing.", "Silencia o som da sirene; as luzes continuam piscando.", "Silencia la sirena; las luces siguen destellando."},
    {"veh.indicators", "Turn signals", "Setas", "Intermitentes"},
    {"veh.indicators.d", "Left, right or hazard lights on the vehicle you're in.", "Seta esquerda, direita ou pisca-alerta no veículo em que você está.", "Intermitente izquierdo, derecho o de emergencia en el vehículo en el que vas."},
    {"veh.ind.o.0", "Off", "Desligadas", "Apagados"},
    {"veh.ind.o.1", "Left", "Esquerda", "Izquierda"},
    {"veh.ind.o.2", "Right", "Direita", "Derecha"},
    {"veh.ind.o.3", "Hazards", "Pisca-alerta", "Emergencia"},
    // driving aids
    {"veh.x.sec.power", "Power", "Potência", "Potencia"},
    {"veh.speed", "Engine power", "Potência do motor", "Potencia del motor"},
    {"veh.speed.d", "More power and a higher top speed for the vehicle you're in only. Left/Right sets how much.", "Mais potência e velocidade máxima só no veículo em que você está. Esquerda/Direita ajusta.", "Más potencia y velocidad máxima solo en el vehículo en el que vas. Izquierda/Derecha ajusta."},
    {"veh.speedlimit", "Speed limiter", "Limitador de velocidade", "Limitador de velocidad"},
    {"veh.speedlimit.d", "Caps your driving speed at the value set with Left/Right.", "Limita sua velocidade ao valor ajustado com Esquerda/Direita.", "Limita tu velocidad al valor fijado con Izquierda/Derecha."},
    // messages
    {"veh.msg.need", "Get in a vehicle first.", "Entre em um veículo primeiro.", "Sube a un vehículo primero."},
    {"veh.msg.repaired", "Vehicle repaired.", "Veículo consertado.", "Vehículo reparado."},
    {"veh.msg.cleaned", "Vehicle washed.", "Veículo lavado.", "Vehículo lavado."},
    {"veh.msg.flipped", "Vehicle flipped upright.", "Veículo desvirado.", "Vehículo enderezado."},
    {"veh.msg.unlocked", "Last vehicle unlocked.", "Último veículo destrancado.", "Último vehículo desbloqueado."},
    {"veh.msg.nolast", "No recent vehicle to unlock.", "Nenhum veículo recente para destrancar.", "No hay ningún vehículo reciente que desbloquear."},
};

// ---- settings (menu thread writes, script thread reads) ---------------------------------------
bool g_autoRepair = false, g_keepClean = false, g_boat = false;
bool g_engineOff = false, g_keepEngine = false, g_dome = false;
bool g_siren = false, g_silent = false;
int g_lights = 0, g_indicators = 0;
bool g_power = false, g_limit = false;
float g_powerMul = 2.f, g_limitKmh = 80.f;

// ---- what we applied, per vehicle, so we can undo it ------------------------------------------
struct Applied {
  Handle veh;              // vehicle the effects below were applied to
  bool boat = false, engineOff = false, keepEngine = false, dome = false, siren = false, silent = false;
  int lights = 0, indicators = 0;
  float power = 0;
  uint64_t tRepair = 0, tClean = 0, tBoat = 0, tEngine = 0, tKeep = 0, tDome = 0, tSiren = 0, tSilent = 0;
  uint64_t tLights = 0, tInd = 0, tPower = 0;
} A;
float g_lastYaw = 0.f;     // heading of the last vehicle travel direction (flip uses it)
bool g_haveYaw = false;

bool Due(uint64_t& last, uint64_t now, uint64_t period) {
  if (now - last < period) return false;
  last = now;
  return true;
}

// ---- dirt (Repair must not wash) ----------------------------------------------------------------
// The game's own repair also cleans the vehicle, a moment after the call. The dirt lives in vehicle
// component 0x16 as four layers (0..1), each with a setter that also refreshes the paint shader;
// the wash native 0x64F3F1110638A77E empties the same four. A second value, the "dirt level" of
// SET_VEHICLE_DIRT_LEVEL, sits in the draw data (+0x678). We remember all five before a repair and
// put back what drops during the next seconds.
constexpr int kCompSeat = 0x47, kCompSurface = 0x16;
constexpr uint64_t kKeepDirtMs = 2500;
struct Layer { uint32_t off, setter; const char* name; const char* proof; };
const Layer kLayers[] = {
    {0xB0, 0x967370, "veh.dirt.a", "48 83 EC 38 C5 F8 29 74 24 20 80 79 40 00 75 49 44 88 41 40 C5 FA 11 89 B0 00 00 00"},
    {0xB4, 0x506FDA0, "veh.dirt.b", "48 83 EC 38 C5 F8 29 74 24 20 80 79 41 00 75 49 C5 F8 28 F1 44 88 41 41 C5 FA 11 89 B4 00 00 00"},
    {0xB8, 0x506FE30, "veh.dirt.c", "56 48 83 EC 30 C5 F8 29 74 24 20 80 79 3F 00 75 51 C5 F8 28 F1 48 89 CE 44 88 41 3F C5 FA 11 89 B8 00 00 00"},
    {0xBC, 0x506FEA0, "veh.dirt.mud", "56 48 83 EC 30 C5 F8 29 74 24 20 8A 41 42 45 08 C1 34 01 41 08 C1 41 80 F9 01 75 5B 48 89 CE 48 8B 4C 24 60"},
};
constexpr int kLayerCount = 4, kDirtValues = kLayerCount + 1;   // the last one is the dirt level
struct DirtRef { uintptr_t comp = 0, draw = 0; };
struct DirtKeep {
  Handle veh;
  uintptr_t comp = 0;
  float v[kDirtValues] = {};
  float low[kDirtValues] = {};     // lowest value seen, for the log
  uint64_t until = 0;
  bool log = false;
} g_dirt;

// (component, value, lock = 0, 0, 0): sets one layer and refreshes the look.
bool CallLayer(uintptr_t fn, uintptr_t comp, float x) {
  using F = void (*)(uintptr_t, float, uint64_t, uint64_t, uint64_t);
  __try { reinterpret_cast<F>(fn)(comp, x, 0, 0, 0); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Dirt data of the vehicle the player sits in.
bool FindDirt(DirtRef& r) {
  const uintptr_t lp = ent::LocalPlayer();
  const uintptr_t seat = lp ? ent::Component(lp, kCompSeat) : 0;
  const uintptr_t e = seat ? ent::RdPtr(seat + 0x898) : 0;
  if (!e || (ent::Id(e) & 0x3E0000) != 0x40000) return false;
  r.comp = ent::Component(e, kCompSurface);
  if (!r.comp || (ent::Rd<uint64_t>(r.comp + 8) & ~0xFull) != e) { r = {}; return false; }
  const uintptr_t fn = ent::Fn("veh.dirt.draw", 0x4F56F90, "48 83 C1 18 BA 15 00 00 00 E9");
  const uintptr_t inst = ent::RdPtr(e + 0x28);
  uint64_t d = 0;
  if (fn && inst && ent::Invoke(fn, &d, inst) && ent::Ok(d)) r.draw = d;
  return true;
}
bool ReadDirt(const DirtRef& r, float (&v)[kDirtValues]) {
  for (int i = 0; i < kDirtValues; i++) {
    v[i] = i < kLayerCount ? ent::Rd<float>(r.comp + kLayers[i].off, -1.f) : r.draw ? ent::Rd<float>(r.draw + 0x678, -1.f) : 0.f;
    if (!(v[i] >= 0.f && v[i] <= 1.001f)) return false;
  }
  return true;
}
void ForgetDirt() { g_dirt = DirtKeep{}; }
void RememberDirt(Handle v, bool log) {
  if (g_dirt.until && g_dirt.veh == v) { g_dirt.until = NowMs() + kKeepDirtMs; return; }   // repaired twice in a row
  ForgetDirt();
  DirtRef r;
  DirtKeep k;
  if (!FindDirt(r) || !ReadDirt(r, k.v)) {
    static bool once = false;
    if (!once) { once = true; Log("vehicle: dirt data not readable, a repair may also clean the vehicle"); }
    return;
  }
  k.veh = v;
  k.comp = r.comp;
  std::copy(std::begin(k.v), std::end(k.v), std::begin(k.low));
  k.until = NowMs() + kKeepDirtMs;
  k.log = log;
  g_dirt = k;
}
// Every tick for a few seconds after a repair: whatever got cleaner goes back to what it was.
void KeepDirt(Handle v) {
  if (!g_dirt.until) return;
  DirtRef r;
  float now[kDirtValues];
  if (v != g_dirt.veh || !FindDirt(r) || r.comp != g_dirt.comp || !ReadDirt(r, now)) { ForgetDirt(); return; }
  for (int i = 0; i < kDirtValues; i++) {
    if (now[i] >= g_dirt.v[i] - 0.004f) continue;
    g_dirt.low[i] = std::min(g_dirt.low[i], now[i]);
    if (i == kLayerCount) { native::Call(N::SET_VEHICLE_DIRT_LEVEL, v, g_dirt.v[i]); continue; }
    const uintptr_t fn = ent::Fn(kLayers[i].name, kLayers[i].setter, kLayers[i].proof);
    if (fn && !CallLayer(fn, r.comp, g_dirt.v[i])) { Log("vehicle: dirt setter %d faulted, dirt not kept", i); ForgetDirt(); return; }
  }
  if (NowMs() < g_dirt.until) return;
  if (g_dirt.log)
    Log("vehicle: repaired, dirt kept (before / lowest / now: %.2f/%.2f/%.2f %.2f/%.2f/%.2f %.2f/%.2f/%.2f mud %.2f/%.2f/%.2f level %.2f/%.2f/%.2f)",
        g_dirt.v[0], g_dirt.low[0], now[0], g_dirt.v[1], g_dirt.low[1], now[1], g_dirt.v[2], g_dirt.low[2], now[2],
        g_dirt.v[3], g_dirt.low[3], now[3], g_dirt.v[4], g_dirt.low[4], now[4]);
  ForgetDirt();
}
void Wash(Handle v) {
  ForgetDirt();
  native::Call(N::WASH_VEHICLE, v);
  native::Call(N::SET_VEHICLE_DIRT_LEVEL, v, 0.0f);
}

void Repair(Handle v, bool log) {
  if (!g_keepClean) RememberDirt(v, log);
  native::Call(N::SET_VEHICLE_FIXED, v);
  native::Call(N::SET_VEHICLE_ENGINE_HEALTH, v, 1.0f);
  native::Call(N::SET_VEHICLE_BODY_HEALTH, v, 1.0f);
}
void Unlock(Handle v) {
  native::Call(N::SET_DOORS_LOCKED, v, 1);
  native::Call(N::SET_NEEDS_HOTWIRE_A, v, false);
  native::Call(N::SET_NEEDS_HOTWIRE_B, v, false);
}
int DoorCount(Handle v) {
  int n = native::Call<int>(N::GET_NUMBER_OF_DOORS, v);
  return (n >= 2 && n <= 12) ? n : 8;   // sanity range
}
void SetLights(Handle v, int mode) {
  native::Call(N::SET_LIGHTS, v, mode == 2 ? 2 : (mode == 1 ? 1 : 0));
  native::Call(N::SET_FULLBEAM, v, mode == 2);
}
void SetIndicators(Handle v, int mode) {
  const bool left = mode == 1 || mode == 3, right = mode == 2 || mode == 3;
  native::Call(N::SET_INDICATOR, v, 1, left);
  native::Call(N::SET_INDICATOR, v, 0, right);
}

// Undo every persistent effect on A.veh (vehicle left, feature off, or unload).
void Release() {
  const Handle v = A.veh;
  if (v.Valid()) {
    if (A.boat) native::Call(N::SET_BOAT_SINKS_WHEN_WRECKED, v, true);
    if (A.engineOff) native::Call(N::SET_ENGINE_ON, v, true, true, false);
    if (A.keepEngine) native::Call(N::SET_KEEP_ENGINE_ON, v, false);
    if (A.dome) native::Call(N::SET_INTERIOR_LIGHT, v, false);
    if (A.siren) native::Call(N::SET_SIREN, v, false);
    if (A.silent) native::Call(N::SET_MUTED_SIRENS, v, false);
    if (A.lights) SetLights(v, 0);
    if (A.indicators) SetIndicators(v, 0);
    if (A.power != 0) native::Call(N::POWER_INCREASE, v, 0.0f);
  }
  A = Applied{};
}

// Keeps a boolean effect in sync: applies when wanted (and re-asserts every `period` ms),
// undoes once when not wanted any more.
template <class On, class Off>
void Sync(bool want, bool& have, uint64_t& t, uint64_t now, uint64_t period, On on, Off off) {
  if (want) {
    if (!have || Due(t, now, period)) { on(); have = true; t = now; }
  } else if (have) {
    off();
    have = false;
  }
}

void Tick() {
  const world::Snapshot s = world::Snap();
  const Handle v = (s.valid && s.inVehicle) ? s.veh : Handle{};
  if (v != A.veh) {
    if (A.veh.Valid()) Release();
    ForgetDirt();
    A.veh = v;
  }
  if (!v.Valid()) return;
  const uint64_t now = NowMs();
  Vec3 vel = s.vel;

  // Remember which way the vehicle travels; Flip faces it that way again.
  const float hs = std::sqrt(vel.x * vel.x + vel.y * vel.y);
  if (hs > 3.f) { g_lastYaw = std::atan2(-vel.x, vel.y) * 57.29578f; g_haveYaw = true; }

  if (g_autoRepair && Due(A.tRepair, now, 10000)) Repair(v, false);
  if (g_keepClean && Due(A.tClean, now, 5000)) Wash(v);
  KeepDirt(v);

  Sync(g_boat, A.boat, A.tBoat, now, 3000,
       [&] { native::Call(N::SET_BOAT_SINKS_WHEN_WRECKED, v, false); },
       [&] { native::Call(N::SET_BOAT_SINKS_WHEN_WRECKED, v, true); });
  Sync(g_engineOff, A.engineOff, A.tEngine, now, 1000,
       [&] { native::Call(N::SET_ENGINE_ON, v, false, true, true); },
       [&] { native::Call(N::SET_ENGINE_ON, v, true, true, false); });
  Sync(g_keepEngine, A.keepEngine, A.tKeep, now, 3000,
       [&] { native::Call(N::SET_KEEP_ENGINE_ON, v, true); },
       [&] { native::Call(N::SET_KEEP_ENGINE_ON, v, false); });
  Sync(g_dome, A.dome, A.tDome, now, 3000,
       [&] { native::Call(N::SET_INTERIOR_LIGHT, v, true); },
       [&] { native::Call(N::SET_INTERIOR_LIGHT, v, false); });
  Sync(g_siren, A.siren, A.tSiren, now, 3000,
       [&] { native::Call(N::SET_SIREN, v, true); },
       [&] { native::Call(N::SET_SIREN, v, false); });
  Sync(g_silent, A.silent, A.tSilent, now, 3000,
       [&] { native::Call(N::SET_MUTED_SIRENS, v, true); },
       [&] { native::Call(N::SET_MUTED_SIRENS, v, false); });

  const int lights = std::clamp(g_lights, 0, 2);
  if (lights != A.lights || (lights && Due(A.tLights, now, 3000))) { SetLights(v, lights); A.lights = lights; }
  const int ind = std::clamp(g_indicators, 0, 3);
  if (ind != A.indicators || (ind && Due(A.tInd, now, 3000))) { SetIndicators(v, ind); A.indicators = ind; }

  // Engine power: the game resets it now and then, so it is re-sent every 2 s.
  const float power = g_power ? std::clamp(g_powerMul, 1.f, 5.f) - 1.f : 0.f;
  if (power != A.power || (power != 0 && Due(A.tPower, now, 2000))) {
    native::Call(N::POWER_INCREASE, v, power);
    A.power = power;
  }

  bool changed = false;
  if (g_limit) {
    const float cap = std::clamp(g_limitKmh, 10.f, 400.f) / 3.6f;
    const float h2 = std::sqrt(vel.x * vel.x + vel.y * vel.y);
    if (h2 > cap && h2 > 0.01f) { vel.x *= cap / h2; vel.y *= cap / h2; changed = true; }
  }
  if (changed) world::SetVelocity(v, vel);
}

// Runs fn(vehicle) on the script thread, or tells the user to get in one.
void WithVehicle(std::function<void(Handle)> fn) {
  script::Run([fn = std::move(fn)] {
    Handle v = world::PlayerVehicle();
    if (!v.Valid()) { ui::NotifyKey("veh.msg.need"); return; }
    fn(v);
  });
}
}  // namespace

CPV_GROUP(VehicleExtra, 30) {
  i18n::Add(kStrings);
  auto ready = [] { return game::Ready(); };
  auto& tab = ui::Tab("vehicle");

  // ---- Repair & care ----------------------------------------------------------------------------
  auto& care = tab.Sub("veh.x.care");
  care.Separator("veh.x.sec.repair");
  care.Action("veh.repair", [] {
    WithVehicle([](Handle v) { Repair(v, true); ui::NotifyKey("veh.msg.repaired"); });
  }).When(ready, "ui.notready");
  care.Toggle("veh.autorepair", &g_autoRepair).When(ready, "ui.notready");
  care.Action("veh.flip", [] {
    WithVehicle([](Handle v) {
      const float yaw = g_haveYaw ? g_lastYaw : 0.f;
      native::Call(N::SET_ENTITY_ROTATION, v, Vec3{0, 0, yaw}, 2, false);
      world::SetVelocity(v, {});
      native::Call(N::SET_ENTITY_ANGULAR_VELOCITY, v, Vec3{});
      ui::NotifyKey("veh.msg.flipped");
    });
  }).When(ready, "ui.notready");
  care.Toggle("veh.boatnosink", &g_boat).When(ready, "ui.notready");
  care.Separator("veh.x.sec.clean");
  care.Action("veh.clean", [] {
    WithVehicle([](Handle v) { Wash(v); ui::NotifyKey("veh.msg.cleaned"); });
  }).When(ready, "ui.notready");
  care.Toggle("veh.keepclean", &g_keepClean).When(ready, "ui.notready");
  care.Action("veh.unlock", [] {
    script::Run([] {
      Handle v = world::PlayerVehicle();
      if (!v.Valid()) v = world::LastVehicle();
      if (!v.Valid()) { ui::NotifyKey("veh.msg.nolast"); return; }
      Unlock(v);
      ui::NotifyKey("veh.msg.unlocked");
    });
  }).When(ready, "ui.notready");

  // ---- Driving aids -----------------------------------------------------------------------------
  auto& drive = tab.Sub("veh.x.drive");
  drive.Separator("veh.x.sec.power");
  drive.ToggleFloat("veh.speed", &g_power, &g_powerMul, 1.5f, 5.f, 0.5f, "x%.1f").When(ready, "ui.notready");
  drive.ToggleFloat("veh.speedlimit", &g_limit, &g_limitKmh, 20.f, 300.f, 10.f, "%.0f km/h").When(ready, "ui.notready");

  script::Every("veh.extra", &Tick);
  features::OnShutdown([] { script::RunSync(&Release, 800); });
}
