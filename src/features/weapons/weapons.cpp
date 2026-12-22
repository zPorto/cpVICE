// cpVICE - Weapons tab.
// Every engine access below is proven against the game binary first (docs/features/weapons.md):
//  * natives 0xEE189281A02E1E0F (set item count) and 0xAB6883F352096D4D (take weapon out) are
//    byte-proven on their handlers, which also fixes their argument layout;
//  * game functions (handle -> ped, "find weapon on ped", item grant, damage table getter) are
//    called only after ent::Fn matched their bytes;
//  * inventory transactions come from a fixed pool; we only send one when the pool has room.
// If a proof fails, the rows that depend on it grey out with "common.unavailable".
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <algorithm>
#include <deque>
#include <sstream>

using namespace cpv;

namespace {
namespace N {
// (Handle ped @0, u32 item @0x10, int count @0x18, u32 reason @0x20). The game only accepts
// stackable items (record +0x19 == 1): ammunition, not weapons.
constexpr uint64_t SET_PED_ITEM_COUNT = 0xEE189281A02E1E0F;
// (Handle ped @0, u32 weapon @0x10, bool @0x18, int @0x20, bool @0x28, bool @0x30, int @0x38).
// Does nothing unless the ped owns the weapon.
constexpr uint64_t TAKE_OUT_WEAPON = 0xAB6883F352096D4D;
}  // namespace N

constexpr const char* kSetCountHandler =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 48 8D 4C 24 20 C5 F8 10 00 44 8B 48 20 44 8B 40 18 8B 50 10";
constexpr const char* kTakeOutHandler =
    "41 57 41 56 56 57 55 53 48 83 EC 48 83 79 10 00 48 89 CE 0F 88 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 48 8B 06 8B 58 38 44 8B 70 30 8B 68 28 8B 70 20 44 8B 78 18 8B 78 10";

// Game functions (RVAs, 1.0.2.1).
// The 9 wildcard bytes in kFindWeaponProof and kDamageGetterProof are a thread-local read
// (mov rdx, gs:[0x58]). The file has it, but PC hosts can rewrite it at load time: with it
// spelled out, both proofs failed in game (log 2026-12-19), greying out the whole tab.
constexpr uint32_t kHandleToPed = 0x526E340;   // (Handle*) -> ped object or 0
constexpr const char* kHandleToPedProof = "56 48 83 EC 20 E8 ?? ?? ?? ?? 48 85 C0 74 1E 48 89 C6 48 8B 00 BA 59 16 82 94";
constexpr uint32_t kFindWeapon = 0x1AEEA70;    // (ped object, u32 weapon) -> weapon instance or 0
constexpr const char* kFindWeaponProof =
    "56 57 48 83 EC 38 8B 89 9C 00 00 00 89 D6 E8 ?? ?? ?? ?? 48 85 C0 74 52 8B 0D ?? ?? ?? ?? "
    "?? ?? ?? ?? ?? ?? ?? ?? ?? 48 05 90 01 00 00";
constexpr uint32_t kGrant = 0x11FC930;         // (itemStore, u32* status, u32 item, i64 n, u32 reason, u8* flags)
constexpr const char* kGrantProof = "4D 85 C9 0F 8F ?? ?? ?? ?? 8B 05 ?? ?? ?? ?? 89 02 C3";
constexpr uint32_t kGrantBody = 0x2EC47E0;
constexpr const char* kGrantBodyProof = "41 57 41 56 41 55 41 54 56 57 55 53 48 81 EC 48 03 00 00";
constexpr uint32_t kRefusal = 0xAB3CD80;       // status value the grant writes when it refuses
constexpr uint32_t kReasonGive = 0x694CF143;
// Inventory transaction pool: [image+0x7ED1608] -> {base, u32 elemSize 0x180, u32 capacity, u32 used}.
constexpr uint32_t kPoolRef = 0x2EC2484;       // mov rcx,[rip+pool] inside the transaction allocator
constexpr uint32_t kPool = 0x7ED1608;
constexpr uint32_t kItemRegistry = 0xABB75A0;
// Damage table: getter returns {float playerToNpc, float npcToPlayer, ...}; the hit code at
// 0x3BA55E2 multiplies a hit by [table+4] (NPC -> player) or [table+0] (player -> NPC).
constexpr uint32_t kDamageGetter = 0x1A8D7D0;
constexpr const char* kDamageGetterProof =
    "48 83 EC 28 8B 0D ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 8B 05 ?? ?? ?? ?? 48 8B 0C CA "
    "3B 81 04 00 00 00 7F ?? 48 8B 05 ?? ?? ?? ?? 48 8B 48 08 48 8B 01 FF 50 48 80 B8 B5 02 00 00 00 "
    "74 09 48 8B 05 ?? ?? ?? ?? EB 07 48 8D 05 ?? ?? ?? ?? 48 83 C4 28 C3";
constexpr uint32_t kDamageUse = 0x3BA55E2;
constexpr const char* kDamageUseProof =
    "E8 ?? ?? ?? ?? 48 83 C0 04 EB 1F 89 D9 E8 ?? ?? ?? ?? 84 C0 74 20 8B 8F 9C 00 00 00 "
    "E8 ?? ?? ?? ?? 84 C0 75 11 E8 ?? ?? ?? ?? C5 FA 10 06 C5 FA 59 00 C5 FA 11 06";

// ---- catalog ---------------------------------------------------------------------------------
// Weapon item hashes, kinds and in-game names (reference tables 0x180A9BA70 / 0x180974810),
// minus the entries the reference blocks (paid editions, story-only).
struct Weapon { uint32_t hash; int type; const char* name; };
const Weapon kWeapons[] = {
    {0x63701876, 1, "Duke 1922"}, {0x63900E61, 1, "Duke Mustang .357"}, {0x29EB8AE0, 1, "Fairview Kalinga .50"},
    {0xB46F4EFE, 1, "Girardi ES18"}, {0x362C337E, 1, "Girardi ES9"}, {0xB0942FB7, 1, "Hawk & Little .38"},
    {0x5875B5DC, 1, "Klose K17"}, {0x58A6DAA2, 1, "Klose K17 MCD"}, {0x9FCAD864, 1, "Schlamm DRX"},
    {0xA96D4140, 1, "Scorpio Akulus"}, {0xA0F6D6A7, 1, "Scorpio Nipper .38"}, {0x40C2BFB8, 1, "Wortham WCR1"},
    {0x78F78BAD, 2, "AdB PD-90"}, {0x5EA6E528, 2, "BZI Vatra"}, {0x3B209582, 2, "Deever Tech DSG"},
    {0x42A2194A, 2, "Schlamm DW-9"}, {0x9B877501, 2, "Vom Feuer VF5"}, {0xEDDA1BF8, 2, "Vom Feuer VF5C"},
    {0x241C85A2, 2, "Wortham W-10"}, {0x817F229B, 2, "Zhang Wu Type 9"},
    {0xD20C3144, 3, "AdB FRA"}, {0x298D4E30, 3, "Duke 556"}, {0x1CDD313E, 3, "Hillinger Heathen"},
    {0x01B42DD9, 3, "Kozlov Hind"}, {0x5DD5E66D, 3, "Kozlov KZ-59"}, {0xB371B958, 3, "Vom Feuer VF-G1"},
    {0xE685E32F, 4, "Hawk & Little Mediator"}, {0xACBF3E81, 4, "Hillinger M306"}, {0xCF339C0D, 4, "Hillinger M306 TMR"},
    {0x77080F3E, 4, "Wortham W-14"}, {0x5694B416, 4, "Wortham W-22"},
    {0xF6F083A9, 5, "Fairview FF-50"}, {0x2F824957, 5, "Fairview FF-SR"}, {0x13A8DC79, 5, "Fortune & Son Laird 350"},
    {0x3DB03763, 5, "Shrewsbury SM-69"}, {0xC4E9D4ED, 5, "Shrewsbury SMS-01"},
    {0x73C0E6BD, 6, "Fortune & Son Gorse 425"}, {0xF238661C, 6, "Fortune & Son Moreland 850"}, {0x2E40179C, 6, "Girardi AZ1200"},
    {0xA4C51AAE, 6, "Girardi Super400"}, {0x218CBD7D, 6, "Girardi Verro"}, {0x8A47693C, 6, "Goodwin Comshot 12"},
    {0x62315124, 6, "Kozlov KVGA-12"}, {0x6EE185AC, 6, "Mason & Keen Longshot"}, {0xDD26FA33, 6, "Mason & Keen Shortstraw"},
    {0x3A7F4DE1, 6, "Shrewsbury Drifter"}, {0xF6A49C8C, 6, "Shrewsbury Hobo"},
    {0xD1882243, 7, "AdB M350"}, {0xF2FB85F4, 7, "Goodwin LMG 6"},
    {0x9C7767FE, 8, "Arras Bullhead"}, {0x7115D13A, 8, "Deever Tech GLR40"}, {0x1FEF3CBD, 8, "Hauners H-AT"},
    {0x9A605B86, 8, "Hillinger Boomer"}, {0x5DDF8E20, 8, "Homing Launcher"},
    {0xCECD88AB, 9, "Arras Flasher"}, {0xF591E1D5, 9, "Coil Shocker"},
    {0x82ACE2D4, 10, "Flash Grenade"}, {0xC24E18BF, 10, "Frag Grenade"}, {0x517AB3F0, 10, "Molotov"}, {0x25EAE03C, 10, "Sticky Bomb"},
    {0xA856495A, 11, "Aluminum Bat"}, {0x29E48687, 11, "Baseball Bat"}, {0x304358ED, 11, "Baton"},
    {0xE9578D10, 11, "Brass Knuckles"}, {0x8D6185FC, 11, "Bushcraft Knife"}, {0x98E79C22, 11, "Chef's Knife"},
    {0x3BB4EDF6, 11, "Claw Hammer"}, {0x573FE73A, 11, "Claw Hammer"}, {0xF59F9D17, 11, "Claw Hammer"},
    {0xD5B28DE0, 11, "Cleaver"}, {0x92B24A47, 11, "Club Hammer"}, {0x4969611C, 11, "Combat Knife"},
    {0xD39BACD9, 11, "Crowbar"}, {0xEC26DA4A, 11, "Diving Knife"}, {0xBB98E9A9, 11, "EDC Knife"},
    {0x1F1A340C, 11, "Fillet Knife"}, {0x6B992EEE, 11, "Hunting Knife"}, {0xED6E6008, 11, "Machete"},
    {0x72E7B75C, 11, "Mallet"}, {0x2EDAFB4B, 11, "Pipe"}, {0x2ADA4BA0, 11, "Pipe Wrench"}, {0xDC972F17, 11, "Pipe Wrench"},
    {0x25DCBACC, 11, "Pool Cue"}, {0xFB1F3128, 11, "Shovel"}, {0x57DF654F, 11, "Shovel (variant)"},
    {0x027DF103, 11, "Sledgehammer"}, {0x44B3E022, 11, "Spade"}, {0xCD41EFD4, 11, "Spade (variant)"},
    {0xA17B7528, 11, "Survival Knife"}, {0x3DEF9F33, 11, "Switchblade"}, {0xC64CC482, 11, "Torque Wrench"},
    {0x8A545EC9, 11, "Vegetable Knife"}, {0x535741A4, 11, "Wrench"}, {0x6531E559, 11, "Wrench"},
    {0x665A20B5, 12, "Basketball"}, {0xB77A8708, 12, "Easter Egg"}, {0x300AEA9F, 12, "Football"},
    {0x0208AC5F, 12, "Golf Club"}, {0x1D1EABBB, 12, "Golf Club"}, {0x2B14D923, 12, "Golf Club"},
    {0x6D3C24F6, 12, "Golf Club"}, {0x74FBF8D2, 12, "Golf Club"}, {0x9BFBEA47, 12, "Mini Football"},
    {0x7B806ACE, 12, "Tennis Racket"}, {0xC35C9BF1, 12, "Volleyball"}, {0x48281305, 12, "Wheee Disc"},
    {0x9B1C613C, 13, "Binoculars"}, {0xA2FB1CAE, 13, "Gas Can"}, {0xA6023444, 13, "Camera"},
    {0xCCCA787D, 13, "Fishing Rod"}, {0xEBA4BBDE, 13, "Flashlight"}, {0xA120AF7B, 13, "High-Tech Binoculars"},
    {0xD17E2826, 13, "Metal Detector"},
};
constexpr int kTypes = 13;
constexpr int kThrowable = 10;

// Ammunition item names (joaat at runtime). Guns are filled to 999, as the reference does.
const char* const kGunAmmo[] = {
    "AMMO_PISTOL", "AMMO_REVOLVER", "AMMO_SMG", "AMMO_RIFLE", "AMMO_MARKSMAN", "AMMO_SPORTING", "AMMO_SNIPER",
    "AMMO_SHOTGUN", "AMMO_MG", "AMMO_MINIGUN", "AMMO_LAUNCHED_SPEAR", "AMMO_SPECIAL_STUN", "AMMO_SPECIAL_FLARE",
    "AMMO_LAUNCHED_GRENADE", "AMMO_LAUNCHED_RPG", "AMMO_LAUNCHED_HOMING",
};
constexpr int kGunFill = 999;
// Throwables: their ammunition item and the weapon you must own (reference 0x180516B80).
struct Throwable { const char* ammo; uint32_t weapon; };
const Throwable kThrowables[] = {
    {"AMMO_THROWN_GRENADE", 0xC24E18BF}, {"AMMO_MOLOTOV", 0x517AB3F0},
    {"AMMO_THROWN_FLASHBANG", 0x82ACE2D4}, {"AMMO_THROWN_BOMB", 0x25EAE03C},
};
constexpr int kThrowFill = 5;

CPV_STRINGS(kStrings) = {
    {"wep.sec.give", "Get weapons", "Obter armas", "Conseguir armas"},
    {"spawn.wpn.type", "Type", "Tipo", "Tipo"},
    {"spawn.wpn.type.d", "Shows only one kind of weapon in the list below.", "Mostra só um tipo de arma na lista abaixo.", "Muestra solo un tipo de arma en la lista de abajo."},
    {"spawn.wpn.pick", "Give weapon", "Dar arma", "Dar arma"},
    {"spawn.wpn.pick.d", "Pick a weapon to add it to your weapons and take it out (on foot). If you already have it, it is just taken out. It stays in your save.", "Escolha uma arma para adicioná-la às suas armas e sacá-la (a pé). Se você já tem, ela só é sacada. Fica no seu save.", "Elige un arma para añadirla a tus armas y sacarla (a pie). Si ya la tienes, solo se saca. Se queda en tu partida."},
    {"wep.t.0", "All", "Todas", "Todas"},
    {"wep.t.1", "Pistols", "Pistolas", "Pistolas"},
    {"wep.t.2", "SMGs", "Submetralhadoras", "Subfusiles"},
    {"wep.t.3", "Assault rifles", "Fuzis de assalto", "Fusiles de asalto"},
    {"wep.t.4", "Rifles", "Rifles", "Rifles"},
    {"wep.t.5", "Sniper rifles", "Rifles de precisão", "Fusiles de francotirador"},
    {"wep.t.6", "Shotguns", "Escopetas", "Escopetas"},
    {"wep.t.7", "Machine guns", "Metralhadoras", "Ametralladoras"},
    {"wep.t.8", "Launchers", "Lançadores", "Lanzadores"},
    {"wep.t.9", "Special", "Especiais", "Especiales"},
    {"wep.t.10", "Throwables", "Arremessáveis", "Arrojadizas"},
    {"wep.t.11", "Melee", "Corpo a corpo", "Cuerpo a cuerpo"},
    {"wep.t.12", "Sports", "Esportes", "Deportes"},
    {"wep.t.13", "Tools", "Ferramentas", "Herramientas"},
    {"wep.sec.ammo", "Ammunition", "Munição", "Munición"},
    {"wep.refill", "Refill ammo", "Recarregar munição", "Rellenar munición"},
    {"wep.refill.d", "Fills the ammunition you carry for every gun type, and tops up the grenades, molotovs, flash grenades and sticky bombs you own.", "Enche a munição que você carrega para todo tipo de arma e completa as granadas, molotovs, granadas de luz e bombas adesivas que você tem.", "Llena la munición que llevas para todo tipo de arma y repone las granadas, molotovs, granadas cegadoras y bombas adhesivas que tienes."},
    {"wep.ammo", "Infinite ammo", "Munição infinita", "Munición infinita"},
    {"wep.ammo.d", "The ammunition you carry for your guns is topped up every few seconds, so it never runs out. You still reload.", "A munição que você carrega para as armas é reposta a cada poucos segundos, então nunca acaba. Você ainda recarrega.", "La munición que llevas para tus armas se repone cada pocos segundos, así que nunca se acaba. Sigues recargando."},
    {"wep.grenades", "Unlimited throwables", "Arremessáveis ilimitados", "Arrojadizas ilimitadas"},
    {"wep.grenades.d", "Grenades, molotovs, flash grenades and sticky bombs you own are kept stocked.", "Granadas, molotovs, granadas de luz e bombas adesivas que você tem ficam sempre abastecidas.", "Las granadas, molotovs, granadas cegadoras y bombas adhesivas que tienes se mantienen abastecidas."},
    {"wep.sec.damage", "Damage", "Dano", "Daño"},
    {"wep.damage", "Damage multiplier", "Multiplicador de dano", "Multiplicador de daño"},
    {"wep.damage.d", "Multiplies the damage you deal to other characters. Damage between other characters, and to you, is unchanged.", "Multiplica o dano que você causa a outros personagens. O dano entre outros personagens, e a você, não muda.", "Multiplica el daño que haces a otros personajes. El daño entre otros personajes, y a ti, no cambia."},
    {"wep.onehit", "One-hit kills", "Mata com um golpe", "Muerte de un golpe"},
    {"wep.onehit.d", "Your hits deal a thousand times their damage, so almost anyone goes down in one hit.", "Seus golpes causam mil vezes o dano, então quase todos caem com um golpe.", "Tus golpes hacen mil veces su daño, así que casi cualquiera cae de un golpe."},
    {"wep.sec.loadout", "Loadouts", "Equipamentos salvos", "Equipamientos guardados"},
    {"wep.loadout.slot", "Loadout slot", "Espaço de equipamento", "Ranura de equipamiento"},
    {"wep.loadout.slot.d", "Which of the 8 saved loadouts the buttons below use.", "Qual dos 8 equipamentos salvos os botões abaixo usam.", "Cuál de los 8 equipamientos guardados usan los botones de abajo."},
    {"wep.loadout.info", "In this slot", "Neste espaço", "En esta ranura"},
    {"wep.loadout.info.d", "How many weapons the chosen slot holds.", "Quantas armas o espaço escolhido guarda.", "Cuántas armas guarda la ranura elegida."},
    {"wep.loadout.save", "Save current weapons", "Salvar armas atuais", "Guardar armas actuales"},
    {"wep.loadout.save.d", "Stores the weapons from this menu's list that you carry now into the chosen slot.", "Guarda no espaço escolhido as armas da lista deste menu que você carrega agora.", "Guarda en la ranura elegida las armas de la lista de este menú que llevas ahora."},
    {"wep.loadout.equip", "Give saved loadout", "Dar equipamento salvo", "Dar equipamiento guardado"},
    {"wep.loadout.equip.d", "Gives you every weapon stored in the chosen slot that you don't already have.", "Dá todas as armas guardadas no espaço escolhido que você ainda não tem.", "Te da todas las armas guardadas en la ranura elegida que aún no tienes."},
    {"wep.loadout.delete", "Delete loadout", "Apagar equipamento", "Borrar equipamiento"},
    {"wep.loadout.delete.d", "Empties the chosen slot.", "Esvazia o espaço escolhido.", "Vacía la ranura elegida."},
    {"wep.msg.empty", "Empty", "Vazio", "Vacía"},
    {"wep.msg.count", "%d weapons", "%d armas", "%d armas"},
    {"wep.msg.noped", "You are not in control of a character.", "Você não está controlando um personagem.", "No estás controlando a ningún personaje."},
    {"wep.msg.given", "Added %s.", "%s adicionada.", "%s añadida."},
    {"wep.msg.have", "You already have %s.", "Você já tem %s.", "Ya tienes %s."},
    {"wep.msg.nogive", "The game refused %s right now. Try again later.", "O jogo recusou %s agora. Tente mais tarde.", "El juego rechazó %s ahora. Inténtalo más tarde."},
    {"wep.msg.busy", "The inventory is busy. Try again in a moment.", "O inventário está ocupado. Tente de novo em instantes.", "El inventario está ocupado. Inténtalo de nuevo en un momento."},
    {"wep.msg.refill", "Refilling ammunition...", "Recarregando munição...", "Rellenando munición..."},
    {"wep.msg.saved", "Saved %d weapons to slot %d.", "%d armas salvas no espaço %d.", "%d armas guardadas en la ranura %d."},
    {"wep.msg.slotempty", "Slot %d is empty.", "O espaço %d está vazio.", "La ranura %d está vacía."},
    {"wep.msg.equip", "Giving %d weapons from slot %d...", "Dando %d armas do espaço %d...", "Dando %d armas de la ranura %d..."},
    {"wep.msg.deleted", "Slot %d emptied.", "Espaço %d esvaziado.", "Ranura %d vaciada."},
    {"wep.msg.nosave", "Could not write the loadout file.", "Não foi possível gravar o arquivo de equipamentos.", "No se pudo escribir el archivo de equipamientos."},
};

// ---- proven engine access (script thread) --------------------------------------------------
struct Route {
  int state = -1;  // -1 not checked yet, 0 refused, 1 ready
  uintptr_t h2p = 0, find = 0, grant = 0, getter = 0;
  bool give = false, ammo = false, damage = false;
} R;
std::atomic<int> g_giveOk{-1}, g_ammoOk{-1}, g_damageOk{-1};

void Prove() {
  if (R.state >= 0 || !game::Base()) return;
  const bool setCount = native::Proven(N::SET_PED_ITEM_COUNT, kSetCountHandler) != 0;
  const bool takeOut = native::Proven(N::TAKE_OUT_WEAPON, kTakeOutHandler) != 0;
  R.h2p = ent::Fn("wep.h2p", kHandleToPed, kHandleToPedProof);
  R.find = ent::Fn("wep.find", kFindWeapon, kFindWeaponProof);
  R.grant = ent::Fn("wep.grant", kGrant, kGrantProof);
  const bool body = R.grant && mem::RelTarget(R.grant + 3, 2, 6) == game::Rva(kGrantBody) &&
                    ent::Fn("wep.grant.body", kGrantBody, kGrantBodyProof) &&
                    mem::RelTarget(R.grant + 9, 2, 6) == game::Rva(kRefusal);
  const uintptr_t poolRef = game::Rva(kPoolRef);
  const bool pool = mem::Match(poolRef, "48 8B 0D") && mem::RelTarget(poolRef, 3, 7) == game::Rva(kPool);
  R.ammo = setCount && pool && R.h2p && R.find;
  R.give = R.ammo && takeOut && body;
  R.getter = ent::Fn("wep.dmgtable", kDamageGetter, kDamageGetterProof);
  const uintptr_t use = game::Rva(kDamageUse);
  R.damage = R.getter && mem::Match(use, kDamageUseProof) && mem::CallTarget(use) == R.getter &&
             mem::CallTarget(use + 0x25) == R.getter;
  R.state = 1;
  g_giveOk = R.give; g_ammoOk = R.ammo; g_damageOk = R.damage;
  Log("weapons: give %s, ammo %s, damage %s", R.give ? "ready" : "OFF", R.ammo ? "ready" : "OFF",
      R.damage ? "ready" : "OFF");
}

// The transaction pool has room for one more inventory change (the reference keeps 16 spare).
bool PoolRoom() {
  const uintptr_t pool = ent::RdPtr(game::Rva(kPool));
  if (!pool) return false;
  const uint32_t esz = ent::Rd<uint32_t>(pool + 8), cap = ent::Rd<uint32_t>(pool + 0xC),
                 used = ent::Rd<uint32_t>(pool + 0x10, 0xFFFFFFFF);
  return esz == 0x180 && cap > 0 && cap < 100000 && used <= cap && used + 16 < cap;
}

uintptr_t PedObject(Handle ped) {
  if (!R.h2p || !ped) return 0;
  alignas(16) Handle h = ped;
  uint64_t r = 0;
  if (!ent::Call(R.h2p, &r, {(uint64_t)(uintptr_t)&h})) return 0;
  return ent::Ok((uintptr_t)r) ? (uintptr_t)r : 0;
}

// True if the ped carries this weapon (the game's own lookup used by "take out").
bool Owns(uintptr_t pedObj, uint32_t weapon) {
  if (!R.find || !pedObj) return false;
  uint64_t r = 0;
  return ent::Call(R.find, &r, {(uint64_t)pedObj, (uint64_t)weapon}) && r != 0;
}

uintptr_t ItemStore() {
  if (!ent::RdPtr(game::Rva(kItemRegistry))) return 0;  // item data not loaded yet
  const uintptr_t comp = ent::Component(ent::LocalPlayer(), ent::C::Inventory);
  const uintptr_t store = comp ? ent::RdPtr(comp + 0x18) : 0;
  return store && ent::RdPtr(store + 0x10) ? store : 0;
}

bool Grant(uint32_t item) {
  const uintptr_t store = ItemStore();
  if (!R.give || !store) return false;
  uint32_t status = 0xFFFFFFFF;
  uint8_t flags = 0;
  if (!ent::Invoke(R.grant, nullptr, store, &status, item, (int64_t)1, kReasonGive, &flags)) return false;
  return status != 0xFFFFFFFF && status != ent::Rd<uint32_t>(game::Rva(kRefusal), 0xFFFFFFFF);
}

void SetCount(Handle ped, uint32_t item, int count) {
  native::Call(N::SET_PED_ITEM_COUNT, ped, item, count, (uint32_t)kReasonGive);
}

const char* NameOf(uint32_t h) {
  for (auto& w : kWeapons) if (w.hash == h) return w.name;
  return "?";
}

// ---- work queue (script thread only): one inventory change per step -------------------------
struct Op {
  enum Kind { Give, Ammo, Equip } kind;
  uint32_t item = 0;      // weapon (Give/Equip) or ammunition item (Ammo)
  uint32_t needs = 0;     // Ammo: only if this weapon is owned (0 = always)
  int count = 0;
  bool notify = false;
  uint64_t until = 0;     // Equip / Ammo with `needs`: wait for the weapon until then (a grant lands a moment later)
};
std::deque<Op> g_ops;
uint64_t g_lastStep = 0, g_waitSince = 0;

void Push(Op op) { if (g_ops.size() < 512) g_ops.push_back(op); }
bool HasQueued(Op::Kind k) {
  for (auto& o : g_ops) if (o.kind == k) return true;
  return false;
}

void QueueGunAmmo() {
  for (const char* a : kGunAmmo) Push({Op::Ammo, world::Joaat(a), 0, kGunFill});
}
void QueueThrowables() {
  for (auto& t : kThrowables) Push({Op::Ammo, world::Joaat(t.ammo), t.weapon, kThrowFill});
}
void QueueGive(uint32_t weapon, bool notify, bool equip) {
  Push({Op::Give, weapon, 0, 0, notify});
  if (equip) Push({Op::Equip, weapon, 0, 0, false, NowMs() + 3000});
  for (auto& t : kThrowables)  // a new throwable comes empty: stock it
    if (t.weapon == weapon) Push({Op::Ammo, world::Joaat(t.ammo), weapon, kThrowFill, false, NowMs() + 3000});
}

void Step(const world::Snapshot& s, uint64_t now) {
  if (g_ops.empty() || now - g_lastStep < 40) return;
  Op& op = g_ops.front();
  const uintptr_t pedObj = PedObject(s.ped);
  if (!pedObj) { g_ops.clear(); return; }
  if (op.kind == Op::Equip) {
    if (s.inVehicle || now > op.until) { g_ops.pop_front(); return; }
    if (Owns(pedObj, op.item)) {
      native::Call(N::TAKE_OUT_WEAPON, s.ped, op.item, true, 0, false, false, 0);
      g_ops.pop_front();
    }
    return;
  }
  if (op.kind == Op::Ammo && op.needs && !Owns(pedObj, op.needs)) {
    if (now > op.until) g_ops.pop_front();  // not owned (or the grant never landed): skip
    return;
  }
  if (!PoolRoom()) {  // wait for the inventory to catch up; give up after 10 s
    if (!g_waitSince) g_waitSince = now;
    if (now - g_waitSince > 10000) { g_ops.clear(); g_waitSince = 0; ui::NotifyKey("wep.msg.busy"); }
    return;
  }
  g_waitSince = 0;
  g_lastStep = now;
  const Op o = op;
  g_ops.pop_front();
  if (o.kind == Op::Ammo) { SetCount(s.ped, o.item, o.count); return; }
  // Give (Equip / Ammo follow-ups simply time out if the grant was refused)
  if (Owns(pedObj, o.item)) { if (o.notify) ui::NotifyKey("wep.msg.have", NameOf(o.item)); return; }
  const bool ok = Grant(o.item);
  if (o.notify) ui::NotifyKey(ok ? "wep.msg.given" : "wep.msg.nogive", NameOf(o.item));
}

// ---- damage scale (player -> NPC entry of the game's damage table) -------------------------
struct Patched { uintptr_t at = 0; float orig = 1.f, mine = 1.f; };
Patched g_tables[2];

void RestoreDamage() {
  for (auto& p : g_tables) {
    if (!p.at) continue;
    if (mem::GetOr<float>(p.at, p.orig) == p.mine) mem::Put<float>(p.at, p.orig);
    p = Patched{};
  }
}

void SyncDamage(float want) {
  if (!R.damage) return;
  if (want <= 0.f) { RestoreDamage(); return; }
  uint64_t r = 0;
  if (!ent::Call(R.getter, &r, {}) || !ent::Ok((uintptr_t)r)) return;
  const uintptr_t at = (uintptr_t)r;  // float player -> NPC at +0
  Patched* slot = nullptr;
  for (auto& p : g_tables) if (p.at == at) slot = &p;
  if (!slot) {
    for (auto& p : g_tables) if (!p.at) { slot = &p; break; }
    if (!slot) return;
    const float cur = mem::GetOr<float>(at, -1.f);
    if (!(cur > 0.f && cur <= 100.f)) return;  // not a plausible scale: leave it alone
    *slot = Patched{at, cur, cur};
  }
  const float cur = mem::GetOr<float>(at, -1.f);
  if (cur != slot->mine && cur != slot->orig) slot->orig = cur;  // the game changed it: adopt as base
  const float v = slot->orig * want;
  if (cur != v && mem::Put<float>(at, v)) slot->mine = v;
}

// ---- state ---------------------------------------------------------------------------------
int g_type = 0;
bool g_infAmmo = false, g_infThrow = false, g_dmgOn = false, g_oneHit = false;
float g_dmg = 2.f;
int g_slot = 1;
uint64_t g_tAmmo = 0, g_tThrow = 0;

std::vector<ui::ListEntry> g_list;
int g_listType = -1, g_listLang = -1;
const std::vector<ui::ListEntry>& WeaponList() {  // render thread only
  if (g_listType != g_type || g_listLang != (int)i18n::Current()) {
    g_listLang = (int)i18n::Current();
    g_list.clear();
    for (size_t i = 0; i < std::size(kWeapons); i++) {
      const Weapon& w = kWeapons[i];
      if (g_type && w.type != g_type) continue;
      char hex[16];
      snprintf(hex, sizeof hex, "%08X", w.hash);
      // Picture: assets/images/weapons/<slug>.png ("Shovel (variant)" shares the Shovel's).
      std::string_view base = w.name;
      if (const size_t paren = base.find(" ("); paren != std::string_view::npos) base = base.substr(0, paren);
      g_list.push_back({w.name, i18n::T(("wep.t." + std::to_string(w.type)).c_str()), hex, i, ui::ImageKey("weapons", base)});
    }
    g_listType = g_type;
  }
  return g_list;
}

void Tick() {
  Prove();
  if (R.state != 1) return;
  const world::Snapshot s = world::Snap();
  const uint64_t now = NowMs();
  SyncDamage(g_oneHit ? 1000.f : g_dmgOn ? g_dmg : 0.f);
  if (!s.valid) return;
  if (R.ammo) {
    if (g_infAmmo && now - g_tAmmo > 5000 && !HasQueued(Op::Ammo)) { g_tAmmo = now; QueueGunAmmo(); }
    if (g_infThrow && now - g_tThrow > 3000 && !HasQueued(Op::Ammo)) { g_tThrow = now; QueueThrowables(); }
  }
  Step(s, now);
}

// ---- loadouts (DataDir\weapon_loadouts.txt: "<slot>=HASH,HASH,...") -------------------------
constexpr int kSlots = 8;
std::mutex g_loadMx;
std::vector<uint32_t> g_loadouts[kSlots + 1];
bool g_loaded = false;

void LoadSlots() {
  std::lock_guard lk(g_loadMx);
  if (g_loaded) return;
  g_loaded = true;
  std::string t;
  if (!ui::ReadText(L"weapon_loadouts.txt", t)) return;
  std::istringstream in(t);
  std::string line;
  while (std::getline(in, line)) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const int slot = atoi(line.substr(0, eq).c_str());
    if (slot < 1 || slot > kSlots) continue;
    std::istringstream items(line.substr(eq + 1));
    std::string h;
    while (std::getline(items, h, ',')) {
      const uint32_t v = (uint32_t)strtoul(h.c_str(), nullptr, 16);
      for (auto& w : kWeapons) if (w.hash == v) { g_loadouts[slot].push_back(v); break; }
    }
  }
}
bool SaveSlots() {
  std::string out;
  {
    std::lock_guard lk(g_loadMx);
    for (int i = 1; i <= kSlots; i++) {
      if (g_loadouts[i].empty()) continue;
      out += std::to_string(i) + "=";
      for (size_t k = 0; k < g_loadouts[i].size(); k++) {
        char b[12];
        snprintf(b, sizeof b, "%s%08X", k ? "," : "", g_loadouts[i][k]);
        out += b;
      }
      out += "\n";
    }
  }
  return ui::WriteText(L"weapon_loadouts.txt", out);
}
std::string SlotText() {
  LoadSlots();
  std::lock_guard lk(g_loadMx);
  const int s = std::clamp(g_slot, 1, kSlots);
  return g_loadouts[s].empty() ? i18n::T("wep.msg.empty") : i18n::F("wep.msg.count", (int)g_loadouts[s].size());
}

// Runs fn on the script thread when the player controls a character.
void WithPed(std::function<void(const world::Snapshot&)> fn) {
  script::Run([fn = std::move(fn)] {
    const world::Snapshot s = world::Snap();
    if (!s.valid || !PedObject(s.ped)) { ui::NotifyKey("wep.msg.noped"); return; }
    fn(s);
  });
}
}  // namespace

CPV_GROUP(Weapons, 20) {
  i18n::Add(kStrings);
  // Greyed out until the game is hooked and the routes are proven, and for good if a proof failed.
  auto giveOk = [] { return game::Ready() && g_giveOk.load() == 1; };
  auto ammoOk = [] { return game::Ready() && g_ammoOk.load() == 1; };
  auto dmgOk = [] { return game::Ready() && g_damageOk.load() == 1; };
  auto& p = ui::Tab("weapon");

  p.Separator("wep.sec.give");
  std::vector<std::string> types;
  for (int i = 0; i <= kTypes; i++) types.push_back("wep.t." + std::to_string(i));
  p.Choice("spawn.wpn.type", &g_type, types).NoSave().NoBind();
  p.List("spawn.wpn.pick", &WeaponList, [](const ui::ListEntry& e) {
    const uint32_t hash = kWeapons[(size_t)e.data].hash;
    WithPed([hash](const world::Snapshot& s) { QueueGive(hash, true, !s.inVehicle); });
  }).When(giveOk, "common.unavailable");

  p.Separator("wep.sec.ammo");
  p.Action("wep.refill", [] {
    WithPed([](const world::Snapshot&) {
      QueueGunAmmo();
      QueueThrowables();
      ui::NotifyKey("wep.msg.refill");
    });
  }).When(ammoOk, "common.unavailable");
  p.Toggle("wep.ammo", &g_infAmmo).When(ammoOk, "common.unavailable");
  p.Toggle("wep.grenades", &g_infThrow).When(ammoOk, "common.unavailable");

  p.Separator("wep.sec.damage");
  p.ToggleFloat("wep.damage", &g_dmgOn, &g_dmg, 1.5f, 20.f, 0.5f, "%.1fx").When(dmgOk, "common.unavailable");
  p.Toggle("wep.onehit", &g_oneHit).When(dmgOk, "common.unavailable");

  p.Separator("wep.sec.loadout");
  p.Int("wep.loadout.slot", &g_slot, 1, kSlots).NoBind();
  p.Info("wep.loadout.info", [] { return SlotText(); });
  p.Action("wep.loadout.save", [] {
    const int slot = std::clamp(g_slot, 1, kSlots);
    WithPed([slot](const world::Snapshot& s) {
      const uintptr_t ped = PedObject(s.ped);
      std::vector<uint32_t> have;
      for (auto& w : kWeapons) if (Owns(ped, w.hash)) have.push_back(w.hash);
      LoadSlots();
      { std::lock_guard lk(g_loadMx); g_loadouts[slot] = have; }
      if (SaveSlots()) ui::NotifyKey("wep.msg.saved", (int)have.size(), slot);
      else ui::NotifyKey("wep.msg.nosave");
    });
  }).When(giveOk, "common.unavailable");
  p.Action("wep.loadout.equip", [] {
    const int slot = std::clamp(g_slot, 1, kSlots);
    LoadSlots();
    std::vector<uint32_t> list;
    { std::lock_guard lk(g_loadMx); list = g_loadouts[slot]; }
    if (list.empty()) { ui::NotifyKey("wep.msg.slotempty", slot); return; }
    WithPed([slot, list](const world::Snapshot&) {
      for (uint32_t h : list) QueueGive(h, false, false);
      ui::NotifyKey("wep.msg.equip", (int)list.size(), slot);
    });
  }).When(giveOk, "common.unavailable");
  p.Action("wep.loadout.delete", [] {
    const int slot = std::clamp(g_slot, 1, kSlots);
    LoadSlots();
    { std::lock_guard lk(g_loadMx); g_loadouts[slot].clear(); }
    if (SaveSlots()) ui::NotifyKey("wep.msg.deleted", slot);
    else ui::NotifyKey("wep.msg.nosave");
  }).Confirm();

  script::Every("weapons", &Tick);
  features::OnShutdown([] { script::RunSync([] { RestoreDamage(); g_ops.clear(); }, 800); });
}
