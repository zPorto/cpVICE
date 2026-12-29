# Changelog

## v1.3.1 (2026-12-29)

### Changed
- **New guide in the download**: the zip's README.txt is now a short player guide in English, Portuguese and Spanish
  (install, controls, important notes, what to do if your antivirus flags the trainer).
- **Updater**: the launcher now unpacks updates itself instead of using a Windows tool in the background, and both
  files carry full version details. This should mean fewer false antivirus alarms.

## v1.3.0 (2026-12-25)

### New
- **See what's new before you update**: when the launcher finds a new version, it now opens a window with
  that version's changelog, next to *Update now and restart*.

### Changed
- **Easier to find your way**: every page, section and sub-page now has its own icon, with bigger titles.
- **Easier to read**: option descriptions, key names and the button guide under the menu are bigger and brighter,
  and the guide has its own panel.
- **Infinite health** is much stronger: falls, crashes, being thrown off a bike and being run over no longer
  hurt you. It is still not God mode: you get hit and react, story moments still happen, and one huge hit
  such as an explosion right next to you can still kill you.
- **No fall damage** now also covers being thrown off or jumping out of a moving vehicle.
- **Horn boost** is now made for controllers: turn it on, then hold your horn button (press the left stick, L3)
  while driving. It moved to Vehicle > Driving, right under Hop.
- **Wash vehicle** and **Keep vehicle clean** now remove every kind of dirt, including mud.

### Fixed
- **Repair vehicle** and **Auto-repair** also washed the car. They now only repair it.
- **Transfer** only added money to the destination. It now takes the same amount out of the source, and
  undoes the transfer if the source can't be charged.
- **Sweep mailbox cash** could pay you twice.

### Removed
- **Open ATM anywhere**, because it never worked. Set bank, Set stash and Transfer are still there.

## v1.2.0 (2026-12-24)

### New
- **Infinite focus** (Player > Survival, experimental): focus (R3 + L3) never runs out, and targets
  you keep in focus don't fade when they move.
- **Never hungry** (Player > Survival, experimental): keeps Jason and Lucia fed, so hunger never slows your
  health recovery. You can still eat, and hunger comes back normally when you turn it off.
- **Infinite nitro** (Vehicle > Driving aids, experimental): the nitro of the vehicle you're in never
  runs out. Use it with the game's own nitro button.
- **Fit nitro kit** (Vehicle > Driving aids, experimental): fits the game's nitro kit to the vehicle
  you're in and fills it. Not every vehicle can take one, and on a vehicle you own it may be saved.

### Changed
- The menu now opens with **Insert** by default instead of F8. If you already used cpVICE, your saved
  key stays as it is; change it in Settings. The launcher and the welcome message show your key.
- **Complete today's workouts** (experimental) now also raises your Strength or Cardio level when the level ring
  is full, and tells you how many workouts are left. If the game doesn't accept the level-up, you get a message
  saying what to do. A new row shows your workouts to the next level.

### Fixed
- Training stats were not found when Lucia had Muscle level 5.
- **Unlimited fuel** had no effect on fuel. It now keeps the vehicle's real fuel tank full (experimental).

## v1.1.0 (2026-12-23)

### New
- **Infinite health** (Player > Survival): you still get hit, react and bleed, but your health
  refills at once and never runs out. Unlike God mode, story moments that must knock you down or
  kill you still happen, so missions don't get stuck. A single hit bigger than your whole health
  bar can still kill you.
- **In-game clock and date on the HUD** (HUD tab): a clean readout of the in-game time (24 h or
  12 h) and the date (weekday, day and month), each with its own switch. Clock size, date size and
  position (anywhere on screen) are adjustable; an optional soft backing keeps it readable over any
  part of the game picture, and the pink accent line can be turned off. It also stays on screen in
  the map, phone and cutscenes.
- **Launcher: close after loading**: a new switch closes the launcher window once the trainer is
  loaded and ready (works together with *Load automatically when the game starts*).
- **Launcher: update now and restart** (experimental): when cpVICE.exe opens, it asks GitHub for
  the latest release. If a newer version exists, you can pick *Update now and restart*: the launcher
  downloads it, checks the file against GitHub's checksum, unloads the trainer if needed, replaces
  cpVICE.exe and cpVICE.dll, restarts and loads the trainer again. *What's new* opens the release
  page. If anything goes wrong, your files stay as they were and the download page opens instead.
  No data is sent besides the request itself; without internet nothing happens. This is its first
  version and it can only be used for the next update, so it may still have bugs; downloading the
  release by hand always works. (v1.0.0 has no update check, so v1.0.0 users will not be told about
  this update.)
- **Complete today's workouts** (Player > Character > Stats & daily activities, experimental):
  marks today's Strength and Cardio sessions as done in the fitness app for the character you play
  and moves the level circle. Once per in-game day. Known limits: the level-up at the end of the
  circle and the game's "+X%" message do not happen (when the circle is full, use the level rows),
  and it may not work at all on some saves. Saved with your game: back up your save first.
- **Debug lab** (only with Settings > Debug mode): one switch, *Discover while I play*. Turn it on,
  play normally, turn it off: the trainer notes what changed at each moment something happened
  (button prompts, damage, vehicles, wanted level, workouts) and writes a report to
  `%LOCALAPPDATA%\cpVICE\capture.txt`. A value scanner, pointer finder and *Who writes it?* (notes
  the game code that changes a value) sit under *Advanced tools*. A tool for finding new features;
  leave it off for normal play.

### Fixed
- **Gym and activity bars kept draining** with Unlimited stamina on: the bars of hold and
  button-mash activities (gym lifts and other workouts) now stop draining while Unlimited stamina
  is on, and stamina is refilled every frame instead of four times a second.
- The underwater air is refilled more often (every 100 ms instead of 500 ms), so the bar no longer
  dips.

### Changed
- **Max all** (Stats) now only sets the levels.
- The Stats page no longer has the diagnostic rows (Watch training data, Write training data to log).
- Infinite breath is about the underwater air only; gym bars are handled by Unlimited stamina.
- New launcher and app icon.
- The DLL is about 1.7 MB smaller (menu pictures are stored more compactly).

## v1.0.0
- First public release: trainer DLL (`cpVICE.dll`) and launcher (`cpVICE.exe`) for GTA VI 1.0.2.1
  under PC recomp hosts, with menus in English, Portuguese (Brazil) and Spanish.
