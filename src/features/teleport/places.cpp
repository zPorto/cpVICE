// cpVICE - Teleport tab and Progress tab.
// Both are driven by the location table in data/locations.inc (world positions taken from the
// reference trainer's data for game 1.0.2.1). Teleports run through world::Teleport, which
// streams collision and probes the ground over several script ticks.
#include "../features.hpp"
#include <algorithm>
#include <cstring>
#include <sstream>

using namespace cpv;

namespace {
struct Loc { const char* cat; const char* name; const char* note; float x, y, z; };
const Loc kLocs[] = {
#include "../../data/locations.inc"
};

CPV_STRINGS(kStrings) = {
    // ---- teleport tab
    {"tp.sec.quick", "Quick jumps", "Saltos rápidos", "Saltos rápidos"},
    {"tp.waypoint", "Teleport to waypoint", "Teleportar para o marcador", "Teletransportarse al marcador"},
    {"tp.waypoint.d", "Jumps to the marker you placed on the map and finds the ground under it. Works in a vehicle too.", "Vai até o marcador que você pôs no mapa e acha o chão embaixo dele. Funciona dentro de veículo também.", "Salta al marcador que pusiste en el mapa y busca el suelo debajo. También funciona en un vehículo."},
    {"tp.undo", "Go back", "Voltar", "Volver"},
    {"tp.undo.d", "Returns you to where you were before the last teleport. Press again to swap back.", "Leva você de volta para onde estava antes do último teleporte. Aperte de novo para trocar de volta.", "Te devuelve a donde estabas antes del último teletransporte. Pulsa otra vez para volver."},
    {"tp.lastveh", "Get back in last vehicle", "Voltar ao último veículo", "Volver al último vehículo"},
    {"tp.lastveh.d", "Puts you in the driver's seat of the last vehicle you used.", "Coloca você no banco do motorista do último veículo que usou.", "Te pone en el asiento del conductor del último vehículo que usaste."},
    {"tp.sec.saved", "Saved positions", "Posições salvas", "Posiciones guardadas"},
    {"tp.save", "Save this position", "Salvar esta posição", "Guardar esta posición"},
    {"tp.save.d", "Remembers where you stand now. Saved positions survive restarts.", "Guarda onde você está agora. As posições salvas continuam após reiniciar.", "Recuerda dónde estás ahora. Las posiciones guardadas se conservan al reiniciar."},
    {"tp.saved", "My positions", "Minhas posições", "Mis posiciones"},
    {"tp.saved.d", "Enter teleports. Newest first.", "Enter teleporta. Mais recentes primeiro.", "Enter teletransporta. Las más recientes primero."},
    {"tp.saved.clear", "Forget saved positions", "Apagar posições salvas", "Borrar posiciones guardadas"},
    {"tp.saved.clear.d", "Deletes every saved position. Press twice to confirm.", "Apaga todas as posições salvas. Aperte duas vezes para confirmar.", "Borra todas las posiciones guardadas. Pulsa dos veces para confirmar."},
    {"tp.sec.map", "Around the map", "Pelo mapa", "Por el mapa"},
    {"tp.places", "All places", "Todos os lugares", "Todos los lugares"},
    {"tp.places.d", "Shops, landmarks and districts. Type to filter, Enter to go.", "Lojas, pontos famosos e bairros. Digite para filtrar, Enter para ir.", "Tiendas, lugares conocidos y barrios. Escribe para filtrar, Enter para ir."},
    {"tp.pos.name", "Position %d", "Posição %d", "Posición %d"},
    {"tp.msg.saved", "Saved as Position %d.", "Salvo como Posição %d.", "Guardado como Posición %d."},
    {"tp.msg.cleared", "Saved positions deleted.", "Posições salvas apagadas.", "Posiciones guardadas borradas."},
    {"tp.msg.nowp", "Put a marker on the map first.", "Coloque um marcador no mapa primeiro.", "Pon un marcador en el mapa primero."},
    {"tp.msg.noundo", "Nothing to go back to yet.", "Ainda não há para onde voltar.", "Todavía no hay adónde volver."},
    {"tp.msg.noveh", "No last vehicle to get back in.", "Não há último veículo para voltar.", "No hay último vehículo al que volver."},
    {"tp.msg.fail", "Couldn't find the ground there - you were put back.", "Não deu para achar o chão lá - você foi trazido de volta.", "No se encontró el suelo allí - se te devolvió."},
    {"tp.msg.going", "Teleporting to %s", "Teleportando para %s", "Teletransportando a %s"},
    {"tp.msg.nopos", "Your position isn't known yet.", "Sua posição ainda não é conhecida.", "Tu posición todavía no se conoce."},
    // ---- progress tab
    {"pg.sec.how", "When you pick a place", "Ao escolher um lugar", "Al elegir un lugar"},
    {"pg.mode", "Go there by", "Ir até lá por", "Ir allí con"},
    {"pg.mode.d", "GPS sets a route on your map so you can travel there yourself. Teleport takes you straight there.", "GPS marca uma rota no mapa para você ir por conta própria. Teleporte leva você direto.", "GPS marca una ruta en el mapa para que vayas por tu cuenta. Teletransporte te lleva directo."},
    {"pg.mode.gps", "GPS route", "Rota no GPS", "Ruta GPS"},
    {"pg.mode.tp", "Teleport", "Teleporte", "Teletransporte"},
    {"pg.clear", "Clear GPS route", "Limpar rota do GPS", "Borrar ruta GPS"},
    {"pg.clear.d", "Removes the route and marker from your map.", "Remove a rota e o marcador do mapa.", "Quita la ruta y el marcador del mapa."},
    {"pg.sec.money", "Scores & money", "Golpes e dinheiro", "Golpes y dinero"},
    {"pg.bank", "Banks & safes", "Bancos e cofres", "Bancos y cajas fuertes"},
    {"pg.bank.d", "Every bank branch. Safe codes are shown where known.", "Todas as agências. Os códigos dos cofres aparecem quando conhecidos.", "Todas las sucursales. Los códigos de las cajas aparecen cuando se conocen."},
    {"pg.jewel", "Jewellers", "Joalherias", "Joyerías"},
    {"pg.jewel.d", "Jewellery stores you can hit.", "Joalherias que você pode assaltar.", "Joyerías que puedes asaltar."},
    {"pg.pawn", "Pawn shops & fences", "Penhores e receptadores", "Casas de empeño y peristas"},
    {"pg.pawn.d", "Where to sell what you steal.", "Onde vender o que você rouba.", "Dónde vender lo que robas."},
    {"pg.sec.collect", "Collect & complete", "Coletar e completar", "Coleccionar y completar"},
    {"pg.contract", "Contract cars", "Carros de contrato", "Coches por encargo"},
    {"pg.contract.d", "Where each contract car is parked, with its lock code.", "Onde cada carro de contrato está estacionado, com o código da trava.", "Dónde está aparcado cada coche por encargo, con su código."},
    {"pg.lockup", "Lockups & storage", "Depósitos e guarda-volumes", "Trasteros y almacenes"},
    {"pg.lockup.d", "Lockups and storage units with loot.", "Depósitos e unidades com saque.", "Trasteros y almacenes con botín."},
    {"pg.lore", "Labs, terminals & clues", "Laboratórios, terminais e pistas", "Laboratorios, terminales y pistas"},
    {"pg.lore.d", "Hidden facilities, safes and story clues, with codes where known.", "Instalações escondidas, cofres e pistas da história, com códigos quando conhecidos.", "Instalaciones ocultas, cajas fuertes y pistas de la historia, con códigos cuando se conocen."},
    {"pg.sec.city", "Businesses & pastimes", "Negócios e passatempos", "Negocios y pasatiempos"},
    {"pg.op", "Illegal operations", "Operações ilegais", "Operaciones ilegales"},
    {"pg.op.d", "Businesses you can take over or run.", "Negócios que você pode tomar ou administrar.", "Negocios que puedes tomar o dirigir."},
    {"pg.activity", "Activities", "Atividades", "Actividades"},
    {"pg.activity.d", "Clubs and side activities.", "Clubes e atividades paralelas.", "Clubes y actividades secundarias."},
    {"pg.msg.gps", "GPS route set: %s", "Rota no GPS: %s", "Ruta GPS: %s"},
    {"pg.msg.cleared", "GPS route cleared.", "Rota do GPS removida.", "Ruta GPS borrada."},
};

// ---- lists ---------------------------------------------------------------------------------
std::string CoordText(float x, float y, float z) {
  char b[64];
  snprintf(b, sizeof b, "%.0f, %.0f, %.0f", x, y, z);
  return b;
}

using Entries = std::vector<ui::ListEntry>;
// data = index into kLocs
Entries Build(std::initializer_list<const char*> cats) {
  Entries out;
  for (size_t i = 0; i < std::size(kLocs); i++) {
    const Loc& l = kLocs[i];
    for (const char* c : cats)
      if (!std::strcmp(l.cat, c)) {
        out.push_back({l.name, l.note, CoordText(l.x, l.y, l.z), (uint64_t)i});
        break;
      }
  }
  return out;
}
const Entries& Places() { static Entries e = Build({"place"}); return e; }

// ---- saved positions (render thread only) ----------------------------------------------------
struct Saved { int n; Vec3 p; };
std::vector<Saved> g_saved;          // oldest first
Entries g_savedList;
int g_savedNext = 1;

void RebuildSaved() {
  g_savedList.clear();
  for (auto it = g_saved.rbegin(); it != g_saved.rend(); ++it)
    g_savedList.push_back({i18n::F("tp.pos.name", it->n), "", CoordText(it->p.x, it->p.y, it->p.z), (uint64_t)it->n});
}
void LoadSaved() {
  std::string t;
  g_saved.clear();
  if (ui::ReadText(L"positions.txt", t)) {
    std::istringstream in(t);
    Saved s;
    while (in >> s.n >> s.p.x >> s.p.y >> s.p.z) {
      g_saved.push_back(s);
      g_savedNext = std::max(g_savedNext, s.n + 1);
    }
  }
  RebuildSaved();
}
void StoreSaved() {
  std::ostringstream out;
  for (auto& s : g_saved) out << s.n << ' ' << s.p.x << ' ' << s.p.y << ' ' << s.p.z << '\n';
  ui::WriteText(L"positions.txt", out.str());
}

// ---- going places ----------------------------------------------------------------------------
void GoTo(Vec3 p, bool findGround, std::string name) {
  if (!name.empty()) ui::NotifyKey("tp.msg.going", name.c_str());
  script::Run([p, findGround] {
    world::Teleport(p, findGround, [](bool ok) { if (!ok) ui::NotifyKey("tp.msg.fail"); });
  });
}

int g_mode = 0;   // 0 = GPS, 1 = teleport
void PickLoc(const ui::ListEntry& e) {
  const Loc& l = kLocs[e.data];
  Vec3 p{l.x, l.y, l.z};
  if (g_mode == 1) { GoTo(p, false, l.name); return; }
  script::Run([p] { world::SetWaypoint(p); });
  ui::NotifyKey("pg.msg.gps", l.name);
}

std::string Count(const Entries& e) { return std::to_string(e.size()); }
}  // namespace

CPV_GROUP(Teleport, 20) {
  i18n::Add(kStrings);
  auto ready = [] { return game::Ready(); };
  auto& t = ui::Tab("teleport");

  t.Separator("tp.sec.quick");
  t.Action("tp.waypoint", [] {
    script::Run([] {
      Vec3 p;
      if (!world::Waypoint(p)) { ui::NotifyKey("tp.msg.nowp"); return; }
      world::Teleport(p, true, [](bool ok) { if (!ok) ui::NotifyKey("tp.msg.fail"); });
    });
  }).When(ready, "ui.notready").Hotkey(VK_F5);
  t.Action("tp.undo", [] {
    script::Run([] { if (!world::UndoTeleport()) ui::NotifyKey("tp.msg.noundo"); });
  }).When(ready, "ui.notready");
  t.Action("tp.lastveh", [] {
    script::Run([] {
      Handle veh = world::LastVehicle();
      Handle ped = world::PlayerPed();
      if (!veh.Valid() || !ped.Valid()) { ui::NotifyKey("tp.msg.noveh"); return; }
      if (world::SeatedVehicle() == veh) return;
      world::PutPedInVehicle(ped, veh, -1);
    });
  }).When(ready, "ui.notready");

  t.Separator("tp.sec.saved");
  t.Action("tp.save", [] {
    auto s = world::Snap();
    if (!s.valid || (s.pos.x == 0 && s.pos.y == 0)) { ui::NotifyKey("tp.msg.nopos"); return; }
    g_saved.push_back({g_savedNext, Vec3{s.pos.x, s.pos.y, s.pos.z}});
    ui::NotifyKey("tp.msg.saved", g_savedNext++);
    RebuildSaved();
    StoreSaved();
  }).When(ready, "ui.notready");
  t.List("tp.saved", [] () -> const Entries& { return g_savedList; }, [](const ui::ListEntry& e) {
    for (auto& s : g_saved)
      if ((uint64_t)s.n == e.data) { GoTo(s.p, false, e.name); return; }
  }).Value([] { return Count(g_savedList); }).When(ready, "ui.notready");
  t.Action("tp.saved.clear", [] {
    g_saved.clear();
    g_savedNext = 1;
    RebuildSaved();
    StoreSaved();
    ui::NotifyKey("tp.msg.cleared");
  }).Confirm().NoBind().Hidden([] { return g_saved.empty(); });

  t.Separator("tp.sec.map");
  t.List("tp.places", &Places, [](const ui::ListEntry& e) {
    const Loc& l = kLocs[e.data];
    GoTo({l.x, l.y, l.z}, false, l.name);
  }).Value([] { return Count(Places()); }).When(ready, "ui.notready");

  LoadSaved();
}

CPV_GROUP(Progress, 50) {
  auto ready = [] { return game::Ready(); };
  auto& p = ui::Tab("progress");
  static const Entries bank = Build({"bank"}), jewel = Build({"jeweller"}), pawn = Build({"pawn", "fence"}),
                       contract = Build({"contract"}), lockup = Build({"lockup"}), lore = Build({"lore"}),
                       op = Build({"op"}), act = Build({"activity"});
  auto list = [&](const char* id, const Entries& e) {
    p.List(id, [&e]() -> const Entries& { return e; }, &PickLoc).Value([&e] { return Count(e); }).When(ready, "ui.notready");
  };

  p.Separator("pg.sec.how");
  p.Choice("pg.mode", &g_mode, {"pg.mode.gps", "pg.mode.tp"});
  p.Action("pg.clear", [] {
    script::Run([] { world::ClearWaypoint(); });
    ui::NotifyKey("pg.msg.cleared");
  }).When(ready, "ui.notready");

  p.Separator("pg.sec.money");
  list("pg.bank", bank);
  list("pg.jewel", jewel);
  list("pg.pawn", pawn);

  p.Separator("pg.sec.collect");
  list("pg.contract", contract);
  list("pg.lockup", lockup);
  list("pg.lore", lore);

  p.Separator("pg.sec.city");
  list("pg.op", op);
  list("pg.activity", act);
}
