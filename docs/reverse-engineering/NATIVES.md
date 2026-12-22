# Verified natives — GTA VI 1.0.2.1 (Xbox Series title, game_scarlett_master.exe)

Arguments are packed one after the other at 8-byte alignment. Scalars take 8 bytes. Vec3
(x,y,z,w floats) and entity Handles take 16 bytes inline. Each layout below was read from the
handler's disassembly (`tools/reverse-engineering/nat.sh <hash>`).

| Hash | Signature | Used by |
|---|---|---|
| 0x2DFE46C8D8A0DAA1 | (u8 player, 0xFF = local) → Handle | world::PlayerPed |
| 0x4696A1E656B0C1F5 | () → Handle (current vehicle) | world::PlayerVehicle |
| 0x95BE623A0D24F67E | (Handle, int 0) → Vec3 velocity | world::Velocity |
| 0x91692E90E3664484 | (Handle, Vec3 velocity) | world::SetVelocity |
| 0xEE3A097B6582F6EB | (Handle ped, Handle veh, int seat) | world::PutPedInVehicle |
| 0x3C0878C4D64CF2F8 | () → Vec3 waypoint (zero if none) | world::Waypoint |
| 0x88FE2CC95483DAE3 | (int h, int m, int s) clock advance | world::ClockSet |
| 0x5ACC207E04945AEF | (Handle) → float speed m/s | world::Tick (snapshot) |

### Player natives (names from the reference's route table, `routes.tsv`)
"Player" natives take the player's **ped** Handle, which is what the reference passes too.

| Hash | Name | Signature |
|---|---|---|
| 0x3CDC5451252F7504 | SET_PLAYER_INVINCIBLE | (Handle ped, bool) |
| 0x3BD903475A3C78C9 | SET_ENTITY_INVINCIBLE | (Handle, bool) |
| 0x9076F4470511F663 | SET_ENTITY_PROOFS | (Handle, u8 mask, bool). Mask bits: bullet 0x1, fire 0x2, explosion 0x4, melee 0x10 |
| 0xA95AB1D54ED7C88F | SET_PED_CAN_RAGDOLL | (Handle, bool) |
| 0x76405DE098A97F2F | SET_PED_STAMINA_FULL_FRACTION | (Handle, float) |
| 0x54B629567F80CD9A | SET_PED_TO_RAGDOLL | (Handle, params*) → bool. params: u32 type (0x4349E22B = relax), u32 min ms, u32 max ms, then zeros (0x80 bytes) |
| 0x88C97E5E37D82C5F | SET_PLAYER_WANTED_LEVEL | (Handle ped, int) |
| 0x8A0947B3918CD635 | CLEAR_PED_TASKS_IMMEDIATELY | (Handle) |
| 0xAF7AB7A9697D509F | SET_TIME_SCALE | (float) |
| 0x5A5BA7E8701DD98A | CLEAR_PED_BLOOD_DAMAGE | (Handle) |
| 0x597BAD5A9A7A26AA | CLEAR_PED_ENV_DIRT | (Handle) |
| 0x255BC181638DF889 | CLEAR_PED_WETNESS | (Handle) |
| 0x2DA8E55FBB349BB8 | SET_PED_WETNESS_HEIGHT | (Handle, float metres) |
| 0xFC75A31343651E99 | PLAY_PAIN | (Handle, int type 0-13, float, bool) |
| 0x6BF04F17565BE3E1 | DISABLE_PED_PAIN_AUDIO | (Handle, bool) |

Mapped, not used yet:
- Animation dictionaries: 0xF280EAF2AC80BB34 DOES_ANIM_DICT_EXIST(u32) → bool, 0xCDE06B4B579D5D52 REQUEST_ANIM_DICT(u32), 0xFF64BF35D8009017 HAS_ANIM_DICT_LOADED(u32) → bool, 0xAC5CC2B9B89CEBAF REMOVE_ANIM_DICT(u32).
- 0xB818030E885E113A TASK_PLAY_ANIM (layout not decoded yet), 0x2BF15FF56800C95E STOP_ANIM_TASK(Handle, u32 dict, u32 clip, float), 0xE9500D321E10C3ED CLEAR_PED_TASKS(Handle, bool).
- 0xEDD6EAB0ADB4ABC9 TASK_START_SCENARIO_IN_PLACE (layout not decoded), 0x5363FF121E19A357 PLAY_FACIAL_ANIM(Handle, u32, u32), 0xE114E7D08D9DA933 CLEAR_FACIAL_IDLE_ANIM_OVERRIDE(Handle).
- The animation streaming natives need a borrowed script-thread context (see "Script context" below).

Named in the reference trainer but with the layout not yet confirmed: see `named.tsv`.

## World natives (layout from the reference's call sites + game handlers)
| Hash | Use | Args |
|---|---|---|
| 0x27306B56B7FA2D4E | entity coords | (Handle, int bone 0) → Vec3 |
| 0x53E25C7ADC65CCAE | set entity coords | (Handle, Vec3, bool 1, bool 0, bool 0, float 0) |
| 0x394591B3F36240B7 | set coords no offset (unused) | (Handle, Vec3, bool, bool) |
| 0x5D9D3FC0230C96F5 | ground z | (Vec3, float* out) → bool |
| 0x9D5FCC36F5C8DF0E | request collision at coord | (Vec3) |
| 0x04D21127C5AD3A60 | set clock time | (int h, int m, int s, bool 0) |
| 0x5E2192A205C1C357 | set weather | (u32 joaat, u32 joaat, float 0, bool 1); names am_* |
| 0xAF7AB7A9697D509F | time scale | (float) |
| 0x03D84ECC9F9C8B14 0xC729E2B501205689 0x6F1E15F3E06E2BBB 0x5500241FDEFFE663 0x20E10293D13ADD21 0x1DF591DA54F2AAC0 0x5E3FC76785AA9EBC | population multipliers, per frame | (float) |
| 0x16CA1E254AE061BD | player breath | (u8 player 0, float 100) |
| 0xE4B883B7859ACA96 | knock-off-vehicle mode | (ped, int) 1 = never |
| 0x40BE3B9CE6EC01B3 | ped config flag | (ped, int 0x453, bool) true while belted |
| 0xFDF2CBC60573BE17 | clear GPS route | () |
| 0x6D028598F91FEBEC | set GPS route | (int 0, Vec3) |
| 0x294E68AB82610485 | freeze entity (moderate confidence) | (Handle, bool) |
| 0xEACAFCDC3907E032 / 0x453A5B27FB788D81 / 0xF710FD0F34B47934 | highlight mark / reset / value | (H, int) / () / (f). Needs an object-pool source |

## Still to map (the reference uses engine memory, not natives)
Heading, health/armour, weapons & ammo, money, model streaming and spawning, camera matrix,
raycast, object pool (for item highlight). `world.cpp` logs "not mapped for this game build yet" once.

## Script context (needed by streaming natives such as REQUEST_ANIM_DICT)
The reference borrows a live script thread while it calls those natives. The basic natives run without it, straight from the script-loop hook.
- Script threads: list at image+0x9DF7858, u16 count at +0x9DF7860. A usable thread has vtable image+0x6308290, state byte +0x344 == 2, id +0x348 != 0, program at +0x270 (hash at +0x10 != 0), handler at +0x378.
- TLS block = [gs:0x58][0]. +0x1458 u32 context index, +0x1470 context object, +0x1478 current script frame (0 while idle).
- Enter: `image+0x644B10(&saved{4,-1}, 2)` switches the context to slot 2, then `image+0x66080(thread, 0, &frame, 1, 0)` makes the thread current.
- Leave: `image+0x65FD0(&frame)`, then `image+0x644920(&saved)`.

## Engine memory (used by the reference for god mode, heal, breath, money)
- Ped health state (0 Healthy … 6 Dead) at healthComponent+0xA8. The component is resolved through the registry at image+0x4DB7B80 (reference fn 0x18015FFE0).
- Entity coords: 16 bytes at entity+0x70 = {float x, float y, float z, i16 dx, i16 dy}, where x += dx*k and y += dy*k.

## Engine anchors
- Native handlers: in `.pdata`, prologue `cmp dword [rcx+10h],0` + `js` → stub with `mov r64, imm64` (hash). That gives 6,818 handlers.
- Native lock: `0x14AAD44E0`; lock fn `0x140004B40`, unlock fn `0x144D9DAB0` (found from 2DFE46C8's handler).
- Script-thread update hook: RVA `0x4F677A0`, signature
  `41 57 41 56 56 57 55 53 48 83 EC 28 48 8D B1 10 07 00 00 48 89 CF 48 89 F1 E8 ?? ?? ?? ?? 8B AF 00 1A 00 00`.
- `docs/reverse-engineering/data/catalog.tsv`: the reference's 1,379 menu ids and pages. Use it as the parity checklist.
