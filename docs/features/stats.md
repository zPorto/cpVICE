# Stats & daily activities (Player > Character > Stats & daily activities) — EXPERIMENTAL

Source: `src/features/player/stats.cpp`, group `PlayerStats` (order 8), page `pl.x.stats`.
Built from a static reading of the game (1.0.2.1) and from in-game logs of real workouts.
**Level and workout writes land in the save file the next time the game saves.**

## Rows

| id | what it does | status |
|---|---|---|
| `stats.muscle` / `stats.cardio` / `stats.focus` | Int rows `LVL 1..4`: show the game's level for the character you play, Left/Right or typing sets it. | experimental, worked in test 1 |
| `stats.max` | All three at LVL 4 for Jason and Lucia (levels only since v1.1.0). | experimental |
| `stats.status` | First row: `Jason · ready / searching... / not found / not looked up yet`. | - |
| `stats.daily` | Does today's Strength and Cardio workouts: done mark, one workout more in the level ring, and the level-up when the ring is full. Once per in-game day. | worked in game 2026-12-24, level-up included (Jason) |
| `stats.ring` | Workouts in the ring / workouts that fill it, Muscle · Cardio (`2/3 · MAX`). | v1.2.0; the number 3 is from the last test, the corrected row is not tested |
| `stats.fpts` | **Debug mode only since v1.1.0 (work in progress).** Focus points of the character you play (`S+0x38`): live value (greyed out until read), Left/Right ±10, typing sets 0..100000. Checked 6 s after a write, with a hardware write watch meanwhile. | write reverts (a game script rewrites it, test 4) |
| `stats.fadd` | **Debug mode only.** Adds 10 Focus points. Same check; "Focus +10%" toast when it sticks. | write reverts in game |

The diagnostic watch / dump rows were removed in v1.1.0 (the daily credit was confirmed in game);
the Debug lab (`docs/features/debug_lab.md`, source "Training data") replaces them.

## Level ring and level-up (v1.2.0)
Rules, from our logs and from what players report about the game:
- A workout is a fixed amount of work. Weight, hunger and tiredness change how much one **set** gives (seen: 23, 30
  and 40 points), so how many sets a workout takes, not what a finished workout is worth. One credit = one workout.
- Strength and Cardio each have their own window, one workout at a time. If windows are missed the game takes progress
  or a level away. Focus has no window and never drops.
- Four levels; a story mission can take Lucia's Strength to 5. The trainer accepts 5 when reading and never lowers it
  with *Max all* (the Muscle row itself only goes to 4 and shows a 5 as 4).

Evidence that `S` counts: the watched level-up (test 3) came at the 5th stored workout, 2 of them trainer credits. Levels set by the rows were still there after a restart (4/4/4 for both characters, 2026-12-24).
A credit that fills the ring does what the game did then: level + 1, workouts 0, progress 0, level event.
`CheckLevels` looks again 4 s later: level kept and reported -> "now LVL n"; kept but not reported -> "save and load";
put back -> the ring returns to one short of full, and the player is told to finish one real workout or use the level row.

**The ring holds 3 workouts** (test 6, 2026-12-24, Jason, Muscle and Cardio at LVL 3, build that still assumed 5):

| credit | sessions | game's ring | level |
|---|---|---|---|
| 1 | 2 -> 3 | full | 3 |
| 2 | 3 -> 4 | 4 o'clock (one third) | 3 |
| 3 | 4 -> 0, level + 1 | still 4 o'clock | 4, kept and reported by the game 4 s later |

One third at 4 workouts and full at 3 = the ring shows workouts modulo 3. The 5 of test 3 was only an upper limit. The
trainer now raises the level on the credit that makes 3.

**Limits and open questions**
- Only LVL 3 was measured; 3 is used for every level. Real workouts correct it both ways (fewer: the game levels up
  earlier; more: a real workout leaves the level alone at a full ring), kept in `stats_workouts.txt`, 2 to 6.
- Why the ring stayed at 4 o'clock after the level-up although sessions were 0: unknown (old picture in the app, or the
  ring has its own copy). To check: the ring after a level-up, after closing the app and after save + load.
- At the level-up in test 3 the game also set `S+0x0C` 8 -> 12 and max health 170 -> 190. Not written by the trainer;
  `S+0x0C` was already 12 in test 6. Whether max health follows a trainer level-up is unknown.
- `S+0x18` (float; workouts lower it, meals raise it, 0 after sleep) looks like a calorie balance. Not used.
- Test 4 read the old level right after a write. That was read in the same tick; the new check waits.
- Focus: points are rewritten by a script, so there is no Focus credit. Workaround: the Focus level row.
- The "+X%" message is not shown; the trainer shows its own. Its call was searched for and not found (ruled out: events
  0x94, 0x95, 0xD1, script message 0xA50E1864, native `0x17CA47EA4F65C03E`).

## Never hungry (v1.2.0, `pl.hunger`, row in Player > Survival, mechanism `KeepFed` here)
**Status:** experimental, not tested in game. The list entry was seen in game (eating writes type 9 = now).
- Mechanism: the deadline list holds the time of each character's last meal (type 9) and last rest (type 8). While the
  toggle is on, once a second, for Jason and Lucia: if the newest type-9 entry is an in-game hour old or more, its time
  is set to now. Nothing is added, removed or patched. Written only while the data matches the levels the game reports.
- Expect: "Hungry" goes away within a second or so (the screen may need reopening) and does not come back; food still
  works. Off: hunger returns after the usual time.
- Risk: low. The meal time is saved with the game. If a character has no meal entry yet, nothing happens until they
  eat once. The first use may search memory in the background.
- Log lines: `stats: Jason last ate 9.3 game hours ago, set to now (...), renewal 1` (first 3, then every 20th),
  `... - the game had moved it back`, `never hungry - the game has no last meal noted yet, waiting`,
  `never hungry - list not recognised, nothing changed`, `never hungry - training data no longer matches the game, looking again`.
- Same idea for tiredness: type 8. Not built.

## v1.1.0 test 5 (last before the v1.1.0 release)
- Credit: the fitness app circle advanced with each credit, but when it reached the end no level-up
  happened; no in-game "+X%" banner for any credit. Muscle sessions went 2 -> 3, then read 2 again
  before the next credit (a script resets/owns it).
- Focus 40 -> 50 reverted again by `game+0x3DE5520` (5 x); `LogScriptContext` dumped the bytecode
  around rsi `0x1D66A243F9`, thread context `0x137552E90` and header `[ctx+0x48] = 0x13528EEE8`
  (`[header+8]` was 0, so the program pointer is elsewhere in the header; header +0x28 holds
  0x13528EF10, +0x30 0x2A00/0x830, +0x38 0x4A9B27B8 = probably the script name hash). Kept in the
  user's log of 2026-12-23 01:33; operand decoding still to do.
- The Discover session of this test saw no training-data change (no follow-up data).

## v1.1.0 test 4 findings: the training data is a script's output
- Credit with the circle logic: Cardio went 4 -> 5 sessions, `S+0x28` written 0 -> 1 and the level
  event raised, but the game's level getter still read the old level ("THE GAME DID NOT FOLLOW"),
  the fitness app circle did not move and no banner appeared. Circle logic removed again.
- Focus write 40 -> 50: the hardware write watch caught `game+0x3DE5520` writing 40 back 4 times in
  6 s. Code before it: `mov ecx,[rax-8]; mov rdx,[rax-0x10]; add rax,-0x10; mov [rdx+r8],ecx` =
  the **script interpreter** (`0x143DE2550`, dispatch `jmp [0x146553900 + ((op*0x3315)&0xFFFF)*8]`,
  VM stack top at `[rbp+0x90]`, bytecode pointer rsi) executing a "store int at [ptr + u8]" with
  ptr = `S+8`, offset 0x30. So a game script holds the real Focus points (and very likely the
  workout progress and the level circle) in its own variables and writes them into `S`.
- Next: the Focus check now logs the script context when that store writes (`stats: script ...`
  lines: bytecode around rsi, thread context, program header and object) so the instruction that
  loaded the value - and thus the script variable - can be decoded; a Discover session during a
  Focus activity and a workout should also narrow the script variables (fixed follow-up).

## v1.1.0 test 3 findings (Debug lab capture of a real Strength + Cardio + Focus session)
- Strength: each set added 23 to `S+0x20` (23 -> 46 -> 69; the user marked the game's "+X%"
  notification right after each). The 4th set ended the session: `S+0x1C` 2 -> 3 (LVL 3 -> 4),
  `S+0x20` 69 -> 0, `S+0x24` 4 -> 0, `S+0x0C` 8 -> 12, max health 170 -> 190 at the same moment.
  The 4 sessions came from 2 real + 2 trainer credits (test 2): **credited sessions stay**, and the
  game checks for the level-up only when a real workout ends. That is the "stuck at the end" circle.
- Cardio: steps added 8 to `S+0x2C` (0 -> 8 -> 16 -> 24), "+2%" on screen.
- Focus: `S+0x38` rose 22 -> 24 -> ... -> 32 (+2 per action, "+2%"), then 32 -> 40. Focus level stayed 0.
- Reading: the circle is sessions / sessions needed (5 for Muscle LVL 3 -> 4), one session = 100 / 5
  = 20 %; the "+5%" of one set is 23 / 5 ≈ 4.6. Focus points read as percent of the Focus circle.
- The follow-up did not narrow the copies (lab bug, fixed) and never reached Focus (slots taken by
  the energy float and the minute counter, now skipped).

## v1.1.0 test 2 findings
- Sessions credited (`S+0x24`/`+0x30` 2 -> 3 -> 4) and the app showed the sessions done, but the
  level circle stayed "at the end" and no level-up / "+X%" notification came: the level progress
  and its notification are done by the game's scripts when a real workout ends, not by the block.
- Focus points: `19 -> 29` written twice, read back as 19 each time: `S+0x38` is a mirror the game
  refreshes from its own copy. (The first write `19 -> 10` came from the row showing 0 before the
  value was read: fixed, the row is greyed out until then.)
- Static search: the 16 h constant (0xE100) is not used by native code to add deadlines, and the
  fitness screen keys are UI subscribers (`0x1410D5E10`, `0x145730D20`, `0x145730EF0`; level-change
  listener `0x1433162E0` on event 0x94 picks sub-key `0x6A2101EE`/`0xBC5BFE69`, probably level up/down).
- (Superseded by test 3 for the circle; the Focus revert is still open.)

## What a real workout changes (user log, v1.0.0 watch)
Skills block `S` of the character, deadline list entries `{u32 time, u32 type}`, time = `GameNow()`
(in-game seconds):
- **Strength** first rep: a type-2 entry at now+12 h. Completion: `S+0x20` (progress) 60 -> 0,
  `S+0x24` (sessions) 0 -> 1, the pending type-1 entry removed, a type-3 entry added (~now+16 h).
- **Cardio** start: a type-0 entry at now+72 h. Completion: `S+0x2C` 20 -> 0, `S+0x30` 0 -> 1,
  the type-0 entry replaced by type 4 at now+16 h.
- **Focus**: `S+0x38` rose 9 -> 19 in steps of 2 during one session; no completion entry was seen.
- Eating: type 9 at now, type 10 at now+1 h; `S+0x18` is a float that workouts lower and meals raise
  (not touched by the trainer).

## Mechanism

### Proven against game bytes
- **Level getter** RVA `0x2ACABB0` `int(u32 charHash, u32 skillHash)` — the UI data-store query
  `{0x29BF0DEE, skill, char}`; the `mov rcx,[rip]` at +0x20 must point at `image+0xA922F98`.
- **Level event** native `0xEBAF6C9480F85AE3 (charHash, skillHash, level0)`. Only scripts call it,
  so workouts are credited by script bytecode, not by a native we can call. No native writes the
  UI data store directly (all 6,818 handlers checked two calls deep).
- **Clock** `image+0xAB5CDC0` (`+4 day, +8 month, +0xC year, +0x10 h, +0x14 m, +0x18 s`), proven by
  the game's read at RVA `0x5DCD46`. Counts in-game time from the start; the deadlines use it too.
- **UI data store** `[image+0xA922F98]`: int read RVA `0xC3E770`, key translate RVA `0x19BBB0`,
  provider lookup RVA `0x5059FD0` (providers answer `getInt` via vtable +0x68). Not used since v1.1.0.

### Layout (inferred, guarded at run time)
Needs object `N` (0xA0 bytes, Jason/Lucia adjacent): `+0x0C` char id, `+0x14` char hash, `+0x50`
-> skills block `S`: levels Muscle `+0x1C`, Cardio `+0x28`, Focus `+0x34`; Muscle progress/sessions
`+0x20/+0x24`, Cardio `+0x2C/+0x30`, Focus points `+0x38`. Deadline list `X=[S+0x70]`, `Z=[X+8]`,
count `[X+0x10]`, capacity `[Z+8]`, entry size `[Z+0x10]` (must be 8), entries at `Z+0x28`.

### Finding N
1. Remembered address (`%LOCALAPPDATA%\cpVICE\stats_needs.txt`), re-verified (ids, pointers, and
   all three levels equal to the game getter). Tried once per character as soon as you play, so
   the Focus points row shows the real value without a search.
2. Next to the other character (±0xA0 steps).
3. Memory search in place, private read/write regions only, nearest to the last known address first.

### Complete today's activities (`CompleteToday`)
For Strength (pending type 1, done type 3) and Cardio (pending type 0, done type 4):
1. If a done-type entry exists with time > now, the skill is already done today: skip.
2. Remove every pending-type entry (later entries shift down).
3. Refresh the expired done entry in place, or append one, at now + 0xE100 (16 in-game hours).
4. Progress = 0, workouts += 1 (0 and level + 1 when that fills the ring), write the list back and the count.
The list is sanity-checked (entry size 8, count ≤ capacity, ≤ 63) before any write.

(The ring step of test 3 was removed after test 4 and is back in v1.2.0 with a delayed check, see above.)

### Focus points (`SetFocus`)
Focus has no daily entry and no limit (the v1.0.0 watch saw `S+0x38` rise by 2 per Focus action,
9 -> 19 in one session). The row writes the typed value; the action adds 10. Clamped 0..100000.
Right after the write, a hardware write watch (`watch::Start`, DR3) runs on `S+0x38` for 6 s. At
6.5 s the value is checked: kept -> toast `stats.msg.fgain` (+points %); reverted -> toast
`stats.msg.reverted` and the log names the training data (same or moved) and every game instruction
that wrote the value, with its registers. When the writer is the script interpreter's store
(`game+0x3DE5520`), the script context is dumped too (`LogScriptContext`).

## What to expect
- Pressing *Complete today's workouts* marks both done for 16 in-game hours and shows, per stat, "workout done, n of 5",
  "the next workout raises the level", or about 4 s later "is now LVL n". Pressing again the same day shows "already done".
- Focus points: the row shows the same number as before a session; after *Add a Focus session* it
  is 10 higher if the game keeps it ("Focus +10%"), otherwise "The game put its own Focus points
  back" and the log has `stats: watch:` lines.
- The fitness app may need to be reopened (or a short wait) to redraw.

## Risks
- **Save effects**: counters and list entries are saved by the next save. Back up your save.
- Focus points: +10 = one watched session; the threshold for each Focus level is not mapped, so a
  very large value may or may not raise the level at the next session.
- The Focus write watch suspends each game thread for a moment to set a CPU debug register (6 s).
- If the game later checks rules we do not know (e.g. the list order), the app could show odd states.
- Wrong object: guarded by ids + three matching levels. Lucia is detected by model `0xE472B687`.

## Log lines (`%LOCALAPPDATA%\cpVICE\log.txt`)
- `stats: proofs ok (...)`, `stats: data-store readers ok/ok/ok`
- `stats: Jason training data at the remembered address 0x...` / `... next to Lucia at 0x...`
- `stats: memory search done in N ms (...)`
- `stats: Jason muscle session credited: sessions a -> b, n pending entries removed, done-today entry until t (list x -> y, now t)`
- `stats: Jason focus points a -> b at 0x... (watching for 6 s who writes it)`, then
  `stats: Jason focus points still b after 6 s` or
  `stats: Jason focus points now a (wrote b, was a); training data same|MOVED (0x... -> 0x...), old place holds v`
- `stats: watch: focus points written by game+0xRVA (n x, value v) rax=... | code before: ...` /
  `stats: watch: nothing wrote the focus points while watched`
- `stats: script store: thread context 0x..., bytecode at 0x..., game image 0x...`, then
  `stats: script bytecode|thread|header|program 0x...+OFF: <32 hex bytes>` lines
- `stats: Jason muscle ring full (5 of 5) - level up`, then
  `stats: Jason muscle check: wanted LVL n, training data LVL n, game reports LVL n, S+0xC v, max health h`
- `stats: the game raised muscle to LVL n after m workouts (assumed 5)`
- `stats: Jason cardio already done today (entry runs until t, now t) - not credited again`
- `stats: watch Jason S+0x20 ... -> ...`, `stats: watch Jason deadlines a -> b`

## Not ported
| id | reason |
|---|---|
| stat.body.* / stat.skill.lock / stat.needs.* / stat.criminal.* | Not mapped. |
| Max Health/Stamina/Focus bar capacity | Separate attribute route, not ported. |
