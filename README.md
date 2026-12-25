<p align="center"><img src="assets/readme/banner.jpg" width="100%" alt="Sunset over a palm-lined bay in cpVICE's pink and purple"></p>

<p align="center"><img src="assets/logo.svg" width="380" alt="cpVICE"></p>

<p align="center">
  A fast, keyboard-and-controller-first singleplayer trainer for <b>GTA VI 1.0.2.1</b><br>
  running under a PC recomp host (LarpCity, VODKA, Victory, Leonida, Vesper, …).<br>
  English · Português (Brasil) · Español
</p>

<p align="center"><b><a href="https://github.com/zPorto/cpVICE/releases/latest">Download the latest version</a></b> · <a href="CHANGELOG.md">What's new</a></p>

<p align="center"><img src="assets/readme/menu.jpg" width="100%" alt="The cpVICE menu: the Player page, the home page and the Vehicle page"></p>

## Every option at a glance
Open a group to see its pages with all their options (click a picture to enlarge it).

<details><summary><b>Player, movement, teleport, world and HUD</b></summary>
<p align="center"><img src="assets/readme/menu-player-world.jpg" width="100%" alt="All options of the Player, Stats, Movement, Teleport, World and HUD pages"></p>
</details>

<details><summary><b>Vehicle: spawner, handling, look, mod shop, car theft</b></summary>
<p align="center"><img src="assets/readme/menu-vehicle.jpg" width="100%" alt="All options of the Vehicle pages"></p>
</details>

<details><summary><b>Money, weapons, progress and settings</b></summary>
<p align="center"><img src="assets/readme/menu-money-weapons.jpg" width="100%" alt="All options of the Money, Weapons, Weapon handling, Progress and Settings pages"></p>
</details>

## Build
Requires Visual Studio 2022+ with the C++ x64 tools.
```
build.cmd
```
This produces `build\cpVICE.dll` (with the list pictures embedded) and `build\cpVICE.exe`. Dear ImGui and MinHook are vendored in `third_party/`.

## Use
1. Keep `cpVICE.exe` and `cpVICE.dll` in the same folder. That is all a user needs: the list pictures are inside the DLL.
2. Run `cpVICE.exe`. Its window shows whether the game is running and whether the trainer is
   loaded (language: EN / PT / ES switch at the top right):
   - **Load** puts the trainer into the running game; **Unload** takes it out again. You can do
     this as often as you like while the game runs (for example to load a new build).
   - **Load automatically when the game starts** loads it a few seconds after the game opens.
   - **Close this window after loading** closes the launcher once the trainer is ready.
   - When a new version is out, a window shows what is new in it. **Update now and restart** downloads it, replaces both files and
     loads the trainer again (the release zip is checked against GitHub's checksum first).
   - When it says **Ready: press Insert** (or the key you chose), the menu is available in game.
   - **Open log** / **Settings folder** open `%LOCALAPPDATA%\cpVICE`.
   To target a specific process, pass its name: `cpVICE.exe larp.exe`.
3. In game, press **Insert**. If the launcher stays on "waiting for the game's graphics", check the log:
   the overlay writes a "still waiting for the game's draw queue" line every few seconds.

| Action | Keyboard | Controller (Xbox / PlayStation) |
|---|---|---|
| Open / close | Insert (rebindable) | RB / R1 + D-Pad Right |
| Move | ↑ ↓ | D-Pad |
| Change value | ← → | D-Pad ← → |
| Type an exact value (any number row, e.g. money amounts) | Type digits, Enter applies, Esc cancels, Ctrl+V pastes | — |
| Select / toggle | Enter | A / Cross |
| Back | Backspace | B / Circle |
| Search everything | Ctrl+F / F3 | — |
| Bind a hotkey to the selected item | F11 (Del clears, Esc cancels) | X / Square |

Closing the menu with its key (or RB / R1 + D-Pad Right) keeps your place: it reopens on the same page, row and list filter. Back closes it only from the home page.

While the menu is open, navigation keys are kept from the game. Settings, values and hotkeys
are saved in `%LOCALAPPDATA%\cpVICE\settings.ini`. The log is in `log.txt` in the same folder.

PlayStation controllers (DualSense, DualSense Edge, DualShock 4) work over USB or Bluetooth: the menu
reads the same controller input the game does, and falls back to reading the pad directly.

## Status
The framework is complete: image discovery inside the host, a resolver for the game's 6,818
native handlers, a script-thread hook, a guarded native invoker, the D3D12 overlay, the menu
with search, binds and 3 languages, toasts, and the injector.

The menu is grouped into Play (Player, Money, Weapons, Movement, Teleport, Vehicle), World (World, Progress) and App (HUD,
Hotkeys, Settings). Every page is split into labelled sections. **Active features** lists everything
that is switched on. **Hotkeys** shows every bind you have and lets you add, change or remove them.
Any action, toggle or option can be bound: select it and press F11, or use Hotkeys → New hotkey.

Working features use only natives and engine functions verified on this build (details in `docs/features/`):
- **Player:** god mode, infinite health, no fall damage, no ragdoll, unlimited stamina (also stops gym and activity bars from draining), infinite breath, infinite focus (experimental), never hungry (experimental); bullet, fire, explosion, melee and electric proofs; never wanted, clear wanted level, set wanted level; clean blood & dirt, get unstuck; heal, refill armour, infinite armour, can't be grabbed, wetness, stamina drain/regen; infinite items & consumables (Zombix, kits, lockpicks, lures...); clear leftover heat (police identification + map search circles), never identified; stats & daily activities (muscle, cardio, focus levels; complete today's workouts, experimental).
- **Money:** cash, bank, stash and total balances; add, set and transfer cash/bank/stash with preset or typed amounts (through the game's own routines, so story caps apply); unlimited bank cap; mailbox cash sweep; earnings multiplier, free shopping, sell-price multiplier, no fees, stack uncap, sell all valuables, enterprises, re-loot, rich NPC pockets; give 37 items.
- **Weapons:** 110 weapons you can search and filter by kind; refill ammo, keep ammo full, keep grenades; damage multiplier and one-hit kills; 8 saved loadouts. Handling: no spread, no recoil, full auto, rapid fire, no sway, instant bullets, range, no falloff, no reload, instant reload, instant swap, unlimited carry, no melee flinch, accuracy, per-gun damage, tint/RGB/rainbow, flashlight, invisible weapon.
- **Movement:** noclip with speed, super jump, air jump, walk on water surface, deep dive.
- **Teleport:** to waypoint (F5), auto-teleport to waypoint, to crosshair, into or bring your last car, copy or enter coordinates, go back, saved positions (kept between sessions), 985 places.
- **Vehicle:** spawn any of ~300 vehicles (search A to Z or by type, spawn inside, unlocked, delete spawned); indestructible vehicle, seatbelt, boost (Num 9), instant stop (Num 3), hop, horn boost (controller: hold L3); repair, auto repair, flip, boats don't sink, clean, unlock; power multiplier, speed limit, bulletproof tyres, fix tyres, infinite nitro and fit nitro kit (experimental), unlimited fuel. Handling (top speed, drag, drift, mass, drivetrain, steering, downforce...), wheels, look (lights, tint, neon, dirt), mod shop (parts, max/random upgrades), paint, livery, plates.
- **Car theft:** unlock or enter the vehicle you aim at (ray + centre-line fallback), unlock or warp into the nearest one, no break-in needed, lock doors, make a vehicle yours, trackers (info, remove, auto remove), police look, primary personal vehicle, free impound reclaim.
- **World:** set time, skip 1 hour, lock time, 25 weather types with lock, slow motion, traffic & crowd density.
- **Progress:** banks & safe codes, jewellers, pawn shops & fences, contract cars with lock codes, lockups, labs/terminals/clues, illegal operations, activities. Each one either sets a GPS route or teleports you there.
- **HUD:** speedometer (km/h or mph), world coordinates, in-game clock (24 h / 12 h) and date with separate sizes, free position, optional backing and accent line.

Every engine function is checked against the game's bytes when it is first used. If a check
fails, the rows that need it are greyed out instead of guessing.

Left out on purpose: chaos and destruction features. Many features are marked experimental: they
are built from static analysis of the game but have not been confirmed in game yet. Each one's expected
behaviour, risk and log lines are in `docs/features/` (index: `docs/README.md`). Make a manual save before testing anything that
changes money, items or your personal vehicle. cpVICE does not use the game's built-in cheats and
does not touch the game's cheat or save protection.
`docs/reverse-engineering/NATIVES.md` lists what is verified. `tools/reverse-engineering/` holds the scripts used to map it.

## Project layout
```
cpVICE/
├─ build.cmd                  build everything (output goes to build/)
├─ src/                       the trainer DLL
│  ├─ dllmain.cpp             entry point
│  ├─ core/                   logging, settings folder, crash log
│  ├─ game/                   engine access: memory, natives, hooks, script thread, world state
│  ├─ render/                 DirectX 12 overlay and input (keyboard, Xbox, PlayStation)
│  ├─ ui/                     menu, drawing, translations (EN / PT-BR / ES)
│  ├─ data/                   location table used by Teleport and Progress
│  └─ features/               one folder per menu tab
│     ├─ core_features.cpp    base rows of the Vehicle, World and HUD tabs
│     ├─ shared.hpp           what one feature file offers another (activity bars, health, stats)
│     ├─ player/              player, player extras, activity bars, stats, movement
│     ├─ teleport/            teleports and progress locations
│     ├─ money/               balances, payments, items, economy extras
│     ├─ weapons/             weapons, weapon handling, combat hooks
│     ├─ vehicle/             tools, spawner, car theft, mods, mod shop
│     └─ debug/               debug lab (discover mode, value scanner, pointer finder; debug mode only)
├─ injector/                  cpVICE.exe, which loads the DLL into the game
├─ docs/
│  ├─ features/               per-feature notes: how it works, status, expect, risk, log lines
│  └─ reverse-engineering/    handbook, verified natives
├─ tools/reverse-engineering/ scripts used to map the game
├─ tools/menu-shots/          draws the README pictures from the real menu (no game needed)
├─ scripts/                   build helpers (compiler setup, single-file compile check, icon generator)
├─ third_party/               Dear ImGui and MinHook
└─ assets/                    logo, icon (cpVICE.ico is drawn by scripts/make_icon.py)
   ├─ readme/                 pictures shown on this page
   └─ images/                 list thumbnails (weapons/, items/, vehicles/) and SOURCES.md (where each came from)
```

### Menu images
Highlighting a row in the weapon list, the item list or the vehicle spawner shows that weapon's,
item's or vehicle's picture at the top of the preview card beside the menu (270 of the 296 spawner
vehicles have one). The pictures come from [GTA Base](https://www.gtabase.com/gta-6/)
(they belong to gtabase.com / Rockstar Games and are kept only for your personal use). `assets/images/SOURCES.md`
lists each file's source and the entries that have no picture. `build.cmd` embeds every PNG and JPEG under `assets\images` in
`cpVICE.dll` as a resource (`scripts\pack_images.ps1` writes `build\images.rc`: resource 1 is a
"<id> TAB <path>" index, the pictures are 100 and up), so no images folder has to be shipped. A PNG with the
same path in an optional `images` folder next to the DLL replaces the embedded one (no rebuild needed). A list entry names its picture with `ListEntry::image` (`ui::ImageKey("weapons", name)`
→ `weapons/<slug>.png`; when no `.png` exists the same name with `.jpg` is used, which is how all the bundled pictures are stored). Pictures are decoded from memory on a background thread (WIC). The overlay keeps up to
16 as textures and releases one only after the GPU has finished with it. A missing or broken file shows no
picture, and the log gets one `images: ... no picture for it` line for it (the first 8 per session).

## Troubleshooting
Two files in `%LOCALAPPDATA%\cpVICE\` show what went wrong:
- `log.txt` lists each startup stage, such as `stage: overlay: first frame submitted to the GPU`. The last stage before a crash shows which part failed.
- `crash.txt` lists serious exceptions with the module and offset they happened at.

Settings > Debug mode shows troubleshooting rows on the main page, such as "Pause all features" (turns off everything that is on, press again to turn it back on), and the **Debug lab**: *Discover while I play* (one switch: records what changes around each event while you play, finds the game's own copies of values and their fixed paths), plus a memory value scanner, a pointer finder and *Who writes it?* (hardware write watch) under *Advanced tools*, all writing to `%LOCALAPPDATA%\cpVICE\capture.txt` (see `docs/features/debug_lab.md`).

`debug.ini` can switch parts off to isolate a problem: `overlay`, `script`, `input` and `worldtick`. Set one to 0 and restart the game.

## Adding a feature
```cpp
CPV_GROUP(MyGroup, 50) {
  i18n::Add(kStrings);                       // {"id","EN","PT-BR","ES"}, plus "id.d" descriptions
  ui::Tab("player").Action("pl.thing", [] {
    script::Run([] { /* natives here, on the script thread */ });
  }).When([] { return game::Ready(); }, "ui.notready");
}
```
