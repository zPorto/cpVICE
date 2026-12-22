#pragma once
// Internal engine bootstrap (not for feature code).
#include "game.hpp"

namespace cpv::engine {
// Blocks until the title image is mapped (or timeout). Logs how it was found.
bool LocateImage(uint32_t timeoutMs);
// Walks the title's .pdata and fingerprints native handlers.
size_t BuildNatives();
// Detours the script-thread update so script jobs run on the game's script thread.
bool InstallScriptHook();
void RemoveScriptHook();
bool ScriptHookLive();
// Threads currently executing inside our script hook.
long ScriptHookUsers();
// Hook bookkeeping.
bool HooksInit();
void HooksShutdown();
// Run all queued script jobs (called from the hook).
void RunScriptJobs();
}  // namespace cpv::engine
