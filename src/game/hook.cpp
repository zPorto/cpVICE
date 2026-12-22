// Inline detours (MinHook) with name bookkeeping.
#include "engine.hpp"
#include <windows.h>
#include <map>
#include "MinHook.h"

namespace cpv {
namespace {
std::mutex g_mx;
std::map<std::string, uintptr_t> g_hooks;
bool g_init = false;
}  // namespace

bool engine::HooksInit() {
  std::lock_guard lk(g_mx);
  if (g_init) return true;
  MH_STATUS s = MH_Initialize();
  g_init = (s == MH_OK || s == MH_ERROR_ALREADY_INITIALIZED);
  if (!g_init) Log("hook: MinHook init failed (%d)", (int)s);
  return g_init;
}

void engine::HooksShutdown() {
  std::lock_guard lk(g_mx);
  if (!g_init) return;
  MH_DisableHook(MH_ALL_HOOKS);
  for (auto& [n, t] : g_hooks) MH_RemoveHook((void*)t);
  g_hooks.clear();
  MH_Uninitialize();
  g_init = false;
}

bool hook::Create(const char* name, uintptr_t target, void* detour, void** original, bool enable) {
  if (!engine::HooksInit() || !target) return false;
  std::lock_guard lk(g_mx);
  if (g_hooks.count(name)) { Log("hook: '%s' already exists", name); return false; }
  MH_STATUS s = MH_CreateHook((void*)target, detour, original);
  if (s != MH_OK) { Log("hook: '%s' create failed at %p (%s)", name, (void*)target, MH_StatusToString(s)); return false; }
  if (enable && (s = MH_EnableHook((void*)target)) != MH_OK) {
    Log("hook: '%s' enable failed (%s)", name, MH_StatusToString(s));
    MH_RemoveHook((void*)target);
    return false;
  }
  g_hooks[name] = target;
  Log("hook: '%s' installed at %p", name, (void*)target);
  return true;
}

bool hook::Enable(const char* name, bool on) {
  std::lock_guard lk(g_mx);
  auto it = g_hooks.find(name);
  if (it == g_hooks.end()) return false;
  return (on ? MH_EnableHook((void*)it->second) : MH_DisableHook((void*)it->second)) == MH_OK;
}

void hook::Remove(const char* name) {
  std::lock_guard lk(g_mx);
  auto it = g_hooks.find(name);
  if (it == g_hooks.end()) return;
  MH_DisableHook((void*)it->second);
  MH_RemoveHook((void*)it->second);
  g_hooks.erase(it);
  Log("hook: '%s' removed", name);
}

bool hook::Has(const char* name) {
  std::lock_guard lk(g_mx);
  return g_hooks.count(name) != 0;
}
}  // namespace cpv
