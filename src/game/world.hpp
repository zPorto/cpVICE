#pragma once
// cpVICE - shared high-level game helpers built on natives (implemented in world.cpp).
// EVERYTHING here must be called on the script thread (inside script::Run / script::Every),
// except Joaat() and the cached getters marked [any thread].
#include "game.hpp"

namespace cpv::world {

// ---- hashing -------------------------------------------------------------------------
uint32_t Joaat(std::string_view s);                 // RAGE one-at-a-time, lowercase. [any thread]

// ---- player ----------------------------------------------------------------------------
Handle PlayerPed();                 // local player's ped (invalid while loading)
Handle Player();                    // local player handle (player natives)
Handle PlayerVehicle();             // vehicle the player sits in; on foot the game may give the LAST vehicle
Handle SeatedVehicle();             // vehicle the player really sits in, invalid on foot (falls back to PlayerVehicle if unproven)
Handle LastVehicle();               // last vehicle the player used (may be invalid)
bool InVehicle();
bool IsDriver();                    // player is the driver of PlayerVehicle()

// ---- entities ---------------------------------------------------------------------------
bool Exists(Handle e);
Vec3 Coords(Handle e);
void SetCoords(Handle e, const Vec3& p);            // raw placement, no ground probing
float Heading(Handle e);
void SetHeading(Handle e, float deg);
Vec3 Velocity(Handle e);
void SetVelocity(Handle e, const Vec3& v);
Vec3 Forward(Handle e);                             // unit forward vector
float Health(Handle e);
float MaxHealth(Handle e);
void SetHealth(Handle e, float hp);
void SetInvincible(Handle e, bool on);
void SetVisible(Handle e, bool on);
void SetCollision(Handle e, bool on);
void Freeze(Handle e, bool on);
uint32_t Model(Handle e);
void Delete(Handle& e);                             // marks no longer needed + deletes
bool IsPed(Handle e);
bool IsVehicle(Handle e);
bool IsObject(Handle e);

// Engine object pointer behind a handle (for memory-level features). 0 if unknown.
uintptr_t Ptr(Handle e);
// Handle for an engine object pointer (inverse of Ptr). Invalid if it fails.
Handle FromPtr(uintptr_t obj);

// ---- teleport -----------------------------------------------------------------------------
// Teleports the player (and their vehicle if inside one) with ground probing / collision
// streaming. findGround=true searches the ground under (x,y). Runs over several ticks;
// done(ok) is called on the script thread when finished.
void Teleport(const Vec3& p, bool findGround = true, std::function<void(bool)> done = {});
bool Teleporting();                                 // a teleport is still settling
bool UndoTeleport();                                // back to where the last teleport started
void SetWaypoint(const Vec3& p);                    // map marker + GPS route to p
void ClearWaypoint();
// Player protection hint: while true, teleports leave the player invincible when they finish.
void SetGodHint(bool on);
bool Waypoint(Vec3& out);                           // map marker position, false if none
bool GroundZ(const Vec3& p, float& z);              // probe ground height at (x,y)

// ---- models & spawning ---------------------------------------------------------------------
bool ModelValid(uint32_t model);
bool ModelIsVehicle(uint32_t model);
// Requests a model and calls fn(true) on a later tick once loaded (fn(false) on timeout).
void WithModel(uint32_t model, std::function<void(bool)> fn, uint32_t timeoutMs = 8000);
void ReleaseModel(uint32_t model);
// Spawns (model must be loaded - use WithModel). Returns invalid handle on failure.
Handle CreateVehicle(uint32_t model, const Vec3& p, float heading);
Handle CreatePed(uint32_t model, const Vec3& p, float heading);
Handle CreateObject(uint32_t model, const Vec3& p);
void PutPedInVehicle(Handle ped, Handle veh, int seat = -1);   // -1 = driver

// ---- camera ------------------------------------------------------------------------------
Vec3 CamCoords();
Vec3 CamRotation();                                 // degrees (pitch, roll, yaw)
Vec3 CamForward();                                  // unit vector from rotation
// Raycast from a to b. Returns true on hit (hit position + entity if any).
bool Raycast(const Vec3& a, const Vec3& b, Vec3& hit, Handle* entity = nullptr, Handle ignore = {});

// ---- law / time / weather (shared by several tabs) ----------------------------------------
int WantedLevel();
void SetWantedLevel(int stars);                     // 0 clears
// In-game calendar and time of day [any thread]: plain memory read of the game clock
// (image+0xAB5CDC0, proven by the game's own read at RVA 0x5DCD46). False until proven/valid.
struct Clock { int year, month, day, hour, minute, second, weekday; };   // month 1-12, weekday 0 = Sunday
bool ClockRead(Clock& out);
void ClockSet(int h, int m, int s);                 // ADVANCES the clock by h:m:s
void ClockSetTime(int h, int m);                    // sets the time of day
void SetWeather(uint32_t hash);                     // weather type hash (Joaat of e.g. "am_rain")
void SetBreath(float pct);                          // local player air under water (0-100)

// ---- cached state [any thread] -------------------------------------------------------------
// Updated every script tick by the core so the render thread can read them safely.
struct Snapshot {
  bool valid = false;
  Vec3 pos; float heading = 0;
  bool inVehicle = false;
  float speed = 0;          // m/s of ped or vehicle
  int wanted = 0;
  Vec3 camPos, camRot;
  Handle ped, veh;          // this tick's player ped / vehicle (re-read every tick)
  Vec3 vel;                 // velocity of the ped (or vehicle when inside one)
};
Snapshot Snap();

// Called by the core every script tick (updates Snapshot, runs pending teleports/models).
void Tick();
}  // namespace cpv::world
