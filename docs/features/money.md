# Money & items (src/features/money/money.cpp)

All RVAs are game 1.0.2.1 (`game_scarlett_master.exe`, VA = 0x140000000 + RVA). Every game function is byte-proven once (`ent::Fn`) before it is called; a failed
proof greys out the items with `common.unavailable`.

## Shared layer (src/game/ent.cpp)
| what | mechanism | confidence |
|---|---|---|
| local player entity | qword at image+0xAB56E38 (1,842 qword reads in game code); entity id at +0x9C, kind = id>>17 & 0x1F must be 3 | verified (game xrefs) |
| component lookup | per-kind directory {u32 count, u16* map, {array,stride}* pairs}: kind 2 0xABBDFE4/0xABBDFF0/0xABBE000, kind 3 0xABBEECC/0xABBEED8/0xABBEEE8, kind 4 0xABBE024/0xABBE030/0xABBE040. row = map[slot*count+c] (0xFFFF none), comp = pairs[c].array + row*pairs[c].stride | verified (716 game reads of 0xABBEECC) |
| item store | [Component(player, 0x26) + 0x18] | inferred |

## Features
| id | mechanism | confidence |
|---|---|---|
| money.cash / bank / stash / total | game getters, no arguments, return i64: cash 0xB7C9E0 (tail 0xB7CA10: item 0x7C407083, container 0x96F2DE61), **bank 0xB7C910** (tail 0xB7C940, containers 0x545AA73A + 0x3CC9BCDC = checking + savings), **stash 0xB7C990** (tail 0xB7C9C0, container 0xA1768710), total 0xB7CA30 (tail 0xB7CAA0). Bank/stash were swapped in the first version: the account layout is "bank" = containers {0x545AA73A, 0x3CC9BCDC} (getter 0xB7C910), "stash" = {0xA1768710} (getter 0xB7C990). Each getter is proven (`48 83 EC 28 48 8B 05 ?? ?? ?? ?? 48 85 C0 74 17 8B 88 9C 00 00 00 E8 ?? ?? ?? ?? 48 89 C1 48 83 C4 28 E9`), its jmp must land on its own tail, and the tail is proven with its constants. Read every 500 ms. | verified |
| money.add | give 0x11FC930 `(itemStore, u32* status, u32 item, i64 amount, u32 reason 0x694CF143, u8* flags=0)`, proof `4D 85 C9 0F 8F A7 7E CC 01 8B 05 41 04 94 09 89 02 C3`. The game's planner (0x1408F8C70) puts it where it fits (pocket, up to the cash limit). Failure writes the sentinel at 0xAB3CD80 into status. The amount that landed is measured with the getters. | verified (game) |
| money.set | target > cash: give the difference. target < cash: removal core 0x2EC18F0 `(itemStore, u32* status, u32 item, i64 amount, u32 0xB0117842, u32 reason 0x518E5C1C, u8* flags=0x22, u32 0)` — the exact arguments the game's own removal wrapper 0x11FC840 passes (reason 0x518E5C1C is what the game's "set item count" method 0x11FC770 uses). Amount is capped to pocket cash. Bank and stash are read before and after; if either dropped, lowering cash is switched off for the session. | verified layout; container policy inferred (runtime-guarded) |
| money.earn | watches the total every 500 ms; a positive change not caused by the trainer (2 s settle after our own grants, 4 s after a load or character switch = entity pointer/id change) is paid again x(N-1) through give, capped at $5,000,000 per event. | verified building blocks |
| money.free / money.sell | price root P = [image+0xABB9AA8] (48 game refs; game binary-searches [P+0x30] with stride 0x28, u16 count at P+0x38). Buy list P+0x30/P+0x38, sell list P+0x60/P+0x68. Record 0x28 B: u32 id (sorted), +0x18 options*, +0x20 u16 n (≤0x40). Option 0x30 B: +0x10 prices*, +0x18 u16 n (≤0x40). Price {u32 item, u32 amount}; only item 0x7C407083 (cash) is patched. Free = 0, sell = orig × multiplier (cap 2e9). Originals kept; restore writes back only values that are still ours. Reload (root or record pointer changes) drops the old patches and re-applies. | verified (game code) |
| money.items | the same give with item = joaat(item id). Item ids and display names from an item table (entries {name*, u32 joaat, u32 category, name*}); hashes checked = joaat(id). Bags/carriables (category 259), the phone and loot bags are left out. | verified hashes; give path verified |
| money.bankset / money.stashset (+ amount rows money.bankv / money.stashv) | Raise: pays the difference through the game's own give core 0x2EC47E0 re-driven step by step with one change: the planner's policy argument. Core (exact 0x1B8 bytes proven, and the give entry 0x11FC930's `jg` must land on it): `txn = alloc 0x2EC2410(store, 0x694CF143, &flags 0, 0)`; `plan 0x8F8C70(store, cash, amount, &places, policy, 0)`; per place (0x38 B: +0/+8 non-null, +0x20 i64 amount > 0, +0x30 u32 tag ≠ 0) `request 0x2EBA520(req, cash, place.amount, &place, tag, u8 0, 0x694CF143, &copy of 16 B at 0xABB6900, 0, u8 1)` (10 args, own SEH-guarded call), `add 0x15A4F20(txn, req, 0)`, `destroy 0xBFE920(req)`; if u32 txn+0x16C ≠ 0 `commit 0xDAABA0(store, &status, &txn)`, else `txn->vtbl[3](txn, 1)`. Places vector {u32 cap 4, u32 count, ptr data, inline 4×0x38}; a heap vector is freed with 0x4D9C130. Every callee is the rel32 target at its core call site (+0x37/+0x80/+0x109/+0x118/+0x120/+0x152/+0x1B1) and has its own prologue proof; null id and sentinel are the core's rip targets (+0xCE, +0x159). Policy: with policy = 0 the planner (call at +0x39) asks 0x3339ED0, which reads the item's attribute 0xE4DF46D5 and tail-jumps (+0x58) to 0x3338D40 = lookup of a container hash in the registry table [0xABB75A0]+0xB0 (sorted 0x20-B entries, returns entry+8). We call 0x3338D40 with the account's container (bank: 0x545AA73A then 0x3CC9BCDC; stash: 0xA1768710). The game then decides what fits. Result measured with the getters; a change to another balance is logged as a WARNING (no longer blocks). Raising a bank that holds money: empty it with the removal route below, check it reads $0, pay the new total, and if the bank still reads $0 pay the old balance back. | verified route (game bytes); not run here |


## Pictures in the item list
Highlighting a row of the item list (money.item.list) shows a picture in the preview card when one
exists. GTA Base has no item database for GTA 6, so only 3 of the 37 items have one, each a screenshot
from a GTA Base guide that clearly shows the item: Key cloner, Dye pack jammer, Parachute. The other
items show the card without a picture. Files: `assets/images/items/<slug>.jpg` (slug =
`ui::ImageKey("items", name)`); sources in `assets/images/SOURCES.md`. To add a picture, drop a PNG with
that name into `assets/images/items/` and rebuild (it is embedded in the DLL), or put it in an `images/items/`
folder next to the DLL to try it without a rebuild (a missing file is remembered until the
trainer is loaded again).

## Experimental (byte-checked as crash guards, behaviour not proven - user tests in game)

### Lowering bank / stash, and emptying the bank before a raise (money.bankset / money.stashset)
Removal core 0x2EC18F0 is proven byte for byte (0x55C bytes). Its multi-place path (used by the game only
when the 16 bytes at 0xABB6900 are zero) is driven by us with the account's container policy:
`plan 0x2EC22C0(store, cash, amount, &places, policy, 0)` (its null-policy default calls 0x3339ED0 at +0x38,
same as the give planner) → per place (+0/+8/+0x10/+0x18 non-null, +0x20 amount > 0, +0x30 tag) `lookup
0x5416470([store+0x10], &place+0x10)` → op `{vtbl 0x66E4B30, +8 0, +0x10 0x518E5C1C, +0x14 0, +0x18 place id,
+0x28 amount, +0x30 cash}` → one place: `0x114A590(store, &status, &op, 0x22)`; several: `txn = 0x2EC2410(store,
0x518E5C1C, 0x22, 0)`, `0x5B66D00(txn, &op, 0x22)` each, commit 0xDAABA0 or release. Each callee is the rel32
target at its core site (+0x158, +0x467, +0x4DB, +0x50C, alloc +0x1E4, commit +0x3E7, free +0x555; vtable lea
+0x480). This is the game's own op type for reason ≠ 0x644AFCBE (the alternative op is vtable 0x655D120
with reason 0x518E5C1C).
- expect: Set bank/Set stash to a lower value → message "Bank/Stash set to $X". Log: `money: take N from
  545AA73A - k place(s) planned, k usable, $N`, `money: take from ... -> status ... (accepted)`, `money: set bank ...`.
  Raising a non-empty bank logs `money: bank raise - emptied: planned ..., bank A -> 0` then the pay lines.
- risk: the planner may plan nothing (message "Now $X, not $Y" / no change) or the game may reject the op;
  worst case a wrong op corrupts the inventory transaction and the game crashes or the save holds a wrong
  balance. Raising a non-empty bank briefly moves the whole balance out: if the refill fails and the
  pay-back also fails, the money is gone from the bank (log shows `paid the old ... back -> r=`). Save first.
  If the commit were deferred (bank still reads $0 right after paying), the pay-back could double the money.

### Money record walker (used only by the mailbox sweep)
Getter body 0xB1EF00 proven (policy 0x3338D40 at +0x2F, callback 0x2ECB9F0 via lea +0x55, manager 0x8D04C0
+0x61, destroy 0x4380 +0x68, container walk 0x2EB7360 at +0x84); callback 0x2ECB9F0 proven (record finder
0x2EB6CA0 at +0x19, balance = record+0x18 i64); G = 0x50AB0D0(player id) (call at getter+0x16). We call the walk
with our own callback (functor: storage at align16(f+0xF), invoke/manager/destroy at f+0x50/+0x58/+0x60, as
0xB1EF00 builds it) and only READ the records. The earlier "write directly" mode was removed on the user's
request (they wanted to type an amount, not a memory write). Log: `money: record walker proven (bytes)`.

### Amount rows (typeable)
Every amount is one Int row you can type into: `money.addv` (Add cash), `money.cashv` (Set cash to),
`money.bankv`, `money.stashv`, `money.xferv` (Transfer). Range $0 (or $1) to $2,000,000,000. The menu core
lets you type digits on any Int row (Enter applies, Esc cancels, Ctrl+V pastes); Left/Right jump between
common amounts (`Item::Presets`). Values show with thousands separators. These rows replace the earlier
preset lists and the separate "Custom amount" row.

### Infinite items & consumables (pl.infitems, Player tab)
Every 1.5 s, for each of the 37 items in `kItems` (tools, kits, lures, consumables such as Zombix): read
the count with the game's total-count function 0xB1EE10; remember the highest count seen while the toggle
is on; if the count dropped (the item was used), give the difference back through the game's item give
0x11FC930 (at most 4 gives per tick). Items you don't carry are never added. A refused give lowers the
remembered count instead of retrying.
- expect: a used Zombix / kit / lockpick reappears within ~2 s. Log: `money: infinite items - NAME a -> b, gave n back (accepted)`.
- risk: low (same give as the item giver). Items you sell or drop on purpose also come back while it is on.

### Measuring results
In the user's 1.0.2.1 log the cash read straight after a give still showed the old value ("add 5000 -> ok,
cash X -> X"), so Add cash, Set cash and Set bank/stash now measure 1.2 s later (each step of the bank
empty-then-refill also waits 1.2 s). Log lines end with "(read after 1200ms)" for Add cash.
- risk: the earnings multiplier ignores changes for the settle window plus 1.2 s; a payment from the game
  in that window is not multiplied.

### Bank limit data (money.bankcap, money.tiers, money.repair)
> Removed from the menu on 2026-12-20 at the user's request: `money.tiers` (unlock all story bank tiers) and `money.repair` (repair broken bank limit). Their notes below are kept for reference.

Layout not proven in game code; every read is
fault-safe and bounds-checked. R = [image+0xABB75A0]. Currency records [R+0x58] (u16 count R+0x60), 0x68 B,
sorted u32 id; cash record's limit list at +0x48 (u16 count +0x50, 1..0x40), 16 B entries {i64 limit (-1 =
none), u32 key}. Bank tiers: policy table [R+0xB0] (u16 R+0xB8, 0x20 B, sorted) entry for 0x545AA73A → u32 ids
at +0x10 (u16 +0x18); each id in table [R+0x98] (u16 R+0xA0) → 8-byte pair list at +0x10 (u16 +0x18, 1..16),
last pair = {tier item, limit key}. Owned = item count > 0 via 0xB1EE10(store, item, 0) (proven prologue; the
game's own total-count function that 0xD15860 falls back to). Add-on 0x11D299E8 is skipped; preferred tier for
the raise: item 0xD087F6E2 or key 0x5A709045.
- money.bankcap (toggle, not saved): patches the chosen owned tier's limit to 2e9 − (other owned tiers) (or 1e9
  if they already reach 2e9) and any tier limit of −1 to 0 (the "broken" entries), restoring originals (only if
  still ours) when off and at unload.
  - expect: ATM accepts deposits up to $2B; Set bank above $2.1M sticks. Log: `bank limit ON - tier X (key Y) A -> B,
    other tiers C, N broken entries sanitized`; off: `bank limit - restored n of m limit entries`.
  - risk: wrong table/key → wrong entry patched (wrong limits somewhere else in cash data) until toggled off; a
    save made while on with >$2.1M may be clamped when loaded without it; a game data
    reload drops the patch silently.
- money.tiers (permanent): gives every non-owned tier item (excluding the add-on and −1 entries) x1 via the item
  give.
  - expect: "N bank tiers added, M already owned. Capacity about $X" (~$2.11M). Log: `tiers - give XXXXXXXX (key ...,
    limit ...) -> accepted` per tier, then `tiers - N given, ...`.
  - risk: if the pair layout is misread the items given may be other things (still real items, saved); granting
    tiers ahead of the story could confuse story scripts that grant them later (duplicates).
- money.repair: sanitizes −1 tier limits for the session, then if the add-on is owned removes it via the game's
  removal core (item 0x11D299E8, same arguments as cash removal), and pays any drop in bank back with PayInto.
  - expect: "Broken bank add-on removed, money kept" or "No broken bank add-on found". Log: `repair - add-on
    11D299E8 count n, ...`, `repair - remove add-on -> accepted, add-on now 0, bank A -> B`, `repair - re-credit ...`.
  - risk: the add-on may hold money that is not in the bank getter (lost); removal may be refused.

### Transfers, mailbox sweep, crypto (money.xfrom/xto/xamt/xfer, money.mail, money.crypto)
> Removed from the menu on 2026-12-20 at the user's request: `money.crypto` (Add 100 DacityCoin).

- Transfer: deposit into destination first (cash: item give; bank/stash: PayInto), measure what arrived, then
  withdraw exactly that from the source (cash: removal core, pocket; bank/stash: TakeFrom).
  - expect: "Moved $X". Log: `transfer cash -> bank N: deposit accepted, M arrived`, `transfer debit M from cash ->
    accepted, M left it`.
  - v1.3.0: every step reads the balances 1.2 s after the payment. Before, they were read at once, looked unchanged
    ("0 arrived"), and the source was never charged. If the source gives less, the rest is taken back out of the
    destination. Log: `transfer - cash gave only A of B, took C back from bank`.
  - risk: if the take-back fails too, money is duplicated (message "$X arrived but only $Y left the source"). Do
    not save, sleep or close the game during the ~3 s. Untested in game.
- Mailbox sweep: containers 0x10CBEFEC, 0x809F0363, 0xF8A15633, 0xFC1A7563, 0x1BC8DA6F. Waiting cash read with the record walker; deposit into bank, rest into cash, then TakeFrom
  the mailboxes. Same 1.2 s wait between steps since v1.3.0 (it could pay both bank and cash).
  - expect: "Swept $X from your mailbox drops". Log: `mailbox - k record(s), $N waiting`, `mailbox - waiting N,
    deposited M, debit planned P`.
  - risk: if the mailbox debit fails the cash is duplicated; mailbox containers may not have policies (nothing
    taken).
- Crypto: item give of 0x0662F5F3 (= joaat CURRENCY_CRYPTO_COIN_01) x100.
  - expect: "Added 100 DacityCoin (now N)". Log: `crypto +100 -> accepted, coins A -> B`.
  - risk: low (same give as the item giver).

### Game name table (shared by no fees, stack uncap, sell all, enterprises)
T = [image+0x99FED10]; proof: game code at 0x1E1CC6F `mov rcx,[rip→0x99FED10]; imul eax,[rcx+0x10],0x570`.
u32 [T+0x10] & 0xFFFFFFF groups (power of two ≤ 0x100000) at [T+0x18], 0x110 B: 16 control bytes (0x80 empty)
+ 16 slots {u32 id, …, char* name at +8}; h2 = id & 0x7F, start group (id >> 7) & (n-1), linear probing. A name is accepted only when joaat(lower(name)) == id.
Log: `money: game name table proven (bytes)`. Never-touch ids: a sorted table
(389 ids), copied as kNoTouch.

### No fees (money.nofees)
Buy list (P+0x30) records whose id is in its FEE_ set
(names starting FEE_, category 3) and not in the never-touch table; every cash price of
those records is written 0, restored on off. Ours: same, the FEE_ test is NameOf(record id).
Works with Free shopping (fees are restored first and re-applied last so originals survive).
- expect: service fees (garage, grooming...) cost $0; shop items unchanged. Log: `money: no fees on - N fee
  price(s) zeroed` (N > 0). N = -1 means the price list or the name table was not readable.
- risk: low (same reversible price patch as free shopping). If no record has a FEE_ name, N = 0.

### Stack uncap (money.stack, multiplier 1.5x-50x)
Registry R = [0xABB75A0] item records [R+0x58] (u16 R+0x60), 0x68 B; limit
list +0x48 (u16 +0x50), entries 16 B {i64 limit}. Skips id 0, cash, never-touch ids, unnamed items, names
starting CURRENCY_/BANK_/CHARACTER/BASE_/SP_/ROOT_/PROPERTY_/GARAGE_/STORED_/WARDROBE/WEAPON_CONTAINER/
PHONE_MOD_CONTAINER/DEBUG_/TEST_, CONTAINER_ (except CONTAINER_CARRIABLE_/CONTAINER_LIFTABLE_) and any
name containing STORAGE. Limits 2..998 become min(999, max(v, round(v*x))).
Not ported: an extra blocklist (unknown contents).
- expect: more of each consumable/valuable per bag or pocket stack. Log: `money: stack uncap on x3.0 - N
  stack limits raised`, off: `restored A of B stack limits`. Re-applied if the registry array moves.
- risk: the limits live in shared item data: after switching off, stacks above the old cap may be cut or
  dropped by the game (also after load). The 16-byte limit entries may hold other kinds of limits (the same
  list holds the bank tiers for cash) - some may not be stack sizes.

### Sell all (money.sellall)
Carried stacks via S = [Component(player,0x26)+0x10]: u32 [S+0x60]&0xFFFFFFF
groups (≤ 0x1000) at [S+0x68], 0x190 B = 16 control + 16 × 0x18 slots (slot+0 = instance); instance +0x18
i64 count, +0x30 parent, +0x38 → u32 item at +8. Stacks in (or two
levels under) a container of type 0x5D9DE759 are skipped. Sellable = named VALUABLE_/COMMODITY_/GOODS_, not
MISSION/QUEST/STORY/HEIST, not CURRENCY_/KEY_/KEYS_/DOCUMENT_/WEAPON/GARMENT_, not stack-excluded. Price = first cash price of the item's sell record (P+0x60). Removal: the removal core
0x2EC18F0 with mode 0xA1212100, reason
0x644AFCBE, flags 0, at most 48 items. The trainer does not pay first: we read the pocket 1.2 s later and
pay the computed value only if the pocket did not grow.
- expect: "Sold N stacks (M items) worth $X". Log per item `sell all - NAME xN at $P -> removed`, then
  `sell all - N stack(s), M item(s), value $X, game paid G[, trainer paid the value]`.
- risk: if the game pays later than 1.2 s you get paid twice; the trainer's payment only fits under the
  pocket cap (rest lost); items are removed even if no payment fits.

### Enterprises (money.ent page: scan, list, max milestones, claim, max tier)
Definitions: game fn 0x2AF84B0 (bytes proven) = binary search over u16 [0x7BD1B98] entries at [0x7BD1B90],
0xF0 B, u32 id; milestones +0xB0 (u16 +0xB8, 16 B, u32 id), tiers +0xC0 (u16 +0xC8, 0x24 B, u32 id). Active: game fn 0x2ACE490 swiss table u32 groups at 0x7BD1C78, groups [0x7BD1C80],
0xA10 B (16 ctrl + 16 × 0xA0, u32 id first). Online-only names (MP_/NET_/ONLINE_/MULTIPLAYER/DLC_/BONUS_/ULTIMATE)
are left out. Natives: max = 0x581750061E0C2116(ent, ms) + 0x1D7FBA4C5BE761AA(ent, ms,
true) + 0xF3DDB629AF1F6698(ent, ms); claim = 0x468C4356AD8674E6(ent, ms) + 0xF3DDB629AF1F6698(ent, ms);
tier = 0x77949F0967B23000(ent, tier id) for each tier in list order. Milestones could be split into
two lists by state; we apply to all (calls on done ones should return false).
- expect: scan "A active of N enterprises"; actions report counts. Log: `money: enterprises - N defined, L
  listed, A active`, `enterprise XXXXXXXX max - k milestone(s): registered a, completed b, unlocked c`,
  `set k tier(s) in order, n accepted`.
- risk: natives only checked to exist (no handler proof); setting every tier in order or completing
  milestones of an enterprise the story has not opened may confuse its scripts or missions. Save first.

### Infinite re-loot nearby (money.reloot) and rich NPC pockets (money.rich)
Pools: objects [0xABBE7E0] (game code 0x88AEBE), peds
[0xABB6918] (game code 0x14CB); layout as in vehicle_theft (items, stride +8, count +0xC, flags +0x28, mask
+0x30); position at +0x70. Handle: game fn 0x2A6520(entity, &h, 2) (same proof as vehicle_theft).
Re-loot every 1 s: up to 40 objects and 20 peds within 25 m whose u32 [e+0xEC] has bit 0x10000, native
0x700167729430A0C2(handle, false) (handler bytes proven). Rich every 1 s: up
to 24 peds within 35 m, not the player, archetype [e+0x20] u32 +0x264 = 0 or 0xF6A70676 (human), component
0x20 present, not done yet: native 0x797B3E4A563769F1(handle, 65535) (handler proven).
- expect: re-loot: looted safes/stashes/bodies can be searched again; log `re-loot - cleared the looted flag
  N time(s) in the last 10 s`. Rich: log `rich NPCs - N ped(s) now carry $65,535`; robbing/looting pays it.
- risk: some looted props may only refresh on reload; mission props could be re-looted (duplicate story
  items); robbing NPCs raises your wanted level as usual. Log `world pools NOT proven` = both stay idle.

## Limits (shown in the descriptions)
- Bank: the account opens during the story; its capacity grows with story bank upgrades, up to $2,110,000 for all finite tiers. The planner only plans what fits, the rest is not added; the message reports the real balance. A not-open account plans nothing ("opens later in the story").
- Stash: appears as the story progresses (safehouse/motel/apartment); the safehouse stash appears to share the cash limit (which also grows with progression). Only what fits goes in.
- Pocket cash: capped by the story (the user's 1.0.2.1 log: $20,000 early on, "add 5000 -> refused, cash 20000").
- Every payment is a real game transaction and is saved with the game: the descriptions ask for a manual save first.

## ATM screen (not in the trainer: removed in v1.3.0, notes for a future try)
The game's UI is a set of apps held by a manager (`[image+0x9E24E10]`: `+0x20` {u32 id, app*}[] sorted by id, `+0x28` u16
count); ids are name hashes ("map", "pause_menu", "shop_menu", "atm" = 0x81B00DFB). Launch 0x1DB5050 (id, entry), is active
0x1883D80 (id), close 0x44D0B30 (id, 0).
- Tried 1: natives 0xC05AC6E32BFBAC7F / 0xD37D3779046E96A2 / 0xD89EAB9077B010AB. They show a named *slide deck* in app
  0xA053BDA2, not an app. Nothing happens.
- Tried 2: launch 0x1DB5050("atm", 0). The app becomes active at once (result 0) but draws nothing. Using a real ATM 40 s later
  crashed: null object read (field +0x40) in the script interpreter, title+0x3DE5770. Likely cause: the app was active without
  the data the ATM script prepares for it. **Do not launch it bare.**
- Recorded at a real ATM (2026-12-25 log, two uses, no crash without our launch): one launch call per use, ("atm", entry
  0xFD357DE8), result 0; the app is active until the player leaves. No script program starts or ends, so an already running
  one drives it. The entry is not in the exe and its name is unknown. Recorded with a pass-through hook on 0x1DB5050 plus a
  0.1 s poll of the active apps and script threads.
- Tried 3: launch with that entry, on foot, no other ATM in use. Launch accepted (result 0, app active), but the user saw no
  working ATM and the game closed the app by itself after 3.2 s. So the entry alone is not enough: the ATM script most likely
  has to prepare data or keep the app alive (not proven).
- Next step for a future try: at a real ATM, trace the native calls the ATM script makes just before and after the launch
  (launch native handler 0x5BABCC0), and compare with a bare launch. Or start the ATM script's own interaction instead of the app.
- Proofs that matched 1.0.2.1:
  - launch `41 56 56 57 53 48 83 EC 48 89 D3 89 CE E8 ?? ?? ?? ?? 48 85 C0 74 29 4C 8D 74 24 2C 89 DA 48 89 C7 4C 89 F1`
  - active `56 48 83 EC 20 89 CE E8 ?? ?? ?? ?? 48 85 C0 74 15 0F B7 50 28 48 8B 48 20 41 89 F0 48 83 C4 20 5E E9`
  - close `56 53 48 83 EC 28 89 D3 89 CE E8 ?? ?? ?? ?? 48 85 C0 74 0F 89 F1 89 DA 48 83 C4 28 5B 5E E9`
