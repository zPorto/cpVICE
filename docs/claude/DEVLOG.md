# cpVICE dev log (for Claude)

Newest first. One entry per working session or change set: date, what changed, files, how it was
verified, what is still unknown. Facts learned about the game go under "Learned" so they are not
re-researched.

---

## 2026-12-29 - v1.3.1 released: player README in the zip, antivirus false alarms
User: Defender flagged the v1.3.0 zip (dll + exe) as "Trojan"; the zip carried the GitHub README.
- `docs/release/README.txt`: player guide EN / PT-BR / ES (install, use, controls, notes, antivirus steps, problems, uninstall).
- `scripts/package.ps1`: makes `build\cpVICE-vX.Y.Z-win64.zip` (dll, exe, guide as UTF-8 BOM + CRLF), fails on local
  paths in the binaries, optional signtool signing, prints SHA-256s.
- Updater no longer runs `tar.exe` hidden (`CREATE_NO_WINDOW` child + download + self-replace reads as a dropper).
  `injector/unzip.hpp`: in-memory zip reader (stored + deflate, CRC-32), only the exact root names dll / exe / README.txt.
- Version info: new `src/cpVICE.rc` for the DLL (had none), fuller fields in `injector/cpVICE.rc`. Launcher built with
  `/guard:cf /CETCOMPAT`.
Verified: full build; unzip.hpp against zips from Python (deflate 1/9, stored), .NET ZipArchive, Compress-Archive and
Windows tar, plus a corrupted copy (rejected); package.ps1 output; local Defender scan of build\ clean (the user had
allowed the earlier detection on this PC, so that says little). Not tested: a real in-launcher update with the new code.
Learned: the main triggers are injection (VirtualAllocEx/WriteProcessMemory/CreateRemoteThread) and the unsigned,
unknown hash; only signing and Microsoft false-positive submissions fix those.

## 2026-12-25 - v1.3.0 released
ATM third try failed in game (app closed by itself after 3.2 s, no crash in the log). Feature removed: `atm.cpp`, menu row,
strings, README, pictures. Findings and next steps stay in `docs/features/money.md`, "ATM screen".
`build.cmd`: `/d1trimfile` (no build folder paths in the DLL) and `/MP`. Before a release, search dll + exe for local paths, ASCII and UTF-16.
Never tested in game: mailbox sweep.

## 2026-12-25 - v1.3.0 round 4
User recorded a real ATM (worked, no crash) and wants one more try; if it fails, remove the feature completely and keep notes only.
- Learned: the game launches "atm" with entry 0xFD357DE8; we passed 0. Details in `docs/features/money.md`, "ATM screen".
- ATM back as its own file `money/atm.cpp` with that entry; closes when the player walks off. Recorder (`screen_trace.cpp`) deleted.
Verified: full build, byte proofs, menu pictures. Not tested in game: the ATM.
Open: does the screen show, and do deposits count without the ATM script. Steps for removal are in money.md.

## 2026-12-25 - v1.3.0 round 3
User: ATM showed nothing, then a real ATM crashed the game; keeping dirt through a repair works.
- Crash: null object in the script interpreter (title+0x3DE5770), 41 s after our bare launch of "atm". ATM feature removed.
- New Debug lab row "Record game screens" to learn how the game's own ATM starts. script.rpf is encrypted, no offline route.
Verified: full build, both byte proofs, README pictures redone. Not tested in game: the recorder row.
Open: is the crash ours? Using a real ATM in a session without the old launch answers it.

## 2026-12-25 - v1.3.0 round 2
User tested round 1: horn boost, repair, wash and Infinite health work. The log also shows the transfer working (244 left cash,
244 reached the bank). ATM failed at an ATM and away from one.
- ATM: wrong route (slide decks of app 0xA053BDA2). Now launches the UI app "atm" itself; details in `docs/features/money.md`.
  A failed open traces the active UI apps for 2 minutes.
- Menu: `src/ui/icons.cpp` maps menu ids to glyphs (add new sections there); title badge, section badges, sub-page icons.
  Descriptions 14 -> 17.5 px, key hints 12.5 -> 16 px in their own two-row panel.
- `menu_shots.exe <folder> [0|1|2]` picks the language. README pictures redone.
Verified: full build, the three new byte proofs, menu pages rendered in EN / PT-BR / ES. Not tested in game: ATM, mailbox sweep.
Open: does "atm" open without the game's own ATM interaction (log lines above tell).

## 2026-12-25 - v1.3.0 round 1
User list of 8: changelog window, repair without wash, ATM, transfer, stronger Infinite health, versions decided by
Claude + old releases renumbered, README art, horn boost for controllers.
- Renumbered on GitHub, history rewritten (dates and author kept): old v1.0.1 -> v1.1.0, old v1.1.0 -> v1.2.0, both
  rebuilt so the updater sees the right number. Originals + full history: `reference/release-backup-2026-12-25/`.
- `injector/main.cpp`: changelog window (`OpenNews`, `NewsLayout`, `AskUpdate`); `JsonString` unescapes. Preview:
  `cpVICE.exe --snapshot x.bmp --news <notes.md | release.json> --lang 0..2`.
- `money.cpp`: Transfer / mailbox sweep wait for each payment; ATM polls the screen and uses the real close.
- `player.cpp`: collision proof + `FallGuard`. `vehicle_tools.cpp`: dirt kept through a repair, full wash native.
  `core_features.cpp`: horn boost on L3.
- `tools/menu-shots/`: `run.cmd <folder>` draws every menu page without the game, `art.py <folder>` makes
  `assets/logo.svg` and `assets/readme/*.jpg`. Run both again before a release when the menu changed.
Verified: full build, byte proofs against the game file, window in 3 languages, a real update 0.0.1 -> 1.2.0 from GitHub.
Not tested in game: ATM, transfer, mailbox sweep, Infinite health, repair / wash, horn boost.
Learned: `cpVICE.exe` does not start from Git Bash ("Permission denied"); use PowerShell. The original 1.0.1 zip had its own
trilingual README.txt that is not in the repo. Deleting a tag turns its release into a draft: re-point the release first.
Open: does the ATM screen come up away from an ATM; which dirt layer the repair cleans (log line).

## 2026-12-24 (7) - v1.2.0 released
User test of round 6: the daily workouts and the level-up work; the ring count was wrong. New request: Never hungry.
- `stats.cpp`: 3 workouts fill the ring (was 5), learns both ways from real workouts; useless max-health log removed.
- Never hungry: `pl.hunger` (player.cpp) -> `stats::KeepFed` moves the last-meal entry (type 9) to now each game hour.
- Full build PASS. Not tested in game: Never hungry, the corrected ring count, Infinite nitro / Fit nitro kit (proofs ok).
Learned: levels raised by the trainer stick live; type 9 = last meal, type 8 = last rest. Table in `stats.md`.
Open (fitness, next session): workouts per ring at LVL 1-2 and for Lucia; ring still at 4 o'clock after the level-up;
max health after a trainer level-up; Focus points are owned by a script (writes revert), so no Focus credit.
Release: no `gh` here; GitHub REST API. Tag `vX.Y.Z`, asset `cpVICE-vX.Y.Z-win64.zip` with dll + exe at the zip root
(the launcher updater needs both), body = the CHANGELOG section.

## 2026-12-24 (6) - v1.2.0 round 6
User: the "+X%" message is not needed. Wanted: *Complete today's workouts* progresses and levels up like real
workouts, or warns when the level-up is not possible.
- `stats.cpp`: ring per stat (default 5 workouts, learns a smaller number), level-up on the credit that fills it, check
  after 4 s with a clear message (`CheckLevels`), row `stats.ring`, Lucia's LVL 5 readable (it made the data "not found").
- `debug/calltrace.cpp` removed (only served the "+X%" search); entries (1)-(5) below describe it.
Learned: levels written by the trainer survive save + restart; credits count for the game's own level-up. See `stats.md`.
Open: does the level-up stick live (`stats: ... check:` lines), does max health follow, workouts needed at LVL 1-2.

## 2026-12-24 (5) - v1.2.0 round 5 (NOT committed; waiting for the user's in-game test)
User test of round 4: the two set messages (0xA50E1864) were posted again without a fault; no "+X%". Ruled out.
- `lab.replay` and its code removed again.
- `calltrace.cpp`: keeps calls by new arguments instead of by rare native; 32 bytes behind every pointer; 6 s after.
Learned: what is ruled out is listed in `stats.md` ("+X%" section); do not check those again.
Open: "+X%" call still unknown.

## 2026-12-24 (4) - v1.2.0 round 4 (NOT committed; waiting for the user's in-game test)
User recording of a real set (`S+0x20` 40 -> 80, screenshot: "Treino de Força +14%"): no call carried 14 or a text.
- `calltrace.cpp`: saves whole script messages (type, size, bytes) and 32 bytes behind pointers of rare calls.
- New Debug lab row `lab.replay` *Repeat last workout message*: posts the set's messages again (experiment).
Learned:
- Native `0x9B712EB409038D31` (RVA 0x4465250; data, class, 0) posts a script message through
  `0x12CB120(u32 type, data, u16 size)`; type = `[[class+0x10]&~7]+0x18`, size = u16 `+0x70`. It ran twice in the
  whole session, both 47 ms before the change: best candidate for "+X%", not proven. `0xE220C2324E227F3C`
  (RVA 0x4465310) is the same sender, used all the time.
- 40 / 280 = 14.3 %, so the percentage may be progress added / progress needed (280 is a guess).
- UI event 0xD1 got (0, exercise, 154 then 184, 1) in two sets: not the percentage.
Open: message type and layout; then call it from `CompleteToday`.

## 2026-12-24 (3) - v1.2.0 round 3 (NOT committed; waiting for the user's in-game test)
User test of round 2 (log 15:35-15:40): `focus:` meter + tracking ready, drain held at 0; `vehfuel: tank 1 of 1
held full (49.267 -> 50.000)`; nitro proofs ok but the toggle was off (not tested). Call trace ran, but its
160-line cap cut off everything after the training change.
- Default menu key is Insert (`ui_internal.hpp`); saved keys are kept. Welcome toast (`ui::MenuKeyName`) and
  launcher (`MenuKeyName`, reads settings.ini) show the real key instead of a fixed "F8".
- Call trace: writes `calls.txt`, no line cap, 1 s before to 5 s after, UI event natives always kept.
Learned:
- UI event id = 0x94 + (type slot - 0x856A8F4) / 0x38. Native -> event -> listener map made for
  0x445F000..0x4470000; the "+X%" event is still not identified (see `stats.md`).

## 2026-12-24 (2) - v1.2.0 round 2 (NOT committed; waiting for the user's in-game test)
Request: make Unlimited fuel hold the real fuel value.
- `vehicle/vehicle_fuel.cpp` rewritten: holds level = capacity on every petrol tank record (component 0x12,
  count `+0xC4`, array `+0xC8`, stride 0x14, capacity +0, level +4). Found through the vehicle definition block
  with `fPetrolTankVolume` / `fPetrolConsumptionRate` and the engine update `0x49AC0`.
- Full build PASS, no warnings; the four proofs and the lookup target checked against the game file.
  DLL 4,455,424 B. Not tested in game.

## 2026-12-24 - v1.2.0 round 1 (NOT committed; waiting for the user's in-game test)
Request: Infinite focus (R3 + L3), infinite nitro, and the missing "+X%" message after the daily workouts.
Full build PASS, no warnings. All new proofs checked against the game file with a script. DLL 4,454,400 B,
exe 301,568 B. Nothing tested in game.

Done:
- `player/focus.cpp` (`pl.focus`): meter natives on slots 0/1 every tick + seven tracking drain floats held at 0.
- `vehicle/vehicle_nitro.cpp` (`veh.nitro`, `veh.nitro.fit`): infinite flag + refill; fit the kit.
- `debug/calltrace.cpp`: with Discover on, logs rare script native calls around each training change.
- Version 1.2.0, docs, README, CHANGELOG.

Learned:
- Component 0x12 `+0xA0/+0xA4/+0xA8` is the nitro tank (the engine update refills it), so the old `veh.fuel`
  never touched fuel. The petrol tanks are the array at `+0xC4/+0xC8` (see round 2 and `vehicle.md`).
- Focus tracking object, rate function and script native-call site: see `focus.md`, `debug_lab.md`.

Open:
- "+X%" message: NOT fixed. Needs a log of a real set with Discover on (`calls:` lines); map the handler RVA
  to its native, prove it, then call it from `CompleteToday`.

## 2026-12-23 (3) — v1.1.0 release
User test 5 and go-ahead: last test run; commit, push and publish v1.1.0 with a changelog of what works
(experimental items labelled, work in progress left out).

Done:
- HUD date without the year; separate *Date size* (`hud.datescale`); *Accent line* switch (`hud.clkbar`);
  default position 50 % / 1 % (closer to the top edge; saved settings keep the user's own values).
- Stats: Focus points rows (`stats.sec.focus`, `stats.fpts`, `stats.fadd`) hidden unless debug mode (work in
  progress); `stats.daily.d` says the circle moves but the level-up at its end does not happen.
- CHANGELOG v1.1.0 rewritten for the release (Focus points removed; workouts credit and the updater
  marked experimental). Test-5 script dump kept locally (not in the repo).

Open (next version):
- Focus points / workout level-up: decode the script store's operands (test-5 bytecode dump, kept locally)
  or narrow the script variables with a Discover session during real Focus / workout changes.

## 2026-12-23 (2) — v1.1.0 round 5 (NOT committed; waiting for the user's in-game test)
User test 4: the credit still shows no in-game "+X%" banner, the fitness app circle stays put (only
the done marks change); HUD clock/date work but are too small and sit under the game's money numbers.
Full build PASS, no warnings. DLL 4,426,752 B, exe 301,568 B (launcher unchanged this round).

Done:
- Stats: circle/level-up logic of round 4 removed (Learn, SessionsFor, stats_sessions.txt, gain/levelup/top
  toasts); `stats.daily` back to done-marks + S sessions with an honest description; Focus row texts say
  the value does not stick yet. Focus check: when the writer is the script interpreter store
  (rip game+0x3DE5520) `LogScriptContext` dumps bytecode around rsi, the thread context (rbp), its
  header [rbp+0x48] and program [[rbp+0x48]+8].
- HUD clock/date: Size 0.5-4x (default 1.6x, also scaled by screen height / 1080), Position across /
  down in % (default 50 % / 7 %, text aligns to the nearest side, clamped on screen), Backing plate
  (default on), drawn even when the player snapshot is invalid (map, phone, cutscenes).

Learned:
- Test 4 log: cardio credit 4 -> 5 + `S+0x28` 0 -> 1 + level event -> getter still old level. The Focus
  write watch caught `game+0x3DE5520` (4 x in 6 s, value 40): script VM `0x143DE2550` store op
  `[ptr + u8] = int` (value [sp-8], ptr [sp-0x10], u8 operand at [rsp+0x30]), ptr = S+8, off 0x30.
  VM: rbp = thread context, VM stack pointer at [rbp+0x90], rsi = bytecode, dispatch table 0x146553900
  indexed by (u16 op * 0x3315) & 0xFFFF; operands de-obfuscated with xor 0x146178EE0, pmullw by the
  word at 0x14615957C, pshufb 0x14615C660. S is the output of a game script: real progress lives in
  script variables (next: decode the load before the store, or narrow with Discover).

## 2026-12-23 — v1.1.0 round 4 (NOT committed; waiting for the user's in-game test)
User test 3: a Discover capture of a real Strength + Cardio + Focus session (with a Muscle level-up),
plus requests: HUD clock/date, launcher "close after loading", launcher "Update now and restart".
Full build PASS, no warnings. DLL 4,424,192 B, exe 301,568 B.

Done:
- Stats: workout credit now moves the level circle like the end of a real workout (sessions + 1;
  level-up via event + S level when sessions reach K; sessions/progress = 0) with toasts
  `stats.msg.gain` / `levelup` / `top`. K learned from game level-ups (`Learn`, stats_sessions.txt),
  default 5. Focus write: hardware write watch on S+0x38 for 6 s, check at 6.5 s logs writers and
  whether the training data moved; "Focus +N%" toast if it sticks.
- New `src/game/watch.{hpp,cpp}`: DR3 write watch on all threads (set from our own thread), VEH
  records rip + registers per distinct writer; `watch::Shutdown` at unload (dllmain). Lab: *Who
  writes it? (15 s)* on the picked address.
- Lab follow-up fixes: narrowing step now sets state 2 (it stayed 1 = "queued", so later changes were
  ignored); 10 slots; skip training +0x18/+0x3C; report lists ≤ 64 un-narrowed places.
- crash.txt: `g_probeDepth` (thread_local, common.hpp) set by mem::Read/Write; the crash VEH skips
  their access violations (test 3 had 24 harmless entries from the lab's memory search).
- HUD: *In-game clock*, *In-game date*, *Clock format* (24 h / 12 h). `world::ClockRead` reads the
  game clock (image+0xAB5CDC0, proof at RVA 0x5DCD46, same as stats), weekday by Sakamoto; drawn
  top-right, right-aligned with shadow and a thin pink bar; month/weekday names in 3 languages.
- Launcher: *Close this window after loading* (pref `closeafter`; closes 1.5 s after "Ready" for a load
  started by this launcher). Updater: TaskDialog *Update now and restart* / *What's new* / *Later*;
  zip from github.com/<repo>/releases/download/ only, SHA-256 vs GitHub's asset `digest` (BCrypt),
  unpacked with System32\tar.exe into %TEMP%\cpVICE-update, trainer unloaded first (25 s limit), files
  renamed to *.old and swapped (rollback on failure), relaunch with `--updated [--reload|--stale]`,
  *.old cleaned on the next start. Window 360 -> 392 px tall. Checked: `--snapshot`, and a console
  harness that ran API -> zip -> checksum -> tar -> swap (incl. an open file) -> cleanup against the
  live v1.0.0 release (all OK). Release zips must keep `cpVICE.dll` + `cpVICE.exe` at the root.

Open / for the next log:
- Credit: does the character screen follow (LVL / circle)? `stats: ... circle n of K` lines.
- Focus: `stats: watch: focus points written by game+0x...` -> read that code, find the real copy.
- Who writes it / follow-up narrowing in a new Discover session.
- Not reproduced: the game's own "+X%" banner (script UI); the trainer shows its own toast.

Learned:
- Test 3 capture: Strength set +23 to S+0x20 (x4 = session), Cardio step +8 to S+0x2C, Focus +2 to
  S+0x38 (once +8). Level-up Muscle 2 -> 3 (0-based) at session end with S+0x24 = 4: S+0x20/0x24 -> 0,
  S+0x0C 8 -> 12 (unknown; max health rose 170 -> 190 at the same moment). Credited sessions persist.
- Natives next to the level event (handlers 0x4463xxx) are thin event posters (jmp stubs 0x14447cXXX ->
  0x14333xxxx pool + ctor 0x14332DA60 + post 0x141158AD0); the level listener 0x1433162E0 is UI-only.
- Byte scan for code writing +0x1C/+0x28/+0x34/+0x38 together found no S writer (35 hits, unrelated).

## 2026-12-22 (3) — v1.1.0 round 3 (NOT committed; waiting for the user's in-game test)
User test of round 2: everything fine except (1) workout credit marks sessions done but the level
circle does not advance and no "+X%" notification appears; Focus "add points" does nothing; (2) the
Debug lab must be usable without memory-editor knowledge. Full build PASS, no warnings.

Done:
- Debug lab rewritten around one toggle `lab.auto` "Discover while I play": auto events (prompt
  start/end, damage/heal, vehicle in/out, wanted, training data change, user "Something happened!"),
  per-event change windows, rare/continuous value summaries, type guesses, known-field names, and a
  follow-up of training-data values through all memory (narrowed at each change, XOR-masked own
  copies, own allocations skipped) with pointer paths for the survivors. Scanner/picked/settings/
  sources moved to sub-page `lab.adv`. One worker thread with a job queue. Doc rewritten.
- Stats: Focus row greyed out until read (the `19 -> 10` write came from the row showing 0); each
  Focus write re-read after 2 s, logs and toasts `stats.msg.reverted` if the game put it back;
  `stats.daily.d` says it does not fill the level circle; `stats::Locate()` for the lab.

Open / for the next log:
- Ask the user for one Discover session: a real gym workout + a Focus activity (+ optionally a
  workout that levels up). Section 4 of the report should name the real Focus/progress storage.
- Then: write progress there, find what raises the "+X%" notification (likely the same script path).

Learned:
- Round-2 log: sessions credited 2->3->4 stuck; `S+0x38` writes 19->29 read back 19 (mirror).
  N "moved" a minute later (the needs objects get rebuilt).
- capture.txt of round 2 started after the workouts: no workout data in it. `training data +0x03C`
  rises ~once a minute (time-like), `+0x018` float 0 -> -30 -> -45.
- No native-code use of 0xE100 as an add (deadlines come from scripts). Character UI model builder
  `0x1410D5E10` (keys 0x9DCAFF51, 0xBCE54899, 0x5370CE85, 0x3FCF821A, per-skill level providers incl.
  a 4th skill 0x9C0E774C); fitness screens `0x145730D20` / `0x145730EF0` / `0x1457307E0`.
  Level-change listener `0x1433162E0` (event 0x94 {char@+0x10, skill@+0x14, level@+0x18}).
- Data-store values of the fitness keys read 0 outside the app (round-1 diagnostic log), so they
  are not a usable progress source.

## 2026-12-22 (2) — v1.1.0 round 2 (NOT committed; waiting for the user's in-game test)
Full build PASS, no warnings. Nothing tested in game yet. User rule: commit only after their test.

Done:
- Gym bar: the test log showed prompt kinds hold / hold indefinite / hold assist / rapid mash, never
  "hold with decay" (the only one hooked). New `player/activity_bars.cpp` (replaces breath_hold.cpp)
  wraps slot 7 of 9 prompt updates; a drop <= 0.2 of fill `+0x14` is undone. Driven by Unlimited
  stamina (user calls the gym bar "stamina"); breath row = underwater air only. Stamina native now
  every tick. Doc `docs/features/activity_bars.md`.
- Infinite health (`pl.health.inf`, player.cpp, mechanism `health::Refill` in player_extra.cpp):
  health -> max every tick, health state untouched (scripted knock-downs/deaths still happen).
- Stats: diagnostics (watch, dump, data-store keys, image-ref scan) removed; Focus independent:
  `stats.fpts` (live S+0x38, set) + `stats.fadd` (+10); daily = Strength + Cardio only.
- Debug lab `src/features/debug/lab.cpp` (tab `debug`, hidden unless debug mode, out of search):
  recorder with noise learning + marks + ranked summary, value scanner (known data / all memory,
  VirtualAlloc store), freeze, pointer finder (static + 2-level). Output `capture.txt`.
  `ent::Component(e,c,&size)` / `ent::ComponentCount(e)` added; `features/shared.hpp` holds the
  cross-file interfaces (qte, health, stats).
- Launcher: new icon from `scripts/make_icon.py` (sunset-sun mark, same as the menu logo), header
  draws it at 48 px on a radial glow with a gradient "cp" wordmark (`Layer`, `Glow`, `GradientText`).
  Checked with `cpVICE.exe --snapshot`.
- Size: weapon/item thumbnails PNG -> JPEG (loader falls back to .jpg): DLL 6.16 MB -> 4.37 MB.
  DLL link `/NOIMPLIB /NOEXP`.
- Cleanup: removed objdump-era tools (gd.sh, nat.sh, sig.sh, profile.js, hfilter.js), old build
  leftovers (build/check, v1.0.0 zip, .exp/.lib); `__pycache__` ignored. CHANGELOG user-facing only.

Open / for the next log:
- `bars: N of 9 prompt kinds covered`, `bars: <kind> bar ... kept at` in the gym. If the gym bar still
  drains, it is not a prompt fill: use the Debug lab (prompts + player components) in the gym.
- Infinite health: does it survive normal fights; `player: died while Infinite health was on`?
- Focus points row value matches the game? Does the Focus level move with points?

Learned:
- Prompt fill is `+0x14` for every kind (getter 0x47E810 / slot-4 getters read it). Slot 7 updates:
  hold 0x42D150 (E9 -> 0x42DCA0), hold indefinite 0x42D460, hold assist 0x22D9710, rapid mash
  0x22D9740, mash x3 0x22D8AF0, mash indefinite 0x22D8950, quick hold 0x22D7830, hold auto-fill
  0x22D7FE0, hold with decay 0x22D8350, target zone 0x22D9290 (step only).
- Stamina native 0x76405DE098A97F2F -> worker 0x5B7EF60 -> sets current = fraction * [comp+0x18]+0x38.
- RE env: `py -m venv <scratch>/venv` + `pip install pefile capstone numpy pillow`; objdump absent.

## 2026-12-22 — v1.1.0 work (NOT committed yet)
State: everything below is in the working tree; last full build PASS. Nothing tested in game yet.

Done:
- Daily activities: `stats.cpp` `CompleteToday` credits Strength/Cardio (deadline list) and Focus
  (+10 points, only together with a credited workout). "Max all" now sets levels only.
  Doc: `docs/features/stats.md`.
- Infinite breath in the gym: new `src/features/player/breath_hold.cpp` (HoldWithDecay update
  detour zeroes the drain while on; diagnostic detour logs prompt kinds). Underwater refill every
  100 ms. Doc: `docs/features/breath.md`.
- Launcher update check (`injector/main.cpp`): WinHTTP GET
  `api.github.com/repos/zPorto/cpVICE/releases/latest`, compares `tag_name` with `CPV_VERSION`,
  shows "Update vX" pill + Yes/No box, opens `html_url` (only if it starts with
  `https://github.com/zPorto/cpVICE/releases/`). Skipped in `--snapshot`. Tested against the live
  API with a harness (1.1.0 -> no offer, 0.9.0 -> offer).
- `src/core/version.hpp` single version source (1.1.0); `injector/cpVICE.rc` uses it.
- Repo cleanup: docs and comments rewritten to describe our own analysis; research-only tools
  and data tables moved out of the repo into git-ignored local folders. `CHANGELOG.md` created.

Open / to check with the user's next log:
- Does `stats.daily` show as done in the fitness app? Is +10 Focus right?
- Gym bar: look for `breath: hold bar ...` (fix active) or `breath: prompt kind seen: ...`
  (if the bar is a different prompt kind, hook that one instead).
- The v1.0.0 commit/release on GitHub predates the cleanup (history still has the old text).

Learned:
- Skills block S: Muscle progress/sessions +0x20/+0x24, Cardio +0x2C/+0x30, Focus points +0x38
  (+2 per action), levels +0x1C/+0x28/+0x34, `S+0x18` float hunger-like (meals raise it).
- Deadline list `[S+0x70]`: entries `{u32 time, u32 type}`; types: 0 cardio pending (+72 h),
  1 muscle pending, 2 muscle first rep (+12 h), 3 muscle done (+16 h), 4 cardio done (+16 h),
  9/10 meal (now / +1 h). Time = `GameNow()` in-game seconds; 16 h = 0xE100.
- Prompt behaviour HoldWithDecay: vtable RVA 0x61A5380, update slot 7 = RVA 0x22D8350,
  fill +0x14, rise +0x28, drain +0x2C. Shared prompt step RVA 0x42D5D0.
- Air native 0x16CA1E254AE061BD writes only `ped+0x5F14` (not gym bars).

## v1.0.0 released (before 2026-12-22)
First commit `32ab7fc`, pushed to github.com/zPorto/cpVICE, release v1.0.0 with a ZIP (DLL,
launcher, README in EN/PT/ES). Feature notes for everything in v1.0.0 are in `docs/features/`.
