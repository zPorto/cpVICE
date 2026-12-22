# Vehicle tab (extra tools)

Game: GTA VI 1.0.2.1 `game_scarlett_master.exe`, image base 0x140000000. RVAs below are image-relative.
Code: `src/features/vehicle/vehicle_tools.cpp` (group `VehicleExtra`, 30) and `src/features/vehicle/vehicle_spawn.cpp`
(group `VehicleSpawn`, 31). Both add Sub pages to the existing `vehicle` tab and do not touch the
core rows (indestructible, seatbelt, boost, instant stop, hop).

Natives: argument layout read from each game handler (8-byte slots, Handle/Vec3 16 bytes inline);
argument values taken from the reference trainer's own call sites (decoded with its native builder
BEGIN 0x180238900 / push 0x180238720 (Handle), 0x180238750 (int), 0x1802386E0 (bool),
0x180238700 (float) / INVOKE 0x1802383D0). All run on the script thread.

## Repair & care (`veh.x.care`)

| id | mechanism | confidence |
|---|---|---|
| veh.repair | SET_VEHICLE_FIXED 0x562E51A9867EED7D (H); SET_VEHICLE_ENGINE_HEALTH 0x27AF2B2CB362AC7B (H, 1.0f); SET_VEHICLE_BODY_HEALTH 0x0D73985FAA33551B (H, 1.0f). Health is normalised 0..1 in this build (handler clamps). | verified |
| veh.autorepair | same as veh.repair every 10 s while in a vehicle | verified |
| veh.flip | SET_ENTITY_ROTATION 0x0121BBE16337CEB2 (H, Vec3{0,0,yaw}, order 2, false), then zero velocity (world::SetVelocity) and SET_ENTITY_ANGULAR_VELOCITY 0x6C024422F1CAC1EA (H, Vec3 0). Yaw = atan2(-vx, vy) of the last horizontal travel direction (> 3 m/s). | verified (yaw convention inferred) |
| veh.boatnosink | SET_BOAT_SINKS_WHEN_WRECKED 0x5FEE15E29D592CE8 (H, false); worker looks up the boat component and no-ops on other vehicles; undone with true on exit | verified |
| veh.clean | SET_VEHICLE_DIRT_LEVEL 0xAB0EAE71BC5183FC (H, 0.0f); worker range-checks [0,1] | verified |
| veh.keepclean | same every 5 s | verified |
| veh.unlock | SET_DOORS_LOCKED 0xF8A2AA2669087595 (H, 1 = unlocked) + hotwire flags 0xE0EF4FFB6A7C23C7 and 0xEF7185CF3B34C7C6 (H, false); current vehicle or world::LastVehicle() | verified (value 1 from reference) |

## Doors, lights & sirens - removed
> Removed from the menu on 2026-12-20 at the user's request: the whole section (doors, windows, engine, lights, siren, indicators).

## Driving aids (`veh.x.drive`)

| id | mechanism | confidence |
|---|---|---|
| veh.speed | POWER_INCREASE 0xAD41E5E73182066B (H, clamp(mult,1,5) - 1); 0 = stock. Re-sent every 2 s like the reference; reset to 0 on exit | verified |
| veh.speedlimit | clamps horizontal velocity via world::Velocity/SetVelocity (core natives) | verified |
| veh.hornboost | E held (menu closed, game window focused) adds 0.6 m/s per tick along travel direction | verified (core natives) |
| veh.fuel | Unlimited fuel (`src/features/vehicle/vehicle_fuel.cpp`, group `VehicleFuel` 36, own "Fuel" separator). See below | experimental (fields byte-proven, in-game effect untested) |

### veh.fuel: Unlimited fuel (experimental)

- **Reference route** (`GTA6.dll` 0x1804ac768..0x1804ac8ee, flag 0x181885a5c): every 500 ms takes
  component 0x12 of the player's vehicle, reads float level `+0xA4` and capacity `+0xA8`, and if
  `0.5 < capacity < 100000`, `0 <= level <= capacity*1.01` and `level < capacity-0.01`, writes
  `level = capacity`. It has no hook on the consumption code.
- **Game proofs** (checked against `game_scarlett_master.exe` 1.0.2.1, no TLS bytes involved):
  - `0x50572A0` component lookup for kind-2 (vehicle) entities, index `0x12`.
  - `0x49A7360` the game's fuel getter: `[c12+0xA4] / [c12+0xA8]` (fraction).
  - `0x4AA0F43` tail of `0x4AA0F10`, the engine side of native `0xF8608BD96BB7A1E7` (Handle, float
    fraction): `[c12+0xA4] = fraction * [c12+0xA8]`. The reference's fuel-sim/leak module uses this
    native, which confirms what the fields mean.
  If any of the three proofs fails, the row greys out (`common.unavailable`) and nothing is read.
- **Our route**: vehicle = seat component 0x47 of the local player (same as `vehicle_mods.cpp`),
  then the reference's checks and write, but every script frame instead of every 500 ms, so the
  level never visibly drops. All reads/writes are SEH-safe; 64 failed reads in a row switch the
  feature off for the session. Nothing is restored on toggle-off (the tank just drains again).
- **expect:** with the toggle on, the fuel gauge of any car/bike/boat/aircraft you drive stays full;
  a vehicle that was nearly empty is refilled within a frame of you sitting in it; no sputter or
  empty-tank stall. Vehicles with no tank (bicycles, some special vehicles) are ignored.
- **risk:** low. Two plain floats are written inside the game's own component, with the reference's
  range checks. If a vehicle has already stalled from an empty tank, the engine may need a restart
  (get out and back in, or press accelerate) before it runs again. If the game also caches fuel
  elsewhere (e.g. a HUD value), the gauge could lag a moment. Missions that script the fuel level
  will be overridden while the toggle is on.
- **log lines** (`%LOCALAPPDATA%\cpVICE\log.txt`):
  - `vehfuel: route ready (getter ok, setter ok, component ok)` or `vehfuel: route OFF (... MISMATCH ...)`
  - `vehfuel: holding tank full (<level> -> <capacity>)` once per vehicle when it first tops up
  - `vehfuel: no fuel tank on this vehicle (capacity <x>)` / `vehfuel: vehicle 0x... has no fuel component`
  - `vehfuel: level <x> outside tank <y> - left alone`
  - `vehfuel: 64 failed reads in a row - unlimited fuel switched off for this session`

## Spawner (`veh.x.spawn`, restored 2026-12-20)
Vehicle tab > Spawn vehicle. "All vehicles" (A to Z, type to search) and then one list per type
(`veh.spawn.cat.*`, GTA Base's 20 classes in its order: Super, Sports, Motorcycles, Planes,
Helicopters, Boats, Muscle, Off-Road, Cycles, Commercial, Coupes, Emergency, Industrial, Military,
Sedans, Service, SUVs, Utility, Vans, Pickups, then Other), each with its vehicle count; empty lists
are hidden. Sprayer and Spreader are marked "(attachment, not drivable)". Options: spawn inside,
spawn unlocked; delete the last spawned vehicle / all spawned vehicles (never the one you sit in).

**Delete and "the one you sit in" (fixed 2026-12-21).** The current-vehicle native
(0x4696A1E656B0C1F5, handler 0x4AB1610) returns the vehicle you sit in, but on foot it falls back
to your LAST vehicle: it reads player component 0x47 (lookup 0x4DD7540) and uses +0x898 only when
bit 5 of +0x10 is set, otherwise +0x8A8. Delete compared spawned cars with that, so a spawned car
you had driven and left was always skipped. `world::SeatedVehicle()` re-reads the same flag and
pointer (proven from the handler's bytes, `world.curveh`) and Delete uses it; the teleport "into
last vehicle" check uses it too. `world::PlayerVehicle()` keeps the native's behaviour, so tools
that act on the car you just left still do. Each delete logs `veh.spawn: delete id ... - deleted /
already gone / delete call failed`; when the only candidate is the car you sit in, the toast says
to get out first.

**Pictures.** Each entry shows the vehicle's photo in the preview card when one exists: 270 of the 296
models, embedded in the DLL as 256×144 JPEG (`assets/images/vehicles/<model>.jpg`, from GTA Base;
`dzy200` and `pulsebike` from links the user gave).
`assets/images/SOURCES.md` lists the source of each photo, how it was matched to the model name
(a few are a close relative, e.g. a "standout" version) and the 26 models with no picture.

**How it works.** GTA VI has no script-visible create-vehicle route that could be proven, so the
page drives the game's own vehicle spawner (0x3011D30, called with a 64-bit model key; the key is
the game's MurmurHash3 of the lower-case name). The model is streamed first (request / loaded /
release functions, all byte-proven); the spawner's "last spawned vehicle" global (0x6A93230) is
blanked before the call so nothing you already own is deleted, and put back afterwards.

**Save safety.** The spawner's first call (+0x36) is 0x30119A0, the game's once-per-session
"cheat used" report: it compares the session id (0xA94378C) with the last reported id (0x7F028D8)
and, if they differ, reports (0x33324D0) and stores the id. `CallGuarded` sets the reported id to
the current one for the duration of the spawner call and restores the old value right after, so
the report is skipped and no game state is left changed. Both globals and the report call are
proven from 0x30119A0's own bytes; if any check fails the whole page is greyed out. In the user's
test of 2026-12-20 the spawner did not grey out manual saves (the locks came from Quick save and
"Keep saving allowed", both removed).

**Categories** come from a table in `vehicle_spawn.cpp` (`kCategories`), not from game data: each
model's GTA Base "Vehicle Class", the user's corrections of 2026-12-21 on top (e.g. Blade 500, Rhode
and Flatdeck are boats; Riata, Rancher, Rebel, Sandking are pickups; Crawler, Hellion, Kamacho,
Riata Classic are SUVs), and the Fandom vehicle list for models GTA Base lacks. Only the DZY drones
(`dzy`, `dzy200`, `dzy80`) and `voyager` are in "Other". A misfiled vehicle only appears in the
wrong list.

- **expect:** pick a vehicle and it appears in front of you within a second or two (the model has
  to stream in first); with "Spawn inside" you are put at the wheel; "Spawn unlocked" removes the
  lock and the hotwire.
- **risk:** if the game ever runs its cheat report anyway, saving could be greyed out for that
  session (reload the last save). A model that fails to stream within 8 s gives "Could not spawn".
  Missions may delete or refuse vehicles they did not create.
- **log lines:** `veh.spawn: cheat-report guard not proven; spawner disabled`, proof failures from
  `ent::Fn` (`spawn.*`).

## Not ported

- Lock doors: only value 1 (unlocked) is proven for SET_DOORS_LOCKED.
- Auto-flip: no proven orientation/up-vector read.
- Fix tyres / bulletproof tyres: reference writes wheel-manager memory, not proven.
- Fuel burn simulation, fuel tank leak (`veh.fuel.sim`, `veh.fuel.leak`, `veh.fuel.rate`): they make the tank drain or stall on purpose; left out. Unlimited fuel is ported (`veh.fuel`, above).
- Grip, downforce, drift, handling lab, mass, stance, wheel size: raw memory, unproven.
- Neon, RGB paint, tint, rainbow, liveries, mods, plates: memory routes, unproven.
- Vehicle extras, ELS, taxi light: natives not verified (could be added later).
- Trackers, auto-register, police convert, personal vehicle: unproven / Movement owns bring-car.
- Trains, tow, cargobob helpers: unproven.
- Vehicle weapons, mines, ramp/plow, kamikaze, ghost, eject nearby, traffic/race nerf, vehicle rain: chaotic.
- Smash windows, rip doors: destructive, low value.
- Vehicle fly, drive on water, autopilot/wander: unproven.
- Nitrous, manual gears, burnout, audio swap, backfire: unproven.
- Mud/wet/wear, decal wash: unproven.
- spawn.veh.rebuild / studio / primary colour presets: memory routes.
