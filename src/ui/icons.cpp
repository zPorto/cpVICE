// Icon per tab, sub-page, section and list, by menu id. The glyphs are in both Segoe Fluent Icons
// (Windows 11) and Segoe MDL2 Assets (Windows 10); the names are the ones Microsoft gives them.
#include "ui_internal.hpp"
#include <unordered_map>

namespace cpv::ui {
const char* IconOf(std::string_view id) {
  static const std::unordered_map<std::string_view, const char*> k = {
      // home
      {"root", "\uE80F"},                // Home
      {"ui.search", "\uE721"},           // Search
      {"ui.active", "\uE945"},           // LightningBolt
      {"ui.hotkeys", "\uE765"},          // KeyboardClassic
      {"ui.sep.play", "\uE7FC"},         // Game
      {"ui.sep.world", "\uE909"},        // World
      {"ui.sep.app", "\uE7F4"},          // TVMonitor
      {"player", "\uE77B"},              // Contact
      {"money", "\uE8C7"},               // PaymentCard
      {"weapon", "\uF272"},              // Bullseye
      {"move", "\uE805"},                // Walk
      {"teleport", "\uE707"},            // MapPin
      {"vehicle", "\uE804"},             // Car
      {"world", "\uE774"},               // Globe
      {"progress", "\uE7C1"},            // Flag
      {"hud", "\uE890"},                 // View
      {"settings", "\uE713"},            // Setting
      {"debug", "\uEBE8"},               // Bug
      // player
      {"pl.sec.survival", "\uE95E"},     // Health
      {"pl.sec.proofs", "\uEA18"},       // Shield
      {"pl.sec.police", "\uE781"},       // siren
      {"pl.sec.char", "\uE716"},         // People
      {"pl.x.stats", "\uE9D2"},          // AreaChart
      {"plx.sec.health", "\uEB52"},      // HeartFill
      {"plx.sec.protect", "\uE83D"},     // DefenderApp
      {"plx.sec.char", "\uE771"},        // Personalize
      {"plx.sec.stamina", "\uE945"},     // LightningBolt
      {"stats.sec.levels", "\uEAFC"},    // Market
      {"stats.sec.daily", "\uE787"},     // Calendar
      {"stats.sec.focus", "\uE734"},     // FavoriteStar
      // money
      {"money.sec.bal", "\uE8EF"},       // Calculator
      {"money.sec.cash", "\uE8C7"},      // PaymentCard
      {"money.sec.bankops", "\uE825"},   // Bank
      {"money.sec.limits", "\uE785"},    // Unlock
      {"money.sec.more", "\uE8AB"},      // Switch
      {"money.sec.shops", "\uE7BF"},     // ShoppingCart
      {"money.sec.econ", "\uEAFC"},      // Market
      {"money.ent", "\uE821"},           // Work
      {"pl.sec.items", "\uE7B8"},        // Package
      {"money.sec.items", "\uE7B8"},     // Package
      {"money.items", "\uE719"},         // Shop
      // weapons
      {"wep.sec.give", "\uE7BF"},        // ShoppingCart
      {"wep.sec.ammo", "\uE81E"},        // MapLayers
      {"wep.sec.damage", "\uECAD"},      // Calories
      {"wep.sec.loadout", "\uE74E"},     // Save
      {"wep.x.handling", "\uE9E9"},      // Equalizer
      {"wh.sec.aim", "\uF272"},          // Bullseye
      {"wh.sec.fire", "\uE945"},         // LightningBolt
      {"wh.sec.mag", "\uE81E"},          // MapLayers
      {"wh.sec.dmg", "\uECAD"},          // Calories
      {"wh.sec.look", "\uE790"},         // Color
      {"wh.sec.combat", "\uEA18"},       // Shield
      // movement, teleport, progress
      {"mv.sec.fly", "\uE709"},          // Airplane
      {"mv.sec.jump", "\uE898"},         // Upload (arrow up)
      {"mv.sec.water", "\uEB42"},        // Drop
      {"mv.tp.sec", "\uE8F0"},           // Directions
      {"tp.sec.quick", "\uE945"},        // LightningBolt
      {"tp.sec.saved", "\uE728"},        // FavoriteList
      {"tp.sec.map", "\uE819"},          // MapPin2
      {"pg.sec.how", "\uE897"},          // Help
      {"pg.sec.money", "\uE825"},        // Bank
      {"pg.sec.collect", "\uEADF"},      // CheckList
      {"pg.sec.city", "\uE821"},         // Work
      // vehicle
      {"veh.sec.protect", "\uEA18"},     // Shield
      {"veh.sec.drive", "\uEC4A"},       // SpeedHigh
      {"veh.x.care", "\uE90F"},          // Repair
      {"veh.x.sec.repair", "\uE90F"},    // Repair
      {"veh.x.sec.clean", "\uEA99"},     // Broom
      {"veh.x.drive", "\uEC4A"},         // SpeedHigh
      {"veh.x.sec.power", "\uE7E8"},     // PowerButton
      {"vmod.sec.tyres", "\uE81D"},      // Location (ring)
      {"vfuel.sec", "\uEB42"},           // Drop
      {"vnitro.sec", "\uECAD"},          // Calories (flame)
      {"veh.x.spawn", "\uE710"},         // Add
      {"veh.x.sec.spawncat", "\uE71C"},  // Filter
      {"veh.x.sec.spawnopt", "\uE9E9"},  // Equalizer
      {"veh.x.sec.spawned", "\uE804"},   // Car
      {"veh.x.theft", "\uE8D7"},         // Permissions (key)
      {"veh.theft.sec.aim", "\uF272"},   // Bullseye
      {"veh.theft.sec.near", "\uE95A"},  // signal rings
      {"veh.theft.sec.mine", "\uE72E"},  // Lock
      {"veh.theft.more", "\uE781"},      // siren
      {"veh.theft.sec.save", "\uE74E"},  // Save
      {"veh.theft.sec.trk", "\uE93E"},   // Streaming
      {"veh.x.handling", "\uE9E9"},      // Equalizer
      {"vmod.sec.engine", "\uE9F5"},     // Processing (gears)
      {"vmod.sec.grip", "\uE7AD"},       // Rotate
      {"vmod.sec.body", "\uE804"},       // Car
      {"veh.x.wheels", "\uE81D"},        // Location (ring)
      {"vmod.sec.wheels", "\uE81D"},     // Location (ring)
      {"veh.x.look", "\uE793"},          // Light
      {"vmod.sec.neon", "\uEA80"},       // Lightbulb
      {"vmod.sec.lights", "\uE706"},     // Brightness
      {"vmod.sec.tint", "\uE7E6"},       // Highlight
      {"vmod.sec.surface", "\uEB42"},    // Drop
      {"vmod.sec.extras", "\uEA86"},     // Puzzle
      {"veh.x.tune", "\uEC7A"},          // DeveloperTools
      {"vtune.sec.auto", "\uE945"},      // LightningBolt
      {"vtune.sec.parts", "\uEA86"},     // Puzzle
      {"veh.x.paint", "\uE790"},         // Color
      {"vtune.sec.rainbow", "\uE753"},   // Cloud
      {"veh.x.plate", "\uE8AC"},         // Rename
      // world, hud
      {"wld.sec.time", "\uE823"},        // Recent (clock)
      {"wld.sec.weather", "\uE753"},     // Cloud
      {"wld.sec.pace", "\uE716"},        // People
      {"hud.sec.gauges", "\uEC49"},      // SpeedMedium
      {"hud.sec.units", "\uECC6"},       // Ruler
      {"hud.sec.clock", "\uE823"},       // Recent (clock)
      // settings, hotkeys
      {"set.sep.general", "\uE713"},     // Setting
      {"set.sep.look", "\uE771"},        // Personalize
      {"set.sep.trainer", "\uE946"},     // Info
      {"set.binds", "\uE765"},           // KeyboardClassic
      {"set.layout", "\uE8A1"},          // PreviewLink (layout)
      {"set.sep.place", "\uE9A6"},       // FitPage
      {"set.sep.style", "\uE790"},       // Color
      {"set.sep.reset", "\uE7A7"},       // Undo
      {"hk.add", "\uE765"},              // KeyboardClassic
      {"hk.sep.general", "\uE713"},      // Setting
      {"hk.sep.add", "\uE765"},          // KeyboardClassic
      {"hk.sep.list", "\uE8FD"},         // BulletedList
      {"hk.sep.manage", "\uE90F"},       // Repair
      // debug lab
      {"lab.adv", "\uEC7A"},             // DeveloperTools
      {"lab.sec.auto", "\uE721"},        // Search
      {"lab.sec.adv", "\uEC7A"},         // DeveloperTools
      {"lab.sec.scan", "\uE721"},        // Search
      {"lab.sec.pick", "\uE8B0"},        // Mouse
      {"lab.sec.rec", "\uE7C8"},         // Record
      {"lab.sec.src", "\uE890"},         // View
  };
  auto f = k.find(id);
  return f == k.end() ? nullptr : f->second;
}
}  // namespace cpv::ui
