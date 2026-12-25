// cpVICE - Player tab.
// Every native below was identified by name + hash
// and its argument layout was read from the game's handler (docs/reverse-engineering/NATIVES.md).
// Handles: the "player" natives of this game take the player's PED handle.
#include "../features.hpp"
#include "../shared.hpp"
#include <cmath>
#include <algorithm>

using namespace cpv;

namespace {
namespace N {
constexpr uint64_t SET_PLAYER_INVINCIBLE = 0x3CDC5451252F7504;        // (Handle ped, bool)
constexpr uint64_t SET_ENTITY_INVINCIBLE = 0x3BD903475A3C78C9;        // (Handle, bool)
constexpr uint64_t SET_ENTITY_PROOFS = 0x9076F4470511F663;            // (Handle, u8 mask, bool)
constexpr uint64_t SET_PED_CAN_RAGDOLL = 0xA95AB1D54ED7C88F;          // (Handle, bool)
constexpr uint64_t SET_PED_STAMINA_FULL_FRACTION = 0x76405DE098A97F2F; // (Handle, float)
constexpr uint64_t SET_PLAYER_WANTED_LEVEL = 0x88C97E5E37D82C5F;      // (Handle ped, int)
constexpr uint64_t CLEAR_PED_TASKS_IMMEDIATELY = 0x8A0947B3918CD635;  // (Handle)
constexpr uint64_t CLEAR_PED_BLOOD_DAMAGE = 0x5A5BA7E8701DD98A;       // (Handle)
constexpr uint64_t CLEAR_PED_ENV_DIRT = 0x597BAD5A9A7A26AA;           // (Handle)
constexpr uint64_t CLEAR_PED_WETNESS = 0x255BC181638DF889;            // (Handle)
}  // namespace N

// Proof mask bits as the game reads them. The native turns them into damage flags 0 bullet, 1 fire,
// 2 collision (0x8: falls, crashes, being run over), 3 melee, 6 explosion.
constexpr int kProofBullet = 0x1, kProofFire = 0x2, kProofExplosion = 0x4, kProofCollision = 0x8, kProofMelee = 0x10;

CPV_STRINGS(kStrings) = {
    {"pl.sec.survival", "Survival", "Sobrevivência", "Supervivencia"},
    {"pl.god", "God mode", "Modo deus", "Modo dios"},
    {"pl.god.d", "You can't be hurt or killed. Uses the game's own invincibility. If a mission waits for you to go down and gets stuck, use Infinite health instead.",
     "Você não pode ser ferido nem morto. Usa a invencibilidade do próprio jogo. Se uma missão esperar você cair e travar, use Vida infinita.",
     "No puedes recibir daño ni morir. Usa la invencibilidad del propio juego. Si una misión espera a que caigas y se atasca, usa Salud infinita."},
    {"pl.health.inf", "Infinite health", "Vida infinita", "Salud infinita"},
    {"pl.health.inf.d", "You still get hit, react and bleed, but your health refills at once and never runs out. Unlike God mode, story moments that must knock you down or kill you still happen, so missions don't get stuck. Falls, crashes, being thrown off a bike and being run over don't hurt you either. One huge hit, like an explosion right next to you, can still kill you.",
     "Você ainda leva golpes, reage e sangra, mas a vida enche na hora e nunca acaba. Diferente do Modo deus, momentos da história que precisam te derrubar ou matar ainda acontecem, então as missões não travam. Quedas, batidas, ser jogado da moto e atropelamentos também não te machucam. Um golpe enorme, como uma explosão bem ao seu lado, ainda pode matar.",
     "Sigues recibiendo golpes, reaccionando y sangrando, pero la salud se rellena al instante y nunca se acaba. A diferencia del Modo dios, los momentos de la historia que deben derribarte o matarte siguen ocurriendo, así que las misiones no se atascan. Las caídas, los choques, salir despedido de la moto y los atropellos tampoco te hacen daño. Un golpe enorme, como una explosión justo a tu lado, aún puede matarte."},
    {"pl.nofall", "No fall damage", "Sem dano de queda", "Sin daño por caída"},
    {"pl.nofall.d", "While you drop fast or get thrown off a moving vehicle, and for a moment after landing, you can't be hurt.", "Enquanto você cai rápido ou é jogado de um veículo em movimento, e um pouco depois de parar, você não se machuca.", "Mientras caes rápido o sales despedido de un vehículo en marcha, y un momento después de aterrizar, no recibes daño."},
    {"pl.noragdoll", "No ragdoll", "Sem ragdoll", "Sin ragdoll"},
    {"pl.noragdoll.d", "Hits, explosions and cars no longer knock you over.", "Golpes, explosões e carros não te derrubam mais.", "Golpes, explosiones y coches ya no te derriban."},
    {"pl.stamina", "Unlimited stamina", "Fôlego infinito", "Resistencia infinita"},
    {"pl.stamina.d", "Sprint, swim and climb without getting tired. The bars of hold and button-mash activities (gym lifts and other workouts) also stop draining.",
     "Corra, nade e escale sem se cansar. As barras de atividades de segurar ou apertar botões (levantamento na academia e outros treinos) também param de cair.",
     "Corre, nada y escala sin cansarte. Las barras de actividades de mantener o pulsar botones (pesas en el gimnasio y otros entrenamientos) también dejan de bajar."},
    {"pl.focus", "Infinite focus", "Foco infinito", "Enfoque infinito"},
    {"pl.focus.d", "Focus (R3 + L3) never runs out: its meter stays full, and targets you keep in focus don't fade when they move. Experimental.",
     "O foco (R3 + L3) nunca acaba: a barra fica cheia e os alvos que você mantém em foco não somem quando se movem. Experimental.",
     "El enfoque (R3 + L3) nunca se acaba: la barra se mantiene llena y los objetivos que mantienes enfocados no se pierden al moverse. Experimental."},
    {"pl.hunger", "Never hungry", "Nunca com fome", "Sin hambre"},
    {"pl.hunger.d", "Keeps Jason and Lucia fed, so the game never says you are hungry and your health recovers normally. It works as if you had just eaten, renewed every in-game hour. You can still eat. When you turn it off, hunger comes back after the usual time. Experimental.",
     "Mantém Jason e Lucia alimentados: o jogo nunca diz que você está com fome e a vida se recupera normalmente. Funciona como se você tivesse acabado de comer, renovado a cada hora do jogo. Você ainda pode comer. Ao desligar, a fome volta depois do tempo normal. Experimental.",
     "Mantiene a Jason y Lucía alimentados: el juego nunca dice que tienes hambre y la salud se recupera con normalidad. Funciona como si acabaras de comer, renovado cada hora del juego. Aún puedes comer. Al apagarlo, el hambre vuelve tras el tiempo normal. Experimental."},
    {"pl.sec.proofs", "Protection", "Proteção", "Protección"},
    {"pl.proof.bullet", "Bulletproof", "À prova de balas", "Antibalas"},
    {"pl.proof.bullet.d", "Bullets do you no harm.", "Balas não te causam dano.", "Las balas no te hacen daño."},
    {"pl.proof.fire", "Fireproof", "À prova de fogo", "Ignífugo"},
    {"pl.proof.fire.d", "Fire and burning do you no harm.", "Fogo e queimaduras não te causam dano.", "El fuego y las quemaduras no te hacen daño."},
    {"pl.proof.explosion", "Explosion-proof", "À prova de explosões", "A prueba de explosiones"},
    {"pl.proof.explosion.d", "Explosions do you no harm.", "Explosões não te causam dano.", "Las explosiones no te hacen daño."},
    {"pl.proof.melee", "Melee-proof", "À prova de corpo a corpo", "A prueba de cuerpo a cuerpo"},
    {"pl.proof.melee.d", "Punches, kicks and melee weapons do you no harm.", "Socos, chutes e armas brancas não te causam dano.", "Puñetazos, patadas y armas cuerpo a cuerpo no te hacen daño."},
    {"pl.unstuck", "Get unstuck", "Destravar", "Desatascar"},
    {"pl.unstuck.d", "Stops whatever your character is doing so you can move again. On foot only.", "Interrompe o que o personagem está fazendo para você voltar a se mover. Só a pé.", "Detiene lo que hace tu personaje para que puedas moverte de nuevo. Solo a pie."},
    {"pl.cleanblood", "Clean blood & dirt", "Limpar sangue e sujeira", "Limpiar sangre y suciedad"},
    {"pl.cleanblood.d", "Removes blood, dirt and wetness from your character.", "Remove sangue, sujeira e umidade do personagem.", "Quita la sangre, la suciedad y la humedad de tu personaje."},
    {"pl.sec.law", "Wanted level", "Nível de procurado", "Nivel de búsqueda"},
    {"pl.wanted", "Stars", "Estrelas", "Estrellas"},
    {"pl.wanted.d", "Level used by Set wanted level.", "Nível usado por Definir nível de procurado.", "Nivel que usa Fijar nivel de búsqueda."},
    {"pl.wanted.set", "Set wanted level", "Definir nível de procurado", "Fijar nivel de búsqueda"},
    {"pl.wanted.set.d", "Applies the stars above (turns off Never wanted). Raising can take a moment to show.", "Aplica as estrelas acima. Subir pode levar um instante para aparecer.", "Aplica las estrellas de arriba. Subir puede tardar un momento en verse."},
    {"pl.wanted.clear", "Clear wanted level", "Limpar nível de procurado", "Quitar nivel de búsqueda"},
    {"pl.wanted.clear.d", "Sets your wanted level to zero.", "Zera seu nível de procurado.", "Pone tu nivel de búsqueda a cero."},
    {"pl.breath", "Infinite breath", "Fôlego debaixo d'água", "Aliento infinito"},
    {"pl.breath.d", "Stay under water as long as you like.", "Fique debaixo d'água o quanto quiser.", "Quédate bajo el agua todo lo que quieras."},
    {"pl.sec.police", "Police", "Polícia", "Policía"},
    {"pl.never", "Never wanted", "Nunca procurado", "Nunca buscado"},
    {"pl.never.d", "Any wanted level is wiped the moment you get it.", "Qualquer nível de procurado é zerado assim que aparece.", "Cualquier nivel de búsqueda se borra en cuanto aparece."},
    {"pl.sec.char", "Character", "Personagem", "Personaje"},
    {"pl.msg.foot", "On foot only.", "Só a pé.", "Solo a pie."},
    {"pl.msg.wait", "Pressed again too soon - wait a moment.", "Apertou de novo cedo demais - espere um instante.", "Lo pulsaste otra vez demasiado pronto - espera un momento."},
    {"pl.msg.noped", "You are not in control of a character.", "Você não está controlando um personagem.", "No estás controlando a ningún personaje."},
    {"pl.msg.unstuck", "Done: whatever you were doing was stopped.", "Pronto: o que você estava fazendo foi interrompido.", "Hecho: se detuvo lo que estabas haciendo."},
    {"pl.msg.clean", "Cleaned blood, dirt and wetness off your character.", "Sangue, sujeira e umidade removidos do personagem.", "Se quitaron la sangre, la suciedad y la humedad de tu personaje."},
    {"pl.msg.wanted", "Wanted level set to %d.", "Nível de procurado definido para %d.", "Nivel de búsqueda fijado en %d."},
};

bool g_god = false, g_infHealth = false, g_noFall = false, g_noRagdoll = false, g_stamina = false, g_focus = false, g_breath = false, g_fed = false;
bool g_proofBullet = false, g_proofFire = false, g_proofExplosion = false, g_proofMelee = false;
bool g_never = false;
int g_wanted = 2;

// What we have applied to the game, so switching off restores exactly once.
struct Applied {
  Handle ped;
  bool god = false, ragdoll = false, fall = false;
  int proofs = 0;
  uint64_t tGod = 0, tRagdoll = 0, tProofs = 0, tBreath = 0, tNever = 0;
  uint64_t landed = 0, lastUnstuck = 0;
  float vehSpeed = 0;          // speed of the vehicle on the last tick inside it
  bool wasInVeh = false;
  uint64_t thrown = 0;         // left a moving vehicle at this time and has not come to rest yet
  bool healthLogged = false, deathLogged = false, fallLogged = false;
} A;

bool Due(uint64_t& last, uint64_t now, uint64_t period) {
  if (now - last < period) return false;
  last = now;
  return true;
}

int ProofMask() {
  return (g_proofBullet ? kProofBullet : 0) | (g_proofFire ? kProofFire : 0) |
         (g_proofExplosion ? kProofExplosion : 0) | (g_proofMelee ? kProofMelee : 0) |
         (g_infHealth ? kProofCollision : 0);   // Infinite health: falls and crashes can exceed the whole bar in one hit
}

void SetInvincible(Handle ped, bool on) {
  native::Call(N::SET_PLAYER_INVINCIBLE, ped, on);
  native::Call(N::SET_ENTITY_INVINCIBLE, ped, on);
}

// Gives a character back everything we hold on it (character switch, unload).
void ReleasePed() {
  if (!A.ped.Valid() || !world::Exists(A.ped)) return;
  if (A.god || A.fall) SetInvincible(A.ped, false);
  if (A.ragdoll) native::Call(N::SET_PED_CAN_RAGDOLL, A.ped, true);
  if (A.proofs) native::Call(N::SET_ENTITY_PROOFS, A.ped, 0, false);
}

// No fall damage / Infinite health: invincible while dropping fast or tumbling after leaving a moving
// vehicle, until ~1 s after coming to rest. Nothing else is covered, so this is not God mode.
void FallGuard(Handle ped, const world::Snapshot& s, uint64_t now) {
  const bool want = g_noFall || g_infHealth;
  const float speed = std::sqrt(s.vel.x * s.vel.x + s.vel.y * s.vel.y + s.vel.z * s.vel.z);
  if (s.inVehicle) {
    A.vehSpeed = speed;
    A.thrown = 0;
  } else if (A.wasInVeh && A.vehSpeed > 6.f) {
    A.thrown = now;
  }
  A.wasInVeh = s.inVehicle;
  if (A.thrown && now - A.thrown > 8000) A.thrown = 0;

  const bool falling = !s.inVehicle && (s.vel.z < -7.f || (A.thrown && speed > 1.5f));
  if (want && falling) {
    if (!A.fall) {
      native::Call(N::SET_ENTITY_INVINCIBLE, ped, true);
      A.fall = true;
      if (!A.fallLogged) { A.fallLogged = true; Log("player: fall guard on (%s, %.1f m/s; logged once)", A.thrown ? "left a moving vehicle" : "falling", speed); }
    }
    A.landed = 0;
  } else if (A.fall) {
    if (std::fabs(s.vel.z) > 1.f && !s.inVehicle) A.landed = 0;
    else if (!A.landed) { A.landed = now; A.thrown = 0; }   // at rest: running off is not a tumble
    if (!want || (A.landed && now - A.landed > 1200)) {
      if (!g_god) native::Call(N::SET_ENTITY_INVINCIBLE, ped, false);
      A.fall = false;
    }
  }
}

void Tick() {
  world::SetGodHint(g_god);
  const world::Snapshot s = world::Snap();
  if (!s.valid) return;
  const Handle ped = s.ped;
  const uint64_t now = NowMs();
  if (ped != A.ped) {  // first tick or character switch: re-apply everything to the new ped
    ReleasePed();
    A = Applied{};
    A.ped = ped;
  }

  if (g_god) {
    if (!A.god || Due(A.tGod, now, 1000)) { SetInvincible(ped, true); A.god = true; }
  } else if (A.god) {
    SetInvincible(ped, false);
    A.god = A.fall = false;   // the fall guard turns itself on again if it is still needed
  }

  FallGuard(ped, s, now);

  if (g_noRagdoll) {
    if (!A.ragdoll || Due(A.tRagdoll, now, 1000)) { native::Call(N::SET_PED_CAN_RAGDOLL, ped, false); A.ragdoll = true; }
  } else if (A.ragdoll) {
    native::Call(N::SET_PED_CAN_RAGDOLL, ped, true);
    A.ragdoll = false;
  }

  const int mask = ProofMask();
  if (mask != A.proofs || (mask && Due(A.tProofs, now, 2000))) {
    native::Call(N::SET_ENTITY_PROOFS, ped, mask, false);
    A.proofs = mask;
  }

  // Infinite health: health back to full every frame; the health state stays the game's.
  if (g_infHealth) {
    const int r = health::Refill();
    if (r == 1 && !A.healthLogged) { A.healthLogged = true; Log("player: infinite health refilled your health (logged once)"); }
    if (r == -1 && !A.deathLogged) { A.deathLogged = true; Log("player: died while Infinite health was on (scripted death or one hit above full health)"); }
    if (r != -1) A.deathLogged = false;
  }

  // Every frame: a fast drain (strength activities) never shows between refills.
  if (g_stamina) native::Call(N::SET_PED_STAMINA_FULL_FRACTION, ped, 1.0f);
  qte::HoldBars(g_stamina);     // hold / mash prompt bars (activity_bars.cpp)
  focus::Hold(g_focus, ped);    // focus meter and tracked targets (focus.cpp)
  stats::KeepFed(g_fed);        // last meal time (stats.cpp)
  if (g_breath && Due(A.tBreath, now, 100)) world::SetBreath(100.f);
  if (g_never && Due(A.tNever, now, 500)) native::Call(N::SET_PLAYER_WANTED_LEVEL, ped, 0);
}

// Undo everything we hold (unload).
void RestoreAll() {
  ReleasePed();
  world::SetGodHint(false);
  qte::HoldBars(false);
  focus::Release();
  stats::KeepFed(false);
  A = Applied{};
}

// Runs fn(ped, snapshot) on the script thread when the player has a character.
void WithPed(std::function<void(Handle, const world::Snapshot&)> fn) {
  script::Run([fn = std::move(fn)] {
    const world::Snapshot s = world::Snap();
    if (!s.valid) { ui::NotifyKey("pl.msg.noped"); return; }
    fn(s.ped, s);
  });
}
}  // namespace

namespace cpv::heat { void AddRows(ui::Page& p); }

CPV_GROUP(Player, 5) {
  i18n::Add(kStrings);
  auto ready = [] { return game::Ready(); };
  auto& p = ui::Tab("player");

  p.Separator("pl.sec.survival");
  p.Toggle("pl.god", &g_god).When(ready, "ui.notready");
  p.Toggle("pl.health.inf", &g_infHealth).When([] { return game::Ready() && health::Ready(); }, "common.unavailable");
  p.Toggle("pl.nofall", &g_noFall).When(ready, "ui.notready");
  p.Toggle("pl.noragdoll", &g_noRagdoll).When(ready, "ui.notready");
  p.Toggle("pl.stamina", &g_stamina).When(ready, "ui.notready");
  p.Toggle("pl.focus", &g_focus).When([] { return focus::Ready(); }, "common.unavailable");
  p.Toggle("pl.breath", &g_breath).When(ready, "ui.notready");
  p.Toggle("pl.hunger", &g_fed).When([] { return stats::Proven(); }, "common.unavailable");

  p.Separator("pl.sec.proofs");
  p.Toggle("pl.proof.bullet", &g_proofBullet).When(ready, "ui.notready");
  p.Toggle("pl.proof.fire", &g_proofFire).When(ready, "ui.notready");
  p.Toggle("pl.proof.explosion", &g_proofExplosion).When(ready, "ui.notready");
  p.Toggle("pl.proof.melee", &g_proofMelee).When(ready, "ui.notready");

  p.Separator("pl.sec.police");
  p.Toggle("pl.never", &g_never).When(ready, "ui.notready");
  p.Action("pl.wanted.clear", [] {
    WithPed([](Handle ped, const world::Snapshot&) {
      native::Call(N::SET_PLAYER_WANTED_LEVEL, ped, 0);
      ui::NotifyKey("pl.msg.wanted", 0);
    });
  }).When(ready, "ui.notready");
  p.Int("pl.wanted", &g_wanted, 1, 5).NoBind();
  p.Action("pl.wanted.set", [] {
    WithPed([](Handle ped, const world::Snapshot&) {
      if (g_never) g_never = false;
      int lvl = std::clamp(g_wanted, 0, 5);
      native::Call(N::SET_PLAYER_WANTED_LEVEL, ped, lvl);
      ui::NotifyKey("pl.msg.wanted", lvl);
    });
  }).When(ready, "ui.notready");
  heat::AddRows(p);   // clear heat, never identified, status (heat.cpp)

  p.Separator("pl.sec.char");
  p.Sub("pl.x.stats");   // stats & daily activities page, filled by stats.cpp
  p.Action("pl.cleanblood", [] {
    WithPed([](Handle ped, const world::Snapshot&) {
      native::Call(N::CLEAR_PED_BLOOD_DAMAGE, ped);
      native::Call(N::CLEAR_PED_ENV_DIRT, ped);
      native::Call(N::CLEAR_PED_WETNESS, ped);
      ui::NotifyKey("pl.msg.clean");
    });
  }).When(ready, "ui.notready");
  p.Action("pl.unstuck", [] {
    WithPed([](Handle ped, const world::Snapshot& s) {
      if (s.inVehicle) { ui::NotifyKey("pl.msg.foot"); return; }
      if (NowMs() - A.lastUnstuck < 3000) { ui::NotifyKey("pl.msg.wait"); return; }
      A.lastUnstuck = NowMs();
      native::Call(N::CLEAR_PED_TASKS_IMMEDIATELY, ped);
      ui::NotifyKey("pl.msg.unstuck");
    });
  }).When(ready, "ui.notready");

  script::Every("player", &Tick);
  features::OnShutdown([] { script::RunSync(&RestoreAll, 800); });
}
