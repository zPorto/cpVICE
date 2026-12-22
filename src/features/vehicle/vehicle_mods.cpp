// cpVICE - Vehicle tab, modifications: handling lab, wheels & stance, lights/neon/tint/surface.
// Routes (natives with handler-verified layouts, handling records, wheel/strut setters) are
// documented in docs/features/vehicle_mods.md. Everything here is byte-proven once when the game is
// ready; a route whose bytes differ is logged and its items grey out (common.unavailable).
// Every memory write is snapshotted and undone when the feature goes off, when you change or
// leave the vehicle, and at unload. Handling records are shared by every car of the same model,
// so while a handling item is on, other cars of that model on the street drive the same way.
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

using namespace cpv;

namespace {
namespace N {
constexpr uint64_t TOP_SPEED_PCT = 0x8B353295CA526C73;     // (Handle, float pct) 0 = stock
constexpr uint64_t AIR_DRAG = 0x17B625E9A259AFF0;          // (u8 0, float mult) 1 = stock
constexpr uint64_t GROUND_CLEARANCE = 0x12BF570B582320B2;  // (Handle, bool)
constexpr uint64_t REDUCE_GRIP = 0x119635536CC86D8E;       // (Handle, bool)
constexpr uint64_t LIGHTS_COLOUR = 0x9DD690B6913D5986;     // (Handle, int r, g, b)
constexpr uint64_t LIGHTS_MULT = 0x53A80D1BF83F0785;       // (Handle, float) 1 = stock
constexpr uint64_t ENTITY_TINT = 0xF572D40E6E37C972;       // (Handle, int r, g, b) 255s = none
constexpr uint64_t DRAW_LIGHT = 0xF206D80B2D261FB3;        // (Vec3, int r, g, b, float range, float intensity)
constexpr uint64_t SET_WET = 0x9042E078A5544F60;           // (Handle, float 0..1)
constexpr uint64_t SET_MUD = 0x9B34CD75B2EA1B68;           // (Handle, float 0..1)
constexpr uint64_t SET_WEAR = 0x5575CDEB38C8B5A0;          // (Handle, float 0..1)
constexpr uint64_t SET_EXTRA = 0xADABD80B915ED8C2;         // (Handle, int idx, bool disable)
constexpr uint64_t FIX_TYRES = 0x6C3A3CC588007F74;         // (Handle) -> bool
constexpr uint64_t ON_ALL_WHEELS = 0xD69AB11FF2A2EE6A;     // (Handle) -> bool
}  // namespace N

// Handler shapes (common prologue + argument reads), from the game's own handlers.
#define HP "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 48 8D 4C 24 20 "
constexpr const char* kPatHF = HP "C5 FA 10 48 10 C5 F8 10 00 C5 F8 29 01 E8";
constexpr const char* kPatHB = HP "C5 F8 10 00 83 78 10 00 0F 95 C2 C5 F8 29 01 E8";
constexpr const char* kPatHIII = HP "C5 F8 10 00 44 8B 48 20 44 8B 40 18 8B 50 10 C5 F8 29 01 E8";
constexpr const char* kPatH = HP "C5 F8 10 00 C5 F8 29 01 E8";
constexpr const char* kPatHIB = HP "C5 F8 10 00 83 78 18 00 8B 50 10 41 0F 95 C0 C5 F8 29 01 E8";
#undef HP
constexpr const char* kPatDrag =
    "56 57 48 83 EC 28 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 C5 FA 10 48 08 8A 08 E8";
constexpr const char* kPatLight =
    "56 57 48 83 EC 48 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 48 8D 4C 24 30 C5 FA 10 40 30 C5 FA 10 48 28 C5 F8 10 10 44 8B 48 20 44 8B 40 18 "
    "8B 50 10 C5 F8 29 11 C5 FA 11 44 24 28 C5 FA 11 4C 24 20 E8";

// Game functions (RVAs on 1.0.2.1, proven by bytes).
constexpr uint32_t kRvaWheelSize = 0x5EF6F0, kRvaWheelWidth = 0x5EF6C0, kRvaSpacer = 0x5F1480,
                   kRvaCamber = 0x5F1AB0, kRvaStrut = 0x24F1DD0, kRvaStrutInner = 0x5211AC0;
constexpr const char* kProofSize =
    "C5 F8 57 C0 C5 F8 2E C8 76 2E C5 F8 2E D0 C5 FA 11 89 90 12 00 00 77 5A C5 FA 10 81 98 10 00 00";
constexpr const char* kProofWidth =
    "C5 FA 11 89 98 12 00 00 45 84 C0 74 18 C5 F2 59 81 94 10 00 00 C5 FA 5E 81 90 10 00 00 C5 FA 11 81 9C 12 00 00";
constexpr const char* kProofSpacer =
    "56 57 48 83 EC 68 C5 78 29 4C 24 50 C5 78 29 44 24 40 C5 F8 29 7C 24 30 C5 F8 29 74 24 20 C5 F2 5C B9 B4 12 00 00";
constexpr const char* kProofCamber =
    "56 57 48 83 EC 68 C5 78 29 4C 24 50 C5 78 29 44 24 40 C5 F9 7F 7C 24 30 C5 F8 29 74 24 20 C5 FA 10 B1 B0 12 00 00 48 89 CE C5 FA 11";
constexpr const char* kProofStrut = "C5 FA 11 49 48 E9 ?? ?? ?? ??";
constexpr const char* kProofStrutInner =
    "56 48 83 EC 30 C5 F8 29 74 24 20 48 8B 41 08 C5 FA 10 51 48 48 89 CE C5 FA 10 80 90 00 00 00 C5 FA 10 88 9C 00 00 00 E8";

// Engine layout (see vehicle_mods.md).
constexpr int kCompSeat = 0x47, kCompHandling = 0x17, kCompWheels = 0x32;
constexpr uint32_t kKeyCar = 0xEDF48412, kKeyBody = 0xB4E0F8B0, kKeyDamage = 0x7475B8EA;
constexpr int kMaxWheels = 16;
constexpr float kDegToRad = 0.0174533f;

CPV_STRINGS(kStrings) = {
    // pages & sections
    {"veh.x.handling", "Handling lab", "Laboratório de dirigibilidade", "Laboratorio de manejo"},
    {"veh.x.handling.d", "Tune power, weight, grip, steering and drivetrain of the car you drive.", "Ajuste potência, peso, aderência, direção e tração do carro que você dirige.", "Ajusta potencia, peso, agarre, dirección y tracción del coche que conduces."},
    {"veh.x.wheels", "Wheels & stance", "Rodas e suspensão", "Ruedas y altura"},
    {"veh.x.wheels.d", "Wheel size, width, spacers, camber and ride height.", "Tamanho, largura, espaçadores e cambagem das rodas e altura.", "Tamaño, ancho, separadores y caída de ruedas y altura."},
    {"veh.x.look", "Lights, neon & finish", "Luzes, neon e acabamento", "Luces, neón y acabado"},
    {"veh.x.look.d", "Neon under the car, headlight colour, body tint, dirt and extras.", "Neon embaixo do carro, cor dos faróis, tonalidade, sujeira e extras.", "Neón bajo el coche, color de faros, tinte, suciedad y extras."},
    {"vmod.sec.engine", "Engine & drivetrain", "Motor e tração", "Motor y tracción"},
    {"vmod.sec.grip", "Grip & steering", "Aderência e direção", "Agarre y dirección"},
    {"vmod.sec.body", "Body", "Carroceria", "Carrocería"},
    {"vmod.sec.wheels", "Wheels", "Rodas", "Ruedas"},
    {"vmod.sec.tyres", "Tyres", "Pneus", "Neumáticos"},
    {"vmod.sec.neon", "Neon", "Neon", "Neón"},
    {"vmod.sec.lights", "Headlights", "Faróis", "Faros"},
    {"vmod.sec.tint", "Body tint", "Tonalidade", "Tinte"},
    {"vmod.sec.surface", "Surface", "Superfície", "Superficie"},
    {"vmod.sec.extras", "Extras", "Extras", "Extras"},
    // colours
    {"vmod.c.0", "White", "Branco", "Blanco"},
    {"vmod.c.1", "Red", "Vermelho", "Rojo"},
    {"vmod.c.2", "Orange", "Laranja", "Naranja"},
    {"vmod.c.3", "Yellow", "Amarelo", "Amarillo"},
    {"vmod.c.4", "Green", "Verde", "Verde"},
    {"vmod.c.5", "Cyan", "Ciano", "Cian"},
    {"vmod.c.6", "Blue", "Azul", "Azul"},
    {"vmod.c.7", "Purple", "Roxo", "Morado"},
    {"vmod.c.8", "Pink", "Rosa", "Rosa"},
    {"vmod.c.9", "Lime", "Verde-limão", "Lima"},
    {"vmod.dt.0", "Stock", "Original", "De serie"},
    {"vmod.dt.1", "Rear-wheel drive", "Tração traseira", "Propulsión trasera"},
    {"vmod.dt.2", "All-wheel drive", "Tração integral", "Tracción total"},
    {"vmod.dt.3", "Front-wheel drive", "Tração dianteira", "Tracción delantera"},
    // handling
    {"veh.hdl.topspeed", "Top speed", "Velocidade máxima", "Velocidad máxima"},
    {"veh.hdl.topspeed.d", "Raises or lowers the top speed of the car you drive, in percent.", "Aumenta ou reduz a velocidade máxima do carro, em porcentagem.", "Sube o baja la velocidad máxima del coche, en porcentaje."},
    {"veh.hdl.airdrag", "Air drag", "Resistência do ar", "Resistencia del aire"},
    {"veh.hdl.airdrag.d", "Multiplies the air resistance on your car. 1 is normal.", "Multiplica a resistência do ar no seu carro. 1 é o normal.", "Multiplica la resistencia del aire de tu coche. 1 es lo normal."},
    {"veh.hdl.mass", "Weight", "Peso", "Peso"},
    {"veh.hdl.mass.d", "Makes the car heavier or lighter. Heavier cars push others aside.", "Deixa o carro mais pesado ou mais leve. Carros pesados empurram os outros.", "Hace el coche más pesado o más ligero. Los pesados apartan a los demás."},
    {"veh.drivetrain", "Drivetrain", "Tração", "Tracción"},
    {"veh.drivetrain.d", "Which wheels the engine drives.", "Quais rodas o motor movimenta.", "Qué ruedas mueve el motor."},
    {"veh.downforce", "Downforce", "Força descendente", "Carga aerodinámica"},
    {"veh.downforce.d", "Presses the car onto the road at speed for more grip.", "Pressiona o carro contra o chão em alta velocidade para mais aderência.", "Aprieta el coche contra el suelo a alta velocidad para más agarre."},
    {"veh.drift", "Drift mode", "Modo drift", "Modo derrape"},
    {"veh.drift.d", "Lowers tyre grip so the rear slides out easily.", "Reduz a aderência dos pneus para a traseira escorregar fácil.", "Reduce el agarre para que la trasera derrape con facilidad."},
    {"veh.hdl.slide", "Slide grip", "Aderência lateral", "Agarre lateral"},
    {"veh.hdl.slide.d", "How much grip the tyres keep while sliding sideways.", "Quanta aderência os pneus mantêm de lado.", "Cuánto agarre conservan los neumáticos de lado."},
    {"veh.hdl.handbrake", "Handbrake force", "Força do freio de mão", "Fuerza del freno de mano"},
    {"veh.hdl.handbrake.d", "Stronger or weaker handbrake.", "Freio de mão mais forte ou mais fraco.", "Freno de mano más fuerte o más débil."},
    {"veh.hdl.steer", "Steering lock", "Ângulo de esterço", "Ángulo de giro"},
    {"veh.hdl.steer.d", "How far the front wheels turn.", "O quanto as rodas dianteiras viram.", "Cuánto giran las ruedas delanteras."},
    {"veh.hdl.clearance", "Low ground clearance", "Altura mínima reduzida", "Altura libre reducida"},
    {"veh.hdl.clearance.d", "Lets the car scrape closer to the ground.", "Deixa o carro rodar mais perto do chão.", "Deja que el coche ruede más pegado al suelo."},
    {"veh.deform", "Deformation", "Deformação", "Deformación"},
    {"veh.deform.d", "How much the body crumples in crashes. 0 = no dents.", "O quanto a lataria amassa em batidas. 0 = sem amassados.", "Cuánto se abolla la carrocería al chocar. 0 = sin abolladuras."},
    {"veh.hdl.reset", "Reset handling", "Restaurar dirigibilidade", "Restablecer manejo"},
    {"veh.hdl.reset.d", "Turns off every item on this page and puts the stock values back.", "Desliga tudo nesta página e devolve os valores originais.", "Apaga todo en esta página y devuelve los valores de serie."},
    // wheels
    {"whl.size", "Wheel size", "Tamanho das rodas", "Tamaño de ruedas"},
    {"whl.size.d", "Scales the wheel radius.", "Muda o raio das rodas.", "Cambia el radio de las ruedas."},
    {"whl.width", "Wheel width", "Largura das rodas", "Ancho de ruedas"},
    {"whl.width.d", "Scales how wide the wheels are.", "Muda a largura das rodas.", "Cambia el ancho de las ruedas."},
    {"whl.spacer", "Wheel spacers", "Espaçadores", "Separadores"},
    {"whl.spacer.d", "Pushes the wheels out (or in), in metres.", "Empurra as rodas para fora (ou para dentro), em metros.", "Saca las ruedas hacia fuera (o dentro), en metros."},
    {"whl.camber", "Camber", "Cambagem", "Caída"},
    {"whl.camber.d", "Tilts the wheels, in degrees. Negative = stance look.", "Inclina as rodas, em graus. Negativo = visual rebaixado.", "Inclina las ruedas, en grados. Negativo = estilo stance."},
    {"veh.hdl.rideheight", "Ride height", "Altura da suspensão", "Altura de suspensión"},
    {"veh.hdl.rideheight.d", "Raises or lowers the suspension, in metres.", "Sobe ou abaixa a suspensão, em metros.", "Sube o baja la suspensión, en metros."},
    {"whl.reset", "Reset wheels", "Restaurar rodas", "Restablecer ruedas"},
    {"whl.reset.d", "Turns off every wheel and stance item and restores the originals.", "Desliga os itens de roda e suspensão e restaura o original.", "Apaga los ajustes de ruedas y altura y restaura lo original."},
    {"veh.tyres.bp", "Bulletproof tyres", "Pneus à prova de balas", "Neumáticos antibalas"},
    {"veh.tyres.bp.d", "Tyres of the car you drive cannot burst.", "Os pneus do carro que você dirige não furam.", "Los neumáticos de tu coche no revientan."},
    {"veh.tyres.fix", "Fix tyres", "Consertar pneus", "Arreglar neumáticos"},
    {"veh.tyres.fix.d", "Refits burst tyres on the car you're in.", "Recoloca os pneus furados do carro em que você está.", "Vuelve a montar los neumáticos reventados."},
    // look
    {"veh.neon.on", "Underglow", "Neon inferior", "Neón inferior"},
    {"veh.neon.on.d", "Coloured light under the car you're in.", "Luz colorida embaixo do carro em que você está.", "Luz de color bajo el coche en el que vas."},
    {"veh.neon.col", "Underglow colour", "Cor do neon", "Color del neón"},
    {"veh.neon.col.d", "Colour of the underglow.", "Cor do neon inferior.", "Color del neón inferior."},
    {"veh.neon.rainbow", "Rainbow underglow", "Neon arco-íris", "Neón arcoíris"},
    {"veh.neon.rainbow.d", "Cycles the underglow through every colour.", "Passa o neon por todas as cores.", "El neón recorre todos los colores."},
    {"veh.lights.rgb.on", "Headlight colour", "Cor dos faróis", "Color de faros"},
    {"veh.lights.rgb.on.d", "Paints the headlight beam a custom colour.", "Pinta o facho dos faróis com uma cor.", "Tiñe el haz de los faros de un color."},
    {"veh.lights.rgb.col", "Beam colour", "Cor do facho", "Color del haz"},
    {"veh.lights.rgb.col.d", "Colour used for the headlights.", "Cor usada nos faróis.", "Color usado en los faros."},
    {"veh.lights.rgb.rainbow", "Rainbow headlights", "Faróis arco-íris", "Faros arcoíris"},
    {"veh.lights.rgb.rainbow.d", "Cycles the headlight colour.", "Alterna a cor dos faróis.", "Va cambiando el color de los faros."},
    {"veh.lights.int", "Headlight brightness", "Brilho dos faróis", "Brillo de faros"},
    {"veh.lights.int.d", "Multiplies how bright the headlights are. 1 is normal.", "Multiplica o brilho dos faróis. 1 é o normal.", "Multiplica el brillo de los faros. 1 es lo normal."},
    {"veh.tint.on", "Body tint", "Tonalidade da carroceria", "Tinte de carrocería"},
    {"veh.tint.on.d", "Washes the whole car in a colour.", "Banha o carro inteiro em uma cor.", "Baña todo el coche de un color."},
    {"veh.tint.col", "Tint colour", "Cor da tonalidade", "Color del tinte"},
    {"veh.tint.col.d", "Colour of the body tint.", "Cor da tonalidade.", "Color del tinte."},
    {"veh.tint.rainbow", "Rainbow tint", "Tonalidade arco-íris", "Tinte arcoíris"},
    {"veh.tint.rainbow.d", "Cycles the body tint through every colour.", "Passa a tonalidade por todas as cores.", "El tinte recorre todos los colores."},
    {"veh.wet", "Wet look", "Aparência molhada", "Aspecto mojado"},
    {"veh.wet.d", "How wet the paint looks, in percent.", "O quanto a pintura parece molhada, em porcentagem.", "Cuánto parece mojada la pintura, en porcentaje."},
    {"veh.mud", "Mud", "Lama", "Barro"},
    {"veh.mud.d", "How much mud covers the car, in percent.", "Quanta lama cobre o carro, em porcentagem.", "Cuánto barro cubre el coche, en porcentaje."},
    {"veh.wear", "Wear", "Desgaste", "Desgaste"},
    {"veh.wear.d", "How worn and faded the car looks, in percent.", "O quanto o carro parece gasto, em porcentagem.", "Cuánto desgaste se ve en el coche, en porcentaje."},
    {"veh.extra.idx", "Extra part", "Peça extra", "Pieza extra"},
    {"veh.extra.idx.d", "Which optional part (0-14) the toggle below switches.", "Qual peça opcional (0-14) o botão abaixo alterna.", "Qué pieza opcional (0-14) cambia el botón de abajo."},
    {"veh.extra.toggle", "Toggle extra part", "Alternar peça extra", "Alternar pieza extra"},
    {"veh.extra.toggle.d", "Removes or puts back the chosen extra (roof racks, bars, spoilers...) if the car has it.", "Tira ou recoloca a peça escolhida (bagageiro, barras, aerofólio...) se o carro tiver.", "Quita o vuelve a poner la pieza elegida (baca, barras, alerón...) si el coche la tiene."},
    // messages
    {"vmod.msg.need", "Get in a vehicle first.", "Entre em um veículo primeiro.", "Sube a un vehículo primero."},
    {"vmod.msg.tyres", "Tyres refitted.", "Pneus recolocados.", "Neumáticos montados."},
    {"vmod.msg.extra", "Extra %d switched.", "Extra %d alternado.", "Extra %d cambiado."},
};

// ---- settings (menu thread writes, script thread reads) ---------------------------------------
bool g_top = false, g_drag = false, g_mass = false, g_down = false, g_drift = false, g_slide = false,
     g_hbrake = false, g_steer = false, g_clear = false, g_deform = false;
float g_topPct = 25.f, g_dragMul = 3.f, g_massMul = 2.f, g_downMul = 1.f, g_slideMul = 1.5f,
      g_hbrakeMul = 2.f, g_steerMul = 1.3f, g_deformMul = 0.f;
int g_drive = 0;
bool g_wSize = false, g_wWidth = false, g_wSpacer = false, g_wCamber = false, g_ride = false, g_bp = false;
float g_wSizeMul = 1.2f, g_wWidthMul = 1.3f, g_wSpacerM = 0.1f, g_wCamberDeg = -8.f, g_rideM = -0.08f;
bool g_neon = false, g_neonRb = false, g_lrgb = false, g_lrgbRb = false, g_lint = false,
     g_tint = false, g_tintRb = false, g_wet = false, g_mud = false, g_wear = false;
int g_neonCol = 6, g_lrgbCol = 5, g_tintCol = 1, g_extraIdx = 0;
float g_lintMul = 2.f, g_wetPct = 100.f, g_mudPct = 50.f, g_wearPct = 50.f;

// ---- proven routes -----------------------------------------------------------------------------
struct Routes {
  bool proved = false;
  bool top = false, drag = false, clear = false, drift = false, lcol = false, lmul = false, tint = false,
       light = false, wet = false, mud = false, wear = false, extra = false, fix = false, onWheels = false;
  bool handling = true;   // memory only, no code to prove; per-vehicle lookup can still fail
  uintptr_t fSize = 0, fWidth = 0, fSpacer = 0, fCamber = 0, fStrut = 0;
} R;

void Prove() {
  if (R.proved || !game::Ready()) return;
  R.proved = true;
  auto nat = [](const char* name, uint64_t h, const char* pat) {
    const bool ok = native::Proven(h, pat) != 0;
    Log("vehmods: %s route %s", name, ok ? "ready" : "OFF");
    return ok;
  };
  R.top = nat("topspeed", N::TOP_SPEED_PCT, kPatHF);
  R.drag = nat("airdrag", N::AIR_DRAG, kPatDrag);
  R.clear = nat("clearance", N::GROUND_CLEARANCE, kPatHB);
  R.drift = nat("drift", N::REDUCE_GRIP, kPatHB);
  R.lcol = nat("lights.rgb", N::LIGHTS_COLOUR, kPatHIII);
  R.lmul = nat("lights.int", N::LIGHTS_MULT, kPatHF);
  R.tint = nat("tint", N::ENTITY_TINT, kPatHIII);
  R.light = nat("neon", N::DRAW_LIGHT, kPatLight);
  R.wet = nat("wet", N::SET_WET, kPatHF);
  R.mud = nat("mud", N::SET_MUD, kPatHF);
  R.wear = nat("wear", N::SET_WEAR, kPatHF);
  R.extra = nat("extra", N::SET_EXTRA, kPatHIB);
  R.fix = nat("tyres.fix", N::FIX_TYRES, kPatH);
  R.onWheels = nat("downforce", N::ON_ALL_WHEELS, kPatH);
  R.fSize = ent::Fn("vmod.wheel.size", kRvaWheelSize, kProofSize);
  R.fWidth = ent::Fn("vmod.wheel.width", kRvaWheelWidth, kProofWidth);
  R.fSpacer = ent::Fn("vmod.wheel.spacer", kRvaSpacer, kProofSpacer);
  R.fCamber = ent::Fn("vmod.wheel.camber", kRvaCamber, kProofCamber);
  uintptr_t strut = ent::Fn("vmod.strut", kRvaStrut, kProofStrut);
  if (strut) {
    const uintptr_t inner = mem::RelTarget(strut + 5, 1, 5);
    if (inner != game::Rva(kRvaStrutInner) || !mem::Match(inner, kProofStrutInner)) strut = 0;
  }
  R.fStrut = strut;
  Log("vehmods: handling route ready (memory, per-vehicle lookup)");
  Log("vehmods: wheel size %s, width %s, spacer %s, camber %s, ride height %s",
      R.fSize ? "ready" : "OFF", R.fWidth ? "ready" : "OFF", R.fSpacer ? "ready" : "OFF",
      R.fCamber ? "ready" : "OFF", R.fStrut ? "ready" : "OFF");
}

// ---- SEH-guarded calls with float arguments (ent::Call only passes integers) -------------------
using FnF = void(__fastcall*)(uintptr_t, float);
using FnFF = void(__fastcall*)(uintptr_t, float, float);
using FnFB = void(__fastcall*)(uintptr_t, float, bool);
bool CallF(uintptr_t fn, uintptr_t a, float x) {
  __try { reinterpret_cast<FnF>(fn)(a, x); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallFF(uintptr_t fn, uintptr_t a, float x, float y) {
  __try { reinterpret_cast<FnFF>(fn)(a, x, y); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallFB(uintptr_t fn, uintptr_t a, float x, bool b) {
  __try { reinterpret_cast<FnFB>(fn)(a, x, b); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

float RdF(uintptr_t a, float def = NAN) { return ent::Rd<float>(a, def); }
bool Near(float a, float b, float eps = 0.001f) { return std::fabs(a - b) <= eps; }

// ---- vehicle entity -----------------------------------------------------------------------------
// Engine pointer of the vehicle the local player sits in (0 on foot).
uintptr_t VehEnt() {
  const uintptr_t lp = ent::LocalPlayer();
  if (!lp) return 0;
  const uintptr_t seat = ent::Component(lp, kCompSeat);
  if (!seat || !(ent::Rd<uint32_t>(seat + 0x10) & 0x20)) return 0;
  const uintptr_t v = ent::RdPtr(seat + 0x898);
  if (!v || (ent::Id(v) & 0x3E0000) != 0x40000) return 0;
  return v;
}

// Handling record for `key` (shared by every vehicle of this model).
uintptr_t Record(uintptr_t veh, uint32_t key) {
  const uintptr_t hc = ent::Component(veh, kCompHandling);
  if (!hc || (ent::Rd<uintptr_t>(hc + 8) & ~uintptr_t(0xF)) != veh) return 0;
  const uint32_t count = ent::Rd<uint32_t>(hc + 0x20), groups = ent::Rd<uint32_t>(hc + 0x30);
  const uintptr_t table = ent::RdPtr(hc + 0x28), garr = ent::RdPtr(hc + 0x38);
  if (!count || count > 256 || !groups || groups > 64 || !table || !garr) return 0;
  for (uint32_t g = 0; g < groups; ++g) {
    const uintptr_t base = garr + g * 0x90;
    int8_t slots[16];
    if (!mem::Read(base, slots, sizeof(slots))) return 0;
    for (int i = 0; i < 16; ++i) {
      if (slots[i] < 0) continue;
      if (ent::Rd<uint32_t>(base + 0x10 + i * 8) != key) continue;
      const uint32_t idx = ent::Rd<uint32_t>(base + 0x14 + i * 8, 0xFFFFFFFF);
      if (idx < count) return ent::RdPtr(table + idx * 8ull);
    }
  }
  return 0;
}

// ---- handling fields -----------------------------------------------------------------------------
struct HField {
  const char* id;
  uint32_t key, off;
  float vmin, vmax, wmin, wmax;   // stock must be in [vmin,vmax]; our value is clamped to [wmin,wmax]
  // state for the current vehicle
  uintptr_t addr = 0;
  float stock = 0, mine = 0;
  bool active = false, failed = false, logged = false;
};
HField F_mass{"veh.hdl.mass", kKeyBody, 0x8, 50.f, 200000.f, 100.f, 250000.f};
HField F_slide{"veh.hdl.slide", kKeyCar, 0x108, 0.01f, 20.f, 0.f, 12.f};
HField F_hbrake{"veh.hdl.handbrake", kKeyCar, 0xCC, 0.01f, 50.f, 0.05f, 40.f};
HField F_steer{"veh.hdl.steer", kKeyCar, 0x8, 0.1f, 1.5f, 0.15f, 1.35f};
HField F_drive{"veh.drivetrain", kKeyCar, 0x64, -0.01f, 1.01f, 0.f, 1.f};
HField F_def0{"veh.deform", kKeyDamage, 0x8, 0.0001f, 100.f, 0.f, 1000.f};
HField F_def1{"veh.deform", kKeyDamage, 0x10, 0.0001f, 100.f, 0.f, 1000.f};
HField F_def2{"veh.deform", kKeyDamage, 0x18, 0.0001f, 100.f, 0.f, 1000.f};
HField* const kFields[] = {&F_mass, &F_slide, &F_hbrake, &F_steer, &F_drive, &F_def0, &F_def1, &F_def2};

// Puts the stock value back if the field still holds ours.
void HRestore(HField& f) {
  if (f.active && f.addr) {
    const float cur = RdF(f.addr);
    if (Near(cur, f.mine)) {
      mem::Put<float>(f.addr, f.stock);
      Log("vehmods: %s restored %.3f -> %.3f", f.id, cur, f.stock);
    }
  }
  f.addr = 0; f.active = false; f.failed = false;
}

// want(stock) -> target; called only while the feature is on.
template <class Want>
void HApply(HField& f, uintptr_t veh, bool on, Want want) {
  if (!on) { if (f.active) HRestore(f); f.failed = false; return; }
  if (f.failed) return;
  if (!f.active) {
    const uintptr_t rec = Record(veh, f.key);
    const float stock = rec ? RdF(rec + f.off) : NAN;
    if (!rec || !(stock >= f.vmin && stock <= f.vmax)) {
      f.failed = true;
      Log("vehmods: %s no usable handling value (record %p, value %.3f) - skipped", f.id, (void*)rec, stock);
      return;
    }
    f.addr = rec + f.off; f.stock = stock; f.mine = stock; f.active = true;
  }
  const float cur = RdF(f.addr);
  if (!Near(cur, f.mine)) {   // the game rewrote it: let it be
    Log("vehmods: %s changed by the game (%.3f, ours %.3f) - stopped", f.id, cur, f.mine);
    f.active = false; f.failed = true; f.addr = 0;
    return;
  }
  const float target = std::clamp(want(f.stock), f.wmin, f.wmax);
  if (Near(cur, target)) return;
  if (mem::Put<float>(f.addr, target)) {
    if (!f.logged) { Log("vehmods: %s %.3f -> %.3f", f.id, cur, target); f.logged = true; }
    f.mine = target;
  } else {
    f.failed = true; f.active = false; f.addr = 0;
  }
}

// ---- wheels ---------------------------------------------------------------------------------------
struct Wheel {
  uintptr_t w = 0;
  float r1098 = 0, r109C = 0, w1090 = 0, w129C = 0, spacer = 0, camber = 0;
  bool size = false, width = false, sp = false, cb = false;
};
struct Strut { uintptr_t s = 0; float h48 = 0, f30 = 0, f3C = 0; bool on = false; };

struct Applied {
  Handle veh;
  uintptr_t ent = 0;
  uint32_t id = 0;
  // natives
  float top = 0, drag = 1.f, lmul = 1.f, wet = -1, mud = -1, wear = -1;
  bool clear = false, drift = false, lcol = false, tint = false;
  uint64_t tTop = 0, tDrag = 0, tClear = 0, tDrift = 0, tLcol = 0, tLmul = 0, tTint = 0, tSurf = 0, tMem = 0;
  int lastL[3] = {-1, -1, -1}, lastT[3] = {-1, -1, -1};
  uint32_t extras = 0;
  // wheels & struts
  Wheel wheels[kMaxWheels]; int nWheels = 0; bool wheelsRead = false;
  Strut struts[kMaxWheels]; int nStruts = 0; bool strutsRead = false;
  bool logSize = false, logWidth = false, logSp = false, logCb = false, logRide = false;
  // bulletproof tyres
  bool bp = false; uintptr_t bpComp = 0; uint32_t bpCompOld = 0;
  uintptr_t bpW[kMaxWheels] = {}; uint32_t bpOld[kMaxWheels] = {}; int nBp = 0;
} A;

bool SameEnt() { return A.ent && A.id && ent::Id(A.ent) == A.id; }

uintptr_t WheelComp(uintptr_t veh) {
  const uintptr_t wc = ent::Component(veh, kCompWheels);
  if (!wc || (ent::Rd<uintptr_t>(wc + 8) & ~uintptr_t(0xF)) != veh) return 0;
  return wc;
}

void ReadWheels(uintptr_t veh) {
  A.wheelsRead = true; A.nWheels = 0;
  const uintptr_t wc = WheelComp(veh);
  if (!wc) return;
  const int n = std::clamp(ent::Rd<int32_t>(wc + 0x94), 0, kMaxWheels);
  const uintptr_t arr = ent::RdPtr(wc + 0x98);
  if (!arr) return;
  uint8_t probe;
  for (int i = 0; i < n; ++i) {
    const uintptr_t w = ent::RdPtr(arr + i * 8ull);
    if (!w || !mem::Read(w + 0x12BF, &probe, 1)) continue;
    Wheel& x = A.wheels[A.nWheels++];
    x = Wheel{};
    x.w = w;
    x.r1098 = RdF(w + 0x1098); x.r109C = RdF(w + 0x109C);
    x.w1090 = RdF(w + 0x1090); x.w129C = RdF(w + 0x129C);
    x.spacer = RdF(w + 0x12B4); x.camber = RdF(w + 0x12A8);
  }
  Log("vehmods: %d wheels found", A.nWheels);
}

void ReadStruts(uintptr_t veh) {
  A.strutsRead = true; A.nStruts = 0;
  const uintptr_t wc = WheelComp(veh);
  if (!wc) return;
  const int n = ent::Rd<int32_t>(wc + 0x64);
  const uintptr_t arr = ent::RdPtr(wc + 0x68);
  if (n < 2 || n > kMaxWheels || !arr) return;
  for (int i = 0; i < n; ++i) {
    const uintptr_t s = ent::RdPtr(arr + i * 8ull);
    if (!s) continue;
    Strut& x = A.struts[A.nStruts++];
    x = Strut{};
    x.s = s; x.h48 = RdF(s + 0x48); x.f30 = RdF(s + 0x30); x.f3C = RdF(s + 0x3C);
    if (!std::isfinite(x.h48) || std::fabs(x.h48) > 10.f) --A.nStruts;
  }
}

bool SaneScale(float stock) { return std::isfinite(stock) && stock > 0.01f && stock < 10.f; }

void WheelsRestore(bool size, bool width, bool sp, bool cb) {
  for (int i = 0; i < A.nWheels; ++i) {
    Wheel& x = A.wheels[i];
    if (size && x.size) { CallFF(R.fSize, x.w, x.r1098, x.r109C); x.size = false; }
    if (width && x.width) { CallFB(R.fWidth, x.w, x.w1090, true); mem::Put<float>(x.w + 0x129C, x.w129C); x.width = false; }
    if (sp && x.sp) { CallF(R.fSpacer, x.w, x.spacer); x.sp = false; }
    if (cb && x.cb) { CallF(R.fCamber, x.w, x.camber); x.cb = false; }
  }
}

void WheelsApply(uintptr_t veh) {
  const bool wantSize = g_wSize && R.fSize, wantWidth = g_wWidth && R.fWidth,
             wantSp = g_wSpacer && R.fSpacer, wantCb = g_wCamber && R.fCamber;
  // undo what is no longer wanted
  WheelsRestore(!wantSize, !wantWidth, !wantSp, !wantCb);
  if (!wantSize && !wantWidth && !wantSp && !wantCb) return;
  if (!A.wheelsRead) ReadWheels(veh);
  const float sz = std::clamp(g_wSizeMul, 0.5f, 2.5f), wd = std::clamp(g_wWidthMul, 0.5f, 2.5f);
  const float sp = std::clamp(g_wSpacerM, -0.25f, 0.5f);
  const float cb = std::clamp(g_wCamberDeg, -35.f, 20.f) * kDegToRad;
  for (int i = 0; i < A.nWheels; ++i) {
    Wheel& x = A.wheels[i];
    if (wantSize && SaneScale(x.r1098)) {
      const float want = x.r1098 * sz, cur = RdF(x.w + 0x1290);
      if (!Near(cur, want)) {
        if (CallFF(R.fSize, x.w, want, x.r109C * sz)) {
          x.size = true;
          if (!A.logSize) { Log("vehmods: whl.size radius %.3f -> %.3f", cur, want); A.logSize = true; }
        }
      }
    }
    if (wantWidth && SaneScale(x.w1090)) {
      const float want = x.w1090 * wd, cur = RdF(x.w + 0x1298);
      if (!Near(cur, want)) {
        if (CallFB(R.fWidth, x.w, want, true)) {
          x.width = true;
          if (!A.logWidth) { Log("vehmods: whl.width %.3f -> %.3f", cur, want); A.logWidth = true; }
        }
      }
    }
    if (wantSp && std::isfinite(x.spacer)) {
      const float cur = RdF(x.w + 0x12B4);
      if (!Near(cur, sp)) {
        if (CallF(R.fSpacer, x.w, sp)) {
          x.sp = true;
          if (!A.logSp) { Log("vehmods: whl.spacer %.3f -> %.3f", cur, sp); A.logSp = true; }
        }
      }
    }
    if (wantCb && std::isfinite(x.camber)) {
      const float cur = RdF(x.w + 0x12A8);
      if (!Near(cur, cb)) {
        if (CallF(R.fCamber, x.w, cb)) {
          x.cb = true;
          if (!A.logCb) { Log("vehmods: whl.camber %.3f -> %.3f rad", cur, cb); A.logCb = true; }
        }
      }
    }
  }
}

void StrutsRestore() {
  for (int i = 0; i < A.nStruts; ++i) {
    Strut& x = A.struts[i];
    if (!x.on) continue;
    CallF(R.fStrut, x.s, x.h48);
    mem::Put<float>(x.s + 0x30, x.f30);
    mem::Put<float>(x.s + 0x3C, x.f3C);
    x.on = false;
  }
}

void StrutsApply(uintptr_t veh) {
  if (!(g_ride && R.fStrut)) { StrutsRestore(); return; }
  if (!A.strutsRead) ReadStruts(veh);
  const float off = std::clamp(g_rideM, -0.25f, 0.5f);
  for (int i = 0; i < A.nStruts; ++i) {
    Strut& x = A.struts[i];
    const float want = x.h48 + off, cur = RdF(x.s + 0x48);
    if (Near(cur, want)) continue;
    if (CallF(R.fStrut, x.s, want)) {
      x.on = true;
      if (!A.logRide) { Log("vehmods: veh.hdl.rideheight strut %.3f -> %.3f", cur, want); A.logRide = true; }
    }
  }
}

// ---- bulletproof tyres ---------------------------------------------------------------------------
void BpRestore() {
  if (!A.bp) return;
  if (A.bpComp && !(A.bpCompOld & 0x20)) {
    const uint32_t cur = ent::Rd<uint32_t>(A.bpComp + 0x10);
    mem::Put<uint32_t>(A.bpComp + 0x10, cur & ~0x20u);
  }
  for (int i = 0; i < A.nBp; ++i) {
    if (A.bpOld[i] & (1u << 17)) continue;
    const uint32_t cur = ent::Rd<uint32_t>(A.bpW[i] + 0x1198);
    mem::Put<uint32_t>(A.bpW[i] + 0x1198, cur & ~(1u << 17));
  }
  Log("vehmods: veh.tyres.bp restored");
  A.bp = false; A.bpComp = 0; A.nBp = 0;
}

void BpApply(uintptr_t veh) {
  if (!g_bp) { BpRestore(); return; }
  const uintptr_t wc = WheelComp(veh);
  if (!wc) return;
  if (!A.bp) {
    A.bpComp = wc;
    A.bpCompOld = ent::Rd<uint32_t>(wc + 0x10);
    A.nBp = 0;
    const int n = std::clamp(ent::Rd<int32_t>(wc + 0x94), 0, kMaxWheels);
    const uintptr_t arr = ent::RdPtr(wc + 0x98);
    for (int i = 0; arr && i < n; ++i) {
      const uintptr_t w = ent::RdPtr(arr + i * 8ull);
      if (!w || ent::Rd<uintptr_t>(w + 0x1160) != veh) continue;
      A.bpW[A.nBp] = w;
      A.bpOld[A.nBp] = ent::Rd<uint32_t>(w + 0x1198);
      ++A.nBp;
    }
    A.bp = true;
    Log("vehmods: veh.tyres.bp flags 0x%X -> 0x%X, %d wheels", A.bpCompOld, A.bpCompOld | 0x20, A.nBp);
  }
  const uint32_t cf = ent::Rd<uint32_t>(wc + 0x10);
  if (!(cf & 0x20)) mem::Put<uint32_t>(wc + 0x10, cf | 0x20);
  for (int i = 0; i < A.nBp; ++i) {
    const uint32_t f = ent::Rd<uint32_t>(A.bpW[i] + 0x1198);
    if (!(f & (1u << 17))) mem::Put<uint32_t>(A.bpW[i] + 0x1198, f | (1u << 17));
  }
}

// ---- colours ---------------------------------------------------------------------------------------
struct Rgb { int r, g, b; };
constexpr Rgb kColours[] = {{255, 255, 255}, {255, 20, 20},  {255, 120, 0},  {255, 230, 0},  {20, 255, 40},
                            {0, 230, 255},   {30, 80, 255},  {150, 40, 255}, {255, 60, 190}, {160, 255, 0}};
constexpr int kNumColours = (int)(sizeof(kColours) / sizeof(kColours[0]));

Rgb Rainbow(uint64_t now, float speed) {
  const float h = std::fmod(now * 0.001f * speed, 1.f) * 6.f;
  const int i = (int)h;
  const float f = h - i, q = 1.f - f;
  float r = 0, g = 0, b = 0;
  switch (i % 6) {
    case 0: r = 1; g = f; break;
    case 1: r = q; g = 1; break;
    case 2: g = 1; b = f; break;
    case 3: g = q; b = 1; break;
    case 4: r = f; b = 1; break;
    default: r = 1; b = q; break;
  }
  return {(int)(r * 255), (int)(g * 255), (int)(b * 255)};
}
Rgb Pick(int idx, bool rainbow, uint64_t now) {
  return rainbow ? Rainbow(now, 0.25f) : kColours[std::clamp(idx, 0, kNumColours - 1)];
}

bool Due(uint64_t& last, uint64_t now, uint64_t period) {
  if (now - last < period) return false;
  last = now;
  return true;
}

// ---- release ----------------------------------------------------------------------------------------
void Release() {
  const Handle v = A.veh;
  const bool same = SameEnt();
  for (HField* f : kFields) HRestore(*f), f->logged = false;
  if (same) {
    WheelsRestore(true, true, true, true);
    StrutsRestore();
    BpRestore();
  }
  if (v.Valid()) {
    if (A.top != 0) native::Call(N::TOP_SPEED_PCT, v, 0.0f);
    if (A.clear) native::Call(N::GROUND_CLEARANCE, v, false);
    if (A.drift) native::Call(N::REDUCE_GRIP, v, false);
    if (A.lcol) native::Call(N::LIGHTS_COLOUR, v, 255, 255, 255);
    if (A.lmul != 1.f) native::Call(N::LIGHTS_MULT, v, 1.0f);
    if (A.tint) native::Call(N::ENTITY_TINT, v, 255, 255, 255);
    if (A.wet >= 0) native::Call(N::SET_WET, v, 0.0f);
    if (A.mud >= 0) native::Call(N::SET_MUD, v, 0.0f);
    if (A.wear >= 0) native::Call(N::SET_WEAR, v, 0.0f);
    for (int i = 0; i < 15; ++i)
      if (A.extras & (1u << i)) native::Call(N::SET_EXTRA, v, i, false);
  }
  // Air drag is not tied to a vehicle handle: put it back whenever we changed it.
  if (A.drag != 1.f && R.drag) native::Call(N::AIR_DRAG, 0, 1.0f);
  A = Applied{};
}

// Applies a surface level (percent, or off) through one of the wet/mud/wear natives.
void Surface(Handle v, bool route, bool on, float pct, float& have, uint64_t hash) {
  if (!route) return;
  if (on) {
    const float want = std::clamp(pct, 0.f, 100.f);
    if (have < 0 || std::fabs(want - have) > 0.5f) {
      native::Call(hash, v, want * 0.01f);
      have = want;
    }
  } else if (have >= 0) {
    native::Call(hash, v, 0.0f);
    have = -1;
  }
}

void Tick() {
  Prove();
  if (!R.proved) return;
  const world::Snapshot s = world::Snap();
  const Handle v = (s.valid && s.inVehicle) ? s.veh : Handle{};
  if (v != A.veh) {
    if (A.veh.Valid()) Release();
    A.veh = v;
    if (v.Valid()) { A.ent = VehEnt(); A.id = A.ent ? ent::Id(A.ent) : 0; }
  }
  if (!v.Valid()) return;
  const uint64_t now = NowMs();
  if (!A.ent) { A.ent = VehEnt(); A.id = A.ent ? ent::Id(A.ent) : 0; }
  const uintptr_t ve = SameEnt() ? A.ent : 0;

  // ---- handling memory, wheels, struts, tyres (4x a second) ----
  if (ve && Due(A.tMem, now, 250)) {
    HApply(F_mass, ve, g_mass, [](float st) { return st * std::clamp(g_massMul, 0.2f, 5.f); });
    HApply(F_slide, ve, g_slide, [](float st) { return st * std::clamp(g_slideMul, 0.f, 5.f); });
    HApply(F_hbrake, ve, g_hbrake, [](float st) { return st * std::clamp(g_hbrakeMul, 0.2f, 5.f); });
    HApply(F_steer, ve, g_steer, [](float st) { return st * std::clamp(g_steerMul, 0.5f, 2.5f); });
    static constexpr float kBias[] = {0.f, 0.f, 0.5f, 1.f};   // stock, RWD, AWD, FWD
    HApply(F_drive, ve, g_drive > 0, [](float) { return kBias[std::clamp(g_drive, 0, 3)]; });
    for (HField* f : {&F_def0, &F_def1, &F_def2})
      HApply(*f, ve, g_deform, [](float st) { return st * std::clamp(g_deformMul, 0.f, 10.f); });
    WheelsApply(ve);
    StrutsApply(ve);
    BpApply(ve);
  }

  // ---- natives ----
  if (R.top) {
    const float top = g_top ? std::clamp(g_topPct, -50.f, 100.f) : 0.f;
    if (top != A.top || (top != 0 && Due(A.tTop, now, 2000))) {
      if (top != A.top) Log("vehmods: veh.hdl.topspeed %.0f%% -> %.0f%%", A.top, top);
      native::Call(N::TOP_SPEED_PCT, v, top);
      A.top = top;
    }
  }
  if (R.drag) {
    const float d = g_drag ? std::clamp(g_dragMul, 1.f, 15.f) : 1.f;
    if (d != A.drag || (d != 1.f && Due(A.tDrag, now, 2000))) {
      if (d != A.drag) Log("vehmods: veh.hdl.airdrag %.1f -> %.1f", A.drag, d);
      native::Call(N::AIR_DRAG, 0, d);
      A.drag = d;
    }
  }
  if (R.clear && (g_clear != A.clear || (g_clear && Due(A.tClear, now, 3000)))) {
    native::Call(N::GROUND_CLEARANCE, v, g_clear);
    A.clear = g_clear;
  }
  if (R.drift && (g_drift != A.drift || (g_drift && Due(A.tDrift, now, 3000)))) {
    native::Call(N::REDUCE_GRIP, v, g_drift);
    A.drift = g_drift;
  }
  if (R.lcol) {
    if (g_lrgb) {
      const Rgb c = Pick(g_lrgbCol, g_lrgbRb, now);
      const bool changed = c.r != A.lastL[0] || c.g != A.lastL[1] || c.b != A.lastL[2];
      if ((changed && (g_lrgbRb ? Due(A.tLcol, now, 80) : true)) || Due(A.tLcol, now, 2000)) {
        native::Call(N::LIGHTS_COLOUR, v, c.r, c.g, c.b);
        A.lastL[0] = c.r; A.lastL[1] = c.g; A.lastL[2] = c.b;
        A.lcol = true;
      }
    } else if (A.lcol) {
      native::Call(N::LIGHTS_COLOUR, v, 255, 255, 255);
      A.lcol = false; A.lastL[0] = A.lastL[1] = A.lastL[2] = -1;
    }
  }
  if (R.lmul) {
    const float m = g_lint ? std::clamp(g_lintMul, 0.f, 10.f) : 1.f;
    if (m != A.lmul || (m != 1.f && Due(A.tLmul, now, 2000))) {
      native::Call(N::LIGHTS_MULT, v, m);
      A.lmul = m;
    }
  }
  if (R.tint) {
    if (g_tint) {
      const Rgb c = Pick(g_tintCol, g_tintRb, now);
      const bool changed = c.r != A.lastT[0] || c.g != A.lastT[1] || c.b != A.lastT[2];
      if ((changed && (g_tintRb ? Due(A.tTint, now, 80) : true)) || Due(A.tTint, now, 2000)) {
        native::Call(N::ENTITY_TINT, v, c.r, c.g, c.b);
        A.lastT[0] = c.r; A.lastT[1] = c.g; A.lastT[2] = c.b;
        A.tint = true;
      }
    } else if (A.tint) {
      native::Call(N::ENTITY_TINT, v, 255, 255, 255);
      A.tint = false; A.lastT[0] = A.lastT[1] = A.lastT[2] = -1;
    }
  }
  if (Due(A.tSurf, now, 500)) {
    Surface(v, R.wet, g_wet, g_wetPct, A.wet, N::SET_WET);
    Surface(v, R.mud, g_mud, g_mudPct, A.mud, N::SET_MUD);
    Surface(v, R.wear, g_wear, g_wearPct, A.wear, N::SET_WEAR);
  }

  // ---- neon underglow: three lights under the body, every tick ----
  if (g_neon && R.light) {
    Vec3 fwd, up{0, 0, 1};
    bool haveMat = false;
    if (ve) {
      float m[8];
      if (mem::Read(ve + 0x50, m, sizeof(m))) {
        const Vec3 f{m[0], m[1], m[2]}, u{m[4], m[5], m[6]};
        const float lf = f.Len(), lu = u.Len();
        if (std::isfinite(lf) && std::isfinite(lu) && lf > 0.5f && lf < 2.f && lu > 0.5f && lu < 2.f) {
          fwd = f * (1.f / lf); up = u * (1.f / lu); haveMat = true;
        }
      }
    }
    if (!haveMat) fwd = world::Forward(v);
    const Vec3 base = world::Coords(v) - up * 0.36f;
    const Rgb c = Pick(g_neonCol, g_neonRb, now);
    for (float k : {0.f, 1.15f, -1.15f})
      native::Call(N::DRAW_LIGHT, base + fwd * k, c.r, c.g, c.b, 5.2f, 3.4f);
  }

  // ---- downforce: extra downward push while all wheels touch the road ----
  if (g_down && R.onWheels) {
    const float speed = s.vel.Len();
    if (speed > 5.f && native::Call<bool>(N::ON_ALL_WHEELS, v)) {
      Vec3 vel = s.vel;
      vel.z -= 0.003f * speed * std::clamp(g_downMul, 0.5f, 3.f);
      world::SetVelocity(v, vel);
    }
  }
}

void WithVehicle(std::function<void(Handle)> fn) {
  script::Run([fn = std::move(fn)] {
    Handle v = world::PlayerVehicle();
    if (!v.Valid()) { ui::NotifyKey("vmod.msg.need"); return; }
    fn(v);
  });
}
}  // namespace

CPV_GROUP(VehicleMods, 34) {
  i18n::Add(kStrings);
  auto& tab = ui::Tab("vehicle");
  auto when = [](bool Routes::*flag) { return [flag] { return game::Ready() && R.proved && R.*flag; }; };
  auto whenFn = [](uintptr_t Routes::*fn) { return [fn] { return game::Ready() && R.proved && R.*fn != 0; }; };
  auto hmem = [] { return game::Ready() && R.proved && R.handling; };
  std::vector<std::string> colours;
  for (int i = 0; i < kNumColours; ++i) colours.push_back("vmod.c." + std::to_string(i));
  const char* U = "common.unavailable";

  // ---- Handling lab ------------------------------------------------------------------------------
  auto& h = tab.Sub("veh.x.handling");
  h.Separator("vmod.sec.engine");
  h.ToggleFloat("veh.hdl.topspeed", &g_top, &g_topPct, -50.f, 100.f, 5.f, "%+.0f%%").When(when(&Routes::top), U);
  h.ToggleFloat("veh.hdl.airdrag", &g_drag, &g_dragMul, 1.f, 15.f, 1.f, "x%.0f").When(when(&Routes::drag), U);
  h.ToggleFloat("veh.hdl.mass", &g_mass, &g_massMul, 0.2f, 5.f, 0.1f, "x%.1f").When(hmem, U).NoSave();
  h.Choice("veh.drivetrain", &g_drive, {"vmod.dt.0", "vmod.dt.1", "vmod.dt.2", "vmod.dt.3"}).When(hmem, U).NoSave();
  h.Separator("vmod.sec.grip");
  h.ToggleFloat("veh.downforce", &g_down, &g_downMul, 0.5f, 3.f, 0.25f, "x%.2f").When(when(&Routes::onWheels), U);
  h.Toggle("veh.drift", &g_drift).When(when(&Routes::drift), U);
  h.ToggleFloat("veh.hdl.slide", &g_slide, &g_slideMul, 0.f, 5.f, 0.1f, "x%.1f").When(hmem, U).NoSave();
  h.ToggleFloat("veh.hdl.handbrake", &g_hbrake, &g_hbrakeMul, 0.2f, 5.f, 0.1f, "x%.1f").When(hmem, U).NoSave();
  h.ToggleFloat("veh.hdl.steer", &g_steer, &g_steerMul, 0.5f, 2.5f, 0.1f, "x%.1f").When(hmem, U).NoSave();
  h.Toggle("veh.hdl.clearance", &g_clear).When(when(&Routes::clear), U);
  h.Separator("vmod.sec.body");
  h.ToggleFloat("veh.deform", &g_deform, &g_deformMul, 0.f, 10.f, 0.5f, "x%.1f").When(hmem, U).NoSave();
  h.Action("veh.hdl.reset", [] {
    g_top = g_drag = g_mass = g_down = g_drift = g_slide = g_hbrake = g_steer = g_clear = g_deform = false;
    g_drive = 0;
  });

  // ---- Wheels & stance ---------------------------------------------------------------------------
  auto& w = tab.Sub("veh.x.wheels");
  w.Separator("vmod.sec.wheels");
  w.ToggleFloat("whl.size", &g_wSize, &g_wSizeMul, 0.5f, 2.5f, 0.05f, "x%.2f").When(whenFn(&Routes::fSize), U).NoSave();
  w.ToggleFloat("whl.width", &g_wWidth, &g_wWidthMul, 0.5f, 2.5f, 0.05f, "x%.2f").When(whenFn(&Routes::fWidth), U).NoSave();
  w.ToggleFloat("whl.spacer", &g_wSpacer, &g_wSpacerM, -0.25f, 0.5f, 0.01f, "%+.2f m").When(whenFn(&Routes::fSpacer), U).NoSave();
  w.ToggleFloat("whl.camber", &g_wCamber, &g_wCamberDeg, -35.f, 20.f, 1.f, "%+.0f deg").When(whenFn(&Routes::fCamber), U).NoSave();
  w.ToggleFloat("veh.hdl.rideheight", &g_ride, &g_rideM, -0.25f, 0.5f, 0.01f, "%+.2f m").When(whenFn(&Routes::fStrut), U).NoSave();
  w.Action("whl.reset", [] { g_wSize = g_wWidth = g_wSpacer = g_wCamber = g_ride = false; });
  // Tyres live with the driving aids (Vehicle > Driving aids).
  auto& d = tab.Sub("veh.x.drive");
  d.Separator("vmod.sec.tyres");
  d.Toggle("veh.tyres.bp", &g_bp).When(hmem, U).NoSave();
  d.Action("veh.tyres.fix", [] {
    WithVehicle([](Handle v) { native::Call<bool>(N::FIX_TYRES, v); ui::NotifyKey("vmod.msg.tyres"); });
  }).When(when(&Routes::fix), U);

  // ---- Lights, neon & finish ---------------------------------------------------------------------
  auto& l = tab.Sub("veh.x.look");
  l.Separator("vmod.sec.neon");
  l.Toggle("veh.neon.on", &g_neon).When(when(&Routes::light), U);
  l.Choice("veh.neon.col", &g_neonCol, colours).When(when(&Routes::light), U);
  l.Toggle("veh.neon.rainbow", &g_neonRb).When(when(&Routes::light), U);
  l.Separator("vmod.sec.lights");
  l.Toggle("veh.lights.rgb.on", &g_lrgb).When(when(&Routes::lcol), U);
  l.Choice("veh.lights.rgb.col", &g_lrgbCol, colours).When(when(&Routes::lcol), U);
  l.Toggle("veh.lights.rgb.rainbow", &g_lrgbRb).When(when(&Routes::lcol), U);
  l.ToggleFloat("veh.lights.int", &g_lint, &g_lintMul, 0.f, 10.f, 0.5f, "x%.1f").When(when(&Routes::lmul), U);
  l.Separator("vmod.sec.tint");
  l.Toggle("veh.tint.on", &g_tint).When(when(&Routes::tint), U);
  l.Choice("veh.tint.col", &g_tintCol, colours).When(when(&Routes::tint), U);
  l.Toggle("veh.tint.rainbow", &g_tintRb).When(when(&Routes::tint), U);
  l.Separator("vmod.sec.surface");
  l.ToggleFloat("veh.wet", &g_wet, &g_wetPct, 0.f, 100.f, 10.f, "%.0f%%").When(when(&Routes::wet), U);
  l.ToggleFloat("veh.mud", &g_mud, &g_mudPct, 0.f, 100.f, 10.f, "%.0f%%").When(when(&Routes::mud), U);
  l.ToggleFloat("veh.wear", &g_wear, &g_wearPct, 0.f, 100.f, 10.f, "%.0f%%").When(when(&Routes::wear), U);
  l.Separator("vmod.sec.extras");
  l.Int("veh.extra.idx", &g_extraIdx, 0, 14).When(when(&Routes::extra), U).NoSave();
  l.Action("veh.extra.toggle", [] {
    const int idx = std::clamp(g_extraIdx, 0, 14);
    script::Run([idx] {
      const Handle v = world::PlayerVehicle();
      if (!v.Valid()) { ui::NotifyKey("vmod.msg.need"); return; }
      if (v != A.veh) return;   // the tick has not picked this vehicle up yet
      const uint32_t bit = 1u << idx;
      const bool disable = !(A.extras & bit);
      native::Call(N::SET_EXTRA, v, idx, disable);
      A.extras ^= bit;
      Log("vehmods: veh.extra %d -> %s", idx, disable ? "off" : "on");
      ui::NotifyKey("vmod.msg.extra", idx);
    });
  }).When(when(&Routes::extra), U);

  script::Every("veh.mods", &Tick);
  features::OnShutdown([] { script::RunSync(&Release, 800); });
}
