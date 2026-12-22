# cpVICE reverse-engineering handbook

cpVICE is a clean-room singleplayer trainer for GTA VI 1.0.2.1 (Xbox Series build
`game_scarlett_master.exe`), which recomp hosts such as LarpCity (`larp.exe`) and VODKA map
and run natively on Windows. The reference trainer `reference/trainer/GTA6.dll` (13 MB, ~1,379 menu
entries, ~140 modules) shows **what** is possible and **how the engine is reached**. We port
the behaviour. We do not copy its code or its wording.

## 1. Files (absolute paths)

The game: `D:/Games/Grand Theft Auto VI/game/game_scarlett_master.exe` (image base 0x140000000,
VA = 0x140000000 + RVA). The RE workspace (`$S`) is a scratch folder and is rebuilt from
`tools/reverse-engineering/` in about a minute (objdump is not installed; capstone replaces it):

```sh
py -3 -m venv $S/venv && $S/venv/Scripts/python -m pip install capstone pefile numpy
mkdir $S/re && cp tools/reverse-engineering/* $S/re/ && cd $S/re
../venv/Scripts/python rdis.py full dll dll.asm                       # 1.37M lines, objdump-style
node natives.js "D:/Games/Grand Theft Auto VI/game/game_scarlett_master.exe" natives.tsv
node index.js "<project>/reference/trainer/GTA6.dll" dll.asm .               # funcs.txt, strings.tsv, xref.tsv
node --max-old-space-size=8000 sites.js "$S"                          # sites.tsv (writes $S/re/sites.tsv)
```
(Run `sed` on the `.js` files first if their hard-coded paths differ.)

| file / tool | what |
|---|---|
| `dll.asm` | full disassembly of GTA6.dll, VA base 0x180000000 |
| `funcs.txt` | per-function narrative: `str` (string refs with text), `call`, `tail`, `native <hash>`, `code <va>`, `data/rdata` refs |
| `strings.tsv` / `xref.tsv` | every string `va \t text` / `stringVA \t functionVA \t instructionVA` |
| `natives.tsv` | the game's native table: `hash \t handlerRVA \t errStubRVA` (6,818 natives) |
| `sites.tsv` | every native call in the reference: `hash \t argsig (H handle, i, f, b, p, v Vec3) \t ret \t fn \t site` |
| `rdis.py range game <rva> [bytes]` | disassemble game code; `rdis.py fn dll <va>` a whole reference function |
| `gx.py <rva>... [--max N] [--ctx B]` | rip-relative references to a game global/function (~15 s) |
| `gcall.py <rva>...` | direct call/jmp references to a game function, with the containing function |
| `gb.js <va> <n>` / `db.js <va> <n>` | game bytes (for proofs) / reference qwords |
| `items.js <va>` | dump a `{name*, joaat, category, name*}` table from the reference |
| `docs/reverse-engineering/data/catalog.tsv` | the reference's 1,379 menu ids: `id \t registrationFn \t label \t description \t strings` |

The old `*.sh` helpers expect objdump and the previous scratch path; use the Python tools instead.
Never disassemble the whole game; its .text is 95 MB.

## 2. Engine model (already solved, implemented by the core)

* **Natives**: `native::Get(hash)` returns the handler. The reference calls `0x180237de0`
  with `rcx = hash` to do the same lookup. In funcs.txt these appear as `native <hash>`.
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
* **Anchoring** (what the reference does most): get a handler, byte-prove it with an IDA
  pattern (`18001c240(handler, "56 57 ...")`), then follow an `E8` call at a fixed offset
  (`18001e920(handler+off, 5)`) to reach the internal engine function. It then calls that
  function directly with the C ABI, reads or writes globals it references, or detours it.
  Port this with `native::Proven(hash, pattern)`, `native::Inner(hash, offset, pattern)`,
  `mem::CallTarget`, `mem::RelTarget`, `hook::Create`, and `mem::Patch`.
* **Script thread**: the core detours the script-thread update at RVA `0x4F677A0` and runs
  `script::Run` / `script::Every` jobs right after it. All native calls go there.
* Byte patterns in the reference (`"48 8B 05 ?? ?? ?? ?? C3"` strings, 1,584 of them) are
  **proofs**. Reuse them with `mem::Match` / `native::Proven` so a feature switches itself off
  if the game build differs.

## 3. cpVICE API (read the headers, do not edit them)

* `src/core/common.hpp`: `Vec3`, `Handle`, `Log`, `DataDir`, `NowMs`
* `src/game/game.hpp`: `game::`, `mem::`, `hook::`, `native::`, `script::`
* `src/game/world.hpp`: shared helpers (player ped, coords, teleport, spawn, camera, raycast,
  wanted, clock), implemented by the core agent. Use them; do not re-implement them.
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

* Write **your own** short, practical text. Never paste the reference's descriptions.
  Labels have at most ~28 characters. Descriptions are 1 or 2 plain sentences that say what
  the item does and any condition ("On foot only.").
* Every item needs `id` (label) and `id.d` (description) in **EN, PT-BR and ES**, with correct
  accents (UTF-8 source). Choice options use keys like `wld.weather.o.rain`.
* Shared keys already provided by the core: `common.on`, `common.off`, `common.unavailable`,
  `common.done`, `common.failed`, `common.needvehicle`, `common.onfoot`.

## 5. Ids and tabs

Keep the reference's dotted ids where sensible, because they make the mapping auditable. Tabs:
`player`, `move`, `weapon`, `vehicle`, `spawn`, `world`, `visual`, `game`, `misc`,
`settings`. Inside a tab, group with `Sub("<tab>.<group>")` pages, so that no page holds more
than about 20 rows.

## 6. Compile check

`cmd //c "scripts\\check.cmd src\\features\\<file>.cpp"` from the project root, or from bash:
`cd "/c/Users/caiop/Desktop/Jogos/GTA VI (Claude Port)/Trainer/cpVICE" && cmd //c "scripts\\check.cmd src\\features\\<file>.cpp"`.
It must compile without errors. It does not link, because the core may not exist yet.

## 7. Deliverables per group

1. `src/features/<group>.cpp` (more files are fine: `<group>_<part>.cpp`)
2. `docs/features/<group>.md`: for each feature: id, mechanism (native hashes with argument layout,
   internal RVAs, proofs, offsets), confidence (`verified` = checked against the game binary,
   `inferred` = from the reference only), and a **Not ported** list with reasons.
