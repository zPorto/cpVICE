// cpVICE menu: model, navigation, search, hotkeys, persistence, toasts.
#include "ui_internal.hpp"
#include "../render/input.hpp"
#include "../game/game.hpp"
#include "imgui.h"
#include <map>
#include <set>
#include <cstdarg>
#include <cstdio>
#include <algorithm>

namespace cpv::ui {
namespace {
Config g_cfg;
Fonts g_fonts;
std::atomic<bool> g_open{false};
std::atomic<bool> g_unload{false};

Page* g_root = nullptr;
Page* g_hkPage = nullptr;                    // detached page holding the hotkey manager's own items
std::vector<Item*> g_all;                    // every item, for search/persistence/binds
std::map<std::string, Item*> g_byId;
std::map<std::string, std::string> g_saved;  // id -> saved value text
std::map<std::string, int> g_binds;          // id -> key code (0 = default removed by the user)
std::map<std::string, int> g_defaults;       // id -> default key code
std::vector<Item*> g_restored;               // items whose restored value differs from default
bool g_dirty = false;
uint64_t g_dirtyAt = 0;

std::mutex g_toastMx;
std::vector<Toast> g_toasts;

std::mutex g_drawMx;
std::vector<std::pair<int, std::function<void(ImDrawList*)>>> g_draws;
int g_drawId = 1;

std::mutex g_vpMx;
float g_vp[16] = {};
bool g_vpValid = false;
float g_w = 1920, g_h = 1080;

std::atomic<bool> g_stImage{false}, g_stHook{false};
std::atomic<size_t> g_stNatives{0};

// Icon glyphs (Segoe Fluent Icons / Segoe MDL2 Assets private-use code points), UTF-8.
const char* kIcoPlayer = "\xEE\x9D\xBB";    // U+E77B Contact
const char* kIcoTeleport = "\xEE\x9C\x87";  // U+E707 MapPin
const char* kIcoVehicle = "\xEE\xA0\x84";   // U+E804 Car
const char* kIcoWorld = "\xEE\x9D\xB4";     // U+E774 Globe
const char* kIcoProgress = "\xEE\x9F\x81";  // U+E7C1 Flag
const char* kIcoHud = "\xEE\xA2\x90";       // U+E890 View
const char* kIcoSettings = "\xEE\x9C\x93";  // U+E713 Setting
const char* kIcoSearch = "\xEE\x9C\xA1";    // U+E721 Search
const char* kIcoKeys = "\xEE\x9D\xA5";      // U+E765 KeyboardClassic
const char* kIcoActive = "\xEE\xA5\x85";    // U+E945 LightningBolt
const char* kIcoMoney = "\xEE\xA3\x87";     // U+E8C7 PaymentCard
const char* kIcoWeapon = "\xEE\x9F\x88";    // U+E7C8 Record (target dot)
const char* kIcoMove = "\xEE\xA0\x85";      // U+E805 Walk
const char* kIcoDebug = "\xEE\xAF\xA8";     // U+EBE8 Bug

// ---- navigation state --------------------------------------------------------------------
struct NavFrame {
  enum Kind { PAGE, LIST, SEARCH, BINDS, PICK, ACTIVE } kind = PAGE;
  Page* page = nullptr;
  Item* list = nullptr;
  std::string filter;
  int cursor = 0, scroll = 0;
  // list cache
  const std::vector<ListEntry>* src = nullptr;
  size_t srcSize = 0;
  std::string cachedFilter = "\x01";
  std::vector<int> idx;
};
std::vector<NavFrame> g_stack;
Item* g_confirmItem = nullptr;
// Typed value entry: on a number row, typing a digit starts editing; Enter applies, Esc cancels.
Item* g_edit = nullptr;
std::string g_editBuf;
uint64_t g_confirmAt = 0;
Item* g_bindTarget = nullptr;
bool g_bindMenuKey = false;
bool g_bindArmed = false;  // all keys released since bind mode started
bool g_bindFromPick = false;

// Hotkey manager's own action items
Item* g_hkAdd = nullptr;
Item* g_hkReset = nullptr;
Item* g_hkClear = nullptr;

// ---- helpers ------------------------------------------------------------------------------
std::string Lower(std::string_view s) {
  // ASCII lower + strip common Latin-1 accents (UTF-8 C3 xx) for accent-insensitive search.
  std::string o;
  o.reserve(s.size());
  for (size_t i = 0; i < s.size(); i++) {
    unsigned char c = s[i];
    if (c == 0xC3 && i + 1 < s.size()) {
      unsigned char d = (unsigned char)s[i + 1] | 0x20;  // fold case of the second byte
      char m = 0;
      if (d >= 0xA0 && d <= 0xA5) m = 'a'; else if (d == 0xA7) m = 'c';
      else if (d >= 0xA8 && d <= 0xAB) m = 'e'; else if (d >= 0xAC && d <= 0xAF) m = 'i';
      else if (d == 0xB1) m = 'n'; else if (d >= 0xB2 && d <= 0xB6) m = 'o';
      else if (d >= 0xB9 && d <= 0xBC) m = 'u';
      if (m) { o += m; i++; continue; }
    }
    o += (char)((c >= 'A' && c <= 'Z') ? c + 32 : c);
  }
  return o;
}

// Keyboard order for the hotkey list: F1-F12, 0-9, A-Z, Num 0-9, numpad symbols, navigation keys,
// other keys, mouse buttons. Plain keys come before Ctrl/Shift/Alt combinations of the same key.
int KeyGroup(int vk) {
  if (vk >= VK_F1 && vk <= VK_F24) return 0;
  if (vk >= '0' && vk <= '9') return 1;
  if (vk >= 'A' && vk <= 'Z') return 2;
  if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return 3;
  if (vk >= VK_MULTIPLY && vk <= VK_DIVIDE) return 4;
  switch (vk) {
    case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
    case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT: return 5;
    case VK_LBUTTON: case VK_RBUTTON: case VK_MBUTTON: case VK_XBUTTON1: case VK_XBUTTON2: return 7;
  }
  return 6;
}
int KeyIndex(int vk) {  // position inside its group
  static const int nav[] = {VK_INSERT, VK_DELETE, VK_HOME, VK_END, VK_PRIOR, VK_NEXT, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT};
  static const int pad[] = {VK_DIVIDE, VK_MULTIPLY, VK_SUBTRACT, VK_ADD, VK_DECIMAL};
  for (int i = 0; i < 10; i++) if (nav[i] == vk) return i;
  for (int i = 0; i < 5; i++) if (pad[i] == vk) return i;
  return vk;
}
bool KeyBefore(int a, int b) {
  const int va = a & 0xFF, vb = b & 0xFF;
  if (KeyGroup(va) != KeyGroup(vb)) return KeyGroup(va) < KeyGroup(vb);
  if (KeyIndex(va) != KeyIndex(vb)) return KeyIndex(va) < KeyIndex(vb);
  return (a & ~0xFF) < (b & ~0xFF);  // plain, then Ctrl, Shift, Alt combinations
}

std::string KeyName(int vk) {
  if (!vk) return "-";
  switch (vk) {
    case VK_F1: case VK_F2: case VK_F3: case VK_F4: case VK_F5: case VK_F6: case VK_F7: case VK_F8:
    case VK_F9: case VK_F10: case VK_F11: case VK_F12: return "F" + std::to_string(vk - VK_F1 + 1);
    case VK_INSERT: return "Insert"; case VK_DELETE: return "Delete"; case VK_HOME: return "Home";
    case VK_END: return "End"; case VK_PRIOR: return "PgUp"; case VK_NEXT: return "PgDn";
    case VK_MULTIPLY: return "Num *"; case VK_ADD: return "Num +"; case VK_SUBTRACT: return "Num -";
    case VK_DIVIDE: return "Num /"; case VK_DECIMAL: return "Num ."; case VK_PAUSE: return "Pause";
    case VK_SCROLL: return "ScrLk"; case VK_CAPITAL: return "Caps"; case VK_TAB: return "Tab";
    case VK_SPACE: return "Space"; case VK_RETURN: return "Enter"; case VK_BACK: return "Backspace";
    case VK_UP: return "Up"; case VK_DOWN: return "Down"; case VK_LEFT: return "Left"; case VK_RIGHT: return "Right";
    case VK_XBUTTON1: return "Mouse 4"; case VK_XBUTTON2: return "Mouse 5"; case VK_MBUTTON: return "Mouse 3";
  }
  if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "Num " + std::to_string(vk - VK_NUMPAD0);
  if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) return std::string(1, (char)vk);
  char name[64] = {};
  UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
  wchar_t wn[64] = {};
  if (sc && GetKeyNameTextW((LONG)(sc << 16), wn, 64) > 0) {
    WideCharToMultiByte(CP_UTF8, 0, wn, -1, name, sizeof name, nullptr, nullptr);
    return name;
  }
  snprintf(name, sizeof name, "VK %02X", vk);
  return name;
}

bool IsModifier(int vk) {
  return vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || (vk >= VK_LSHIFT && vk <= VK_RMENU) || vk == VK_LWIN || vk == VK_RWIN;
}
int ModsNow() {
  int m = 0;
  if (input::Down(VK_CONTROL)) m |= kModCtrl;
  if (input::Down(VK_SHIFT)) m |= kModShift;
  if (input::Down(VK_MENU)) m |= kModAlt;
  return m;
}

const char* Label(const Item* it) { return i18n::T(it->kind == Item::Kind::Page && it->sub ? it->sub->id.c_str() : it->id.c_str()); }
std::string Desc(const Item* it) {
  std::string k = (it->kind == Item::Kind::Page && it->sub ? it->sub->id : it->id) + ".d";
  const char* d = i18n::Find(k.c_str());
  return d ? d : "";
}
bool Avail(const Item* it) { return !it->available || it->available(); }
bool Hidden(const Item* it) { return it->hidden && it->hidden(); }
bool Bindable(const Item* it) {
  if (!it || !it->bindable) return false;
  switch (it->kind) {
    case Item::Kind::Action: case Item::Kind::Toggle: case Item::Kind::Choice: return true;
    default: return false;
  }
}
int BindOf(const Item* it) {
  auto b = g_binds.find(it->id);
  return b == g_binds.end() ? 0 : b->second;
}

void MarkDirty() { g_dirty = true; g_dirtyAt = NowMs(); }

void FireChanged(Item* it) {
  MarkDirty();
  if (it->changed) {
    try { it->changed(); } catch (...) { Log("menu: OnChange of '%s' threw", it->id.c_str()); }
  }
}

std::string Fmt(const char* fmt, double v) { char b[64]; snprintf(b, sizeof b, fmt, v); return b; }
std::string FmtI(const char* fmt, int v) { char b[64]; snprintf(b, sizeof b, fmt, v); return b; }

std::string OptionText(const Item* it) {
  if (!it->i || it->options.empty()) return "";
  int k = std::clamp(*it->i, 0, (int)it->options.size() - 1);
  return it->rawOptions ? it->options[k] : i18n::T(it->options[k].c_str());
}

std::string ValueText(const Item* it) {
  if (it == g_edit) return g_editBuf + "_";
  if (it->valueText) { try { return it->valueText(); } catch (...) { return ""; } }
  switch (it->kind) {
    case Item::Kind::Float: return it->f ? Fmt(it->ffmt, *it->f) : "";
    case Item::Kind::Int: return it->i ? FmtI(it->ifmt, *it->i) : "";
    case Item::Kind::Choice: return OptionText(it);
    case Item::Kind::Toggle:
      if (it->f) return Fmt(it->ffmt, *it->f);
      if (it->i) return FmtI(it->ifmt, *it->i);
      return "";
    default: return "";
  }
}

// ---- persistence --------------------------------------------------------------------------
std::string ValueOf(const Item* it) {
  switch (it->kind) {
    case Item::Kind::Toggle: {
      std::string s = (it->b && *it->b) ? "1" : "0";
      if (it->f) s += "|" + Fmt("%.4g", *it->f);
      if (it->i) s += "|" + std::to_string(*it->i);
      return s;
    }
    case Item::Kind::Float: return it->f ? Fmt("%.4g", *it->f) : "";
    case Item::Kind::Int: case Item::Kind::Choice: return it->i ? std::to_string(*it->i) : "";
    default: return "";
  }
}
bool Persistable(const Item* it) {
  if (!it->save) return false;
  return it->kind == Item::Kind::Toggle || it->kind == Item::Kind::Float || it->kind == Item::Kind::Int || it->kind == Item::Kind::Choice;
}
bool Differs(const Item* it) {
  switch (it->kind) {
    case Item::Kind::Toggle: return (it->b && *it->b != it->defB) || (it->f && *it->f != it->defF) || (it->i && *it->i != it->defI);
    case Item::Kind::Float: return it->f && *it->f != it->defF;
    case Item::Kind::Int: case Item::Kind::Choice: return it->i && *it->i != it->defI;
    default: return false;
  }
}
void ApplySaved(Item* it, const std::string& v) {
  try {
    switch (it->kind) {
      case Item::Kind::Toggle: {
        size_t p1 = v.find('|');
        if (it->b) *it->b = v[0] == '1';
        if (p1 != std::string::npos) {
          std::string rest = v.substr(p1 + 1);
          if (it->f) *it->f = std::clamp(std::stof(rest), it->fmin, it->fmax);
          else if (it->i) *it->i = std::clamp(std::stoi(rest), it->imin, it->imax);
        }
        break;
      }
      case Item::Kind::Float: if (it->f) *it->f = std::clamp(std::stof(v), it->fmin, it->fmax); break;
      case Item::Kind::Int: if (it->i) *it->i = std::clamp(std::stoi(v), it->imin, it->imax); break;
      case Item::Kind::Choice: if (it->i) *it->i = std::clamp(std::stoi(v), 0, std::max(0, (int)it->options.size() - 1)); break;
      default: break;
    }
  } catch (...) {
  }
}

void LoadFile() {
  std::string text;
  if (!ReadText(L"settings.ini", text)) return;
  std::string section;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t e = text.find('\n', pos);
    std::string line = text.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
    pos = e == std::string::npos ? text.size() : e + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.empty() || line[0] == ';' || line[0] == '#') continue;
    if (line[0] == '[') { section = line.substr(1, line.find(']') - 1); continue; }
    size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string k = line.substr(0, eq), v = line.substr(eq + 1);
    try {
      if (section == "cpvice") {
        if (k == "menu_key") g_cfg.menuKey = std::stoi(v);
      } else if (section == "values") {
        g_saved[k] = v;
      } else if (section == "binds") {
        int code = std::stoi(v);
        if (code >= 0 && code < 0x800) g_binds[k] = code;
      }
    } catch (...) {
    }
  }
}

// ---- views -----------------------------------------------------------------------------------
void CollectAll(Page* p, const std::string& crumb, std::vector<std::pair<Item*, std::string>>& out) {
  for (auto& it : p->items) {
    if (it->kind == Item::Kind::Page && Hidden(it.get())) continue;   // e.g. the debug lab outside debug mode
    if (it->kind == Item::Kind::Separator || it->kind == Item::Kind::Info) continue;
    out.emplace_back(it.get(), crumb);
    if (it->kind == Item::Kind::Page && it->sub) {
      std::string c = crumb.empty() ? i18n::T(it->sub->id.c_str()) : crumb + " / " + i18n::T(it->sub->id.c_str());
      CollectAll(it->sub, c, out);
    }
  }
}
std::vector<std::pair<Item*, std::string>> g_searchPool;
std::vector<std::pair<Item*, std::string>>& Pool() {
  if (g_searchPool.empty() && g_root) CollectAll(g_root, "", g_searchPool);
  return g_searchPool;
}
std::string CrumbOf(const Item* it) {
  for (auto& [x, c] : Pool()) if (x == it) return c;
  return "";
}

// Toggles switched on inside a page tree (settings excluded).
int CountOn(const Page* p) {
  int n = 0;
  for (auto& it : p->items) {
    if (it->kind == Item::Kind::Toggle && it->b && *it->b && it->id.rfind("set.", 0) != 0) n++;
    if (it->kind == Item::Kind::Page && it->sub && it->sub->id != "settings") n += CountOn(it->sub);
  }
  return n;
}
int CountActiveAll() { return g_root ? CountOn(g_root) : 0; }

// "Pause all features": switch every active feature toggle off (settings excluded), remember which,
// and switch the same ones back on later. Lets the user check whether something the trainer keeps
// active (god mode, infinite items...) is what the game reacts to, e.g. when saving is greyed out.
std::vector<Item*> g_paused;
void CollectOn(Page* p, std::vector<Item*>& out) {
  for (auto& it : p->items) {
    if (it->kind == Item::Kind::Toggle && it->b && *it->b && it->id.rfind("set.", 0) != 0) out.push_back(it.get());
    if (it->kind == Item::Kind::Page && it->sub && it->sub->id != "settings") CollectOn(it->sub, out);
  }
}
void SetToggle(Item* it, bool on) {
  if (!it->b || *it->b == on) return;
  *it->b = on;
  if (it->changed) it->changed();
}
void TogglePauseAll() {
  if (g_paused.empty()) {
    if (g_root) CollectOn(g_root, g_paused);
    if (g_paused.empty()) { Notify(i18n::T("ui.active.none")); return; }
    std::string ids;
    for (Item* it : g_paused) { SetToggle(it, false); ids += " " + it->id; }
    Log("menu: paused %d feature(s):%s", (int)g_paused.size(), ids.c_str());
    Notify(i18n::F("ui.pause.msg.off", (int)g_paused.size()));
  } else {
    for (Item* it : g_paused) SetToggle(it, true);
    Log("menu: resumed %d feature(s)", (int)g_paused.size());
    Notify(i18n::F("ui.pause.msg.on", (int)g_paused.size()));
    g_paused.clear();
  }
}
std::string ChipOn(int n) { return n > 0 ? i18n::F("ui.chip.on", n) : std::string(); }

Row MakeRow(Item* it) {
  Row r;
  r.item = it;
  r.label = Label(it);
  r.enabled = Avail(it);
  r.icon = it->icon;
  switch (it->kind) {
    case Item::Kind::Separator: r.separator = true; r.selectable = false; break;
    case Item::Kind::Info: r.right = ValueText(it); break;
    case Item::Kind::Page:
      r.pageLike = true;
      r.right = it->valueText ? ValueText(it) : "";
      if (it->sub && r.right.empty()) r.chip = ChipOn(CountOn(it->sub));
      break;
    case Item::Kind::List: r.pageLike = true; r.right = it->valueText ? ValueText(it) : ""; break;
    case Item::Kind::Toggle:
      r.isToggle = true; r.toggleOn = it->b && *it->b;
      r.hasValue = it->f || it->i; r.right = ValueText(it);
      break;
    case Item::Kind::Float: case Item::Kind::Int: case Item::Kind::Choice:
      r.hasValue = true; r.right = ValueText(it); break;
    case Item::Kind::Action:
      r.right = ValueText(it);
      if (g_confirmItem == it && NowMs() - g_confirmAt < 3000) r.right = i18n::T("common.confirm");
      break;
  }
  int code = BindOf(it);
  if (code > 0) r.key = KeyText(code);
  return r;
}

// Separators show how many toggles of their section are on.
void SectionChips(std::vector<Row>& rows) {
  for (size_t i = 0; i < rows.size(); i++) {
    if (!rows[i].separator) continue;
    int on = 0;
    for (size_t j = i + 1; j < rows.size() && !rows[j].separator; j++)
      if (rows[j].isToggle && rows[j].toggleOn) on++;
    rows[i].chip = ChipOn(on);
  }
}

Row SepRow(const char* key, const std::string& chip = {}) {
  Row r; r.label = i18n::T(key); r.separator = true; r.selectable = false; r.chip = chip;
  return r;
}

void ClampCursor(NavFrame& f, const std::vector<Row>& rows, int dir) {
  int n = (int)rows.size();
  if (!n) { f.cursor = 0; return; }
  f.cursor = std::clamp(f.cursor, 0, n - 1);
  int guard = n;
  while (!rows[f.cursor].selectable && guard-- > 0) {
    f.cursor += dir ? dir : 1;
    if (f.cursor >= n) f.cursor = 0;
    if (f.cursor < 0) f.cursor = n - 1;
  }
}

void RefreshListCache(NavFrame& f) {
  const auto& src = f.list->listSource();
  if (f.src == &src && f.srcSize == src.size() && f.cachedFilter == f.filter) return;
  f.src = &src; f.srcSize = src.size(); f.cachedFilter = f.filter;
  f.idx.clear();
  std::string q = Lower(f.filter);
  for (int i = 0; i < (int)src.size(); i++) {
    if (q.empty() || Lower(src[i].name).find(q) != std::string::npos || Lower(src[i].sub).find(q) != std::string::npos ||
        Lower(src[i].detail).find(q) != std::string::npos)
      f.idx.push_back(i);
  }
}

std::string FrameTitle(const NavFrame& f) {
  switch (f.kind) {
    case NavFrame::PAGE: return f.page == g_root ? std::string(CPV_NAME) : std::string(i18n::T(f.page->id.c_str()));
    case NavFrame::LIST: return Label(f.list);
    case NavFrame::SEARCH: return i18n::T("ui.search");
    case NavFrame::BINDS: return i18n::T("set.binds");
    case NavFrame::PICK: return i18n::T("hk.add");
    case NavFrame::ACTIVE: return i18n::T("ui.active");
  }
  return "";
}

void BuildView(NavFrame& f, View& v) {
  v.rows.clear();
  v.filter = f.filter;
  v.filtering = false;
  v.preview = nullptr;
  v.title = FrameTitle(f);
  v.crumbs.clear();
  for (size_t i = 1; i + 1 < g_stack.size(); i++) v.crumbs.push_back(FrameTitle(g_stack[i]));

  if (f.kind == NavFrame::PAGE) {
    for (auto& it : f.page->items)
      if (!Hidden(it.get())) v.rows.push_back(MakeRow(it.get()));
    if (f.page == g_root) {
      for (auto& r : v.rows)
        if (r.item && r.item->id == "ui.active") r.chip = ChipOn(CountActiveAll());
    } else {
      SectionChips(v.rows);
    }
  } else if (f.kind == NavFrame::BINDS) {
    v.rows.push_back(SepRow("hk.sep.general"));
    for (auto& it : g_hkPage->items) {
      if (it.get() == g_hkAdd) {
        v.rows.push_back(SepRow("hk.sep.add"));
        Row r = MakeRow(it.get());
        r.accent = true;
        v.rows.push_back(r);
        // the bound features come right after "add"
        struct Bound { int code; std::string crumb; Item* item; };
        std::vector<Bound> bound;
        for (auto& [id, code] : g_binds) {
          if (code <= 0) continue;
          auto f2 = g_byId.find(id);
          if (f2 != g_byId.end()) bound.push_back({code, CrumbOf(f2->second), f2->second});
        }
        // Ordered by key the way a keyboard reads (Num 1 before Num 2, F5 before F6...).
        std::stable_sort(bound.begin(), bound.end(), [](const Bound& a, const Bound& b) {
          if (a.code != b.code) return KeyBefore(a.code, b.code);
          return a.crumb < b.crumb;
        });
        v.rows.push_back(SepRow("hk.sep.list", bound.empty() ? std::string() : std::to_string(bound.size())));
        for (auto& [code, crumb, item] : bound) {
          Row b = MakeRow(item);
          b.crumb = crumb;
          b.right.clear(); b.hasValue = false; b.pageLike = false;
          v.rows.push_back(b);
        }
        if (bound.empty()) { Row e; e.label = i18n::T("set.binds.none"); e.selectable = false; e.enabled = false; v.rows.push_back(e); }
        v.rows.push_back(SepRow("hk.sep.manage"));
        continue;
      }
      if (!Hidden(it.get())) v.rows.push_back(MakeRow(it.get()));
    }
  } else if (f.kind == NavFrame::SEARCH || f.kind == NavFrame::PICK) {
    v.filtering = true;
    std::string q = Lower(f.filter);
    bool pick = f.kind == NavFrame::PICK;
    if (!q.empty() || pick) {
      for (auto& [it, crumb] : Pool()) {
        if (Hidden(it)) continue;
        if (pick && !Bindable(it)) continue;
        if (!q.empty() && Lower(Label(it)).find(q) == std::string::npos && Lower(crumb).find(q) == std::string::npos) continue;
        Row r = MakeRow(it);
        r.crumb = crumb;
        if (pick) { r.right.clear(); r.hasValue = false; r.isToggle = false; }
        v.rows.push_back(r);
        if (v.rows.size() >= 400) break;
      }
    }
    if (v.rows.empty()) { Row r; r.label = q.empty() ? i18n::T("ui.search.hint") : i18n::T("ui.noresults"); r.selectable = false; v.rows.push_back(r); }
  } else if (f.kind == NavFrame::ACTIVE) {
    std::string lastTab;
    for (auto& [it, crumb] : Pool()) {
      if (it->kind != Item::Kind::Toggle || !it->b || !*it->b || it->id.rfind("set.", 0) == 0) continue;
      std::string tab = crumb.substr(0, crumb.find(" / "));
      if (tab != lastTab) { Row s; s.label = tab; s.separator = true; s.selectable = false; v.rows.push_back(s); lastTab = tab; }
      Row r = MakeRow(it);
      r.crumb = crumb;
      v.rows.push_back(r);
    }
    if (v.rows.empty()) { Row r; r.label = i18n::T("ui.active.none"); r.selectable = false; r.enabled = false; v.rows.push_back(r); }
  } else if (f.kind == NavFrame::LIST) {
    v.filtering = true;
    RefreshListCache(f);
    const auto& src = *f.src;
    for (int i : f.idx) {
      Row r;
      r.entry = &src[i];
      r.label = src[i].name;
      r.right = src[i].sub;
      v.rows.push_back(std::move(r));
    }
    if (v.rows.empty()) { Row r; r.label = i18n::T("ui.noresults"); r.selectable = false; v.rows.push_back(r); }
  }
  ClampCursor(f, v.rows, 0);
  int rows = std::max(4, g_cfg.rows);
  if (f.cursor < f.scroll) f.scroll = f.cursor;
  if (f.cursor >= f.scroll + rows) f.scroll = f.cursor - rows + 1;
  // keep a section header visible above the first row of its section
  if (f.scroll > 0 && f.scroll == f.cursor && v.rows[f.cursor - 1].separator) f.scroll--;
  f.scroll = std::clamp(f.scroll, 0, std::max(0, (int)v.rows.size() - rows));
  v.cursor = f.cursor;
  v.scroll = f.scroll;
  v.total = (int)v.rows.size();
  v.bindHelp = false;
  v.desc.clear();
  if (!v.rows.empty() && v.rows[f.cursor].selectable) {
    const Row& r = v.rows[f.cursor];
    if (r.item) {
      v.desc = Desc(r.item);
      if (!r.enabled && r.item->reasonKey) v.desc = i18n::T(r.item->reasonKey);
      if (!r.crumb.empty()) v.desc = r.crumb + (v.desc.empty() ? "" : "\n" + v.desc);
      v.bindHelp = Bindable(r.item) && f.kind != NavFrame::PICK;
    } else if (r.entry) {
      v.desc = r.entry->detail;
      v.preview = r.entry;
    }
  }
  v.confirmPending = g_confirmItem && NowMs() - g_confirmAt < 3000;
  v.bindPrompt.clear();
  v.bindTarget.clear();
  if (g_bindTarget || g_bindMenuKey) {
    v.bindPrompt = i18n::T(g_bindMenuKey ? "ui.bind.menu" : "ui.bind.press");
    v.bindTarget = g_bindMenuKey ? i18n::T("set.key") : Label(g_bindTarget);
  }
}

// ---- input --------------------------------------------------------------------------------
enum Nav { N_UP, N_DOWN, N_LEFT, N_RIGHT, N_OK, N_BACK, N_PGUP, N_PGDN, N_BIND, N_COUNT };
struct Rep { bool held = false; uint64_t t0 = 0, last = 0; };
Rep g_rep[N_COUNT];
bool g_prevKey[256] = {};
uint16_t g_prevPad = 0;

bool Edge(int vk) {
  bool d = input::Down(vk);
  return d && !g_prevKey[vk & 0xFF];
}

bool Repeat(int n, bool held) {
  Rep& r = g_rep[n];
  uint64_t now = NowMs();
  if (!held) { r.held = false; return false; }
  if (!r.held) { r.held = true; r.t0 = r.last = now; return true; }
  uint64_t since = now - r.t0;
  if (since < 280) return false;
  uint64_t interval = since > 1500 ? 22 : (since > 800 ? 40 : 65);
  if (now - r.last >= interval) { r.last = now; return true; }
  return false;
}

// tone: 0 neutral, 1 positive (green dot), 2 warning (amber dot)
void PushToast(const std::string& t, int tone = 0) {
  if (!g_cfg.toasts) return;
  std::lock_guard lk(g_toastMx);
  g_toasts.push_back({t, NowMs(), tone});
  if (g_toasts.size() > 6) g_toasts.erase(g_toasts.begin());
}

void Trigger(Item* it, bool fromHotkey) {
  if (!Avail(it)) {
    PushToast(std::string(Label(it)) + ": " + i18n::T(it->reasonKey ? it->reasonKey : "common.unavailable"), 2);
    return;
  }
  bool toast = fromHotkey && g_cfg.hkToasts;
  switch (it->kind) {
    case Item::Kind::Toggle:
      if (it->b) {
        *it->b = !*it->b;
        FireChanged(it);
        if (toast) PushToast(std::string(Label(it)) + "  \xC2\xB7  " + i18n::T(*it->b ? "common.on" : "common.off"), *it->b ? 1 : 0);
      }
      break;
    case Item::Kind::Action:
      if (it->confirm && !fromHotkey && !(g_confirmItem == it && NowMs() - g_confirmAt < 3000)) {
        g_confirmItem = it; g_confirmAt = NowMs();
        return;
      }
      g_confirmItem = nullptr;
      if (it->action) { try { it->action(); } catch (...) { Log("menu: action '%s' threw", it->id.c_str()); } }
      if (toast) PushToast(Label(it));
      break;
    case Item::Kind::Choice:
      if (it->i && !it->options.empty()) {
        *it->i = (*it->i + 1) % (int)it->options.size();
        FireChanged(it);
        if (toast) PushToast(std::string(Label(it)) + "  \xC2\xB7  " + OptionText(it));
      }
      break;
    default: break;
  }
}

void Adjust(Item* it, int dir, bool fast) {
  if (!Avail(it)) return;
  switch (it->kind) {
    case Item::Kind::Float: case Item::Kind::Toggle:
      if (it->f) {
        float step = it->fstep * (fast ? 10.f : 1.f);
        float v = *it->f + dir * step;
        if (v > it->fmax + step * 0.5f) v = it->fmin; else if (v < it->fmin - step * 0.5f) v = it->fmax;
        *it->f = std::clamp(std::round(v / it->fstep) * it->fstep, it->fmin, it->fmax);
        FireChanged(it);
      } else if (it->i) {
        int v = *it->i + dir * it->istep * (fast ? 10 : 1);
        if (v > it->imax) v = it->imin; else if (v < it->imin) v = it->imax;
        *it->i = v;
        FireChanged(it);
      }
      break;
    case Item::Kind::Int:
      if (it->i && !it->presets.empty()) {
        const auto& p = it->presets;
        int v = dir > 0 ? p.front() : p.back();  // wrap around past the ends
        if (dir > 0) { for (int x : p) if (x > *it->i) { v = x; break; } }
        else { for (auto r = p.rbegin(); r != p.rend(); ++r) if (*r < *it->i) { v = *r; break; } }
        *it->i = std::clamp(v, it->imin, it->imax);
        FireChanged(it);
      } else if (it->i) {
        int v = *it->i + dir * it->istep * (fast ? 10 : 1);
        if (v > it->imax) v = it->imin; else if (v < it->imin) v = it->imax;
        *it->i = v;
        FireChanged(it);
      }
      break;
    case Item::Kind::Choice:
      if (it->i && !it->options.empty()) {
        int n = (int)it->options.size();
        *it->i = ((*it->i + dir) % n + n) % n;
        FireChanged(it);
      }
      break;
    default: break;
  }
}

void Push(NavFrame f) { g_stack.push_back(std::move(f)); }
void PushKind(NavFrame::Kind k) { NavFrame f; f.kind = k; f.page = g_root; Push(std::move(f)); }

void StartBind(Item* it, bool fromPick) {
  g_bindTarget = it; g_bindArmed = false; g_bindFromPick = fromPick; g_bindMenuKey = false;
}
void RemoveBind(Item* it) {
  if (BindOf(it) <= 0) return;
  if (g_defaults.count(it->id)) g_binds[it->id] = 0; else g_binds.erase(it->id);
  PushToast(i18n::F("ui.bind.cleared", Label(it)));
  MarkDirty();
}

void SetBind(Item* it, int code) {
  // one key combination drives one feature: take it away from whoever had it
  std::vector<std::string> drop;
  for (auto& [id, c] : g_binds) {
    if (c != code || id == it->id) continue;
    auto other = g_byId.find(id);
    if (other != g_byId.end()) PushToast(i18n::F("ui.bind.moved", KeyText(code).c_str(), Label(other->second)), 2);
    if (g_defaults.count(id)) c = 0; else drop.push_back(id);
  }
  for (auto& id : drop) g_binds.erase(id);
  g_binds[it->id] = code;
  PushToast(i18n::F("ui.bind.set", Label(it), KeyText(code).c_str()), 1);
  MarkDirty();
}

void EndBind() {
  g_bindTarget = nullptr;
  g_bindMenuKey = false;
  if (g_bindFromPick && !g_stack.empty() && g_stack.back().kind == NavFrame::PICK) g_stack.pop_back();
  g_bindFromPick = false;
}

void HandleBindMode() {
  // Wait until every key is up, then take the next key together with the modifiers held.
  bool any = false;
  for (int vk = 0x08; vk < 0xFF; vk++) if (!IsModifier(vk) && input::Down(vk)) { any = true; break; }
  if (!g_bindArmed) { if (!any) g_bindArmed = true; return; }
  for (int vk = 0x08; vk < 0xFF; vk++) {
    if (IsModifier(vk) || !input::Down(vk)) continue;
    int mods = ModsNow();
    if (vk == VK_ESCAPE) { EndBind(); break; }
    if (g_bindMenuKey) {
      if (vk != VK_DELETE && vk != VK_RETURN && vk != VK_BACK) { g_cfg.menuKey = vk; MarkDirty(); }
      EndBind();
    } else if (g_bindTarget) {
      int code = vk | mods;
      if (vk == VK_DELETE && !mods) RemoveBind(g_bindTarget);
      else if (code == g_cfg.menuKey) PushToast(i18n::T("ui.bind.menukey"), 2);
      else SetBind(g_bindTarget, code);
      EndBind();
    }
    break;
  }
  for (int vk = 0; vk < 256; vk++) g_prevKey[vk] = input::Down(vk);
}

void TypeInto(std::string& s) {
  for (int vk = 'A'; vk <= 'Z'; vk++) if (Edge(vk)) s += (char)(vk + 32);
  for (int vk = '0'; vk <= '9'; vk++) if (Edge(vk)) s += (char)vk;
  if (Edge(VK_SPACE)) s += ' ';
  if (Edge(VK_OEM_MINUS) || Edge(VK_SUBTRACT)) s += '-';
  if (Edge(VK_OEM_PERIOD)) s += '.';
  if (s.size() > 32) s.resize(32);
}

View g_view;

void FireHotkeys() {
  if (!g_cfg.hotkeys || g_edit) return;
  int mods = ModsNow();
  for (auto& [id, code] : g_binds) {
    if (code <= 0) continue;
    int vk = code & 0xFF;
    if ((code & (kModCtrl | kModShift | kModAlt)) != mods) continue;
    if (!Edge(vk) || code == g_cfg.menuKey) continue;
    if (g_open && IsNavKey(vk) && !(code & (kModCtrl | kModAlt))) continue;
    auto it = g_byId.find(id);
    if (it != g_byId.end()) Trigger(it->second, true);
  }
}

bool IsNumeric(const Item* it) {
  if (!it) return false;
  switch (it->kind) {
    case Item::Kind::Int: return it->i != nullptr;
    case Item::Kind::Float: return it->f != nullptr;
    case Item::Kind::Toggle: return it->f != nullptr || it->i != nullptr;  // ToggleFloat / ToggleInt
    default: return false;
  }
}

std::string ClipboardText() {
  std::string out;
  if (!OpenClipboard(nullptr)) return out;
  if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
    if (auto* w = (const wchar_t*)GlobalLock(h)) {
      for (size_t i = 0; w[i] && out.size() < 64; i++) if (w[i] < 128) out += (char)w[i];
      GlobalUnlock(h);
    }
  }
  CloseClipboard();
  return out;
}

// Keeps the characters a number can hold; thousands separators and "$" are dropped.
void AppendNumberChars(std::string& buf, const std::string& in, bool isFloat, bool allowMinus) {
  for (char c : in) {
    if (buf.size() >= 16) break;
    if (c >= '0' && c <= '9') buf += c;
    else if (isFloat && (c == '.' || c == ',') && buf.find('.') == std::string::npos) buf += '.';
    else if (allowMinus && c == '-' && buf.empty()) buf += '-';
  }
}

void CommitEdit() {
  Item* it = g_edit;
  g_edit = nullptr;
  if (!it || g_editBuf.empty() || g_editBuf == "-" || g_editBuf == "." || !Avail(it)) return;
  if (it->f) {
    float v = std::clamp((float)strtod(g_editBuf.c_str(), nullptr), it->fmin, it->fmax);
    *it->f = v;
  } else if (it->i) {
    long long v = strtoll(g_editBuf.c_str(), nullptr, 10);
    *it->i = (int)std::clamp<long long>(v, it->imin, it->imax);
  } else {
    return;
  }
  FireChanged(it);
}

// Returns true while a value is being typed (the frame's other navigation is skipped).
bool HandleEdit(Item* it, uint16_t padEdgeOk, uint16_t padEdgeBack) {
  const bool mods = (ModsNow() & (kModCtrl | kModAlt)) != 0;
  if (!g_edit) {
    if (!IsNumeric(it) || !Avail(it) || mods) return false;
    std::string typed;
    for (int vk = '0'; vk <= '9'; vk++) if (Edge(vk)) typed += (char)vk;
    const bool isFloat = it->f != nullptr;
    const bool minus = isFloat ? it->fmin < 0 : it->imin < 0;
    if (minus && (Edge(VK_OEM_MINUS) || Edge(VK_SUBTRACT))) typed += '-';
    if (isFloat && (Edge(VK_OEM_PERIOD) || Edge(VK_DECIMAL) || Edge(VK_OEM_COMMA))) typed += '.';
    if (typed.empty()) return false;
    g_edit = it;
    g_editBuf.clear();
    AppendNumberChars(g_editBuf, typed, isFloat, minus);
    return true;
  }
  if (g_edit != it) { g_edit = nullptr; return false; }  // cursor moved away: cancel
  const bool isFloat = it->f != nullptr;
  const bool minus = isFloat ? it->fmin < 0 : it->imin < 0;
  std::string typed;
  if (!mods) {
    for (int vk = '0'; vk <= '9'; vk++) if (Edge(vk)) typed += (char)vk;
    if (Edge(VK_OEM_MINUS) || Edge(VK_SUBTRACT)) typed += '-';
    if (Edge(VK_OEM_PERIOD) || Edge(VK_DECIMAL) || Edge(VK_OEM_COMMA)) typed += '.';
  }
  if (input::Down(VK_CONTROL) && Edge('V')) typed += ClipboardText();
  AppendNumberChars(g_editBuf, typed, isFloat, minus);
  if (Edge(VK_BACK) && !g_editBuf.empty()) g_editBuf.pop_back();
  if (Edge(VK_RETURN) || padEdgeOk) CommitEdit();
  else if (Edge(VK_ESCAPE) || padEdgeBack) g_edit = nullptr;
  return true;
}

void ProcessInput() {
  bool focused = input::GameFocused();
  input::Pad pad = g_cfg.pad ? input::PadState() : input::Pad{};
  uint16_t pb = pad.connected ? pad.buttons : 0;
  auto padEdge = [&](uint16_t m) { return (pb & m) && !(g_prevPad & m); };

  if (g_bindTarget || g_bindMenuKey) { HandleBindMode(); g_prevPad = pb; return; }

  // open / close
  bool toggleMenu = focused && Edge(g_cfg.menuKey) && !(ModsNow() & (kModCtrl | kModAlt));
  if (pb & 0x0200 /*RB*/ && padEdge(0x0008 /*DPAD_RIGHT*/)) toggleMenu = true;  // opens and closes, like the key
  if (toggleMenu) {
    g_open = !g_open;
    g_edit = nullptr;
    if (g_open && g_stack.empty()) Push({NavFrame::PAGE, g_root});
  }

  if (focused) FireHotkeys();

  // The menu reopens exactly where it was closed (g_stack, cursor and filter are kept). The key press
  // that opened it is not also read as navigation: with the menu key on Home, End, Backspace, a digit
  // or a letter it would otherwise jump to the first row, go back a page or type into a list filter.
  if (g_open && focused && !g_stack.empty() && !toggleMenu) {
    NavFrame& f = g_stack.back();
    bool shift = input::Down(VK_SHIFT);
    bool text = f.kind == NavFrame::LIST || f.kind == NavFrame::SEARCH || f.kind == NavFrame::PICK;
    bool held[N_COUNT] = {};
    held[N_UP] = input::Down(VK_UP) || (!text && input::Down(VK_NUMPAD8)) || (pb & 0x0001);
    held[N_DOWN] = input::Down(VK_DOWN) || (!text && input::Down(VK_NUMPAD2)) || (pb & 0x0002);
    held[N_LEFT] = input::Down(VK_LEFT) || (!text && input::Down(VK_NUMPAD4)) || (pb & 0x0004);
    held[N_RIGHT] = input::Down(VK_RIGHT) || (!text && input::Down(VK_NUMPAD6)) || ((pb & 0x0008) && !(pb & 0x0200));
    held[N_PGUP] = input::Down(VK_PRIOR) || (pb & 0x0100);
    held[N_PGDN] = input::Down(VK_NEXT) || ((pb & 0x0200) && !(pb & 0x0008));
    bool ok = Edge(VK_RETURN) || (!text && Edge(VK_NUMPAD5)) || padEdge(0x1000);
    bool back = (Edge(VK_BACK) && !(text && !f.filter.empty())) || Edge(VK_ESCAPE) || (!text && Edge(VK_NUMPAD0)) || padEdge(0x2000);
    bool bind = Edge(VK_F11) || padEdge(0x4000 /*X*/);
    bool del = Edge(VK_DELETE) || padEdge(0x8000 /*Y*/);

    int dir = 0;
    int n = (int)g_view.rows.size();
    if (Repeat(N_UP, held[N_UP])) { f.cursor--; dir = -1; if (f.cursor < 0) f.cursor = n - 1; }
    if (Repeat(N_DOWN, held[N_DOWN])) { f.cursor++; dir = 1; if (f.cursor >= n) f.cursor = 0; }
    if (Repeat(N_PGUP, held[N_PGUP])) { f.cursor = std::max(0, f.cursor - std::max(4, g_cfg.rows)); dir = -1; }
    if (Repeat(N_PGDN, held[N_PGDN])) { f.cursor = std::min(n - 1, f.cursor + std::max(4, g_cfg.rows)); dir = 1; }
    if (Edge(VK_HOME) && !text) { f.cursor = 0; dir = 1; }
    if (Edge(VK_END) && !text) { f.cursor = n - 1; dir = -1; }
    if (dir) ClampCursor(f, g_view.rows, dir);
    if (dir) g_confirmItem = nullptr;

    // text filter
    if (text) {
      std::string before = f.filter;
      TypeInto(f.filter);
      if (Edge(VK_BACK) && !f.filter.empty()) f.filter.pop_back();
      if (f.filter != before) { f.cursor = 0; f.scroll = 0; }
    } else if (Edge(VK_F3) || (input::Down(VK_CONTROL) && Edge('F'))) {
      PushKind(NavFrame::SEARCH);
      for (int vk = 0; vk < 256; vk++) g_prevKey[vk] = input::Down(vk);
      g_prevPad = pb;
      return;
    }

    Row* cur = (n > 0 && f.cursor < n && g_view.rows[f.cursor].selectable) ? &g_view.rows[f.cursor] : nullptr;
    Item* it = cur ? cur->item : nullptr;

    // Typed value on a number row (keyboard; the pad's A/B apply or cancel).
    if (!text && f.kind != NavFrame::PICK && f.kind != NavFrame::BINDS &&
        HandleEdit(it, padEdge(0x1000), padEdge(0x2000))) {
      for (int vk = 0; vk < 256; vk++) g_prevKey[vk] = input::Down(vk);
      g_prevPad = pb;
      return;
    }

    if (it && f.kind != NavFrame::PICK) {
      if (Repeat(N_LEFT, held[N_LEFT])) Adjust(it, -1, shift);
      if (Repeat(N_RIGHT, held[N_RIGHT])) {
        if (it->kind == Item::Kind::Page || it->kind == Item::Kind::List) ok = true;
        else Adjust(it, +1, shift);
      }
    } else {
      Repeat(N_LEFT, false); Repeat(N_RIGHT, false);
    }

    bool boundRow = f.kind == NavFrame::BINDS && it && it != g_hkAdd && it != g_hkReset && it != g_hkClear && it->id.rfind("set.hk", 0) != 0;
    if (bind && it && Bindable(it) && f.kind != NavFrame::PICK) {
      StartBind(it, false);
    } else if (del && it && BindOf(it) > 0 && !text) {
      RemoveBind(it);
    } else if (ok && cur) {
      if (cur->entry && f.kind == NavFrame::LIST) {
        if (f.list->listPick) { try { f.list->listPick(*cur->entry); } catch (...) {} }
      } else if (it) {
        if (f.kind == NavFrame::PICK) {
          if (Bindable(it)) StartBind(it, true);
        } else if (boundRow) {
          StartBind(it, false);
        } else if (it->kind == Item::Kind::Page && it->sub) {
          if (Avail(it)) {
            if (it->sub->id == "set.binds") PushKind(NavFrame::BINDS);
            else Push({NavFrame::PAGE, it->sub});
          } else {
            Trigger(it, false);
          }
        } else if (it->kind == Item::Kind::List) {
          if (Avail(it) && it->listSource) { NavFrame lf; lf.kind = NavFrame::LIST; lf.list = it; Push(std::move(lf)); }
          else Trigger(it, false);
        } else if (it->id == "set.key") {
          g_bindMenuKey = true; g_bindArmed = false;
        } else {
          Trigger(it, false);
        }
      }
    } else if (back) {
      g_confirmItem = nullptr;
      if (g_stack.size() > 1) g_stack.pop_back();
      else g_open = false;
    }
  } else {
    for (auto& r : g_rep) r.held = false;
  }

  for (int vk = 0; vk < 256; vk++) g_prevKey[vk] = input::Down(vk);
  g_prevPad = pb;
}
}  // namespace

std::string KeyText(int code) {
  if (code <= 0) return "";
  std::string s;
  if (code & kModCtrl) s += "Ctrl+";
  if (code & kModShift) s += "Shift+";
  if (code & kModAlt) s += "Alt+";
  return s + KeyName(code & 0xFF);
}

// ---- public model API -------------------------------------------------------------------------
Item& Item::OnChange(std::function<void()> fn) {
  if (changed) { auto prev = changed; changed = [prev, fn] { prev(); fn(); }; }
  else changed = std::move(fn);
  return *this;
}
Item& Item::When(std::function<bool()> a, const char* reason) { available = std::move(a); reasonKey = reason; return *this; }
Item& Item::Value(std::function<std::string()> t) { valueText = std::move(t); return *this; }
Item& Item::NoSave() { save = false; return *this; }
Item& Item::Presets(std::vector<int> v) {
  std::sort(v.begin(), v.end());
  v.erase(std::unique(v.begin(), v.end()), v.end());
  presets = std::move(v);
  return *this;
}
Item& Item::Hotkey(int code) {
  hotkey = code;
  if (code) {
    g_defaults[id] = code;
    if (!g_binds.count(id)) g_binds[id] = code;
  }
  return *this;
}
Item& Item::Confirm() { confirm = true; return *this; }
Item& Item::Hidden(std::function<bool()> h) { hidden = std::move(h); return *this; }
Item& Item::NoBind() { bindable = false; return *this; }
Item& Item::Icon(const char* g) { icon = g; return *this; }

Item& Page::Add(Item::Kind k, const char* id) {
  auto it = std::make_unique<Item>();
  it->kind = k;
  it->id = id ? id : "";
  Item& ref = *it;
  items.push_back(std::move(it));
  g_all.push_back(&ref);
  g_searchPool.clear();
  return ref;
}

Page& Page::Sub(const char* sid) {
  for (auto& p : pages) if (p->id == sid) return *p;
  pages.push_back(std::make_unique<Page>(sid));
  Page& p = *pages.back();
  p.parent = this;
  Item& it = Add(Item::Kind::Page, sid);
  it.sub = &p;
  it.bindable = false;
  return p;
}
Item& Page::Action(const char* id, std::function<void()> fn) { Item& i = Add(Item::Kind::Action, id); i.action = std::move(fn); return i; }
Item& Page::Toggle(const char* id, bool* v) { Item& i = Add(Item::Kind::Toggle, id); i.b = v; i.defB = v ? *v : false; return i; }
Item& Page::Toggle(const char* id, bool* v, std::function<void(bool)> fn) {
  Item& i = Toggle(id, v);
  if (fn) i.changed = [v, fn] { fn(*v); };
  return i;
}
Item& Page::Float(const char* id, float* v, float mn, float mx, float st, const char* fmt) {
  Item& i = Add(Item::Kind::Float, id);
  i.f = v; i.fmin = mn; i.fmax = mx; i.fstep = st > 0 ? st : 0.1f; i.ffmt = fmt ? fmt : "%.1f"; i.defF = v ? *v : 0;
  return i;
}
Item& Page::Int(const char* id, int* v, int mn, int mx, int st, const char* fmt) {
  Item& i = Add(Item::Kind::Int, id);
  i.i = v; i.imin = mn; i.imax = mx; i.istep = st > 0 ? st : 1; i.ifmt = fmt ? fmt : "%d"; i.defI = v ? *v : 0;
  return i;
}
Item& Page::Choice(const char* id, int* idx, std::vector<std::string> keys) {
  Item& i = Add(Item::Kind::Choice, id);
  i.i = idx; i.options = std::move(keys); i.defI = idx ? *idx : 0;
  return i;
}
Item& Page::ChoiceText(const char* id, int* idx, std::vector<std::string> texts) {
  Item& i = Choice(id, idx, std::move(texts));
  i.rawOptions = true;
  return i;
}
Item& Page::ToggleFloat(const char* id, bool* on, float* v, float mn, float mx, float st, const char* fmt) {
  Item& i = Toggle(id, on);
  i.f = v; i.fmin = mn; i.fmax = mx; i.fstep = st > 0 ? st : 0.1f; i.ffmt = fmt ? fmt : "%.1fx"; i.defF = v ? *v : 0;
  return i;
}
Item& Page::ToggleInt(const char* id, bool* on, int* v, int mn, int mx, int st, const char* fmt) {
  Item& i = Toggle(id, on);
  i.i = v; i.imin = mn; i.imax = mx; i.istep = st > 0 ? st : 1; i.ifmt = fmt ? fmt : "%d"; i.defI = v ? *v : 0;
  return i;
}
Item& Page::Separator(const char* id) { Item& i = Add(Item::Kind::Separator, id); i.save = false; i.bindable = false; return i; }
Item& Page::Info(const char* id, std::function<std::string()> text) { Item& i = Add(Item::Kind::Info, id); i.valueText = std::move(text); i.save = false; i.bindable = false; return i; }
Item& Page::List(const char* id, std::function<const std::vector<ListEntry>&()> src, std::function<void(const ListEntry&)> pick) {
  Item& i = Add(Item::Kind::List, id);
  i.listSource = std::move(src);
  i.listPick = std::move(pick);
  i.save = false;
  i.bindable = false;
  return i;
}

Page& Root() {
  if (!g_root) g_root = new Page("root");
  return *g_root;
}
Page& Tab(const char* id) {
  Root();
  for (auto& p : g_root->pages) if (p->id == id) return *p;
  return g_root->Sub(id);
}

void Notify(const std::string& text) { PushToast(text); }
void NotifyKey(const char* key, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, key);
  vsnprintf(buf, sizeof buf, i18n::T(key), ap);
  va_end(ap);
  PushToast(buf);
}
bool IsOpen() { return g_open; }

int OnDraw(const char* name, std::function<void(ImDrawList*)> fn) {
  (void)name;
  std::lock_guard lk(g_drawMx);
  g_draws.emplace_back(g_drawId, std::move(fn));
  return g_drawId++;
}

std::string MenuKeyName() { return KeyName(g_cfg.menuKey); }
bool ReadText(const wchar_t* fileName, std::string& out) {
  std::wstring p = DataDir() + fileName;
  HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz{};
  GetFileSizeEx(h, &sz);
  if (sz.QuadPart > 16 * 1024 * 1024) { CloseHandle(h); return false; }
  out.resize((size_t)sz.QuadPart);
  DWORD rd = 0;
  BOOL ok = ReadFile(h, out.data(), (DWORD)out.size(), &rd, nullptr);
  CloseHandle(h);
  out.resize(rd);
  return ok != FALSE;
}
bool WriteText(const wchar_t* fileName, const std::string& text) {
  std::wstring p = DataDir() + fileName, tmp = p + L".tmp";
  HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  BOOL ok = WriteFile(h, text.data(), (DWORD)text.size(), &wr, nullptr);
  CloseHandle(h);
  if (!ok || wr != text.size()) return false;
  return MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
}

// ---- internal API ------------------------------------------------------------------------------
Config& Cfg() { return g_cfg; }
bool DebugMode() { return g_cfg.debug; }
Fonts& F() { return g_fonts; }
bool UnloadRequested() { return g_unload; }
void RequestUnload() { g_unload = true; }
bool CapturingText() {
  if (!g_open || g_stack.empty()) return false;
  auto k = g_stack.back().kind;
  return k == NavFrame::LIST || k == NavFrame::SEARCH || k == NavFrame::PICK;
}

bool IsNavKey(int vk) {
  if (!g_open) return false;
  switch (vk) {
    case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT: case VK_RETURN: case VK_BACK: case VK_ESCAPE:
    case VK_PRIOR: case VK_NEXT: case VK_HOME: case VK_END: case VK_F11: case VK_F3: case VK_DELETE:
    case VK_NUMPAD0: case VK_NUMPAD2: case VK_NUMPAD4: case VK_NUMPAD5: case VK_NUMPAD6: case VK_NUMPAD8:
      return true;
  }
  if (vk == g_cfg.menuKey) return true;
  if (CapturingText() && ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9') || vk == VK_SPACE || vk == VK_OEM_MINUS || vk == VK_OEM_PERIOD))
    return true;
  return false;
}

std::vector<Toast> TakeToasts() {
  std::lock_guard lk(g_toastMx);
  uint64_t now = NowMs();
  g_toasts.erase(std::remove_if(g_toasts.begin(), g_toasts.end(), [&](const Toast& t) { return now - t.t0 > 3600; }), g_toasts.end());
  return g_toasts;
}

void SetStatus(bool image, size_t natives, bool hook) { g_stImage = image; g_stNatives = natives; g_stHook = hook; }
std::string StatusText() {
  char b[128];
  snprintf(b, sizeof b, "%s  \xC2\xB7  %zu natives  \xC2\xB7  %s", g_stImage ? "image OK" : "no image", (size_t)g_stNatives,
           g_stHook ? "hook live" : "hook off");
  return b;
}

void Init() {
  LoadFile();

  // Root page: quick access first, then the tabs grouped in sections.
  auto& root = Root();
  root.Action("ui.search", [] { PushKind(NavFrame::SEARCH); }).Value([] { return std::string("Ctrl+F"); }).NoSave().NoBind().Icon(kIcoSearch);
  root.Action("ui.active", [] { PushKind(NavFrame::ACTIVE); }).NoSave().NoBind().Icon(kIcoActive);
  root.Action("ui.pause", [] { if (g_cfg.debug) TogglePauseAll(); })
      .Value([] { return g_paused.empty() ? std::string() : i18n::F("ui.pause.chip", (int)g_paused.size()); })
      .Hidden([] { return !g_cfg.debug; })
      .NoSave()
      .NoBind();
  Tab("debug");   // debug lab (features/debug/lab.cpp), shown only in debug mode
  root.Separator("ui.sep.play");
  Tab("player");
  Tab("money");
  Tab("weapon");
  Tab("move");
  Tab("teleport");
  Tab("vehicle");
  root.Separator("ui.sep.world");
  Tab("world");
  Tab("progress");
  root.Separator("ui.sep.app");
  Tab("hud");
  root.Action("ui.hotkeys", [] { PushKind(NavFrame::BINDS); })
      .Value([] { int n = 0; for (auto& [id, c] : g_binds) if (c > 0) n++; return n ? std::to_string(n) : std::string(); })
      .NoSave().NoBind().Icon(kIcoKeys);
  Tab("settings");
  for (auto& it : root.items) {
    if (it->kind != Item::Kind::Page || !it->sub) continue;
    const std::string& t = it->sub->id;
    it->icon = t == "player" ? kIcoPlayer : t == "teleport" ? kIcoTeleport : t == "vehicle" ? kIcoVehicle : t == "world" ? kIcoWorld
             : t == "progress" ? kIcoProgress : t == "hud" ? kIcoHud : t == "settings" ? kIcoSettings
             : t == "money" ? kIcoMoney : t == "weapon" ? kIcoWeapon : t == "move" ? kIcoMove
             : t == "debug" ? kIcoDebug : nullptr;
    if (t == "debug") it->Hidden([] { return !g_cfg.debug; });
  }

  // Hotkey manager items live on a detached page (shown by the BINDS view).
  g_hkPage = new Page("set.binds");
  g_hkPage->Toggle("set.hk.on", &g_cfg.hotkeys).NoBind();
  g_hkPage->Toggle("set.hk.toasts", &g_cfg.hkToasts).NoBind();
  g_hkAdd = &g_hkPage->Action("hk.add", [] { PushKind(NavFrame::PICK); }).NoSave().NoBind();
  g_hkReset = &g_hkPage->Action("hk.reset", [] {
    g_binds = g_defaults;
    PushToast(i18n::T("hk.reset.done"), 1);
    MarkDirty();
  }).Confirm().NoBind();
  g_hkClear = &g_hkPage->Action("hk.clear", [] {
    for (auto i = g_binds.begin(); i != g_binds.end();) {
      if (g_defaults.count(i->first)) { i->second = 0; ++i; } else i = g_binds.erase(i);
    }
    PushToast(i18n::T("hk.clear.done"));
    MarkDirty();
  }).Confirm().NoBind();

  auto& s = Tab("settings");
  s.Separator("set.sep.general");
  s.ChoiceText("set.lang", &g_cfg.lang, {"English", "Portugu\xC3\xAAs (Brasil)", "Espa\xC3\xB1ol"})
      .OnChange([] { i18n::Set((i18n::Lang)g_cfg.lang); g_searchPool.clear(); }).NoBind();
  s.Action("set.key", [] {}).Value([] { return KeyName(g_cfg.menuKey); }).NoBind();
  s.Sub("set.binds");
  s.Toggle("set.pad", &g_cfg.pad).NoBind();
  s.Toggle("set.block", &g_cfg.block).NoBind();
  s.Toggle("set.toasts", &g_cfg.toasts).NoBind();
  s.Separator("set.sep.look");
  auto& lay = s.Sub("set.layout");
  lay.Separator("set.sep.place");
  lay.Choice("set.side", &g_cfg.side, {"set.side.o.right", "set.side.o.left"}).NoBind();
  lay.Float("set.scale", &g_cfg.scale, 0.7f, 1.6f, 0.05f, "%.2fx");
  lay.Int("set.rows", &g_cfg.rows, 6, 20);
  lay.Separator("set.sep.style");
  lay.Float("set.opacity", &g_cfg.opacity, 0.5f, 1.0f, 0.02f, "%.0f%%").Value([] { return Fmt("%.0f%%", g_cfg.opacity * 100.0); });
  lay.Choice("set.accent", &g_cfg.accent, {"set.accent.o.dusk", "set.accent.o.ocean", "set.accent.o.lime", "set.accent.o.ember", "set.accent.o.mono"}).NoBind();
  lay.Toggle("set.preview", &g_cfg.preview).NoBind();
  lay.Separator("set.sep.reset");
  lay.Action("set.reset", [] {
    Config d;
    g_cfg.side = d.side; g_cfg.scale = d.scale; g_cfg.rows = d.rows; g_cfg.opacity = d.opacity; g_cfg.accent = d.accent;
    MarkDirty();
  }).NoBind();
  s.Separator("set.sep.trainer");
  s.Info("set.status", [] { return StatusText(); });
  // Debug mode only shows troubleshooting rows; turning it off resumes anything still paused.
  s.Toggle("set.debug", &g_cfg.debug).NoBind().OnChange([] {
    if (!g_cfg.debug && !g_paused.empty()) TogglePauseAll();
    g_searchPool.clear();   // debug lab rows join / leave the search
  });
  s.Action("set.save", [] { Save(); PushToast(i18n::T("set.saved"), 1); }).NoBind();
  s.Action("set.unload", [] { RequestUnload(); }).Confirm().NoBind();
  s.Info("set.about", [] { return std::string("v" CPV_VERSION); });
}

void AfterBuild() {
  for (Item* it : g_all) {
    if (!it->id.empty()) g_byId.emplace(it->id, it);
    if (!Persistable(it)) continue;
    auto sv = g_saved.find(it->id);
    if (sv == g_saved.end()) continue;
    ApplySaved(it, sv->second);
    if (Differs(it)) g_restored.push_back(it);
  }
  // drop bindings to features that no longer exist (renamed or removed)
  for (auto i = g_binds.begin(); i != g_binds.end();) i = g_byId.count(i->first) ? std::next(i) : g_binds.erase(i);
  i18n::Set((i18n::Lang)g_cfg.lang);
  int bound = 0;
  for (auto& [id, c] : g_binds) if (c > 0) bound++;
  Log("menu: %zu items, %zu restored values, %d hotkeys", g_all.size(), g_restored.size(), bound);
}

void ApplyRestored() {
  for (Item* it : g_restored) {
    if (it->id.rfind("set.", 0) == 0) continue;  // settings already applied
    if (it->changed) { try { it->changed(); } catch (...) {} }
  }
  g_restored.clear();
}

void Save() {
  std::string out = "; cpVICE settings - written automatically\n[cpvice]\nmenu_key=" + std::to_string(g_cfg.menuKey) + "\n\n[values]\n";
  std::set<std::string> done;
  for (Item* it : g_all) {
    if (!Persistable(it) || done.count(it->id)) continue;
    done.insert(it->id);
    out += it->id + "=" + ValueOf(it) + "\n";
  }
  out += "\n[binds]\n; virtual key + 256 Ctrl + 512 Shift + 1024 Alt. 0 = a default hotkey you removed.\n";
  for (auto& [id, code] : g_binds) out += id + "=" + std::to_string(code) + "\n";
  if (WriteText(L"settings.ini", out)) Log("settings: saved (%zu bytes)", out.size());
  g_dirty = false;
}

void Frame(float dt) {
  ImGuiIO& io = ImGui::GetIO();
  g_w = io.DisplaySize.x; g_h = io.DisplaySize.y;
  ProcessInput();
  if (g_dirty && NowMs() - g_dirtyAt > 1500) Save();

  // feature overlays
  {
    std::vector<std::function<void(ImDrawList*)>> fns;
    {
      std::lock_guard lk(g_drawMx);
      for (auto& [id, fn] : g_draws) fns.push_back(fn);
    }
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (auto& fn : fns) { try { fn(dl); } catch (...) {} }
  }

  if (g_open && !g_stack.empty()) {
    BuildView(g_stack.back(), g_view);
    DrawMenu(g_view, dt);
  }
  DrawToasts(dt);
}

std::string ImageKey(const char* folder, std::string_view name) {
  std::string out = std::string(folder) + "/";
  bool dash = false;
  for (unsigned char c : name) {
    if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      if (dash && out.back() != '/') out += '-';
      dash = false;
      out += (char)c;
    } else {
      dash = true;
    }
  }
  return out + ".png";
}
}  // namespace cpv::ui

// ---- world to screen ---------------------------------------------------------------------------
namespace cpv::render {
void SetViewProj(const float m[16]) {
  std::lock_guard lk(ui::g_vpMx);
  memcpy(ui::g_vp, m, sizeof ui::g_vp);
  ui::g_vpValid = true;
}
bool WorldToScreen(const Vec3& p, float& sx, float& sy) {
  float m[16];
  {
    std::lock_guard lk(ui::g_vpMx);
    if (!ui::g_vpValid) return false;
    memcpy(m, ui::g_vp, sizeof m);
  }
  float cx = m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3];
  float cy = m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7];
  float cw = m[12] * p.x + m[13] * p.y + m[14] * p.z + m[15];
  if (cw < 0.001f) return false;
  float nx = cx / cw, ny = cy / cw;
  sx = (nx + 1.f) * 0.5f * ui::g_w;
  sy = (1.f - ny) * 0.5f * ui::g_h;
  return sx > -ui::g_w && sx < 2 * ui::g_w && sy > -ui::g_h && sy < 2 * ui::g_h;
}
float Width() { return ui::g_w; }
float Height() { return ui::g_h; }
}  // namespace cpv::render
