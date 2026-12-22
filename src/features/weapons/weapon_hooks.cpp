// cpVICE - Weapons tab > Weapon handling, "Combat" section: rapid fire, no sway, instant weapon
// swap, unlimited carry, no combat flinch. Mechanism and status: docs/features/weapon_handling.md.
//
// These need code hooks (mid-function hooks from src/game/midhook.* and MinHook detours), placed
// at the same game instructions the reference trainer patches. Every site is byte-proven before
// anything is written; hooks are installed the first time the row is switched on, stay in place
// (callbacks check the row's state) and are removed at unload. Callbacks only ever act for the
// local player. Proof patterns never include gs:[...] (TLS) bytes.
#include "../features.hpp"
#include "../../game/ent.hpp"
#include "../../game/midhook.hpp"
#include <cmath>

using namespace cpv;

namespace {
namespace N {
constexpr uint64_t SET_PED_CONFIG_FLAG = 0x40BE3B9CE6EC01B3;  // (Handle ped, int flag, bool)
constexpr uint64_t CAM_MANAGER_NATIVE = 0x6F049A061F21BC2D;   // handler leads to the camera-manager global
}  // namespace N

// ---- rapid fire (reference module "shotfx") ---------------------------------------------------
// (a) fire-rate graph: fn 0x52D9920 stores rate*x into [rsi+0x3C]; hook after the store.
constexpr uint32_t kGraphFn = 0x52D9920;
constexpr const char* kGraphFnProof =
    "56 48 83 EC 30 C5 F8 29 74 24 20 48 89 CE 8B 09 C5 F8 28 F1 E8 ?? ?? ?? ?? 48 89 C1 E8 ?? ?? ?? ?? "
    "C5 FA 59 C6 C5 F8 28 74 24 20 C5 FA 11 46 3C 48 83 C4 30 5E C3";
constexpr uint32_t kGraphSite = kGraphFn + 0x25;  // vmovaps xmm6,[rsp+20] ; vmovss [rsi+3C],xmm0
constexpr const char* kGraphSiteProof = "C5 F8 28 74 24 20 C5 FA 11 46 3C";
constexpr uint32_t kPoolLookup = 0x4F3A220;       // E8 target at graph+0x14: handle -> object, reads the pool global
constexpr const char* kPoolLookupProof = "81 F9 FF FF 01 00 74 ?? 48 8B 15 ?? ?? ?? ?? 89 C8 81 E1 00 00 FE FF 25 FF FF 01 00 4C 8B 42 28";
// (b) shot cooldown: fn 0xDFA830 turns seconds*1000 into ms (rdx) and adds the clock.
constexpr uint32_t kCoolFn = 0xDFA830;
constexpr const char* kCoolFnProof =
    "56 57 48 83 EC 28 31 FF 48 85 D2 74 ?? 48 89 CE 48 8B 49 28 BA 82 00 00 00 E8 ?? ?? ?? ?? 84 C0 75 ?? "
    "BF 03 00 00 00 48 8B 4E 28 E8 ?? ?? ?? ?? C5 FA 59 05 ?? ?? ?? ?? 48 89 F1 C4 E1 FA 2C D0 03 96 0C 03 00 00";
constexpr uint32_t kCoolSite = kCoolFn + 0x38;    // mov rcx,rsi ; vcvttss2si rdx,xmm0
constexpr const char* kCoolSiteProof = "48 89 F1 C4 E1 FA 2C D0";
// (c) semi-auto interval: fn 0x12F76E0 (rcx = ped) returns the ms until the next shot.
constexpr uint32_t kSemiFn = 0x12F76E0;
constexpr const char* kSemiFnProof = "41 57 41 56 41 55 41 54 56 57 53 48 81 EC 30 01 00 00 48 89 CF 8B 89 9C 00 00 00 89 D3";
constexpr const char* kSemiTailProof =   // at +0x1B9: seconds * 1000 -> int, epilogue
    "C4 C1 7A 10 45 04 C5 FA 59 05 ?? ?? ?? ?? C4 E1 FA 2C F0 89 F0 48 81 C4 30 01 00 00 5B 5F 5E 41 5C 41 5D 41 5E 41 5F C3";

// ---- no sway (reference module "camerafx") -----------------------------------------------------
// Three camera classes (vtables) share three update functions (vtable slots +0x78 / +0x108).
constexpr uint32_t kVtAim1 = 0x65B60B0, kVtAim2 = 0x63D96D0, kVtFp = 0x65B5F10;
constexpr uint32_t kCamShakeFn = 0x41616A0;   // slot +0x78 of all three
constexpr uint32_t kCamAimFn = 0xE86880;      // slot +0x108 of the two aim cameras
constexpr uint32_t kCamFpFn = 0x420C6D0;      // slot +0x108 of the first-person camera
constexpr uint32_t kCamFpInner = 0x420C850;   // E8 target at kCamFpFn+0x34
constexpr const char* kCamShakeProof = "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 48";
constexpr const char* kCamShakeLoopProof =    // at +0xEF: loop over the shaker list
    "4C 63 B7 84 01 00 00 4D 85 F6 7E ?? 45 31 FF 48 8B 87 88 01 00 00 4A 8B 0C F8 48 85 C9 74";
constexpr const char* kCamAimProof = "41 56 56 57 53 48 81 EC 08 01 00 00";
constexpr const char* kCamFpProof = "56 57 48 83 EC 68";
struct SwaySite { const char* name; uint32_t rva; size_t len; const char* proof; midhook::Order order; };
// callbacks are bound below by index
constexpr SwaySite kSway[5] = {
    {"camerafx nosway aim-yp", kCamAimFn + 0x147, 8, "C5 FA 10 86 D8 00 00 00", midhook::Order::CallbackFirst},
    {"camerafx nosway aim-vec", kCamAimFn + 0x735, 8, "C5 FA 10 86 F0 5B 00 00 C4 62 79 18 05", midhook::Order::CallbackFirst},
    {"camerafx nosway fp-clip", kCamFpInner + 0x35, 8, "C5 FA 10 8E 50 01 00 00 48 8B 4E", midhook::Order::CallbackFirst},
    {"camerafx nosway fp-vec", kCamFpFn + 0x85, 8, "C5 FA 10 86 80 48 00 00 C4 62 79 18 05", midhook::Order::CallbackFirst},
    {"camerafx nosway aim-shk", kCamShakeFn + 0x105, 7, "4A 8B 0C F8 48 85 C9 74", midhook::Order::OriginalFirst},
};

// ---- instant swap (reference "combat16") -----------------------------------------------------
constexpr uint32_t kSwapFn = 0x5332F0;   // weapon-change dispatcher (rcx task, r9 -> 0x30-byte request)
constexpr const char* kSwapFnProof = "41 57 41 56 56 57 53 48 81 EC 60 03 00 00 C5 F8 10 02 48 89 CE 44 89 C7 4D 89 C8";
constexpr uint32_t kUntag = 0x830A50;    // game helper: ptr & ~0xF (the owner field is tagged)
constexpr const char* kUntagProof = "48 89 C8 48 83 E0 F0 C3";

// ---- unlimited carry (reference "combat16") ----------------------------------------------------
constexpr uint32_t kCarryDefaults = 0xCDFDB0;   // vmovaps ymm0,[rip+defaults] ; mov rax,rcx
constexpr const char* kCarryDefaultsProof = "C5 FC 28 05 ?? ?? ?? ?? 48 89 C8";
constexpr uint32_t kCarryFn2 = 0x1614B50;
constexpr const char* kCarryFn2Proof = "41 57 41 56 56 57 55 53 48 81 EC";
constexpr uint32_t kInvVtable = 0x6396D00;      // inventory component vtable (stored at +0x190)
constexpr int kInvComp = 0x26;
constexpr uint32_t kCarryMax = 50;

// ---- no flinch -------------------------------------------------------------------------------
constexpr int kFlagNoMeleeReact = 26;   // DisableMeleeHitReactions (reference ped-flag name table)

CPV_STRINGS(kStrings) = {
    {"wh.sec.combat", "Combat", "Combate", "Combate"},
    {"wep.rapid", "Rapid fire", "Tiro rápido", "Disparo rápido"},
    {"wep.rapid.d", "Your guns fire about three times faster, semi-automatics included. Only you are affected.", "Suas armas atiram cerca de três vezes mais rápido, inclusive as semiautomáticas. Só você é afetado.", "Tus armas disparan unas tres veces más rápido, semiautomáticas incluidas. Solo te afecta a ti."},
    {"wep.nosway", "No aim sway", "Sem balanço da mira", "Sin balanceo de mira"},
    {"wep.nosway.d", "Keeps the crosshair still while aiming, scoped or in first person, and stops the aim camera shakers.", "Mantém a mira parada ao mirar, com luneta ou em primeira pessoa, e desliga os tremores da câmera de mira.", "Mantiene la mira quieta al apuntar, con mira telescópica o en primera persona, y quita las sacudidas de la cámara de apuntado."},
    {"wep.instantswap", "Instant weapon swap", "Troca de arma instantânea", "Cambio de arma instantáneo"},
    {"wep.instantswap.d", "Switching weapons skips the holster and draw animation. Only your character.", "Trocar de arma pula a animação de guardar e sacar. Só o seu personagem.", "Cambiar de arma se salta la animación de guardar y desenfundar. Solo tu personaje."},
    {"wep.unlimcarry", "Carry every weapon", "Carregar todas as armas", "Llevar todas las armas"},
    {"wep.unlimcarry.d", "Raises how many long guns, handguns and melee weapons you can keep on you to 50, so pickups never push a gun out.", "Aumenta para 50 quantas armas longas, pistolas e armas brancas você pode levar, então pegar uma arma nunca descarta outra.", "Sube a 50 cuántas armas largas, pistolas y armas cuerpo a cuerpo puedes llevar, así recoger una nunca te hace soltar otra."},
    {"wep.noflinch", "No combat flinch", "Sem recuo ao ser atingido", "Sin estremecimiento en combate"},
    {"wep.noflinch.d", "Turns off your character's reactions to melee hits so your aim is not knocked around.", "Desliga as reações do seu personagem a golpes corpo a corpo para a mira não ser desviada.", "Desactiva las reacciones de tu personaje a los golpes cuerpo a cuerpo para que la mira no se desvíe."},
};

// ---- shared state (written on the script thread, read by hooks on game threads) ---------------
std::atomic<uintptr_t> g_ped{0};      // local player ped object
std::atomic<uint32_t> g_pedId{0x1FFFF};
std::atomic<bool> g_rapidOn{false}, g_swayOn{false}, g_swapOn{false};
std::atomic<long> g_rapidHits{0}, g_swayHits{0}, g_swapHits{0};
uintptr_t g_camMgrGlobal = 0;         // address of the camera-manager pointer
uintptr_t g_vt[3] = {};
uintptr_t g_poolGlobal = 0;           // address of the pool pointer used by the graph owner handles

bool g_rapid = false, g_nosway = false, g_swap = false, g_carry = false, g_noflinch = false;
std::atomic<bool> g_okRapid{false}, g_okSway{false}, g_okSwap{false}, g_okCarry{false}, g_okFlinch{false};

bool At(uint32_t rva, const char* pat) { return mem::Match(game::Rva(rva), pat); }

// ---- callbacks -------------------------------------------------------------------------------
bool Finite(float f) { return std::isfinite(f); }

void GraphCb(midhook::Ctx* c) {
  if (!g_rapidOn.load(std::memory_order_relaxed)) return;
  const uint32_t id = g_pedId.load(std::memory_order_relaxed);
  if (id == 0x1FFFF || !c->rsi) return;
  if (*reinterpret_cast<const uint32_t*>(c->rsi) != id) return;
  float* rate = reinterpret_cast<float*>(c->rsi + 0x3C);
  const float v = *rate;
  if (!Finite(v) || v <= 0.f || v >= 0.5f) return;
  *rate = std::min(v * 3.f, 0.25f);
  g_rapidHits.fetch_add(1, std::memory_order_relaxed);
}

void CoolCb(midhook::Ctx* c) {
  if (!g_rapidOn.load(std::memory_order_relaxed)) return;
  const uintptr_t ped = g_ped.load(std::memory_order_relaxed);
  if (!ped || !c->rsi) return;
  if (*reinterpret_cast<const uintptr_t*>(c->rsi + 0x340) != ped) return;
  if (c->rdx - 1 > 0x752E) return;   // 1..30000 ms
  c->rdx = (uint64_t)((float)c->rdx / 3.f);
  g_rapidHits.fetch_add(1, std::memory_order_relaxed);
}

using SemiFn = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t);
SemiFn g_semiOrig = nullptr;
uint64_t SemiDetour(uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
  const uint64_t r = g_semiOrig(a, b, c, d);
  if (g_rapidOn.load(std::memory_order_relaxed) && a && a == g_ped.load(std::memory_order_relaxed) &&
      (uint32_t)r - 1u <= 0x752Eu) {
    g_rapidHits.fetch_add(1, std::memory_order_relaxed);
    return 0;
  }
  return r;
}

// Camera object must be one of the two the camera manager currently drives.
bool LiveCam(uintptr_t cam) {
  if (!cam || !g_camMgrGlobal) return false;
  const uintptr_t mgr = *reinterpret_cast<const uintptr_t*>(g_camMgrGlobal);
  if (!mgr) return false;
  return cam == *reinterpret_cast<const uintptr_t*>(mgr + 0x910) || cam == *reinterpret_cast<const uintptr_t*>(mgr + 0x918);
}
bool UnitDir(const float* v) {
  const float l = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
  return Finite(l) && l > 0.8f && l < 1.2f;
}

void SwayAimYp(midhook::Ctx* c) {
  if (!g_swayOn.load(std::memory_order_relaxed) || !LiveCam(c->rsi)) return;
  float* p = reinterpret_cast<float*>(c->rsi + 0x5C00);
  p[0] = 0.f; p[1] = 0.f;
  g_swayHits.fetch_add(1, std::memory_order_relaxed);
}
void SwayAimVec(midhook::Ctx* c) {
  if (!g_swayOn.load(std::memory_order_relaxed) || !LiveCam(c->rsi)) return;
  const float* base = reinterpret_cast<const float*>(c->rsi + 0x5BE0);
  if (!UnitDir(base)) return;
  std::memcpy(reinterpret_cast<void*>(c->rsi + 0x5BF0), base, 16);
  g_swayHits.fetch_add(1, std::memory_order_relaxed);
}
void SwayFpClip(midhook::Ctx* c) {
  if (!g_swayOn.load(std::memory_order_relaxed) || c->rsi < 0x4670 || !LiveCam(c->rsi - 0x4670)) return;
  *reinterpret_cast<float*>(c->rsi + 0x150) = 0.f;
  g_swayHits.fetch_add(1, std::memory_order_relaxed);
}
void SwayFpVec(midhook::Ctx* c) {
  if (!g_swayOn.load(std::memory_order_relaxed) || !LiveCam(c->rsi)) return;
  const float* base = reinterpret_cast<const float*>(c->rsi + 0x4870);
  if (!UnitDir(base)) return;
  std::memcpy(reinterpret_cast<void*>(c->rsi + 0x4880), base, 16);
  g_swayHits.fetch_add(1, std::memory_order_relaxed);
}
void SwayAimShake(midhook::Ctx* c) {
  // Runs after "mov rcx,[rax+r15*8] ; test rcx,rcx": rcx is the shaker, rdi the camera.
  if (!g_swayOn.load(std::memory_order_relaxed) || !c->rcx || !LiveCam(c->rdi)) return;
  const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(c->rdi);
  if (vt != g_vt[0] && vt != g_vt[1] && vt != g_vt[2]) return;
  const uintptr_t def = *reinterpret_cast<const uintptr_t*>(c->rcx + 0x18);
  if (!def) return;
  const uint32_t cat = *reinterpret_cast<const uint32_t*>(def + 0x1C);
  if (cat - 1u > 1u) return;          // aim shaker categories 1 and 2 only
  c->rcx = 0;
  c->rflags |= 0x40;                  // ZF: the following jz skips this shaker
  g_swayHits.fetch_add(1, std::memory_order_relaxed);
}
constexpr midhook::Callback kSwayCb[5] = {&SwayAimYp, &SwayAimVec, &SwayFpClip, &SwayFpVec, &SwayAimShake};

using SwapFn = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t);
SwapFn g_swapOrig = nullptr;
uint64_t SwapDetour(uint64_t rcx, uint64_t rdx, uint64_t r8, uint64_t r9) {
  if (g_swapOn.load(std::memory_order_relaxed) && rcx && r9) {
    const uintptr_t ped = g_ped.load(std::memory_order_relaxed);
    uintptr_t p = 0, q = 0;
    alignas(16) uint8_t req[0x30];
    if (ped && mem::Read(rcx, &p, 8) && p && mem::Read(p + 8, &q, 8) && (q & ~(uintptr_t)0xF) == ped &&
        mem::Read(r9, req, sizeof req)) {
      std::memset(req, 0, 4);   // first field: the holster/draw transition -> none
      g_swapHits.fetch_add(1, std::memory_order_relaxed);
      return g_swapOrig(rcx, rdx, r8, (uint64_t)(uintptr_t)req);
    }
  }
  return g_swapOrig(rcx, rdx, r8, r9);
}

// ---- proofs ----------------------------------------------------------------------------------
struct Routes {
  int state = -1;
  bool rapid = false, sway = false, swap = false, carry = false, flinch = false;
  bool rapidHooked = false, swayHooked = false, swapHooked = false;
  bool rapidFailed = false, swayFailed = false, swapFailed = false;
} R;

uintptr_t ResolveCamMgr() {
  const uintptr_t h = (uintptr_t)native::Get(N::CAM_MANAGER_NATIVE);
  if (!h || !mem::Match(h + 0x21, "83 38 00 0F 95 C1 E8")) return 0;
  const uintptr_t x = mem::CallTarget(h + 0x27);
  if (!x || !mem::Match(x, "53 48 83 EC 20 89 CB E8")) return 0;
  const uintptr_t getter = mem::CallTarget(x + 7);
  if (!getter || !mem::Match(getter, "48 8B 05 ?? ?? ?? ?? C3")) return 0;
  return mem::RelTarget(getter, 3, 7);
}

void Prove() {
  if (R.state >= 0 || !game::Base()) return;
  R.state = 1;
  // rapid fire
  const uintptr_t graph = game::Rva(kGraphFn);
  const bool graphOk = At(kGraphFn, kGraphFnProof) && At(kGraphSite, kGraphSiteProof) &&
                       mem::CallTarget(graph + 0x14) == game::Rva(kPoolLookup) && At(kPoolLookup, kPoolLookupProof);
  g_poolGlobal = graphOk ? mem::RelTarget(game::Rva(kPoolLookup) + 8, 3, 7) : 0;
  const bool coolOk = At(kCoolFn, kCoolFnProof);
  const bool semiOk = At(kSemiFn, kSemiFnProof) && At(kSemiFn + 0x1B9, kSemiTailProof);
  R.rapid = graphOk && g_poolGlobal && coolOk && semiOk;
  Log("weaponhooks: rapid fire %s (rate graph %d, cooldown %d, semi-auto %d, pool %p)", R.rapid ? "proven" : "REFUSED",
      graphOk, coolOk, semiOk, (void*)g_poolGlobal);
  // no sway
  const uintptr_t b = game::Base();
  const bool vtOk = mem::GetOr<uintptr_t>(b + kVtAim1 + 0x78, 0) == b + kCamShakeFn &&
                    mem::GetOr<uintptr_t>(b + kVtAim2 + 0x78, 0) == b + kCamShakeFn &&
                    mem::GetOr<uintptr_t>(b + kVtFp + 0x78, 0) == b + kCamShakeFn &&
                    mem::GetOr<uintptr_t>(b + kVtAim1 + 0x108, 0) == b + kCamAimFn &&
                    mem::GetOr<uintptr_t>(b + kVtAim2 + 0x108, 0) == b + kCamAimFn &&
                    mem::GetOr<uintptr_t>(b + kVtFp + 0x108, 0) == b + kCamFpFn;
  const bool fnOk = At(kCamShakeFn, kCamShakeProof) && At(kCamShakeFn + 0xEF, kCamShakeLoopProof) &&
                    At(kCamAimFn, kCamAimProof) && At(kCamAimFn + 0x16D, "C4 E2 79 18 8E 00 5C 00 00") &&
                    At(kCamFpFn, kCamFpProof) && mem::CallTarget(game::Rva(kCamFpFn + 0x34)) == game::Rva(kCamFpInner);
  bool sitesOk = true;
  for (const auto& s : kSway) sitesOk = sitesOk && At(s.rva, s.proof);
  g_camMgrGlobal = ResolveCamMgr();
  g_vt[0] = b + kVtAim1; g_vt[1] = b + kVtAim2; g_vt[2] = b + kVtFp;
  R.sway = vtOk && fnOk && sitesOk && g_camMgrGlobal;
  Log("weaponhooks: no sway %s (camera classes %d, functions %d, sites %d, camera manager %p)", R.sway ? "proven" : "REFUSED",
      vtOk, fnOk, sitesOk, (void*)g_camMgrGlobal);
  // instant swap
  R.swap = At(kSwapFn, kSwapFnProof) && At(kUntag, kUntagProof);
  Log("weaponhooks: instant weapon swap %s (dispatcher 0x%X)", R.swap ? "proven" : "REFUSED (dispatcher signature mismatch)", kSwapFn);
  // unlimited carry: the game's default carry table must still be {0,2,2,2,2,1,1,50}
  bool defOk = false;
  if (At(kCarryDefaults, kCarryDefaultsProof)) {
    const uintptr_t t = mem::RelTarget(game::Rva(kCarryDefaults), 4, 8);
    uint32_t d[8] = {};
    static const uint32_t want[8] = {0, 2, 2, 2, 2, 1, 1, 50};
    defOk = t && mem::Read(t, d, sizeof d) && std::memcmp(d, want, sizeof d) == 0;
  }
  R.carry = defOk && At(kCarryFn2, kCarryFn2Proof) && mem::GetOr<uint64_t>(b + kInvVtable, 0) != 0;
  Log("weaponhooks: unlimited carry %s", R.carry ? "route proven" : "refused (default carry constants mismatch)");
  R.flinch = native::Has(N::SET_PED_CONFIG_FLAG);
  Log("weaponhooks: no combat flinch %s (ped flag %d)", R.flinch ? "ready" : "OFF", kFlagNoMeleeReact);
  g_okRapid = R.rapid; g_okSway = R.sway; g_okSwap = R.swap; g_okCarry = R.carry; g_okFlinch = R.flinch;
}

// Pool id of the local ped, computed like the reference: (generation & 0x7FE0000) | index.
uint32_t PedPoolId(uintptr_t ped) {
  if (!ped || !g_poolGlobal) return 0x1FFFF;
  const uintptr_t pool = ent::RdPtr(g_poolGlobal);
  const uintptr_t base = pool ? ent::RdPtr(pool) : 0;
  const uint32_t stride = pool ? ent::Rd<uint32_t>(pool + 8) : 0;
  const uintptr_t gens = pool ? ent::RdPtr(pool + 0x28) : 0;
  if (!base || !gens || stride < 0x100 || stride > 0x20000 || ped < base) return 0x1FFFF;
  const uint64_t off = ped - base;
  if (off % stride) return 0x1FFFF;
  const uint64_t idx = off / stride;
  if (idx >= 0x1FFFF) return 0x1FFFF;
  const uint32_t gen = ent::Rd<uint32_t>(gens + idx * 4, 0xFFFFFFFF);
  if (gen == 0xFFFFFFFF) return 0x1FFFF;
  return (gen & 0x7FE0000) | (uint32_t)idx;
}

// ---- lazy installs ---------------------------------------------------------------------------
void InstallRapid() {
  if (R.rapidHooked || R.rapidFailed) return;
  bool a = midhook::Install("shotfx rate graph", game::Rva(kGraphSite), 11, kGraphSiteProof, &GraphCb, midhook::Order::OriginalFirst);
  bool c = midhook::Install("shotfx cooldown", game::Rva(kCoolSite), 8, kCoolSiteProof, &CoolCb, midhook::Order::OriginalFirst);
  bool s = hook::Create("shotfx semi-auto", game::Rva(kSemiFn), (void*)&SemiDetour, (void**)&g_semiOrig);
  R.rapidHooked = a || c || s;
  R.rapidFailed = !R.rapidHooked;
  Log("weaponhooks: rapid fire hooks - rate graph %d, cooldown %d, semi-auto %d", a, c, s);
}
void InstallSway() {
  if (R.swayHooked || R.swayFailed) return;
  int n = 0;
  for (int i = 0; i < 5; i++)
    if (midhook::Install(kSway[i].name, game::Rva(kSway[i].rva), kSway[i].len, kSway[i].proof, kSwayCb[i], kSway[i].order)) n++;
  R.swayHooked = n > 0;
  R.swayFailed = n == 0;
  Log("weaponhooks: camerafx no-sway hooks installed (%d of 5)", n);
}
void InstallSwap() {
  if (R.swapHooked || R.swapFailed) return;
  if (!At(kSwapFn, kSwapFnProof)) {
    Log("weaponhooks: instant weapon swap refused (dispatcher bytes changed before install)");
    R.swapFailed = true;
    return;
  }
  R.swapHooked = hook::Create("combat16 instant swap", game::Rva(kSwapFn), (void*)&SwapDetour, (void**)&g_swapOrig);
  R.swapFailed = !R.swapHooked;
  Log("weaponhooks: instant weapon swap detour %s", R.swapHooked ? "installed" : "install failed");
}

// ---- unlimited carry -------------------------------------------------------------------------
struct Carry {
  uintptr_t inv = 0;
  uint32_t orig[8] = {}, mine[8] = {};
  bool active = false;
  uint64_t last = 0;
} C;

void CarryRestore(const char* why) {
  if (!C.active) return;
  uint32_t cur[8] = {};
  if (mem::Read(C.inv + 0x3C4, cur, sizeof cur) && std::memcmp(cur, C.mine, sizeof cur) == 0) {
    mem::Write(C.inv + 0x3C4, C.orig, sizeof C.orig);
    Log("weaponhooks: unlimited carry OFF - carry limits back to %u/%u/%u (%s)", C.orig[0], C.orig[1], C.orig[4], why);
  } else {
    Log("weaponhooks: unlimited carry OFF - the game changed the carry table itself, left as is (%s)", why);
  }
  C = Carry{};
}

void CarryTick(uint64_t now) {
  const uintptr_t ped = g_ped.load();
  const uintptr_t inv = ped ? ent::Component(ped, kInvComp) : 0;
  if (C.active && inv != C.inv) CarryRestore("character changed");
  if (!g_carry || !R.carry) { CarryRestore("row off"); return; }
  if (!inv || now - C.last < 1000) return;
  C.last = now;
  if (ent::RdPtr(inv + 0x190) != game::Rva(kInvVtable)) return;   // not the inventory component
  uint32_t cur[8] = {};
  if (!mem::Read(inv + 0x3C4, cur, sizeof cur)) return;
  if (!C.active) {
    if (cur[6] != kCarryMax || cur[7] != kCarryMax || cur[0] > kCarryMax || cur[1] > kCarryMax || cur[4] > kCarryMax) {
      Log("weaponhooks: unlimited carry - inventory %p carry table reads %u %u %u %u %u %u %u %u, not touching it", (void*)inv,
          cur[0], cur[1], cur[2], cur[3], cur[4], cur[5], cur[6], cur[7]);
      g_carry = false;
      return;
    }
    std::memcpy(C.orig, cur, sizeof cur);
    C.inv = inv;
    C.active = true;
    Log("weaponhooks: unlimited carry ON - snapshotted carry limits (%u/%u/%u) for inventory %p", cur[0], cur[1], cur[4], (void*)inv);
  }
  uint32_t want[8];
  std::memcpy(want, cur, sizeof want);
  for (int i = 0; i < 6; i++) want[i] = kCarryMax;
  if (std::memcmp(want, cur, sizeof cur) != 0) mem::Write(inv + 0x3C4, want, sizeof want);
  std::memcpy(C.mine, want, sizeof want);
}

// ---- no flinch -------------------------------------------------------------------------------
bool g_flinchSet = false;
Handle g_flinchPed;
uint64_t g_flinchLast = 0;
void FlinchTick(const world::Snapshot& s, uint64_t now) {
  if (!R.flinch) return;
  if (g_flinchSet && (!g_noflinch || s.ped != g_flinchPed)) {
    if (g_flinchPed) native::Call(N::SET_PED_CONFIG_FLAG, g_flinchPed, kFlagNoMeleeReact, false);
    Log("weaponhooks: no combat flinch off (ped flag %d cleared)", kFlagNoMeleeReact);
    g_flinchSet = false;
  }
  if (g_noflinch && s.ped && (!g_flinchSet || now - g_flinchLast > 1000)) {
    native::Call(N::SET_PED_CONFIG_FLAG, s.ped, kFlagNoMeleeReact, true);
    if (!g_flinchSet) Log("weaponhooks: no combat flinch on (ped flag %d)", kFlagNoMeleeReact);
    g_flinchSet = true; g_flinchPed = s.ped; g_flinchLast = now;
  }
}

// ---- tick ------------------------------------------------------------------------------------
bool g_wasRapid = false, g_wasSway = false, g_wasSwap = false;

void Tick() {
  Prove();
  if (R.state != 1) return;
  const world::Snapshot s = world::Snap();
  const uint64_t now = NowMs();
  const uintptr_t ped = s.valid ? ent::LocalPlayer() : 0;
  g_ped = ped;
  g_pedId = (g_rapid && ped) ? PedPoolId(ped) : 0x1FFFF;

  if (g_rapid && R.rapid) InstallRapid();
  if (g_nosway && R.sway) InstallSway();
  if (g_swap && R.swap) InstallSwap();
  g_rapidOn = g_rapid && R.rapidHooked;
  g_swayOn = g_nosway && R.swayHooked;
  g_swapOn = g_swap && R.swapHooked;
  if (g_rapidOn != g_wasRapid) {
    Log("weaponhooks: rapid fire %s (pool id %05X, %ld adjustments so far)", g_rapidOn ? "on" : "off", g_pedId.load(), g_rapidHits.load());
    g_wasRapid = g_rapidOn;
  }
  if (g_swayOn != g_wasSway) {
    Log("weaponhooks: no sway %s (%ld camera updates steadied)", g_swayOn ? "on" : "off", g_swayHits.load());
    g_wasSway = g_swayOn;
  }
  if (g_swapOn != g_wasSwap) {
    Log("weaponhooks: instant weapon swap %s (hits=%ld)", g_swapOn ? "ON" : "OFF", g_swapHits.load());
    g_wasSwap = g_swapOn;
  }
  CarryTick(now);
  if (s.valid) FlinchTick(s, now);
}

void Shutdown() {
  g_rapidOn = false; g_swayOn = false; g_swapOn = false;
  for (const auto& s : kSway) midhook::Remove(s.name);
  midhook::Remove("shotfx rate graph");
  midhook::Remove("shotfx cooldown");
  hook::Remove("shotfx semi-auto");
  hook::Remove("combat16 instant swap");
  script::RunSync([] {
    CarryRestore("unload");
    if (g_flinchSet && g_flinchPed) native::Call(N::SET_PED_CONFIG_FLAG, g_flinchPed, kFlagNoMeleeReact, false);
    g_flinchSet = false;
  }, 800);
}
}  // namespace

CPV_GROUP(WeaponHooks, 22) {
  i18n::Add(kStrings);
  auto ok = [](std::atomic<bool>& f) { return [&f] { return game::Ready() && f.load(); }; };
  auto& p = ui::Tab("weapon").Sub("wep.x.handling");
  p.Separator("wh.sec.combat");
  p.Toggle("wep.rapid", &g_rapid).When(ok(g_okRapid), "common.unavailable");
  p.Toggle("wep.nosway", &g_nosway).When(ok(g_okSway), "common.unavailable");
  p.Toggle("wep.instantswap", &g_swap).When(ok(g_okSwap), "common.unavailable");
  p.Toggle("wep.unlimcarry", &g_carry).NoSave().When(ok(g_okCarry), "common.unavailable");
  p.Toggle("wep.noflinch", &g_noflinch).When(ok(g_okFlinch), "common.unavailable");
  script::Every("weapon.hooks", &Tick);
  features::OnShutdown(&Shutdown);
}
