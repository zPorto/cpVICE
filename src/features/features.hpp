#pragma once
// cpVICE - feature group registration.
//
//   CPV_GROUP(Vehicles, 40) {
//     i18n::Add(kStrings);
//     auto& p = ui::Tab("vehicle");
//     p.Toggle("veh.god", &g_god, [](bool on){ ... });
//     script::Every("veh.tick", []{ ... });
//   }
//
// Groups are built in ascending order once the menu exists (before the game is ready:
// Build() must not call natives - only register items, strings and ticks).
#include "../core/common.hpp"
#include "../game/game.hpp"
#include "../game/world.hpp"
#include "../ui/menu.hpp"
#include "../ui/i18n.hpp"

namespace cpv::features {
using BuildFn = void (*)();
struct Reg { Reg(const char* name, int order, BuildFn fn); };
void BuildAll();
void ShutdownAll();
// Called at unload so groups can restore patches/tunables they changed.
int OnShutdown(std::function<void()> fn);
}  // namespace cpv::features

#define CPV_GROUP(name, order)                                                     \
  static void cpv_build_##name();                                                  \
  static ::cpv::features::Reg cpv_reg_##name(#name, order, &cpv_build_##name);     \
  static void cpv_build_##name()
