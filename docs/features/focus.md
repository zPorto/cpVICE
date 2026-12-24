# Infinite focus (Player > Survival) - v1.2.0, EXPERIMENTAL

Source: `src/features/player/focus.cpp`, row `pl.focus` in `player.cpp`. Game 1.0.2.1.
**Status:** every address and byte proof checked against the game file; not tested in game yet.

## Mechanism
Two halves, proven separately; the row is greyed out only if both fail.

1. **Meter.** Ability slots live in the player's component 0x41 (slot object `[comp + slot*8 + 0x70]`).
   Every script tick, for slots 0 and 1:
   - `0x8C63A2329E25363C` (Handle ped, int slot, float fraction, bool, bool): adds fraction x maximum.
     Sent as 1.0, true, false.
   - `0xCB46515410D66217` (Handle ped, int slot) -> float `[data+0x40]`. If slot 0 reads below 0.95,
     `0xFBAEC2554BC03245` (Handle ped, int slot, int segment 0..2) sets each segment to 1.0.
   All three workers check for a missing component or slot.
2. **Target tracking.** Each target has a timer (`+0x128`), updated by RVA `0x28059F0`:
   `timer -= dt * rate`. The rate comes from floats in a static object at image+`0x78B1EA0`:
   on foot still `+0x148`, walk `+0x14C`, run `+0x150`, sprint `+0x154` (function `0x2805EC0`);
   target in a vehicle `+0x180/+0x184/+0x188`. Rate 0 = the timer stands still.
   While on, the seven floats are held at 0 (checked every 500 ms); the originals are put back when the
   toggle goes off and at unload. Guards: the object's vtable must be image+`0x62F94A0`, every value
   finite and 0..1000, and each address must be the one a proven game instruction reads.

## Expect
- R3 + L3 focus stays on as long as you like; the meter does not drop.
- Targets kept in focus stay marked while they walk, run or drive.

## Risk
- Low. No code is patched. The meanings of slot 1 and the two bools are inferred.
- The tracking values are global: if the game uses the same tracker for other characters, they keep
  targets longer too.
- A mission that waits for focus to run out would wait until the toggle goes off.

## Log lines
- `focus: meter ready|OFF (...), target tracking ready|OFF (...)`
- `focus: tracking drain held at 0 (was still a walk b run c sprint d, vehicle e f g)` / `focus: tracking drain restored`
- `focus: tracking values not loaded or not recognised - left alone for now`
- `focus: meter reads x after a refill - refilling its segments (logged once)`: if focus still runs out,
  this line shows whether the meter slot is the right one.
