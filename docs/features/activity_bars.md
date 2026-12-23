# Unlimited stamina and activity bars (`pl.stamina`, `pl.breath`)

Sources: `src/features/player/player.cpp` (rows, stamina native), `src/features/player/activity_bars.cpp`
(prompt bars). Game 1.0.2.1.

## 1. Stamina (sprint, swim, climb)
Native `0x76405DE098A97F2F` (Handle, float fraction) sets the ped's current stamina to
`fraction × max` (worker RVA `0x5B7EFC0`, max read at `[comp+0x18]+0x38`). Since v1.1.0 it is
sent **every script tick** (was every 250 ms), so a fast drain never shows between refills.
status: verified (native layout).

## 2. Activity bars (gym lifts and other hold / button-mash prompts) — v1.1.0, EXPERIMENTAL
Driven by the same toggle (`qte::HoldBars(g_stamina)`).

The v1.1.0 test log showed the gym uses the prompt kinds *hold*, *hold indefinite*, *hold assist*
and *rapid mash*; the first build only covered *hold with decay*, so the bar kept draining.

Every prompt kind is a behaviour object with its own vtable; slot 7 is its per-frame update
(`rcx` = behaviour, `rdx` = frame context). All kinds keep the bar's fill (0..1) at **+0x14**: the
shared getter RVA `0x47E810` is `vmovss xmm0,[rcx+0x14]`, and the kinds with their own getter
(slot 4: `0x47E820`, `0x22DC720`, `0x22DCA90`, `0x22DCDC0`, `0x22DC0A0`) read the same field.

Each update below is detoured. While the toggle is on: the fill is copied before the call; if after
the call it went **down by at most 0.2** (a drain: rate × frame time), the old value is put back.
A bigger drop (a finished rep resetting the bar) is let through so the activity moves on.

| kind (vtable RVAs) | update (slot 7) | proof (start of the function) |
|---|---|---|
| hold (`0x61A50E0`, `0x61A5140`, `0x61A5200`) | `0x42DCA0` via the thunk `0x42D150` (`E9`) | `41 56 56 57 53 48 83 EC 28 48 89 D6 8A 52 0C 48 89 CF E8` |
| hold indefinite (`0x61A5260`) | `0x42D460` | `56 57 55 53 48 83 EC 28 48 89 D7 8A 52 0C 48 89 CE E8` |
| hold assist (`0x61A56E0`) | `0x22D9710` | `56 48 83 EC 20 8A 52 0C 48 89 CE E8` |
| rapid mash (`0x61A5740`) | `0x22D9740` | `56 48 83 EC 20 48 89 CE E8` |
| mash, mash with resistance, mash auto-fill (`0x61A54A0`, `0x61A55C0`, `0x61A5620`) | `0x22D8AF0` | `41 56 56 57 55 53 48 83 EC 30 C7 44 24 2C 00 00 00 00 31 DB 48 89 D7` |
| mash indefinite (`0x61A5560`) | `0x22D8950` | `56 57 53 48 83 EC 20 48 89 CE E8` |
| quick hold (`0x61A52C0`) | `0x22D7830` | `56 57 48 83 EC 28 48 89 D7 B2 01 48 89 CE E8` |
| hold auto-fill (`0x61A5320`) | `0x22D7FE0` | `56 57 48 83 EC 38 C5 F8 29 74 24 20 48 89 D7 8A 52 0C 48 89 CE E8` |
| hold with decay (`0x61A5380`) | `0x22D8350` | `56 57 55 53 48 83 EC 48 C5 F8 29 7C 24 30 C5 F8 29 74 24 20 48 89 D7 8A 52 0C 48 89 CE E8` |

Each row also checks that slot 7 of every listed vtable points at the update (or at the thunk
whose `E9` leads to it). A row whose proof fails is left alone; the others still work.
The shared prompt step (RVA `0x42D5D0`, proof `41 56 56 57 53 48 83 EC 28 48 89 CE 84 D2 74`) is
detoured only to log each prompt kind once.

Not covered: *target zone* (breathing / meditation, `0x61A5440`, its slot 7 only calls the step),
*timed press*, *rotate*.

- expect: in the gym (and other hold / mash activities) the bar no longer falls when you ease off
  or stop mashing; it still fills normally and the rep / set completes.
- risk: other hold prompts in the game ("hold to interact") also keep their progress while
  Unlimited stamina is on, so letting go and holding again finishes sooner. If the gym's
  "stamina" is not a prompt bar but a value of the activity itself, it still drains: then record
  it with the Debug lab (Button prompts + Player components) and send `capture.txt`.

## 3. Infinite breath
Native `0x16CA1E254AE061BD (u8 player 0, float 100)` every 100 ms; writes only `ped+0x5F14`
(underwater air). Since v1.1.0 the breath row no longer drives the gym bars. status: verified.

## Log lines
- `bars: N of 9 prompt kinds covered (kind log on|off)`
- `bars: <kind> - proof failed, left alone`
- `bars: prompt kind seen: <name> (vt +0x...)` (once per kind while the toggle is on)
- `bars: <kind> bar 0x... kept at 0.73 (it would have drained to 0.70)` (once per bar)
