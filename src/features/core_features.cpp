// cpVICE - Vehicle, World and HUD tabs.
// Only natives whose layouts were read from the game's handlers and known call sites
// are used (docs/reverse-engineering/NATIVES.md). Menu callbacks run on the render thread: anything touching
// the game goes through script::Run.
#include "features.hpp"
#include "../render/input.hpp"
#include <algorithm>
#include <cmath>
#include "imgui.h"

using namespace cpv;

namespace {
namespace N {
constexpr uint64_t SET_ENTITY_INVINCIBLE = 0x3BD903475A3C78C9;   // (Handle, bool)
constexpr uint64_t SET_ENTITY_PROOFS = 0x9076F4470511F663;       // (Handle, u8 mask, bool)
constexpr uint64_t KNOCK_OFF_VEHICLE = 0xE4B883B7859ACA96;       // (Handle ped, int) 1 = never
constexpr uint64_t SET_PED_CONFIG_FLAG = 0x40BE3B9CE6EC01B3;     // (Handle ped, int flag, bool)
constexpr uint64_t SET_TIME_SCALE = 0xAF7AB7A9697D509F;          // (float)
// Per-frame population multipliers (all set to the same value).
constexpr uint64_t kDensity[] = {0x03D84ECC9F9C8B14, 0xC729E2B501205689, 0x6F1E15F3E06E2BBB, 0x5500241FDEFFE663,
                                 0x20E10293D13ADD21, 0x1DF591DA54F2AAC0, 0x5E3FC76785AA9EBC};
}  // namespace N
constexpr float kHornAccel = 30.f;       // m/s added per second while the horn button is held
constexpr int kFlagSeatbelt = 0x453;     // ped config flag set while belted
constexpr int kAllProofs = 0x1 | 0x2 | 0x4 | 0x10;

struct Weather { const char* id; const char* name; };
const Weather kWeather[] = {
    {"wld.w.0", "am_highpressure"}, {"wld.w.1", "am_sunny"}, {"wld.w.2", "am_clear"}, {"wld.w.3", "am_haze"},
    {"wld.w.4", "am_misty"}, {"wld.w.5", "am_patchymist"}, {"wld.w.6", "am_fog"}, {"wld.w.7", "am_veryfoggy"},
    {"wld.w.8", "am_seafog"}, {"wld.w.9", "am_scattered_clouds"}, {"wld.w.10", "am_convection"}, {"wld.w.11", "am_clouds"},
    {"wld.w.12", "am_mixed"}, {"wld.w.13", "am_overcast_bright"}, {"wld.w.14", "am_overcast"}, {"wld.w.15", "am_mixed_heavy"},
    {"wld.w.16", "am_drizzle"}, {"wld.w.17", "am_shower"}, {"wld.w.18", "am_rain"}, {"wld.w.19", "am_heavyrain"},
    {"wld.w.20", "am_thunder"}, {"wld.w.21", "am_thunder_lightning"}, {"wld.w.22", "am_thunder_storm"},
    {"wld.w.23", "am_tropical_storm"}, {"wld.w.24", "am_hurricane"},
};

CPV_STRINGS(kStrings) = {
    // ---- vehicle
    {"veh.sec.protect", "Protection", "Proteção", "Protección"},
    {"veh.god", "Indestructible vehicle", "Veículo indestrutível", "Vehículo indestructible"},
    {"veh.god.d", "The vehicle you drive can't be destroyed by crashes, bullets, fire or explosions.", "O veículo que você dirige não é destruído por batidas, tiros, fogo ou explosões.", "El vehículo que conduces no se destruye por choques, balas, fuego ni explosiones."},
    {"veh.belt", "Seatbelt", "Cinto de segurança", "Cinturón de seguridad"},
    {"veh.belt.d", "You stay in your seat in crashes and on bikes.", "Você continua no banco em batidas e em motos.", "Sigues en tu asiento en choques y en motos."},
    {"veh.sec.drive", "Driving", "Direção", "Conducción"},
    {"veh.boost", "Boost", "Turbo", "Turbo"},
    {"veh.boost.d", "Pushes your vehicle forward along its current direction.", "Empurra o veículo para frente na direção atual.", "Empuja el vehículo hacia delante en su dirección actual."},
    {"veh.boostf", "Boost strength", "Força do turbo", "Fuerza del turbo"},
    {"veh.boostf.d", "Speed added by each boost, in m/s.", "Velocidade somada a cada turbo, em m/s.", "Velocidad añadida por cada turbo, en m/s."},
    {"veh.stop", "Instant stop", "Parada instantânea", "Parada instantánea"},
    {"veh.stop.d", "Kills all of the vehicle's momentum at once.", "Zera todo o movimento do veículo na hora.", "Anula todo el impulso del vehículo al instante."},
    {"veh.hop", "Hop", "Pulo", "Salto"},
    {"veh.hop.d", "Makes the vehicle jump - handy to clear a barrier.", "Faz o veículo pular - útil para passar uma barreira.", "Hace saltar al vehículo: útil para pasar una barrera."},
    {"veh.hornboost", "Horn boost (controller)", "Turbo na buzina (controle)", "Turbo con el claxon (mando)"},
    {"veh.hornboost.d", "Controller only. While this is on, your horn button (press the left stick: L3) also boosts: hold it while driving to keep speeding up. Works while the menu is closed.", "Só no controle. Com isto ligado, o botão da buzina (aperte o analógico esquerdo: L3) também dá turbo: segure enquanto dirige para continuar acelerando. Funciona com o menu fechado.", "Solo con mando. Con esto activado, el botón del claxon (pulsa el stick izquierdo: L3) también da turbo: mantenlo mientras conduces para seguir acelerando. Funciona con el menú cerrado."},
    {"veh.need", "Get in a vehicle first.", "Entre em um veículo primeiro.", "Sube a un vehículo primero."},
    // ---- world
    {"wld.sec.time", "Time of day", "Hora do dia", "Hora del día"},
    {"wld.hour", "Hour", "Hora", "Hora"},
    {"wld.hour.d", "Hour used by Set time and Lock time.", "Hora usada por Definir hora e Travar hora.", "Hora que usan Fijar hora y Bloquear hora."},
    {"wld.settime", "Set time", "Definir hora", "Fijar hora"},
    {"wld.settime.d", "Changes the clock to the hour above.", "Muda o relógio para a hora acima.", "Cambia el reloj a la hora de arriba."},
    {"wld.skip1", "Skip 1 hour", "Avançar 1 hora", "Avanzar 1 hora"},
    {"wld.skip1.d", "Moves the in-game clock forward one hour.", "Adianta o relógio do jogo em uma hora.", "Adelanta el reloj del juego una hora."},
    {"wld.locktime", "Lock time", "Travar hora", "Bloquear hora"},
    {"wld.locktime.d", "Keeps the clock at the hour above.", "Mantém o relógio na hora acima.", "Mantiene el reloj en la hora de arriba."},
    {"wld.sec.weather", "Weather", "Clima", "Clima"},
    {"wld.weather", "Weather", "Clima", "Clima"},
    {"wld.weather.d", "Changes the weather as soon as you pick one.", "Muda o clima assim que você escolhe.", "Cambia el clima en cuanto eliges uno."},
    {"wld.lockweather", "Lock weather", "Travar clima", "Bloquear clima"},
    {"wld.lockweather.d", "Stops the weather from changing on its own.", "Impede que o clima mude sozinho.", "Impide que el clima cambie solo."},
    {"wld.sec.pace", "Pace & population", "Ritmo e população", "Ritmo y población"},
    {"wld.slowmo", "Slow motion", "Câmera lenta", "Cámara lenta"},
    {"wld.slowmo.d", "Slows the whole game down. Left/Right sets the speed.", "Deixa o jogo todo mais lento. Esquerda/Direita ajusta a velocidade.", "Ralentiza todo el juego. Izquierda/Derecha ajusta la velocidad."},
    {"wld.density", "Traffic & crowds", "Trânsito e multidão", "Tráfico y multitudes"},
    {"wld.density.d", "How many cars and people the city spawns. 0% empties the streets.", "Quantos carros e pessoas a cidade gera. 0% esvazia as ruas.", "Cuántos coches y personas genera la ciudad. 0% vacía las calles."},
    {"wld.msg.time", "Time set to %02d:00.", "Hora definida para %02d:00.", "Hora fijada en las %02d:00."},
    {"wld.w.0", "Extra sunny", "Muito ensolarado", "Muy soleado"},
    {"wld.w.1", "Sunny", "Ensolarado", "Soleado"},
    {"wld.w.2", "Clear", "Limpo", "Despejado"},
    {"wld.w.3", "Hazy", "Nebuloso", "Calima"},
    {"wld.w.4", "Misty", "Névoa leve", "Neblina"},
    {"wld.w.5", "Patchy mist", "Névoa esparsa", "Neblina dispersa"},
    {"wld.w.6", "Foggy", "Neblina", "Niebla"},
    {"wld.w.7", "Very foggy", "Neblina densa", "Niebla densa"},
    {"wld.w.8", "Sea fog", "Neblina marítima", "Niebla marina"},
    {"wld.w.9", "Scattered clouds", "Nuvens esparsas", "Nubes dispersas"},
    {"wld.w.10", "Building clouds", "Nuvens se formando", "Nubes en formación"},
    {"wld.w.11", "Cloudy", "Nublado", "Nublado"},
    {"wld.w.12", "Mixed clouds", "Nuvens mistas", "Nubes mixtas"},
    {"wld.w.13", "Bright overcast", "Encoberto claro", "Cubierto claro"},
    {"wld.w.14", "Overcast", "Encoberto", "Cubierto"},
    {"wld.w.15", "Dark overcast", "Encoberto escuro", "Cubierto oscuro"},
    {"wld.w.16", "Drizzle", "Garoa", "Llovizna"},
    {"wld.w.17", "Showers", "Pancadas de chuva", "Chubascos"},
    {"wld.w.18", "Rain", "Chuva", "Lluvia"},
    {"wld.w.19", "Heavy rain", "Chuva forte", "Lluvia intensa"},
    {"wld.w.20", "Thunder", "Trovoada", "Truenos"},
    {"wld.w.21", "Lightning", "Relâmpagos", "Relámpagos"},
    {"wld.w.22", "Thunderstorm", "Tempestade", "Tormenta"},
    {"wld.w.23", "Tropical storm", "Tempestade tropical", "Tormenta tropical"},
    {"wld.w.24", "Hurricane", "Furacão", "Huracán"},
    // ---- hud
    {"hud.sec.gauges", "On-screen readouts", "Indicadores na tela", "Indicadores en pantalla"},
    {"hud.speedo", "Speedometer", "Velocímetro", "Velocímetro"},
    {"hud.speedo.d", "Shows your speed at the bottom right of the screen.", "Mostra sua velocidade no canto inferior direito.", "Muestra tu velocidad abajo a la derecha."},
    {"hud.coords", "Coordinates", "Coordenadas", "Coordenadas"},
    {"hud.coords.d", "Shows your world position at the top of the screen.", "Mostra sua posição no mundo no topo da tela.", "Muestra tu posición en el mundo arriba de la pantalla."},
    {"hud.clock", "In-game clock", "Relógio do jogo", "Reloj del juego"},
    {"hud.clock.d", "Shows the in-game time on screen. Size and place: Clock & date size / position below.", "Mostra a hora do jogo na tela. Tamanho e lugar: Tamanho / posição do relógio e data, abaixo.", "Muestra la hora del juego en pantalla. Tamaño y lugar: Tamaño / posición del reloj y la fecha, abajo."},
    {"hud.date", "In-game date", "Data do jogo", "Fecha del juego"},
    {"hud.date.d", "Shows the in-game date (weekday, day and month) under the clock.", "Mostra a data do jogo (dia da semana, dia e mês) embaixo do relógio.", "Muestra la fecha del juego (día de la semana, día y mes) debajo del reloj."},
    {"hud.sec.clock", "Clock & date", "Relógio e data", "Reloj y fecha"},
    {"hud.clkscale", "Clock size", "Tamanho do relógio", "Tamaño del reloj"},
    {"hud.clkscale.d", "How big the time is drawn (1.0x = small, 2.0x = twice that).", "Tamanho da hora na tela (1.0x = pequeno, 2.0x = o dobro).", "Tamaño de la hora en pantalla (1.0x = pequeño, 2.0x = el doble)."},
    {"hud.datescale", "Date size", "Tamanho da data", "Tamaño de la fecha"},
    {"hud.datescale.d", "How big the date is drawn, separately from the clock.", "Tamanho da data na tela, separado do relógio.", "Tamaño de la fecha en pantalla, aparte del reloj."},
    {"hud.clkbar", "Accent line", "Linha de destaque", "Línea de acento"},
    {"hud.clkbar.d", "The thin pink line beside the clock and date.", "A linha rosa fina ao lado do relógio e da data.", "La línea rosa fina junto al reloj y la fecha."},
    {"hud.clkx", "Position: across", "Posição: horizontal", "Posición: horizontal"},
    {"hud.clkx.d", "0% = left edge, 50% = centre, 100% = right edge. The text lines up with the side it is closest to.", "0% = borda esquerda, 50% = centro, 100% = borda direita. O texto se alinha com o lado mais próximo.", "0% = borde izquierdo, 50% = centro, 100% = borde derecho. El texto se alinea con el lado más cercano."},
    {"hud.clky", "Position: down", "Posição: vertical", "Posición: vertical"},
    {"hud.clky.d", "0% = top edge, 100% = bottom edge.", "0% = borda de cima, 100% = borda de baixo.", "0% = borde superior, 100% = borde inferior."},
    {"hud.clkbg", "Backing", "Fundo", "Fondo"},
    {"hud.clkbg.d", "A soft dark plate behind the clock and date so they stay readable over any part of the game picture (bright sky, the game's own money and HUD numbers).", "Uma placa escura suave atrás do relógio e da data, para continuarem legíveis sobre qualquer parte da imagem do jogo (céu claro, os números de dinheiro e do HUD do jogo).", "Una placa oscura suave detrás del reloj y la fecha para que se lean sobre cualquier parte de la imagen del juego (cielo claro, los números de dinero y del HUD del juego)."},
    {"hud.sec.units", "Units", "Unidades", "Unidades"},
    {"hud.clockfmt", "Clock format", "Formato do relógio", "Formato del reloj"},
    {"hud.clockfmt.d", "24-hour (18:30) or 12-hour (6:30 PM) clock.", "Relógio de 24 horas (18:30) ou de 12 horas (6:30 PM).", "Reloj de 24 horas (18:30) o de 12 horas (6:30 PM)."},
    {"hud.clockfmt.o.24", "24 h", "24 h", "24 h"},
    {"hud.clockfmt.o.12", "12 h (AM/PM)", "12 h (AM/PM)", "12 h (AM/PM)"},
    {"hud.mph", "Use mph", "Usar mph", "Usar mph"},
    {"hud.mph.d", "Speeds in miles per hour instead of km/h.", "Velocidades em milhas por hora em vez de km/h.", "Velocidades en millas por hora en vez de km/h."},
    {"hud.speed", "Current speed", "Velocidade atual", "Velocidad actual"},
    {"hud.speed.d", "Live speed of you or your vehicle.", "Velocidade atual sua ou do veículo.", "Velocidad actual tuya o de tu vehículo."},
};

// ---- state (written by the menu, read by the script tick) -----------------------------------
float g_boost = 15.f;
bool g_horn = false;
bool g_vehGod = false, g_belt = false;
int g_hour = 12, g_weather = 1;
bool g_lockTime = false, g_lockWeather = false, g_slowmo = false, g_density = false;
float g_scale = 0.35f, g_densityPct = 30.f;
bool g_speedo = false, g_coords = false, g_mph = false, g_clock = false, g_date = false;
int g_clockFmt = 0;   // 0 = 24 h, 1 = 12 h
float g_clockScale = 1.6f, g_dateScale = 1.6f;
int g_clockX = 50, g_clockY = 1;   // % of the screen (default: top centre, against the top edge)
bool g_clockBg = true, g_clockBar = true;

struct Applied {
  Handle veh, beltPed;
  bool slowmo = false;
  uint64_t tVeh = 0, tBelt = 0, tTime = 0, tWeather = 0, tScale = 0;
} A;

bool Due(uint64_t& last, uint64_t now, uint64_t period) {
  if (now - last < period) return false;
  last = now;
  return true;
}

void VehProtect(Handle v, bool on) {
  native::Call(N::SET_ENTITY_INVINCIBLE, v, on);
  native::Call(N::SET_ENTITY_PROOFS, v, on ? kAllProofs : 0, false);
}
void Belt(Handle ped, bool on) {
  native::Call(N::KNOCK_OFF_VEHICLE, ped, on ? 1 : 0);
  native::Call(N::SET_PED_CONFIG_FLAG, ped, kFlagSeatbelt, on);   // true while belted
}
void ApplyWeather() {
  world::SetWeather(world::Joaat(kWeather[std::clamp(g_weather, 0, (int)std::size(kWeather) - 1)].name));
}

// Horn boost: while the controller's horn button (left stick click) is held, push the vehicle along its
// travel direction. The pad is read the same way as for the menu (Xbox and PlayStation).
void HornBoost(const world::Snapshot& s, uint64_t now) {
  static uint64_t last = 0;
  static bool logged = false;
  const float dt = std::min<uint64_t>(now - last, 50) / 1000.f;
  last = now;
  if (!g_horn || !s.valid || !s.inVehicle || ui::IsOpen() || !input::GameFocused()) return;
  const input::Pad pad = input::PadState();
  if (!pad.connected || !(pad.buttons & 0x0040 /*XINPUT_GAMEPAD_LEFT_THUMB*/)) return;
  const float hs = std::sqrt(s.vel.x * s.vel.x + s.vel.y * s.vel.y);
  const Vec3 dir = hs > 1.f ? Vec3{s.vel.x / hs, s.vel.y / hs, 0} : world::Forward(s.veh);
  world::SetVelocity(s.veh, s.vel + dir * (kHornAccel * dt));
  if (!logged) { logged = true; Log("vehicle: horn boost pushing at %.1f m/s (logged once)", hs); }
}

void Tick() {
  const world::Snapshot s = world::Snap();
  const uint64_t now = NowMs();

  // Vehicle protection follows the vehicle you are in; the previous one is released.
  Handle want = (g_vehGod && s.valid && s.inVehicle) ? s.veh : Handle{};
  if (want != A.veh) {
    if (A.veh.Valid()) VehProtect(A.veh, false);
    A.veh = want;
    if (want.Valid()) { VehProtect(want, true); A.tVeh = now; }
  } else if (want.Valid() && Due(A.tVeh, now, 1000)) {
    VehProtect(want, true);
  }

  HornBoost(s, now);

  Handle beltWant = (g_belt && s.valid) ? s.ped : Handle{};
  if (beltWant != A.beltPed) {
    if (A.beltPed.Valid()) Belt(A.beltPed, false);
    A.beltPed = beltWant;
    if (beltWant.Valid()) { Belt(beltWant, true); A.tBelt = now; }
  } else if (beltWant.Valid() && Due(A.tBelt, now, 2000)) {
    Belt(beltWant, true);
  }

  if (g_lockTime && Due(A.tTime, now, 1000)) world::ClockSetTime(g_hour, 0);
  if (g_lockWeather && Due(A.tWeather, now, 5000)) ApplyWeather();

  if (g_slowmo) {
    if (!A.slowmo || Due(A.tScale, now, 500)) { native::Call(N::SET_TIME_SCALE, std::clamp(g_scale, 0.05f, 1.f)); A.slowmo = true; }
  } else if (A.slowmo) {
    native::Call(N::SET_TIME_SCALE, 1.0f);
    A.slowmo = false;
  }

  // Population multipliers only last one frame: set them every tick.
  if (g_density) {
    const float d = std::clamp(g_densityPct, 0.f, 100.f) / 100.f;
    for (uint64_t h : N::kDensity) native::Call(h, d);
  }
}

void RestoreAll() {
  if (A.veh.Valid()) VehProtect(A.veh, false);
  if (A.beltPed.Valid()) Belt(A.beltPed, false);
  if (A.slowmo) native::Call(N::SET_TIME_SCALE, 1.0f);
  A = Applied{};
}

// Runs fn(vehicle) on the script thread, or tells the user to get in one.
void WithVehicle(std::function<void(Handle)> fn) {
  script::Run([fn = std::move(fn)] {
    Handle v = world::PlayerVehicle();
    if (!v.Valid()) { ui::NotifyKey("veh.need"); return; }
    fn(v);
  });
}

std::string SpeedText(float ms) {
  char b[32];
  snprintf(b, sizeof b, g_mph ? "%.0f mph" : "%.0f km/h", ms * (g_mph ? 2.23694f : 3.6f));
  return b;
}

// Small rounded readout with an accent underline.
void Badge(ImDrawList* dl, ImVec2 p, const std::string& t, float size) {
  ImFont* f = ImGui::GetFont();
  ImVec2 ts = f->CalcTextSizeA(size, FLT_MAX, 0, t.c_str());
  dl->AddRectFilled(ImVec2(p.x - 14, p.y - 8), ImVec2(p.x + ts.x + 14, p.y + ts.y + 8), IM_COL32(10, 10, 14, 190), 10);
  dl->AddRectFilled(ImVec2(p.x - 14, p.y + ts.y + 5), ImVec2(p.x + ts.x + 14, p.y + ts.y + 8), IM_COL32(255, 61, 129, 255));
  dl->AddText(f, size, p, IM_COL32_WHITE, t.c_str());
}
ImVec2 Measure(const std::string& t, float size) { return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, t.c_str()); }

// Top-right time / date block: right-aligned text with a soft shadow and a thin accent bar, no box.
std::string DateText(const world::Clock& c) {
  static const char* kWd[3][7] = {{"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"},
                                  {"dom", "seg", "ter", "qua", "qui", "sex", "sáb"},
                                  {"dom", "lun", "mar", "mié", "jue", "vie", "sáb"}};
  static const char* kMon[3][12] = {{"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"},
                                    {"jan", "fev", "mar", "abr", "mai", "jun", "jul", "ago", "set", "out", "nov", "dez"},
                                    {"ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic"}};
  const int l = std::clamp((int)i18n::Current(), 0, 2);
  char b[64];
  if (l == 0) snprintf(b, sizeof b, "%s, %s %d", kWd[0][c.weekday], kMon[0][c.month - 1], c.day);
  else snprintf(b, sizeof b, "%s, %d %s", kWd[l][c.weekday], c.day, kMon[l][c.month - 1]);
  return b;
}
// Placed at (X%, Y%) of the screen; lined up left / centre / right by the side it is nearest to, and
// kept fully on screen. Drawn whenever the clock is readable (also in menus, the map and cutscenes).
void DrawClock(ImDrawList* dl, float w, float h) {
  world::Clock c;
  if (!world::ClockRead(c)) return;
  char t[16] = "";
  if (g_clockFmt == 1) snprintf(t, sizeof t, "%d:%02d %s", (c.hour + 11) % 12 + 1, c.minute, c.hour < 12 ? "AM" : "PM");
  else snprintf(t, sizeof t, "%02d:%02d", c.hour, c.minute);
  const std::string d = g_date ? DateText(c) : std::string();
  ImFont* f = ImGui::GetFont();
  const float res = std::max(0.75f, h / 1080.f);
  const float kc = std::clamp(g_clockScale, 0.5f, 4.f) * res, kd = std::clamp(g_dateScale, 0.5f, 4.f) * res;
  const float k = g_clock ? kc : kd;   // spacing follows the main line
  const float big = 30.f * kc, small = 16.f * kd, gap = 2.f * k, pad = 10.f * k;
  const ImVec2 ts = g_clock ? f->CalcTextSizeA(big, FLT_MAX, 0, t) : ImVec2(0, 0);
  const ImVec2 ds = g_date ? f->CalcTextSizeA(small, FLT_MAX, 0, d.c_str()) : ImVec2(0, 0);
  const float bw = std::max(ts.x, ds.x), bh = ts.y + ds.y + (g_clock && g_date ? gap : 0);
  const int align = g_clockX <= 33 ? 0 : g_clockX >= 67 ? 2 : 1;   // left, centre, right
  const float ax = w * std::clamp(g_clockX, 0, 100) / 100.f, ay = h * std::clamp(g_clockY, 0, 100) / 100.f;
  float x0 = align == 0 ? ax : align == 1 ? ax - bw * 0.5f : ax - bw;
  float y0 = ay - bh * std::clamp(g_clockY, 0, 100) / 100.f;   // 0% hangs below the point, 100% sits above it
  x0 = std::clamp(x0, pad + 4.f, std::max(pad + 4.f, w - bw - pad - 4.f));
  y0 = std::clamp(y0, pad * 0.7f + 2.f, std::max(pad * 0.7f + 2.f, h - bh - pad * 0.7f - 2.f));
  if (g_clockBg) {
    dl->AddRectFilled(ImVec2(x0 - pad, y0 - pad * 0.7f), ImVec2(x0 + bw + pad, y0 + bh + pad * 0.7f), IM_COL32(8, 8, 12, 150), 8.f * k);
  }
  if (g_clockBar) {
    const float barX = align == 2 ? x0 + bw + pad * 0.55f : x0 - pad * 0.55f;
    dl->AddRectFilled(ImVec2(barX - 1.f * k, y0 + 2.f * k), ImVec2(barX + 1.f * k, y0 + bh - 2.f * k), IM_COL32(255, 61, 129, 230), 1.f);
  }
  auto line = [&](const char* s, const ImVec2& sz, float size, float y, ImU32 col) {
    const float x = align == 0 ? x0 : align == 1 ? x0 + (bw - sz.x) * 0.5f : x0 + bw - sz.x;
    const float sh = std::max(1.f, size / 30.f);
    dl->AddText(f, size, ImVec2(x + sh, y + sh), IM_COL32(0, 0, 0, 170), s);
    dl->AddText(f, size, ImVec2(x, y), col, s);
  };
  float y = y0;
  if (g_clock) { line(t, ts, big, y, IM_COL32(255, 255, 255, 245)); y += ts.y + gap; }
  if (g_date) line(d.c_str(), ds, small, y, IM_COL32(235, 235, 240, g_clock ? 215 : 240));
}
}  // namespace

CPV_GROUP(Core, 10) {
  i18n::Add(kStrings);
  auto ready = [] { return game::Ready(); };

  // ---- Vehicle ------------------------------------------------------------------------------
  auto& veh = ui::Tab("vehicle");
  veh.Separator("veh.sec.protect");
  veh.Toggle("veh.god", &g_vehGod).When(ready, "ui.notready");
  veh.Toggle("veh.belt", &g_belt).When(ready, "ui.notready");

  veh.Separator("veh.sec.drive");
  veh.Action("veh.boost", [] {
    WithVehicle([](Handle v) { world::SetVelocity(v, world::Velocity(v) + world::Forward(v) * g_boost); });
  }).When(ready, "ui.notready").Hotkey(VK_NUMPAD9);
  veh.Float("veh.boostf", &g_boost, 5.f, 60.f, 5.f, "%.0f m/s").NoBind();
  veh.Action("veh.stop", [] {
    WithVehicle([](Handle v) { world::SetVelocity(v, {}); });
  }).When(ready, "ui.notready").Hotkey(VK_NUMPAD3);
  veh.Action("veh.hop", [] {
    WithVehicle([](Handle v) {
      Vec3 vel = world::Velocity(v);
      vel.z += 8.f;
      world::SetVelocity(v, vel);
    });
  }).When(ready, "ui.notready");
  veh.Toggle("veh.hornboost", &g_horn).When(ready, "ui.notready");

  // ---- World --------------------------------------------------------------------------------
  auto& wld = ui::Tab("world");
  wld.Separator("wld.sec.time");
  wld.Int("wld.hour", &g_hour, 0, 23, 1, "%02d:00").NoBind();
  wld.Action("wld.settime", [] {
    int h = g_hour;
    script::Run([h] { world::ClockSetTime(h, 0); });
    ui::NotifyKey("wld.msg.time", h);
  }).When(ready, "ui.notready");
  wld.Action("wld.skip1", [] { script::Run([] { world::ClockSet(1, 0, 0); }); }).When(ready, "ui.notready");
  wld.Toggle("wld.locktime", &g_lockTime).When(ready, "ui.notready");

  wld.Separator("wld.sec.weather");
  std::vector<std::string> wkeys;
  for (auto& w : kWeather) wkeys.push_back(w.id);
  wld.Choice("wld.weather", &g_weather, wkeys).OnChange([] { script::Run(&ApplyWeather); }).NoSave().When(ready, "ui.notready");
  wld.Toggle("wld.lockweather", &g_lockWeather).When(ready, "ui.notready");

  wld.Separator("wld.sec.pace");
  wld.ToggleFloat("wld.slowmo", &g_slowmo, &g_scale, 0.1f, 0.9f, 0.05f, "%.2fx").When(ready, "ui.notready");
  wld.ToggleFloat("wld.density", &g_density, &g_densityPct, 0.f, 100.f, 10.f, "%.0f%%").When(ready, "ui.notready");

  // ---- HUD ----------------------------------------------------------------------------------
  auto& hud = ui::Tab("hud");
  hud.Separator("hud.sec.gauges");
  hud.Toggle("hud.speedo", &g_speedo);
  hud.Toggle("hud.coords", &g_coords);
  hud.Toggle("hud.clock", &g_clock);
  hud.Toggle("hud.date", &g_date);
  hud.Info("hud.speed", [] { auto s = world::Snap(); return s.valid ? SpeedText(s.speed) : std::string("-"); });
  hud.Separator("hud.sec.units");
  hud.Toggle("hud.mph", &g_mph).NoBind();
  hud.Separator("hud.sec.clock");
  hud.Float("hud.clkscale", &g_clockScale, 0.5f, 4.f, 0.1f, "%.1fx").NoBind();
  hud.Float("hud.datescale", &g_dateScale, 0.5f, 4.f, 0.1f, "%.1fx").NoBind();
  hud.Int("hud.clkx", &g_clockX, 0, 100, 1, "%d%%").NoBind();
  hud.Int("hud.clky", &g_clockY, 0, 100, 1, "%d%%").NoBind();
  hud.Toggle("hud.clkbg", &g_clockBg).NoBind();
  hud.Toggle("hud.clkbar", &g_clockBar).NoBind();
  hud.Choice("hud.clockfmt", &g_clockFmt, {"hud.clockfmt.o.24", "hud.clockfmt.o.12"}).NoBind();

  ui::OnDraw("hud", [](ImDrawList* dl) {
    if (!g_speedo && !g_coords && !g_clock && !g_date) return;
    const float w = render::Width(), h = render::Height();
    if (g_clock || g_date) DrawClock(dl, w, h);
    auto s = world::Snap();
    if (!s.valid) return;
    if (g_speedo) {
      std::string t = SpeedText(s.speed);
      ImVec2 ts = Measure(t, 34.f);
      Badge(dl, ImVec2(w - ts.x - 40, h - ts.y - 40), t, 34.f);
    }
    if (g_coords) {
      char b[96];
      snprintf(b, sizeof b, "X %.1f   Y %.1f   Z %.1f", s.pos.x, s.pos.y, s.pos.z);
      ImVec2 ts = Measure(b, 20.f);
      Badge(dl, ImVec2((w - ts.x) * 0.5f, 22.f), b, 20.f);
    }
  });

  script::Every("core", &Tick);
  features::OnShutdown([] { script::RunSync(&RestoreAll, 800); });
}
