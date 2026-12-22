# Weapon handling (src/features/weapons/weapon_handling.cpp)

Group `WeaponHandling` (order 21), page `wep.x.handling` under the Weapons tab. Game 1.0.2.1, RVAs
image-relative. Reference module: "weaponfx" (ref 0x180508b80-0x180523540), "combat16" (accuracy
floor, ref 0x1800b9b30), "wpn18" (tint/visibility/flashlight/damage natives, ref 0x18053c1e0 /
0x180540a5e).

All proofs run once on the first script tick. Log lines to look for:

```
wephandling: held weapon path ready|OFF (slotKey 1, lookup 1, leaf 1, tail 1)
wephandling: accuracy ready, recoil shake ready, range ready, full auto ready, bullet speed ready, magazine ready
wephandling: natives accuracyFloor 1, weaponEntity 1, tint 1, rgb 1, visible 1, flashlight 1, damage 1
```
A failed `ent::Fn` proof also logs the bytes it found (core). No proof contains gs:[...] bytes.

## The held weapon path (shared by every memory item)

Reproduced from ref 0x180520440 / 0x18051b0f0 / 0x180166e20:

1. `ped = ent::LocalPlayer()`, id kind must be 3; `comp = Component(ped, 0x4B)`.
2. Held hash: 0x12 bytes at comp+0x1488 = {qword slotArray, …, u8 slot @+0x10}; slot ≤ 0x11;
   item = [array + slot*8]; info = [item+0x20] (or [item+0x70]); hash = u32 [[info+0x28]+0x20].
   0 and 0xA2719263 (unarmed) = nothing in hand.
3. `key = slotKey(comp+0x1410, 0)` (game 0x2533CE0) and `W = lookup(entityId, key)` (game 0xA1BA40),
   called through `ent::Call` (SEH). Proofs: both prologues (32 and 62 bytes), slotKey's call target
   0x5097680 (32-byte leaf), lookup+0x6F is `E9` to 0x523F870 (21 bytes) whose call goes to 0x4F39FD0
   (72 bytes). All five checked against the game file.
4. X = [W+0x28], Y = [X+0x28] with u32 [Y+0x20] == hash (else nothing is touched);
   Z = [Y+0x10] (weapon data) with [Z+8] == hash; type = u32 [Z+0x28] (2 = gun, 3 = throwable).
5. Magazine (only if byte [W+0x11CB] & 2): array [W+0x328], u16 count [W+0x330] (1..64), u32 index
   [W+0x338] < count, clip size u32 [W+0x11A0] (1..9999); clip record = array + index*20:
   +0xC rounds in magazine, +0x10 rounds carried.

Weapon-data writes are recorded as {address, original, ours}. Each tick only the fields wanted for
the gun in hand are kept; any other recorded field is restored (only if it still holds our value).
If the game rewrites a field, its new value becomes the original. Unload restores everything.
Memory items are `NoSave` so a crash can never repeat on the next start.

## Items

### wep.nospread — No spread
Accuracy record A = [Y+0x68], with u32 [A+0x20] == u32 [Z+0x90] (the hash the game resolves at
0x1901507 through 0x1901D60, both proven). Fields: +0x24 spread (sanity 0..100), +0x4C base
inaccuracy (−1..10), +0x50 recoil inaccuracy (−1..10). All three set to 0 (reference values).
Log: `wephandling: accuracy spread - weapon XXXXXXXX 1.5 -> 0 (shared …)`.
status: experimental (route reproduced from the reference; offsets cross-checked only through the proven code that reads +0x90/+0x94).
expect: crosshair bloom gone, bursts stay on target.
risk: shared per gun type (NPCs with the same gun also become accurate while you hold it); no crash expected (all writes guarded, sanity windows); no save impact (weapon data is not saved).

### wep.norecoil — No recoil
(a) Accuracy record +0x50 (recoil inaccuracy) held at the base inaccuracy (+0x4C), as the reference
does when only No recoil is on. (b) Camera shake: hashes at Z+0x22C, Z+0x230 and [[W+0x18]+0x10]+0x94
set to 0, only after the camera block sanity check (fov Z+0x228 in 1..179, min time Z+0x234 ≤ 600000,
amplitude Z+0x238 in −10..100). The camera code at 0x420D995 (93-byte proof) reads exactly these
three hashes. Logs `recoil shake A/B/C - weapon … XXXXXXXX -> 00000000`.
status: experimental.
expect: no camera kick when firing.
risk: the reference first checks that no camera shake answers to hash 0; we skip that check — if one
does, a different shake could play instead (cosmetic). Shared per gun type.

### wep.playeracc — Steady aim
Native 0x04319582B1596E77 (u8 player @0, float @8), handler 0x4508200 proven. 2.0 on (re-sent every
2 s), 0.0 when off (reference values). Logs `wep.playeracc on (2.0)` / `off (0.0)`.
status: proven (layout + values from the reference).
expect: tighter aim for you only. risk: none known; small or no visible effect is possible.

### wep.fullauto — Full auto
Trigger flags u32 at X+0x74 (bit 1 = automatic; the player trigger logic at 0x12F777D tests bit 1
through 0x50E1330 = `bt [rcx+0x74+…]`, both proven). Only when the 0x24-byte flag block equals the
weapon data copy at Z+0x348, bit 1 is clear, and bit 2 of the dword at +0x10 (bolt/pump) is clear.
Sets bit 1; restores on switch/off. Log `full auto flags - weapon … 0000xxxx -> 0000xxxx`.
status: experimental. expect: semi-auto pistols/rifles keep firing while the trigger is held.
risk: the reference found builds where the game does not refire for this flag ("no effect"); shared per gun type.

### wfx.instant — Fast bullets
Weapon data Z+0x12C (bullet speed; read by the bullet step 0x2526430, 84-byte proof). Raised to
20,000 m/s when the stock value is 10..20,000. The reference implements "instant bullets" with a
detour; this is a data write instead (own inference).
status: experimental. expect: tracers arrive almost at once. risk: no effect if the game clamps the
speed; possible missed hits if the bullet step does not sweep long steps (cosmetic, no crash expected).

### wfx.range — Long range
Range record: per-ammo override [[[Y+0x110][u32 W+0x14]]+0x10]+0xE8 when the index is below u16
[Y+0x118], else Z+0x194 (same choice as game 0x5FDA70, 112-byte proof). Fields +0x10 and +0x1C raised
to 1,500 m when below it and within 1..20,000. Log `max range - weapon … -> 1500`.
status: experimental. expect: shots register far beyond the normal range. risk: shared per gun/ammo type.

### wep.noreload — No reload
Each tick: magazine (+0xC) = min(carried (+0x10), clip size) when lower (reference 0x18050a1d0).
Rounds still come from what you carry. Log once: `magazine - weapon … clip record …: a -> b`.
status: experimental. expect: the magazine never empties while you have ammo. risk: per-weapon-instance
value only (not shared); no save impact beyond ammo the game would store anyway.

### wep.instreload — Instant reload
Own variant of the same record: when the magazine reaches 0 it is set to min(carried, clip size).
The reference triggers on the reload start through a different module; this is an approximation.
status: experimental. expect: no empty-magazine pause; a reload animation may still start once.
risk: as No reload.

### wep.pergun.dmg — Held gun damage
Native 0x8260873322470EBB (Handle ped @0, u32 weapon @0x10, float @0x18), handler 0x4BD60D0 proven.
Sent with the held hash and the multiplier; reset with 1.0 when the gun changes or the row goes off.
Logs `wep.pergun.dmg weapon XXXXXXXX x2.00` / `back to 1.0`.
status: proven layout; meaning from the reference. expect: more/less damage with that gun. risk: none known.

### wep.tint.idx — Weapon finish
Weapon entity: native 0x650F4A03C4C6F56C (Handle ped @0, int 0 @0x10) → Handle (handler 0x4A82850).
Tint: 0xACDB2FCC68E25FFA (Handle weapon, int 0..31), handler 0x4C176F0; off sends 0 (reference).
status: proven layout. expect: the gun changes finish. risk: "0" may not be the gun's original finish
for guns that had another one (cosmetic, not saved).

### wep.tint.rgb / wep.tint.rainbow — Colour tint
0xF572D40E6E37C972 (Handle, int r, g, b), handler 0x4A90010; off sends 255,255,255 (reference
default). Hue 0..359 converted to RGB; rainbow cycles every 7 s.
status: proven layout. expect: coloured gun. risk: no effect on some guns.

### wep.flashlight — Flashlight always on
0xE5A04550431A6AC8 (Handle weapon, bool), handler 0x4C16DA0; sent every tick while on, false once when off.
status: proven layout. expect: a gun with a light keeps it lit. risk: no effect on guns without a light.

### wep.invisible — Invisible weapon
0x0212658FF8DA5B33 (Handle ped, bool, bool, bool), handler 0x4A90A10; (ped, 0,0,0) while on,
(ped, 1,0,0) to show again (reference values). status: proven layout. expect: hidden gun, still fires.
risk: argument meaning of the last two bools inferred.

### wep.nofalloff — No damage falloff
Reference: hit pipeline 0x1800cd300 (flag at 0x180d953ac, id 0x180b794c8) writes the held gun's
weapon data through its "raise if in window" slot helper 0x1800c68a0: Z+0xB8 raised to ≥ 1000
when it reads 0..5000, Z+0xFC raised to ≥ 1.0 when it reads 0..10 (Z = weapon data of the held
weapon, same path as above). cpVICE does the same with the reversible slot writes.
status: experimental (values/windows from the reference; field meaning inferred from the name).
expect: full damage much farther out. risk: shared by every character with that gun while you hold
it (restored on switch/off/unload).
log: `wephandling: damage falloff distance - weapon X a -> b`, `damage kept at range - ...`.

## Combat section (src/features/weapons/weapon_hooks.cpp, group WeaponHooks 22)

Uses the new mid-function hook helper `src/game/midhook.*`: 5-byte jmp into a generated stub that
pushes flags + rax..r15 (register block `midhook::Ctx`, same layout as the reference's stub),
saves xmm0-5, calls the callback under `__try/__except` (16 faults switch the callback off), and
runs the displaced instructions before (`OriginalFirst`) or after (`CallbackFirst`) the callback.
Displaced instructions are decoded with MinHook's hde64 plus a small VEX (C4/C5) decoder and
relocated (rip-relative disp32, rel32 branches, rel8 branches widened; branches into the stolen
range are refused). The site is byte-proven before writing; the jmp is written with one
interlocked 8/16-byte store; removal restores the bytes and switches the stub off (the stub page is
kept). Hooks are installed the first time a row is switched on and stay until unload.
Log lines: `midhook: 'name' installed at P (N bytes moved, stub S, ...)`, `... removed`,
`... callback faulted (code, n of 16)`, `... bytes at P differ from the expected pattern - not hooked`.

### wep.rapid — Rapid fire
Reference "shotfx" (installer 0x1803b75e0). Three hooks, all proven against the game bytes:
- rate graph: fn 0x52D9920, mid-hook at +0x25 (11 bytes, `vmovaps xmm6,[rsp+20]; vmovss
  [rsi+3C],xmm0`), original first. If the u32 handle at [rsi] equals the local ped's pool id and
  the float [rsi+0x3C] is in (0, 0.5): ×3, capped at 0.25. The pool id is computed like the
  reference: pool = [[0xABB6918]] (global read by 0x4F3A220, the E8 target at graph+0x14),
  idx = (ped − [pool]) / u32[pool+8], id = (u32 [[pool+0x28]+idx*4] & 0x7FE0000) | idx.
- shot cooldown: fn 0xDFA830, mid-hook at +0x38 (8 bytes, `mov rcx,rsi; vcvttss2si rdx,xmm0`),
  original first. If [rsi+0x340] == local ped and rdx is 1..30000 ms: rdx = rdx / 3.
- semi-auto interval: MinHook detour on 0x12F76E0 (rcx = ped; +0x1B9 tail proven). If rcx is the
  local ped and the result is 1..30000: return 0.
status: experimental. expect: all guns fire ~3× faster, semi-autos fire as fast as you click/hold.
risk: animation/recoil may look odd; ammo drains 3× faster. log: `weaponhooks: rapid fire proven|REFUSED (...)`,
`rapid fire hooks - rate graph a, cooldown b, semi-auto c`, `rapid fire on|off (pool id X, N adjustments so far)`.

### wep.nosway — No aim sway
Reference "camerafx" (installer 0x180060987, callbacks 0x1800605d0/0x180060490/0x180060710/
0x1800607f0/0x180060eb0). Camera classes: vtables 0x65B60B0, 0x63D96D0 (aim) and 0x65B5F10
(first person); slot +0x78 = 0x41616A0 for all three, slot +0x108 = 0xE86880 (aim) / 0x420C6D0
(first person) - all checked in the live image. Camera manager global from native
0x6F049A061F21BC2D (handler+0x27 E8 → +7 E8 → `mov rax,[rip+X]; ret`, X = 0x99FECE8); a
camera is acted on only if it is [mgr+0x910] or [mgr+0x918].
- aim-yp: 0xE86880+0x147 (8 bytes), callback first: [cam+0x5C00], [cam+0x5C04] = 0.
- aim-vec: 0xE86880+0x735 (8), callback first: copy [cam+0x5BE0] (16 bytes) to [cam+0x5BF0] when it is
  a unit vector (length² 0.8..1.2).
- fp-clip: 0x420C885 (8), callback first: [rsi+0x150] = 0 when rsi−0x4670 is a live camera.
- fp-vec: 0x420C755 (8), callback first: copy [cam+0x4870] to [cam+0x4880] (unit vector check).
- aim-shk: 0x41617A5 (7 bytes, `mov rcx,[rax+r15*8]; test rcx,rcx`), original first: when the
  camera (rdi) has one of the three vtables and the shaker's [[rcx+0x18]+0x1C] is 1 or 2: rcx = 0
  and ZF set, so the game skips that shaker.
status: experimental. expect: crosshair/scope stays still while aiming (third person, scope, first
person). risk: some legit camera motion while aiming may also be frozen. log: `weaponhooks: no sway
proven|REFUSED (...)`, `camerafx no-sway hooks installed (n of 5)`, `no sway on|off (N camera updates steadied)`.

### wep.instantswap — Instant weapon swap
Reference "combat16" (0x1800ba091, detour 0x1800bb950). MinHook detour on the weapon-change
dispatcher 0x5332F0 (27-byte prologue proven; untag helper 0x830A50 proven). If [[rcx]+8] & ~0xF
is the local ped, the 0x30-byte request at r9 is copied, its first dword set to 0 and the copy is
passed on. status: experimental. expect: switching weapons is immediate for you only. risk: the
first dword's meaning (transition) is inferred; a weapon could appear without its draw animation
or the swap could be refused. log: `weaponhooks: instant weapon swap proven|REFUSED`, `... detour
installed|install failed`, `instant weapon swap ON|OFF (hits=N)`.

### wep.unlimcarry — Carry every weapon
Reference "combat16" (route 0x1800be0d2, apply 0x1800bfd00). Route proof: the game's default carry
table (rip target of `vmovaps ymm0,[rip+X]` at 0xCDFDB0) must read {0,2,2,2,2,1,1,50}; 0x1614B50
prologue proven. Inventory = component 0x26 of the local ped, accepted only when [inv+0x190] is
the vtable image+0x6396D00 and its carry table at inv+0x3C4 has entries 6 and 7 = 50 and entries
0/1/4 ≤ 50. The 8 entries are snapshotted; entries 0..5 are set to 50 (re-checked every second);
off/unload/character change writes the snapshot back unless the game changed the table itself.
status: experimental. expect: picking up guns no longer drops/stows others. risk: the weapon wheel
may show more than it was designed for; saved games keep what you carry.
log: `unlimited carry ON - snapshotted carry limits (a/b/c) for inventory P`, `... OFF - carry limits back to ...`.

### wep.noflinch — No combat flinch
The reference registers this row but never implements it (its id 0x180b78c44 is only used to set
the row's state at reset). cpVICE uses the ped config flag the reference names
DisableMeleeHitReactions (26) through SET_PED_CONFIG_FLAG 0x40BE3B9CE6EC01B3, re-sent every second
and cleared when off/unload. status: experimental. expect: melee hits no longer stagger you. risk:
bullet-hit flinch has no known switch and is not covered. log: `weaponhooks: no combat flinch on|off (ped flag 26)`.

## Not ported

- wep.ammo.type, wep.maghitbox, wep.penetration and every chaos item (explosive/special ammo,
  ricochet, buckshot, portal/sandbox guns, mines, …): out of scope by policy.
