// cpVICE - Weapons tab > Weapon handling (recoil, spread, magazine, range, full auto, finish).
// Mechanism and status of every item: docs/features/weapon_handling.md.
//
// Two layers:
//  * Natives (layout read from each game handler, values from the reference's own call sites):
//    accuracy floor, weapon tint index / RGB tint, flashlight, weapon visibility, held-gun damage.
//  * Engine memory, reproduced from the reference trainer's "held weapon path": the weapon in the
//    local player's hand is found with two game functions (slot key 0x2533CE0, weapon lookup
//    0xA1BA40), both byte-proven together with the leaf/tail they jump into. From that weapon
//    object we reach its clip record (magazine), its weapon data (accuracy, camera shake, range,
//    bullet speed) and its trigger flags. Weapon data is SHARED by every character carrying the
//    same gun, so every write is snapshotted and restored when the item goes off, the gun in your
//    hand changes, or the trainer unloads; a value the game changed itself is never overwritten
//    on restore.
// Every proof that fails turns its rows grey ("common.unavailable"); every read/write is SEH-safe.
// Proof patterns never include gs:[...] (TLS) bytes, which the host may rewrite at load time.
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <algorithm>
#include <array>
#include <mutex>
#include <cmath>
#include <vector>

using namespace cpv;

namespace {
namespace N {
constexpr uint64_t SET_PLAYER_ACCURACY_FLOOR = 0x04319582B1596E77;  // (u8 player @0, float @8)
constexpr uint64_t GET_WEAPON_ENTITY = 0x650F4A03C4C6F56C;          // (Handle ped @0, int @0x10) -> Handle
constexpr uint64_t SET_WEAPON_TINT_INDEX = 0xACDB2FCC68E25FFA;      // (Handle weapon @0, int @0x10)
constexpr uint64_t SET_ENTITY_TINT_RGB = 0xF572D40E6E37C972;        // (Handle @0, int r @0x10, g @0x18, b @0x20)
constexpr uint64_t SET_WEAPON_VISIBLE = 0x0212658FF8DA5B33;         // (Handle ped @0, bool @0x10, bool @0x18, bool @0x20)
constexpr uint64_t SET_WEAPON_FLASHLIGHT = 0xE5A04550431A6AC8;      // (Handle weapon @0, bool @0x10)
constexpr uint64_t SET_WEAPON_DAMAGE_MULT = 0x8260873322470EBB;     // (Handle ped @0, u32 weapon @0x10, float @0x18)
}  // namespace N

// Handler prefixes (lock + argument reads). rel32 operands wildcarded.
constexpr const char* kAccFloorH =
    "56 57 48 83 EC 28 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 C5 FA 10 48 08 8A 08 E8";
constexpr const char* kWeaponEntH =
    "56 57 53 48 83 EC 30 83 79 10 00 48 89 CE 78 ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8B 06 8B 78 10 48 8B 08 48 8B 40 08";
constexpr const char* kTintIdxH =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 48 8D 4C 24 20 C5 F8 10 00 8B 50 10 C5 F8 29 01 E8";
constexpr const char* kTintRgbH =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 48 8D 4C 24 20 C5 F8 10 00 44 8B 48 20 44 8B 40 18 8B 50 10";
constexpr const char* kVisibleH =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 48 8D 4C 24 20 83 78 20 00 C5 F8 10 00 41 0F 95 C1 83 78 18 00 41 0F 95 C0 83 78 10 00";
constexpr const char* kFlashH =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 48 8D 4C 24 20 C5 F8 10 00 83 78 10 00 0F 95 C2";
constexpr const char* kDmgMultH =
    "56 48 83 EC 40 C5 F8 29 74 24 30 83 79 10 00 48 89 CE 78 ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8B 06 C5 FA 10 70 18 8B 70 10 48 8B 08 48 8B 40 08";

// ---- held weapon path (game RVAs, 1.0.2.1) -------------------------------------------------
// slotKey(rcx = weaponComponent+0x1410, edx = hand) -> key*; lookup(ecx = entity id, rdx = key*) -> weapon.
constexpr uint32_t kSlotKey = 0x2533CE0;
constexpr const char* kSlotKeyProof =
    "48 83 EC 28 E8 ?? ?? ?? ?? 48 8D 48 08 48 85 C0 48 8D 05 ?? ?? ?? ?? 48 0F 45 C1 48 83 C4 28 C3";
constexpr uint32_t kSlotLeaf = 0x5097680;  // == CallTarget(slotKey+4)
constexpr const char* kSlotLeafProof =
    "83 FA 11 77 ?? 89 D0 0F B6 84 01 88 00 00 00 48 3D FF 00 00 00 74 ?? 48 8B 49 78 48 8B 04 C1 C3";
constexpr uint32_t kLookup = 0xA1BA40;
constexpr const char* kLookupProof =
    "48 83 EC 28 48 8B 02 4C 8B 42 08 48 89 C2 E8 ?? ?? ?? ?? 48 8B 00 48 85 C0 74 ?? 8B 50 18 "
    "48 81 FA FF FF 01 00 74 ?? 48 8B 05 ?? ?? ?? ?? 89 D1 81 E1 FF FF 01 00 4C 8B 40 28 45 8B 04 88";
constexpr uint32_t kLookupTail = 0x523F870;  // jmp at lookup+0x6F
constexpr const char* kLookupTailProof = "48 83 EC 28 E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B 80 08 1F 00 00";
constexpr uint32_t kCompLookup = 0x4F39FD0;  // == CallTarget(tail+4)
constexpr const char* kCompLookupProof =
    "89 C8 25 00 00 3E 00 3D 00 00 08 00 75 ?? 81 E1 FF FF 01 00 0F AF 0D ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? "
    "83 C1 1D 0F B7 04 48 48 3D FF FF 00 00 74 ?? 48 8B 0D ?? ?? ?? ?? 48 0F AF 81 D8 01 00 00 48 03 81 D0 01 00 00 C3";
// Consumers of the weapon data fields we write (proofs that the offsets are the game's):
constexpr uint32_t kAccSite = 0x1901507;  // resolves the accuracy record by hash (weapon data +0x90/+0x94)
constexpr const char* kAccSiteProof =
    "41 8B 96 94 00 00 00 48 8D 4E 70 E8 ?? ?? ?? ?? 41 8B 96 90 00 00 00 48 8D 4E 68 E8 ?? ?? ?? ??";
constexpr uint32_t kAccLookup = 0x1901D60;
constexpr const char* kAccLookupProof =
    "56 57 53 85 D2 74 ?? 4C 8B 0D ?? ?? ?? ?? 4D 85 C9 0F 84 ?? ?? ?? ?? 41 80 79 20 01 75 ?? 41 80 79 21 01 75 ?? "
    "45 8B 41 14 4D 85 C0 0F 84 ?? ?? ?? ?? 4D 8B 49 18 4C 8B 15 ?? ?? ?? ??";
constexpr uint32_t kShakeSite = 0x420D995;  // camera code reading the shake hashes at data +0x22C/+0x230 and [+0x18]+0x10 +0x94
constexpr const char* kShakeSiteProof =
    "8B A8 20 02 00 00 E8 ?? ?? ?? ?? 49 8B 4E 18 84 C0 74 07 B8 30 02 00 00 EB 05 B8 2C 02 00 00 "
    "48 85 C9 74 0E 48 8B 49 10 8B 91 94 00 00 00 85 D2 75 0F 49 8B 4E 28 48 8B 49 28 48 8B 49 10 8B 14 01";
constexpr uint32_t kRangeFn = 0x5FDA70;  // range getter: per-ammo override or weapon data +0x194, fields +0x10/+0x1C
constexpr const char* kRangeFnProof =
    "41 57 41 56 56 57 55 53 48 83 EC 38 C5 F8 29 74 24 20 48 89 CE 0F B7 89 18 01 00 00 41 83 F8 FF 44 89 C3 "
    "0F 95 C0 44 39 C1 40 0F 97 C5 40 20 C5 40 80 FD 01 0F 85 ?? ?? ?? ?? 48 8B 86 10 01 00 00 48 8B 04 D8 "
    "48 85 C0 0F 84 ?? ?? ?? ?? 48 8B 40 10 48 8B 80 E8 00 00 00 4C 8B 76 10 48 85 C0 4D 8D BE 94 01 00 00 "
    "49 0F 44 C7 C5 FA 10 70 10";
constexpr uint32_t kTrigger = 0x12F777D;  // player trigger logic: flag test (bit 1 = automatic) on [weapon+0x28]
constexpr const char* kTriggerProof =
    "E8 ?? ?? ?? ?? 48 85 C0 0F 84 ?? ?? ?? ?? 48 8B 48 28 BA 01 00 00 00 49 89 C6 E8 ?? ?? ?? ?? "
    "F6 C3 02 0F 94 C1 84 C8 0F 85 ?? ?? ?? ?? 49 8B 86 80 07 00 00 48 85 C0 0F 84 ?? ?? ?? ?? 48 8B 48 58 BA 32 5E 7A 29 E8";
constexpr uint32_t kFlagTest = 0x50E1330;  // bt [rcx+0x74+(n>>5)*4], n
constexpr const char* kFlagTestProof = "89 D0 C1 E8 05 8B 44 81 74 0F A3 D0 0F 92 C0 C3";
constexpr uint32_t kBulletStep = 0x2526430;  // bullet step: speed = weapon data +0x12C
constexpr const char* kBulletStepProof =
    "56 57 53 48 83 EC 20 48 8B 59 28 48 89 D6 8A 91 58 10 00 00 48 89 CF 48 89 D9 E8 ?? ?? ?? ?? 84 C0 "
    "0F 84 ?? ?? ?? ?? C5 FA 10 86 F4 00 00 00 C5 F0 57 C9 C5 F8 2E C1 77 10 48 8B 43 28 48 8B 40 10 "
    "C5 FA 10 80 2C 01 00 00";

constexpr int kWeaponComp = 0x4B;
constexpr uint32_t kUnarmed = 0xA2719263;
constexpr float kMaxRange = 1500.f;
constexpr float kFastBullet = 20000.f;

CPV_STRINGS(kStrings) = {
    {"wep.x.handling", "Weapon handling", "Manuseio de armas", "Manejo de armas"},
    {"wep.x.handling.d", "Recoil, spread, magazine, range, firing mode and the look of the gun in your hands.", "Recuo, dispersão, pente, alcance, modo de disparo e o visual da arma na sua mão.", "Retroceso, dispersión, cargador, alcance, modo de disparo y el aspecto del arma en tu mano."},
    {"wh.sec.aim", "Aim", "Mira", "Puntería"},
    {"wh.sec.fire", "Firing", "Disparo", "Disparo"},
    {"wh.sec.mag", "Magazine", "Pente", "Cargador"},
    {"wh.sec.look", "Gun look", "Visual da arma", "Aspecto del arma"},
    {"wh.sec.dmg", "Damage", "Dano", "Daño"},
    {"wh.status", "Gun in hand", "Arma na mão", "Arma en mano"},
    {"wh.status.d", "The game's id for the gun you are holding, and its magazine.", "O código do jogo para a arma que você segura e o pente dela.", "El código del juego para el arma que sostienes y su cargador."},
    {"wh.msg.none", "None", "Nenhuma", "Ninguna"},
    {"wep.nospread", "No spread", "Sem dispersão", "Sin dispersión"},
    {"wep.nospread.d", "Shots go exactly where you aim, even in long bursts. Changes the gun's shared data while it is in your hands.", "Os tiros vão exatamente para onde você mira, mesmo em rajadas longas. Altera os dados da arma enquanto ela está na sua mão.", "Los disparos van justo adonde apuntas, incluso en ráfagas largas. Cambia los datos del arma mientras está en tus manos."},
    {"wep.norecoil", "No recoil", "Sem recuo", "Sin retroceso"},
    {"wep.norecoil.d", "Firing no longer shakes the camera and quick shots stay as accurate as the first one.", "Atirar não sacode mais a câmera e tiros rápidos ficam tão precisos quanto o primeiro.", "Disparar ya no sacude la cámara y los disparos rápidos son tan precisos como el primero."},
    {"wep.playeracc", "Steady aim", "Mira firme", "Puntería firme"},
    {"wep.playeracc.d", "Raises your own accuracy floor through the game's setting for players. Characters around you are not changed.", "Aumenta o seu piso de precisão pela configuração do jogo para jogadores. Os outros personagens não mudam.", "Sube tu precisión mínima con el ajuste del juego para jugadores. Los demás personajes no cambian."},
    {"wep.fullauto", "Full auto", "Automático total", "Automático total"},
    {"wep.fullauto.d", "Semi-automatic guns keep firing while you hold the trigger. Bolt and pump guns are left alone.", "Armas semiautomáticas continuam atirando enquanto você segura o gatilho. Armas de ferrolho e pump não mudam.", "Las armas semiautomáticas siguen disparando mientras mantienes el gatillo. Las de cerrojo y corredera no cambian."},
    {"wfx.instant", "Fast bullets", "Balas rápidas", "Balas rápidas"},
    {"wfx.instant.d", "Your gun's bullets fly much faster, so moving and distant targets are easier to hit.", "As balas da sua arma voam muito mais rápido, então alvos em movimento e distantes ficam mais fáceis.", "Las balas de tu arma vuelan mucho más rápido, así que los blancos lejanos o en movimiento son más fáciles."},
    {"wfx.range", "Long range", "Longo alcance", "Largo alcance"},
    {"wfx.range.d", "The gun in your hands reaches up to 1,500 m. Damage still drops with distance unless No damage falloff is on.", "A arma na sua mão alcança até 1.500 m. O dano ainda cai com a distância, a menos que Sem perda de dano esteja ligado.", "El arma en tus manos llega hasta 1.500 m. El daño sigue bajando con la distancia salvo con Sin pérdida de daño activado."},
    {"wep.noreload", "No reload", "Sem recarregar", "Sin recargar"},
    {"wep.noreload.d", "The magazine is kept full from the ammo you carry, so you never stop to reload. Use with Infinite ammo for a gun that never empties.", "O pente fica sempre cheio com a munição que você carrega, então você nunca para para recarregar. Use com Munição infinita para nunca esvaziar.", "El cargador se mantiene lleno con la munición que llevas, así que nunca paras a recargar. Úsalo con Munición infinita para no vaciarlo nunca."},
    {"wep.instreload", "Instant reload", "Recarga instantânea", "Recarga instantánea"},
    {"wep.instreload.d", "When the magazine runs dry it is refilled at once from the ammo you carry.", "Quando o pente esvazia, ele é reabastecido na hora com a munição que você carrega.", "Cuando el cargador se vacía se rellena al instante con la munición que llevas."},
    {"wep.tint.idx", "Weapon finish", "Acabamento da arma", "Acabado del arma"},
    {"wep.tint.idx.d", "Applies one of the game's finish numbers (0-31) to the gun in your hands. Not saved; back to normal when off.", "Aplica um dos números de acabamento do jogo (0-31) na arma da sua mão. Não fica salvo; volta ao normal ao desligar.", "Aplica uno de los números de acabado del juego (0-31) al arma en tus manos. No se guarda; vuelve a la normalidad al apagarlo."},
    {"wep.tint.rgb", "Colour tint", "Tingimento colorido", "Tinte de color"},
    {"wep.tint.rgb.d", "Tints the gun in your hands with the chosen hue (0-359). Back to normal when off.", "Tinge a arma da sua mão com o tom escolhido (0-359). Volta ao normal ao desligar.", "Tiñe el arma en tus manos con el tono elegido (0-359). Vuelve a la normalidad al apagarlo."},
    {"wep.tint.rainbow", "Rainbow tint", "Tingimento arco-íris", "Tinte arcoíris"},
    {"wep.tint.rainbow.d", "Cycles the gun's tint through every colour.", "Faz o tingimento da arma passar por todas as cores.", "Hace que el tinte del arma pase por todos los colores."},
    {"wep.flashlight", "Flashlight always on", "Lanterna sempre ligada", "Linterna siempre encendida"},
    {"wep.flashlight.d", "Keeps the light of a gun that has one switched on.", "Mantém ligada a lanterna de uma arma que tenha uma.", "Mantiene encendida la linterna de un arma que la tenga."},
    {"wep.invisible", "Invisible weapon", "Arma invisível", "Arma invisible"},
    {"wep.invisible.d", "Hides the gun in your hands; it still works.", "Esconde a arma da sua mão; ela continua funcionando.", "Oculta el arma en tus manos; sigue funcionando."},
    {"wep.nofalloff", "No damage falloff", "Sem perda de dano à distância", "Sin pérdida de daño a distancia"},
    {"wep.nofalloff.d", "Shots from the gun in your hands keep their full damage much farther out. Changes the gun's shared data while you hold it.", "Os tiros da arma na sua mão mantêm o dano total até bem mais longe. Altera os dados da arma enquanto você a segura.", "Los disparos del arma en tu mano mantienen todo su daño mucho más lejos. Cambia los datos del arma mientras la sostienes."},
    {"wep.pergun.dmg", "Held gun damage", "Dano da arma na mão", "Daño del arma en mano"},
    {"wep.pergun.dmg.d", "Multiplies the damage of the gun you are holding through the game's per-weapon setting. Reset when you switch gun or turn it off.", "Multiplica o dano da arma que você segura pela configuração do jogo por arma. Volta ao normal ao trocar de arma ou desligar.", "Multiplica el daño del arma que sostienes con el ajuste del juego por arma. Se reinicia al cambiar de arma o apagarlo."},
};

// ---- proofs ----------------------------------------------------------------------------------
struct Routes {
  int state = -1;  // -1 unchecked, 1 done
  uintptr_t slotKey = 0, lookup = 0;
  bool held = false, acc = false, shake = false, range = false, autoFire = false, bullet = false;
  bool nAcc = false, nEnt = false, nTint = false, nRgb = false, nVis = false, nFlash = false, nDmg = false;
} R;
std::atomic<bool> g_okHeld{false}, g_okAcc{false}, g_okShake{false}, g_okRange{false}, g_okAuto{false},
    g_okBullet{false}, g_okAccN{false}, g_okTint{false}, g_okRgb{false}, g_okVis{false}, g_okFlash{false}, g_okDmg{false};

bool At(uint32_t rva, const char* pat) { return mem::Match(game::Rva(rva), pat); }

void Prove() {
  if (R.state >= 0 || !game::Base()) return;
  R.state = 1;
  R.slotKey = ent::Fn("wh.slotkey", kSlotKey, kSlotKeyProof);
  R.lookup = ent::Fn("wh.lookup", kLookup, kLookupProof);
  const bool leaf = R.slotKey && mem::CallTarget(R.slotKey + 4) == game::Rva(kSlotLeaf) && At(kSlotLeaf, kSlotLeafProof);
  const uintptr_t tailJmp = R.lookup ? R.lookup + 0x6F : 0;
  const bool tail = tailJmp && mem::Match(tailJmp, "E9") && mem::RelTarget(tailJmp, 1, 5) == game::Rva(kLookupTail) &&
                    At(kLookupTail, kLookupTailProof) &&
                    mem::CallTarget(game::Rva(kLookupTail) + 4) == game::Rva(kCompLookup) && At(kCompLookup, kCompLookupProof);
  R.held = R.slotKey && R.lookup && leaf && tail;
  Log("wephandling: held weapon path %s (slotKey %d, lookup %d, leaf %d, tail %d)", R.held ? "ready" : "OFF",
      R.slotKey != 0, R.lookup != 0, leaf, tail);
  R.acc = R.held && At(kAccSite, kAccSiteProof) && mem::CallTarget(game::Rva(kAccSite) + 0xB) == game::Rva(kAccLookup) &&
          At(kAccLookup, kAccLookupProof);
  R.shake = R.held && At(kShakeSite, kShakeSiteProof);
  R.range = R.held && At(kRangeFn, kRangeFnProof);
  R.autoFire = R.held && At(kTrigger, kTriggerProof) && mem::CallTarget(game::Rva(kTrigger) + 0x1A) == game::Rva(kFlagTest) &&
               At(kFlagTest, kFlagTestProof);
  R.bullet = R.held && At(kBulletStep, kBulletStepProof);
  Log("wephandling: accuracy %s, recoil shake %s, range %s, full auto %s, bullet speed %s, magazine %s",
      R.acc ? "ready" : "OFF", R.shake ? "ready" : "OFF", R.range ? "ready" : "OFF", R.autoFire ? "ready" : "OFF",
      R.bullet ? "ready" : "OFF", R.held ? "ready" : "OFF");
  R.nAcc = native::Proven(N::SET_PLAYER_ACCURACY_FLOOR, kAccFloorH) != 0;
  R.nEnt = native::Proven(N::GET_WEAPON_ENTITY, kWeaponEntH) != 0;
  R.nTint = R.nEnt && native::Proven(N::SET_WEAPON_TINT_INDEX, kTintIdxH) != 0;
  R.nRgb = R.nEnt && native::Proven(N::SET_ENTITY_TINT_RGB, kTintRgbH) != 0;
  R.nVis = native::Proven(N::SET_WEAPON_VISIBLE, kVisibleH) != 0;
  R.nFlash = R.nEnt && native::Proven(N::SET_WEAPON_FLASHLIGHT, kFlashH) != 0;
  R.nDmg = native::Proven(N::SET_WEAPON_DAMAGE_MULT, kDmgMultH) != 0;
  Log("wephandling: natives accuracyFloor %d, weaponEntity %d, tint %d, rgb %d, visible %d, flashlight %d, damage %d",
      R.nAcc, R.nEnt, R.nTint, R.nRgb, R.nVis, R.nFlash, R.nDmg);
  g_okHeld = R.held; g_okAcc = R.acc; g_okShake = R.shake; g_okRange = R.range; g_okAuto = R.autoFire;
  g_okBullet = R.bullet; g_okAccN = R.nAcc; g_okTint = R.nTint; g_okRgb = R.nRgb; g_okVis = R.nVis;
  g_okFlash = R.nFlash; g_okDmg = R.nDmg;
}

// ---- the weapon in hand ----------------------------------------------------------------------
struct Held {
  uint32_t hash = 0;
  uintptr_t W = 0, X = 0, Y = 0, Z = 0;  // weapon object, its archetype, weapon info, weapon data
  int type = -1;                         // [Z+0x28]: 2 = gun, 3 = throwable
  uintptr_t clip = 0;                    // clip record: +0xC rounds in magazine, +0x10 rounds carried
  uint32_t clipSize = 0;
};

// Held weapon hash, read like the reference (component 0x4B, slot table at +0x1488).
uint32_t HeldHash(uintptr_t comp) {
  uint8_t blk[0x12] = {};
  if (!mem::Read(comp + 0x1488, blk, sizeof blk)) return 0;
  uintptr_t arr = 0;
  std::memcpy(&arr, blk, 8);
  const uint8_t slot = blk[0x10];
  if (slot > 0x11 || !ent::Ok(arr)) return 0;
  const uintptr_t item = ent::RdPtr(arr + slot * 8ull);
  if (!item) return 0;
  uintptr_t info = ent::RdPtr(item + 0x20);
  if (!info) info = ent::RdPtr(item + 0x70);
  const uintptr_t rec = info ? ent::RdPtr(info + 0x28) : 0;
  return rec ? ent::Rd<uint32_t>(rec + 0x20) : 0;
}

bool ResolveHeld(Held& h) {
  h = Held{};
  if (!R.held) return false;
  const uintptr_t ped = ent::LocalPlayer();
  if (!ped) return false;
  const uint32_t id = ent::Id(ped);
  if (ent::Kind(id) != ent::kKindPlayer) return false;
  const uintptr_t comp = ent::Component(ped, kWeaponComp);
  if (!comp) return false;
  const uint32_t hash = HeldHash(comp);
  if (!hash || hash == kUnarmed) return false;
  uint64_t key = 0, w = 0;
  if (!ent::Call(R.slotKey, &key, {(uint64_t)(comp + 0x1410), 0}) || !ent::Ok((uintptr_t)key)) return false;
  if (!ent::Call(R.lookup, &w, {(uint64_t)id, key}) || !ent::Ok((uintptr_t)w)) return false;
  const uintptr_t W = (uintptr_t)w;
  const uintptr_t X = ent::RdPtr(W + 0x28);
  const uintptr_t Y = X ? ent::RdPtr(X + 0x28) : 0;
  if (!Y || ent::Rd<uint32_t>(Y + 0x20) != hash) return false;  // the object must be the gun in hand
  h.hash = hash; h.W = W; h.X = X; h.Y = Y;
  const uintptr_t Z = ent::RdPtr(Y + 0x10);
  if (Z && ent::Rd<uint32_t>(Z + 8) == hash) {
    const uint32_t t = ent::Rd<uint32_t>(Z + 0x28, 0xFF);
    if (t <= 4) { h.Z = Z; h.type = (int)t; }
  }
  if (ent::Rd<uint8_t>(W + 0x11CB) & 2) {  // has a magazine
    const uintptr_t arr = ent::RdPtr(W + 0x328);
    const uint16_t cnt = ent::Rd<uint16_t>(W + 0x330);
    const uint32_t idx = ent::Rd<uint32_t>(W + 0x338, 0xFFFFFFFF);
    const uint32_t size = ent::Rd<uint32_t>(W + 0x11A0);
    if (arr && cnt >= 1 && cnt <= 64 && idx < cnt && size >= 1 && size <= 9999) {
      h.clip = arr + idx * 20ull;
      h.clipSize = size;
    }
  }
  return true;
}

// ---- reversible 4-byte writes on shared weapon data ------------------------------------------
struct Slot {
  uintptr_t at = 0;
  uint32_t orig = 0, mine = 0;
  uint32_t weapon = 0;
  const char* what = "";
  bool isFloat = true;
  bool seen = false;  // wanted this tick
};
std::vector<Slot> g_slots;

std::string Val(const Slot& s, uint32_t v) {
  char b[32];
  if (s.isFloat) { float f; std::memcpy(&f, &v, 4); snprintf(b, sizeof b, "%g", f); }
  else snprintf(b, sizeof b, "%08X", v);
  return b;
}

Slot* Find(uintptr_t at) {
  for (auto& s : g_slots) if (s.at == at) return &s;
  return nullptr;
}
// Original value of a field (ours if we patched it, else the live one).
uint32_t OrigOf(uintptr_t at, uint32_t def) {
  if (Slot* s = Find(at)) return s->orig;
  return ent::Rd<uint32_t>(at, def);
}
float OrigF(uintptr_t at) { uint32_t v = OrigOf(at, 0x7FC00000); float f; std::memcpy(&f, &v, 4); return f; }

void Want(uintptr_t at, uint32_t value, uint32_t weapon, const char* what, bool isFloat) {
  Slot* s = Find(at);
  const uint32_t cur = ent::Rd<uint32_t>(at, 0);
  if (!s) {
    if (g_slots.size() >= 64) return;
    g_slots.push_back(Slot{at, cur, cur, weapon, what, isFloat, false});
    s = &g_slots.back();
  } else if (cur != s->mine && cur != value) {
    Log("wephandling: %s - weapon %08X: the game changed it (%s); using it as the original", what, weapon, Val(*s, cur).c_str());
    s->orig = cur;
  }
  s->seen = true;
  if (cur == value) { s->mine = value; return; }
  if (mem::Put<uint32_t>(at, value)) {
    const bool landed = ent::Rd<uint32_t>(at, ~value) == value;
    Log("wephandling: %s - weapon %08X %s -> %s%s (shared by every character with this gun)", what, weapon,
        Val(*s, s->orig).c_str(), Val(*s, value).c_str(), landed ? "" : " - DID NOT LAND");
    s->mine = value;
  }
}
void WantF(uintptr_t at, float v, uint32_t weapon, const char* what) {
  uint32_t u; std::memcpy(&u, &v, 4);
  Want(at, u, weapon, what, true);
}

void RestoreSlot(const Slot& s, const char* why) {
  const uint32_t cur = ent::Rd<uint32_t>(s.at, s.mine);
  if (cur == s.mine && cur != s.orig) {
    mem::Put<uint32_t>(s.at, s.orig);
    Log("wephandling: %s - weapon %08X restored to %s (%s)", s.what, s.weapon, Val(s, s.orig).c_str(), why);
  } else if (cur != s.mine) {
    Log("wephandling: %s - weapon %08X left as the game set it (%s)", s.what, s.weapon, why);
  }
}
// Restores every slot not asked for this tick.
void SweepSlots(const char* why) {
  for (size_t i = 0; i < g_slots.size();) {
    if (!g_slots[i].seen) { RestoreSlot(g_slots[i], why); g_slots.erase(g_slots.begin() + (ptrdiff_t)i); continue; }
    g_slots[i].seen = false;
    i++;
  }
}
void RestoreAllSlots(const char* why) {
  for (auto& s : g_slots) RestoreSlot(s, why);
  g_slots.clear();
}

// ---- state -----------------------------------------------------------------------------------
bool g_noSpread = false, g_noRecoil = false, g_playerAcc = false, g_fullAuto = false, g_fast = false, g_range = false;
bool g_noReload = false, g_instReload = false, g_noFalloff = false;
bool g_tintOn = false, g_rgbOn = false, g_rainbow = false, g_flash = false, g_invisible = false, g_dmgOn = false;
int g_tint = 1, g_hue = 0;
float g_dmg = 2.f;

std::mutex g_statusMx;
std::string g_status;

int g_accState = 0;          // last sent accuracy floor: 0 none, 1 on
uint64_t g_accSent = 0;
Handle g_wpnEnt;             // last weapon entity we tinted / lit
int g_tintSent = -1;
uint32_t g_rgbSent = 0xFFFFFFFF;
bool g_flashSent = false, g_visSent = false;
uint32_t g_dmgHash = 0;
float g_dmgSent = 0.f;
Handle g_dmgPed;
std::array<bool, 4> g_logged{};

void HueRgb(float h, int& r, int& g, int& b) {
  h = std::fmod(std::max(h, 0.f), 360.f) / 60.f;
  const float x = 1.f - std::fabs(std::fmod(h, 2.f) - 1.f);
  float rr = 0, gg = 0, bb = 0;
  switch ((int)h) {
    case 0: rr = 1; gg = x; break;
    case 1: rr = x; gg = 1; break;
    case 2: gg = 1; bb = x; break;
    case 3: gg = x; bb = 1; break;
    case 4: rr = x; bb = 1; break;
    default: rr = 1; bb = x; break;
  }
  r = (int)(rr * 255.f); g = (int)(gg * 255.f); b = (int)(bb * 255.f);
}

// Weapon data writes for the gun in hand.
void ApplyData(const Held& h) {
  const bool gun = h.Z && h.type == 2;
  // Accuracy record: [Y+0x68], hash at +0x20 must equal [Z+0x90]. Fields: +0x24 spread,
  // +0x4C base inaccuracy, +0x50 recoil inaccuracy (reference 0x1805096a2 windows).
  if (R.acc && gun && (g_noSpread || g_noRecoil)) {
    const uintptr_t A = ent::RdPtr(h.Y + 0x68);
    const uint32_t accHash = ent::Rd<uint32_t>(h.Z + 0x90);
    if (A && accHash && ent::Rd<uint32_t>(A + 0x20) == accHash) {
      const float spread = OrigF(A + 0x24), base = OrigF(A + 0x4C), recoil = OrigF(A + 0x50);
      if (spread >= 0.f && spread <= 100.f && base >= -1.f && base <= 10.f && recoil >= -1.f && recoil <= 10.f) {
        if (g_noSpread) {
          WantF(A + 0x24, 0.f, h.hash, "accuracy spread");
          WantF(A + 0x4C, 0.f, h.hash, "accuracy base inaccuracy");
          WantF(A + 0x50, 0.f, h.hash, "accuracy recoil inaccuracy");
        } else {
          WantF(A + 0x50, base, h.hash, "accuracy recoil inaccuracy");  // recoil never grows past the first shot
        }
      } else if (!g_logged[0]) {
        g_logged[0] = true;
        Log("wephandling: accuracy %08X reads spread %g, base %g, recoil %g - not an accuracy record, not writing", accHash, spread, base, recoil);
      }
    }
  }
  // Recoil camera shake: hashes at Z+0x22C, Z+0x230 and [[W+0x18]+0x10]+0x94 -> 0 (none).
  if (R.shake && gun && g_noRecoil) {
    const float fov = OrigF(h.Z + 0x228), amp = OrigF(h.Z + 0x238);
    const uint32_t minTime = ent::Rd<uint32_t>(h.Z + 0x234, 0xFFFFFFFF);
    if (fov >= 1.f && fov <= 179.f && minTime <= 600000 && amp >= -10.f && amp <= 100.f) {
      if (OrigOf(h.Z + 0x22C, 0)) Want(h.Z + 0x22C, 0, h.hash, "recoil shake A", false);
      if (OrigOf(h.Z + 0x230, 0)) Want(h.Z + 0x230, 0, h.hash, "recoil shake B", false);
      const uintptr_t p = ent::RdPtr(h.W + 0x18);
      const uintptr_t s = p ? ent::RdPtr(p + 0x10) : 0;
      if (s && OrigOf(s + 0x94, 0)) Want(s + 0x94, 0, h.hash, "recoil shake C", false);
    } else if (!g_logged[1]) {
      g_logged[1] = true;
      Log("wephandling: recoil shake - weapon %08X camera block reads fov %g, min time %u, amplitude %g - not writing", h.hash, fov, minTime, amp);
    }
  }
  // Range: per-ammo override [[[Y+0x110][idx]]+0x10]+0xE8 or Z+0x194; fields +0x10 and +0x1C.
  if (R.range && gun && g_range) {
    uintptr_t rr = 0;
    const uint32_t idx = ent::Rd<uint32_t>(h.W + 0x14, 0xFFFFFFFF);
    const uint16_t cnt = ent::Rd<uint16_t>(h.Y + 0x118);
    if (idx != 0xFFFFFFFF && idx < cnt) {
      const uintptr_t arr = ent::RdPtr(h.Y + 0x110);
      const uintptr_t e = arr ? ent::RdPtr(arr + idx * 8ull) : 0;
      const uintptr_t e2 = e ? ent::RdPtr(e + 0x10) : 0;
      rr = e2 ? ent::RdPtr(e2 + 0xE8) : 0;
    }
    if (!rr) rr = h.Z + 0x194;
    const float a = OrigF(rr + 0x10), b = OrigF(rr + 0x1C);
    if (a >= 1.f && a <= 20000.f && b >= 0.f && b <= 20000.f) {
      if (a < kMaxRange) WantF(rr + 0x10, kMaxRange, h.hash, "max range");
      if (b < kMaxRange) WantF(rr + 0x1C, kMaxRange, h.hash, "max range (second)");
    } else if (!g_logged[2]) {
      g_logged[2] = true;
      Log("wephandling: max range - weapon %08X reads range %g / %g, not writing", h.hash, a, b);
    }
  }
  // Bullet speed: Z+0x12C (read by the bullet step 0x2526430).
  if (R.bullet && gun && g_fast) {
    const float v = OrigF(h.Z + 0x12C);
    if (v >= 10.f && v < kFastBullet) WantF(h.Z + 0x12C, kFastBullet, h.hash, "bullet speed");
  }
  // No damage falloff (reference wep.nofalloff, hit pipeline 0x1800cd300): weapon data Z+0xB8 (falloff
  // distance, raised to >= 1000 when it reads 0..5000) and Z+0xFC (damage kept at the far end,
  // raised to >= 1.0 when it reads 0..10).
  if (gun && g_noFalloff) {
    const float dist = OrigF(h.Z + 0xB8), keep = OrigF(h.Z + 0xFC);
    if (dist >= 0.f && dist <= 5000.f && dist < 1000.f) WantF(h.Z + 0xB8, 1000.f, h.hash, "damage falloff distance");
    if (keep >= 0.f && keep <= 10.f && keep < 1.f) WantF(h.Z + 0xFC, 1.f, h.hash, "damage kept at range");
  }
  // Full auto: trigger flags at X+0x74 (bit 1 = automatic), must equal the weapon data copy at Z+0x348.
  if (R.autoFire && gun && g_fullAuto && h.X) {
    const uint32_t flags = OrigOf(h.X + 0x74, 0);
    uint8_t live[0x24] = {}, data[0x24] = {};
    const bool same = mem::Read(h.X + 0x74, live, sizeof live) && mem::Read(h.Z + 0x348, data, sizeof data) &&
                      (Find(h.X + 0x74) || std::memcmp(live, data, sizeof live) == 0);
    const uint32_t action = ent::Rd<uint32_t>(h.X + 0x74 + 0x10);
    if (same && !(flags & 2) && !(action & 4)) Want(h.X + 0x74, flags | 2, h.hash, "full auto flags", false);
  }
}

// Magazine: rounds in magazine at clip+0xC, carried at clip+0x10 (reference 0x18050a1d0).
void ApplyMagazine(const Held& h) {
  if (!h.clip || !(g_noReload || g_instReload)) return;
  const uint32_t carried = ent::Rd<uint32_t>(h.clip + 0x10, 0xFFFFFFFF);
  const uint32_t mag = ent::Rd<uint32_t>(h.clip + 0xC, 0xFFFFFFFF);
  if (carried > 0x7FFF || mag > 0x7FFF) return;
  const uint32_t full = std::min(carried, h.clipSize);
  const bool refill = g_noReload ? mag < full : (mag == 0 && full > 0);
  if (refill && mem::Put<uint32_t>(h.clip + 0xC, full) && !g_logged[3]) {
    g_logged[3] = true;
    Log("wephandling: magazine - weapon %08X clip record %p, clip size %u: %u -> %u", h.hash, (void*)h.clip, h.clipSize, mag, full);
  }
}

void ApplyNatives(const world::Snapshot& s, const Held& h, bool haveHeld, uint64_t now) {
  // Accuracy floor (player 0): 2.0 on, 0.0 to undo (reference values).
  if (R.nAcc) {
    if (g_playerAcc && (g_accState == 0 || now - g_accSent > 2000)) {
      native::Call(N::SET_PLAYER_ACCURACY_FLOOR, (uint8_t)0, 2.0f);
      if (!g_accState) Log("wephandling: wep.playeracc on (2.0)");
      g_accState = 1; g_accSent = now;
    } else if (!g_playerAcc && g_accState) {
      native::Call(N::SET_PLAYER_ACCURACY_FLOOR, (uint8_t)0, 0.0f);
      Log("wephandling: wep.playeracc off (0.0)");
      g_accState = 0;
    }
  }
  // Weapon entity for tint / flashlight.
  Handle wpn;
  if (R.nEnt && s.ped && (g_tintOn || g_rgbOn || g_rainbow || g_flash || g_tintSent >= 0 || g_rgbSent != 0xFFFFFFFF || g_flashSent))
    wpn = native::Call<Handle>(N::GET_WEAPON_ENTITY, s.ped, 0);
  if (wpn != g_wpnEnt) {  // the gun changed: the old one keeps nothing of ours to undo (new entity)
    g_wpnEnt = wpn; g_tintSent = -1; g_rgbSent = 0xFFFFFFFF; g_flashSent = false;
  }
  if (wpn) {
    if (R.nTint) {
      const int want = g_tintOn ? std::clamp(g_tint, 0, 31) : -1;
      if (want >= 0 && want != g_tintSent) { native::Call(N::SET_WEAPON_TINT_INDEX, wpn, want); g_tintSent = want; }
      else if (want < 0 && g_tintSent >= 0) { native::Call(N::SET_WEAPON_TINT_INDEX, wpn, 0); g_tintSent = -1; }
    }
    if (R.nRgb) {
      if (g_rgbOn || g_rainbow) {
        int r, g, b;
        HueRgb(g_rainbow ? (float)((now / 20) % 360) : (float)g_hue, r, g, b);
        const uint32_t packed = (uint32_t)(r << 16 | g << 8 | b);
        if (packed != g_rgbSent) { native::Call(N::SET_ENTITY_TINT_RGB, wpn, r, g, b); g_rgbSent = packed; }
      } else if (g_rgbSent != 0xFFFFFFFF) {
        native::Call(N::SET_ENTITY_TINT_RGB, wpn, 255, 255, 255);
        g_rgbSent = 0xFFFFFFFF;
      }
    }
    if (R.nFlash) {
      if (g_flash) { native::Call(N::SET_WEAPON_FLASHLIGHT, wpn, true); g_flashSent = true; }
      else if (g_flashSent) { native::Call(N::SET_WEAPON_FLASHLIGHT, wpn, false); g_flashSent = false; }
    }
  }
  // Visibility of the gun in hand: (ped, false, false, false) hides, (ped, true, false, false) shows.
  if (R.nVis && s.ped) {
    if (g_invisible) { native::Call(N::SET_WEAPON_VISIBLE, s.ped, false, false, false); g_visSent = true; }
    else if (g_visSent) { native::Call(N::SET_WEAPON_VISIBLE, s.ped, true, false, false); g_visSent = false; }
  }
  // Held-gun damage multiplier: (ped, weapon hash, mult); 1.0 restores.
  if (R.nDmg && s.ped) {
    const uint32_t want = g_dmgOn && haveHeld ? h.hash : 0;
    if (g_dmgHash && (g_dmgHash != want || !g_dmgOn)) {
      native::Call(N::SET_WEAPON_DAMAGE_MULT, g_dmgPed, g_dmgHash, 1.0f);
      Log("wephandling: wep.pergun.dmg weapon %08X back to 1.0", g_dmgHash);
      g_dmgHash = 0;
    }
    if (want && (want != g_dmgHash || g_dmg != g_dmgSent)) {
      native::Call(N::SET_WEAPON_DAMAGE_MULT, s.ped, want, g_dmg);
      if (want != g_dmgHash) Log("wephandling: wep.pergun.dmg weapon %08X x%.2f", want, g_dmg);
      g_dmgHash = want; g_dmgSent = g_dmg; g_dmgPed = s.ped;
    }
  }
}

void Tick() {
  Prove();
  if (R.state != 1) return;
  const world::Snapshot s = world::Snap();
  const uint64_t now = NowMs();
  Held h;
  const bool dataOn = g_noSpread || g_noRecoil || g_fullAuto || g_fast || g_range || g_noFalloff;
  const bool need = dataOn || g_noReload || g_instReload || g_dmgOn || !g_slots.empty();
  const bool have = s.valid && need && ResolveHeld(h);
  if (have) {
    ApplyData(h);
    ApplyMagazine(h);
  }
  SweepSlots(have ? "weapon changed or row off" : "no gun in hand");
  if (s.valid) ApplyNatives(s, h, have, now);
  {
    std::lock_guard lk(g_statusMx);
    char b[64];
    if (have) {
      if (h.clip) snprintf(b, sizeof b, "%08X  %u/%u", h.hash, ent::Rd<uint32_t>(h.clip + 0xC), h.clipSize);
      else snprintf(b, sizeof b, "%08X", h.hash);
      g_status = b;
    } else {
      g_status.clear();
    }
  }
}

void RestoreAll() {
  RestoreAllSlots("unload");
  const world::Snapshot s = world::Snap();
  if (R.nAcc && g_accState) { native::Call(N::SET_PLAYER_ACCURACY_FLOOR, (uint8_t)0, 0.0f); g_accState = 0; }
  if (g_wpnEnt) {
    if (R.nTint && g_tintSent >= 0) native::Call(N::SET_WEAPON_TINT_INDEX, g_wpnEnt, 0);
    if (R.nRgb && g_rgbSent != 0xFFFFFFFF) native::Call(N::SET_ENTITY_TINT_RGB, g_wpnEnt, 255, 255, 255);
    if (R.nFlash && g_flashSent) native::Call(N::SET_WEAPON_FLASHLIGHT, g_wpnEnt, false);
  }
  if (R.nVis && g_visSent && s.ped) native::Call(N::SET_WEAPON_VISIBLE, s.ped, true, false, false);
  if (R.nDmg && g_dmgHash) native::Call(N::SET_WEAPON_DAMAGE_MULT, g_dmgPed, g_dmgHash, 1.0f);
  g_dmgHash = 0; g_visSent = false; g_tintSent = -1; g_rgbSent = 0xFFFFFFFF; g_flashSent = false;
}
}  // namespace

CPV_GROUP(WeaponHandling, 21) {
  i18n::Add(kStrings);
  auto ok = [](std::atomic<bool>& f) { return [&f] { return game::Ready() && f.load(); }; };
  auto& p = ui::Tab("weapon").Sub("wep.x.handling");

  p.Info("wh.status", [] {
    std::lock_guard lk(g_statusMx);
    return g_status.empty() ? std::string(i18n::T("wh.msg.none")) : g_status;
  });

  p.Separator("wh.sec.aim");
  p.Toggle("wep.nospread", &g_noSpread).NoSave().When(ok(g_okAcc), "common.unavailable");
  p.Toggle("wep.norecoil", &g_noRecoil).NoSave().When([] { return game::Ready() && (g_okAcc.load() || g_okShake.load()); }, "common.unavailable");
  p.Toggle("wep.playeracc", &g_playerAcc).When(ok(g_okAccN), "common.unavailable");

  p.Separator("wh.sec.fire");
  p.Toggle("wep.fullauto", &g_fullAuto).NoSave().When(ok(g_okAuto), "common.unavailable");
  p.Toggle("wfx.instant", &g_fast).NoSave().When(ok(g_okBullet), "common.unavailable");
  p.Toggle("wfx.range", &g_range).NoSave().When(ok(g_okRange), "common.unavailable");

  p.Separator("wh.sec.mag");
  p.Toggle("wep.noreload", &g_noReload).NoSave().When(ok(g_okHeld), "common.unavailable");
  p.Toggle("wep.instreload", &g_instReload).NoSave().When(ok(g_okHeld), "common.unavailable");

  p.Separator("wh.sec.dmg");
  p.ToggleFloat("wep.pergun.dmg", &g_dmgOn, &g_dmg, 0.25f, 10.f, 0.25f, "%.2fx").When(
      [] { return game::Ready() && g_okDmg.load() && g_okHeld.load(); }, "common.unavailable");
  p.Toggle("wep.nofalloff", &g_noFalloff).NoSave().When(ok(g_okHeld), "common.unavailable");

  p.Separator("wh.sec.look");
  p.ToggleInt("wep.tint.idx", &g_tintOn, &g_tint, 0, 31).When(ok(g_okTint), "common.unavailable");
  p.ToggleInt("wep.tint.rgb", &g_rgbOn, &g_hue, 0, 359, 15).When(ok(g_okRgb), "common.unavailable");
  p.Toggle("wep.tint.rainbow", &g_rainbow).When(ok(g_okRgb), "common.unavailable");
  p.Toggle("wep.flashlight", &g_flash).When(ok(g_okFlash), "common.unavailable");
  p.Toggle("wep.invisible", &g_invisible).When(ok(g_okVis), "common.unavailable");

  script::Every("weapon.handling", &Tick);
  features::OnShutdown([] { script::RunSync(&RestoreAll, 800); });
}
