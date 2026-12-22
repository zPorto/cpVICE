// Script-thread access.
//
// RVA 0x4F677A0 is the title's script-thread update: it locks the manager (+0x710), walks the
// ring of 300 script threads and runs the active ones. We detour it, call the original, then
// run our queued jobs and per-tick tasks on the same thread, so natives see a normal script
// environment. A 12-byte proof guards the RVA; a unique signature is the fallback.
#include "engine.hpp"
#include "world.hpp"
#include <windows.h>
#include <deque>
#include <algorithm>

namespace cpv {
namespace {
constexpr uint32_t kScriptLoopRva = 0x4F677A0;
constexpr const char* kScriptLoopProof = "41 57 41 56 56 57 55 53 48 83 EC 28";
constexpr const char* kScriptLoopSig =
    "41 57 41 56 56 57 55 53 48 83 EC 28 48 8D B1 10 07 00 00 48 89 CF 48 89 F1 E8 ?? ?? ?? ?? 8B AF 00 1A 00 00";

using LoopFn = uint64_t(__fastcall*)(void*, void*, void*, void*);
LoopFn g_orig = nullptr;
uintptr_t g_target = 0;
std::atomic<bool> g_live{false};
std::atomic<long> g_users{0};
std::atomic<uint64_t> g_ticks{0};
thread_local bool t_onScript = false;
bool g_worldTick = true;

std::mutex g_qMx;
std::deque<script::Job> g_queue;

struct Task { int id; std::string name; script::Job fn; int faults = 0; bool dead = false; };
std::mutex g_tMx;
std::vector<Task> g_tasks;
int g_nextId = 1;

void CallJob(void* p) { (*static_cast<script::Job*>(p))(); }
bool Guarded(void (*fn)(void*), void* p) {
  __try {
    fn(p);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}
bool RunGuarded(script::Job& j) {
  try {
    return Guarded(&CallJob, &j);
  } catch (...) {
    return false;
  }
}

void WorldTick(void*) { world::Tick(); }

uint64_t __fastcall LoopHook(void* a, void* b, void* c, void* d) {
  g_users.fetch_add(1);
  Crumb("script loop: first call (before the game's own update)");
  uint64_t r = g_orig(a, b, c, d);
  if (g_live.load(std::memory_order_relaxed)) {
    Crumb("script loop: the game's update returned, running our jobs");
    t_onScript = true;
    g_ticks.fetch_add(1);
    engine::RunScriptJobs();
    t_onScript = false;
    Crumb("script loop: first tick of our jobs finished");
  }
  g_users.fetch_sub(1);
  return r;
}
}  // namespace

void engine::RunScriptJobs() {
  static int worldFaults = 0;
  if (g_worldTick && worldFaults < 5 && !Guarded(&WorldTick, nullptr)) {
    if (++worldFaults == 5) Log("script: world tick faulted 5 times - disabled");
  }
  // One-shot jobs.
  std::deque<script::Job> jobs;
  {
    std::lock_guard lk(g_qMx);
    jobs.swap(g_queue);
  }
  for (auto& j : jobs)
    if (!RunGuarded(j)) Log("script: a queued job faulted");
  // Per-tick tasks (copy the list so tasks may register/stop others).
  std::vector<std::pair<int, script::Job*>> run;
  {
    std::lock_guard lk(g_tMx);
    for (auto& t : g_tasks)
      if (!t.dead) run.emplace_back(t.id, &t.fn);
  }
  for (auto& [id, fn] : run) {
    script::Job copy;
    {
      std::lock_guard lk(g_tMx);
      auto it = std::find_if(g_tasks.begin(), g_tasks.end(), [&](const Task& t) { return t.id == id; });
      if (it == g_tasks.end() || it->dead) continue;
      copy = it->fn;
    }
    bool ok = RunGuarded(copy);
    std::lock_guard lk(g_tMx);
    auto it = std::find_if(g_tasks.begin(), g_tasks.end(), [&](const Task& t) { return t.id == id; });
    if (it == g_tasks.end()) continue;
    if (ok) it->faults = 0;
    else if (++it->faults >= 3) {
      it->dead = true;
      Log("script: task '%s' faulted 3 times in a row - switched off for this session", it->name.c_str());
    }
  }
  std::lock_guard lk(g_tMx);
  g_tasks.erase(std::remove_if(g_tasks.begin(), g_tasks.end(), [](const Task& t) { return t.dead && t.fn == nullptr; }), g_tasks.end());
}

bool engine::InstallScriptHook() {
  uintptr_t t = game::Rva(kScriptLoopRva);
  if (!mem::Match(t, kScriptLoopProof)) {
    Log("script: loop proof failed at RVA 0x%X - scanning", kScriptLoopRva);
    t = mem::Scan(kScriptLoopSig);
  }
  if (!t) { Log("script: script loop not found - natives unavailable"); return false; }
  uint8_t first = 0;
  mem::Read(t, &first, 1);
  if (first == 0xE9 || first == 0xCC) {
    Log("script: the script loop is already hooked by another tool (0x%02X) - refusing", first);
    return false;
  }
  g_worldTick = DebugFlag("worldtick");
  if (!hook::Create("script_loop", t, (void*)&LoopHook, (void**)&g_orig)) return false;
  g_target = t;
  g_live = true;
  return true;
}

void engine::RemoveScriptHook() {
  g_live = false;
  if (g_target) hook::Remove("script_loop");
  g_target = 0;
}
bool engine::ScriptHookLive() { return g_live; }
long engine::ScriptHookUsers() { return g_users; }

// ---- script:: -----------------------------------------------------------------------------
void script::Run(Job job) {
  if (!job) return;
  std::lock_guard lk(g_qMx);
  if (g_queue.size() < 4096) g_queue.push_back(std::move(job));
}

int script::Every(const char* name, Job fn) {
  std::lock_guard lk(g_tMx);
  int id = g_nextId++;
  g_tasks.push_back({id, name ? name : "?", std::move(fn)});
  return id;
}

void script::Stop(int id) {
  std::lock_guard lk(g_tMx);
  for (auto& t : g_tasks)
    if (t.id == id) { t.dead = true; t.fn = nullptr; }
}

bool script::OnThread() { return t_onScript; }
uint64_t script::Ticks() { return g_ticks; }

bool script::RunSync(Job job, uint32_t timeoutMs) {
  if (t_onScript) { RunGuarded(job); return true; }
  if (!g_live) return false;
  auto done = std::make_shared<std::atomic<bool>>(false);
  Run([job = std::move(job), done]() mutable { RunGuarded(job); done->store(true); });
  uint64_t t0 = NowMs();
  while (!done->load()) {
    if (NowMs() - t0 > timeoutMs) return false;
    Sleep(1);
  }
  return true;
}
}  // namespace cpv
