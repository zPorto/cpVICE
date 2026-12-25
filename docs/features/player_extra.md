# Player extras (`src/features/player/player_extra.cpp`, group `PlayerExtra`, order 6, tab `player`)

Game 1.0.2.1 (`game_scarlett_master.exe`, VA = 0x140000000 + RVA). Every proof below was matched
against the game bytes with a script (all chains pass). Proofs run lazily (`Check()`); a failed proof
logs once and greys the row out with `common.unavailable`. Natives are called with the player's ped
Handle (`world::Snap().ped`). One tick, `player.extra`; everything held is undone when switched off,
on character switch (handle-based natives only) and at unload.

Common handler shape: `cmp [rcx+10h],0 / js / lock 0x14AAD44E0 / mov rax,[rsi]`, Handle at +0,
then the listed slots. Handle → entity is `0x14526E340`.

| id | mechanism | confidence |
|---|---|---|
| pl.heal | Game fn RVA 0x4DB7B80 (`ecx` = entity id → health component; proof = whole body incl. `mov eax,0x511 / bextr / imul 0x238 / movzx [rdx+4Dh]`). Same function the armour natives use (0x142B84B60 → `[comp+0x20]+0x188+slot*0x18`). Called with `ent::Invoke`. Checks owner `[comp+8]&~0xF == LocalPlayer()`. Record = `[comp+0x20]`, values = `[record+0x68]`: `+0x38` max health, `+0x40` health; writes health = max when `0 < max ≤ 100000`. Health state `u32 [record+0xA8]` (0 healthy … 6 dead): states 1–5 → 0. State 6 (dead) is left alone (no revive). | verified (code path) / inferred (field meaning) |
| pl.armor.refill / pl.armor.inf | `0x9B2B5774602469A3` (H, int slot) → float max; `0x8A0D044446E8FB87` (H, int slot) → float current; `0xC3357AF4A6E5DEC9` (H, float at +0x10, int at +0x18) set. Slots 0–5 (inner 0x142B84B60 rejects >5). Only worn plates (max > 0) are raised, skipped when cur ≥ max−0.1. Infinite = same every 500 ms. Player only (partner not ported). | verified |
| pl.nograb | `SET_PED_CONFIG_FLAG 0x40BE3B9CE6EC01B3` (H, int +0x10, bool +0x18); inner (+0x39) bounds `id ≤ 0x45B`, null-checks; worker (inner+0x46 E9) reads bitset `comp(0x40)+0x10+(id>>5)*4` (lookup proven `add ecx,40h`). Flags 105 CannotBeTakenDown, 3 DontAllowToBeDraggedOutOfVehicle. We only take flags the game had off; re-set every 1 s if the game clears them; off clears only ours. | verified (call path) / inferred (flag names) |
| pl.proof.electric | `0x3E81CFC1C0233E07` (H, int type +0x10, float +0x18) damage-type multiplier. Chain proven: inner (+0x58) → resolver (E8 +0x11: comp lookup `add ecx,20h` then E9 record getter `[comp+0x110]`) and writer (E9 +0x2F: `cmp edx,12h / [rcx+rax*4+0xE4]`, stride 12). Original read from `[[comp(0x20)+0x110]+0xE4+12*12]` (1.0 when no record yet); set 0.0, re-applied every 1 s; restored on off. Type 12 = electric (inferred). | verified (layout) / inferred (type 12) |
| pl.invisible | **Removed.** 0xB7EC78A51FA7F137 is SET_ENTITY_COLLISION (toggle, keepPhysics): its worker 0x1420833E0 calls the physics vtable (+0x140/+0x148, +0x2A0/+0x2A8) and flips bit 21 (no collision) and bit 22 (keep physics) of [comp+0x234]. Using it as "invisible" would drop the player through the world. A real visibility native is not mapped yet. | verified |
| pl.wetness | `SET_PED_WETNESS_HEIGHT 0x2DA8E55FBB349BB8` (H, float metres). Height = pct/100 × 1.99 m. Off → `CLEAR_PED_WETNESS 0x255BC181638DF889`. | verified |
| pl.stam.drain / pl.stam.regen | `0x7A276DB410A5C2DD` / `0xC5754B5BCBA36066` (H, float +0x10). Inner (+0x33) workers write `comp(0x25)+0x38` (drain) / `+0x3C` (regen); lookup proven `add ecx,25h`. **The workers do not null-check the component**, so we call only while `ent::Component(LocalPlayer(),0x25)` exists. Original values read from the component and restored. Drain 0–1×, regen 1–10×. Not restored on an old ped after a character switch (no safe handle→entity map). | verified |

## Infinite health (`pl.health.inf`, row in `player.cpp`, mechanism here) — v1.1.0, EXPERIMENTAL
`health::Refill()` every script tick: the same proven record lookup as `pl.heal`
(`[record+0x68]+0x40` health raised to `+0x38` max). Unlike Heal it **never touches the health
state** `[record+0xA8]`: knock-downs, injured states and deaths stay the game's to decide, and a
dead player (state 6) is left alone (no revive).

Why next to God mode: God mode sets the game's invincibility (`SET_PLAYER_INVINCIBLE` /
`SET_ENTITY_INVINCIBLE`), so nothing can bring you down, including story scripts that need to
(scripted knock-outs, "wasted" mission fails); a mission can then wait forever. With Infinite
health you take hits, react, ragdoll and bleed, the bar refills at once, and scripted deaths still
happen.
- expect: health bar back to full right after every hit; you can still be knocked over.
- risk: one hit larger than your whole health (a big explosion) can still kill within the frame.
  Scripted deaths are not prevented (on purpose).

Falls and crashes (v1.3.0, works in game) can exceed the whole bar in one hit, so two things are added:
1. Collision proof: SET_ENTITY_PROOFS mask bit 0x8, damage flag 2 (next to 0 bullet, 1 fire, 3 melee). That it
   also covers falls is inferred from the flag order.
2. Fall guard (`FallGuard`, shared with `pl.nofall`): SET_ENTITY_INVINCIBLE while falling faster than 7 m/s, or
   tumbling (over 1.5 m/s, 8 s at most) after leaving a vehicle that moved faster than 6 m/s; ends 1.2 s after coming
   to rest. Bullets hit normally the rest of the time.
Both are undone when switched off, on a character switch and at unload.
- expect: thrown off a bike at full speed or falling off a roof: you ragdoll and get up with full health.
- log: `player: fall guard on (falling | left a moving vehicle, N m/s; logged once)`.
- log: `player: infinite health refilled your health (logged once)`,
  `player: died while Infinite health was on (scripted death or one hit above full health)`.

## Not ported
- pl.ignored (peaceful until you attack): rewrites relationship-group tables with snapshot/restore; not proven.
- pl.interact (instant hold prompts): goes through the QTE module's hold writer; not mapped.
- pl.extinguish: walks the game's fire pool (FIRE_POOL layout, StartFire); not mapped.
- pl.novehknock: writes reaction tunables (+0x1BC/+0x1C0/+0x1D0) found through several code patterns; not proven.
- pl.walkmood: walk-style worker reached by memory patterns, no plain native; not proven.
- pl.partner.god / bring / goto: needs the partner ped (ped-pool search + damage-record table); not mapped.
- pl.rom.level / apply / lock: writes the save's relationship data through proven-at-runtime setters; too risky to ship without the setter mapped.
- pl.stamina.now: covered by Unlimited stamina in player.cpp (docs/features/activity_bars.md).
- Chaos items (armor shred, forcefield, crowd heights, hat pop, mount, sandevistan, disguise, glow): excluded by rule.

> Removed from the menu on 2026-12-20 at the user's request: mute pain sounds, pain sound, play pain sound.
