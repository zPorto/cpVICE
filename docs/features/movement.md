# Movement tab and extra teleports (`src/features/player/movement.cpp`)

Group `CPV_GROUP(Movement, 25)`. Items are on the `move` tab, plus a "More ways to travel" section
at the end of the `teleport` tab. Game: 1.0.2.1 (`game_scarlett_master.exe`, base 0x140000000).

## Shared helpers (in the file's anonymous namespace; other groups may copy them)

### Camera: `CamRead(Cam&)` — position + unit forward. verified
- The game's helper at **RVA 0x7F0FF0** builds the camera forward plane:
  `idx = (int)[rip→0x14A210D14]; vp = 0x14A94BBB0 + idx*0x730; n = -vp[+0xE0]; d = -(n·vp[+0xF0])`.
  So the viewport's camera matrix sits at +0xC0 (right, up, **back** at +0xE0, **position** at +0xF0);
  forward = −back. Other game code agrees (e.g. 0x142671E41, 0x144EC96EF read +0xF0 as the camera
  position and xor +0xE0 with the sign mask 0x145FC6F10 = 0x80000000).
- Proof: the whole helper (0x54 bytes, rip displacements wildcarded) is matched with `mem::Match`;
  the index and array addresses are taken from its own operands (`mem::RelTarget(fn,3,7)`,
  `mem::RelTarget(fn+0x1E,3,7)`). The reference reads the same block (fn 0x1801637C0: image+0xA94BBB0 +
  [image+0xA210D14]*0x730, position at +0xF0 of the block).
- Read checks: idx ∈ {0,1}, finite values, |back| ∈ [0.9,1.1], plausible position.
- `world::CamRotation` is still a stub in the core; pitch = asin(fwd.z), yaw = atan2(−fwd.x, fwd.y)
  if the core wants to adopt this.

### Raycast: `RayStart()` / `PollRays()` — asynchronous shape test. verified
| Hash | Layout (from the handler) |
|---|---|
| 0xC22B06F181160A27 start, handler RVA 0x44631E0 | (Vec3 from @0, Vec3 to @0x10, int flags @0x20, Handle ignore @0x28, int options @0x38) → int probe (`cdqe`) |
| 0xAEF704E212175383 result, handler RVA 0x445F390 → 0x1ABA1A0 | (int probe, int* hit, Vec3* end, Vec3* normal, Handle* entity, bool) → u32 status: 0 gone, 1 pending, 2 ready (from 0x1ABA2A0) |
- `end`/`normal` are written with `vmovaps` → 16-byte aligned outputs.
- Flags as in the reference crosshair (fn 0x1802288A1): 0x13 on foot, 0x11 in a vehicle, 1 (map only) for
  ground/seabed rays; options 7; ignore = player ped. Polled once per tick, dropped after 90 ticks.
- Proofs: handler prologues via `native::Proven`.

## Features

| id | mechanism | confidence |
|---|---|---|
| mv.noclip / mv.noclip.speed | Freeze (0x294E68AB82610485, `world::Freeze`) + collision off 0xB7EC78A51FA7F137 `(Handle, bool collide, bool keepPhysics)` (handler RVA 0x3C13540; reference uses (0,0) on, (1,1) off), then `world::SetCoords` each tick along camera forward/right/up. Keys W A S D / Space / Ctrl / Shift; pad D-pad, RB, LB, R3. Moves the vehicle when inside one. Restored on off, ped/vehicle change and unload. Turns itself off if the camera is unreadable. NoSave. | verified (natives), behaviour inferred |
| mv.jump | Jump key edge (Space / pad A) while ≤1.6 m above ground (`world::GroundZ`) arms; within 600 ms, once vz > 0.8 m/s the vertical speed is raised to √(2·9.81·h), h = 1–10 m (reference formula, fn 0x18022CE8F: 19.62·mult, clamp 1..10). Fall speed then limited to −6 m/s until landed (reference constant 0x180803278). Velocity natives from world:: | verified natives, inferred detection (reference reads a movement-state flag instead of the key) |
| mv.airjump | Jump key edge while >1.6 m above ground and not in water: vz = max(vz,0)+6.5, +1.5 m/s along the camera's flat forward; 5 hops per landing | inferred |
| mv.surface | Water height 0xD77EC09603574DC0 `(Vec3, float* out) → bool` (handler RVA 0x4A879A0 → 0x4AA9E00 probes from the point down to −1e6). Probe from z+5, z+60, then ≥100 m; teleport (exact) to surface+0.2 | verified |
| mv.deepdive | In water = 0x53BB98DC221A3EDA `(Handle) → bool` (handler RVA 0x3C0E0A0) or water height above; seabed by a map-only ray down 300 m; new z = max(z−15, seabed+1.5) (reference fn 0x1802F3DF0) | verified |
| mv.tp.crosshair | Camera ray from cam + fwd·clamp((me−cam)·fwd, 0, 12) to 1500 m (reference constants 12, 1500, −1.5 m "behind camera" refusal). Floor hit (normal z > 0.7) → land there; wall → step back 1 m (3 m in a vehicle) and cast a map ray down 80 m for the floor; fall back to `world::Teleport` ground search | verified |
| mv.tp.mycar | `world::LastVehicle()` coords; teleport 3 m (6 m in a vehicle) beside it, on the side you come from | verified (core natives) |
| mv.tp.bringcar | On foot: `world::SetCoords` of the last vehicle 5 m ahead along the camera's flat forward, on ground probed by `world::GroundZ`; velocity zeroed. Heading is not changed (no heading setter mapped) | verified (core natives) |
| mv.autotp.wp | Every 300 ms read `world::Waypoint`; the marker present when enabled is ignored, each new/moved one (>2 m) triggers `world::Teleport(wp, true)` | verified (core natives) |
| mv.tp.copy / mv.tp.coords | The menu has no text entry, so coordinates go through the clipboard: copy "x, y, z" of your position; teleport to "x, y[, z]" read from the clipboard (2 values → ground search). Range-checked | n/a (no engine access beyond world::Teleport) |

## Not ported
- mv.speed, mv.swim, mv.parachute, mv.turbotraversal(.rate): the reference detours internal
  locomotion / swim-clamp / canopy functions and patches tunables; cannot be verified statically to
  high confidence and a wrong detour crashes.
- mv.tp.objective, mv.tp.nearest: need the map-marker pool layout (reference "drain" hooks); not proven.
- mv.tp.altup, mv.skydive, mv.tp.space: need a parachute grant (inventory item store) — without one the
  fall is lethal; the skydive native 0x1AC94F5F9FE8C930 is identified but the grant is out of scope.
- mv.paraautosave, mv.pararedeploy, mv.paraaero: parachute-state natives (0x833686498630267D,
  0xF0E3EDFF82317425, 0x68117E542D0E3AC3, 0xF4B8DDDEE91BD17F) have no confirmed semantics.
- mv.landroll, mv.aircontrol, mv.vault360, mv.safedive, mv.oceanfloor: tunable patches / detours.
- mv.actionstance, mv.streamtp: stance native semantics unknown; streamtp duplicates tp.waypoint.
- Bring my car "upright, facing you": no heading/rotation setter mapped yet.
