# cpVICE documentation

## Features (`features/`)
One note per feature group: how each item reaches the game, whether it is proven or experimental,
what to expect in game, the risks and the log lines to look for.

| Note | Menu | Source |
|---|---|---|
| [activity_bars.md](features/activity_bars.md) | Player: Unlimited stamina (incl. gym / activity bars), Infinite breath | `src/features/player/player.cpp`, `activity_bars.cpp` |
| [player_extra.md](features/player_extra.md) | Player: infinite health, heal, armour, protection, character | `src/features/player/player_extra.cpp` |
| [focus.md](features/focus.md) | Player: Infinite focus (experimental) | `src/features/player/focus.cpp` |
| [heat.md](features/heat.md) | Player > Police: clear police identification and search area (experimental) | `src/features/player/heat.cpp` |
| [movement.md](features/movement.md) | Movement and extra teleports | `src/features/player/movement.cpp` |
| [money.md](features/money.md) | Money & items | `src/features/money/money.cpp` |
| [weapons.md](features/weapons.md) | Weapons: give, ammo, damage, loadouts | `src/features/weapons/weapons.cpp` |
| [weapon_handling.md](features/weapon_handling.md) | Weapons > Weapon handling and combat | `src/features/weapons/weapon_handling.cpp`, `weapon_hooks.cpp` |
| [vehicle.md](features/vehicle.md) | Vehicle tools, nitro and spawner | `src/features/vehicle/vehicle_tools.cpp`, `vehicle_nitro.cpp`, `vehicle_fuel.cpp`, `vehicle_spawn.cpp` |
| [vehicle_theft.md](features/vehicle_theft.md) | Vehicle > Car theft | `src/features/vehicle/vehicle_theft.cpp` |
| [vehicle_mods.md](features/vehicle_mods.md) | Vehicle > Handling, wheels, look, mod shop | `src/features/vehicle/vehicle_mods.cpp`, `vehicle_tuning.cpp` |
| [stats.md](features/stats.md) | Player > Character > Stats & daily activities: Muscle/Cardio/Focus levels, today's workouts and the level ring, Focus points, Never hungry (experimental) | `src/features/player/stats.cpp` |
| [debug_lab.md](features/debug_lab.md) | Debug lab (debug mode only): change recorder, value scanner, pointer finder | `src/features/debug/lab.cpp` |

## Reverse engineering (`reverse-engineering/`)
- [HANDBOOK.md](reverse-engineering/HANDBOOK.md): how the engine is reached and the porting rules.
- [NATIVES.md](reverse-engineering/NATIVES.md): every native verified on game 1.0.2.1, with argument layouts.
