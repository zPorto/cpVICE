// cpVICE - world helpers.
// Only natives whose argument/return layout was confirmed by reading the game's handlers are
// called here (see docs/reverse-engineering/NATIVES.md). Helpers whose native is not identified yet return a
// neutral value and log once, so features built on them fail quietly instead of crashing.
#include "world.hpp"
#include "engine.hpp"
#include "ent.hpp"
#include <cstring>
#include <mutex>
#include <atomic>
#include <cctype>
#include <cmath>

namespace cpv::world {
namespace N {
constexpr uint64_t PLAYER_PED = 0x2DFE46C8D8A0DAA1;      // (u8 player, 0xFF local) -> Handle
constexpr uint64_t CUR_VEHICLE = 0x4696A1E656B0C1F5;     // () -> Handle
constexpr uint64_t VEL_GET = 0x95BE623A0D24F67E;         // (Handle, int) -> Vec3
constexpr uint64_t VEL_SET = 0x91692E90E3664484;         // (Handle, Vec3)
constexpr uint64_t SEAT = 0xEE3A097B6582F6EB;            // (Handle ped, Handle veh, int seat)
constexpr uint64_t WAYPOINT = 0x3C0878C4D64CF2F8;        // () -> Vec3
constexpr uint64_t CLOCK_ADD = 0x88FE2CC95483DAE3;       // (int h, int m, int s)
constexpr uint64_t SPEED = 0x5ACC207E04945AEF;           // (Handle) -> float
constexpr uint64_t COORDS_GET = 0x27306B56B7FA2D4E;      // (Handle, int bone 0) -> Vec3
constexpr uint64_t COORDS_SET = 0x53E25C7ADC65CCAE;      // (Handle, Vec3, bool, bool, bool, float)
constexpr uint64_t FREEZE = 0x294E68AB82610485;          // (Handle, bool)  [moderate confidence]
constexpr uint64_t GROUND_Z = 0x5D9D3FC0230C96F5;        // (Vec3, float* out) -> bool
constexpr uint64_t REQ_COLLISION = 0x9D5FCC36F5C8DF0E;   // (Vec3)
constexpr uint64_t ENT_INVINCIBLE = 0x3BD903475A3C78C9;  // (Handle, bool)
constexpr uint64_t CLOCK_SET = 0x04D21127C5AD3A60;       // (int h, int m, int s, bool)
constexpr uint64_t WEATHER = 0x5E2192A205C1C357;         // (u32 from, u32 to, float blend, bool)
constexpr uint64_t BREATH = 0x16CA1E254AE061BD;          // (u8 player, float)
constexpr uint64_t ROUTE_CLEAR = 0xFDF2CBC60573BE17;     // ()
constexpr uint64_t ROUTE_SET = 0x6D028598F91FEBEC;       // (int 0, Vec3)
}  // namespace N

namespace {
std::mutex g_snapMx;
Snapshot g_snap;
Handle g_lastVeh;
bool g_godHint = false;

// Teleport job: runs over several script ticks (collision streaming + ground probing).
struct Tp {
  bool active = false, ground = true;
  Vec3 target, origin;
  uint64_t t0 = 0, settle = 0;
  int tries = 0;
  std::function<void(bool)> done;
} g_tp;
bool g_haveUndo = false;
Vec3 g_undo;
Handle g_shield;            // ped kept invincible while arriving
uint64_t g_shieldUntil = 0;

void Pending(const char* what) {
  static std::mutex mx;
  static std::vector<std::string> seen;
  std::lock_guard lk(mx);
  for (auto& s : seen) if (s == what) return;
  seen.emplace_back(what);
  Log("world: %s is not mapped for this game build yet", what);
}
}  // namespace

uint32_t Joaat(std::string_view s) {
  uint32_t h = 0;
  for (char c : s) {
    h += (uint8_t)std::tolower((unsigned char)c);
    h += h << 10;
    h ^= h >> 6;
  }
  h += h << 3;
  h ^= h >> 11;
  h += h << 15;
  return h;
}

// Player index 0 = the local player.
Handle PlayerPed() { return native::Call<Handle>(N::PLAYER_PED, (uint64_t)0); }
Handle Player() { Pending("Player"); return {}; }
// The current-vehicle native's handler (0x4AB1610) returns the vehicle the player sits in, but on
// foot it falls back to the LAST vehicle (player component 0x47: in-vehicle flag = bit 5 of +0x10,
// current vehicle +0x898, last vehicle +0x8A8). So a non-zero result alone does not mean "seated";
// Seated() re-reads the flag and pointer the handler tests. -1 = not proven (trust the native).
static int Seated() {
  static int proven = -1;
  if (proven < 0) {
    const uintptr_t f = ent::Fn("world.curveh", 0x4AB1610,
        "56 48 83 EC 20 48 8B 05 ?? ?? ?? ?? C5 F8 57 C0 C5 F8 11 01 48 85 C0 74 4B 48 89 CE 8B 88 9C 00 00 00 "
        "E8 ?? ?? ?? ?? 48 85 C0 74 38 8A 50 10 48 8B 88 98 08 00 00 C0 EA 05 48 85 C9 41 0F 95 C0 44 84 C2 "
        "75 0C 48 8B 88 A8 08 00 00");
    const uintptr_t look = game::Rva(0x4DD7540);
    proven = f && mem::RelTarget(f + 0x05, 3, 7) == game::Rva(0xAB56E38) && mem::CallTarget(f + 0x22) == look &&
             (mem::GetOr<uint32_t>(look + 0x22, 0) & 0xFFFFFF) == 0x47C183   // add ecx, 0x47 (component 0x47)
             ? 1 : 0;
    if (!proven) Log("world: in-vehicle check not proven; a vehicle you left may still count as yours");
  }
  if (!proven) return -1;
  const uintptr_t c = ent::Component(ent::LocalPlayer(), 0x47);
  if (!c) return -1;
  return (ent::Rd<uint8_t>(c + 0x10) & 0x20) && ent::RdPtr(c + 0x898) ? 1 : 0;
}

Handle PlayerVehicle() {
  Handle v = native::Call<Handle>(N::CUR_VEHICLE);
  if (v.Valid()) g_lastVeh = v;
  return v;
}
Handle SeatedVehicle() {
  const Handle v = PlayerVehicle();
  return v.Valid() && Seated() == 0 ? Handle{} : v;   // on foot the native gives the last vehicle
}
Handle LastVehicle() { return g_lastVeh; }
bool InVehicle() { return PlayerVehicle().Valid(); }
bool IsDriver() { return InVehicle(); }

bool Exists(Handle e) { return e.Valid(); }
// World position.
// The COORDS_GET native (0x27306B56B7FA2D4E) reads 0,0,0 in game on this build with any bone value
// (log 2026-12-20: "-1" and "0" both gave the origin). For the player, and the vehicle the player
// sits in, the position is read from the local player entity instead: entity+0x70 = {float x, y, z, i16 dx, i16 dy} with
// x += dx * 32 and y += dy * 32 (the map is stored as 32 m cells plus an offset). Car theft reads
// vehicles the same way and found them in game, so the layout is confirmed.
namespace {
bool IsOrigin(const Vec3& v) { return std::fabs(v.x) < 0.01f && std::fabs(v.y) < 0.01f && std::fabs(v.z) < 0.01f; }
bool EntityPos(uintptr_t e, Vec3& out) {
  uint8_t b[16];
  if (!e || !mem::Read(e + 0x70, b, sizeof b)) return false;
  float x, y, z;
  int16_t dx, dy;
  std::memcpy(&x, b, 4); std::memcpy(&y, b + 4, 4); std::memcpy(&z, b + 8, 4);
  std::memcpy(&dx, b + 12, 2); std::memcpy(&dy, b + 14, 2);
  x += dx * 32.f;
  y += dy * 32.f;
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || std::fabs(x) >= 200000.f ||
      std::fabs(y) >= 200000.f || z <= -2000.f || z >= 20000.f)
    return false;
  out = Vec3{x, y, z};
  return !IsOrigin(out);
}
}  // namespace

Vec3 Coords(Handle e) {
  if (!e.Valid()) return {};
  if (e == PlayerPed() || e == PlayerVehicle()) {
    Vec3 m;
    if (EntityPos(ent::LocalPlayer(), m)) return m;
  }
  Vec3 p = native::Call<Vec3>(N::COORDS_GET, e, -1);
  static int logged = 0;
  if (IsOrigin(p) && logged < 3) { ++logged; Log("world: position unreadable for handle (native and entity memory both read the origin)"); }
  return p;
}
void SetCoords(Handle e, const Vec3& p) {
  if (e.Valid()) native::Call(N::COORDS_SET, e, Vec3{p.x, p.y, p.z}, true, false, false, 0.0f);
}
float Heading(Handle) { Pending("Heading"); return 0; }
void SetHeading(Handle, float) { Pending("SetHeading"); }
Vec3 Velocity(Handle e) { return e.Valid() ? native::Call<Vec3>(N::VEL_GET, e, 0) : Vec3{}; }
void SetVelocity(Handle e, const Vec3& v) { if (e.Valid()) native::Call(N::VEL_SET, e, v); }
Vec3 Forward(Handle e) {
  Vec3 v = Velocity(e);
  if (v.Len() > 0.5f) return v.Norm();
  Vec3 f = CamForward();
  f.z = 0;
  return f.Len() > 0.01f ? f.Norm() : Vec3{0, 1, 0};
}
float Health(Handle) { Pending("Health"); return 0; }
float MaxHealth(Handle) { Pending("MaxHealth"); return 0; }
void SetHealth(Handle, float) { Pending("SetHealth"); }
void SetInvincible(Handle e, bool on) { if (e.Valid()) native::Call(N::ENT_INVINCIBLE, e, on); }
void SetVisible(Handle, bool) { Pending("SetVisible"); }
void SetCollision(Handle, bool) { Pending("SetCollision"); }
void Freeze(Handle e, bool on) { if (e.Valid()) native::Call(N::FREEZE, e, on); }
uint32_t Model(Handle) { Pending("Model"); return 0; }
void Delete(Handle& e) { Pending("Delete"); e = {}; }
bool IsPed(Handle) { return false; }
bool IsVehicle(Handle) { return false; }
bool IsObject(Handle) { return false; }
uintptr_t Ptr(Handle) { return 0; }
Handle FromPtr(uintptr_t) { return {}; }

void Teleport(const Vec3& p, bool findGround, std::function<void(bool)> done) {
  if (g_tp.active && g_tp.done) g_tp.done(false);   // a newer request replaces the old one
  Handle ped = PlayerPed();
  if (!ped.Valid()) { g_tp = {}; if (done) done(false); return; }
  g_tp = {};
  g_tp.active = true;
  g_tp.ground = findGround;
  g_tp.target = Vec3{p.x, p.y, p.z};
  g_tp.origin = Coords(ped);
  g_tp.t0 = NowMs();
  g_tp.done = std::move(done);
  g_undo = g_tp.origin;
  g_haveUndo = true;
}
bool Teleporting() { return g_tp.active; }
bool UndoTeleport() {
  if (!g_haveUndo) return false;
  Vec3 back = g_undo;
  Teleport(back, false);
  return true;
}
void SetGodHint(bool on) { g_godHint = on; }
void SetWaypoint(const Vec3& p) {
  native::Call(N::ROUTE_CLEAR);
  native::Call(N::ROUTE_SET, 0, Vec3{p.x, p.y, p.z});
}
void ClearWaypoint() { native::Call(N::ROUTE_CLEAR); }
bool Waypoint(Vec3& out) {
  out = native::Call<Vec3>(N::WAYPOINT);
  return std::fabs(out.x) > 0.01f || std::fabs(out.y) > 0.01f;
}
bool GroundZ(const Vec3& p, float& z) {
  float out = 0;
  bool ok = (native::Call<uint64_t>(N::GROUND_Z, Vec3{p.x, p.y, p.z}, &out) & 0xFF) != 0;
  if (ok && std::isfinite(out) && out > -200.f && out < 2000.f) { z = out; return true; }
  return false;
}

bool ModelValid(uint32_t) { Pending("ModelValid"); return false; }
bool ModelIsVehicle(uint32_t) { return false; }
void WithModel(uint32_t, std::function<void(bool)> fn, uint32_t) { Pending("WithModel"); if (fn) fn(false); }
void ReleaseModel(uint32_t) {}
Handle CreateVehicle(uint32_t, const Vec3&, float) { Pending("CreateVehicle"); return {}; }
Handle CreatePed(uint32_t, const Vec3&, float) { Pending("CreatePed"); return {}; }
Handle CreateObject(uint32_t, const Vec3&) { Pending("CreateObject"); return {}; }
void PutPedInVehicle(Handle ped, Handle veh, int seat) {
  if (ped.Valid() && veh.Valid()) native::Call(N::SEAT, ped, veh, seat);
}

Vec3 CamCoords() { return {}; }
Vec3 CamRotation() { return {}; }
Vec3 CamForward() {
  Vec3 r = CamRotation();
  if (r.x == 0 && r.z == 0) return {0, 1, 0};
  float p = r.x * 0.0174533f, y = r.z * 0.0174533f;
  return Vec3{-std::sin(y) * std::cos(p), std::cos(y) * std::cos(p), std::sin(p)};
}
bool Raycast(const Vec3&, const Vec3&, Vec3&, Handle*, Handle) { Pending("Raycast"); return false; }

int WantedLevel() { return 0; }
void SetWantedLevel(int) { Pending("SetWantedLevel"); }
bool ClockRead(Clock& out) {
  static std::atomic<int> proof{0};   // 0 unknown, 1 ok, 2 failed (render and script threads)
  if (!proof) {
    if (!game::Ready()) return false;
    const uintptr_t r = game::Rva(0x5DCD46);   // mov r9d, [clock+0xC] in the game's own date reader
    proof = mem::Match(r, "44 8B 0D") && mem::RelTarget(r, 3, 7) == game::Rva(0xAB5CDC0 + 0xC) ? 1 : 2;
    if (proof == 2) Log("world: game clock not proven - clock and date readouts stay off");
  }
  int32_t t[7] = {};
  if (proof != 1 || !mem::Read(game::Rva(0xAB5CDC0), t, sizeof t)) return false;
  const int day = t[1], mon = t[2], year = t[3];
  if (year < 1900 || year > 2100 || mon < 0 || mon > 11 || day < 1 || day > 31 || t[4] < 0 || t[4] > 23 || t[5] < 0 ||
      t[5] > 59 || t[6] < 0 || t[6] > 59)
    return false;
  static const int kOff[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};   // Sakamoto's weekday rule
  const int y = year - (mon < 2 ? 1 : 0);
  out = {year, mon + 1, day, t[4], t[5], t[6], (y + y / 4 - y / 100 + y / 400 + kOff[mon] + day) % 7};
  return true;
}
// The clock native advances the in-game clock by the given amount.
void ClockSet(int h, int m, int s) { native::Call(N::CLOCK_ADD, h, m, s); }
void ClockSetTime(int h, int m) { native::Call(N::CLOCK_SET, ((h % 24) + 24) % 24, ((m % 60) + 60) % 60, 0, false); }
void SetWeather(uint32_t hash) { native::Call(N::WEATHER, hash, hash, 0.0f, true); }
void SetBreath(float pct) { native::Call(N::BREATH, (uint64_t)0, pct); }

namespace {
void Shield(Handle ped, uint64_t ms) {
  if (!g_godHint) SetInvincible(ped, true);
  g_shield = ped;
  g_shieldUntil = NowMs() + ms;
}
void Finish(Handle ped, bool ok) {
  Shield(ped, 2500);
  auto done = std::move(g_tp.done);
  g_tp = {};
  if (done) done(ok);
}
// One step of the running teleport. Holds the player above the target until the ground can
// be found (collision streams in around the player), then drops them onto it.
void TeleportStep() {
  Handle ped = PlayerPed();
  if (!ped.Valid()) { Finish(ped, false); return; }
  Handle veh = PlayerVehicle();
  Handle mover = veh.Valid() ? veh : ped;
  const Vec3 t = g_tp.target;
  const uint64_t now = NowMs(), age = now - g_tp.t0;
  native::Call(N::REQ_COLLISION, Vec3{t.x, t.y, t.z});

  if (!g_tp.ground) {
    // Exact spot: place, then keep it there ~0.8 s so the floor has time to stream in.
    if (!g_tp.settle) { Shield(ped, 4000); g_tp.settle = now; }
    SetCoords(mover, t);
    SetVelocity(mover, {});
    if (now - g_tp.settle > 800) Finish(ped, true);
    return;
  }

  if (!g_tp.settle) { Shield(ped, 10000); g_tp.settle = now; }
  const float hold = t.z > 1.f ? t.z + 2.f : 300.f;
  float gz = 0;
  bool found = false;
  if (age > 250) {
    static const float kFrom[] = {1000.f, 600.f, 300.f, 150.f};
    found = GroundZ({t.x, t.y, kFrom[g_tp.tries++ % 4]}, gz);
  }
  if (found) {
    SetCoords(mover, {t.x, t.y, gz + (veh.Valid() ? 1.5f : 1.0f)});
    SetVelocity(mover, {});
    Finish(ped, true);
    return;
  }
  SetCoords(mover, {t.x, t.y, hold});
  SetVelocity(mover, {});
  if (age > 6000) {
    if (t.z > 1.f) { SetCoords(mover, {t.x, t.y, t.z + 0.5f}); Finish(ped, true); }
    else { SetCoords(mover, g_tp.origin); Finish(ped, false); }
  }
}
}  // namespace

Snapshot Snap() {
  std::lock_guard lk(g_snapMx);
  return g_snap;
}

void Tick() {
  if (g_tp.active) TeleportStep();
  if (g_shield.Valid() && NowMs() > g_shieldUntil) {
    if (!g_godHint) SetInvincible(g_shield, false);
    g_shield = {};
  }
  Snapshot s;
  Handle ped = PlayerPed();
  Crumb("world tick: player ped read");
  s.valid = ped.Valid();
  s.ped = ped;
  if (s.valid) {
    Handle veh = PlayerVehicle();
    Crumb("world tick: vehicle read");
    s.inVehicle = veh.Valid();
    s.veh = veh;
    Handle mover = s.inVehicle ? veh : ped;
    s.speed = native::Call<float>(N::SPEED, mover);
    if (!(s.speed >= 0 && s.speed < 1000)) s.speed = 0;
    s.vel = native::Call<Vec3>(N::VEL_GET, mover, 0);
    s.pos = Coords(mover);
    Crumb("world tick: speed and velocity read");
  }
  std::lock_guard lk(g_snapMx);
  g_snap = s;
}
}  // namespace cpv::world

namespace cpv::game {
bool Ready() { return Base() != 0 && native::Count() > 0 && engine::ScriptHookLive(); }
}  // namespace cpv::game
