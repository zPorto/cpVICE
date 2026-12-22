# Weapons (src/features/weapons/weapons.cpp)

Tab `weapon`, group `CPV_GROUP(Weapons, 20)`. All game access runs on the script thread. Every
route is proven once (log line `weapons: give …, ammo …, damage …`); rows that depend on a route
that failed its proof stay greyed out with `common.unavailable`.

## Shared engine pieces

| piece | mechanism | proof | confidence |
|---|---|---|---|
| set item count native | `0xEE189281A02E1E0F` handler RVA 0x4A90910: `(Handle ped @0, u32 item @0x10, int count @0x18, u32 reason @0x20)` → 0x5BEBE90(&ped, item, count, reason). Inner looks the item up (0x1A1FCE0 on registry [0xA922F80]) and only acts when record+0x19 == 1 (stackable items such as ammunition), then sets the count on the ped's container (+0x190) via 0x1DE4920. Reason 0x694CF143 (count > 0), as the reference passes (0x180522A40). | `native::Proven` on the handler bytes up to the argument reads | verified |
| take-out native | `0xAB6883F352096D4D` handler RVA 0x4A8ECA0: `(Handle ped @0, u32 weapon @0x10, bool @0x18, int @0x20, bool @0x28, bool @0x30, int @0x38)` → 0x4AA2E50, which first finds the weapon on the ped (0x1AEEA70) and does nothing if it is not owned. Called with `(ped, weapon, 1, 0, 0, 0, 0)` like the reference's spawner (0x180487330). | handler bytes incl. every argument read | verified |
| handle → ped | game 0x526E340 `(Handle*) → object` (type-checks class 0x94821659); the same call every ped native makes | `56 48 83 EC 20 E8 ?? ?? ?? ?? 48 85 C0 74 1E 48 89 C6 48 8B 00 BA 59 16 82 94` | verified |
| owns weapon | game 0x1AEEA70 `(ped object, u32 weapon) → weapon instance or 0` (the lookup the take-out native uses) | `56 57 48 83 EC 38 8B 89 9C 00 00 00 89 D6 E8 … 65 48 8B 14 25 58 00 00 00 48 05 90 01 00 00` | verified |
| item grant | game 0x11FC930 `(itemStore, u32* status, u32 item, i64 n, u32 reason 0x694CF143, u8* flags=0)`; `jg` at +3 must land on 0x2EC47E0 (proven prologue) and `mov eax,[rip]` at +9 must read the refusal sentinel 0xAB3CD80. itemStore = [Component(player, 0x26)+0x18], [store+0x10] must be a pointer and the item registry [image+0xABB75A0] loaded. The body asks the planner 0x8F8C70 where the item fits and refuses (sentinel) if it does not. Same path as the reference's spawner (0x1801DAE60 → 0x1801D2D60) and money.cpp. | `4D 85 C9 0F 8F ?? ?? ?? ?? 8B 05 ?? ?? ?? ?? 89 02 C3` | verified |
| transaction pool | [image+0x7ED1608] read by the transaction allocator at 0x2EC2484 (`lock inc [pool+0x10]`, elem size [pool+8] = 0x180). We only send an inventory change when elemSize == 0x180 and used+16 < capacity (+0xC), like the reference (0x1805198D0); otherwise we wait (10 s max). | `48 8B 0D` at 0x2EC2484 resolving to 0x7ED1608 | verified (capacity field inferred from the reference) |

All changes go through a small queue processed one step per 40 ms.

## Features

| id | mechanism | confidence |
|---|---|---|
| spawn.wpn.type | filter for the list (13 kinds from the reference's table) | — |
| spawn.wpn.pick | List of 110 weapons (hash, kind and in-game name from the reference's tables 0x180A9BA70 / 0x180974810; entries in its block list 0x1805DF930 and its extra exclusions left out). Enter: if owned → take out; else item grant ×1, then take out (on foot, waits up to 3 s for the grant to land). Throwables also get their ammunition set to 5. | verified path, item list inferred (reference data) |
| wep.refill | set item count 999 for the 16 gun ammunition items (`AMMO_PISTOL … AMMO_LAUNCHED_HOMING`, joaat, names from reference 0x180A9BF90) and 5 for the four throwable items when the matching throwable weapon is owned (`AMMO_THROWN_GRENADE`↔0xC24E18BF, `AMMO_MOLOTOV`↔0x517AB3F0, `AMMO_THROWN_FLASHBANG`↔0x82ACE2D4, `AMMO_THROWN_BOMB`↔0x25EAE03C). Amounts = the reference's refill (0x180515FD0). | verified |
| wep.ammo | gun refill re-queued every 5 s while on (carried ammunition never runs out; magazines still reload) | verified |
| wep.grenades | throwable refill (owned only, 5 each) every 3 s | verified |
| wep.damage / wep.onehit | damage table getter 0x1A8D7D0 returns the static table 0x76D2040 or the alternate [0xA950818]. The hit code at 0x3BA55E2 does `damage *= [table+0]` when the attacker is a player and the victim is not (and `[table+4]` the other way round), both calls proven to target the getter. We write `orig × scale` (×1000 for one-hit) to table+0 of whichever table the getter returns, only if the current value is a plausible scale (0 < v ≤ 100; default 1.0 from 0x5FC6ED8). Restored when off and at unload (only if still ours). | verified |
| wep.loadout.slot / save / equip / delete | 8 slots in `DataDir\weapon_loadouts.txt` (`<slot>=HASH,HASH`). Save = every catalog weapon the ped owns (owns-weapon lookup). Equip = queued grants (skips owned). Delete needs a second press. | verified path |

## Pictures in the weapon list
Highlighting a row of the weapon list (spawn.wpn.pick) shows the weapon's picture at the top of the
preview card. The pictures come from GTA Base (gtabase.com): 86 of the 103 weapon names (91 of the 110
rows; duplicates such as the five Golf Clubs share one picture). 17 have no picture on the site (AdB M350,
Deever Tech GLR40, Homing Launcher, Coil Shocker, Sticky Bomb, Brass Knuckles, Claw Hammer, Hunting
Knife, Pipe Wrench, Switchblade and the seven tools); their card simply has no picture.
Files: `assets/images/weapons/<slug>.png` (≤256×144), embedded in cpVICE.dll by build.cmd.
The slug is `ui::ImageKey("weapons", name)` with a trailing " (variant)" dropped. Sources and the
missing list: `assets/images/SOURCES.md`. How they are loaded: README → Menu images.

## Not ported

- wep.noreload, wep.instreload, wep.fullauto, wep.rapid, wep.norecoil, wep.nospread, wep.nosway, wep.nofalloff: the reference reaches the held weapon through a multi-stage "weapon path" (slot-key fn 0x2533CE0, weapon lookup 0xA1BA40 + tail, weapon component 0x4B, clip record array at weapon+0x328/+0x330/+0x338, accuracy/camera-shake records) and writes shared weapon data. Too many offsets to prove statically to high confidence; a wrong write corrupts weapon data for every character.
- wep.flashlight, wep.tint.idx, wep.unlimcarry, wep.instantswap, wep.noflinch: now ported (experimental) in weapon_handling.cpp / weapon_hooks.cpp; see `weapon_handling.md`.
- mel.auto: needs the melee action state of nearby attackers; not proven.
- spawn.wpn.ammo (per-gun ammunition on give): the weapon → ammunition-item map lives in weapon data we did not prove; Refill covers it.
- Signature weapons, weapon parts, unlocks, remove/reset weapons: long transaction chains (preset native 0xF6B90B9A3B4F8493, resolved transaction function table) and permanent save edits.
- Chaotic (rule 1): explosive/fire/special ammo, sandbox/portal/gravity guns, ricochet, buckshot, head pop, disarm aura/gun, mines, rocket guidance, blanks aura, projectile modes, super knockback/punch, shockwave, explosive melee, takedown/finisher forcing. Aimbot/lock-on: out of scope.
