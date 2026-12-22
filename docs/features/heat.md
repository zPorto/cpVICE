# Player > Heat (police record)

Code: `src/features/player/heat.cpp` (tick group `PlayerHeat`, order 7). The rows sit on the Player tab in the Police section, right after the wanted-level rows; `player.cpp` places them by calling `cpv::heat::AddRows(p)`.
The rows come after the other Player rows (groups 5 and 6), under their own separator.

After the stars are gone, GTA VI keeps **heat**: the police remember your description (face,
outfit, hat, mask, glasses, weapon, vehicle; the icons under the stars) and the map keeps a circled
search area around the crime scene. The reference trainer's `heatfx` module (`cop.heat.clearall`,
`cop.heat.clearappear`, `cop.clearwanted`, reference functions 0x1801b0e30 / 0x1801b08c0 /
0x1801ae810 / 0x1801ae990 / 0x1801b9b20) clears these. Here that route is re-proven on game 1.0.2.1.

All rows are **experimental** (no in-game test yet). The natives and function bytes are proven
statically; what each one clears comes from the reference's route names and its logs.

## Items

| id | kind | what it does |
|---|---|---|
| `heat.clear` | action | Clears identification + search area + stars (steps 1-5 below). |
| `heat.never` | toggle | Every 1.5 s: step 1 (identification clear). When you have no stars but the game still holds an id level > 0 or an incident you own: the full clear (at most once every 3 s). |
| `heat.status` | info | `stars* \| id <id-level> \| inc <incidents you own>`, read once a second. `-` = not read yet. |

## Mechanism (clear order)

1. **Identification**: native `0x0E31A388B1913533 (Handle ped, int 0)`, handler RVA 0x3E831F0 → 0x3EB86D0
   (wanted getter; mark 0 = current mark at wanted+0xCC00) → 0x2DC4890. This is the reference's
   "clear face / outfit / weapon" native.
2. **Escape clear**: native `0x6D738559B1B46693 (Handle ped)`, handler 0x3E83400 → 0x3EB8530 →
   `0x5828B60(wanted, 5, 0)`: the game's own clear with reason 5 ("you escaped"). The reference's
   `cop.clearwanted` uses it ("nobody is left recognising you").
3. **Full wanted / search-zone reset**: only if stars are 0 after step 2. Raw game calls under the game's
   native lock (0x4B40 / 0x4D9DAB0 on 0xAAD44E0, proven through the handler of 0x2DFE46C8D8A0DAA1),
   each SEH-guarded, argument = local player entity unless noted:
   - 0x56E4080 law incident clear (only if the qword at 0xA951458 is a valid pointer)
   - 0x9B16A0 wanted table clear
   - 0x9B1B10 wanted pool expire (only if the pool at 0x99AAF70 reads valid)
   - 0x56E3DC0 wanted clear notify
   - 0x9B1760 vehicle wanted clear (pool 0x99AB138)
   - 0x56E3E40(-1) HUD star reset, 0x56E3BF0(1, 0) star change notify
   - 0x2AF4E00(player, 0, 0, 0) and 0x2AF50A0(player, 1): component 0x6D heat clear (pool 0x99AB288).
     The game's own "wanted -1" cheat also calls 0x2AF50A0(player, 1).
   - wanted component writes: +0xCC64 &= ~3, +0x5DD8 = 0, +0x5ED9 = 0, +0x5F0C = 0, +0x11 &= 0x7F,
     +0x5EC0 (u16) = 0; then 0x5D0ECF0(wanted, 0), 0x56E3F90(wanted), 0x56E3A40(wanted).
4. `SET_PLAYER_WANTED_LEVEL(ped, 0)`, then **delete incidents**: pool global 0xA02CEB8 (proven through
   its resolver 0xE4F370, which reads it at +0x0D). Pool = {items, u32 stride, u32 count, +0x28 flags,
   +0x30 mask}. For each live entry (flags[i] & mask == mask) with +0x2B58 == 1, whose owner id at
   +0x2A78 resolves (0x51AD2B0) to the player, call native `0x9551F511A302F0F2 (int id)` with the id
   at +0x2C2C (handler 0x3E83AB0 → 0x3EB66C0). At most 32 per press. These incidents are the
   circled search areas.
5. wanted+0x5E38 = 0, wanted+0x5E74 &= ~8, wanted+0x5F34 (timer) = 0.

Wanted component = `ent::Component(player, 0x4A)`, accepted only when its qword at +8 (low 4 bits
masked) points back at the player. Stars at +0x5F2C, id level at +0x5F84.

## Proofs
Every handler and function has a prologue byte pattern (`heat.cpp`, `kP*` and `ent::Fn` calls); rip-relative
globals are checked with `mem::RelTarget`, and calls inside the handlers with `mem::CallTarget`. No
`gs:[0x58]` thread-local read is part of any pattern. A failed proof turns off only its own step. If
both step 1 and step 2 fail, the rows grey out (`common.unavailable`).

## What to expect
- Do a crime, lose the stars (or use Clear wanted level), see the icons under the stars and the
  circle on the map. Press **Clear heat**: the icons should go, the circle should go, and the toast
  says "Heat cleared". "Heat partly cleared" means a step was skipped (see the log line).
- With stars, Clear heat also removes them.
- `heat.status`: the id and inc values should drop to 0 (or -1) after the clear.
- **Never identified**: police should not keep a description. Once the stars are gone, leftover
  heat is cleared within ~3 s. It does not stop you from getting stars (use Never wanted for that).

## Risks
- Steps 3 and 5 write wanted-component fields and call internal game functions by hand (as the
  reference does). Wrong guesses could leave the HUD stars or police AI in an odd state until the
  next wanted event, or crash. The calls are SEH-guarded, but a crash inside the game's own code
  can still kill the game.
- The incident pool layout (+0x2B58 type 1, +0x2A78 owner, +0x2C2C id) comes from the reference. If it is
  wrong, nothing is deleted (inc stays above 0), or another incident is deleted (a mission's search could end).
- During missions the escape clear can end a scripted chase early.
- The id-level meaning is inferred from the reference's log ("id-level"): the never-identified
  trigger may fire too often (harmless, at most once every 3 s) or never.

## Log lines (`%LOCALAPPDATA%\cpVICE\log.txt`)
- `heat: routes - appearance 1, escape 1, delete-incident 1, pool 1, lock 1, law 1, ...` once, the first
  time the game is ready. A 0 means that step's proof failed. The line before it names the failing `ent::Fn`/native.
- `heat: <name> rip target mismatch - step off`
- `heat: clear (request|never identified) - stars A->B, id-level C->D, incidents deleted N, steps S, skipped K`
- `heat: step at <addr> faulted` (a guarded call faulted: report it)
- `heat: never identified ON/OFF`, `heat: never identified - appearance cleared (stars N)` (first 3 only)

## Not ported
- Per-icon "hold" toggles (face / outfit / vehicle / weapon / accomplice / CCTV only), which rely on
  comparator and code patches. Clear heat covers them all at once.
- "Crimes go unnoticed", store alarms, silent witnesses, max wanted cap (code patches; not requested here).
