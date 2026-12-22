// cpVICE - Movement tab (noclip, super jump, air jump, water) and extra teleports
// (crosshair, my car, bring my car, auto waypoint, clipboard coordinates).
//
// Everything is proven against game 1.0.2.1 (docs/features/movement.md):
//  * Camera: read from the render viewport the game's own "camera forward plane" helper
//    (RVA 0x7F0FF0) reads. The helper is byte-proven and the two globals it uses (viewport
//    index, viewport array) are taken from its rip-relative operands.
//  * Raycast: the game's asynchronous shape-test natives (start + poll), layouts read from the
//    handlers. Polled from our tick, never waited on.
//  * Water: the water-height native and the in-water native, layouts read from the handlers.
//  * Collision: the entity-collision native (Handle, bool, bool), handler read.
//  * Velocity / coords / freeze / ground / waypoint come from world:: (core).
//
// Shared helpers that other groups could reuse are in the anonymous namespace below:
// CamRead() (camera position + forward), RayStart()/PollRays() (async raycast).
#include "../features.hpp"
#include "../../render/input.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>

using namespace cpv;

namespace {
namespace N {
// (Vec3 from, Vec3 to, int flags, Handle ignore, int options) -> int probe (0/-1 = refused)
constexpr uint64_t SHAPETEST_START = 0xC22B06F181160A27;
// (int probe, int* hit, Vec3* end, Vec3* normal, Handle* entity, bool) -> u32 0 gone, 1 pending, 2 ready
constexpr uint64_t SHAPETEST_RESULT = 0xAEF704E212175383;
// (Vec3 at, float* height) -> bool; water surface below the given point
constexpr uint64_t WATER_HEIGHT = 0xD77EC09603574DC0;
// (Handle) -> bool
constexpr uint64_t IN_WATER = 0x53BB98DC221A3EDA;
// (Handle, bool collide, bool keepPhysics)
constexpr uint64_t SET_COLLISION = 0xB7EC78A51FA7F137;
}  // namespace N

// Handler prologues read on 1.0.2.1 (lock call and rip displacements wildcarded).
constexpr const char* kProofStart =
    "56 57 48 83 EC 68 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "48 8D 54 24 50 48 8D 4C 24 40 4C 8D 4C 24 30 C5 F8 10 48 10 44 8B 40 20 44 8B 50 38";
constexpr const char* kProofResult =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "83 78 28 00 4C 8B 50 20 4C 8B 48 18 4C 8B 40 10 48 8B 50 08 8B 08";
constexpr const char* kProofWater =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "48 8D 4C 24 20 C5 F8 10 00 48 8B 50 10 C5 F8 29 01 E8";
constexpr const char* kProofInWater =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "48 8D 4C 24 20 C5 F8 10 00 C5 F8 29 01 E8";
constexpr const char* kProofCollision =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "48 8D 4C 24 20 83 78 18 00 C5 F8 10 00 41 0F 95 C0 83 78 10 00 C5 F8 29 01 0F 95 C2 E8";
// Game helper at RVA 0x7F0FF0: builds the camera's forward plane from the current viewport:
// normal = -viewport[idx].camMtx.c (+0xE0), d from the camera position (+0xF0).
constexpr uint32_t kCamPlaneRva = 0x7F0FF0;
constexpr const char* kProofCamPlane =
    "48 63 15 ?? ?? ?? ?? 48 89 C8 C4 E2 79 18 0D ?? ?? ?? ?? C5 F8 57 C0 48 69 CA 30 07 00 00 "
    "48 8D 15 ?? ?? ?? ?? C4 E3 79 0C 84 11 F0 00 00 00 07 C5 F0 57 94 11 E0 00 00 00 C5 F8 59 C2 "
    "C5 FB 7C C0 C5 FB 7C C0 C5 F8 57 C1 C4 E3 69 21 C0 30 C5 F8 29 00 C3";
constexpr uint32_t kViewportStride = 0x730, kCamBack = 0xE0, kCamPos = 0xF0;

// Shape-test flags the reference uses: 1 map, 2 vehicles, 0x10 objects.
constexpr int kRayFoot = 0x13, kRayVehicle = 0x11, kRayMap = 0x1;
constexpr int kRayOptions = 7;
// XInput button bits (XINPUT_GAMEPAD_*).
constexpr uint16_t kPadUp = 0x1, kPadDown = 0x2, kPadLeft = 0x4, kPadRight = 0x8, kPadR3 = 0x80,
                   kPadLB = 0x100, kPadRB = 0x200, kPadA = 0x1000;

// ---- proofs (lazily, any thread: only fault-safe reads) -----------------------------------
enum Proof { kCam, kRay, kWater, kColl, kProofCount };
std::atomic<int> g_proof[kProofCount];   // 0 unknown, 1 ok, 2 failed
uintptr_t g_camIdx = 0, g_camBase = 0;

bool CheckProof(Proof p) {
  int st = g_proof[p].load();
  if (st) return st == 1;
  if (!game::Ready()) return false;
  bool ok = false;
  switch (p) {
    case kCam: {
      uintptr_t fn = game::Rva(kCamPlaneRva);
      if (fn && mem::Match(fn, kProofCamPlane)) {
        g_camIdx = mem::RelTarget(fn, 3, 7);
        g_camBase = mem::RelTarget(fn + 0x1E, 3, 7);
        ok = game::InImage(g_camIdx) && game::InImage(g_camBase);
      }
      if (!ok) Log("movement: camera helper at RVA 0x%X does not match, camera features off", kCamPlaneRva);
      break;
    }
    case kRay:
      ok = native::Proven(N::SHAPETEST_START, kProofStart) && native::Proven(N::SHAPETEST_RESULT, kProofResult);
      break;
    case kWater:
      ok = native::Proven(N::WATER_HEIGHT, kProofWater) && native::Proven(N::IN_WATER, kProofInWater);
      break;
    case kColl:
      ok = native::Proven(N::SET_COLLISION, kProofCollision);
      break;
    default: break;
  }
  g_proof[p] = ok ? 1 : 2;
  return ok;
}

bool Finite(float v) { return std::isfinite(v); }
bool FiniteV(const Vec3& v) { return Finite(v.x) && Finite(v.y) && Finite(v.z); }

// ---- camera ----------------------------------------------------------------------------------
struct Cam { Vec3 pos, fwd; };
// Current rendered camera: position and unit forward. False if unreadable or implausible.
bool CamRead(Cam& out) {
  if (!CheckProof(kCam)) return false;
  int32_t idx = -1;
  if (!mem::Read(g_camIdx, &idx, 4) || idx < 0 || idx > 1) return false;
  float m[8] = {};
  if (!mem::Read(g_camBase + (uintptr_t)idx * kViewportStride + kCamBack, m, sizeof m)) return false;
  Vec3 back{m[0], m[1], m[2]}, pos{m[4], m[5], m[6]};
  if (!FiniteV(back) || !FiniteV(pos)) return false;
  float len = back.Len();
  if (len < 0.9f || len > 1.1f) return false;
  if (std::fabs(pos.x) > 30000.f || std::fabs(pos.y) > 30000.f || pos.z < -1000.f || pos.z > 10000.f) return false;
  out.pos = pos;
  out.fwd = back * (-1.f / len);
  return true;
}
// Horizontal camera forward (unit), or +Y when the camera is unreadable / looking straight down.
Vec3 CamFlatForward() {
  Cam c;
  if (CamRead(c)) {
    Vec3 f{c.fwd.x, c.fwd.y, 0};
    if (f.Len() > 0.05f) return f.Norm();
  }
  return {0, 1, 0};
}

// ---- async raycast (script thread only) ----------------------------------------------------------
using RayDone = std::function<void(bool hit, const Vec3& pos, const Vec3& normal)>;
struct Ray { int32_t probe; int ticks; RayDone done; };
std::vector<Ray> g_rays;

bool RayStart(const Vec3& a, const Vec3& b, int flags, Handle ignore, RayDone done) {
  if (!CheckProof(kRay)) return false;
  int32_t probe = native::Call<int32_t>(N::SHAPETEST_START, Vec3{a.x, a.y, a.z}, Vec3{b.x, b.y, b.z}, flags, ignore, kRayOptions);
  if (probe == 0 || probe == -1) return false;
  g_rays.push_back({probe, 0, std::move(done)});
  return true;
}
void PollRays() {
  for (size_t i = 0; i < g_rays.size();) {
    alignas(16) Vec3 end, nrm;
    alignas(16) Handle ent;
    int32_t hit = 0;
    uint32_t st = native::Call<uint32_t>(N::SHAPETEST_RESULT, g_rays[i].probe, &hit, &end, &nrm, &ent, false);
    if (st == 1 && ++g_rays[i].ticks < 90) { i++; continue; }
    RayDone done = std::move(g_rays[i].done);
    g_rays.erase(g_rays.begin() + i);
    bool ok = st == 2 && hit != 0 && FiniteV(end);
    if (done) done(ok, end, FiniteV(nrm) ? nrm : Vec3{0, 0, 1});
  }
}

// ---- water --------------------------------------------------------------------------------------
// Water surface at (x,y) below `from`. False if there is none.
bool WaterHeight(float x, float y, float from, float& h) {
  if (!CheckProof(kWater)) return false;
  float out = -99999.f;
  bool ok = (native::Call<uint64_t>(N::WATER_HEIGHT, Vec3{x, y, from}, &out) & 0xFF) != 0;
  if (!ok || !Finite(out) || out < -500.f || out > 3000.f) return false;
  h = out;
  return true;
}
bool InWater(Handle e) {
  return CheckProof(kWater) && (native::Call<uint64_t>(N::IN_WATER, e) & 0xFF) != 0;
}

// ---- strings ------------------------------------------------------------------------------------
CPV_STRINGS(kStrings) = {
    {"mv.sec.fly", "Flying", "Voo", "Vuelo"},
    {"mv.noclip", "Noclip", "Noclip", "Noclip"},
    {"mv.noclip.d", "Fly through walls where the camera looks: W A S D, Space up, Ctrl down, Shift faster (pad: D-pad, RB up, LB down, R3 faster).", "Voe através de paredes para onde a câmera olha: W A S D, Espaço sobe, Ctrl desce, Shift mais rápido (controle: direcional, RB sobe, LB desce, R3 mais rápido).", "Vuela a través de paredes hacia donde mira la cámara: W A S D, Espacio sube, Ctrl baja, Shift más rápido (mando: cruceta, RB sube, LB baja, R3 más rápido)."},
    {"mv.noclip.speed", "Noclip speed", "Velocidade do noclip", "Velocidad del noclip"},
    {"mv.noclip.speed.d", "Flying speed in metres per second (Shift multiplies it by 4).", "Velocidade de voo em metros por segundo (Shift multiplica por 4).", "Velocidad de vuelo en metros por segundo (Shift la multiplica por 4)."},
    {"mv.sec.jump", "Jumping", "Pulo", "Salto"},
    {"mv.jump", "Super jump", "Super pulo", "Súper salto"},
    {"mv.jump.d", "Jump higher: the number is the jump height in metres. Your fall is slowed so you land softly. On foot only.", "Pule mais alto: o número é a altura do pulo em metros. A queda é freada para você pousar suave. Só a pé.", "Salta más alto: el número es la altura del salto en metros. La caída se frena para que aterrices suave. Solo a pie."},
    {"mv.airjump", "Air jump", "Pulo no ar", "Salto en el aire"},
    {"mv.airjump.d", "Press Jump again in mid-air for an extra hop, up to 5 before you land. On foot only.", "Aperte Pular de novo no ar para mais um impulso, até 5 antes de pousar. Só a pé.", "Pulsa Saltar otra vez en el aire para un impulso extra, hasta 5 antes de aterrizar. Solo a pie."},
    {"mv.sec.water", "Water", "Água", "Agua"},
    {"mv.surface", "Swim to the surface", "Subir à superfície", "Subir a la superficie"},
    {"mv.surface.d", "Puts you straight on the water surface above you.", "Coloca você direto na superfície da água acima.", "Te pone directamente en la superficie del agua sobre ti."},
    {"mv.deepdive", "Dive 15 m deeper", "Mergulhar 15 m", "Bucear 15 m más"},
    {"mv.deepdive.d", "Drops you 15 m deeper while in water, stopping above the seabed.", "Leva você 15 m mais fundo na água, parando acima do fundo.", "Te baja 15 m más en el agua, parando sobre el fondo."},
    // teleport tab
    {"mv.tp.sec", "More ways to travel", "Outras formas de viajar", "Otras formas de viajar"},
    {"mv.tp.crosshair", "To crosshair", "Para a mira", "A la mira"},
    {"mv.tp.crosshair.d", "Teleports you to the spot in the middle of the screen. Aim at a wall and you land on the ground in front of it.", "Teleporta você para o ponto no centro da tela. Mire numa parede e você cai no chão em frente a ela.", "Te teletransporta al punto del centro de la pantalla. Apunta a una pared y caes en el suelo delante de ella."},
    {"mv.tp.mycar", "To my car", "Até meu carro", "A mi coche"},
    {"mv.tp.mycar.d", "Teleports you next to the last vehicle you used, if the game still has it.", "Teleporta você para perto do último veículo que usou, se o jogo ainda o tiver.", "Te teletransporta junto al último vehículo que usaste, si el juego aún lo tiene."},
    {"mv.tp.bringcar", "Bring my car", "Trazer meu carro", "Traer mi coche"},
    {"mv.tp.bringcar.d", "Moves the last vehicle you used a few metres in front of you. On foot only.", "Traz o último veículo que você usou para alguns metros à sua frente. Só a pé.", "Trae el último vehículo que usaste a unos metros delante de ti. Solo a pie."},
    {"mv.autotp.wp", "Auto-teleport to waypoint", "Teleporte automático ao marcador", "Teletransporte automático al marcador"},
    {"mv.autotp.wp.d", "Each time you place a new marker on the map, you are taken there.", "Sempre que você marca um novo ponto no mapa, é levado até lá.", "Cada vez que pones un marcador nuevo en el mapa, te lleva allí."},
    {"mv.tp.copy", "Copy my coordinates", "Copiar minhas coordenadas", "Copiar mis coordenadas"},
    {"mv.tp.copy.d", "Copies your position as \"x, y, z\" to the clipboard.", "Copia sua posição como \"x, y, z\" para a área de transferência.", "Copia tu posición como \"x, y, z\" al portapapeles."},
    {"mv.tp.coords", "To clipboard coordinates", "Para coordenadas copiadas", "A coordenadas copiadas"},
    {"mv.tp.coords.d", "Teleports to \"x, y, z\" copied to the clipboard. Without a height you land on the ground there.", "Teleporta para \"x, y, z\" copiado na área de transferência. Sem altura, você cai no chão do local.", "Te teletransporta a \"x, y, z\" copiado en el portapapeles. Sin altura, caes en el suelo de ese lugar."},
    // messages
    {"mv.msg.noped", "You are not in control of a character.", "Você não está controlando um personagem.", "No estás controlando a ningún personaje."},
    {"mv.msg.foot", "On foot only.", "Só a pé.", "Solo a pie."},
    {"mv.msg.nocam", "The camera can't be read right now.", "A câmera não pode ser lida agora.", "No se puede leer la cámara ahora."},
    {"mv.msg.behind", "Your character is behind the camera - turn around first.", "Seu personagem está atrás da câmera - vire primeiro.", "Tu personaje está detrás de la cámara: date la vuelta primero."},
    {"mv.msg.nohit", "Nothing to land on there.", "Não há onde pousar ali.", "No hay dónde aterrizar ahí."},
    {"mv.msg.busy", "Still working on the last request.", "Ainda processando o último pedido.", "Todavía procesando la última petición."},
    {"mv.msg.fail", "Couldn't find the ground there - you were put back.", "Não deu para achar o chão lá - você foi trazido de volta.", "No se encontró el suelo allí - se te devolvió."},
    {"mv.msg.nocar", "No vehicle to go to - drive one first.", "Nenhum veículo - dirija um primeiro.", "No hay vehículo - conduce uno primero."},
    {"mv.msg.incar", "You are already in it.", "Você já está nele.", "Ya estás en él."},
    {"mv.msg.carhere", "Your vehicle is here.", "Seu veículo está aqui.", "Tu vehículo está aquí."},
    {"mv.msg.nowater", "No water surface above you.", "Não há superfície de água acima de você.", "No hay superficie de agua sobre ti."},
    {"mv.msg.above", "You are already at the surface.", "Você já está na superfície.", "Ya estás en la superficie."},
    {"mv.msg.surfaced", "Surfaced (%.1f m up).", "Na superfície (%.1f m acima).", "En la superficie (%.1f m arriba)."},
    {"mv.msg.notwater", "Get in the water first.", "Entre na água primeiro.", "Métete en el agua primero."},
    {"mv.msg.seabed", "Already near the bottom.", "Já está perto do fundo.", "Ya estás cerca del fondo."},
    {"mv.msg.dived", "Dived %.1f m deeper.", "Mergulhou %.1f m.", "Buceaste %.1f m más."},
    {"mv.msg.copied", "Copied: %s", "Copiado: %s", "Copiado: %s"},
    {"mv.msg.badclip", "Copy coordinates like \"100.5, -2300, 30\" first.", "Copie coordenadas como \"100.5, -2300, 30\" primeiro.", "Copia coordenadas como \"100.5, -2300, 30\" primero."},
    {"mv.msg.going", "Teleporting to %.0f, %.0f", "Teleportando para %.0f, %.0f", "Teletransportando a %.0f, %.0f"},
    {"mv.msg.clipfail", "Couldn't use the clipboard.", "Não foi possível usar a área de transferência.", "No se pudo usar el portapapeles."},
    {"mv.msg.noclipoff", "Noclip stopped: %s", "Noclip parado: %s", "Noclip detenido: %s"},
    {"mv.msg.why.cam", "the camera can't be read.", "a câmera não pode ser lida.", "no se puede leer la cámara."},
};

// ---- settings (menu thread writes, script thread reads) ------------------------------------------
bool g_noclip = false;
float g_noclipSpeed = 12.f;
bool g_jump = false;
float g_jumpHeight = 4.f;
bool g_airJump = false;
bool g_autoWp = false;

// ---- script-thread state ----------------------------------------------------------------------------
struct Noclip {
  bool active = false;
  Handle ped, mover;
  bool moverIsVeh = false;
  Vec3 pos;
  uint64_t last = 0;
} NC;

struct Jump {
  bool prevKey = false;
  uint64_t armed = 0;      // super jump: jump key pressed while on the ground
  bool boosted = false;    // super jump: boost applied, slowing the fall
  uint64_t boostAt = 0, calmSince = 0;
  int hops = 0;            // air jumps used since the last landing
  uint64_t lastHop = 0;
} J;

struct AutoWp {
  bool armed = false;      // a baseline waypoint has been read since enabling
  bool had = false;
  Vec3 last;
  uint64_t lastCheck = 0;
} AW;

bool g_busy = false;       // a crosshair teleport is waiting for its rays

// Height of the entity origin above the ground under it (large when unknown).
float AboveGround(const Vec3& p) {
  float gz = 0;
  if (!world::GroundZ({p.x, p.y, p.z + 0.5f}, gz)) return 999.f;
  return p.z - gz;
}

bool PadDown(uint16_t mask) {
  input::Pad p = input::PadState();
  return p.connected && (p.buttons & mask);
}
bool JumpKey() { return input::GameFocused() && (input::Down(VK_SPACE) || PadDown(kPadA)); }

// ---- noclip -------------------------------------------------------------------------------------------
void NoclipRelease() {
  if (!NC.active) return;
  if (NC.mover.Valid()) {
    world::Freeze(NC.mover, false);
    if (CheckProof(kColl)) native::Call(N::SET_COLLISION, NC.mover, true, true);
    world::SetVelocity(NC.mover, {});
  }
  NC = Noclip{};
}

void NoclipGrab(const world::Snapshot& s) {
  NC.active = true;
  NC.ped = s.ped;
  NC.moverIsVeh = s.inVehicle && s.veh.Valid();
  NC.mover = NC.moverIsVeh ? s.veh : s.ped;
  NC.pos = world::Coords(NC.mover);
  NC.last = NowMs();
  world::Freeze(NC.mover, true);
  native::Call(N::SET_COLLISION, NC.mover, false, false);
}

void NoclipTick(const world::Snapshot& s) {
  if (!g_noclip) { NoclipRelease(); return; }
  if (!s.valid) { NoclipRelease(); return; }
  Cam cam;
  if (!CheckProof(kColl) || !CamRead(cam)) {
    NoclipRelease();
    g_noclip = false;
    ui::NotifyKey("mv.msg.noclipoff", i18n::T("mv.msg.why.cam"));
    return;
  }
  const Handle mover = (s.inVehicle && s.veh.Valid()) ? s.veh : s.ped;
  if (NC.active && (NC.ped != s.ped || NC.mover != mover)) NoclipRelease();
  if (!NC.active) {
    // Never move the character from a position we could not read: an origin reading here used to
    // drop the player at the map's 0,0 when noclip was switched on.
    const Vec3 p = world::Coords(mover);
    if (!(std::isfinite(p.x) && std::isfinite(p.y)) || (std::fabs(p.x) < 1.f && std::fabs(p.y) < 1.f)) {
      Log("noclip: position unreadable (%.1f %.1f %.1f) - not starting", p.x, p.y, p.z);
      g_noclip = false;
      ui::NotifyKey("common.unavailable");
      return;
    }
    NoclipGrab(s);
  }
  if (world::Teleporting()) { NC.pos = world::Coords(NC.mover); NC.last = NowMs(); return; }

  const uint64_t now = NowMs();
  float dt = std::clamp((now - NC.last) / 1000.f, 0.f, 0.1f);
  NC.last = now;

  float fwd = 0, side = 0, up = 0;
  bool fast = false;
  if (!ui::IsOpen() && input::GameFocused()) {
    input::Pad pad = input::PadState();
    auto pb = [&](uint16_t m) { return pad.connected && (pad.buttons & m); };
    fwd = (input::Down('W') || pb(kPadUp)) - (float)(input::Down('S') || pb(kPadDown));
    side = (input::Down('D') || pb(kPadRight)) - (float)(input::Down('A') || pb(kPadLeft));
    up = (input::Down(VK_SPACE) || pb(kPadRB)) - (float)(input::Down(VK_CONTROL) || pb(kPadLB));
    fast = input::Down(VK_SHIFT) || pb(kPadR3);
  }
  Vec3 right{cam.fwd.y, -cam.fwd.x, 0};
  right = right.Len() > 0.01f ? right.Norm() : Vec3{1, 0, 0};
  Vec3 dir = cam.fwd * fwd + right * side + Vec3{0, 0, 1} * up;
  if (dir.Len() > 0.01f) {
    float speed = std::clamp(g_noclipSpeed, 1.f, 200.f) * (fast ? 4.f : 1.f);
    NC.pos = NC.pos + dir.Norm() * (speed * dt);
    NC.pos.z = std::clamp(NC.pos.z, -150.f, 3000.f);
  }
  world::SetCoords(NC.mover, NC.pos);
}

// ---- jumps ------------------------------------------------------------------------------------------------
void JumpTick(const world::Snapshot& s) {
  const bool key = JumpKey() && !ui::IsOpen();
  const bool edge = key && !J.prevKey;
  J.prevKey = key;
  if ((!g_jump && !g_airJump) || !s.valid || s.inVehicle || NC.active) {
    J.armed = 0; J.boosted = false; J.hops = 0;
    return;
  }
  const uint64_t now = NowMs();
  const Handle ped = s.ped;
  Vec3 v = world::Velocity(ped);
  if (!FiniteV(v)) return;

  if (edge) {
    const Vec3 pos = world::Coords(ped);
    const float agl = AboveGround(pos);
    if (agl < 1.6f) {
      J.hops = 0;
      if (g_jump && !J.boosted) J.armed = now;
    } else if (g_airJump && agl < 900.f && J.hops < 5 && now - J.lastHop > 150 && !InWater(ped)) {
      float wh = 0;
      bool water = WaterHeight(pos.x, pos.y, pos.z + 2.f, wh) && wh > pos.z - 1.2f;
      if (!water) {
        Vec3 f = CamFlatForward();
        world::SetVelocity(ped, {v.x + f.x * 1.5f, v.y + f.y * 1.5f, std::max(v.z, 0.f) + 6.5f});
        J.hops++;
        J.lastHop = now;
      }
    }
  }

  // Super jump: once the jump the player started is rising, lift it to the chosen height.
  if (g_jump && J.armed) {
    if (now - J.armed > 600) J.armed = 0;
    else if (v.z > 0.8f) {
      float target = std::sqrt(2.f * 9.81f * std::clamp(g_jumpHeight, 1.f, 10.f));
      if (target > v.z) world::SetVelocity(ped, {v.x, v.y, target});
      J.armed = 0;
      J.boosted = true;
      J.boostAt = now;
      J.calmSince = 0;
    }
  }
  // Soft landing after a super jump: limit the fall speed until the player is down.
  if (J.boosted) {
    if (v.z < -6.f) world::SetVelocity(ped, {v.x, v.y, -6.f});
    if (std::fabs(v.z) < 0.4f) { if (!J.calmSince) J.calmSince = now; }
    else J.calmSince = 0;
    if ((J.calmSince && now - J.calmSince > 250) || now - J.boostAt > 15000) J.boosted = false;
  }
}

// ---- auto waypoint ----------------------------------------------------------------------------------------
void AutoWpTick(const world::Snapshot& s) {
  if (!g_autoWp) { AW = AutoWp{}; return; }
  const uint64_t now = NowMs();
  if (now - AW.lastCheck < 300) return;
  AW.lastCheck = now;
  if (!s.valid) return;
  Vec3 wp;
  bool has = world::Waypoint(wp);
  if (!AW.armed) { AW.armed = true; AW.had = has; AW.last = wp; return; }   // ignore the marker already there
  bool fresh = has && (!AW.had || std::fabs(wp.x - AW.last.x) > 2.f || std::fabs(wp.y - AW.last.y) > 2.f);
  AW.had = has;
  if (has) AW.last = wp;
  if (fresh && !world::Teleporting())
    world::Teleport(wp, true, [](bool ok) { if (!ok) ui::NotifyKey("mv.msg.fail"); });
}

void Tick() {
  PollRays();
  const world::Snapshot s = world::Snap();
  NoclipTick(s);
  JumpTick(s);
  AutoWpTick(s);
}

// ---- one-shot actions (script thread) ------------------------------------------------------------------------
// Ground point under p via a downward ray; falls back to world::Teleport's own probing.
void LandAt(const Vec3& p, bool inVeh) {
  const world::Snapshot s = world::Snap();
  bool started = RayStart({p.x, p.y, p.z + 1.0f}, {p.x, p.y, p.z - 80.f}, kRayMap, s.ped,
                          [p, inVeh](bool hit, const Vec3& g, const Vec3&) {
                            g_busy = false;
                            if (hit) world::Teleport({g.x, g.y, g.z + (inVeh ? 1.5f : 1.0f)}, false);
                            else world::Teleport(p, true, [](bool ok) { if (!ok) ui::NotifyKey("mv.msg.fail"); });
                          });
  if (!started) { g_busy = false; world::Teleport(p, true); }
}

void ToCrosshair() {
  if (g_busy) { ui::NotifyKey("mv.msg.busy"); return; }
  const world::Snapshot s = world::Snap();
  if (!s.valid) { ui::NotifyKey("mv.msg.noped"); return; }
  Cam cam;
  if (!CamRead(cam)) { ui::NotifyKey("mv.msg.nocam"); return; }
  const Vec3 me = world::Coords(s.inVehicle ? s.veh : s.ped);
  const float along = (me - cam.pos).Dot(cam.fwd);
  if (along < -1.5f) { ui::NotifyKey("mv.msg.behind"); return; }
  const Vec3 from = cam.pos + cam.fwd * std::clamp(along, 0.f, 12.f);
  const Vec3 to = cam.pos + cam.fwd * 1500.f;
  const bool inVeh = s.inVehicle;
  g_busy = true;
  bool started = RayStart(from, to, inVeh ? kRayVehicle : kRayFoot, s.ped,
                          [inVeh, dir = cam.fwd](bool hit, const Vec3& p, const Vec3& n) {
                            if (!hit) { g_busy = false; ui::NotifyKey("mv.msg.nohit"); return; }
                            if (n.z > 0.7f) {   // floor: land right there
                              g_busy = false;
                              world::Teleport({p.x, p.y, p.z + (inVeh ? 1.5f : 1.0f)}, false);
                              return;
                            }
                            // Wall or slope: step back towards the camera, then find the floor.
                            Vec3 back{dir.x, dir.y, 0};
                            back = back.Len() > 0.01f ? back.Norm() : Vec3{};
                            Vec3 t = p - back * (inVeh ? 3.0f : 1.0f);
                            LandAt(t, inVeh);
                          });
  if (!started) { g_busy = false; ui::NotifyKey("common.unavailable"); }
}

bool LastCar(Handle& veh, Vec3& pos) {
  veh = world::LastVehicle();
  if (!veh.Valid()) return false;
  pos = world::Coords(veh);
  return FiniteV(pos) && (std::fabs(pos.x) > 0.5f || std::fabs(pos.y) > 0.5f);
}

void ToMyCar() {
  const world::Snapshot s = world::Snap();
  if (!s.valid) { ui::NotifyKey("mv.msg.noped"); return; }
  Handle veh;
  Vec3 cp;
  if (!LastCar(veh, cp)) { ui::NotifyKey("mv.msg.nocar"); return; }
  if (s.inVehicle && s.veh == veh) { ui::NotifyKey("mv.msg.incar"); return; }
  // Land beside it, on the side facing where we come from.
  Vec3 d = s.pos - cp;
  d.z = 0;
  d = d.Len() > 0.5f ? d.Norm() : Vec3{1, 0, 0};
  const float gap = s.inVehicle ? 6.f : 3.f;
  world::Teleport({cp.x + d.x * gap, cp.y + d.y * gap, cp.z + 0.5f}, false);
}

void BringCar() {
  const world::Snapshot s = world::Snap();
  if (!s.valid) { ui::NotifyKey("mv.msg.noped"); return; }
  if (s.inVehicle) { ui::NotifyKey("mv.msg.foot"); return; }
  Handle veh;
  Vec3 cp;
  if (!LastCar(veh, cp)) { ui::NotifyKey("mv.msg.nocar"); return; }
  const Vec3 me = world::Coords(s.ped);
  const Vec3 f = CamFlatForward();
  Vec3 t{me.x + f.x * 5.f, me.y + f.y * 5.f, me.z};
  float gz = 0;
  if (world::GroundZ({t.x, t.y, me.z + 3.f}, gz) && gz > me.z - 6.f) t.z = gz + 1.0f;
  world::SetVelocity(veh, {});
  world::SetCoords(veh, t);
  world::SetVelocity(veh, {});
  ui::NotifyKey("mv.msg.carhere");
}

void Surface() {
  const world::Snapshot s = world::Snap();
  if (!s.valid) { ui::NotifyKey("mv.msg.noped"); return; }
  if (s.inVehicle) { ui::NotifyKey("mv.msg.foot"); return; }
  const Vec3 p = world::Coords(s.ped);
  float h = 0;
  bool found = false;
  for (float from : {p.z + 5.f, p.z + 60.f, std::max(p.z + 5.f, 100.f)})
    if (WaterHeight(p.x, p.y, from, h) && h > p.z - 3.f) { found = true; break; }
  if (!found) { ui::NotifyKey("mv.msg.nowater"); return; }
  if (h <= p.z + 0.3f) { ui::NotifyKey("mv.msg.above"); return; }
  world::Teleport({p.x, p.y, h + 0.2f}, false);
  ui::NotifyKey("mv.msg.surfaced", h - p.z);
}

void DeepDive() {
  const world::Snapshot s = world::Snap();
  if (!s.valid) { ui::NotifyKey("mv.msg.noped"); return; }
  if (s.inVehicle) { ui::NotifyKey("mv.msg.foot"); return; }
  const Vec3 p = world::Coords(s.ped);
  float h = 0;
  bool wet = InWater(s.ped) || (WaterHeight(p.x, p.y, p.z + 5.f, h) && h + 2.f >= p.z);
  if (!wet) { ui::NotifyKey("mv.msg.notwater"); return; }
  if (g_busy) { ui::NotifyKey("mv.msg.busy"); return; }
  g_busy = true;
  // Find the seabed with a map-only ray, then stop 1.5 m above it.
  bool started = RayStart({p.x, p.y, p.z}, {p.x, p.y, p.z - 300.f}, kRayMap, s.ped,
                          [p](bool hit, const Vec3& g, const Vec3&) {
                            g_busy = false;
                            float floor = hit ? g.z + 1.5f : -1e9f;
                            float z = std::max(p.z - 15.f, floor);
                            if (p.z - z < 0.5f) { ui::NotifyKey("mv.msg.seabed"); return; }
                            world::Teleport({p.x, p.y, z}, false);
                            ui::NotifyKey("mv.msg.dived", p.z - z);
                          });
  if (!started) { g_busy = false; ui::NotifyKey("common.unavailable"); }
}

// ---- clipboard (menu thread) ----------------------------------------------------------------------------------
bool ClipSet(const std::string& text) {
  if (!OpenClipboard(nullptr)) return false;
  EmptyClipboard();
  bool ok = false;
  if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1)) {
    if (void* m = GlobalLock(g)) {
      memcpy(m, text.c_str(), text.size() + 1);
      GlobalUnlock(g);
      ok = SetClipboardData(CF_TEXT, g) != nullptr;
    }
    if (!ok) GlobalFree(g);
  }
  CloseClipboard();
  return ok;
}
bool ClipGet(std::string& out) {
  if (!OpenClipboard(nullptr)) return false;
  bool ok = false;
  if (HANDLE h = GetClipboardData(CF_TEXT)) {
    if (const char* p = (const char*)GlobalLock(h)) {
      out.assign(p, strnlen(p, 256));
      GlobalUnlock(h);
      ok = true;
    }
  }
  CloseClipboard();
  return ok;
}
// "x, y[, z]" with any separators. Returns the number of values read (2 or 3), 0 if invalid.
int ParseCoords(const std::string& t, float v[3]) {
  int n = 0;
  const char* p = t.c_str();
  while (*p && n < 3) {
    if ((*p >= '0' && *p <= '9') || ((*p == '-' || *p == '+' || *p == '.') && ((p[1] >= '0' && p[1] <= '9') || p[1] == '.'))) {
      char* end = nullptr;
      float f = std::strtof(p, &end);
      if (end == p) { p++; continue; }
      if (!std::isfinite(f)) return 0;
      v[n++] = f;
      p = end;
    } else {
      p++;
    }
  }
  if (n < 2) return 0;
  if (std::fabs(v[0]) > 20000.f || std::fabs(v[1]) > 20000.f) return 0;
  if (n == 3 && (v[2] < -200.f || v[2] > 3000.f)) return 0;
  return n;
}
}  // namespace

CPV_GROUP(Movement, 25) {
  i18n::Add(kStrings);
  auto ready = [] { return game::Ready(); };
  auto camOk = [] { return CheckProof(kCam); };
  auto rayOk = [] { return CheckProof(kRay) && CheckProof(kCam); };
  auto waterOk = [] { return CheckProof(kWater); };
  auto diveOk = [] { return CheckProof(kWater) && CheckProof(kRay); };
  auto noclipOk = [] { return CheckProof(kCam) && CheckProof(kColl); };
  auto run = [](void (*fn)()) { return [fn] { script::Run(fn); }; };

  auto& m = ui::Tab("move");
  m.Separator("mv.sec.fly");
  m.Toggle("mv.noclip", &g_noclip).NoSave().When(noclipOk, "common.unavailable");
  m.Float("mv.noclip.speed", &g_noclipSpeed, 2.f, 100.f, 2.f, "%.0f m/s").NoBind();

  m.Separator("mv.sec.jump");
  m.ToggleFloat("mv.jump", &g_jump, &g_jumpHeight, 1.f, 10.f, 0.5f, "%.1f m").When(ready, "ui.notready");
  m.Toggle("mv.airjump", &g_airJump).When(ready, "ui.notready");

  m.Separator("mv.sec.water");
  m.Action("mv.surface", run(&Surface)).When(waterOk, "common.unavailable");
  m.Action("mv.deepdive", run(&DeepDive)).When(diveOk, "common.unavailable");

  auto& t = ui::Tab("teleport");
  t.Separator("mv.tp.sec");
  t.Action("mv.tp.crosshair", run(&ToCrosshair)).When(rayOk, "common.unavailable");
  t.Action("mv.tp.mycar", run(&ToMyCar)).When(ready, "ui.notready");
  t.Action("mv.tp.bringcar", run(&BringCar)).When(ready, "ui.notready");
  t.Toggle("mv.autotp.wp", &g_autoWp).When(ready, "ui.notready");
  t.Action("mv.tp.copy", [] {
    const world::Snapshot s = world::Snap();
    if (!s.valid) { ui::NotifyKey("mv.msg.noped"); return; }
    char b[96];
    snprintf(b, sizeof b, "%.1f, %.1f, %.1f", s.pos.x, s.pos.y, s.pos.z);
    if (ClipSet(b)) ui::NotifyKey("mv.msg.copied", b);
    else ui::NotifyKey("mv.msg.clipfail");
  }).When(ready, "ui.notready");
  t.Action("mv.tp.coords", [] {
    std::string text;
    float v[3] = {};
    if (!ClipGet(text)) { ui::NotifyKey("mv.msg.clipfail"); return; }
    int n = ParseCoords(text, v);
    if (!n) { ui::NotifyKey("mv.msg.badclip"); return; }
    ui::NotifyKey("mv.msg.going", v[0], v[1]);
    Vec3 p{v[0], v[1], n == 3 ? v[2] : 0.f};
    bool ground = n < 3;
    script::Run([p, ground] {
      world::Teleport(p, ground, [](bool ok) { if (!ok) ui::NotifyKey("mv.msg.fail"); });
    });
  }).When(ready, "ui.notready");

  script::Every("movement", &Tick);
  features::OnShutdown([] {
    g_noclip = false;
    script::RunSync([] { NoclipRelease(); g_rays.clear(); }, 800);
  });
}
