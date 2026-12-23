# cpVICE reverse-engineering handbook

cpVICE is a singleplayer trainer for GTA VI 1.0.2.1 (Xbox Series build
`game_scarlett_master.exe`), which recomp hosts such as LarpCity (`larp.exe`) and VODKA map
and run natively on Windows. This handbook explains how the engine is reached and the rules
every feature follows.

## 1. Files and tools

The game: `D:/Games/Grand Theft Auto VI/game/game_scarlett_master.exe` (image base 0x140000000,
VA = 0x140000000 + RVA). The RE workspace (`$S`) is a scratch folder, rebuilt from
`tools/reverse-engineering/` in about a minute (objdump is not installed; capstone replaces it):

```sh
py -3 -m venv $S/venv && $S/venv/Scripts/python -m pip install capstone pefile numpy
mkdir $S/re && cp tools/reverse-engineering/* $S/re/ && cd $S/re
node natives.js "D:/Games/Grand Theft Auto VI/game/game_scarlett_master.exe" natives.tsv
```
(Run `sed` on the `.js` files first if their hard-coded paths differ. Run Python with `-I`: a local
`dis.py` would otherwise shadow the standard library.)

| file / tool | what |
|---|---|
| `natives.tsv` | the game's native table: `hash \t handlerRVA \t errStubRVA` (6,818 natives) |
| `rdis.py range game <rva> [bytes]` | disassemble game code |
| `gx.py <rva>... [--max N] [--ctx B]` | rip-relative references to a game global/function (~15 s) |
| `gcall.py <rva>...` | direct call/jmp references to a game function, with the containing function |
| `gb.js <va> <n>` | game bytes (for proofs) |

Never disassemble the whole game; its .text is 95 MB.

## 2. Engine model (already solved, implemented by the core)

* **Natives**: `native::Get(hash)` returns the handler.
* **Handler ABI**: `void handler(Context* c)`, `c->args` = packed argument buffer,
  `c->ret` = return buffer, `c->status >= 0`. Handlers take the global native lock themselves
  (`call 0x140004b40` / `jmp 0x144d9dab0` on `0x14aad44e0`).
* **Argument packing** (verified): sequential, 8-byte alignment. A scalar (int, bool, float,
  hash, pointer) takes 8 bytes. A 16-byte value takes 16 bytes inline: `Vec3` (x,y,z,w floats)
  or an entity `Handle`. Read the handler to learn the layout: `mov edx,[rax]` (int at 0),
  `vmovups xmm0,[rax+8]` (16-byte value at 8), `vmovss xmm1,[rax+0x18]` (float at 0x18).
  Return: `mov rax,[rsi+8]` then a store of the result. 16-byte returns are vectors or handles.
* **Entity handles are 16 bytes** (`Handle{lo,hi}`), built from an engine object by
  `0x1402a6520(obj, outHandle, 2)`. Native `0x2DFE46C8D8A0DAA1(u8 player)` returns a player's
  ped handle (0xFF = local player).
* **Anchoring**: get a handler, byte-prove it with a pattern, then follow an `E8` call at a fixed
  offset to reach the internal engine function. Call it directly with the C ABI, read or write
  the globals it references, or detour it. Tools: `native::Proven(hash, pattern)`,
  `native::Inner(hash, offset, pattern)`, `mem::CallTarget`, `mem::RelTarget`, `hook::Create`,
  `mem::Patch`, `ent::Fn(name, rva, proof)`.
* **Script thread**: the core detours the script-thread update at RVA `0x4F677A0` and runs
  `script::Run` / `script::Every` jobs right after it. All native calls go there.
* Byte patterns are **proofs**: check them with `mem::Match` / `native::Proven` so a feature
  switches itself off if the game build differs.
* **Host TLS rewrite**: recomp hosts rewrite `gs:[0x58]` reads, so wildcard those bytes in proofs.

## 3. cpVICE API (read the headers, do not edit them)

* `src/core/common.hpp`: `Vec3`, `Handle`, `Log`, `DataDir`, `NowMs`; `src/core/version.hpp`: version
* `src/game/game.hpp`: `game::`, `mem::`, `hook::`, `native::`, `script::`
* `src/game/world.hpp`: shared helpers (player ped, coords, teleport, spawn, camera, raycast,
  wanted, clock). Use them; do not re-implement them.
* `src/ui/menu.hpp`: `ui::Tab(id)`, `Page::Toggle/Action/Float/Int/Choice/ChoiceText/ToggleFloat/ToggleInt/List/Sub/Info/Separator`,
  `Item::OnChange/When/Value/NoSave/Hotkey/Confirm/Hidden`, `ui::Notify/NotifyKey`, `ui::OnDraw`,
  `ui::ReadText/WriteText`, and `render::WorldToScreen`
* `src/ui/i18n.hpp`: `CPV_STRINGS(table) = {{key,en,pt,es},...}; i18n::Add(table);`
* `src/features/features.hpp`: `CPV_GROUP(Name, order) { ...build... }`, `features::OnShutdown`

Rules:
1. `Build()` (the CPV_GROUP body) only registers strings, items and ticks. No natives there.
2. Menu callbacks run on the render thread. Wrap native or engine calls in `script::Run`.
3. Ongoing effects run in `script::Every("<id>", ...)` and check their bool each tick. Keep
   ticks cheap and return early when off.
4. Anything you patch or detour must be undone when the feature is switched off, and at
   unload (`features::OnShutdown`).
5. Prove before you touch: if a proof or lookup fails, the feature logs once, shows a
   localized "unavailable" note (`Item::When(..., "common.unavailable")`) and does nothing.
6. Render code (`ui::OnDraw`) must not call natives. Gather data in a tick and hand it over
   under a mutex.

## 4. Text and localization

* Short, practical text. Labels have at most ~28 characters. Descriptions are 1 or 2 plain
  sentences that say what the item does and any condition ("On foot only.").
* Every item needs `id` (label) and `id.d` (description) in **EN, PT-BR and ES**, with correct
  accents (UTF-8 source). Choice options use keys like `wld.weather.o.rain`.
* Shared keys already provided by the core: `common.on`, `common.off`, `common.unavailable`,
  `common.done`, `common.failed`, `common.needvehicle`, `common.onfoot`.

## 5. Ids and tabs

Dotted ids (`<tab>.<feature>`). Tabs:
`player`, `move`, `weapon`, `vehicle`, `spawn`, `world`, `visual`, `game`, `misc`,
`settings`. Inside a tab, group with `Sub("<tab>.<group>")` pages, so that no page holds more
than about 20 rows.

## 6. Compile check

`cmd //c "scripts\\check.cmd src\\features\\<file>.cpp"` from the project root. It must compile
without errors or warnings. Full build: `cmd //c ".\\build.cmd"`.

## 7. Deliverables per group

1. `src/features/<group>.cpp` (more files are fine: `<group>_<part>.cpp`)
2. `docs/features/<group>.md`: for each feature: id, mechanism (native hashes with argument layout,
   internal RVAs, proofs, offsets), confidence (`verified` = checked against the game binary,
   `inferred` = not byte-proven), expect / risk / log lines, and a **Not ported** list with reasons.
