// cpVICE - entry point. All setup runs on a bootstrap thread (never inside DllMain).
#include "core/common.hpp"
#include "game/game.hpp"
#include "game/engine.hpp"
#include "game/world.hpp"
#include "game/watch.hpp"
#include "render/overlay.hpp"
#include "features/features.hpp"
#include "ui/ui_internal.hpp"

using namespace cpv;

static HMODULE g_self = nullptr;
static std::atomic<bool> g_started{false};

// The injector unloads us by signalling "Local\cpVICE.unload.<pid>" (see injector/main.cpp).
// A watcher thread turns that into the same request the menu's Unload row makes.
static HANDLE g_unloadEvent = nullptr, g_unloadWatcher = nullptr;

static DWORD WINAPI UnloadWatcher(void*) {
  if (WaitForSingleObject(g_unloadEvent, INFINITE) == WAIT_OBJECT_0 && !ui::UnloadRequested()) {
    Log("unload requested by the injector");
    ui::RequestUnload();
  }
  return 0;
}

static void StartUnloadWatcher() {
  wchar_t name[64];
  swprintf_s(name, L"Local\\cpVICE.unload.%lu", GetCurrentProcessId());
  g_unloadEvent = CreateEventW(nullptr, TRUE, FALSE, name);
  if (!g_unloadEvent) { Log("unload event could not be created (%lu)", GetLastError()); return; }
  ResetEvent(g_unloadEvent);  // left over from an earlier load in this process
  g_unloadWatcher = CreateThread(nullptr, 0, UnloadWatcher, nullptr, 0, nullptr);
}

static void StopUnloadWatcher() {
  if (!g_unloadEvent) return;
  SetEvent(g_unloadEvent);  // wake the watcher so it leaves our code before the DLL is freed
  if (g_unloadWatcher) { WaitForSingleObject(g_unloadWatcher, 2000); CloseHandle(g_unloadWatcher); }
  CloseHandle(g_unloadEvent);
  g_unloadEvent = g_unloadWatcher = nullptr;
}

static void WaitUnload() {
  while (!ui::UnloadRequested()) Sleep(100);
  Log("unload requested");
  features::ShutdownAll();
  watch::Shutdown();
  ui::Save();
  engine::RemoveScriptHook();
  for (int i = 0; i < 200 && engine::ScriptHookUsers() > 0; i++) Sleep(10);
  overlay::Shutdown();
  engine::HooksShutdown();
  Sleep(200);
  StopUnloadWatcher();
  Log("unloaded");
  RemoveCrashLog();
}

static DWORD WINAPI Bootstrap(void*) {
  InstallCrashLog();
  Log("%s %s starting", CPV_NAME, CPV_VERSION);
  StartUnloadWatcher();
  const bool useOverlay = DebugFlag("overlay"), useScript = DebugFlag("script");
  Log("debug.ini: overlay=%d script=%d input=%d worldtick=%d", useOverlay, useScript, DebugFlag("input"), DebugFlag("worldtick"));
  if (!engine::HooksInit()) { Log("MinHook init failed"); FreeLibraryAndExitThread(g_self, 0); }
  ui::Init();
  features::BuildAll();
  ui::AfterBuild();
  if (useOverlay) overlay::Install();
  else Log("overlay: off in debug.ini - the menu will not be drawn");

  bool image = engine::LocateImage(10 * 60 * 1000);
  size_t natives = image ? engine::BuildNatives() : 0;
  bool hooked = false;
  if (!useScript) Log("script: off in debug.ini - features that touch the game stay idle");
  else hooked = natives && engine::InstallScriptHook();
  ui::SetStatus(image, natives, hooked);
  Log("game: image=%d natives=%zu scripthook=%d", image, natives, hooked);

  if (hooked) {
    // Wait for the player to exist before restoring saved toggles.
    for (int i = 0; i < 6000 && !world::Snap().valid && !ui::UnloadRequested(); i++) Sleep(100);
    ui::ApplyRestored();
    ui::NotifyKey("ui.ready");
  } else {
    ui::NotifyKey("ui.notready");
  }
  WaitUnload();
  FreeLibraryAndExitThread(g_self, 0);
}

static void Start() {
  if (g_started.exchange(true)) return;
  if (HANDLE t = CreateThread(nullptr, 0, Bootstrap, nullptr, 0, nullptr)) CloseHandle(t);
}

// Hosts that announce the title mapping call this; plain injection uses DllMain.
extern "C" __declspec(dllexport) void victory_on_title_mapped(void*) { Start(); }

BOOL WINAPI DllMain(HMODULE mod, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    g_self = mod;
    DisableThreadLibraryCalls(mod);
    Start();
  }
  return TRUE;
}
