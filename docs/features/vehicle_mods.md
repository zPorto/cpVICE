# Vehicle mods (src/features/vehicle/vehicle_mods.cpp)

Group `VehicleMods` (order 34), three pages under the Vehicle tab:
`veh.x.handling` (Handling lab), `veh.x.wheels` (Wheels & stance), `veh.x.look` (Lights, neon & finish).

Reference-route sources: handling lab module at ref 0x180176680 (writer 0x18017aeb0, record lookup
0x180171aa0 / 0x180025ee0), stance/garage wheel module (apply 0x1804dba30, wheel list 0x1804cf990),
bulletproof tyres 0x1804a0120, neon 0x1804f988f (matrix reader 0x1804f3b60).
Game RVAs are for 1.0.2.1 (image base 0x140000000).

## Common rules

* Proving happens once, on the first script tick after `game::Ready()`. Each native handler is
  byte-matched with `native::Proven(hash, pattern)`; each game function with `ent::Fn(name, rva, proof)`.
  A failed proof turns the route OFF and its items show `common.unavailable`.
* Log at prove time: `vehmods: <route> route ready|OFF` (one per native), plus
  `vehmods: handling route ready (memory, per-vehicle lookup)` and
  `vehmods: wheel size …, width …, spacer …, camber …, ride height …`.
* All reads/writes go through `mem::Read/Write` (SEH-guarded). Game functions that take floats are
  called through local `__try/__except` wrappers (`CallF`, `CallFF`, `CallFB`).
* Everything is undone by `Release()` when the item goes off, when the player changes or leaves the
  vehicle, and at unload (`features::OnShutdown` + `script::RunSync`). Memory restores only write back
  if the current value is still ours, and wheel/strut/tyre restores only run if the vehicle entity id
  (entity+0x9C) is unchanged.
* Memory-writing items are `NoSave()` (they never auto-start on the next launch); native items save.

## Engine layout used

* **Player vehicle entity**: `seat = Component(localPlayer, 0x47)`; in vehicle if `u32[seat+0x10] & 0x20`;
  `veh = ptr[seat+0x898]`; valid if `(Id(veh) & 0x3E0000) == 0x40000` (entity kind 2).
* **Handling records**: `hc = Component(veh, 0x17)`, require `(ptr[hc+8] & ~0xF) == veh`;
  `count = u32[hc+0x20]` (1..256), `table = ptr[hc+0x28]`, `groups = u32[hc+0x30]` (1..64),
  `garr = ptr[hc+0x38]`. Group = 0x90 bytes: 16 signed slot bytes at +0 (>= 0 = used), then
  `{u32 key, u32 index}` pairs at +0x10 + i*8. `record = ptr[table + index*8]`. Keys:
  0xEDF48412 (car handling), 0xB4E0F8B0 (body/physics), 0x7475B8EA (damage).
  **Records are shared by every vehicle of the same model.** The reference refuses to write a shared
  record; we write it anyway (user policy) and restore it on exit, so while an item is on,
  NPC cars of the same model drive the same way.
* **Writer rule** (from the reference writer): the stock value must lie in a sanity window; our value
  is `clamp(stock * scale, writeMin, writeMax)`; if the game rewrites the field (|cur − ours| > 0.001)
  we stop touching it and log `changed by the game … stopped`.
* **Wheels**: `wc = Component(veh, 0x32)`, require `(ptr[wc+8] & ~0xF) == veh`;
  `count = i32[wc+0x94]` (≤16), `arr = ptr[wc+0x98]`, `wheel = ptr[arr + i*8]` (0x12C0 bytes).
  Stock radius +0x1098/+0x109C, current radius +0x1290, stock width +0x1090/+0x1094, current width
  +0x1298/+0x129C, spacer +0x12B4, camber +0x12A8 (radians), owner +0x1160, flags +0x1198.
* **Struts**: same component, `count = i32[wc+0x64]` (2..16), `arr = ptr[wc+0x68]`; height parameter
  at strut+0x48 (+0x30, +0x3C derived).

## Handling lab (veh.x.handling)

### veh.hdl.topspeed
Native 0x8B353295CA526C73 `(Handle, float percent)`, handler 0x4A8BE20 (shape H,float). −50..+100 %,
re-sent every 2 s, restored with 0. Log: `vehmods: veh.hdl.topspeed A% -> B%`.
status: proven (layout from handler; value range from the reference).
expect: higher/lower top speed on the current car.
risk: none known; no effect if the game ignores it for some classes.

### veh.hdl.airdrag
Native 0x17B625E9A259AFF0 `(u8 0, float mult)`, handler 0x44FEC10 (first arg a byte, float at +8).
1..15, restored to 1.0. Not tied to a vehicle handle (applies to the player's driving), restored on
exit/off/unload. Log: `vehmods: veh.hdl.airdrag A -> B`.
status: proven layout; the meaning of the first byte (0 as the reference sends) is inferred.
expect: more drag = slower top speed, faster coasting deceleration.
risk: no effect if the byte selects something else.

### veh.hdl.mass
Record 0xB4E0F8B0 +0x8, scale 0.2..5, stock window [50, 200000], write [100, 250000].
status: experimental (memory route reproduced from the reference; not observed in game).
expect: heavier car shoves traffic, accelerates slower; lighter car bounces around.
risk: shared per model (NPC copies change too while on); physics oddities at extremes; no crash expected (guarded writes).

### veh.drivetrain
Record 0xEDF48412 +0x64, absolute: RWD 0.0, AWD 0.5, FWD 1.0 ("Stock" = off/restore). Stock window [−0.01, 1.01].
status: experimental. expect: drive bias changes (burnouts on RWD, understeer on FWD). risk: shared per model.

### veh.downforce
Own approximation (the reference pushes along the vehicle up-axis): while on, speed > 5 m/s and
native 0xD69AB11FF2A2EE6A `(Handle) -> bool` (handler 0x4A8A420, name "all wheels on ground" inferred)
returns true, the vertical velocity is reduced by `0.003 * speed * mult` per tick.
status: experimental. expect: car sticks to the road at speed, less airtime over crests.
risk: might feel like gravity is stronger; if the gating native means something else the push may never apply (no effect) or apply in the air.

### veh.drift
Native 0x119635536CC86D8E `(Handle, bool)`, handler 0x4A94350, re-sent every 3 s, restored with false.
status: proven layout. expect: low grip, easy slides. risk: none known.

### veh.hdl.slide
Record 0xEDF48412 +0x108, scale 0..5, window [0.01, 20], write [0, 12]. status: experimental.
expect: more/less sideways grip. risk: shared per model; 0 = ice.

### veh.hdl.handbrake
Record 0xEDF48412 +0xCC, scale 0.2..5, window [0.01, 50], write [0.05, 40]. status: experimental.
expect: stronger/weaker handbrake. risk: shared per model.

### veh.hdl.steer
Record 0xEDF48412 +0x8, scale 0.5..2.5, window [0.1, 1.5], write [0.15, 1.35]. status: experimental.
expect: tighter/wider steering lock. risk: shared per model.

### veh.hdl.clearance
Native 0x12BF570B582320B2 `(Handle, bool)`, handler 0x4A8E8C0, restored with false.
status: proven layout; meaning inferred from the reference label. expect: car sits/scrapes lower. risk: no effect.

### veh.deform
Record 0x7475B8EA fields +0x8, +0x10, +0x18, scale 0..10, stock window (0, 100], write [0, 1000].
status: experimental. expect: 0 = no dents; >1 = crumples more. risk: shared per model.

### veh.hdl.reset
Turns every item on the page off; the tick restores the stock values. status: proven (UI only).

## Wheels & stance (veh.x.wheels)

Each setter is proven at its RVA; re-applied only if |current − wanted| > 0.001 (4× a second).

### whl.size
Game 0x5EF6F0 `(wheel, radius = stock1098*s, stock109C*s)`, proof starts `C5 F8 57 C0 C5 F8 2E C8 …`.
Scale 0.5..2.5. Restore: setter with the saved stock pair. Log: `vehmods: whl.size radius A -> B`.
status: experimental (setter and args from the reference; result not seen).
expect: bigger/smaller wheels; the car rides higher on large wheels.
risk: wheels clipping into the body; extreme sizes may make physics jittery.

### whl.width
Game 0x5EF6C0 `(wheel, width = stock1090*s, bool true)`. Restore: setter with stock then the saved
+0x129C written back. Log: `vehmods: whl.width A -> B`. status: experimental. expect: fatter/thinner tyres. risk: visual clipping.

### whl.spacer
Game 0x5F1480 `(wheel, metres)`; −0.25..+0.5; restore with the saved +0x12B4. Log `vehmods: whl.spacer A -> B`.
status: experimental. expect: wheels poke out (or tuck in). risk: clipping; sign could be inverted per side.

### whl.camber
Game 0x5F1AB0 `(wheel, radians)`; −35..+20 degrees; restore with the saved +0x12A8. Log `vehmods: whl.camber A -> B rad`.
status: experimental. expect: tilted wheels, negative = stance look. risk: grip loss at big angles.

### veh.hdl.rideheight (covers the reference's veh.stance too)
Game 0x24F1DD0 (`vmovss [rcx+0x48], xmm1; jmp 0x5211AC0`), both pieces byte-proven. Called per strut
with `stock+offset` (−0.25..+0.5 m). Restore: setter with the stock value, then +0x30/+0x3C written back.
Log: `vehmods: veh.hdl.rideheight strut A -> B`.
status: experimental — units and sign inferred (positive may lower instead of raise).
expect: car sits higher/lower. risk: suspension bottoming out or bouncing; no effect if the recompute does not stick.

### whl.reset
Turns every wheel/stance item off; originals are restored by the tick. status: proven (UI only).

### veh.tyres.bp
Shown in Vehicle > Driving aids (moved from Wheels & stance on 2026-12-20), like `veh.tyres.fix`.
Memory route: `u32[wc+0x10] |= 0x20` (tyres-don't-burst flag) and, for wheels whose owner (+0x1160) is
the vehicle, `u32[wheel+0x1198] |= 1<<17`. Originals snapshotted; only the bits we set are cleared on
restore. Log: `vehmods: veh.tyres.bp flags 0xA -> 0xB, N wheels` / `vehmods: veh.tyres.bp restored`.
status: experimental. expect: tyres survive gunfire/spikes. risk: no effect if the flag meaning differs.

### veh.tyres.fix
Native 0x6C3A3CC588007F74 `(Handle) -> bool`, handler 0x4A81840. status: proven layout.
expect: burst tyres are refitted. risk: none known.

## Lights, neon & finish (veh.x.look)

### veh.neon.on / veh.neon.col / veh.neon.rainbow
Native 0xF206D80B2D261FB3 DRAW_LIGHT_WITH_RANGE `(Vec3 pos, int r, g, b, float range, float intensity)`,
handler 0x3C07A90 (Vec3 @0, r @0x10, g @0x18, b @0x20, range @0x28, intensity @0x30). Every tick three
lights at `pos − up*0.36 + fwd*{0, +1.15, −1.15}`, range 5.2, intensity 3.4 (reference values).
Axes from the entity matrix: forward = floats at entity+0x50, up = entity+0x60 (normalised; falls back
to `world::Forward` and world up if implausible). Rainbow cycles hue (4 s period). Nothing to restore.
status: proven layout; matrix rows inferred from the reference reader. expect: coloured glow on the
ground under the car. risk: glow slightly off-centre if a row is wrong; none crash-wise.

### veh.lights.rgb.on / .col / .rainbow
Native 0x9DD690B6913D5986 `(Handle, int r, g, b)`, handler 0x3C15510; restore 255,255,255.
status: proven layout. expect: coloured headlight beams. risk: no effect on some light types.

### veh.lights.int
Native 0x53A80D1BF83F0785 `(Handle, float)`, handler 0x3C155C0; 0..10, restore 1.0.
status: proven layout. expect: brighter/dimmer headlights. risk: none known.

### veh.tint.on / .col / .rainbow
Native 0xF572D40E6E37C972 `(Handle, int r, g, b)`, handler 0x4A90010; restore 255,255,255.
status: proven layout; "tint" meaning from the reference. expect: the whole car shaded in the colour. risk: no effect.

### veh.wet / veh.mud / veh.wear
Natives 0x9042E078A5544F60 / 0x9B34CD75B2EA1B68 / 0x5575CDEB38C8B5A0, each `(Handle, float 0..1)`,
handlers 0x4A94E90 / 0x4A906D0 / 0x4A90070. Percent × 0.01, re-sent when changed by > 0.5; off writes 0.
status: proven layouts; **which native is wet vs mud vs wear is inferred** (they may be swapped).
expect: wet sheen / mud / worn paint. risk: labels swapped; none crash-wise.

### veh.extra.idx / veh.extra.toggle
Native 0xADABD80B915ED8C2 `(Handle, int idx @0x10, bool @0x18)`, handler 0x4A7E1C0. Index 0..14; the
first toggle sends `true` (= part removed, as in the reference), the second `false`. Toggled bits are
sent `false` again on exit/unload. Log: `vehmods: veh.extra N -> off|on`.
status: proven layout; bool meaning inferred. expect: roof racks, bars, spoilers etc. appear/disappear
on cars that have them. risk: no effect on cars without that extra; inverted meaning possible.

## Mod shop, paint, livery, plates (src/features/vehicle/vehicle_tuning.cpp)

Group `VehicleTuning` (order 35), three pages under the Vehicle tab: `veh.x.tune` (Mod shop),
`veh.x.paint` (Paint & livery), `veh.x.plate` (Number plate). Clean-room port of the reference's
mod-shop reader (ref 0x1804c4187 state machine, kit read 0x1804b4370, kit lookup 0x1804b4ed0,
registry load 0x1804c0040, fitter 0x1804b2be0, text lookup 0x18047ab70/0x18047b080).

### Route (proved once when the game is ready)
* Natives (handler shapes byte-proven): FIT 0xF8D9720AB9633C40 `(Handle veh, u32 part)` handler 0x4A7E390,
  REMOVE 0xBAF45734DD937C4E `(Handle, u32)` handler 0x4A8CF40, ACCEPTS 0x2A3EF9B7C56C783A `(Handle, u32) -> bool`
  handler 0x4A89070.
* Game fitting worker RVA 0x3D1E200 (unique pattern): reads the mod component's fitted list
  `[comp+0x304]` u32 count / `[comp+0x308]` item pointers (item+0x20 = part hash) and the part registry;
  rip targets at +0x43 -> image+0xAB83EB8 (part registry header) and +0x79 -> image+0xAB83EC0 (shared data base)
  are checked.
* Game kit lookup site RVA 0x38B2C7 (unique pattern): `[comp+0x2E0]` kit hash searched in the kit registry;
  rip targets at +0x12 -> image+0xA922F20 (kit registry header) and +0x3A -> image+0xAB83EC0 are checked.
* Registry header: u32 count +0x14 (1..200000), u32 offsets array +0x18, sorted when byte +0x20 == 1 and
  +0x21 != 1 (binary search; else indexed once). Record = data base + offset; record hash at +0x20.
* Kit record (byte +0x19 == 1): `[K+0x10]` -> {u32 n +0x2C, u32[] +0x30}; part sets `[K+0x60]` (n `[K+0x5C]`)
  plus set-lists `[K+0x50]` (n `[K+0x4C]`, each {n +0x2C, qword[] +0x30}); each set `[S+0x10]` -> {n +0x24,
  u32[] +0x28}. Union, sorted, unique = parts the kit accepts.
* Part record (byte +0x19 == 1): definition `[rec+0x10]`, slot hash at def+0xC, text label at def+0x10.
  Slots 0xBCBDA116, 0x2A1B3FE0, 0x6387AEDF, 0xA9EE2698, 0xD418625E, 0xEFB569F5 are left out (as the reference).
* Mod component = component 0x1E of the vehicle entity, checked by `([comp+8] & ~0xF) == entity`.
* Names: the game's text store at image+0xAB44380 (vtable image+0x61CF6B0, name "TextMetaDataStore";
  +0x38 slot entries (16 bytes), +0x40 == 0x10, +0x44 capacity, +0x60 occupancy bits). Each slot -> table
  {u32 groups (pow2), u32 count, groups ptr}; group = 16 control bytes + 16 x {u32 hash, ptr}; probe group
  (h>>7)&mask with tag h&0x7F, stop at control 0x80. Text object vtable image+0x6501A20, UTF-8 at +8.
  Missing text -> option shown as `#HASH`, slot named from the text of its hash, else the common prefix
  of its options, else `Part HASH`.
* Slots are classified by keywords in their names: plate / livery-vinyl-decal-sticker-wrap / paint-colour-
  premix-pearl-finish / engine-transmission-turbo-brake-suspension-intake-nitrous-armour (performance) / look.
* Logs: `vehtune: mod shop route proven|REFUSED (natives …, fitting worker …, kit lookup …, text store …)`,
  `vehtune: vehicle P kit K: N accepted parts, S slots with O options, U without a name, F performance slots, X fitted`,
  `vehtune: could not read this vehicle's parts (why)`, `vehtune: fit H on P, slot S had H0`,
  `vehtune: remove H on P, slot S had H0`, `vehtune: H refused - the game says this vehicle does not take it`.

The car is read 1.5 s after you get in (parts stream in), re-read every 5 s and after fits. Fits are queued
and sent one every 120 ms, each gated by ACCEPTS.

### veh.tune.parts (per-slot mods list)
status: experimental. expect: a searchable list "option / slot" of everything the car takes; Enter fits it,
Enter on a fitted one (marked *) removes it; the car changes within a moment. risk: names may be `#HASH`
if the text store differs; some slots may be non-visual or mission parts (the reference also filtered a
private list we did not copy); a part the game refuses is logged and skipped.

### veh.tune.random (random look)
status: experimental. expect: every look/paint/livery slot gets a random different option. risk: odd combos;
mutually exclusive parts may replace each other.

### veh.tune.max (max performance)
status: experimental. expect: each performance slot gets its highest-numbered stage (else its last option).
risk: keyword classification may miss/catch a slot; "highest" is inferred from names.

### veh.tune.refresh
status: proven (re-runs the reader). expect: list rebuilt.

### veh.paint.list / veh.livery.list / veh.paint.random / veh.livery.random
status: experimental. expect: paint is part-based in this game; the car's paint/finish and livery/decal
options are fitted like parts. risk: some cars list no paint slot (then the lists are empty).

### veh.paint.rainbow (ToggleInt, ms per colour)
status: experimental. expect: cycles the first paint/colour slot through its options; off/unload/vehicle
change fits the colour that was on when it started. Logs `vehtune: rainbow paint on - slot S (name), N colours, was H`
/ `vehtune: rainbow paint off (slot S back to H)`. risk: each step is a part fit; very short intervals may
be ignored by the game while it is still fitting.

### veh.plate.list / veh.plate.random
status: experimental. expect: plate style/text parts the kit offers (slots/options named "plate").
risk: many cars may have none (empty list).

### veh.plate.note (custom plate text)
status: not available. No native or memory route for typing free plate text was found: the reference has
no plate feature, the game binary has no plate strings, and plate texts appear to be data-driven parts
("Plate - Texts" slot names). Only the game's plate options are offered.

## Not ported

* veh.hdl.power — same native as `veh.speed` in vehicle_tools.cpp (POWER_INCREASE); a second copy would fight it.
* veh.hdl.grip — the reference implements it as the downforce push; covered by `veh.downforce`.
* Chaos items (kamikaze, jammer, eject-nearby, ramp plow, ghost, mines, …) — out of scope by policy.
