// cpVICE - Player tab, Police section, heat rows: clear the police identification that stays after the stars
// are gone (face / outfit / weapon / vehicle description, id level) and the search area the map
// keeps circled around the crime scene.
// Mapping, proofs and what to expect: docs/features/heat.md.
//
// Route (ported from the reference trainer's "heatfx" module, re-proven on game 1.0.2.1):
//   1. native 0x0E31A388B1913533 (Handle ped, int 0)  -> appearance/identification clear
//   2. native 0x6D738559B1B46693 (Handle ped)         -> the game's own "escaped" wanted clear
//      (wanted component -> 0x5828B60(wanted, reason 5, 0))
//   3. with no stars left: the game's full wanted reset functions on the player entity
//      (law incident clear, wanted tables, HUD star reset)
//   4. DELETE_INCIDENT 0x9551F511A302F0F2 (int id) for every live incident owned by the player
//   5. a few wanted-component flags/timers the reference clears by hand
// Every game function is byte-proven first; a failed proof skips that step (and logs it).
// Raw game calls run under the game's native lock and inside an SEH guard (ent::Call).
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <atomic>
#include <algorithm>

using namespace cpv;

namespace {
namespace N {
constexpr uint64_t CLEAR_APPEARANCE = 0x0E31A388B1913533;   // (Handle ped, int mark: 0 = current)
constexpr uint64_t ESCAPE_CLEAR = 0x6D738559B1B46693;       // (Handle ped)
constexpr uint64_t DELETE_INCIDENT = 0x9551F511A302F0F2;    // (int incident id)
constexpr uint64_t SET_PLAYER_WANTED_LEVEL = 0x88C97E5E37D82C5F;  // (Handle ped, int)
constexpr uint64_t LOCK_HANDLER = 0x2DFE46C8D8A0DAA1;       // player-ped native: used to prove the lock
}  // namespace N

// ---- byte proofs (game 1.0.2.1). No gs:[0x58] read is part of any pattern. ----------------
// Native handlers: (Handle at +0, int at +0x10) / (Handle) / (int). E8 targets checked below.
constexpr const char* kPAppear =
    "56 48 83 EC 30 83 79 10 00 48 89 CE 78 ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 06 8B 70 10 "
    "48 8B 08 48 8B 40 08";
constexpr const char* kPAppearInner =   // 0x3EB86D0: wanted getter, mark 0 -> wanted+0xCC00
    "56 57 48 83 EC 28 89 D6 E8 ?? ?? ?? ?? 48 85 C0 74 ?? 85 F6 75 ?? 8B 88 00 CC 00 00";
constexpr const char* kPEscape =
    "56 48 83 EC 30 83 79 10 00 48 89 CE 78 ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 06 48 8B 08 "
    "48 8B 40 08";
constexpr const char* kPEscapeInner =   // 0x3EB8530: ... 0x5828B60(wanted, 5, 0)
    "56 57 48 83 EC 28 48 85 C9 74 ?? 8B B9 9C 00 00 00 48 89 CE 89 F9 E8 ?? ?? ?? ?? 84 C0 74 ?? "
    "48 89 F1 E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 89 C1 BA 05 00 00 00 45 31 C0 E8";
constexpr const char* kPDelInc =
    "56 57 48 83 EC 28 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "8B 08 E8";
constexpr const char* kPDelIncInner = "48 83 EC 28 E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 89 C1 48 83 C4 28 E9";
// Incident pool resolver 0xE4F370 (reads the pool global 0xA02CEB8 at +0x0D).
constexpr const char* kPPoolRes = "56 48 83 EC 20 81 F9 FF FF 01 00 74 ?? 4C 8B 05 ?? ?? ?? ?? 89 C8 25 FF FF 01 00";

constexpr uint32_t kRvaAppearInner = 0x3EB86D0, kRvaEscapeInner = 0x3EB8530, kRvaEscapeWorker = 0x5828B60;
constexpr uint32_t kRvaDelIncInner = 0x3EB66C0, kRvaPoolRes = 0xE4F370, kRvaIncidentPool = 0xA02CEB8;
constexpr uint32_t kRvaLawGlobal = 0xA951458, kRvaWantedPool = 0x99AAF70, kRvaVehWantedPool = 0x99AB138;
constexpr uint32_t kRvaComp6DPool = 0x99AB288, kRvaLockObj = 0xAAD44E0;

// Wanted component (index 0x4A on the player entity) - offsets the reference reads/clears.
constexpr int kCompWanted = 0x4A;
constexpr uint32_t kWStars = 0x5F2C, kWIdLevel = 0x5F84, kWTimer = 0x5F34;
constexpr uint32_t kWFlag5E38 = 0x5E38, kWFlag5E74 = 0x5E74, kWFlagCC64 = 0xCC64;
constexpr uint32_t kWByte5DD8 = 0x5DD8, kWByte5ED9 = 0x5ED9, kWByte5F0C = 0x5F0C, kWByte11 = 0x11;
constexpr uint32_t kWWord5EC0 = 0x5EC0;
// Incident pool entry fields.
constexpr uint32_t kIncType = 0x2B58, kIncOwner = 0x2A78, kIncId = 0x2C2C;

CPV_STRINGS(kStrings) = {
    {"heat.sec", "Heat (police record)", "Calor (ficha policial)", "Calor (ficha policial)"},
    {"heat.clear", "Clear heat", "Limpar calor", "Borrar calor"},
    {"heat.clear.d", "Police forget your look (face, clothes, hat, mask, weapon, car) and the search area on the map goes away. Also drops any stars.",
     "A polícia esquece sua aparência (rosto, roupa, chapéu, máscara, arma, carro) e a área de busca some do mapa. Também zera as estrelas.",
     "La policía olvida tu aspecto (cara, ropa, gorra, máscara, arma, coche) y la zona de búsqueda desaparece del mapa. También quita las estrellas."},
    {"heat.never", "Never identified", "Nunca identificado", "Nunca identificado"},
    {"heat.never.d", "Keeps your description off the police record. Once you have no stars, leftover heat and search areas are cleared too. Experimental.",
     "Mantém sua descrição fora da ficha policial. Sem estrelas, o calor restante e as áreas de busca também são limpos. Experimental.",
     "Mantiene tu descripción fuera de la ficha policial. Sin estrellas, el calor restante y las zonas de búsqueda también se borran. Experimental."},
    {"heat.status", "Police record", "Ficha policial", "Ficha policial"},
    {"heat.status.d", "What the game holds about you now: stars, identification level and active incidents.",
     "O que o jogo guarda sobre você agora: estrelas, nível de identificação e ocorrências ativas.",
     "Lo que el juego guarda sobre ti ahora: estrellas, nivel de identificación e incidentes activos."},
    {"heat.msg.done", "Heat cleared: the police no longer know who you are.", "Calor limpo: a polícia não sabe mais quem você é.", "Calor borrado: la policía ya no sabe quién eres."},
    {"heat.msg.partial", "Heat partly cleared - some steps are unavailable on this build.", "Calor limpo em parte - alguns passos não estão disponíveis nesta versão.", "Calor borrado en parte: algunos pasos no están disponibles en esta versión."},
    {"heat.msg.noped", "You are not in control of a character.", "Você não está controlando um personagem.", "No estás controlando a ningún personaje."},
};

// ---- proven routes ------------------------------------------------------------------------
struct Routes {
  bool appear = false, escape = false, delInc = false;    // natives
  uintptr_t pool = 0;                                     // incident pool global (address of the qword)
  uintptr_t pedResolve = 0;
  uintptr_t lawClear = 0, tableClear = 0, poolExpire = 0, clearNotify = 0, vehClear = 0;
  uintptr_t hudReset = 0, hudNotify = 0;
  uintptr_t w5ED8 = 0, wTimer = 0, wFlag = 0;
  uintptr_t c6DEntity = 0, c6DHeat = 0;
  uintptr_t lockAcq = 0, lockRel = 0, lockObj = 0;
} R;
std::atomic<int> g_proof{-1};   // -1 not tried, 0 nothing usable, 1 at least the natives

bool g_never = false;
std::atomic<int> g_stars{-1}, g_idLevel{-1}, g_incidents{-1};

uintptr_t FnRel(const char* name, uint32_t rva, const char* pat, int relAt, uint32_t want) {
  const uintptr_t f = ent::Fn(name, rva, pat);
  if (f && mem::RelTarget(f + relAt, 3, 7) != game::Rva(want)) {
    Log("heat: %s rip target mismatch - step off", name);
    return 0;
  }
  return f;
}

bool Prove() {
  if (g_proof.load() >= 0) return g_proof.load() == 1;
  // Natives.
  if (uintptr_t h = native::Proven(N::CLEAR_APPEARANCE, kPAppear))
    R.appear = mem::CallTarget(h + 0x49) == game::Rva(kRvaAppearInner) &&
               ent::Fn("heat.appear.inner", kRvaAppearInner, kPAppearInner) != 0;
  if (uintptr_t h = native::Proven(N::ESCAPE_CLEAR, kPEscape)) {
    const uintptr_t in = ent::Fn("heat.escape.inner", kRvaEscapeInner, kPEscapeInner);
    R.escape = mem::CallTarget(h + 0x44) == game::Rva(kRvaEscapeInner) && in &&
               mem::CallTarget(in + 0x37) == game::Rva(kRvaEscapeWorker);
  }
  if (uintptr_t h = native::Proven(N::DELETE_INCIDENT, kPDelInc))
    R.delInc = mem::CallTarget(h + 0x23) == game::Rva(kRvaDelIncInner) &&
               ent::Fn("heat.delinc.inner", kRvaDelIncInner, kPDelIncInner) != 0;
  if (FnRel("heat.poolres", kRvaPoolRes, kPPoolRes, 0x0D, kRvaIncidentPool))
    R.pool = game::Rva(kRvaIncidentPool);
  R.pedResolve = ent::Fn("heat.pedres", 0x51AD2B0, "89 CA 81 E2 FF FF 01 00 81 FA FF FF 01 00 75 03 31 C0 C3");

  // Native lock (proven by its handler bytes).
  R.lockAcq = ent::Fn("heat.lock", 0x4B40, "41 57 41 56 56 57 55 53 48 83 EC 28 8B 69 1C 48 8B 19");
  R.lockRel = ent::Fn("heat.unlock", 0x4D9DAB0, "48 8B 01 FF 49 10 75 2A 49 B8 00 00 00 00 FF FF FF FF");
  const uintptr_t lh = (uintptr_t)native::Get(N::LOCK_HANDLER);
  if (R.lockAcq && R.lockRel && lh &&
      mem::Match(lh, "56 57 53 48 83 EC 30 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8") &&
      mem::RelTarget(lh + 0x10, 3, 7) == game::Rva(kRvaLockObj) && mem::CallTarget(lh + 0x1A) == R.lockAcq)
    R.lockObj = game::Rva(kRvaLockObj);

  // Full wanted reset functions (only called under the lock).
  if (R.lockObj) {
    R.lawClear = FnRel("heat.law", 0x56E4080,
        "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 28 48 8B 3D ?? ?? ?? ?? 48 8D 1D", 0x10, kRvaLawGlobal);
    R.tableClear = ent::Fn("heat.table", 0x9B16A0, "56 48 83 EC 30 48 89 CE 48 8D 15 ?? ?? ?? ?? 48 8D 4C 24 28 E8");
    R.poolExpire = FnRel("heat.expire", 0x9B1B10,
        "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 28 48 8B 35 ?? ?? ?? ?? 8B 7E 0C 85 FF", 0x10, kRvaWantedPool);
    R.clearNotify = ent::Fn("heat.notify", 0x56E3DC0, "56 57 48 83 EC 78 48 8D 74 24 30 48 8D 7C 24 28 48 8D 05");
    R.vehClear = FnRel("heat.vehwanted", 0x9B1760,
        "56 57 55 53 48 83 EC 28 48 8B 3D ?? ?? ?? ?? 8B 5F 0C 85 DB", 0x08, kRvaVehWantedPool);
    R.hudReset = ent::Fn("heat.hud", 0x56E3E40, "56 57 53 48 83 EC 40 FF C1 48 8D 05 ?? ?? ?? ?? 48 63 0C 88 48 01 C1 FF E1");
    R.hudNotify = ent::Fn("heat.hudnotify", 0x56E3BF0, "56 57 48 83 EC 28 89 CF 89 D6 89 D0 4C 8D 44 24 20 B9 A0 7C 8E 44");
    R.w5ED8 = ent::Fn("heat.w5ed8", 0x5D0ECF0, "56 48 83 EC 20 88 91 D8 5E 00 00 84 D2 74");
    R.wTimer = ent::Fn("heat.wtimer", 0x56E3F90, "56 57 48 83 EC 28 48 89 CE E8 ?? ?? ?? ?? 05 FF 7B F3 DB 89 86 AC 5D 00 00");
    R.wFlag = ent::Fn("heat.wflag", 0x56E3A40, "8B 05 ?? ?? ?? ?? 85 C0 74 09 80 3D ?? ?? ?? ?? 01 75 09 66 C7 81 10 5F 00 00 00 00");
    R.c6DEntity = ent::Fn("heat.c6d.entity", 0x2AF4E00,
        "41 57 41 56 41 54 56 57 55 53 48 83 EC 20 48 89 CE 8B 89 9C 00 00 00 45 89 CF 45 89 C6 48 89 D7 E8");
    R.c6DHeat = FnRel("heat.c6d.heat", 0x2AF50A0,
        "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 28 4C 8B 25 ?? ?? ?? ?? 48 89 CE 88 54 24 27", 0x10, kRvaComp6DPool);
  }
  const bool ok = R.appear || R.escape;
  Log("heat: routes - appearance %d, escape %d, delete-incident %d, pool %d, lock %d, law %d, table %d, "
      "expire %d, notify %d, veh %d, hud %d/%d, wanted fns %d/%d/%d, comp6D %d/%d",
      R.appear, R.escape, R.delInc, R.pool != 0, R.lockObj != 0, R.lawClear != 0, R.tableClear != 0,
      R.poolExpire != 0, R.clearNotify != 0, R.vehClear != 0, R.hudReset != 0, R.hudNotify != 0,
      R.w5ED8 != 0, R.wTimer != 0, R.wFlag != 0, R.c6DEntity != 0, R.c6DHeat != 0);
  g_proof = ok ? 1 : 0;
  return ok;
}

struct Locked {
  bool held = false;
  Locked() { held = R.lockObj && ent::Call(R.lockAcq, nullptr, {R.lockObj}); }
  ~Locked() { if (held) ent::Call(R.lockRel, nullptr, {R.lockObj}); }
};

// Wanted component of the player entity (its back pointer must name the player).
uintptr_t Wanted(uintptr_t player) {
  if (!player) return 0;
  const uintptr_t w = ent::Component(player, kCompWanted);
  if (!ent::Ok(w)) return 0;
  const uint64_t back = ent::Rd<uint64_t>(w + 8);
  return (back & ~0xFull) == player ? w : 0;
}

// Pool of a fixed global: {items, u32 stride, u32 count, ..., +0x28 flags, +0x30 mask}.
struct Pool { uintptr_t items = 0, flags = 0; uint32_t stride = 0, count = 0, mask = 0; };
bool ReadPool(uintptr_t global, Pool& p) {
  const uintptr_t P = ent::RdPtr(global);
  if (!P) return false;
  p.items = ent::RdPtr(P);
  p.stride = ent::Rd<uint32_t>(P + 8);
  p.count = ent::Rd<uint32_t>(P + 0xC);
  p.flags = ent::RdPtr(P + 0x28);
  p.mask = ent::Rd<uint32_t>(P + 0x30);
  return p.items && p.flags && p.stride && p.stride <= 0x100000 && p.count <= 0x10000;
}
bool PoolValid(uint32_t rva) { Pool p; return ReadPool(game::Rva(rva), p); }

// Incident ids (max 32) whose owner resolves to the player. Script thread.
int PlayerIncidents(uintptr_t player, uint32_t* out, int max) {
  Pool p;
  if (!R.pool || !R.pedResolve || !player || !ReadPool(R.pool, p)) return -1;
  int n = 0;
  const uint32_t cnt = std::min<uint32_t>(p.count, 0x2000);
  for (uint32_t i = 0; i < cnt && n < max; ++i) {
    const uint32_t fl = ent::Rd<uint32_t>(p.flags + i * 4ull, 0);
    if ((fl & p.mask) != p.mask) continue;
    const uintptr_t e = p.items + (uintptr_t)p.stride * i;
    if (ent::Rd<uint32_t>(e + kIncType, 0) != 1) continue;
    const uint32_t owner = ent::Rd<uint32_t>(e + kIncOwner, 0x1FFFF);
    if (owner == 0x1FFFF) continue;
    uint64_t who = 0;
    if (!ent::Call(R.pedResolve, &who, {owner}) || who != player) continue;
    const uint32_t id = ent::Rd<uint32_t>(e + kIncId, 0);
    if (id) out[n++] = id;
  }
  return n;
}

template <class T> void Clear(uintptr_t a, T v) { mem::Put<T>(a, v); }
template <class T> void AndMask(uintptr_t a, T keep) {
  if (auto v = mem::Get<T>(a)) mem::Put<T>(a, (T)(*v & keep));
}

struct Result { int starsBefore = -1, starsAfter = -1, idBefore = -1, idAfter = -1, deleted = 0, steps = 0, skipped = 0; };

// The whole clear. Script thread. `appearanceOnly` = just the identification native.
Result DoClear(Handle ped, bool appearanceOnly, const char* why) {
  Result r;
  const uintptr_t player = ent::LocalPlayer();
  const uintptr_t w = Wanted(player);
  if (w) { r.starsBefore = ent::Rd<int32_t>(w + kWStars, -1); r.idBefore = ent::Rd<int32_t>(w + kWIdLevel, -1); }

  // 1. Appearance / identification (face, outfit, hat, mask, weapon).
  if (R.appear) { native::Call(N::CLEAR_APPEARANCE, ped, 0); ++r.steps; } else ++r.skipped;
  if (appearanceOnly) return r;

  // 2. The game's own escape clear (stars, recognition).
  if (R.escape) { native::Call(N::ESCAPE_CLEAR, ped); ++r.steps; } else ++r.skipped;
  const int starsNow = w ? ent::Rd<int32_t>(w + kWStars, -1) : -1;

  // 3. Full wanted / search-zone reset (only once no stars are left), under the native lock.
  if (player && starsNow <= 0) {
    Locked l;
    if (l.held) {
      auto call = [&](uintptr_t fn, std::initializer_list<uint64_t> a) {
        if (!fn) { ++r.skipped; return; }
        if (ent::Call(fn, nullptr, a)) ++r.steps; else { ++r.skipped; Log("heat: step at %p faulted", (void*)fn); }
      };
      if (ent::RdPtr(game::Rva(kRvaLawGlobal))) call(R.lawClear, {player});
      call(R.tableClear, {player});
      if (PoolValid(kRvaWantedPool)) call(R.poolExpire, {player});
      call(R.clearNotify, {player});
      if (PoolValid(kRvaVehWantedPool)) call(R.vehClear, {player});
      call(R.hudReset, {(uint64_t)(uint32_t)-1});
      call(R.hudNotify, {1, 0});
      if (PoolValid(kRvaComp6DPool)) {
        call(R.c6DEntity, {player, 0, 0, 0});
        call(R.c6DHeat, {player, 1});
      }
      if (w) {
        AndMask<uint8_t>(w + kWFlagCC64, 0xFC);
        Clear<uint8_t>(w + kWByte5DD8, 0);
        Clear<uint8_t>(w + kWByte5ED9, 0);
        Clear<uint8_t>(w + kWByte5F0C, 0);
        AndMask<uint8_t>(w + kWByte11, 0x7F);
        Clear<uint16_t>(w + kWWord5EC0, 0);
        call(R.w5ED8, {w, 0});
        call(R.wTimer, {w});
        call(R.wFlag, {w});
      }
    } else {
      ++r.skipped;
    }
  }
  native::Call(N::SET_PLAYER_WANTED_LEVEL, ped, 0);

  // 4. Delete the incidents (search areas) the player owns.
  if (R.delInc) {
    uint32_t ids[32];
    const int n = PlayerIncidents(player, ids, 32);
    for (int i = 0; i < n; ++i) { native::Call(N::DELETE_INCIDENT, (int)ids[i]); ++r.deleted; }
  }

  // 5. Remaining wanted fields the reference clears.
  if (w) {
    Clear<uint8_t>(w + kWFlag5E38, 0);
    AndMask<uint8_t>(w + kWFlag5E74, 0xF7);
    Clear<int32_t>(w + kWTimer, 0);
    r.starsAfter = ent::Rd<int32_t>(w + kWStars, -1);
    r.idAfter = ent::Rd<int32_t>(w + kWIdLevel, -1);
  }
  Log("heat: clear (%s) - stars %d->%d, id-level %d->%d, incidents deleted %d, steps %d, skipped %d",
      why, r.starsBefore, r.starsAfter, r.idBefore, r.idAfter, r.deleted, r.steps, r.skipped);
  return r;
}

bool Usable() { return g_proof.load() != 0; }   // greys out only after a failed proof

uint64_t g_tHold = 0, g_tFull = 0, g_tStatus = 0;
int g_holdLogged = 0;

void Tick() {
  if (!game::Ready()) return;
  const uint64_t now = NowMs();
  // Status for the info row (reads once a second).
  if (now - g_tStatus >= 1000) {
    g_tStatus = now;
    if (Prove()) {
      const uintptr_t player = ent::LocalPlayer();
      const uintptr_t w = Wanted(player);
      g_stars = w ? ent::Rd<int32_t>(w + kWStars, -1) : -1;
      g_idLevel = w ? ent::Rd<int32_t>(w + kWIdLevel, -1) : -1;
      uint32_t ids[32];
      g_incidents = PlayerIncidents(player, ids, 32);
    }
  }
  if (!g_never || now - g_tHold < 1500) return;
  g_tHold = now;
  if (!Prove()) return;
  const world::Snapshot s = world::Snap();
  if (!s.valid) return;
  const int stars = g_stars.load();
  const bool leftover = stars <= 0 && (g_idLevel.load() > 0 || g_incidents.load() > 0);
  if (leftover && now - g_tFull >= 3000) {
    g_tFull = now;
    DoClear(s.ped, false, "never identified");
  } else {
    DoClear(s.ped, true, "hold");   // logs only the first few times
    if (g_holdLogged < 3) { ++g_holdLogged; Log("heat: never identified - appearance cleared (stars %d)", stars); }
  }
}
}  // namespace

// Rows are placed by the Player group under its "Police" section (player.cpp calls this).
namespace cpv::heat {
void AddRows(ui::Page& p) {
  i18n::Add(kStrings);
  auto ready = [] { return game::Ready(); };
  p.Action("heat.clear", [] {
    script::Run([] {
      const world::Snapshot s = world::Snap();
      if (!s.valid) { ui::NotifyKey("heat.msg.noped"); return; }
      if (!Prove()) { ui::NotifyKey("common.unavailable"); return; }
      const Result r = DoClear(s.ped, false, "request");
      ui::NotifyKey(r.skipped ? "heat.msg.partial" : "heat.msg.done");
    });
  }).When([ready] { return ready() && Usable(); }, "common.unavailable");
  p.Toggle("heat.never", &g_never, [](bool on) {
    Log("heat: never identified %s", on ? "ON" : "OFF");
    g_holdLogged = 0;
  }).When([ready] { return ready() && Usable(); }, "common.unavailable");
  p.Info("heat.status", [] {
    const int s = g_stars.load(), id = g_idLevel.load(), inc = g_incidents.load();
    if (s < 0 && id < 0) return std::string("-");
    char b[64];
    snprintf(b, sizeof b, "%d* | id %d | inc %d", s, id, inc);
    return std::string(b);
  });
}
}  // namespace cpv::heat

CPV_GROUP(PlayerHeat, 7) {
  script::Every("heat", &Tick);
}
