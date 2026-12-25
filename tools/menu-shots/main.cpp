// Draws the trainer's menu pages to .tga files without the game, for the pictures in README.md.
// It is the real menu (src/ui + every feature group) with a small software rasteriser instead of
// D3D12, so the pictures always match the build. Nothing of the game is touched, and settings / log
// go to the output folder, never to the user's %LOCALAPPDATA%\cpVICE.
//   menu_shots.exe <out folder> [language 0 EN, 1 PT-BR, 2 ES]      (see run.cmd; assets/readme is made from these by art.py)
#include "../../src/ui/menu.cpp"     // for the menu's internal state; menu.obj is not linked
#include "../../src/features/features.hpp"
#include "imgui.h"
#include <cstdio>

using namespace cpv;
using namespace cpv::ui;

namespace {
constexpr float kScale = 2.f;        // DrawMenu's scale at 2160 px and more
struct Canvas { int w, h; std::vector<float> px; } C;   // premultiplied RGBA

void Sample(const ImTextureData* t, float u, float v, float out[4]) {
  const float x = u * t->Width - 0.5f, y = v * t->Height - 0.5f;
  const int x0 = (int)std::floor(x), y0 = (int)std::floor(y);
  const float fx = x - x0, fy = y - y0;
  for (int k = 0; k < 4; k++) out[k] = 0;
  for (int j = 0; j < 2; j++)
    for (int i = 0; i < 2; i++) {
      const int xx = std::clamp(x0 + i, 0, t->Width - 1), yy = std::clamp(y0 + j, 0, t->Height - 1);
      const float w = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
      const unsigned char* p = t->Pixels + (size_t)(yy * t->Width + xx) * t->BytesPerPixel;
      if (t->BytesPerPixel == 1) { out[0] += w; out[1] += w; out[2] += w; out[3] += w * p[0] / 255.f; }
      else for (int k = 0; k < 4; k++) out[k] += w * p[k] / 255.f;
    }
}

void Triangle(const ImDrawVert& a, const ImDrawVert& b, const ImDrawVert& c, const ImVec4& clip, const ImTextureData* tex) {
  const float area = (b.pos.x - a.pos.x) * (c.pos.y - a.pos.y) - (b.pos.y - a.pos.y) * (c.pos.x - a.pos.x);
  if (std::fabs(area) < 1e-6f) return;
  const int x0 = std::max({0, (int)std::floor(std::min({a.pos.x, b.pos.x, c.pos.x})), (int)clip.x});
  const int y0 = std::max({0, (int)std::floor(std::min({a.pos.y, b.pos.y, c.pos.y})), (int)clip.y});
  const int x1 = std::min({C.w - 1, (int)std::ceil(std::max({a.pos.x, b.pos.x, c.pos.x})), (int)clip.z - 1});
  const int y1 = std::min({C.h - 1, (int)std::ceil(std::max({a.pos.y, b.pos.y, c.pos.y})), (int)clip.w - 1});
  auto edge = [&](const ImVec2& p, const ImVec2& q, float x, float y) { return ((q.x - p.x) * (y - p.y) - (q.y - p.y) * (x - p.x)) / area; };
  // Pixels exactly on a shared edge belong to one triangle only (top-left rule).
  auto owns = [&](const ImVec2& p, const ImVec2& q) {
    const float dx = (q.x - p.x) * (area > 0 ? 1 : -1), dy = (q.y - p.y) * (area > 0 ? 1 : -1);
    return dy < 0 || (dy == 0 && dx > 0);
  };
  const bool oa = owns(b.pos, c.pos), ob = owns(c.pos, a.pos), oc = owns(a.pos, b.pos);
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) {
      const float px = x + 0.5f, py = y + 0.5f;
      const float wa = edge(b.pos, c.pos, px, py), wb = edge(c.pos, a.pos, px, py), wc = edge(a.pos, b.pos, px, py);
      if (wa < 0 || wb < 0 || wc < 0 || (wa == 0 && !oa) || (wb == 0 && !ob) || (wc == 0 && !oc)) continue;
      float t[4], col[4];
      Sample(tex, wa * a.uv.x + wb * b.uv.x + wc * c.uv.x, wa * a.uv.y + wb * b.uv.y + wc * c.uv.y, t);
      for (int k = 0; k < 4; k++)
        col[k] = t[k] * (wa * ((a.col >> (8 * k)) & 255) + wb * ((b.col >> (8 * k)) & 255) + wc * ((c.col >> (8 * k)) & 255)) / 255.f;
      float* d = &C.px[((size_t)y * C.w + x) * 4];
      for (int k = 0; k < 3; k++) d[k] = col[k] * col[3] + d[k] * (1 - col[3]);
      d[3] = col[3] + d[3] * (1 - col[3]);
    }
}

// The atlas stays in ImGui's own memory; a texture id is simply its ImTextureData.
void Textures(const ImDrawData* dd) {
  if (!dd->Textures) return;
  for (ImTextureData* t : *dd->Textures) {
    if (t->Status == ImTextureStatus_WantDestroy) { t->SetTexID(ImTextureID_Invalid); t->SetStatus(ImTextureStatus_Destroyed); }
    else if (t->Status == ImTextureStatus_WantCreate || t->Status == ImTextureStatus_WantUpdates) { t->SetTexID((ImTextureID)(intptr_t)t); t->SetStatus(ImTextureStatus_OK); }
  }
}

void Render(const ImDrawData* dd) {
  std::fill(C.px.begin(), C.px.end(), 0.f);
  for (const ImDrawList* l : dd->CmdLists)
    for (const ImDrawCmd& cmd : l->CmdBuffer) {
      if (cmd.UserCallback) continue;
      const auto* tex = (const ImTextureData*)(intptr_t)cmd.GetTexID();
      if (!tex || !tex->Pixels) continue;
      const ImDrawVert* v = l->VtxBuffer.Data + cmd.VtxOffset;
      const ImDrawIdx* i = l->IdxBuffer.Data + cmd.IdxOffset;
      for (unsigned k = 0; k + 2 < cmd.ElemCount; k += 3) Triangle(v[i[k]], v[i[k + 1]], v[i[k + 2]], cmd.ClipRect, tex);
    }
}

bool SaveTga(const std::string& path, int x0, int y0, int w, int h) {
  FILE* f = nullptr;
  if (fopen_s(&f, path.c_str(), "wb") || !f) return false;
  unsigned char hd[18] = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, (unsigned char)w, (unsigned char)(w >> 8), (unsigned char)h, (unsigned char)(h >> 8), 32, 0x28};
  fwrite(hd, 1, 18, f);
  std::vector<unsigned char> row((size_t)w * 4);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      const float* p = &C.px[((size_t)(y0 + y) * C.w + x0 + x) * 4];
      const float a = std::clamp(p[3], 0.f, 1.f);
      auto ch = [&](int k) { return (unsigned char)(a > 0 ? std::clamp(p[k] / a, 0.f, 1.f) * 255 + 0.5f : 0); };
      row[x * 4] = ch(2); row[x * 4 + 1] = ch(1); row[x * 4 + 2] = ch(0); row[x * 4 + 3] = (unsigned char)(a * 255 + 0.5f);
    }
    fwrite(row.data(), 1, row.size(), f);
  }
  fclose(f);
  return true;
}

// One page. full = every row, no description panel; otherwise like in game (cursor on `row`).
void Shot(const std::string& out, const std::string& name, std::vector<NavFrame> path, const char* row, int rows) {
  ImGuiIO& io = ImGui::GetIO();
  g_stack = std::move(path);
  g_cfg.rows = rows > 0 ? rows : 200;
  if (row && g_stack.back().kind == NavFrame::PAGE) {
    int n = 0;
    for (auto& it : g_stack.back().page->items) {
      if (Hidden(it.get())) continue;
      if (it->id == row) g_stack.back().cursor = n;
      n++;
    }
  }
  for (int k = 0; k < 3; k++) {   // a few frames: the font atlas fills and the selection bar settles
    io.DeltaTime = 0.1f;
    ImGui::NewFrame();
    BuildView(g_stack.back(), g_view);
    if (!row) { g_view.cursor = 100000; g_view.desc.clear(); g_view.bindHelp = false; }   // no selected row, no description
    DrawMenu(g_view, 1.f);
    ImGui::Render();
    Textures(ImGui::GetDrawData());
  }
  Render(ImGui::GetDrawData());
  const int shown = std::min((int)g_view.rows.size(), g_cfg.rows);
  const int x0 = (int)(32 * kScale), y0 = (int)(56 * kScale), w = (int)(440 * kScale);
  int h = (int)((92 + 54 + 30) * kScale + shown * 37 * kScale);
  if (rows > 0) {   // include the description panel and the key hints
    h = C.h - y0;
    while (h > 1) {
      bool any = false;
      for (int x = x0; x < x0 + w && !any; x += 2) any = C.px[((size_t)(y0 + h - 1) * C.w + x) * 4 + 3] > 0.02f;
      if (any) break;
      h--;
    }
  }
  SaveTga(out + "\\" + name + ".tga", x0, y0, w, h);
  printf("%-24s %3d rows  %d x %d\n", name.c_str(), (int)g_view.rows.size(), w, h);
}

void On(const char* id) { auto i = g_byId.find(id); if (i != g_byId.end() && i->second->b) *i->second->b = true; else printf("no toggle %s\n", id); }
void Show(const char* id, const char* text) {
  auto i = g_byId.find(id);
  if (i == g_byId.end()) { printf("no row %s\n", id); return; }
  std::string t = text;
  i->second->valueText = [t] { return t; };
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return 1;
  const std::string out = argv[1];
  SetEnvironmentVariableA("LOCALAPPDATA", out.c_str());   // before anything asks for the data folder
  C.w = (int)(504 * kScale); C.h = 9000;
  C.px.assign((size_t)C.w * C.h * 4, 0.f);
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = ImVec2((float)C.w, (float)C.h);
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
  LoadFonts();
  ui::Init();
  features::BuildAll();
  ui::AfterBuild();
  if (argc > 2) i18n::Set((i18n::Lang)(g_cfg.lang = atoi(argv[2])));
  g_open = true;
  g_cfg.side = 1; g_cfg.opacity = 1.f;
  for (Item* it : g_all) it->available = nullptr;   // as in game, where everything is available

  // A believable session.
  for (const char* id : {"pl.health.inf", "pl.stamina", "pl.breath", "wep.ammo", "veh.belt", "veh.hornboost", "veh.god", "hud.speedo", "hud.clock"}) On(id);
  Show("money.cash", "$48,250"); Show("money.bank", "$1,250,000"); Show("money.stash", "$310,000"); Show("money.total", "$1,608,250");
  Show("hud.speed", "142 km/h");
  Show("set.status", "ready");
  Show("set.rows", "12"); Show("set.side", "Right"); Show("set.opacity", "92%");   // the real defaults, not this tool's

  auto page = [](const char* tab) { return std::vector<NavFrame>{{NavFrame::PAGE, g_root}, {NavFrame::PAGE, &Tab(tab)}}; };
  Shot(out, "hero_home", {{NavFrame::PAGE, g_root}}, "vehicle", 20);
  Shot(out, "hero_player", page("player"), "pl.health.inf", 14);
  Shot(out, "hero_vehicle", page("vehicle"), "veh.hornboost", 14);
  Shot(out, "home", {{NavFrame::PAGE, g_root}}, nullptr, 0);
  for (const char* t : {"player", "money", "weapon", "move", "teleport", "vehicle", "world", "progress", "hud", "settings"}) {
    Shot(out, t, page(t), nullptr, 0);
    for (auto& it : Tab(t).items)
      if (it->kind == Item::Kind::Page && it->sub && !it->sub->items.empty()) {
        auto p = page(t);
        p.push_back({NavFrame::PAGE, it->sub});
        std::string n = std::string(t) + "__" + it->sub->id;
        Shot(out, n, p, nullptr, 0);
      }
  }
  fflush(stdout);
  ExitProcess(0);   // no game: skip the features' unload work
}
