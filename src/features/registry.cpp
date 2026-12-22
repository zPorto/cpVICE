#include "features.hpp"
#include <algorithm>

namespace cpv::features {
namespace {
struct G { const char* name; int order; BuildFn fn; };
std::vector<G>& Groups() { static std::vector<G> g; return g; }
std::vector<std::function<void()>>& Downs() { static std::vector<std::function<void()>> d; return d; }
}  // namespace

Reg::Reg(const char* name, int order, BuildFn fn) { Groups().push_back({name, order, fn}); }

void BuildAll() {
  auto& g = Groups();
  std::stable_sort(g.begin(), g.end(), [](const G& a, const G& b) { return a.order < b.order; });
  for (auto& x : g) {
    try { x.fn(); } catch (...) { Log("features: group %s failed to build", x.name); }
  }
  Log("features: %zu groups built", g.size());
}

int OnShutdown(std::function<void()> fn) { Downs().push_back(std::move(fn)); return (int)Downs().size(); }

void ShutdownAll() {
  auto& d = Downs();
  for (auto it = d.rbegin(); it != d.rend(); ++it) {
    try { (*it)(); } catch (...) {}
  }
  d.clear();
}
}  // namespace cpv::features
