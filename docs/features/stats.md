# Stats & daily activities (Player > Character > Stats & daily activities) — EXPERIMENTAL

Source: `src/features/player/stats.cpp`, group `PlayerStats` (order 8), page `pl.x.stats`.
Built from the reference's "skills" module plus a static reading of the game (1.0.2.1).
**Level and workout writes land in the save file the next time the game saves.**

## Rows

| id | what it does | status |
|---|---|---|
| `stats.muscle` / `stats.cardio` / `stats.focus` | Int rows `LVL 1..4`: show the game's level for the character you play, Left/Right or typing sets it. | experimental, worked in test 1 (search was slow) |
| `stats.max` | All three at LVL 4 for Jason and Lucia + their workout timers reset. | experimental |
| `stats.daily` | Resets today's workout timers (reference "reset decay") and adds a fresh deadline when none exists. **Does not yet fill the fitness app's training windows** (test 1). | experimental, incomplete |
| `stats.watch` | Diagnostic toggle (reads only): logs every change in the training data and the fitness-app data-store values, once a second. | diagnostic |
| `stats.dump` | Diagnostic action (reads only): one full dump to the log. | diagnostic |
| `stats.status` | `Jason · ready / searching... / not found / not looked up yet`. | - |

## In-game test 1 (user log)
- Search: 104 s over 16.8 GB, found Jason at `0x174BE8E50`, Lucia at `0x174BE8DB0` (0xA0 apart),
  levels 2/0/0 matched the game getter.
- `stats.daily`: "0 deadlines moved" for all three skills (the list held no type 3/4 entries), and
  the fitness app did not change. Conclusion: the reference's decay reset is not what fills the
  training windows.

## Mechanism

### Proven against game bytes
- **Level getter** RVA `0x2ACABB0` `int(u32 charHash, u32 skillHash)` — the UI data-store query
  `{0x29BF0DEE, skill, char}`; the `mov rcx,[rip]` at +0x20 must point at `image+0xA922F98`.
- **Level event** native `0xEBAF6C9480F85AE3 (charHash, skillHash, level0)`; handler E8 at +0x2A ->
  E9 thunk -> raiser `0x143336210`. Only scripts call it (no C++ caller in the game), so workouts
  are scripted: the game's own "credit a workout" logic lives in script bytecode, not in a native we
  can call. No native in the game writes the UI data store directly (checked all 6,818 handlers two
  calls deep).
- **Clock** `image+0xAB5CDC0` (`+4 day, +8 month, +0xC year, +0x10 h, +0x14 m, +0x18 s`), proven by
  the game's read at RVA `0x5DCD46`. In test 1 it read as ~day 3 of 1970 (unix 291521), i.e. it
  counts in-game days from the start, which is what the deadlines use too.
- **UI data store** `[image+0xA922F98]` (used read-only for diagnostics): generic int read RVA
  `0xC3E770 (Key*)` (proof incl. the root reference at +0x19), key translate RVA `0x19BBB0`
  (resolves the "current character" placeholder `0xD609028B` from store+0x64), provider lookup
  RVA `0x5059FD0` (E9 -> body proof). Providers answer `getInt` through vtable +0x68.
- **Fitness/character screen keys** (from the game's screen builders `0x145730600..0x145730FC0`
  and `0x1410D5F40`): `{0x53CCC733, Muscle|Cardio}`, `{0x69EEA188,0}`,
  `{0x2984A514, Muscle|0x351391B1|0x9C5EE034}`, `{0x53F5B035|0xDEF0D42F, 0|0xD94AFE36|0x650F93D8|Focus}`,
  `{0x4E653980}`, `{0x2DBA991C}`, `{0xD70BB3FC}`, `{0x523F038C,0x785B43AA}`, `{0x86C74BD6}`,
  `{0xFB3E1DAE, 0x6F0783F5|0xA49E591C|0x34D90761}`, `{0x5E3A0C18}`, `{0xAB0E57F4}`, `{0x257DB572}`.
  Which of these is the "training window" is not known yet: the dump/watch logs them all with their
  provider vtable RVA, which tells us where each value is stored (next step).

### From the reference (layout, not byte-provable)
Needs object `N` (0xA0 bytes, Jason/Lucia adjacent): `+0x0C` char id, `+0x14` char hash, `+0x50`
-> skills block `S`: levels Muscle `+0x1C`, Cardio `+0x28`, Focus `+0x34`; counters Muscle
`+0x20,+0x24`, Cardio `+0x2C,+0x30`, Focus `+0x38`; deadline list `X=[S+0x70]`, `Z=[X+8]`, count
`[X+0x10]`, entries `{u32 time, u32 type}` at `Z+0x28` (types 3 Muscle, 4 Cardio, 6 Muscle
follow-up).

### Finding N (fixed after test 1)
1. Remembered address (`%LOCALAPPDATA%\cpVICE\stats_needs.txt`), re-verified (ids, pointers, and
   all three levels equal to the game getter).
2. Next to the other character (±0xA0 steps).
3. Memory search, now in place (no copying), read/write private regions only, **nearest to the last
   known address first** (default hint `0x174BE8E50` from test 1), stopping as soon as both are
   verified. After a hit, the game image is scanned for pointers near N and logged as candidates for
   a fixed pointer path.

### Set level / daily
Set level: write `S+off`, raise the level event, read back. Daily: zero the counters, move the last
type-3/4 deadline to now + 16 h (zero type 6 for Muscle) and — new — if no deadline of that type
exists, insert one (time-ordered) and bump the count. A full dump is written to the log right before.

## What to expect
- First use per session: usually instant (remembered address) or a short search; the log shows the
  time and how many regions were read.
- Levels: as in test 1 (worked).
- `stats.daily`: the workout counters reset and Muscle/Cardio get a deadline 16 in-game hours out.
  The fitness app's windows may still not fill. **Please run the watch test below.**

### Watch test (what the next version needs)
1. Player > Character > Stats & daily activities > *Watch training data* ON.
2. Do one short activity of each kind if you can: gym weights (Muscle), run / punching bag
   (Cardio), basketball / fishing (Focus). Note roughly when each finished and when the app ring
   filled.
3. Press *Write training data to log*, then send `log.txt`.
The `stats: watch ...` lines show exactly which field/key the game changes when a window fills; the
`provider ... vt +0x... get +0x...` lines show where each fitness-app value is read from.

## Risks
- **Save effects**: levels, counters and (new) an inserted deadline entry are saved by the next
  save. Back up your save. The inserted entry is the riskiest write: if the list has rules we do
  not know (sorted differently, fixed slots), the game could react oddly; it is only added when no
  entry of that type exists.
- Wrong object: guarded by ids + three matching levels.
- The memory search only reads; it stops at unload.
- Data-store reads call game code on the script thread (SEH-guarded); a missing proof only turns
  those log lines off.
- Lucia is detected by model `0xE472B687`, everyone else counts as Jason.

## Log lines (`%LOCALAPPDATA%\cpVICE\log.txt`)
- `stats: proofs ok (...)`, `stats: data-store readers ok/ok/ok`
- `stats: Jason training data at the remembered address 0x...` / `... next to Lucia at 0x...`
- `stats: memory search done in N ms (a of b regions, M MB, K id hits, hint 0x...)`
- `stats: image ref +0xRVA -> 0x... (needs +delta)` and `stats: n image refs near the training data`
- `stats: ---- dump for Jason ...`, `stats: N +00: ...`, `stats: S +00: ...`, `stats: deadlines (n):`,
  `stats: ds {type,sub,char} = v  provider 0x... vt +0x... get +0x...`
- `stats: watch Jason S+0x20 ... -> ...`, `stats: watch ds {...} a -> b`, `stats: watch Jason deadlines a -> b`
- `stats: Jason muscle save level x -> y (LVL n/4), event raised, game now reads LVL n`
- `stats: Jason muscle - no deadline of type 3, added one at slot i (time t)`
- `stats: Jason cardio workout marked done (n deadline changes, now t)`

## Not ported
| id | reason |
|---|---|
| fitness windows (real crediting) | Crediting is done by game scripts (the level event has no C++ caller); needs the watch-test data to find the stored value(s). |
| stat.body.* / stat.skill.lock / stat.needs.* / stat.criminal.* / up.* | Not mapped (see earlier notes). |
| Max Health/Stamina/Focus bar capacity | Separate attribute route, not ported. |
