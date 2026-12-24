# Debug lab (Settings > Debug mode, main page > Debug lab)

Source: `src/features/debug/lab.cpp`, group `DebugLab` (order 90), tab `debug` (hidden unless
debug mode is on; its rows are left out of the search too). Output:
`%LOCALAPPDATA%\cpVICE\capture.txt` (appended, flushed every second; "Clear report file" empties it).
Reads only, except *Freeze value* (and *Who writes it?*, which sets a CPU debug register). Nothing runs until a row is used; idle cost is one check per tick.

## Discover while I play (one toggle)
For someone who knows nothing about memory editors: turn it on, play normally, turn it off, send
`capture.txt` + `log.txt`.

While on, every *Sample every* ms (default 100) it reads the game data the trainer already reaches:

| block name in the report | what | size |
|---|---|---|
| `player +0xOFF` | local player entity | 0x800 |
| `player comp 0xNN +0xOFF` | `ent::Component(player, 0xNN)` | stride, ≤ 0x1000 |
| `vehicle ...` | the vehicle you sit in and its components | same |
| `health values` / `health record` | `health::Values()` (+0x38 max, +0x40 health) / `Record()` (+0xA8 state) | 0x80 / 0xC0 |
| `training data` | `stats::SkillsBlock()` (looked up at start if needed, `stats::Locate`) | 0x80 |
| `prompt <kind> vt+0xRVA` | live hold / mash prompt behaviours (`qte::Trace`) | 0x80 |
| `picked` | the scanner's picked address | 0x40 |

- **Background learning**: the first 3 s mark values that change on their own; never reported.
- **Events, found automatically**: button prompt started / ended (with its kind), took damage /
  healed, got in / out of a vehicle, wanted level change, training data change (named field and
  values). *Something happened!* adds a user event (bind a key with F11 on the row).
- **Follow-up of training values**: when a training-data field changes to V, a worker searches all
  writable memory for V (as int and as the same number in float); each later change keeps only the
  places that changed the same way (1.5 s after the change, so the game's other copies catch up).
  Too common values (> 1,048,576 places) wait for a rarer value. Up to 10 fields; the energy float
  (`+0x18`) and the minute counter (`+0x3C`) are not followed. Our own copies are stored XOR-masked
  and our allocations are skipped, so they are never found. (Fixed after test 3: a narrowing step
  left the field in "job queued" state, so later changes were ignored and the report said "not
  narrowed yet".)
- **Report** (written when turned off; the copies part comes a few seconds later from the worker):
  1. Events, each with the non-continuous changes from 0.5 s before to 3 s after.
  2. Rare values (changed ≤ 40 times): count, type guess (int/float), distinct values in order.
  3. Continuous values (> 40 changes): count and range.
  4. Game copies of the training values: values followed, places left (address, int/float, owning
     allocation + offset; also listed before any narrowing when 64 or fewer) and, for up to 2 places
     each (6 total), fixed paths from the game image
     (`STATIC [image+X] + B`, `PATH [[image+X] + A] + B`) or the nearest heap holders.
  Known fields are named (`training data +0x038 = Focus points`, `health values +0x40 = health`...).
- The raw stream above the report keeps the per-change lines (≤ 200 a second) and `discover:` lines
  from the follow-up (`... found in N places`, `... N of M places followed`).

## Advanced tools (sub-page)
- **Value scanner**: type (4-byte integer, float, byte), scope (known game data = all the blocks
  above; all game memory = every committed read/write region except guard, uncached /
  write-combined, file-mapped memory, our module and our allocations). First scan: exact or unknown
  (known data only). Next: equals, changed, unchanged, increased, decreased. Float "equals": whole
  numbers ±0.5, others ±0.005. Up to 4,000,000 results. *Show results*: first 300 with live value
  and location; Enter picks one.
- **Picked address**: live value; *Freeze value* (writes the value every tick until off); *Find
  pointers to it* (same path search as the report); *Who writes it? (15 s)*: a hardware write watch
  (`src/game/watch.cpp`, debug register DR3 on every game thread that exists when it starts, set
  from a thread of ours so the script thread is covered too). Each distinct writing instruction is
  written to capture.txt with its image RVA, how often it wrote, the value, all registers and the
  16 code bytes before it (data watches trap after the write). One watch at a time, shared with the
  Stats Focus check; cleared after 15 s and at unload.
- **Recorder settings** (*Ignore background changes*, *Sample every*) and **What to watch**
  (sources on/off, all on by default).
- All scanner and follow-up jobs share one worker thread (queue); rows that start a job are greyed
  out while it works. A new Discover session waits until the last report is written.

## How to use it for a new feature
1. Settings > Debug mode on. Debug lab > *Discover while I play* on.
2. Play: do the thing you want the trainer to learn (a workout, a purchase, a mission step), ideally
   2-3 times. Press *Something happened!* when the game shows something the trainer cannot see.
3. Turn it off, wait for "Report ready", send `capture.txt` and `log.txt`.

## Status
- Discover: worked in game (v1.1.0 test 3, 10.5 min, 91 events): prompts, healing, training data
  changes and the user's marks were all caught, and the workout level-up was visible in it. The
  follow-up narrowing bug above is fixed but not re-tested.
- *Who writes it?*: built, not tested in game. Expect `who writes 0x...: N instruction(s)` and one
  `game+0x... (n x, value v) rax=...` line per writer.


## Risks
- Freeze writes game memory; a wrong pick can crash the game. Turn it off before saving.
- Whole-memory searches read every writable byte of the game (several GB on a big save): a few
  seconds of extra CPU on another thread per search; the game keeps running. Follow-up lists use up
  to 8 MB each (10 max), freed after the report. Memory freed by the game during a search is skipped;
  those faults are expected and no longer listed in crash.txt.
- *Who writes it?* briefly suspends each game thread to set the debug register. A game that checks
  debug registers could react; none seen. Threads started during the 15 s are not watched.

## Capture lines
- `==== discover started (cpVICE x, game image 0x..., sample every N ms) ====`
- `==== EVENT n: <what> ====`
- `<block> +0xOFF  OLD -> NEW  (int / float -> int / float)`
- `discover: <field> = V found in N places (T ms)`, `discover: <field> -> V: N of M places followed`,
  `... too common to follow yet`, `... no place followed - searching again`
- `==================== REPORT ====================` ... `END OF REPORT`
- `scan: first scan ... - N results (T ms)`, `pointers: looking for paths to 0x... (...)`
- `freeze: 0x... held at ...` / `freeze: released`
- `who writes 0x... : watching for 15 s`, `who writes 0x... (...): N instruction(s) in 15 s`,
  `  game+0xRVA (n x, value v) rax=... | code before: ..`
- log.txt: `watch: watching 0x... for writes on N threads for T ms`
