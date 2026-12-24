#pragma once
// cpVICE - menu model. Feature files build pages/items once in their Build() function;
// the menu renderer (ui/menu.cpp) draws and navigates them.
//
// Item ids are dotted ("veh.god"). The id is also the i18n key: "<id>" = label,
// "<id>.d" = description. Values of Toggle/Float/Int/Choice items are saved to
// settings.ini by id and restored on start (OnChange fires once when the game is ready
// for every restored value that differs from its default). Use NoSave() to opt out.
//
// Callbacks (actions, OnChange) run on the MENU thread (render thread). Anything that calls
// natives must be wrapped:   script::Run([]{ ... native::Call(...) ... });
#include "../core/common.hpp"
#include "i18n.hpp"

struct ImDrawList;

namespace cpv::ui {

class Page;

class Item {
 public:
  enum class Kind { Action, Toggle, Float, Int, Choice, Page, List, Separator, Info };

  // Fluent modifiers ------------------------------------------------------------
  Item& OnChange(std::function<void()> fn);                 // after value changed by user
  Item& When(std::function<bool()> available, const char* reasonKey = nullptr);  // greyed out if false
  Item& Value(std::function<std::string()> text);           // right-side text (Action/Info/Page)
  Item& NoSave();                                           // do not persist value
  Item& Hotkey(int vk);                                     // default key binding (user can rebind)
  Item& Confirm();                                          // action needs a second press
  Item& Hidden(std::function<bool()> hidden);               // hide dynamically
  Item& NoBind();                                           // never offered for a hotkey
  Item& Icon(const char* utf8Glyph);                        // glyph from the icon font (tab rows)
  // Int rows: Left/Right jump between these values instead of stepping (typing still sets any
  // value in range). Useful for money amounts: common values one press apart.
  Item& Presets(std::vector<int> values);

  // Introspection (used by the renderer) -----------------------------------------
  Kind kind = Kind::Action;
  std::string id;
  Page* sub = nullptr;          // Kind::Page
  bool* b = nullptr;            // Toggle (and ToggleFloat/ToggleInt)
  float* f = nullptr; float fmin = 0, fmax = 1, fstep = 0.1f; const char* ffmt = "%.1f";
  int* i = nullptr;   int imin = 0, imax = 1, istep = 1;      const char* ifmt = "%d";
  std::vector<int> presets;     // Int: Left/Right targets (sorted), see Presets()
  bool rawOptions = false;      // Choice: options are display text, not i18n keys
  std::vector<std::string> options;
  std::function<void()> action, changed;
  std::function<bool()> available, hidden;
  std::function<std::string()> valueText;
  const char* reasonKey = nullptr;
  bool save = true, confirm = false, bindable = true;
  int hotkey = 0;               // default binding (vk | modifier bits, see ui::kMod*)
  const char* icon = nullptr;
  // List
  // image: optional thumbnail shown in the preview card, relative to the "images" folder next to
  // cpVICE.dll ("weapons/duke-1922.png", see ImageKey). A missing file just shows no picture.
  struct Entry { std::string name, sub, detail; uint64_t data = 0; std::string image; };
  std::function<const std::vector<Entry>&()> listSource;
  std::function<void(const Entry&)> listPick;
  // defaults captured at creation for persistence
  bool defB = false; float defF = 0; int defI = 0;
};

using ListEntry = Item::Entry;

// Thumbnail path for a list entry: "<folder>/<slug of name>.png", where the slug is the name in
// lower case with every run of other characters turned into one '-' ("Chef's Knife" ->
// "chef-s-knife"). assets/images/<folder>/ holds the files; build.cmd copies them to build/images.
std::string ImageKey(const char* folder, std::string_view name);

class Page {
 public:
  explicit Page(std::string id) : id(std::move(id)) {}
  // Nested page (shown as a row with a chevron). Same id returns the same page.
  Page& Sub(const char* id);
  Item& Action(const char* id, std::function<void()> fn);
  Item& Toggle(const char* id, bool* v);
  Item& Toggle(const char* id, bool* v, std::function<void(bool)> changed);
  Item& Float(const char* id, float* v, float min, float max, float step, const char* fmt = "%.1f");
  Item& Int(const char* id, int* v, int min, int max, int step = 1, const char* fmt = "%d");
  // Option keys are i18n keys (e.g. "wld.weather.o.rain").
  Item& Choice(const char* id, int* idx, std::vector<std::string> optionKeys);
  // Options shown verbatim (names of cars, people...).
  Item& ChoiceText(const char* id, int* idx, std::vector<std::string> texts);
  // Toggle + value on the same row: Enter toggles, Left/Right edits the value.
  Item& ToggleFloat(const char* id, bool* on, float* v, float min, float max, float step, const char* fmt = "%.1fx");
  Item& ToggleInt(const char* id, bool* on, int* v, int min, int max, int step = 1, const char* fmt = "%d");
  Item& Separator(const char* id);
  Item& Info(const char* id, std::function<std::string()> text);
  // Large searchable list (vehicles, weapons, peds, places). Enter -> pick(entry).
  // Typing filters the list; the left preview card shows name/sub/detail.
  Item& List(const char* id, std::function<const std::vector<ListEntry>&()> source,
             std::function<void(const ListEntry&)> pick);

  std::string id;
  std::vector<std::unique_ptr<Item>> items;
  std::vector<std::unique_ptr<Page>> pages;
  Page* parent = nullptr;
  int cursor = 0, scroll = 0;   // navigation state
 private:
  Item& Add(Item::Kind k, const char* id);
};

// Top-level tabs, created by the core in this order:
//   "player" "teleport" "vehicle" "world" "progress" "hud" "settings"
Page& Tab(const char* id);
Page& Root();

// Hotkey codes: virtual key in the low byte, modifiers above it.
constexpr int kModCtrl = 0x100, kModShift = 0x200, kModAlt = 0x400;
std::string KeyText(int code);          // "Ctrl+F5"

// Toasts (bottom-left, ~3 s).
void Notify(const std::string& text);
void NotifyKey(const char* key, ...);   // localized printf: NotifyKey("tp.saved", slot)

bool IsOpen();
bool DebugMode();                       // Settings > Debug mode (shows the debug lab)

// Render-thread overlay drawing (ESP, HUD widgets). Called every frame even when the menu
// is closed. Never call natives here: gather data in script::Every and hand it over.
int OnDraw(const char* name, std::function<void(ImDrawList*)> fn);

// Small persistent text files in DataDir() (atomic replace). Used for saves/garages/bookmarks.
std::string MenuKeyName();          // the key that opens the menu, as shown to the user
bool ReadText(const wchar_t* fileName, std::string& out);
bool WriteText(const wchar_t* fileName, const std::string& text);
}  // namespace cpv::ui

namespace cpv::render {
// The camera/ESP module publishes the current view-projection (row-major, world->clip)
// from the script thread; WorldToScreen can then be used on the render thread.
void SetViewProj(const float m[16]);
bool WorldToScreen(const Vec3& p, float& sx, float& sy);
float Width();
float Height();
}  // namespace cpv::render
