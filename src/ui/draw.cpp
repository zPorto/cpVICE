// cpVICE menu rendering and brand.
// Brand: near-black panels, "Vice Dusk" accent gradient (hot pink -> violet), white selection
// row, and a minimal logo: a sliced synthwave sun + "cp" (light) "VICE" (black) wordmark.
//
// Layout of one frame (top to bottom):
//   banner (logo) | title bar (breadcrumb + page title) | rows | footer (version, position)
//   | info panel (description + hotkey line) | key hints
// Levels, from strong to plain: page title = solid gradient badge + big title; section = tinted band
// with a tinted badge, uppercase label, rule and "n on" chip; sub-page = accent icon + tinted label;
// option = label only.
#include "ui_internal.hpp"
#include "../render/overlay.hpp"
#include "imgui.h"
#include <cmath>
#include <algorithm>

namespace cpv::ui {
namespace {
struct Pal { ImU32 a, b; };
ImU32 Rgb(int r, int g, int b, float a = 1.f) { return IM_COL32(r, g, b, (int)(std::clamp(a, 0.f, 1.f) * 255)); }
Pal Palette(float al) {
  switch (Cfg().accent) {
    case 1: return {Rgb(34, 211, 238, al), Rgb(59, 130, 246, al)};
    case 2: return {Rgb(190, 242, 100, al), Rgb(34, 197, 94, al)};
    case 3: return {Rgb(251, 146, 60, al), Rgb(239, 68, 68, al)};
    case 4: return {Rgb(240, 240, 245, al), Rgb(150, 155, 170, al)};
    default: return {Rgb(255, 61, 129, al), Rgb(139, 92, 255, al)};
  }
}
ImU32 Mix(ImU32 x, ImU32 y, float t) {
  ImVec4 a = ImGui::ColorConvertU32ToFloat4(x), b = ImGui::ColorConvertU32ToFloat4(y);
  return ImGui::ColorConvertFloat4ToU32(ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t));
}
ImU32 WithAlpha(ImU32 c, float a) { return (c & 0x00FFFFFF) | ((ImU32)(std::clamp(a, 0.f, 1.f) * 255) << 24); }
const ImU32 kWhite = IM_COL32(245, 246, 250, 255);
const ImU32 kInk = IM_COL32(12, 13, 18, 255);
const ImU32 kDim = IM_COL32(150, 154, 168, 255);
const ImU32 kGood = IM_COL32(74, 222, 128, 255);
const ImU32 kWarn = IM_COL32(251, 191, 36, 255);

float g_selY = -1;  // animated selection position

ImFont* FontOr(ImFont* f) { return f ? f : ImGui::GetFont(); }
ImVec2 Measure(ImFont* f, float size, const char* s) { return FontOr(f)->CalcTextSizeA(size, FLT_MAX, 0.f, s); }
void Text(ImDrawList* dl, ImFont* f, float size, ImVec2 p, ImU32 c, const char* s) { dl->AddText(FontOr(f), size, p, c, s); }
void TextSpaced(ImDrawList* dl, ImFont* f, float size, ImVec2 p, ImU32 c, const char* s, float spacing) {
  char ch[5] = {};
  for (const char* q = s; *q;) {
    int n = 1;
    unsigned char u = (unsigned char)*q;
    if (u >= 0xF0) n = 4; else if (u >= 0xE0) n = 3; else if (u >= 0xC0) n = 2;
    memcpy(ch, q, n); ch[n] = 0;
    Text(dl, f, size, p, c, ch);
    p.x += Measure(f, size, ch).x + spacing;
    q += n;
  }
}
float SpacedWidth(ImFont* f, float size, const char* s, float spacing) {
  int count = 0;
  for (const char* q = s; *q; q++) if (((unsigned char)*q & 0xC0) != 0x80) count++;
  return Measure(f, size, s).x + spacing * std::max(0, count - 1);
}
std::string Upper(const std::string& s) {
  std::string o = s;
  for (size_t i = 0; i < o.size(); i++) {
    unsigned char c = o[i];
    if (c >= 'a' && c <= 'z') o[i] = (char)(c - 32);
    else if (c == 0xC3 && i + 1 < o.size() && (unsigned char)o[i + 1] >= 0xA0 && (unsigned char)o[i + 1] <= 0xBE) { o[i + 1] = (char)((unsigned char)o[i + 1] - 0x20); i++; }
  }
  return o;
}
std::string Ellipsize(ImFont* f, float size, std::string s, float maxw) {
  if (Measure(f, size, s.c_str()).x <= maxw) return s;
  while (s.size() > 1 && Measure(f, size, (s + "...").c_str()).x > maxw) {
    s.pop_back();
    while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();  // whole UTF-8 chars
    if (!s.empty() && (unsigned char)s.back() >= 0xC0) s.pop_back();
  }
  return s + "...";
}
void Chevron(ImDrawList* dl, ImVec2 c, float s, ImU32 col, int dir /*0 right,1 left,2 up,3 down*/) {
  ImVec2 a, b, d;
  switch (dir) {
    case 0: a = {c.x - s * .4f, c.y - s}; b = {c.x + s * .6f, c.y}; d = {c.x - s * .4f, c.y + s}; break;
    case 1: a = {c.x + s * .4f, c.y - s}; b = {c.x - s * .6f, c.y}; d = {c.x + s * .4f, c.y + s}; break;
    case 2: a = {c.x - s, c.y + s * .4f}; b = {c.x, c.y - s * .6f}; d = {c.x + s, c.y + s * .4f}; break;
    default: a = {c.x - s, c.y - s * .4f}; b = {c.x, c.y + s * .6f}; d = {c.x + s, c.y - s * .4f}; break;
  }
  dl->AddLine(a, b, col, s * 0.32f);
  dl->AddLine(b, d, col, s * 0.32f);
}
void Switch(ImDrawList* dl, ImVec2 c, float h, bool on, bool selected, float al) {
  float w = h * 1.8f;
  ImVec2 p0(c.x - w * .5f, c.y - h * .5f), p1(c.x + w * .5f, c.y + h * .5f);
  Pal pal = Palette(al);
  if (on) {
    dl->AddRectFilled(p0, p1, Mix(pal.a, pal.b, .5f), h * .5f);
    dl->AddCircleFilled({p1.x - h * .5f, c.y}, h * .36f, IM_COL32(255, 255, 255, (int)(255 * al)));
  } else {
    ImU32 line = selected ? IM_COL32(12, 13, 18, (int)(150 * al)) : IM_COL32(200, 204, 215, (int)(140 * al));
    dl->AddRect(p0, p1, line, h * .5f, 0, 1.6f);
    dl->AddCircleFilled({p0.x + h * .5f, c.y}, h * .28f, line);
  }
}
// Icon centred on c.
void Glyph(ImDrawList* dl, ImVec2 c, float size, ImU32 col, const char* g) {
  if (!g || !F().icon) return;
  const ImVec2 z = Measure(F().icon, size, g);
  Text(dl, F().icon, size, {c.x - z.x * 0.5f, c.y - z.y * 0.5f}, col, g);
}
constexpr float kKeyText = 14.f;   // key caps
float KeyCapWidth(float s, const char* text) { return Measure(F().row, kKeyText * s, text).x + 13 * s; }
// A keyboard key cap; drawn right-aligned at `right`. Returns its width.
float KeyCap(ImDrawList* dl, float right, float cy, float s, const std::string& text, bool onLight, float al = 1.f) {
  float fs = kKeyText * s;
  ImVec2 ts = Measure(F().row, fs, text.c_str());
  float w = KeyCapWidth(s, text.c_str()), h = 21 * s;
  ImVec2 p0(right - w, cy - h * 0.5f), p1(right, cy + h * 0.5f);
  ImU32 fill = onLight ? IM_COL32(228, 230, 238, (int)(255 * al)) : IM_COL32(34, 35, 46, (int)(235 * al));
  ImU32 edge = onLight ? IM_COL32(150, 154, 170, (int)(255 * al)) : IM_COL32(88, 92, 112, (int)(255 * al));
  ImU32 tc = onLight ? IM_COL32(20, 21, 28, (int)(255 * al)) : IM_COL32(232, 234, 242, (int)(255 * al));
  dl->AddRectFilled({p0.x, p0.y + 1.5f * s}, {p1.x, p1.y + 1.5f * s}, edge, 4 * s);  // key depth
  dl->AddRectFilled(p0, p1, fill, 4 * s);
  dl->AddRect(p0, p1, edge, 4 * s, 0, 1.f);
  Text(dl, F().row, fs, {p0.x + 6.5f * s, cy - ts.y * 0.5f}, tc, text.c_str());
  return w;
}
// Small rounded status pill ("3 on").
float Chip(ImDrawList* dl, float right, float cy, float s, const std::string& text, ImU32 col, bool filled) {
  float fs = 12.5f * s;
  std::string t = Upper(text);
  ImVec2 ts = Measure(F().title, fs, t.c_str());
  float w = ts.x + 13 * s, h = 19 * s;
  ImVec2 p0(right - w, cy - h * 0.5f), p1(right, cy + h * 0.5f);
  if (filled) dl->AddRectFilled(p0, p1, col, h * 0.5f);
  else dl->AddRect(p0, p1, col, h * 0.5f, 0, 1.2f);
  Text(dl, F().title, fs, {p0.x + 6 * s, cy - ts.y * 0.5f}, filled ? kInk : col, t.c_str());
  return w;
}
}  // namespace

uint32_t AccentA(float a) { return Palette(a).a; }
uint32_t AccentB(float a) { return Palette(a).b; }

void LoadFonts() {
  ImGuiIO& io = ImGui::GetIO();
  ImFontConfig cfg;
  cfg.OversampleH = 2;
  static const ImWchar kLatin[] = {0x0020, 0x00FF, 0x2013, 0x203A, 0x2190, 0x21E5, 0x2318, 0x2318, 0x2326, 0x232B, 0x23CE, 0x23CE, 0};
  auto add = [&](const char* file, float px, const ImWchar* ranges) -> ImFont* {
    char path[MAX_PATH];
    snprintf(path, sizeof path, "C:\\Windows\\Fonts\\%s", file);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) return nullptr;
    return io.Fonts->AddFontFromFileTTF(path, px, &cfg, ranges);
  };
  F().row = add("seguisb.ttf", 18.f, kLatin);
  F().body = add("segoeui.ttf", 18.f, kLatin);
  F().title = add("bahnschrift.ttf", 18.f, kLatin);
  F().heavy = add("seguibl.ttf", 18.f, kLatin);
  F().light = add("segoeuil.ttf", 18.f, kLatin);
  // Icons: Windows 11 ships Segoe Fluent Icons, Windows 10 Segoe MDL2 Assets (same code points).
  static const ImWchar kIcons[] = {0xE700, 0xF8FF, 0};
  F().icon = add("SegoeIcons.ttf", 18.f, kIcons);
  if (!F().icon) F().icon = add("segmdl2.ttf", 18.f, kIcons);
  if (!F().row) F().row = io.Fonts->AddFontDefault();
  if (!F().body) F().body = F().row;
  if (!F().title) F().title = F().row;
  if (!F().heavy) F().heavy = F().row;
  if (!F().light) F().light = F().body;
  io.FontDefault = F().body;
}

// Logo: a sun cut by horizontal slices (wider gaps toward the bottom), then the wordmark.
void DrawLogo(ImDrawList* dl, float cx, float cy, float h, float al) {
  Pal pal = Palette(al);
  float r = h * 0.42f;
  float cpSize = h * 0.62f, viceSize = h * 0.66f, spacing = h * 0.06f;
  float wCp = Measure(F().light, cpSize, "cp").x;
  float wVice = SpacedWidth(F().heavy, viceSize, "VICE", spacing);
  float gap = h * 0.22f;
  float total = r * 2 + gap + wCp + h * 0.03f + wVice;
  float x0 = cx - total * 0.5f;
  ImVec2 sc(x0 + r, cy);
  const int bands = 14;
  for (int i = 0; i < bands; i++) {
    float y0 = sc.y - r + (2 * r) * i / bands;
    float y1 = sc.y - r + (2 * r) * (i + 1) / bands;
    float t = (float)i / (bands - 1);
    if (t > 0.5f) {  // cut gaps in the lower half
      float cut = (t - 0.5f) * 2.f;
      y1 -= (y1 - y0) * (0.25f + 0.55f * cut);
    }
    float ym = (y0 + y1) * 0.5f - sc.y;
    float half = std::sqrt(std::max(0.f, r * r - ym * ym));
    dl->AddRectFilled({sc.x - half, y0}, {sc.x + half, y1}, Mix(pal.a, pal.b, t));
  }
  float tx = x0 + 2 * r + gap;
  Text(dl, F().light, cpSize, {tx, cy - cpSize * 0.62f}, pal.a, "cp");
  TextSpaced(dl, F().heavy, viceSize, {tx + wCp + h * 0.03f, cy - viceSize * 0.62f}, IM_COL32(255, 255, 255, (int)(255 * al)), "VICE", spacing);
}

void DrawMenu(const View& v, float dt) {
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const Config& c = Cfg();
  float s = c.scale * std::clamp(ImGui::GetIO().DisplaySize.y / 1080.f, 0.7f, 2.0f);
  float W = 440 * s, headerH = 92 * s, subH = 54 * s, rowH = 37 * s, footH = 30 * s, pad = 16 * s;
  float margin = 32 * s;
  float x = c.side == 0 ? ImGui::GetIO().DisplaySize.x - W - margin : margin;
  float y = 56 * s;
  float al = c.opacity;
  Pal pal = Palette(1.f);
  int rows = std::max(4, c.rows);
  int shown = std::min(rows, (int)v.rows.size());

  // Banner
  ImVec2 h0(x, y), h1(x + W, y + headerH);
  dl->AddRectFilledMultiColor(h0, h1, Rgb(22, 20, 32, al), Rgb(14, 14, 20, al), Rgb(10, 10, 14, al), Rgb(18, 16, 26, al));
  for (int i = 0; i < 5; i++) {  // horizon lines
    float ly = y + headerH - (6 + i * 7) * s;
    dl->AddLine({x, ly}, {x + W, ly}, WithAlpha(Mix(pal.a, pal.b, i / 4.f), (18 + i * 6) / 255.f), 1.f);
  }
  DrawLogo(dl, x + W * 0.5f, y + headerH * 0.5f, headerH * 0.5f, 1.f);
  y += headerH;

  // Title bar: icon badge, breadcrumb on top, page title under it
  dl->AddRectFilled({x, y}, {x + W, y + subH}, Rgb(8, 8, 12, al + 0.05f));
  std::string crumb;
  for (auto& cr : v.crumbs) crumb += Upper(cr) + "  \xE2\x80\xBA  ";
  float titleSize = 19 * s;
  float ty = y + (subH - titleSize) * 0.5f - 1;
  float tx0 = x + pad;
  if (v.icon && F().icon) {
    const float b = 34 * s, by = y + (subH - 3 * s - b) * 0.5f;
    dl->AddRectFilled({tx0, by}, {tx0 + b, by + b}, Mix(pal.a, pal.b, 0.35f), 8 * s);
    Glyph(dl, {tx0 + b * 0.5f, by + b * 0.5f}, 20 * s, kWhite, v.icon);
    tx0 += b + 12 * s;
  }
  const float used = tx0 - x + pad;
  if (!crumb.empty()) {
    std::string cshow = Ellipsize(F().title, 12 * s, crumb, W - used - (v.filtering ? 150 * s : 0));
    Text(dl, F().title, 12 * s, {tx0, y + 7 * s}, WithAlpha(pal.a, 0.85f), cshow.c_str());
    ty = y + 23 * s;
  }
  std::string title = Upper(v.title);
  float titleMax = W - used - (v.filtering ? 150 * s : 0) - 1.4f * s * title.size();
  title = Ellipsize(F().title, titleSize, title, titleMax);
  TextSpaced(dl, F().title, titleSize, {tx0, ty}, kWhite, title.c_str(), 1.4f * s);
  if (v.filtering) {
    // filter field
    float fw = 140 * s, fh = 24 * s, fx = x + W - pad - fw, fy = y + (subH - fh) * 0.5f;
    dl->AddRectFilled({fx, fy}, {fx + fw, fy + fh}, Rgb(24, 24, 34, 1.f), 5 * s);
    dl->AddRect({fx, fy}, {fx + fw, fy + fh}, v.filter.empty() ? Rgb(70, 72, 90) : pal.a, 5 * s, 0, 1.2f);
    std::string f = v.filter.empty() ? std::string(i18n::T("ui.search.hint")) : v.filter + ((NowMs() / 500) % 2 ? "_" : " ");
    f = Ellipsize(F().body, 13 * s, f, fw - 30 * s);
    Text(dl, F().body, 13 * s, {fx + 8 * s, fy + (fh - 13 * s) * 0.5f - 1}, v.filter.empty() ? kDim : kWhite, f.c_str());
    ImVec2 mc(fx + fw - 12 * s, fy + fh * 0.5f - 1 * s);
    dl->AddCircle(mc, 4.5f * s, kDim, 0, 1.5f * s);
    dl->AddLine({mc.x + 3.2f * s, mc.y + 3.2f * s}, {mc.x + 6.5f * s, mc.y + 6.5f * s}, kDim, 1.7f * s);
  }
  y += subH;
  dl->AddRectFilledMultiColor({x, y - 3 * s}, {x + W, y}, pal.a, pal.b, pal.b, pal.a);

  // Rows
  float listTop = y;
  dl->AddRectFilled({x, y}, {x + W, y + shown * rowH}, Rgb(10, 10, 14, al * 0.82f));
  float targetY = listTop + (v.cursor - v.scroll) * rowH;
  if (g_selY < 0 || std::fabs(g_selY - targetY) > rowH * 6) g_selY = targetY;
  g_selY += (targetY - g_selY) * std::min(1.f, dt * 28.f);
  bool curSelectable = v.cursor < (int)v.rows.size() && v.rows[v.cursor].selectable;
  if (curSelectable) {
    dl->AddRectFilled({x, g_selY}, {x + W, g_selY + rowH}, kWhite);
    dl->AddRectFilledMultiColor({x, g_selY}, {x + 4 * s, g_selY + rowH}, pal.a, pal.a, pal.b, pal.b);
  }
  float ts = 17 * s;
  bool scroll = (int)v.rows.size() > rows;
  float rowRight = x + W - pad - (scroll ? 6 * s : 0);
  for (int i = 0; i < shown; i++) {
    int idx = v.scroll + i;
    const Row& r = v.rows[idx];
    float ry = listTop + i * rowH;
    bool sel = idx == v.cursor && r.selectable;
    float cy = ry + rowH * 0.5f;

    if (r.separator) {
      // Section band: tinted background, accent tick, spaced uppercase label, rule, chip.
      dl->AddRectFilledMultiColor({x, ry + 3 * s}, {x + W, ry + rowH - 3 * s}, WithAlpha(pal.a, 0.13f), Rgb(16, 16, 22, 0.f),
                                  Rgb(16, 16, 22, 0.f), WithAlpha(pal.a, 0.13f));
      dl->AddRectFilledMultiColor({x, ry + 8 * s}, {x + 4 * s, ry + rowH - 8 * s}, pal.a, pal.a, pal.b, pal.b);
      std::string t = Upper(r.label);
      float ls = 14.5f * s, sp = 1.6f * s;
      float sx = x + pad;
      if (r.icon && F().icon) {
        const float b = 25 * s;
        dl->AddRectFilled({sx, cy - b * 0.5f}, {sx + b, cy + b * 0.5f}, WithAlpha(pal.a, 0.24f), 6 * s);
        dl->AddRect({sx, cy - b * 0.5f}, {sx + b, cy + b * 0.5f}, WithAlpha(pal.a, 0.55f), 6 * s, 0, 1.f * s);
        Glyph(dl, {sx + b * 0.5f, cy}, 15 * s, Mix(pal.a, kWhite, 0.45f), r.icon);
        sx += b + 10 * s;
      }
      const float room = rowRight - sx - (r.chip.empty() ? 0 : 60 * s);
      while (sp > 0.4f * s && SpacedWidth(F().title, ls, t.c_str(), sp) > room) sp -= 0.4f * s;
      t = Ellipsize(F().title, ls, t, room);
      float tw = SpacedWidth(F().title, ls, t.c_str(), sp);
      TextSpaced(dl, F().title, ls, {sx, cy - Measure(F().title, ls, "A").y * 0.5f}, Mix(pal.a, kWhite, 0.25f), t.c_str(), sp);
      float right = rowRight;
      if (!r.chip.empty()) right -= Chip(dl, right, cy, s, r.chip, pal.a, false) + 8 * s;
      float lx = sx + tw + 10 * s;
      if (right > lx + 8 * s) dl->AddRectFilledMultiColor({lx, cy - 0.5f}, {right, cy + 0.6f}, WithAlpha(pal.a, 0.55f), WithAlpha(pal.b, 0.08f), WithAlpha(pal.b, 0.08f), WithAlpha(pal.a, 0.55f));
      continue;
    }

    float rowAl = r.enabled ? 1.f : 0.42f;
    // Rows that open a sub-page or a list ("category" rows) get their own look so they stand out
    // from options: faint accent band, tinted label and chevron. Tab rows on the home page keep the plain look.
    const bool category = r.pageLike && !r.tab && !r.accent;
    ImU32 tc = WithAlpha(sel ? kInk : kWhite, rowAl);
    if (r.accent && !sel) tc = WithAlpha(Mix(pal.a, kWhite, 0.2f), rowAl);
    if (category && !sel) {
      tc = WithAlpha(Mix(kWhite, pal.a, 0.22f), rowAl);
      dl->AddRectFilledMultiColor({x, ry + 2 * s}, {x + W, ry + rowH - 2 * s}, WithAlpha(pal.a, 0.10f * rowAl),
                                  WithAlpha(pal.b, 0.03f * rowAl), WithAlpha(pal.b, 0.03f * rowAl), WithAlpha(pal.a, 0.10f * rowAl));
    }
    float right = rowRight;
    if (r.pageLike) {
      ImU32 cc = sel ? kInk : (category ? WithAlpha(pal.a, rowAl) : kDim);
      Chevron(dl, {right - 3 * s, cy}, 5 * s, cc, 0);
      if (category) Chevron(dl, {right - 9 * s, cy}, 5 * s, WithAlpha(cc, 0.45f * rowAl), 0);
      right -= category ? 22 * s : 16 * s;
    }
    if (r.isToggle) {
      Switch(dl, {right - 16 * s, cy}, 15 * s, r.toggleOn, sel, rowAl);
      right -= 40 * s;
    }
    if (!r.right.empty()) {
      bool arrows = r.hasValue && sel && r.item;
      ImU32 vc = sel ? (r.hasValue ? kInk : Rgb(70, 72, 84)) : (r.hasValue ? Mix(kWhite, pal.a, 0.35f) : kDim);
      if (r.item && r.item->confirm && r.right == i18n::T("common.confirm")) vc = sel ? Mix(kInk, pal.b, 0.6f) : pal.b;
      std::string rv = Ellipsize(F().row, 15 * s, r.right, W * 0.42f);
      ImVec2 sz = Measure(F().row, 15 * s, rv.c_str());
      float vx = right - sz.x - (arrows ? 14 * s : 0);
      if (arrows) {
        Chevron(dl, {right - 4 * s, cy}, 4 * s, kInk, 0);
        Chevron(dl, {vx - 10 * s, cy}, 4 * s, kInk, 1);
      }
      Text(dl, F().row, 15 * s, {vx, cy - sz.y * 0.5f}, WithAlpha(vc, rowAl), rv.c_str());
      right = vx - (arrows ? 18 * s : 10 * s);
    }
    if (!r.chip.empty()) right -= Chip(dl, right, cy, s, r.chip, sel ? Mix(pal.a, kInk, 0.15f) : pal.a, true) + 8 * s;
    if (!r.key.empty()) right -= KeyCap(dl, right, cy, s, r.key, sel, rowAl) + 8 * s;

    float lx = x + pad;
    if (r.accent) {  // "+" badge
      float bc = lx + 8 * s;
      dl->AddCircleFilled({bc, cy}, 8.5f * s, sel ? kInk : pal.a);
      dl->AddLine({bc - 4 * s, cy}, {bc + 4 * s, cy}, sel ? kWhite : kInk, 1.8f * s);
      dl->AddLine({bc, cy - 4 * s}, {bc, cy + 4 * s}, sel ? kWhite : kInk, 1.8f * s);
      lx += 24 * s;
    } else if (r.icon && F().icon) {
      Glyph(dl, {lx + 10 * s, cy}, 19 * s, WithAlpha(sel ? Mix(pal.a, kInk, 0.35f) : pal.a, rowAl), r.icon);
      lx += 31 * s;
    }
    std::string label = Ellipsize(F().row, ts, r.label, right - lx - 6 * s);
    Text(dl, F().row, ts, {lx, cy - ts * 0.55f}, tc, label.c_str());
  }
  // scrollbar
  if (scroll) {
    float trackH = shown * rowH - 8 * s, ty0 = listTop + 4 * s;
    float thumbH = std::max(18 * s, trackH * shown / (float)v.rows.size());
    float t = v.scroll / (float)std::max(1, (int)v.rows.size() - shown);
    float thy = ty0 + (trackH - thumbH) * t;
    dl->AddRectFilled({x + W - 5 * s, ty0}, {x + W - 2 * s, ty0 + trackH}, Rgb(40, 40, 52, 0.7f), 2 * s);
    dl->AddRectFilledMultiColor({x + W - 5 * s, thy}, {x + W - 2 * s, thy + thumbH}, pal.a, pal.a, pal.b, pal.b);
  }
  y = listTop + shown * rowH;

  // Footer: version + position
  dl->AddRectFilled({x, y}, {x + W, y + footH}, Rgb(8, 8, 12, al + 0.05f));
  dl->AddRectFilledMultiColor({x, y}, {x + W, y + 2 * s}, pal.a, pal.b, pal.b, pal.a);
  Text(dl, F().body, 14 * s, {x + pad, y + (footH - 16 * s) * 0.5f}, kDim, "v" CPV_VERSION);
  if (scroll) {
    Chevron(dl, {x + W * 0.5f, y + footH * 0.5f - 5 * s}, 4 * s, v.scroll > 0 ? kWhite : Rgb(70, 72, 84), 2);
    Chevron(dl, {x + W * 0.5f, y + footH * 0.5f + 5 * s}, 4 * s, v.scroll + shown < (int)v.rows.size() ? kWhite : Rgb(70, 72, 84), 3);
  }
  char cnt[32];
  int selectable = 0, pos = 0;
  for (int i = 0; i < (int)v.rows.size(); i++) if (v.rows[i].selectable) { selectable++; if (i <= v.cursor) pos = selectable; }
  snprintf(cnt, sizeof cnt, "%d / %d", pos, selectable);
  ImVec2 cs = Measure(F().row, 14.5f * s, cnt);
  Text(dl, F().row, 14.5f * s, {x + W - pad - cs.x, y + (footH - cs.y) * 0.5f}, kWhite, cnt);
  y += footH;

  // Info panel: description, then the hotkey line for bindable rows
  const Row* cur = v.cursor < (int)v.rows.size() ? &v.rows[v.cursor] : nullptr;
  bool showKeyLine = v.bindHelp && cur && cur->item;
  if (c.preview && (!v.desc.empty() || showKeyLine)) {
    y += 6 * s;
    const float body = 17.5f * s, small = 16 * s;
    float wrap = W - pad * 2;
    ImVec2 ds = v.desc.empty() ? ImVec2(0, 0) : FontOr(F().body)->CalcTextSizeA(body, FLT_MAX, wrap, v.desc.c_str());
    float keyLineH = showKeyLine ? 32 * s : 0;
    float dh = ds.y + keyLineH + pad * 1.2f;
    dl->AddRectFilled({x, y}, {x + W, y + dh}, Rgb(14, 14, 20, al));
    dl->AddRectFilledMultiColor({x, y}, {x + 3 * s, y + dh}, pal.a, pal.a, pal.b, pal.b);
    float yy = y + pad * 0.6f;
    if (!v.desc.empty()) {
      dl->AddText(FontOr(F().body), body, {x + pad, yy}, IM_COL32(236, 238, 245, 255), v.desc.c_str(), nullptr, wrap);
      yy += ds.y + 4 * s;
    }
    if (showKeyLine) {
      float ky = yy + 14 * s;
      const float wy = ky - Measure(F().body, small, "A").y * 0.5f;   // words next to the key cap
      const ImU32 wc = IM_COL32(190, 194, 208, 255);
      float kx = x + pad;
      if (!cur->key.empty()) {
        const char* lbl = i18n::T("ui.key.bound");
        Text(dl, F().body, small, {kx, wy}, wc, lbl);
        kx += Measure(F().body, small, lbl).x + 8 * s;
        float w = KeyCapWidth(s, cur->key.c_str());
        KeyCap(dl, kx + w, ky, s, cur->key, false);
        kx += w + 10 * s;
        const std::string e = Ellipsize(F().body, small, i18n::T("ui.key.edit"), x + W - pad - kx);
        Text(dl, F().body, small, {kx, wy}, wc, e.c_str());
      } else {
        float w = KeyCapWidth(s, "F11");
        KeyCap(dl, kx + w, ky, s, "F11", false);
        Text(dl, F().body, small, {kx + w + 8 * s, wy}, wc, i18n::T("ui.key.add"));
      }
    }
    y += dh;
  }

  // Key hints: a panel of its own, two rows of three, so the words stay big in every language
  {
    y += 6 * s;
    struct H { const char* key; const char* word; };
    bool text = v.filtering;
    H hints[] = {{"\xE2\x86\x91\xE2\x86\x93", "ui.h.move"}, {"\xE2\x86\x90\xE2\x86\x92", "ui.h.change"}, {"Enter", "ui.h.select"},
                 {text ? "Esc" : "Bksp", "ui.h.back"}, {"F11", "ui.h.bind"}, {"Ctrl+F", "ui.h.search"}};
    const float line = 28 * s, fs = 16 * s, ph = line * 2 + 10 * s;
    dl->AddRectFilled({x, y}, {x + W, y + ph}, Rgb(10, 10, 14, al * 0.9f));
    float col[3] = {};   // column widths from their widest entry; the rest is shared as gaps
    for (int i = 0; i < 6; i++)
      col[i % 3] = std::max(col[i % 3], KeyCapWidth(s, hints[i].key) + 7 * s + Measure(F().body, fs, i18n::T(hints[i].word)).x);
    const float gap = std::max(4 * s, (W - pad * 2 - col[0] - col[1] - col[2]) * 0.5f);
    for (int i = 0; i < 6; i++) {
      float kx = x + pad;
      for (int k = 0; k < i % 3; k++) kx += col[k] + gap;
      const float ky = y + 5 * s + line * (i / 3 + 0.5f), kw = KeyCapWidth(s, hints[i].key);
      KeyCap(dl, kx + kw, ky, s, hints[i].key, false);
      Text(dl, F().body, fs, {kx + kw + 7 * s, ky - Measure(F().body, fs, "A").y * 0.5f}, IM_COL32(226, 228, 238, 255), i18n::T(hints[i].word));
    }
  }

  // Waiting for a key: centred card over the list
  if (!v.bindPrompt.empty()) {
    float cw = W - 40 * s, ch = 118 * s;
    float cx0 = x + 20 * s, cy0 = listTop + std::max(10 * s, (shown * rowH - ch) * 0.5f);
    dl->AddRectFilled({x, listTop}, {x + W, listTop + shown * rowH}, Rgb(0, 0, 0, 0.55f));
    dl->AddRectFilled({cx0, cy0}, {cx0 + cw, cy0 + ch}, Rgb(18, 18, 26, 0.98f), 8 * s);
    dl->AddRect({cx0, cy0}, {cx0 + cw, cy0 + ch}, pal.a, 8 * s, 0, 1.5f * s);
    float pulse = 0.5f + 0.5f * std::sin(NowMs() / 160.0f);
    std::string tgt = Ellipsize(F().title, 19 * s, v.bindTarget, cw - 32 * s);
    Text(dl, F().title, 13 * s, {cx0 + 16 * s, cy0 + 11 * s}, WithAlpha(pal.a, 0.6f + 0.4f * pulse), Upper(i18n::T("ui.bind.title")).c_str());
    Text(dl, F().title, 19 * s, {cx0 + 16 * s, cy0 + 30 * s}, kWhite, tgt.c_str());
    dl->AddText(FontOr(F().body), 15 * s, {cx0 + 16 * s, cy0 + 60 * s}, IM_COL32(200, 204, 215, 255), v.bindPrompt.c_str(), nullptr, cw - 32 * s);
  }

  // Preview card for list entries (opposite side)
  if (v.preview) {
    float pw = 300 * s;
    float px = c.side == 0 ? x - pw - 12 * s : x + W + 12 * s;
    float py = listTop - subH - headerH;
    float wrap = pw - pad * 2;
    const ListEntry& e = *v.preview;
    ImVec2 ns = FontOr(F().title)->CalcTextSizeA(24 * s, FLT_MAX, wrap, e.name.c_str());
    ImVec2 dsz = FontOr(F().body)->CalcTextSizeA(16 * s, FLT_MAX, wrap, e.detail.c_str());
    // Thumbnail on top of the card, full width, once it is loaded (missing files show nothing).
    unsigned long long tex = 0;
    int iw = 0, ih = 0;
    const bool img = !e.image.empty() && overlay::Image(e.image, tex, iw, ih) == 1 && iw > 0 && ih > 0;
    const float imgW = wrap, imgH = img ? imgW * ih / (float)iw : 0.f;
    float ph = pad + (img ? imgH + 14 * s : 0.f) + ns.y + 22 * s + 10 * s + dsz.y + pad;
    dl->AddRectFilled({px, py}, {px + pw, py + ph}, Rgb(14, 14, 20, al));
    dl->AddRectFilledMultiColor({px, py}, {px + pw, py + 3 * s}, pal.a, pal.b, pal.b, pal.a);
    float yy = py + pad;
    if (img) {
      const ImVec2 a(px + pad, yy), b(px + pad + imgW, yy + imgH);
      const float r = 6 * s;
      dl->AddImageRounded((ImTextureID)tex, a, b, {0, 0}, {1, 1}, IM_COL32(255, 255, 255, 255), r);
      dl->AddRect(a, b, WithAlpha(Mix(pal.a, pal.b, 0.5f), 0.55f), r, 0, 1.2f * s);
      yy += imgH + 14 * s;
    }
    dl->AddText(FontOr(F().title), 24 * s, {px + pad, yy}, kWhite, e.name.c_str(), nullptr, wrap);
    yy += ns.y + 2 * s;
    Text(dl, F().row, 15 * s, {px + pad, yy}, pal.a, e.sub.c_str());
    yy += 22 * s;
    dl->AddLine({px + pad, yy}, {px + pw - pad, yy}, Rgb(60, 62, 76), 1);
    yy += 10 * s;
    dl->AddText(FontOr(F().body), 16 * s, {px + pad, yy}, IM_COL32(228, 230, 240, 255), e.detail.c_str(), nullptr, wrap);
  }
}

void DrawToasts(float) {
  auto toasts = TakeToasts();
  if (toasts.empty()) return;
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  float s = Cfg().scale * std::clamp(ImGui::GetIO().DisplaySize.y / 1080.f, 0.7f, 2.0f);
  float x = 32 * s, y = ImGui::GetIO().DisplaySize.y - 120 * s;
  uint64_t now = NowMs();
  for (auto it = toasts.rbegin(); it != toasts.rend(); ++it) {
    float age = (float)(now - it->t0);
    float a = std::min({1.f, age / 150.f, (3600.f - age) / 400.f});
    if (a <= 0) continue;
    float slide = (1.f - std::min(1.f, age / 180.f)) * 24 * s;
    ImVec2 ts = Measure(F().row, 15 * s, it->text.c_str());
    float dot = it->tone ? 16 * s : 0;
    float w = ts.x + 34 * s + dot, h = 36 * s;
    y -= h + 6 * s;
    float xx = x - slide;
    dl->AddRectFilled({xx, y}, {xx + w, y + h}, Rgb(12, 12, 18, 0.92f * a), 4 * s);
    dl->AddRectFilledMultiColor({xx, y}, {xx + 3.5f * s, y + h}, AccentA(a), AccentA(a), AccentB(a), AccentB(a));
    float tx = xx + 18 * s;
    if (it->tone) {
      dl->AddCircleFilled({tx + 4 * s, y + h * 0.5f}, 4.5f * s, WithAlpha(it->tone == 1 ? kGood : kWarn, a));
      tx += dot;
    }
    Text(dl, F().row, 15 * s, {tx, y + (h - ts.y) * 0.5f}, IM_COL32(245, 246, 250, (int)(255 * a)), it->text.c_str());
  }
}
}  // namespace cpv::ui
