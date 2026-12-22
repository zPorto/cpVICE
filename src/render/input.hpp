#pragma once
// Keyboard/gamepad access for the menu, plus input blocking while the menu is open.
#include "../core/common.hpp"
#include <windows.h>

namespace cpv::input {
bool Install(HWND hwnd);      // subclass the game window + API hooks (idempotent per hwnd)
void Uninstall();
HWND Window();
bool Down(int vk);            // physical key state, bypassing our own blocking
bool GameFocused();           // the game window is in the foreground

// XInput buttons (XINPUT_GAMEPAD_*), merged from XInput, the game's GameInput and Sony HID pads
// (PlayStation: Cross=A, Circle=B, Square=X, Triangle=Y, L1=LB, R1=RB, Options=START).
struct Pad { bool connected = false; uint16_t buttons = 0; };
Pad PadState();
}  // namespace cpv::input
