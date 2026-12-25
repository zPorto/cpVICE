# Vehicle tab (extra tools)

Game: GTA VI 1.0.2.1 `game_scarlett_master.exe`, image base 0x140000000. RVAs below are image-relative.
Code: `src/features/vehicle/vehicle_tools.cpp` (group `VehicleExtra`, 30) and `src/features/vehicle/vehicle_spawn.cpp`
(group `VehicleSpawn`, 31). Both add Sub pages to the existing `vehicle` tab and do not touch the
core rows (indestructible, seatbelt, boost, instant stop, hop).

Natives: argument layout read from each game handler (8-byte slots, Handle/Vec3 16 bytes inline);
argument values from known call sites. All run on the script thread.

## Repair & care (`veh.x.care`)

| id | mechanism | confidence |
|---|---|---|
| veh.repair | SET_VEHICLE_FIXED 0x562E51A9867EED7D (H); SET_VEHICLE_ENGINE_HEALTH 0x27AF2B2CB362AC7B (H, 1.0f); SET_VEHICLE_BODY_HEALTH 0x0D73985FAA33551B (H, 1.0f). Health is normalised 0..1 in this build (handler clamps). Dirt is put back, see "Repair keeps the dirt" | verified |
| veh.autorepair | same as veh.repair every 10 s while in a vehicle | verified |
| veh.flip | SET_ENTITY_ROTATION 0x0121BBE16337CEB2 (H, Vec3{0,0,yaw}, order 2, false), then zero velocity (world::SetVelocity) and SET_ENTITY_ANGULAR_VELOCITY 0x6C024422F1CAC1EA (H, Vec3 0). Yaw = atan2(-vx, vy) of the last horizontal travel direction (> 3 m/s). | verified (yaw convention inferred) |
| veh.boatnosink | SET_BOAT_SINKS_WHEN_WRECKED 0x5FEE15E29D592CE8 (H, false); worker looks up the boat component and no-ops on other vehicles; undone with true on exit | verified |
| veh.clean | WASH_VEHICLE 0x64F3F1110638A77E (H): worker 0x4AA4B50 empties every dirt layer, then SET_VEHICLE_DIRT_LEVEL 0xAB0EAE71BC5183FC (H, 0.0f) | verified |
| veh.keepclean | same every 5 s | verified |
| veh.unlock | SET_DOORS_LOCKED 0xF8A2AA2669087595 (H, 1 = unlocked) + hotwire flags 0xE0EF4FFB6A7C23C7 and 0xEF7185CF3B34C7C6 (H, false); current vehicle or world::LastVehicle() | verified |

### Repair keeps the dirt (v1.3.0, works in game)
SET_VEHICLE_FIXED only raises flags; the game repairs, and washes, a moment later. So the dirt is read before
the repair and whatever drops is set back every tick for 2.5 s (not with Keep vehicle clean; Wash cancels it).
- Vehicle component 0x16: four layers 0..1 at `+0xB0`, `+0xB4`, `+0xB8`, `+0xBC` (mud), with lock bytes `+0x40`,
  `+0x41`, `+0x3F`, `+0x42`. Setters 0x967370, 0x506FDA0, 0x506FE30, 0x506FEA0 `(component, float, lock, 0, 0)` also
  refresh the paint. `+0xA4` is rain wetness (left alone). Dirt level: draw data (0x4F56F90 of `[entity+0x28]`) `+0x678`.
- expect: a dirty, dented car is repaired and stays dirty (it may look clean for one frame).
- log: `vehicle: repaired, dirt kept (before / lowest / now: ...)`: "lowest" below "before" shows which layer the
  repair cleans. `vehicle: dirt data not readable, ...` = the car is washed as before.
- risk: new bodywork may lose dirt that is painted per part and not held in these values.

## Horn boost (`veh.hornboost`, Vehicle > Driving, `core_features.cpp`)
Controller only (v1.3.0): while the left stick is pressed (L3, the horn; Xbox and PlayStation pads through
`input::PadState`), adds 30 m/s per second along the travel direction. Menu closed, game focused.
- log: `vehicle: horn boost pushing at N m/s (logged once)`. Status: works in game.

## Doors, lights & sirens - removed
> Removed from the menu on 2026-12-20 at the user's request: the whole section (doors, windows, engine, lights, siren, indicators).

## Driving aids (`veh.x.drive`)

| id | mechanism | confidence |
|---|---|---|
| veh.speed | POWER_INCREASE 0xAD41E5E73182066B (H, clamp(mult,1,5) - 1); 0 = stock. Re-sent every 2 s; reset to 0 on exit | verified |
| veh.speedlimit | clamps horizontal velocity via world::Velocity/SetVelocity (core natives) | verified |
| veh.fuel | Unlimited fuel (`src/features/vehicle/vehicle_fuel.cpp`, group `VehicleFuel` 36, own "Fuel" separator). See below | experimental (fields byte-proven, in-game effect untested) |

### veh.nitro / veh.nitro.fit: Infinite nitro, Fit nitro kit (v1.2.0, experimental)
Source `src/features/vehicle/vehicle_nitro.cpp`, group `VehicleNitro` 37. **Status:** proofs checked
against the game file; not tested in game yet.
- **Fields** (vehicle component 0x12): infinite flag byte `+0xA0`, level `+0xA4`, capacity `+0xA8` (0 = no kit).
- **Natives**: `0xF8D9720AB9633C40` (H, int part) fits a part, `0x587B20F4` = nitro kit;
  `0xF8608BD96BB7A1E7` (H, float fraction) sets the level; `0xB45E11C68DBF9030` (H, bool) sets the flag;
  `0xCAC43A3DF62352DD` (H) -> bool, capacity > 0.
- **Infinite nitro**: every script tick, on the vehicle you sit in, sets the flag if the game had it off and
  refills when the level is below capacity. The flag is cleared when switched off, on leaving the vehicle
  and at unload (only if we set it). Without a tank nothing is written; a message points to the kit row.
- **Fit nitro kit**: calls the fit native, waits up to 2 s for a tank, then fills it. The kit is not removed.
- **expect:** on a car with the kit, the game's own nitro button works and never runs dry.
- **risk:** low for the toggle. The kit is a real modification: on an owned vehicle it may be saved. The kit
  model may look different or be missing on cars the game never meant to have one.
- **log lines:** `nitro: route ready|OFF (kit, level, infinite, tank)`,
  `nitro: vehicle <model> level x capacity y infinite n`, `nitro: refilled x -> y (logged once per vehicle)`,
  `nitro: kit fitted (level x, capacity y)`, `nitro: the kit did not take on this vehicle (model ...)`,
  `nitro: infinite flag cleared`.

### veh.fuel: Unlimited fuel (experimental, rewritten for v1.2.0)
**Status:** proofs checked against the game file; not tested in game yet. Up to v1.1.0 this row held
`+0xA4/+0xA8`, which is the nitro tank, so it never affected fuel.

- **Fields**: petrol tanks are an array in vehicle component 0x12: count `+0xC4`, pointer `+0xC8`, 0x14 bytes
  per tank: capacity `+0`, level `+4`, leak floor (fraction) `+8`, leak rate `+0xC`, may leak `+0x10`,
  "level went up" flag `+0x11`.
- **How the game uses them**: RVA `0x7663B0` creates the tank from the vehicle's `fPetrolTankVolume` (often
  with a random starting level); `0x49AC0` burns it every frame (`fPetrolConsumptionRate`, or the per-vehicle
  value at `+0x90` when that is >= 0); `0x191DA0` is the "out of petrol" test.
- **Route**: every script tick, each tank of the vehicle you sit in gets level = capacity. Written directly:
  the game's setter would raise the "level went up" flag, and native `0x6B5AE56CDDA2D72A` (H, float fraction)
  sets the leak floor, not the level.
- **Proofs**: `0x4E68600` (sum of levels / sum of capacities: record layout), `0x4A980` (level setter),
  `0x4AA1354` (tank count and pointer from component 0x12), `0x50572A0` (component lookup). If any fails, the
  row greys out.
- **expect:** the tank fills as soon as you sit in the vehicle and stays full, also with a leaking tank.
- **risk:** low, one float per tank with range checks. An engine that already died from an empty tank may need
  a restart. Missions that rely on running out of petrol are overridden while it is on. Vehicles without a
  petrol tank (bicycles, probably electric cars) are left alone.
- **log lines:**
  - `vehfuel: petrol route ready|OFF (record, level, component, tank list)`
  - `vehfuel: tank 1 of 1 held full (x -> y)` once per vehicle
  - `vehfuel: no petrol tank on this vehicle (count n)` / `vehfuel: vehicle 0x... has no fuel component`
  - `vehfuel: tank n level x capacity y not plausible - left alone`
  - `vehfuel: 64 failed reads in a row - unlimited fuel switched off for this session`
- `+0xB0/+0xB4` in the same component is a third meter that refills by itself while driving; not fuel.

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
- Fix tyres / bulletproof tyres: need wheel-manager memory writes, not proven.
- Fuel burn simulation, fuel tank leak (`veh.fuel.sim`, `veh.fuel.leak`, `veh.fuel.rate`): they make the tank drain or stall on purpose; left out. Unlimited fuel is ported (`veh.fuel`, above).
- Grip, downforce, drift, handling lab, mass, stance, wheel size: raw memory, unproven.
- Neon, RGB paint, tint, rainbow, liveries, mods, plates: memory routes, unproven.
- Vehicle extras, ELS, taxi light: natives not verified (could be added later).
- Trackers, auto-register, police convert, personal vehicle: unproven / Movement owns bring-car.
- Trains, tow, cargobob helpers: unproven.
- Vehicle weapons, mines, ramp/plow, kamikaze, ghost, eject nearby, traffic/race nerf, vehicle rain: chaotic.
- Smash windows, rip doors: destructive, low value.
- Vehicle fly, drive on water, autopilot/wander: unproven.
- Manual gears, burnout, audio swap, backfire: unproven.
- Mud/wet/wear, decal wash: unproven.
- spawn.veh.rebuild / studio / primary colour presets: memory routes.
