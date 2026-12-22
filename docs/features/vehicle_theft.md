# Vehicle tab: car theft (`src/features/vehicle/vehicle_theft.cpp`)

Group `CPV_GROUP(VehicleTheft, 33)`, Sub page `veh.x.theft` on the `vehicle` tab (14 rows + 4 separators + Sub page `veh.theft.more`: police look, primary vehicle, impound).
Game 1.0.2.1 `game_scarlett_master.exe`, RVAs image-relative. Reference functions: unlock route
0x1804BBECC, auto-register 0x1804A39D3 / route proof 0x1804B85B0, tracker route proof 0x1804BBB5C,
tracker scan 0x180564A11, removal precheck 0x1804C9BF0, removal sender 0x1804CA239.

## Natives (layout read from each handler; values from the reference's call sites)

| Hash | Handler RVA | Layout | Worker / effect |
|---|---|---|---|
| 0xF8A2AA2669087595 doors locked | 0x4A92FE0 | (Handle, int) — 1 = unlocked | worker 0x0FC4FD0, typed lookup at +0x22 |
| 0xE0EF4FFB6A7C23C7 needs hotwire A | 0x4A93EA0 | (Handle, bool) | worker 0x5E8B530: bit 13 of [comp+0x10] |
| 0xEF7185CF3B34C7C6 needs hotwire B | 0x4A93F00 | (Handle, bool) | worker 0x5E8B4A0: bit 12 of [comp+0x10] |
| 0x200DA36593CD037E is stolen | 0x4A93AF0 | (Handle, bool) | worker 0x4A9CFF0: bit 3 of [x+0xE0] |
| 0x12C6863A44A5C057 owned by player | 0x4A935A0 | (Handle, bool) | worker 0x213B6F0: bit 1 of [x+0xE0] |
| 0x61DEA2C9752A9062 can be stolen | 0x3C1ABA0 | (Handle, bool) | worker 0x3C1C010: true clears / false sets bit 2 of [x+0xE0] |
| 0xBAF45734DD937C4E remove vehicle mod | 0x4A8CF40 | (Handle, u32 mod hash) | worker 0x4AA5360 → 0x3D1E200 |
| 0xC22B06F181160A27 / 0xAEF704E212175383 | shape test start / result | see movement.md | entity Handle out |

(H,int) handlers call their worker at +0x31, (H,bool) handlers at +0x35. Each handler takes the native
lock (lea rdi,[0x14AAD44E0] at +0x0F, call 0x4B40 at +0x19, jmp 0x4D9DAB0 at the end).

**Typed vehicle lookup 0xD35050** `(Handle*) → entity | 0`: handle table lookup 0x4372D0, then the
object's IsA(0xF820AAA9) virtual. The door/hotwire workers call it at +0x22, the stolen/owned workers at
+0x2A, the removal worker at +0x22: so those natives do nothing for a handle that is not a vehicle. The
proof checks each handler's worker reaches 0xD35050 at that offset.

## Features

| id | mechanism | confidence |
|---|---|---|
| veh.theft.unlockaim | Camera ray (camera 0x7F0FF0 proof, flags 0x3 map+vehicles, options 7, ignore player ped, 80 m, starting 2 m short of the player's depth) → hit entity → 0xD35050 under the native lock + entity kind 2 → doors locked (H,1) + both hotwire natives (H,false). **Fallback (line pick, needs the pool route):** if the ray misses, is refused, times out, or hits the map / a non-vehicle entity (e.g. the driver), the vehicle whose centre is closest to the camera's centre line is used: in front of the camera, within range (or up to 3 m behind whatever the ray hit), at most 2.2 m + 4° off the line, smallest angle wins | verified (ray); line pick experimental |
| veh.theft.autoaim | Same (with the line pick), every 250 ms while on foot, 30 m; each vehicle re-sent at most every 5 s; toast once per new vehicle | verified (natives); "aim" = screen centre, not weapon aim |
| veh.theft.registeraim | "Mark aimed car as yours": aimed vehicle → same calls as veh.theft.register (below) | verified / meaning of "can be stolen" inferred |
| veh.theft.register | "Mark this car as yours". Current vehicle: is stolen (H,false), owned by player (H,true), can be stolen (H,false), unlock as above, tracker removal. Same calls and values as the reference's auto-register. **What it is / is not:** see "Mark as yours vs. registering" below | verified layouts, effect names from the reference |
| veh.theft.autoregister | "Auto-mark cars as yours": the same once per vehicle entered (Snapshot veh change) + tracker removal retries | as above |
| veh.theft.trkinfo | Tracker scan once per second while in a vehicle (below) | verified layout reads, inferred slot meaning |
| veh.theft.trkremove | Tracker removal (below) with a toast for none / fixed / busy / sent | verified |
| veh.theft.autotrk | Removal on every vehicle entered; re-checked after 1.5 s, at most 3 tries; toast when confirmed gone | verified |

### Tracker removal route (proof: all must hold, else the 4 tracker rows grey out)
- Handler 0x4A8CF40 matches the (H,int) prologue; call at +0x31 → worker **0x4AA5360** (pattern);
  worker call +0x22 → 0xD35050, call +0x32 → **0x4E68150** (pattern), `jmp` at +0x44 → **0x3D1E200** (pattern).
- 0x4E68150 = entity-id → component 0x1E of the kind-2 directory: its operands at +0x14/+0x1B/+0x31 must be
  0xABBDFE4 / 0xABBDFF0 / 0xABBE000 (same directory as ent.cpp). It returns 0 for non-vehicles.
- 0x3D1E200 (component, mod, bool): +0x43 reads the mod catalog 0xAB83EB8, +0x10F reads the per-vehicle
  parts list [comp+0x290], +0x156 reads the parts-list pool 0x92E1398, +0x16B `cmp eax,0x1FFFE` (pool
  empty → `int3`). All matched.
- Native lock: acquire 0x4B40 / release 0x4D9DAB0 proven by pattern, lock object 0xAAD44E0 from the
  removal handler's own operands.

**Why the pre-checks:** the worker passes the component to 0x3D1E200 without a null check (reads
[comp+8]), and 0x3D1E200 hits `int3` when the pool has no free entry. Before each call, under the native lock:
1. entity = 0xD35050(&handle), non-null, entity id kind 2;
2. comp = 0x4E68150(id), non-null, [comp+8] & ~0xF == entity;
3. scan installed mods: u32 count [comp+0x304] (≤ 0x1FF), list [comp+0x308] of def pointers; a def whose
   [[def+0x10]+0x0C] == 0x8C570222 is the tracker slot, mod hash [def+0x20], removable flag [def+0x19] == 1
   (the byte 0x3D1E200 checks). Kinds as in the reference: 0x3A402C7E integrated, 0xBCD8A25F advanced,
   0x6CFDDD3E military, anything else (0x8BC8BE8D) standard;
4. room: [comp+0x290] already set, or pool P=[0x92E1398]: [P] and [P+0x28] valid, stride [P+8] ≥ 0x810,
   count [P+0xC] in 1..0x40000, free head [P+0x20] ≠ 0x1FFFE and < count, used [P+0x10] + 8 < count
   (the reference's precheck 0x1804C9BF0, same thresholds).
Only then is 0xBAF45734DD937C4E sent with that mod hash.

## Experimental features (not fully proven; user-tested)

Shared experimental pieces (crash guards stay: every read is fault-safe, engine calls are SEH-guarded,
pool walks run under the native lock):
- **Vehicle pool** (route `kPool`): pointer at 0xABBE8C8, proven by game code 0x8C36
  (`48 8B 0D .. 89 D0 25 FF FF 01 00 4C 8B 41 28`, 1,889 game refs). Layout from the reference
  (fn 0x180161F20): +0 items, +8 u32 stride, +0xC u32 count, +0x28 flags[], +0x30 mask; live if
  (flags[i] & mask) == mask; entity id at +0x9C must have slot i and kind 2. Sanity: stride 0x100..0x10000, count ≤ 0x20000.
- **Entity position**: entity+0x70 {x, y, z, i16 dx, i16 dy}, x += dx·32, y += dy·32 (reference 0x180162BC0, constant 32.0 at 0x1805E9854).
- **Entity → Handle**: 0x2A6520(entity, &Handle, 2), same 40-byte proof as vehicle_spawn.cpp.
- **Driver seat**: seat component 0x77 (back-pointer at +8), driver ped id u32 at +0x84, 0x1FFFF = empty; a stale
  id counts as empty using the game's own liveness test (code at 0x14CB on the ped pool 0xABB6918, proven
  `48 8B 05 .. 89 CA 81 E2 FF FF 01 00 4C 8B 40 28 45 8B 04 90 C4`). Reference: 0x1804AA882..0x1804AAA4A.
- **Trains** skipped: archetype [entity+0x20], [arch+0x3DA] & 0x1F == 0x15.
- **Player position** (search centre): local player entity (ent::LocalPlayer, image+0xAB56E38) +0x70, the
  same reader as the vehicles, exactly as the reference's nearest-vehicle search (0x1804A9ED3 → 0x180162BC0). In a
  vehicle, the vehicle entity's position is used. The snapshot position (native 0x27306B56B7FA2D4E) is only a
  fallback. Position bounds as the reference: |x|,|y| < 200000 (0x18063B9A0).
- **Door-lock value** (read only, route `ProveLockValue`, optional: a failure never greys a row): SET_DOORS_LOCKED's
  handler (+0x31) → worker 0xFC4FD0 (`56 48 83 EC 30 48 8B 01 48 8B 49 08`), whose call at +0x32 must reach
  **0xF7490** (full 0x65-byte proof, leaf: `(u32 entity id) → lock component | 0`, global tables only) and whose
  `jmp` at +0x4C must reach the setter **0xFC5030**, which compares (+0x6C `41 39 BE 4C 0F 00 00`) and stores
  (+0x9F `41 89 BE 4C 0F 00 00`) the value at **[component+0xF4C]**. Read: call 0xF7490(id) under the native
  lock, require [comp+8] & ~0xF == entity (the setter's own check), value 0..0x14. The setter treats values in
  mask 0x1005A4 (2, 5, 7, 8, 10, 20) as locked; 5/7/20 also set "needs hotwire"; 1 = unlocked. Logged by the
  unlock actions and the break-in toggle.

| id | mechanism | expect / risk |
|---|---|---|
| veh.theft.unlocknear | Pool walk around the player position above, closest vehicle ≤ 15 m (score ×4 if behind the camera, reference constants 225 and 4.0), skip own vehicle and trains → unlock natives. 1 s cooldown | **expect:** the nearest car (front first) opens and drives without hotwire; toast "Unlocked the vehicle N m away". **risk:** if the player entity position is unreadable the search falls back to the coords native. Log: the search line below, then `veh.theft: unlocked nearest vehicle %p at %.0f m (door-lock value B -> A)` |
| veh.theft.warpnear | Pool walk ≤ 75 m; a driver seat read as taken is skipped, an unreadable seat is allowed at 2× distance (a known-free one wins) → unlock + seat native 0xEE3A097B6582F6EB (ped, veh, -1) (world::PutPedInVehicle, the reference's value -1) | **expect:** you appear in the driver's seat. **risk:** if the seat read is wrong for every car ("seat unknown" in the log) a car with an NPC driver may be picked (the game may refuse or move the NPC). Log: the search line below, then `veh.theft: warp into %p at %.0f m` |
| veh.theft.enteraim | Aimed vehicle → driver-seat test (refuses if taken; "unknown" proceeds) → unlock + seat native | **expect:** you get in at the wheel of the car you aim at. **risk:** as above. Log: `veh.theft: enter aimed vehicle (seat free/unknown)` |
| veh.theft.lockaim / veh.theft.lockmine | SET_DOORS_LOCKED (H, **2**). Value 2 is inferred: the worker 0xFC5030 accepts 0..0x14, stores it at [comp+0xF4C], and treats 5/7 as "needs hotwire", which is GTA V's scheme where 2 = locked | **expect:** the doors stay locked (NPCs/you must break in). **risk:** 2 may mean something else (e.g. locked for player only); use Unlock to undo. Log: `veh.theft: locked aimed vehicle` / `locked current/last vehicle` |
| veh.theft.breakin | Our own feature (no reference equivalent). Every 250 ms on foot, up to 8 vehicles within 8 m of the player position above: unlock (H,1) + both hotwire natives (H,false). Re-sent whenever the door-lock value is not 1 (≤ once a second) and every 5 s anyway (hotwire flags). No alarm/lockpick native exists in the reference; an unlocked car (value 1, outside the setter's locked mask) needs no break-in | **expect:** walking up to a parked car you open the door normally: no window smash, lockpick or alarm. **risk:** if the game picks the break-in from something else than the lock value / hotwire flags (e.g. decided when the enter starts), it still appears; the log then shows the car at value 1 and the next fix needs that path. Cars you walk past are unlocked too. Log: `veh.theft: break-in - unlocked vehicle %p at %.1f m (door-lock value B -> A)`, `veh.theft: break-in - vehicle %p keeps going back to door-lock value N (re-locked by the game/script)`, `veh.theft: break-in - player position unknown: ...` |
| veh.theft.police | Model = u32 [arch+0x68] (reference 0x180161A00). 159 police presets from the reference table 0x180A3F250 (preset = joaat(name), model = joaat(model name), all checked). First press picks "<MODEL>_POLICE_MAIN", next presses cycle. Pre-checks as the reference's preset route (0x1804C3A90): component 0x1E present, [0xA922F18], [0xA922F30], [0xAB83EB8] plausible. Then APPLY_PRESET 0x6641A3E95C5A9BCF (H, u32) (handler 0x4A7E950 → worker 0x4ABD8E0 → typed lookup → 0x3815BE0), SET_SIREN 0x1B9107B9A2DDFF65 (H, true) and 0x313396396BBC68B5 (H, true) as the reference does. Models the reference refuses: 4C3FFF49 070DA056 2BD3B846 457926D1 59B35F0C FE6D9E0B. Unknown models: siren only | **expect:** a police livery/lightbar for the 33 supported models (Buffalo6, StanierG2, Bison, Granger, Montagne, Lowline...), toast "Police look: <name> (k/n)". **risk:** model offset wrong → always "siren only"; a preset applied to a non-matching model might do nothing or look broken (cosmetic, persists on that car). The 0x3133… native's meaning is unknown (reference sends it after the siren). Log: `veh.theft: police convert - preset %08X (%s) on model %08X, k/n` or `... no preset for model %08X, siren only` |

## Save-writing features (EXPERIMENTAL, Sub page `veh.theft.more`, both actions need Confirm)

Route `kPv` / `kFees`. Own copies of the inventory steps money.cpp proves (see docs/features/money.md):
give entry 0x11FC930 (`4D 85 C9 0F 8F ...`) must jump to core 0x2EC47E0 (full core proof); call sites in the core:
alloc 0x2EC2410 (+0x37), request 0x2EBA520 (+0x109), add 0x15A4F20 (+0x118), destroy 0xBFE920 (+0x120),
commit 0xDAABA0 (+0x152); null id 0xABB6900 (+0xCE), null status 0xAB3CD80 (+0x159). Removal core 0x2EC18F0
(prologue proof) with removal-op add 0x5B66D00 at +0x50C, op vtable 0x66E4B30 at +0x480, alloc at +0x1E4, commit at
+0x3E7. The request takes 10 arguments: called through `ent::Call10`. No proof contains gs:[..] bytes.

Inventory (reference 0x1801E07E0 / 0x1801E7510): store = [inventory component (0x26) + 0x18]; owner id = u32
[store+8]; instance map [store+0x10]: u32 group count at +0x60 (low 28 bits, ≤ 0x1000), groups at +0x68, 0x190 B
per group (16 control bytes, instance ptr at +0x20 + i·0x18). Instance: +0x18 i64 amount, +0x20 16-byte id,
+0x30 container instance, +0x38 def (+8 item hash), +0x40 slot hash, +0x58 owner char, +0x80 equipped.
Character = player model 0xE472B687 ? Lucia 0xD058819F : Jason 0x072B3FF4 (reference 0x1801D8BE0); default slot
Jason 0x1142580E, Lucia 0x2255FA35. PV container = instance whose def hash is 0x9D966C16.

| id | mechanism | expect / risk |
|---|---|---|
| veh.theft.pvset | Item = joaat("VEHICLESPEC_" + MODEL + suffix), first of _BASE_SPEC_ITEM/_BASE_SPEC/_SPEC_ITEM/_SPEC that is in the item registry ([image+0xABB75A0]: +0x58 entries 0x68 B sorted, +0x60 u16 count, type +0x18 == 0xDD245B9C) and not in the reference's 388-entry refusal list (0x1805DF930). Model name from the 296-name spawn list. Same item already in the slot → link/equip only. Else: remove the old slot item (alloc(store, 0x518E5C1C) + removal op {vtbl, reason, id, amount 1, item} + commit), wait until it leaves the slot (≤ 5 s), add the new item (alloc(store, 0x694CF143); request(req, item, 1, &containerId16, slot tag, 1, 0x694CF143, &nullId, &slotProps, 1), slotProps = {vtbl 0x655D0B0, +0x10 char, +0x14 0x437C95CC, +0x38 1}; add; destroy; commit), wait for it in the slot (≤ 8 s), then register the car (not stolen, owned, unlocked, tracker off) and call LINK 0x9B10D2F10DC7C11E (owner, Handle, &id16) and EQUIP 0x7AD89F2F8CBCEE1D (owner, &id16, true, 0x694CF143) | **expect:** "Changing your personal vehicle..." then "<model> is now your primary personal vehicle."; the info row shows the model; after a save + reload the game treats it as your PV (phone/garage/"my car"). **risk:** writes the save; if the add is refused after the old item was removed you have NO primary vehicle until you set one again (keep a manual save). Slot tag / property block wrong → refused or a PV without the right owner. Models not in the list → "This model can't be a personal vehicle". Log: `veh.theft: pv - start ...`, `pv - remove old item %08X -> ... status`, `pv - add %08X (%s) for %08X slot %08X -> committed, status %08X`, `pv registered %08X (%s) for %08X - link sent, equip -> %d`, failures `pv - ...` |
| veh.theft.reclaim | (1) Fee names: the game's item-name map [image+0x99FED10] (+0x10 u32 group count, +0x18 groups, 0x110 B per group: 16 control bytes + 16 × {u32 hash, char* name}), names starting "FEE_" (scanned 512 groups per tick; joaat mismatches are only logged). (2) Their cash prices (item 0x7C407083) in the buy price list ([image+0xABB9AA8] +0x30/+0x38, layout in money.md) set to 0, originals kept; re-applied if the price list reloads. (3) Debt: instances of item 0x04744B07, summed amount removed through removal core 0x2EC18F0(store, &status, item, amount, 0xB0117842, 0x518E5C1C, &0x22, 0) (reference 0x18019C4B0). (4) Count: instances in containers 0x7BCB4ABA / 0x3D306C43 = impounded, 0xD74179C5 = reclaimable (reference 0x1801AA100) | **expect:** "Looking up the game's fees...", then "N fee price(s) at $0. Impound: a, reclaimable: b."; reclaiming a car at the impound (and tow/hospital/busted fees) costs $0; debt goes to 0. **risk:** the debt removal writes the save; if the game refuses it you get "The game refused clearing the debt." Fee prices are memory-only (undo with Restore fees or restart). If money.cpp's free shopping is also on, both patch the same entries: turning one off may leave the other's values. Name map address unproven → "0 fee price(s)". Log: `veh.theft: impound - %zu FEE_ items found (%d name/hash mismatches)`, `impound - fee prices zeroed: ...`, `impound - clear debt %lld -> status %08X`, `impound free (...): %d impounded, %d reclaimable` |
| veh.theft.feerestore | Writes back the original fee prices that are still 0 | Log: `veh.theft: impound - restored %d of %zu fee prices` |

## Mark as yours vs. registering (user question)
"Mark this car as yours" (veh.theft.register, formerly "Make this vehicle yours"), "Mark aimed car as yours" and
"Auto-mark cars as yours" change **runtime flags on that vehicle object only**: stolen bit off, owned-by-player bit
on, can't-be-stolen bit on (all in the vehicle's +0xE0 flag word, through the game's own natives), unlocked, no
hotwire, tracker removed (the tracker removal is a real part change on the car). They do **not** register the car:
nothing is added to the inventory/save, no garage slot, no insurance, no personal-vehicle status; once the car
despawns or you reload, it is gone like any street car. They use no story-gated system, so they work in chapter 1.
Expected in-game effect (inferred from the flag names, not observed): police/witnesses should not treat it as a
stolen car, NPCs won't steal it, you get in without break-in or hotwire.
The real registration is **"Make this my primary vehicle"** (veh.theft.pvset, Sub page): it writes the inventory
(PV container item 0x9D966C16) and is saved. It needs the personal-vehicle storage the story unlocks: early in the
story (chapter 1) that container can be missing → "Your personal-vehicle storage isn't available yet (story progress)".

## Test report fixes (chapter 1, 2026-12-20)
- **Unlock nearest / warp into nearest never found a vehicle; no break-in did nothing.** Root cause (high
  confidence): all three measured distances from the snapshot position, which comes from the coords native and
  read 0,0,0 in game (the HUD coordinates showed 0,0,0 too; noclip jumped to the map origin). The search centre
  was the map origin, so nothing was within 15/75 m of the player; the two "break-in free unlocked 1 vehicle(s)"
  log lines were vehicles near the origin, not the car in front of the player. Fix: the player position is read
  from the player entity like the reference does (above). The aim ray's start offset used the same position and is
  fixed the same way (it was an arbitrary 0..10 m skip).
- **Break-in** also re-sends while the door-lock value is not 1, every 250 ms instead of once per 15 s, 8 m radius.
- Log line per nearby search:
  `veh.theft: <unlock nearest|warp into nearest> - player at (x, y, z) from <your vehicle|player entity|coords native>[ (coords native gave 0,0,0)]; pool <ok|REJECTED>, N live vehicle(s): a yours, b train(s), c without position, d beyond R m, e with driver, f seat unknown; closest D m -> <picked|none> %p at D m[ (handle conversion FAILED)]`,
  plus `veh.theft: vehicle pool header rejected (...)` once if the pool header fails its sanity checks,
  `veh.theft: unlock aimed - door-lock value B -> A`, `veh.theft: locked aimed vehicle (door-lock value now N)`,
  `veh.theft: door-lock value read proven|not proven ...`, and `veh.theft: marked vehicle as yours for this session (...)`.

## Not ported
- Police style picker (Marked/Unmarked/Highway/SWAT): replaced by "press again for the next look".

## Aim detection fix (user report: "sometimes won't detect a car")
Causes found in the old code:
- The ray started level with the player (up to 12 m from the camera). With the camera behind you, a car beside or just in front of you began before that point, so the ray started inside its body and the shape test reported no hit.
- Only the exact screen-centre ray counted. Glass, thin parts and distant cars let it pass through or miss. A refused or timed-out probe also meant "nothing".
- A ray that hit the driver ped or a wall just behind the car's edge returned a non-vehicle, which was dropped.

Fix: the ray now starts 2 m short of the player's depth, plus the line-pick fallback above. Refused probes are resolved by the line pick on the next tick. For the manual aim actions, the log says why the ray failed and whether the fallback found a car:
`veh.theft: aim - <ray hit nothing | ray hit the map | ray hit an entity that is not a vehicle | ray timed out | ray result lost | shape test refused>; picked vehicle %p on the centre line at %.0f m (%.1f m off)` or `...; no vehicle near the centre line within %.0f m`, plus `veh.theft: aim - camera not readable`. Auto-unlock while aiming does not log, so the log is not flooded.
Risk: the fallback can pick a car slightly off the crosshair (up to ~2 m + 4°), or a car partly hidden behind a thin obstacle.
