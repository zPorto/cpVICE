// cpVICE - Player tab, extra rows (health & armour, protection, character).
// Mapping and proofs: docs/features/player_extra.md. Every native layout below was read from the game's
// handler; every engine read/write is reached through code we byte-prove first. If a proof fails
// the row greys out ("unavailable") and nothing is touched.
#include "../features.hpp"
#include "../shared.hpp"
#include "../../game/ent.hpp"
#include <atomic>
#include <cmath>
#include <algorithm>

using namespace cpv;

namespace {
namespace N {
constexpr uint64_t ARMOR_MAX = 0x9B2B5774602469A3;        // (Handle ped, int slot 0-5) -> float
constexpr uint64_t ARMOR_GET = 0x8A0D044446E8FB87;        // (Handle ped, int slot 0-5) -> float
constexpr uint64_t ARMOR_SET = 0xC3357AF4A6E5DEC9;        // (Handle ped, float, int slot 0-5)
constexpr uint64_t SET_VISIBLE = 0xB7EC78A51FA7F137;      // (Handle, bool visible, bool)
constexpr uint64_t SET_CONFIG_FLAG = 0x40BE3B9CE6EC01B3;  // (Handle ped, int flag <= 0x45B, bool)
constexpr uint64_t DAMAGE_TYPE_MULT = 0x3E81CFC1C0233E07; // (Handle ped, int type <= 0x12, float)
constexpr uint64_t WETNESS_HEIGHT = 0x2DA8E55FBB349BB8;   // (Handle ped, float metres)
constexpr uint64_t CLEAR_WETNESS = 0x255BC181638DF889;    // (Handle ped)
constexpr uint64_t PAIN_AUDIO_OFF = 0x6BF04F17565BE3E1;   // (Handle ped, bool)
constexpr uint64_t PLAY_PAIN = 0xFC75A31343651E99;        // (Handle ped, int type 0-13, float, bool)
constexpr uint64_t STAMINA_DRAIN = 0x7A276DB410A5C2DD;    // (Handle ped, float mult) -> comp 0x25 +0x38
constexpr uint64_t STAMINA_REGEN = 0xC5754B5BCBA36066;    // (Handle ped, float mult) -> comp 0x25 +0x3C
}  // namespace N

// ---- byte proofs (game 1.0.2.1) ------------------------------------------------------------
// Handlers taking (Handle, int) and returning a float (armour max / current).
constexpr const char* kPArmorGet =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 06 8B 78 10 "
    "48 8B 08 48 8B 40 08 48 89 4C 24 28 48 89 44 24 30 48 85 C9 74 ?? 48 8D 4C 24 28 E8";
// (Handle, float at +0x10, int at +0x18).
constexpr const char* kPArmorSet =
    "56 48 83 EC 40 C5 F8 29 74 24 30 83 79 10 00 48 89 CE 78 ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8B 06 C5 FA 10 70 10 8B 70 18 48 8B 08 48 8B 40 08";
// (Handle, bool at +0x10, bool at +0x18).
constexpr const char* kPVisible =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "48 8D 4C 24 20 83 78 18 00 C5 F8 10 00 41 0F 95 C0 83 78 10 00 C5 F8 29 01 0F 95 C2 E8";
// (Handle, int at +0x10, bool at +0x18); E8 at +0x39 -> bounded setter.
constexpr const char* kPFlag =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "48 8D 4C 24 20 C5 F8 10 00 83 78 18 00 8B 50 10 41 0F 95 C0 C5 F8 29 01 E8";
constexpr const char* kPFlagInner =  // id <= 0x45B, null checks, E9 at +0x46 -> worker
    "56 53 48 83 EC 38 81 FA 5B 04 00 00 77 ?? 48 8B 01 48 8B 49 08 48 89 44 24 28 48 89 4C 24 30 "
    "48 85 C0 74 ?? 48 8D 4C 24 28 44 89 C3 89 D6 E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 89 C1 89 F2 41 89 D8 "
    "48 83 C4 38 5B 5E E9";
constexpr const char* kPFlagWorker =  // reads the flag bitset at comp+0x10+(id>>5)*4; E8 at +0x18
    "56 57 55 53 48 83 EC 28 8B A9 9C 00 00 00 48 89 CF 44 89 C3 89 D6 89 E9 E8 ?? ?? ?? ?? 48 85 C0 "
    "74 ?? 89 F1 C1 E9 05 8B 54 88 10 0F A3 F2";
// Component lookup for the player kind (kind 3): "add ecx, <component>" at +0x22.
constexpr const char* kPCompLookupHead =
    "89 C8 25 00 00 3E 00 3D 00 00 06 00 75 ?? 81 E1 FF FF 01 00 0F AF 0D ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 83 C1";
// Damage-type multiplier: handler (Handle, int at +0x10, float at +0x18); E8 at +0x58.
constexpr const char* kPDmg =
    "56 48 83 EC 40 C5 F8 29 74 24 30 83 79 10 00 48 89 CE 78 ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8B 06 C5 FA 10 70 18 8B 70 10 48 8B 08 48 8B 40 08 48 89 4C 24 20 48 89 44 24 28 48 85 C9 74 ?? "
    "48 8D 4C 24 20 E8 ?? ?? ?? ?? 48 89 C1 EB ?? 31 C9 89 F2 C5 F8 28 D6 E8";
constexpr const char* kPDmgInner =  // E8 +0x11 -> record resolver, E9 +0x2F -> table writer
    "56 48 83 EC 30 C5 F8 29 74 24 20 C5 F8 28 F2 89 D6 E8 ?? ?? ?? ?? 48 85 C0 74 ?? C5 F8 28 D6 "
    "C5 F8 28 74 24 20 48 89 C1 89 F2 48 83 C4 30 5E E9";
constexpr const char* kPDmgResolve =  // E8 +0x0F -> component 0x20, E9 +0x20 -> record getter
    "48 83 EC 28 48 85 C9 74 ?? 8B 89 9C 00 00 00 E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 89 C1 48 83 C4 28 E9";
constexpr const char* kPDmgRecord = "56 57 53 48 83 EC 20 48 8B 81 10 01 00 00 48 85 C0 75";
constexpr const char* kPDmgWriter = "83 FA 12 77 0F 89 D0 48 8D 04 40 C5 FA 11 94 81 E4 00 00 00 C3";
// Wetness height: (Handle, float at +0x10).
constexpr const char* kPWet =
    "56 48 83 EC 40 C5 F8 29 74 24 30 83 79 10 00 48 89 CE 78 ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8B 06 C5 FA 10 70 10 48 8B 08 48 8B 40 08";
// Pain audio off: (Handle, bool at +0x10).
constexpr const char* kPPainOff =
    "56 48 83 EC 30 83 79 10 00 48 89 CE 78 ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 06 8B 70 10 "
    "48 8B 08 48 8B 40 08";
// Play pain: (Handle, int at +0x10, float at +0x18, bool at +0x20).
constexpr const char* kPPain =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "48 8D 4C 24 20 C5 FA 10 50 18 C5 F8 10 00 83 78 20 00 8B 50 10 41 0F 95 C1";
// Stamina multipliers: (Handle, float at +0x10); E8 at +0x33 -> worker.
constexpr const char* kPStam =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "48 8D 4C 24 20 C5 FA 10 48 10 C5 F8 10 00 C5 F8 29 01 E8";
constexpr const char* kPStamDrain =  // comp(0x25) lookup E8 at +0x49, then store to +0x38
    "48 83 EC 48 C5 F8 29 74 24 30 48 8B 01 48 8B 49 08 48 89 44 24 20 48 89 4C 24 28 48 85 C0 74 ?? "
    "48 8D 4C 24 20 C5 F8 28 F1 E8 ?? ?? ?? ?? 48 85 C0 C5 F8 57 C0 0F 94 C1 C5 F8 2E F0 0F 92 C2 08 CA "
    "75 ?? 8B 88 9C 00 00 00 E8 ?? ?? ?? ?? C5 FA 11 70 38";
constexpr const char* kPStamRegen =  // comp(0x25) lookup E8 at +0x43, then store to +0x3C
    "48 83 EC 48 C5 F8 29 74 24 30 48 8B 01 48 8B 49 08 48 89 44 24 20 48 89 4C 24 28 48 85 C0 74 ?? "
    "48 8D 4C 24 20 C5 F8 28 F1 E8 ?? ?? ?? ?? C5 F8 57 C0 C5 F8 2E F0 72 ?? 48 85 C0 74 ?? "
    "8B 88 9C 00 00 00 E8 ?? ?? ?? ?? C5 FA 11 70 3C";
// Health record lookup (entity id -> health component), the one the armour natives use too.
constexpr uint32_t kHealthCompRva = 0x4DB7B80;
constexpr const char* kPHealthComp =
    "B8 11 05 00 00 48 8D 15 ?? ?? ?? ?? C4 E2 78 F7 C1 4C 69 C0 38 02 00 00 41 8B 44 10 14 85 C0 74 ?? "
    "4C 01 C2 44 0F B6 42 4D 41 81 F8 FF 00 00 00 74 ?? 81 E1 FF FF 01 00 4C 8B 4A 20 0F AF C1";

// ---- engine layout (see docs) ----------------------------------------------------------------
constexpr int kCompFlags = 0x40;      // ped config flag bitsets (+0x10)
constexpr int kCompDamage = 0x20;     // damage component, +0x110 -> multiplier record
constexpr int kCompStamina = 0x25;    // stamina component, +0x38 drain, +0x3C regen
constexpr uint32_t kDmgRecord = 0x110, kDmgTable = 0xE4, kDmgStride = 12;
constexpr int kDmgElectric = 12;
constexpr int kFlagNoTakedown = 105, kFlagNoDragOut = 3;
constexpr float kWetBodyHeight = 1.99f;  // metres treated as "100 %"

// ---- proofs (lazy, cached; only fault-safe reads) --------------------------------------------
enum Proof { kArmor, kVisible, kFlags, kElectric, kWet, kPain, kStamina, kHeal, kProofCount };
std::atomic<int> g_proof[kProofCount];  // 0 unknown, 1 ok, 2 failed
uintptr_t g_healFn = 0;

bool LookupIs(uintptr_t fn, uint8_t comp) {
  return fn && mem::Match(fn, kPCompLookupHead) && mem::GetOr<uint8_t>(fn + 0x24, 0xFF) == comp;
}
uintptr_t Follow(uintptr_t at) {  // E8/E9 rel32 at `at`
  const uint8_t op = mem::GetOr<uint8_t>(at, 0);
  if (op != 0xE8 && op != 0xE9) return 0;
  const uintptr_t t = mem::CallTarget(at);
  return game::InText(t) ? t : 0;
}

bool Check(Proof p) {
  const int st = g_proof[p].load();
  if (st) return st == 1;
  if (!game::Ready()) return false;
  bool ok = false;
  switch (p) {
    case kArmor:
      ok = native::Proven(N::ARMOR_MAX, kPArmorGet) && native::Proven(N::ARMOR_GET, kPArmorGet) &&
           native::Proven(N::ARMOR_SET, kPArmorSet);
      break;
    case kVisible: ok = native::Proven(N::SET_VISIBLE, kPVisible) != 0; break;
    case kFlags: {
      const uintptr_t in = native::Inner(N::SET_CONFIG_FLAG, 0x39, kPFlag);
      const uintptr_t wk = in && mem::Match(in, kPFlagInner) ? Follow(in + 0x46) : 0;
      ok = wk && mem::Match(wk, kPFlagWorker) && LookupIs(Follow(wk + 0x18), kCompFlags);
      break;
    }
    case kElectric: {
      const uintptr_t in = native::Inner(N::DAMAGE_TYPE_MULT, 0x58, kPDmg);
      if (in && mem::Match(in, kPDmgInner)) {
        const uintptr_t res = Follow(in + 0x11), wr = Follow(in + 0x2F);
        ok = res && wr && mem::Match(res, kPDmgResolve) && mem::Match(wr, kPDmgWriter) &&
             LookupIs(Follow(res + 0x0F), kCompDamage) && mem::Match(Follow(res + 0x20), kPDmgRecord);
      }
      break;
    }
    case kWet: ok = native::Proven(N::WETNESS_HEIGHT, kPWet) && native::Has(N::CLEAR_WETNESS); break;
    case kPain: ok = native::Proven(N::PAIN_AUDIO_OFF, kPPainOff) && native::Proven(N::PLAY_PAIN, kPPain); break;
    case kStamina: {
      const uintptr_t d = native::Inner(N::STAMINA_DRAIN, 0x33, kPStam);
      const uintptr_t r = native::Inner(N::STAMINA_REGEN, 0x33, kPStam);
      ok = d && r && mem::Match(d, kPStamDrain) && mem::Match(r, kPStamRegen) &&
           LookupIs(Follow(d + 0x49), kCompStamina) && LookupIs(Follow(r + 0x43), kCompStamina);
      break;
    }
    case kHeal:
      g_healFn = ent::Fn("health record lookup", kHealthCompRva, kPHealthComp);
      ok = g_healFn != 0;
      break;
    default: break;
  }
  if (!ok) Log("player_extra: proof %d failed - that row stays off", (int)p);
  g_proof[p] = ok ? 1 : 2;
  return ok;
}

// ---- strings --------------------------------------------------------------------------------
CPV_STRINGS(kStrings) = {
    {"plx.sec.health", "Health & armour", "Vida e colete", "Salud y blindaje"},
    {"pl.heal", "Heal", "Curar", "Curar"},
    {"pl.heal.d", "Fills your health and clears a knocked-down or injured state. Does nothing once you are dead.", "Enche sua vida e tira o estado de ferido ou caído. Não funciona se você já morreu.", "Llena tu salud y quita el estado de herido o derribado. No sirve si ya has muerto."},
    {"pl.armor.refill", "Refill armour plates", "Recarregar placas do colete", "Recargar placas de blindaje"},
    {"pl.armor.refill.d", "Tops up every armour plate you are wearing to its maximum.", "Completa todas as placas de colete que você está usando.", "Rellena al máximo todas las placas de blindaje que llevas puestas."},
    {"pl.armor.inf", "Infinite armour", "Colete infinito", "Blindaje infinito"},
    {"pl.armor.inf.d", "Keeps the armour plates you wear topped up. Does not give you armour you don't have.", "Mantém cheias as placas de colete que você usa. Não dá colete se você não tiver.", "Mantiene llenas las placas que llevas. No te da blindaje si no lo tienes."},
    {"plx.sec.protect", "More protection", "Mais proteção", "Más protección"},
    {"pl.nograb", "Can't be grabbed", "Não pode ser agarrado", "No te pueden agarrar"},
    {"pl.nograb.d", "Enemies and police can't take you down, and nobody can drag you out of your vehicle.", "Inimigos e polícia não conseguem te derrubar, e ninguém te tira à força do veículo.", "Enemigos y policía no pueden reducirte, y nadie puede sacarte a la fuerza del vehículo."},
    {"pl.proof.electric", "Electric-proof", "À prova de choque", "A prueba de electricidad"},
    {"pl.proof.electric.d", "Stun guns, shocks and live wires do you no harm.", "Tasers, choques e fios energizados não te causam dano.", "Táseres, descargas y cables con corriente no te hacen daño."},
    {"plx.sec.char", "Look", "Aparência", "Aspecto"},
    {"pl.invisible", "Invisible", "Invisível", "Invisible"},
    {"pl.invisible.d", "Hides your character from view. Turn off to show it again.", "Esconde seu personagem. Desligue para ele aparecer de novo.", "Oculta a tu personaje. Desactívalo para que vuelva a verse."},
    {"pl.wetness", "Wet clothes", "Roupa molhada", "Ropa mojada"},
    {"pl.wetness.d", "Soaks your clothes up to this share of your height. Turn off to dry at once.", "Molha a roupa até essa parte da sua altura. Desligue para secar na hora.", "Moja la ropa hasta esa parte de tu altura. Desactívalo para secarte al instante."},
    {"pl.pain.mute", "Mute pain sounds", "Silenciar gemidos de dor", "Silenciar quejidos de dolor"},
    {"pl.pain.mute.d", "Your character no longer grunts or screams when hurt.", "Seu personagem não geme nem grita quando se machuca.", "Tu personaje ya no se queja ni grita al recibir daño."},
    {"pl.pain.pick", "Pain sound", "Som de dor", "Sonido de dolor"},
    {"pl.pain.pick.d", "Which of the game's pain sounds Play pain sound uses (0-13).", "Qual som de dor do jogo o Tocar som de dor usa (0-13).", "Qué sonido de dolor del juego usa Reproducir dolor (0-13)."},
    {"pl.pain.play", "Play pain sound", "Tocar som de dor", "Reproducir dolor"},
    {"pl.pain.play.d", "Your character makes the pain sound picked above.", "Seu personagem faz o som de dor escolhido acima.", "Tu personaje hace el sonido de dolor elegido arriba."},
    {"plx.sec.stamina", "Stamina tuning", "Ajuste de fôlego", "Ajuste de resistencia"},
    {"pl.stam.drain", "Stamina drain", "Gasto de fôlego", "Gasto de resistencia"},
    {"pl.stam.drain.d", "How fast sprinting, swimming and climbing use stamina (0x = never, 1x = normal).", "Quão rápido correr, nadar e escalar gastam fôlego (0x = nunca, 1x = normal).", "Lo rápido que correr, nadar y escalar gastan resistencia (0x = nunca, 1x = normal)."},
    {"pl.stam.regen", "Stamina recovery", "Recuperação de fôlego", "Recuperación de resistencia"},
    {"pl.stam.regen.d", "How fast stamina comes back after effort (1x = normal).", "Quão rápido o fôlego volta depois do esforço (1x = normal).", "Lo rápido que vuelve la resistencia tras el esfuerzo (1x = normal)."},
    {"plx.msg.healed", "Healed.", "Curado.", "Curado."},
    {"plx.msg.full", "Already at full health.", "A vida já está cheia.", "La salud ya está llena."},
    {"plx.msg.dead", "Too late: your character is dead.", "Tarde demais: seu personagem morreu.", "Demasiado tarde: tu personaje ha muerto."},
    {"plx.msg.armor", "Refilled %d armour plate(s).", "%d placa(s) de colete recarregada(s).", "%d placa(s) de blindaje recargada(s)."},
    {"plx.msg.noarmor", "You are not wearing any armour plates.", "Você não está usando placas de colete.", "No llevas placas de blindaje."},
    {"plx.msg.noped", "You are not in control of a character.", "Você não está controlando um personagem.", "No estás controlando a ningún personaje."},
};

// ---- settings --------------------------------------------------------------------------------
bool g_armorInf = false, g_noGrab = false, g_electric = false, g_invisible = false;
bool g_wet = false, g_painMute = false, g_drain = false, g_regen = false;
float g_wetPct = 100.f, g_drainMul = 0.f, g_regenMul = 3.f;
int g_painType = 0;

// What we applied, so switching off undoes exactly that, once.
struct Applied {
  Handle ped;
  bool invisible = false, painMute = false, wet = false;
  float wetPct = -1.f;
  bool flagOwned[2] = {false, false};  // nograb: flags we set (the game had them off)
  bool flagChecked = false;
  bool electric = false; float electricOrig = 1.f;
  bool drain = false, regen = false; float drainOrig = 1.f, regenOrig = 1.f;
  uint64_t tVis = 0, tFlags = 0, tElec = 0, tWet = 0, tArmor = 0;
} A;

constexpr int kNoGrabFlags[2] = {kFlagNoTakedown, kFlagNoDragOut};

bool Due(uint64_t& last, uint64_t now, uint64_t period) {
  if (now - last < period) return false;
  last = now;
  return true;
}
bool Sane(float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; }

// ---- engine reads (script thread) ----------------------------------------------------------
// Flag bit as the game stores it (component 0x40, bitset at +0x10). -1 if unreadable.
int FlagBit(int id) {
  const uintptr_t c = ent::Component(ent::LocalPlayer(), kCompFlags);
  if (!c) return -1;
  auto v = mem::Get<uint32_t>(c + 0x10 + (uintptr_t)(id >> 5) * 4);
  if (!v) return -1;
  return (int)((*v >> (id & 31)) & 1);
}
// Current electric damage multiplier (1.0 = no record yet, the game's default).
bool ElectricMult(float& out) {
  const uintptr_t c = ent::Component(ent::LocalPlayer(), kCompDamage);
  if (!c) return false;
  const uintptr_t rec = ent::RdPtr(c + kDmgRecord);
  if (!rec) { out = 1.f; return true; }
  auto v = mem::Get<float>(rec + kDmgTable + kDmgElectric * kDmgStride);
  if (!v || !Sane(*v, 0.f, 100.f)) return false;
  out = *v;
  return true;
}
uintptr_t StaminaComp() { return ent::Component(ent::LocalPlayer(), kCompStamina); }

// ---- armour -----------------------------------------------------------------------------------
// Tops up worn plates; returns how many were raised, -1 when no plate is worn.
int RefillArmor(Handle ped) {
  int worn = 0, raised = 0;
  for (int slot = 0; slot < 6; ++slot) {
    const float mx = native::Call<float>(N::ARMOR_MAX, ped, slot);
    if (!(mx > 0.f) || !std::isfinite(mx)) continue;
    ++worn;
    const float cur = native::Call<float>(N::ARMOR_GET, ped, slot);
    if (std::isfinite(cur) && cur >= mx - 0.1f) continue;
    native::Call(N::ARMOR_SET, ped, mx, slot);
    ++raised;
  }
  return worn ? raised : -1;
}

// ---- heal -------------------------------------------------------------------------------------
// The local player's health record (state at +0xA8) and its values block (+0x38 max, +0x40 health).
bool HealthRecord(uintptr_t& rec, uintptr_t& vals) {
  rec = vals = 0;
  const uintptr_t e = ent::LocalPlayer();
  if (!e || !g_healFn) return false;
  uint64_t comp = 0;
  if (!ent::Invoke(g_healFn, &comp, ent::Id(e)) || !ent::Ok(comp)) return false;
  if ((ent::Rd<uint64_t>(comp + 8) & ~0xFull) != e) return false;  // not ours
  rec = ent::RdPtr(comp + 0x20);
  vals = rec ? ent::RdPtr(rec + 0x68) : 0;
  return vals != 0;
}

enum class Heal { Done, Full, Dead, Fail };
Heal DoHeal() {
  uintptr_t rec, vals;
  if (!HealthRecord(rec, vals)) return Heal::Fail;
  const uint32_t state = ent::Rd<uint32_t>(rec + 0xA8, 0xFF);
  if (state > 6) return Heal::Fail;
  if (state == 6) return Heal::Dead;
  const float mx = ent::Rd<float>(vals + 0x38, -1.f), cur = ent::Rd<float>(vals + 0x40, -1.f);
  if (!Sane(mx, 1.f, 100000.f) || !std::isfinite(cur)) return Heal::Fail;
  bool changed = false;
  if (cur < mx) changed |= mem::Put<float>(vals + 0x40, mx);
  if (state >= 1 && state <= 5) changed |= mem::Put<uint32_t>(rec + 0xA8, 0u);
  return changed ? Heal::Done : Heal::Full;
}

// ---- restore helpers -------------------------------------------------------------------------
void RestoreFlags(Handle ped) {
  for (int i = 0; i < 2; ++i)
    if (A.flagOwned[i]) { native::Call(N::SET_CONFIG_FLAG, ped, kNoGrabFlags[i], false); A.flagOwned[i] = false; }
  A.flagChecked = false;
}

// Undo everything held on `ped`. `same` = ped is still the local player's (stamina is component
// memory reached through the local player, so it is only restored while that holds).
void RestoreOn(Handle ped, bool same) {
  if (!ped.Valid()) return;
  if (A.invisible) native::Call(N::SET_VISIBLE, ped, true, true);
  if (A.painMute) native::Call(N::PAIN_AUDIO_OFF, ped, false);
  if (A.wet) native::Call(N::CLEAR_WETNESS, ped);
  RestoreFlags(ped);
  if (A.electric) native::Call(N::DAMAGE_TYPE_MULT, ped, kDmgElectric, A.electricOrig);
  if (same && StaminaComp()) {
    if (A.drain) native::Call(N::STAMINA_DRAIN, ped, A.drainOrig);
    if (A.regen) native::Call(N::STAMINA_REGEN, ped, A.regenOrig);
  }
}

// ---- tick ----------------------------------------------------------------------------------------
void Tick() {
  const world::Snapshot s = world::Snap();
  if (!s.valid) return;
  const Handle ped = s.ped;
  const uint64_t now = NowMs();
  if (ped != A.ped) {
    RestoreOn(A.ped, false);
    A = Applied{};
    A.ped = ped;
  }

  if (g_invisible && Check(kVisible)) {
    if (!A.invisible || Due(A.tVis, now, 1000)) { native::Call(N::SET_VISIBLE, ped, false, true); A.invisible = true; }
  } else if (A.invisible) {
    native::Call(N::SET_VISIBLE, ped, true, true);
    A.invisible = false;
  }

  if (g_painMute && Check(kPain)) {
    if (!A.painMute) { native::Call(N::PAIN_AUDIO_OFF, ped, true); A.painMute = true; }
  } else if (A.painMute) {
    native::Call(N::PAIN_AUDIO_OFF, ped, false);
    A.painMute = false;
  }

  if (g_wet && Check(kWet)) {
    const float pct = std::clamp(g_wetPct, 0.f, 100.f);
    if (pct != A.wetPct || Due(A.tWet, now, 1000)) {
      native::Call(N::WETNESS_HEIGHT, ped, pct / 100.f * kWetBodyHeight);
      A.wet = true;
      A.wetPct = pct;
    }
  } else if (A.wet) {
    native::Call(N::CLEAR_WETNESS, ped);
    A.wet = false;
    A.wetPct = -1.f;
  }

  if (g_noGrab && Check(kFlags)) {
    if (!A.flagChecked) {  // take only the flags the game does not already hold
      bool readable = true;
      for (int i = 0; i < 2; ++i) {
        const int bit = FlagBit(kNoGrabFlags[i]);
        if (bit < 0) { readable = false; break; }
        A.flagOwned[i] = bit == 0;
      }
      if (readable) {
        A.flagChecked = true;
        for (int i = 0; i < 2; ++i)
          if (A.flagOwned[i]) native::Call(N::SET_CONFIG_FLAG, ped, kNoGrabFlags[i], true);
      } else {
        A.flagOwned[0] = A.flagOwned[1] = false;
      }
    } else if (Due(A.tFlags, now, 1000)) {
      for (int i = 0; i < 2; ++i)
        if (A.flagOwned[i] && FlagBit(kNoGrabFlags[i]) == 0) native::Call(N::SET_CONFIG_FLAG, ped, kNoGrabFlags[i], true);
    }
  } else if (A.flagChecked) {
    RestoreFlags(ped);
  }

  if (g_electric && Check(kElectric)) {
    if (!A.electric) {
      float orig = 1.f;
      if (ElectricMult(orig)) {
        A.electricOrig = orig;  // put back exactly what the game had
        native::Call(N::DAMAGE_TYPE_MULT, ped, kDmgElectric, 0.f);
        A.electric = true;
      }
    } else if (Due(A.tElec, now, 1000)) {
      float cur = 0.f;
      if (ElectricMult(cur) && cur != 0.f) native::Call(N::DAMAGE_TYPE_MULT, ped, kDmgElectric, 0.f);
    }
  } else if (A.electric) {
    native::Call(N::DAMAGE_TYPE_MULT, ped, kDmgElectric, A.electricOrig);
    A.electric = false;
  }

  // Stamina multipliers: the game's worker writes component 0x25 without a null check, so we
  // only call while that component exists on the local player.
  const bool stamOk = (g_drain || g_regen || A.drain || A.regen) && Check(kStamina);
  const uintptr_t sc = stamOk ? StaminaComp() : 0;
  if (sc) {
    if (g_drain) {
      if (!A.drain) { const float o = ent::Rd<float>(sc + 0x38, 1.f); A.drainOrig = Sane(o, 0.f, 100.f) ? o : 1.f; A.drain = true; }
      const float want = std::clamp(g_drainMul, 0.f, 1.f);
      if (ent::Rd<float>(sc + 0x38, -1.f) != want) native::Call(N::STAMINA_DRAIN, ped, want);
    } else if (A.drain) {
      native::Call(N::STAMINA_DRAIN, ped, A.drainOrig);
      A.drain = false;
    }
    if (g_regen) {
      if (!A.regen) { const float o = ent::Rd<float>(sc + 0x3C, 1.f); A.regenOrig = Sane(o, 0.f, 100.f) ? o : 1.f; A.regen = true; }
      const float want = std::clamp(g_regenMul, 1.f, 10.f);
      if (ent::Rd<float>(sc + 0x3C, -1.f) != want) native::Call(N::STAMINA_REGEN, ped, want);
    } else if (A.regen) {
      native::Call(N::STAMINA_REGEN, ped, A.regenOrig);
      A.regen = false;
    }
  }

  if (g_armorInf && Check(kArmor) && Due(A.tArmor, now, 500)) RefillArmor(ped);
}

void RestoreAll() {
  const world::Snapshot s = world::Snap();
  if (s.valid && s.ped == A.ped) RestoreOn(A.ped, true);
  A = Applied{};
}

void WithPed(std::function<void(Handle)> fn) {
  script::Run([fn = std::move(fn)] {
    const world::Snapshot s = world::Snap();
    if (!s.valid) { ui::NotifyKey("plx.msg.noped"); return; }
    fn(s.ped);
  });
}
}  // namespace

namespace cpv::health {
bool Ready() { return Check(kHeal); }
// Health only: the injured / knocked-down state is the game's to manage (scripted knock-downs and
// deaths must still happen, see docs/features/player_extra.md "Infinite health").
int Refill() {
  uintptr_t rec, vals;
  if (!Check(kHeal) || !HealthRecord(rec, vals)) return -2;
  const uint32_t state = ent::Rd<uint32_t>(rec + 0xA8, 0xFF);
  if (state > 6) return -2;
  if (state == 6) return -1;
  const float mx = ent::Rd<float>(vals + 0x38, -1.f), cur = ent::Rd<float>(vals + 0x40, -1.f);
  if (!Sane(mx, 1.f, 100000.f) || !std::isfinite(cur)) return -2;
  if (cur >= mx) return 0;
  return mem::Put<float>(vals + 0x40, mx) ? 1 : -2;
}
uintptr_t Values() { uintptr_t r, v; return Check(kHeal) && HealthRecord(r, v) ? v : 0; }
uintptr_t Record() { uintptr_t r, v; return Check(kHeal) && HealthRecord(r, v) ? r : 0; }
}  // namespace cpv::health

CPV_GROUP(PlayerExtra, 6) {
  i18n::Add(kStrings);
  auto ok = [](Proof p) { return [p] { return Check(p); }; };
  auto& p = ui::Tab("player");

  p.Separator("plx.sec.health");
  p.Action("pl.heal", [] {
    script::Run([] {
      if (!world::Snap().valid) { ui::NotifyKey("plx.msg.noped"); return; }
      switch (DoHeal()) {
        case Heal::Done: ui::NotifyKey("plx.msg.healed"); break;
        case Heal::Full: ui::NotifyKey("plx.msg.full"); break;
        case Heal::Dead: ui::NotifyKey("plx.msg.dead"); break;
        default: ui::NotifyKey("common.failed"); break;
      }
    });
  }).When(ok(kHeal), "common.unavailable");
  p.Action("pl.armor.refill", [] {
    WithPed([](Handle ped) {
      const int n = RefillArmor(ped);
      if (n < 0) ui::NotifyKey("plx.msg.noarmor");
      else ui::NotifyKey("plx.msg.armor", n);
    });
  }).When(ok(kArmor), "common.unavailable");
  p.Toggle("pl.armor.inf", &g_armorInf).When(ok(kArmor), "common.unavailable");

  p.Separator("plx.sec.protect");
  p.Toggle("pl.nograb", &g_noGrab).When(ok(kFlags), "common.unavailable");
  p.Toggle("pl.proof.electric", &g_electric).When(ok(kElectric), "common.unavailable");

  p.Separator("plx.sec.char");
  // pl.invisible removed: 0xB7EC78A51FA7F137 is SET_ENTITY_COLLISION (its worker toggles the
  // physics instance and the no-collision bit), not visibility. See docs/features/player_extra.md.
  p.ToggleFloat("pl.wetness", &g_wet, &g_wetPct, 10.f, 100.f, 10.f, "%.0f%%").When(ok(kWet), "common.unavailable");

  p.Separator("plx.sec.stamina");
  p.ToggleFloat("pl.stam.drain", &g_drain, &g_drainMul, 0.f, 1.f, 0.05f, "%.2fx").When(ok(kStamina), "common.unavailable");
  p.ToggleFloat("pl.stam.regen", &g_regen, &g_regenMul, 1.f, 10.f, 0.5f, "%.1fx").When(ok(kStamina), "common.unavailable");

  script::Every("player.extra", &Tick);
  features::OnShutdown([] { script::RunSync(&RestoreAll, 800); });
}
