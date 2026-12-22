// cpVICE - Vehicle tab, spawner (searchable list, spawn in front, delete what we spawned).
//
// GTA VI has no script-visible CREATE_VEHICLE route we could prove, so this drives the game's
// own cheat-code vehicle spawner (RVA 0x3011D30, the function the "spawn vehicle" cheats call
// with a 64-bit model key) - the same route the reference trainer uses. Every function and
// global below is byte-proven against the game on first use, and cross-checked through the
// spawner's own call sites; if anything differs the whole page is greyed out.
// The spawner's first call is the game's once-per-session "cheat used" report (0x30119A0). Every
// spawn goes through CallGuarded below, which makes that report see "already reported" for the
// duration of the call, so the spawn does not mark the save.
// Details and proofs: docs/features/vehicle.md ("Spawner").
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

using namespace cpv;

namespace {
namespace N {
constexpr uint64_t SET_DOORS_LOCKED = 0xF8A2AA2669087595;     // (Handle, int) 1 = unlocked
constexpr uint64_t SET_NEEDS_HOTWIRE_A = 0xE0EF4FFB6A7C23C7;  // (Handle, bool)
constexpr uint64_t SET_NEEDS_HOTWIRE_B = 0xEF7185CF3B34C7C6;  // (Handle, bool)
constexpr uint64_t LOCK_HANDLER = 0x2DFE46C8D8A0DAA1;         // any handler that takes the native lock
}  // namespace N

// Curated from the reference trainer's vehicle name table (0x1808AA540): drivable vehicles only
// (no peds, props, trailers, LOD/damage variants). Names missing from this game build are
// dropped at run time, so the list only ever shows models the game knows.
const char* const kNames[] = {

    "airbus", "airgator", "airmule", "airtug", "akane", "aleutian", "allander", "alvinov1",
    "ambulance", "ambulance2", "animus", "annihilator", "apc", "aphid", "arcturus", "asterope2",
    "astron", "avarus", "azure", "baller2", "baller8", "bandito", "banshee", "barrage",
    "benson", "bfinjection4", "biff", "bison", "bison1800", "bison3800", "bison4", "bison900",
    "blade500", "blast", "blazer4", "blista2", "bmx", "bobcatxl", "bogan", "bombora",
    "boxville", "brigade", "buccaneer", "buffalo", "buffalo6", "buffalo_police", "bulldozer", "burrito",
    "bus2", "buzzard", "caddy", "caddy2", "calder", "calypso", "caracara4x4", "carbonizzare",
    "carbonrs", "cargobob", "cavalcade3", "chavosxs", "cheetah2", "chino", "clarion", "cliffhanger",
    "coach", "coastguard", "comet7", "cometretro", "contender", "coquette", "coquette2", "coquette4",
    "crake", "crane", "crawler", "cretacean", "cruiser", "crusher", "cypher", "declasse500",
    "devanity", "deviant", "dibnah", "digger", "dinghy", "dodo", "dominator", "dominator7",
    "dominator9", "dominatorbuggy", "dominatorclassic", "dorado", "double", "drafter", "dubsta", "dump",
    "duster", "duster2", "dzy", "dzy200", "dzy80", "eboost", "elegy", "emerus",
    "emperor", "enduro", "erode", "esskey", "fcr", "feroci", "firetruk", "firetruk2",
    "flatdeck", "forklift", "fortune", "fr36", "furia", "furrowtc2350", "futo", "ganado",
    "gauntlet4", "gauntlet5", "golfcarthotrod", "granger", "granger3600lx", "gresleyxt", "greta", "grouse",
    "growler", "guardiantx2", "hauler", "hellion", "hemming", "hermes", "hustler", "impaler5",
    "impaler6", "infernus2", "inflatableflamingo", "intruder", "iota", "italirsx", "jet", "jet2",
    "jetmax", "journey", "jubilee", "jugular", "kamacho", "kayak", "landstalker2", "lasso",
    "lazer", "lectro", "lombike", "lowline", "lowline_police", "mallard", "mambagt", "mammatus",
    "manana", "manchez", "marquis", "marshall", "maverick", "mb210", "meritlx", "mesa",
    "metromule", "minivan", "mobilityscooter", "montagne", "montagne_police", "montagnepu", "montagnexl", "moocher",
    "mule", "neon", "nepa", "nightblade2", "nimbe", "nimbus", "outlaw", "packer",
    "paragon", "parkland", "patriot3", "penumbra", "penumbraff", "phantom3", "phoenix", "picador",
    "pmp700", "polmav", "pontoon", "primo", "pulsebike", "ragno", "raiden", "rancher",
    "rebel", "reblagts", "reclaimer", "reclaimerclassic", "rentalbus", "rhino", "rhode", "rhode_police",
    "riata", "riataclassic", "ridgway", "riot", "ripley", "rubble", "ruiner", "rumpo",
    "sanchez", "sandking_4dr", "sandkingxt", "schafter3", "schafters", "schutzen", "scorcher", "seacab",
    "seaenchantress", "seashark", "seasparrow", "sedna", "sentinelclassic2", "sfb1000", "shamal", "shasa",
    "shifter", "shuttle", "skivvy", "slamvan", "sovereign107", "speeder700gt", "speedo", "sprayer",
    "spreader", "spritz", "squalo", "stallion", "stanier", "stanier55", "stanierg2", "stockade",
    "sugoi", "sultan", "sungrazer", "supervolito", "swamp", "swift", "taco", "tailgater2",
    "tao", "telehandler", "tempesta", "thrax", "tiptruck", "torlan", "toros", "towtruck",
    "tractor2", "transgressor", "tribike", "trotter", "tulip", "tulip2", "valkyrie", "vamos",
    "vectre", "verus", "vigero3", "vitello", "vivanite", "volatus", "voyager", "vstr",
    "walton", "wastelander", "wheelchair", "willard", "windsor2", "woodland", "wymankitcar", "xls",
    "yakuruna", "yosemite", "yosemite1500", "youga2", "yougaxl", "zion2", "zombieb", "zorrusso",};

// ---- categories ------------------------------------------------------------------------------
// Vehicle type of each list name: the 20 classes GTA Base uses, in its order. Taken from each model's
// GTA Base page ("Vehicle Class"), with the user's corrections (2026-12-21) on top and the Fandom
// vehicle list for models GTA Base lacks. Anything not listed falls in "Other" (the DZY drones and
// voyager). A misfiled vehicle only shows up in the wrong category; it still spawns the same way.
struct Category { const char* key; const char* names; };
const Category kCategories[] = {
    {"veh.spawn.cat.super", "cheetah2 emerus furia infernus2 italirsx tempesta thrax vitello zorrusso"},
    {"veh.spawn.cat.sports", "banshee carbonizzare comet7 cometretro coquette coquette4 growler mambagt neon schafter3 sentinelclassic2 sultan wymankitcar"},
    {"veh.spawn.cat.moto", "alvinov1 aphid avarus blazer4 carbonrs cliffhanger double enduro esskey fcr lectro lombike manchez nightblade2 nimbe pulsebike ragno sanchez sfb1000 sovereign107 verus zombieb"},
    {"veh.spawn.cat.plane", "airmule dodo duster duster2 jet jet2 lazer mallard mammatus nimbus shamal"},
    {"veh.spawn.cat.heli", "annihilator buzzard cargobob crake maverick polmav seasparrow supervolito swift valkyrie volatus"},
    {"veh.spawn.cat.boat", "airgator azure blade500 bombora calder calypso clarion cretacean dibnah dinghy flatdeck fortune hemming inflatableflamingo jetmax kayak marquis nepa pontoon rhode seaenchantress seashark sedna shasa skivvy speeder700gt squalo tao torlan yakuruna"},
    {"veh.spawn.cat.muscle", "buccaneer chino coquette2 declasse500 devanity deviant dominator dominator7 dominator9 dominatorclassic ganado gauntlet4 gauntlet5 hermes manana phoenix picador slamvan stallion stanier55 transgressor tulip tulip2 vamos vigero3 yosemite"},
    {"veh.spawn.cat.offroad", "bandito bfinjection4 bison4 blast dominatorbuggy marshall outlaw swamp wastelander"},
    {"veh.spawn.cat.cycle", "bmx cruiser crusher eboost erode mobilityscooter scorcher tribike wheelchair"},
    {"veh.spawn.cat.commercial", "benson biff guardiantx2 hauler iota mb210 mule packer phantom3 rubble"},
    {"veh.spawn.cat.coupe", "akane arcturus blista2 cypher drafter elegy fr36 futo hustler lasso paragon penumbra penumbraff ruiner schutzen vectre windsor2 zion2"},
    {"veh.spawn.cat.emergency", "ambulance ambulance2 brigade buffalo_police coastguard firetruk firetruk2 lowline_police montagne_police rhode_police riot stockade"},
    {"veh.spawn.cat.industrial", "bulldozer crane digger dump furrowtc2350 tiptruck tractor2"},
    {"veh.spawn.cat.military", "apc barrage patriot3 rhino ridgway"},
    {"veh.spawn.cat.sedan", "animus asterope2 bogan buffalo buffalo6 chavosxs emperor feroci greta grouse impaler5 impaler6 intruder jugular lowline meritlx parkland pmp700 primo raiden schafters stanier stanierg2 sugoi sungrazer tailgater2 vstr willard woodland"},
    {"veh.spawn.cat.service", "airbus bus2 coach metromule rentalbus seacab"},
    {"veh.spawn.cat.suv", "aleutian allander astron baller2 baller8 cavalcade3 crawler dorado dubsta granger granger3600lx gresleyxt hellion jubilee kamacho landstalker2 mesa montagne montagnexl reblagts riataclassic toros xls"},
    {"veh.spawn.cat.utility", "airtug caddy caddy2 forklift golfcarthotrod ripley sprayer spreader taco telehandler towtruck"},
    {"veh.spawn.cat.van", "boxville burrito journey minivan moocher rumpo shifter shuttle speedo spritz trotter vivanite youga2 yougaxl"},
    {"veh.spawn.cat.pickup", "bison bison1800 bison3800 bison900 bobcatxl caracara4x4 contender montagnepu rancher rebel reclaimer reclaimerclassic riata sandking_4dr sandkingxt walton yosemite1500"},
    {"veh.spawn.cat.other", ""},
};
constexpr int kOther = (int)std::size(kCategories) - 1;

int CategoryOf(const char* name) {
  static const std::unordered_map<std::string, int> map = [] {
    std::unordered_map<std::string, int> m;
    for (int c = 0; c < kOther; c++) {
      const char* p = kCategories[c].names;
      while (*p) {
        const char* e = p;
        while (*e && *e != ' ') e++;
        m.emplace(std::string(p, e), c);
        p = *e ? e + 1 : e;
      }
    }
    return m;
  }();
  auto it = map.find(name);
  return it == map.end() ? kOther : it->second;
}

CPV_STRINGS(kStrings) = {
    {"veh.x.spawn", "Spawn vehicle", "Gerar veículo", "Generar vehículo"},
    {"veh.x.spawn.d", "Pick any vehicle and it appears right in front of you.", "Escolha qualquer veículo e ele aparece bem na sua frente.", "Elige cualquier vehículo y aparece justo delante de ti."},
    {"veh.x.sec.spawnopt", "Options", "Opções", "Opciones"},
    {"veh.x.sec.spawned", "Spawned vehicles", "Veículos gerados", "Vehículos generados"},
    {"veh.spawn.list", "All vehicles", "Todos os veículos", "Todos los vehículos"},
    {"veh.spawn.list.d", "Every vehicle, A to Z. Type to search, Enter to spawn it in front of you.", "Todos os veículos, de A a Z. Digite para buscar, Enter para gerar na sua frente.", "Todos los vehículos, de la A a la Z. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.super", "Super", "Superesportivos", "Superdeportivos"},
    {"veh.spawn.cat.super.d", "Super. Type to search, Enter to spawn it in front of you.", "Superesportivos. Digite para buscar, Enter para gerar na sua frente.", "Superdeportivos. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.sports", "Sports", "Esportivos", "Deportivos"},
    {"veh.spawn.cat.sports.d", "Sports. Type to search, Enter to spawn it in front of you.", "Esportivos. Digite para buscar, Enter para gerar na sua frente.", "Deportivos. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.moto", "Motorcycles", "Motos", "Motos"},
    {"veh.spawn.cat.moto.d", "Motorcycles. Type to search, Enter to spawn it in front of you.", "Motos. Digite para buscar, Enter para gerar na sua frente.", "Motos. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.plane", "Planes", "Aviões", "Aviones"},
    {"veh.spawn.cat.plane.d", "Planes. Type to search, Enter to spawn it in front of you.", "Aviões. Digite para buscar, Enter para gerar na sua frente.", "Aviones. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.heli", "Helicopters", "Helicópteros", "Helicópteros"},
    {"veh.spawn.cat.heli.d", "Helicopters. Type to search, Enter to spawn it in front of you.", "Helicópteros. Digite para buscar, Enter para gerar na sua frente.", "Helicópteros. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.boat", "Boats", "Barcos", "Barcos"},
    {"veh.spawn.cat.boat.d", "Boats. Type to search, Enter to spawn it in front of you.", "Barcos. Digite para buscar, Enter para gerar na sua frente.", "Barcos. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.muscle", "Muscle", "Muscle cars", "Muscle cars"},
    {"veh.spawn.cat.muscle.d", "Muscle. Type to search, Enter to spawn it in front of you.", "Muscle cars. Digite para buscar, Enter para gerar na sua frente.", "Muscle cars. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.offroad", "Off-Road", "Off-road", "Todoterreno"},
    {"veh.spawn.cat.offroad.d", "Off-Road. Type to search, Enter to spawn it in front of you.", "Off-road. Digite para buscar, Enter para gerar na sua frente.", "Todoterreno. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.cycle", "Cycles", "Bicicletas", "Bicicletas"},
    {"veh.spawn.cat.cycle.d", "Cycles. Type to search, Enter to spawn it in front of you.", "Bicicletas. Digite para buscar, Enter para gerar na sua frente.", "Bicicletas. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.commercial", "Commercial", "Comerciais", "Comerciales"},
    {"veh.spawn.cat.commercial.d", "Commercial. Type to search, Enter to spawn it in front of you.", "Comerciais. Digite para buscar, Enter para gerar na sua frente.", "Comerciales. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.coupe", "Coupes", "Cupês", "Cupés"},
    {"veh.spawn.cat.coupe.d", "Coupes. Type to search, Enter to spawn it in front of you.", "Cupês. Digite para buscar, Enter para gerar na sua frente.", "Cupés. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.emergency", "Emergency", "Emergência", "Emergencia"},
    {"veh.spawn.cat.emergency.d", "Emergency. Type to search, Enter to spawn it in front of you.", "Emergência. Digite para buscar, Enter para gerar na sua frente.", "Emergencia. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.industrial", "Industrial", "Industriais", "Industriales"},
    {"veh.spawn.cat.industrial.d", "Industrial. Type to search, Enter to spawn it in front of you.", "Industriais. Digite para buscar, Enter para gerar na sua frente.", "Industriales. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.military", "Military", "Militares", "Militares"},
    {"veh.spawn.cat.military.d", "Military. Type to search, Enter to spawn it in front of you.", "Militares. Digite para buscar, Enter para gerar na sua frente.", "Militares. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.sedan", "Sedans", "Sedãs", "Sedanes"},
    {"veh.spawn.cat.sedan.d", "Sedans. Type to search, Enter to spawn it in front of you.", "Sedãs. Digite para buscar, Enter para gerar na sua frente.", "Sedanes. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.service", "Service", "Serviço", "Servicio"},
    {"veh.spawn.cat.service.d", "Service. Type to search, Enter to spawn it in front of you.", "Serviço. Digite para buscar, Enter para gerar na sua frente.", "Servicio. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.suv", "SUVs", "SUVs", "SUVs"},
    {"veh.spawn.cat.suv.d", "SUVs. Type to search, Enter to spawn it in front of you.", "SUVs. Digite para buscar, Enter para gerar na sua frente.", "SUVs. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.utility", "Utility", "Utilitários", "Utilitarios"},
    {"veh.spawn.cat.utility.d", "Utility. Type to search, Enter to spawn it in front of you.", "Utilitários. Digite para buscar, Enter para gerar na sua frente.", "Utilitarios. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.van", "Vans", "Vans", "Furgonetas"},
    {"veh.spawn.cat.van.d", "Vans. Type to search, Enter to spawn it in front of you.", "Vans. Digite para buscar, Enter para gerar na sua frente.", "Furgonetas. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.pickup", "Pickups", "Picapes", "Pickups"},
    {"veh.spawn.cat.pickup.d", "Pickups. Type to search, Enter to spawn it in front of you.", "Picapes. Digite para buscar, Enter para gerar na sua frente.", "Pickups. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.spawn.cat.other", "Other", "Outros", "Otros"},
    {"veh.spawn.cat.other.d", "Other. Type to search, Enter to spawn it in front of you.", "Outros. Digite para buscar, Enter para gerar na sua frente.", "Otros. Escribe para buscar, Enter para generarlo delante de ti."},
    {"veh.x.sec.spawncat", "By type", "Por tipo", "Por tipo"},
    {"veh.spawn.inside", "Get in after spawning", "Entrar após gerar", "Subir al generarlo"},
    {"veh.spawn.inside.d", "Puts you in the driver's seat of the new vehicle.", "Coloca você no banco do motorista do veículo novo.", "Te sienta al volante del vehículo nuevo."},
    {"veh.spawn.unlocked", "Spawn unlocked", "Gerar destrancado", "Generar desbloqueado"},
    {"veh.spawn.unlocked.d", "New vehicles have their doors unlocked and start without hotwiring.", "Veículos novos vêm destrancados e ligam sem ligação direta.", "Los vehículos nuevos salen sin seguro y arrancan sin puentear."},
    {"veh.spawn.status", "Spawned so far", "Gerados até agora", "Generados hasta ahora"},
    {"veh.spawn.status.d", "Vehicles the trainer spawned this session that can still be deleted.", "Veículos gerados pelo trainer nesta sessão que ainda podem ser apagados.", "Vehículos generados por el trainer en esta sesión que aún se pueden borrar."},
    {"veh.spawn.dellast", "Delete last spawned", "Apagar último gerado", "Borrar el último generado"},
    {"veh.spawn.dellast.d", "Removes the last vehicle the trainer spawned, unless you're sitting in it.", "Remove o último veículo gerado pelo trainer, a menos que você esteja nele.", "Quita el último vehículo generado por el trainer, salvo que vayas en él."},
    {"veh.spawn.delall", "Delete all spawned", "Apagar todos os gerados", "Borrar todos los generados"},
    {"veh.spawn.delall.d", "Removes every vehicle the trainer spawned, except the one you're in.", "Remove todos os veículos gerados pelo trainer, exceto aquele em que você está.", "Quita todos los vehículos generados por el trainer, salvo en el que vas."},
    {"veh.spawn.msg.busy", "Still spawning the previous vehicle.", "Ainda gerando o veículo anterior.", "Todavía generando el vehículo anterior."},
    {"veh.spawn.msg.ok", "Spawned %s.", "%s gerado.", "%s generado."},
    {"veh.spawn.msg.fail", "Could not spawn %s.", "Não foi possível gerar %s.", "No se pudo generar %s."},
    {"veh.spawn.msg.deleted", "Deleted %d vehicle(s).", "%d veículo(s) apagado(s).", "%d vehículo(s) borrado(s)."},
    {"veh.spawn.attach", "(attachment, not drivable)", "(acessório, não dirigível)", "(accesorio, no conducible)"},
    {"veh.spawn.msg.none", "Nothing to delete.", "Nada para apagar.", "Nada que borrar."},
    {"veh.spawn.msg.inside", "You are sitting in it: get out first.", "Você está dentro dele: saia primeiro.", "Estás dentro: bájate primero."},
};

// ---- model key: MurmurHash3 x64-128 (seed 0) of the lowercased name, low+high folded --------
// Verified against the key constants the game's own spawn cheats pass (see vehicle.md).
uint64_t Rotl(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
uint64_t Fmix(uint64_t k) {
  k ^= k >> 33; k *= 0xFF51AFD7ED558CCDull; k ^= k >> 33; k *= 0xC4CEB9FE1A85EC53ull; k ^= k >> 33;
  return k;
}
uint64_t ModelKey(std::string_view name) {
  uint8_t b[128] = {};
  size_t n = 0;
  for (char c : name) {
    if (n >= sizeof b) return 0;
    uint8_t u = (uint8_t)c;
    if (u >= 'A' && u <= 'Z') u += 32; else if (u == '\\') u = '/';
    b[n++] = u;
  }
  const uint64_t c1 = 0x87C37B91114253D5ull, c2 = 0x4CF5AD432745937Full;
  uint64_t h1 = 0, h2 = 0;
  const size_t blocks = n / 16;
  for (size_t i = 0; i < blocks; ++i) {
    uint64_t k1, k2;
    std::memcpy(&k1, b + i * 16, 8);
    std::memcpy(&k2, b + i * 16 + 8, 8);
    k1 *= c1; k1 = Rotl(k1, 31); k1 *= c2; h1 ^= k1;
    h1 = Rotl(h1, 27); h1 += h2; h1 = h1 * 5 + 0x52DCE729;
    k2 *= c2; k2 = Rotl(k2, 33); k2 *= c1; h2 ^= k2;
    h2 = Rotl(h2, 31); h2 += h1; h2 = h2 * 5 + 0x38495AB5;
  }
  const uint8_t* t = b + blocks * 16;
  const size_t r = n & 15;
  uint64_t k1 = 0, k2 = 0;
  for (size_t i = r; i > 8; --i) k2 ^= (uint64_t)t[i - 1] << ((i - 9) * 8);
  if (r > 8) { k2 *= c2; k2 = Rotl(k2, 33); k2 *= c1; h2 ^= k2; }
  for (size_t i = r < 8 ? r : 8; i > 0; --i) k1 ^= (uint64_t)t[i - 1] << ((i - 1) * 8);
  if (r > 0) { k1 *= c1; k1 = Rotl(k1, 31); k1 *= c2; h1 ^= k1; }
  h1 ^= (uint8_t)n; h2 ^= (uint8_t)n;
  h1 += h2; h2 += h1;
  h1 = Fmix(h1); h2 = Fmix(h2);
  return h1 + h2;
}

// ---- cheat-report guard ----------------------------------------------------------------------
// 0x30119A0 runs once per session: if the session id (0xA94378C) differs from the last reported
// one (0x7F028D8) it calls the report (0x33324D0) and stores the id. Setting the reported id to the
// current one around the spawner call skips the report; the old value is put back afterwards, so
// nothing about the game's own state is left changed.
constexpr uint32_t kReportRva = 0x30119A0, kPlayerRva = 0xAB56E38, kSessionRva = 0xA94378C,
                   kReportedRva = 0x7F028D8, kReportCallRva = 0x33324D0;
bool BypassReady() {
  static int state = -1;
  if (state >= 0) return state == 1;
  if (!game::Base()) return false;
  const uintptr_t f = ent::Fn("spawn.report", kReportRva,
      "48 83 EC 28 48 8B 05 ?? ?? ?? ?? 48 85 C0 74 26 48 83 78 20 00 74 1F 8B 05 ?? ?? ?? ?? 3B 05 "
      "?? ?? ?? ?? 74 11 E8 ?? ?? ?? ?? 8B 05 ?? ?? ?? ?? 89 05 ?? ?? ?? ?? 48 83 C4 28 C3");
  const bool ok = f && mem::RelTarget(f + 0x04, 3, 7) == game::Rva(kPlayerRva) &&
                  mem::RelTarget(f + 0x17, 2, 6) == game::Rva(kSessionRva) &&
                  mem::RelTarget(f + 0x1D, 2, 6) == game::Rva(kReportedRva) &&
                  mem::CallTarget(f + 0x25) == game::Rva(kReportCallRva) &&
                  mem::RelTarget(f + 0x2A, 2, 6) == game::Rva(kSessionRva) &&
                  mem::RelTarget(f + 0x30, 2, 6) == game::Rva(kReportedRva);
  if (!ok) Log("veh.spawn: cheat-report guard not proven; spawner disabled");
  state = ok ? 1 : 0;
  return ok;
}
bool CallGuarded(uintptr_t fn, uint64_t arg) {
  const uintptr_t cur = game::Rva(kSessionRva), rep = game::Rva(kReportedRva);
  const uint32_t session = mem::GetOr<uint32_t>(cur, 0), old = mem::GetOr<uint32_t>(rep, 0);
  const bool swap = old != session;
  if (swap && !mem::Put<uint32_t>(rep, session)) return false;
  const bool ok = ent::Call(fn, nullptr, {arg});
  if (swap) mem::Put<uint32_t>(rep, old);
  return ok;
}

// ---- proven engine routes -------------------------------------------------------------------
struct Engine {
  uintptr_t spawner = 0;   // 0x3011D30 cheat spawner (rcx = model key)
  uintptr_t keyIdx = 0;    // 0x00BF810 model key -> archetype index (key, &idx, 0)
  uintptr_t fromId = 0;    // 0x4DD0BD0 entity id -> entity (generation checked)
  uintptr_t del = 0;       // 0x09EA7E0 deferred entity delete (entity, 0)
  uintptr_t req = 0;       // 0x3B25440 streaming request (&req, idx)
  uintptr_t loaded = 0;    // 0x51E7FF0 request loaded? (&req) -> al
  uintptr_t rel = 0;       // 0x52D56F0 release request (&req)
  uintptr_t lock = 0;      // 0x0004B40 native lock acquire (rcx = lock)
  uintptr_t unlock = 0;    // 0x4D9DAB0 native lock release (rcx = lock)
  uintptr_t guid = 0;      // 0x02A6520 entity -> script Handle (entity, &Handle, 2)
  uintptr_t lockObj = 0;   // image+0xAAD44E0
  uintptr_t cheatVeh = 0;  // image+0x6A93230: id of the last cheat-spawned vehicle
  uintptr_t pool = 0;      // image+0xA4B9C40: archetype pool pointer (optional filter)
} E;
std::atomic<int> g_proof{-1};   // -1 not checked yet, 0 failed, 1 ok

bool Prove() {
  if (g_proof.load() >= 0) return g_proof.load() == 1;
  E.spawner = ent::Fn("veh.spawner", 0x3011D30,
      "56 48 81 EC E0 07 00 00 C5 F8 29 B4 24 D0 07 00 00 48 8D 74 24 2C 45 31 C0 48 89 F2 C7 06 FF FF 3F 00 "
      "E8 ?? ?? ?? ?? 8B 06 F7 D0 A9 FF FF 3F 00 0F 84 ?? ?? ?? ?? E8 ?? ?? ?? ?? 8B 0D ?? ?? ?? ?? "
      "E8 ?? ?? ?? ?? 48 85 C0 74 14 48 89 C1 31 D2 E8 ?? ?? ?? ?? 81 0D ?? ?? ?? ?? FF FF 01 00 "
      "48 8B 05 ?? ?? ?? ?? 8B 48 0C 2B 48 10 83 F9 05 0F 82");
  E.keyIdx = ent::Fn("veh.keyidx", 0xBF810,
      "56 57 55 53 48 85 C9 74 4B 44 8B 15 ?? ?? ?? ?? 4D 85 D2 74 3F 49 89 D1 48 89 C8 31 D2 49 F7 F2 "
      "4C 8D 15 ?? ?? ?? ?? 48 6B D2 58");
  E.fromId = ent::Fn("veh.fromid", 0x4DD0BD0,
      "89 C8 25 FF FF 01 00 3D FF FF 01 00 74 4F BA 11 05 00 00 4C 8D 05 ?? ?? ?? ?? C4 E2 68 F7 D1");
  E.del = ent::Fn("veh.delete", 0x9EA7E0,
      "56 48 83 EC 20 48 89 CE 8B 89 9C 00 00 00 E8 ?? ?? ?? ?? 48 85 C0 74 12 F0 0F BA A8 A4 06 00 00 00 "
      "73 07 31 C0 E9 ?? ?? ?? ?? 44 8B 05 ?? ?? ?? ?? 8B 0D ?? ?? ?? ?? 8D 41 01 31 D2 41 F7 F0 89 C8 "
      "F0 0F B1 15 ?? ?? ?? ?? 39 C1 89 C1 75 E8 48 8B 0D ?? ?? ?? ??");
  E.req = ent::Fn("veh.streamreq", 0x3B25440,
      "56 48 83 EC 60 89 54 24 48 48 89 CE F7 D2 66 C7 01 00 00 F7 C2 FF FF 3F 00 74 4D 48 8D 44 24 50 "
      "C5 F8 57 C0 4C 8D 4C 24 4C 4C 8D 05 ?? ?? ?? ?? 48 8D 54 24 48 48 89 F1 C6 44 24 30 00 C6 44 24 28 01 "
      "C6 44 24 20 09 C5 F8 29 00 41 C7 01 00 00 00 00 48 89 44 24 38 E8 ?? ?? ?? ?? 48 89 F1 E8");
  E.loaded = ent::Fn("veh.streamok", 0x51E7FF0,
      "56 48 83 EC 20 48 89 CE E8 ?? ?? ?? ?? 84 C0 74 0D 48 89 F1 48 83 C4 20 5E E9 ?? ?? ?? ?? 31 C0");
  E.rel = ent::Fn("veh.streamrel", 0x52D56F0,
      "56 48 83 EC 20 0F B7 01 A9 FF 3F 00 00 75 06 48 83 C4 20 5E C3 48 89 CE E8 ?? ?? ?? ?? 66 C7 06 00 00");
  E.lock = ent::Fn("veh.lock", 0x4B40, "41 57 41 56 56 57 55 53 48 83 EC 28 8B 69 1C 48 8B 19");
  E.unlock = ent::Fn("veh.unlock", 0x4D9DAB0, "48 8B 01 FF 49 10 75 2A 49 B8 00 00 00 00 FF FF FF FF");
  E.guid = ent::Fn("veh.guid", 0x2A6520,
      "41 56 56 57 53 48 83 EC 38 C5 F8 57 C0 48 89 D6 48 89 CF C5 F8 29 44 24 20 41 83 F8 02 74 20 "
      "41 83 F8 01 75 1E 48 89 F9");
  bool ok = BypassReady() && E.spawner && E.keyIdx && E.fromId && E.del && E.req && E.loaded && E.rel && E.lock &&
            E.unlock && E.guid;
  if (ok) {
    // The spawner's own call sites must reach the functions proven above, and both of its
    // accesses to the "last cheat vehicle" global must land on the same address.
    const uintptr_t s = E.spawner;
    E.cheatVeh = game::Rva(0x6A93230);
    ok = mem::CallTarget(s + 0x36) == game::Rva(kReportRva) &&
         mem::CallTarget(s + 0x22) == E.keyIdx && mem::CallTarget(s + 0x41) == E.fromId &&
         mem::CallTarget(s + 0x50) == E.del && mem::GetOr<uint8_t>(s + 0x81, 0) == 0xE8 &&
         mem::CallTarget(s + 0x81) == E.req && mem::RelTarget(s + 0x3B, 2, 6) == E.cheatVeh &&
         mem::RelTarget(s + 0x55, 2, 10) == E.cheatVeh;
  }
  if (ok) {
    // Native lock: taken from a native handler exactly as the core finds it, must agree with
    // the RVA the reference uses and call the proven acquire function.
    const uintptr_t h = (uintptr_t)native::Get(N::LOCK_HANDLER);
    ok = h && mem::Match(h, "56 57 53 48 83 EC 30 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8") &&
         mem::RelTarget(h + 0x10, 3, 7) == game::Rva(0xAAD44E0) && mem::CallTarget(h + 0x1A) == E.lock;
    if (ok) E.lockObj = game::Rva(0xAAD44E0);
  }
  if (ok) {
    // Archetype pool (only used to filter the list down to vehicle archetypes).
    const uintptr_t site = game::Rva(0x1A5DBF7);
    if (mem::Match(site, "48 8B 35 ?? ?? ?? ?? 8B 7E 0C 85 FF 74 ?? 48 8B 46 28 8B 4E 30") &&
        mem::RelTarget(site, 3, 7) == game::Rva(0xA4B9C40))
      E.pool = game::Rva(0xA4B9C40);
  }
  Log("veh.spawn: engine routes %s (pool filter %s)", ok ? "proven" : "NOT proven", E.pool ? "on" : "off");
  g_proof = ok ? 1 : 0;
  return ok;
}

// Native lock scope: every engine call below runs while holding it, like a native handler.
struct Locked {
  bool held = false;
  Locked() { held = ent::Call(E.lock, nullptr, {E.lockObj}); }
  ~Locked() { if (held) ent::Call(E.unlock, nullptr, {E.lockObj}); }
};

uint32_t IndexOf(uint64_t key) {           // 0x3FFFFF = unknown model
  uint32_t idx = 0x3FFFFF;
  if (!ent::Call(E.keyIdx, nullptr, {key, (uint64_t)&idx, 0})) return 0x3FFFFF;
  return idx & 0x3FFFFF;
}

// ---- list ----------------------------------------------------------------------------------
std::vector<ui::ListEntry> g_list;            // written once on the script thread, then read-only
std::vector<ui::ListEntry> g_catList[std::size(kCategories)];  // same entries, split by category
std::atomic<bool> g_listReady{false};

std::string Pretty(const char* n) {
  std::string s(n);
  bool up = true;
  for (char& c : s) {
    if (c == '_') { c = ' '; up = true; continue; }
    if (up && c >= 'a' && c <= 'z') c = (char)(c - 32);
    up = false;
  }
  return s;
}

// Keys of every vehicle archetype in the pool (empty if the pool doesn't look right).
std::unordered_set<uint64_t> VehicleKeys() {
  std::unordered_set<uint64_t> keys;
  const uintptr_t pool = E.pool ? ent::RdPtr(E.pool) : 0;
  if (!pool) return keys;
  const uintptr_t entries = ent::RdPtr(pool), flags = ent::RdPtr(pool + 0x28);
  const uint32_t stride = ent::Rd<uint32_t>(pool + 8), count = ent::Rd<uint32_t>(pool + 0xC);
  const uint32_t mask = ent::Rd<uint32_t>(pool + 0x30);
  if (!entries || !flags || stride != 0x430 || count == 0 || count > 0x20000 || !mask) return keys;
  for (uint32_t i = 0; i < count; ++i) {
    if ((ent::Rd<uint32_t>(flags + 4ull * i) & mask) != mask) continue;
    const uintptr_t e = entries + (uintptr_t)i * stride;
    if ((ent::Rd<uint8_t>(e + 0x99) & 7) != 5) continue;         // archetype type 5 = vehicle
    if ((ent::Rd<uint8_t>(e + 0x3DA) & 0x1F) == 0x15) continue;  // rail vehicles
    const uint64_t key = ent::Rd<uint64_t>(e + 0x60);
    if (key) keys.insert(key);
  }
  return keys;
}

void BuildList() {
  if (g_listReady) return;
  std::unordered_set<uint64_t> vehicles;
  {
    Locked l;
    if (!l.held) return;
    vehicles = VehicleKeys();
  }
  // Sanity: if the pool filter rejects most of a list that is all vehicles, its offsets are
  // off for this build - fall back to the game's own model lookup alone.
  if (!vehicles.empty()) {
    size_t hits = 0;
    for (const char* n : kNames) hits += vehicles.count(ModelKey(n));
    if (hits < std::size(kNames) / 2) vehicles.clear();
  }
  std::vector<ui::ListEntry> out;
  for (const char* n : kNames) {
    const uint64_t key = ModelKey(n);
    if (!vehicles.empty() && !vehicles.count(key)) continue;
    uint32_t idx;
    { Locked l; if (!l.held) return; idx = IndexOf(key); }
    if (idx == 0x3FFFFF) continue;
    ui::ListEntry e;
    e.name = Pretty(n);
    // Not drivable: they only attach to another vehicle (user report, 2026-12-21).
    if (!std::strcmp(n, "sprayer") || !std::strcmp(n, "spreader")) e.name += std::string(" ") + i18n::T("veh.spawn.attach");
    e.sub = n;
    e.detail = std::to_string(CategoryOf(n));  // category index; turned into its name below
    e.data = key;
    e.image = ui::ImageKey("vehicles", n);  // embedded photo (assets/images/vehicles, .jpg); none for some models
    out.push_back(std::move(e));
  }
  std::sort(out.begin(), out.end(), [](const ui::ListEntry& a, const ui::ListEntry& b) { return a.name < b.name; });
  Log("veh.spawn: %zu of %zu vehicles available (pool filter %s)", out.size(), std::size(kNames),
      vehicles.empty() ? "off" : "on");
  for (auto& e : out) {
    const int c = std::stoi(e.detail);
    e.detail = i18n::T(kCategories[c].key);
    g_catList[c].push_back(e);
  }
  g_list = std::move(out);
  g_listReady = true;
}

const std::vector<ui::ListEntry>& ListSource() {
  static const std::vector<ui::ListEntry> empty;
  return g_listReady ? g_list : empty;
}
const std::vector<ui::ListEntry>& CategorySource(int c) {
  static const std::vector<ui::ListEntry> empty;
  return g_listReady ? g_catList[c] : empty;
}

// ---- spawn state machine (script thread) ----------------------------------------------------
bool g_inside = true, g_unlocked = true;
std::mutex g_mx;
uint64_t g_wantKey = 0;                    // guarded by g_mx
std::string g_wantName;

enum class Stage { Idle, Loading, Waiting } g_stage = Stage::Idle;
uint64_t g_key = 0, g_t0 = 0;
std::string g_name;
alignas(16) uint64_t g_req[2] = {};        // streaming request (the game writes a u16 handle)
bool g_reqHeld = false;
uint32_t g_oldCheat = 0;

struct Spawned { uint32_t id; Handle h; };
std::vector<Spawned> g_spawned;            // script thread only
std::atomic<int> g_count{0};

void ReleaseReq() {
  if (!g_reqHeld) return;
  Locked l;
  if (l.held) ent::Call(E.rel, nullptr, {(uint64_t)g_req});
  g_reqHeld = false;
}

void Fail() {
  ReleaseReq();
  g_stage = Stage::Idle;
  ui::NotifyKey("veh.spawn.msg.fail", g_name.c_str());
}

// Entity for one of our ids, or 0 if it is gone (the lookup checks the id's generation).
uintptr_t Entity(uint32_t id) {
  uint64_t e = 0;
  if (!ent::Call(E.fromId, &e, {id})) return 0;
  return ent::Ok((uintptr_t)e) && ent::Rd<uint32_t>((uintptr_t)e + 0x9C) == id ? (uintptr_t)e : 0;
}

void Finish(uint32_t id) {
  ReleaseReq();
  g_stage = Stage::Idle;
  Handle h{};
  {
    Locked l;
    if (!l.held) return;
    const uintptr_t e = Entity(id);
    if (e) ent::Call(E.guid, nullptr, {(uint64_t)e, (uint64_t)&h, 2});
  }
  g_spawned.push_back({id, h});
  g_count = (int)g_spawned.size();
  if (h.Valid()) {
    if (g_unlocked) {
      native::Call(N::SET_DOORS_LOCKED, h, 1);
      native::Call(N::SET_NEEDS_HOTWIRE_A, h, false);
      native::Call(N::SET_NEEDS_HOTWIRE_B, h, false);
    }
    if (g_inside) world::PutPedInVehicle(world::PlayerPed(), h, -1);
  }
  ui::NotifyKey("veh.spawn.msg.ok", g_name.c_str());
}

void Tick() {
  if (!game::Ready() || !Prove()) return;
  if (!g_listReady) BuildList();
  const uint64_t now = NowMs();
  switch (g_stage) {
    case Stage::Idle: {
      {
        std::lock_guard<std::mutex> lk(g_mx);
        if (!g_wantKey) return;
        g_key = g_wantKey; g_name = g_wantName;
        g_wantKey = 0;
      }
      Locked l;
      if (!l.held) { Fail(); return; }
      const uint32_t idx = IndexOf(g_key);
      if (idx == 0x3FFFFF) { g_stage = Stage::Idle; ui::NotifyKey("veh.spawn.msg.fail", g_name.c_str()); return; }
      g_req[0] = g_req[1] = 0;
      if (!ent::Call(E.req, nullptr, {(uint64_t)g_req, idx})) { ui::NotifyKey("veh.spawn.msg.fail", g_name.c_str()); return; }
      g_reqHeld = true;
      g_stage = Stage::Loading;
      g_t0 = now;
      return;
    }
    case Stage::Loading: {
      uint64_t ok = 0;
      {
        Locked l;
        if (!l.held || !ent::Call(E.loaded, &ok, {(uint64_t)g_req})) ok = 0;
      }
      if (!(ok & 0xFF)) {
        if (now - g_t0 > 8000) Fail();
        return;
      }
      // The spawner deletes the previous cheat vehicle unless the "last cheat vehicle" id has an
      // empty slot, so blank it first: nothing the player already has gets removed.
      Locked l;
      if (!l.held) { Fail(); return; }
      g_oldCheat = mem::GetOr<uint32_t>(E.cheatVeh, 0x1FFFF);
      if (!mem::Put<uint32_t>(E.cheatVeh, g_oldCheat | 0x1FFFF) ||
          !CallGuarded(E.spawner, g_key)) {
        mem::Put<uint32_t>(E.cheatVeh, g_oldCheat);
        Fail();
        return;
      }
      g_stage = Stage::Waiting;
      g_t0 = now;
      return;
    }
    case Stage::Waiting: {
      const uint32_t id = mem::GetOr<uint32_t>(E.cheatVeh, 0x1FFFF);
      if (ent::Slot(id) != 0x1FFFF) {
        mem::Put<uint32_t>(E.cheatVeh, g_oldCheat);   // the game's own cheat keeps its old target
        Finish(id);
        return;
      }
      if (now - g_t0 > 5000) {
        mem::Put<uint32_t>(E.cheatVeh, g_oldCheat);
        Fail();
      }
      return;
    }
  }
}

// Deletes our spawned vehicles (newest first). Never the one the player sits in.
void Delete(bool all) {
  if (g_proof.load() != 1) return;
  // SeatedVehicle, not PlayerVehicle: on foot the current-vehicle native returns the last vehicle
  // driven, which made a spawned car you had driven and left impossible to delete.
  const Handle mine = world::SeatedVehicle();
  int n = 0, skipped = 0;
  for (size_t i = g_spawned.size(); i-- > 0;) {
    const Spawned s = g_spawned[i];
    if (mine.Valid() && s.h == mine) { ++skipped; if (!all) break; continue; }
    {
      Locked l;
      if (!l.held) break;
      const uintptr_t e = Entity(s.id);
      uint64_t r = 0;
      const bool called = e && ent::Call(E.del, &r, {(uint64_t)e, 0});
      if (called) ++n;
      Log("veh.spawn: delete id %08X - %s", s.id, !e ? "already gone" : called ? "deleted" : "delete call failed");
    }
    g_spawned.erase(g_spawned.begin() + (ptrdiff_t)i);   // gone either way
    if (!all) break;
  }
  g_count = (int)g_spawned.size();
  if (n) ui::NotifyKey("veh.spawn.msg.deleted", n);
  else if (skipped) ui::NotifyKey("veh.spawn.msg.inside");
  else ui::NotifyKey("veh.spawn.msg.none");
}
}  // namespace

CPV_GROUP(VehicleSpawn, 31) {
  i18n::Add(kStrings);
  auto ok = [] { return game::Ready() && g_proof.load() != 0; };
  auto& sp = ui::Tab("vehicle").Sub("veh.x.spawn");
  auto pick = [](const ui::ListEntry& e) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (g_wantKey || g_stage != Stage::Idle) { ui::NotifyKey("veh.spawn.msg.busy"); return; }
    g_wantKey = e.data;
    g_wantName = e.name;
  };
  sp.List("veh.spawn.list", &ListSource, pick).When(ok, "common.unavailable");
  sp.Separator("veh.x.sec.spawncat");
  for (int c = 0; c < (int)std::size(kCategories); c++) {
    sp.List(kCategories[c].key, [c]() -> const std::vector<ui::ListEntry>& { return CategorySource(c); }, pick)
        .When(ok, "common.unavailable")
        .Value([c] { return g_listReady ? std::to_string(g_catList[c].size()) : std::string(); })
        .Hidden([c] { return g_listReady && g_catList[c].empty(); });
  }
  sp.Separator("veh.x.sec.spawnopt");
  sp.Toggle("veh.spawn.inside", &g_inside);
  sp.Toggle("veh.spawn.unlocked", &g_unlocked);
  sp.Separator("veh.x.sec.spawned");
  sp.Info("veh.spawn.status", [] { return std::to_string(g_count.load()); });
  sp.Action("veh.spawn.dellast", [] { script::Run([] { Delete(false); }); }).When(ok, "common.unavailable");
  sp.Action("veh.spawn.delall", [] { script::Run([] { Delete(true); }); }).Confirm().When(ok, "common.unavailable");

  script::Every("veh.spawn", &Tick);
  features::OnShutdown([] {
    script::RunSync([] {
      ReleaseReq();
      if (g_stage == Stage::Waiting) mem::Put<uint32_t>(E.cheatVeh, g_oldCheat);
      g_stage = Stage::Idle;
    }, 800);
  });
}
