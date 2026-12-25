#pragma once
// Internal menu state shared by menu.cpp (model/logic) and draw.cpp (rendering).
#include "menu.hpp"
#include <windows.h>

struct ImFont;

namespace cpv::ui {

struct Config {
  int lang = 0;
  int menuKey = VK_INSERT;
  int side = 0;            // 0 right, 1 left
  float scale = 1.0f;
  int rows = 12;
  float opacity = 0.92f;
  int accent = 0;          // palette index
  bool preview = true;
  bool block = true;
  bool toasts = true;
  bool pad = true;
  bool hotkeys = true;     // master switch for every feature hotkey
  bool hkToasts = true;    // show a toast when a hotkey fires
  bool debug = false;      // shows troubleshooting rows (Pause all features)
};
Config& Cfg();

struct Fonts {
  ImFont* row = nullptr;     // Segoe UI Semibold
  ImFont* body = nullptr;    // Segoe UI
  ImFont* title = nullptr;   // Bahnschrift
  ImFont* heavy = nullptr;   // Segoe UI Black
  ImFont* light = nullptr;   // Segoe UI Light
  ImFont* icon = nullptr;    // Segoe Fluent Icons / MDL2 Assets (may be null)
};
Fonts& F();

// One visible row, prepared by the logic for the renderer.
struct Row {
  Item* item = nullptr;          // null for list entries / search results without item
  const ListEntry* entry = nullptr;
  std::string label, right, crumb;
  bool selectable = true, enabled = true, pageLike = false;
  bool isToggle = false, toggleOn = false, hasValue = false, separator = false;
  std::string key;               // hotkey badge ("Ctrl+F5"), empty if none
  std::string chip;              // small status chip ("3 on") on page rows and separators
  const char* icon = nullptr;    // glyph drawn before the label
  bool tab = false;              // main page row (home page look)
  bool accent = false;           // highlighted action row (e.g. "Add a hotkey")
};

// Glyph for a tab, sub-page, section or list id, nullptr if it has none (icons.cpp).
const char* IconOf(std::string_view id);

struct View {
  std::string title;
  const char* icon = nullptr;   // glyph next to the title
  std::vector<Row> rows;
  int cursor = 0, scroll = 0, total = 0;
  std::string desc;          // description of the selected row
  std::string filter;        // list/search filter text
  bool filtering = false;    // show the filter box
  const ListEntry* preview = nullptr;  // list preview card
  bool confirmPending = false;
  std::string bindPrompt;       // non-empty while waiting for a key
  std::string bindTarget;       // name of the feature being bound
  std::vector<std::string> crumbs;  // page path under the title
  bool bindHelp = false;        // show the F11 hint for the selected row
};

// Lifecycle (called by the render hook / bootstrap)
void Init();
void LoadFonts();
void Frame(float dt);                 // render thread, inside ImGui frame
void AfterBuild();
void ApplyRestored();
void Save();
bool UnloadRequested();
void RequestUnload();
bool IsNavKey(int vk);
bool CapturingText();

// Rendering (draw.cpp)
void DrawMenu(const View& v, float dt);
void DrawToasts(float dt);
void DrawLogo(struct ImDrawList* dl, float cx, float cy, float h, float alpha);
uint32_t AccentA(float alpha = 1.f);
uint32_t AccentB(float alpha = 1.f);

// Toast storage (menu.cpp)
struct Toast { std::string text; uint64_t t0; int tone = 0; };
std::vector<Toast> TakeToasts();      // copy of live toasts (expired removed)

// Status line for Settings > Status
std::string StatusText();
void SetStatus(bool image, size_t natives, bool hook);
}  // namespace cpv::ui
