# cpVICE dev log (for Claude)

Newest first. One entry per working session or change set: date, what changed, files, how it was
verified, what is still unknown. Facts learned about the game go under "Learned" so they are not
re-researched.

---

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
