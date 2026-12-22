// Menu input + input blocking while the menu is open.
//
// Controllers come from three sources, merged into XInput button bits:
//  1. XInput (Xbox pads, Steam Input in Xbox mode).
//  2. GameInput, the same IGameInput object the game reads. The host maps any controller it
//     supports (DualSense, DualShock 4, ...) to a gamepad there, so whatever drives the game also
//     drives the menu. The game keeps the interface at image+0x9AB15E8 (getter 0x59258A0 creates
//     it through the GameInput.dll import, ordinal 1). It reads the pad with GetCurrentReading
//     (vtable +0x20, kind 0x40000) and GetGamepadState (reading vtable +0xB0); see the call at
//     0x6AED9F. We hook that GetGamepadState so the menu can hide its buttons from the game.
//  3. Raw HID for Sony pads (DualSense, DualSense Edge, DualShock 4), read-only and shared, in
//     case the host does not expose them through GameInput. Nothing is ever written to the pad.
#include "input.hpp"
#include "../game/game.hpp"
#include "../ui/ui_internal.hpp"
#include <xinput.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <atomic>
#include <thread>
#include <vector>
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "hid.lib")

namespace cpv::input {
namespace {
HWND g_hwnd = nullptr;
WNDPROC g_origProc = nullptr;
using GAKS = SHORT(WINAPI*)(int);
using GRID = UINT(WINAPI*)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
using XGS = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
GAKS o_GetAsyncKeyState = nullptr;
GRID o_GetRawInputData = nullptr;
XGS o_XInputGetState = nullptr;
XGS g_xinput = nullptr;

// XInput bits the menu uses for navigation (hidden from the game while the menu is open).
constexpr uint16_t kXNav = XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT |
                           XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_X |
                           XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER;

bool Blocking() { return ui::IsOpen() && ui::Cfg().block; }
bool PadBlocking() { return ui::IsOpen() && ui::Cfg().pad; }

SHORT WINAPI HkGetAsyncKeyState(int vk) {
  if (Blocking() && ui::IsNavKey(vk)) return 0;
  return o_GetAsyncKeyState(vk);
}
UINT WINAPI HkGetRawInputData(HRAWINPUT h, UINT cmd, LPVOID data, PUINT size, UINT hdr) {
  UINT r = o_GetRawInputData(h, cmd, data, size, hdr);
  if (data && cmd == RID_INPUT && r != (UINT)-1 && Blocking()) {
    auto* ri = static_cast<RAWINPUT*>(data);
    if (ri->header.dwType == RIM_TYPEKEYBOARD && ui::IsNavKey(ri->data.keyboard.VKey)) ri->data.keyboard.VKey = 0xFF;
  }
  return r;
}
DWORD WINAPI HkXInputGetState(DWORD idx, XINPUT_STATE* st) {
  DWORD r = o_XInputGetState(idx, st);
  if (r == ERROR_SUCCESS && st && PadBlocking()) st->Gamepad.wButtons &= ~kXNav;
  return r;
}

// ---- GameInput (v0 ABI, as the title calls it) -------------------------------------------------
constexpr uint32_t kGiKindGamepad = 0x00040000;
constexpr size_t kGiGetCurrentReading = 0x20 / 8, kGiGetGamepadState = 0xB0 / 8;
struct GiGamepadState { uint32_t buttons; float lt, rt, lx, ly, rx, ry; };
// GameInputGamepadButtons -> XInput bit.
constexpr struct { uint32_t gi; uint16_t x; } kGiMap[] = {
    {0x0001, XINPUT_GAMEPAD_START},          {0x0002, XINPUT_GAMEPAD_BACK},
    {0x0004, XINPUT_GAMEPAD_A},              {0x0008, XINPUT_GAMEPAD_B},
    {0x0010, XINPUT_GAMEPAD_X},              {0x0020, XINPUT_GAMEPAD_Y},
    {0x0040, XINPUT_GAMEPAD_DPAD_UP},        {0x0080, XINPUT_GAMEPAD_DPAD_DOWN},
    {0x0100, XINPUT_GAMEPAD_DPAD_LEFT},      {0x0200, XINPUT_GAMEPAD_DPAD_RIGHT},
    {0x0400, XINPUT_GAMEPAD_LEFT_SHOULDER},  {0x0800, XINPUT_GAMEPAD_RIGHT_SHOULDER},
    {0x1000, XINPUT_GAMEPAD_LEFT_THUMB},     {0x2000, XINPUT_GAMEPAD_RIGHT_THUMB},
};
constexpr uint32_t kGiNav = 0x0004 | 0x0008 | 0x0010 | 0x0040 | 0x0080 | 0x0100 | 0x0200 | 0x0400 | 0x0800;

using GiCurrentReading = long(__stdcall*)(void* self, uint32_t kind, void* device, void** reading);
using GiGamepadStateFn = bool(__stdcall*)(void* self, GiGamepadState* out);
using GiRelease = unsigned long(__stdcall*)(void* self);
using GiCreate = long(__stdcall*)(void** out);
GiGamepadStateFn o_GiGamepadState = nullptr;
std::atomic<int> g_giState{0};  // 0 not tried, 1 ok, 2 unavailable
void* g_gi = nullptr;            // IGameInput* (our own reference when we created it)
uint64_t g_giNextTry = 0;

bool __stdcall HkGiGamepadState(void* self, GiGamepadState* out) {
  bool r = o_GiGamepadState(self, out);
  if (r && out && PadBlocking()) out->buttons &= ~kGiNav;
  return r;
}

void** VTable(void* obj) { return obj ? *reinterpret_cast<void***>(obj) : nullptr; }

// The title's own IGameInput, if the getter at 0x59258A0 is the one we mapped.
void* TitleGameInput() {
  uintptr_t b = game::Base();
  if (!b) return nullptr;
  uintptr_t fn = b + 0x59258A0;
  if (!mem::Match(fn, "56 48 83 EC 30 48 8B 05 ?? ?? ?? ?? 48 85 C0 74 06 48 83 C4 30 5E C3")) return nullptr;
  uintptr_t slot = mem::RelTarget(fn + 5, 3, 7);
  if (slot != b + 0x9AB15E8) return nullptr;
  return reinterpret_cast<void*>(mem::GetOr<uintptr_t>(slot, 0));
}

void* CreateGameInput() {
  HMODULE m = GetModuleHandleW(L"GameInput.dll");
  if (!m) return nullptr;
  auto create = reinterpret_cast<GiCreate>(GetProcAddress(m, "GameInputCreate"));
  if (!create) create = reinterpret_cast<GiCreate>(GetProcAddress(m, MAKEINTRESOURCEA(1)));
  void* gi = nullptr;
  __try {
    if (!create || create(&gi) < 0) gi = nullptr;
  } __except (EXCEPTION_EXECUTE_HANDLER) { gi = nullptr; }
  return gi;
}

// SEH-guarded GameInput calls (the host's implementation is not ours).
bool GiRead(void* gi, GiGamepadState& st) {
  bool ok = false;
  __try {
    void* reading = nullptr;
    auto cur = reinterpret_cast<GiCurrentReading>(VTable(gi)[kGiGetCurrentReading]);
    if (cur(gi, kGiKindGamepad, nullptr, &reading) >= 0 && reading) {
      void** vt = VTable(reading);
      if (!o_GiGamepadState) {
        uintptr_t fn = reinterpret_cast<uintptr_t>(vt[kGiGetGamepadState]);
        if (!hook::Create("GameInput.GetGamepadState", fn, (void*)&HkGiGamepadState, (void**)&o_GiGamepadState))
          o_GiGamepadState = reinterpret_cast<GiGamepadStateFn>(fn);
      }
      ok = o_GiGamepadState(reading, &st);
      reinterpret_cast<GiRelease>(vt[2])(reading);
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
  return ok;
}

uint16_t GameInputButtons(bool& connected) {
  if (g_giState == 2) return 0;
  if (!g_gi) {
    uint64_t now = GetTickCount64();
    if (now < g_giNextTry) return 0;
    g_giNextTry = now + 2000;
    g_gi = TitleGameInput();
    if (!g_gi) g_gi = CreateGameInput();
    if (!g_gi) return 0;
    Log("input: GameInput %p", g_gi);
  }
  GiGamepadState st{};
  if (!GiRead(g_gi, st)) return 0;
  connected = true;
  uint16_t out = 0;
  for (auto& m : kGiMap)
    if (st.buttons & m.gi) out |= m.x;
  return out;
}

// ---- Sony HID (read-only) ----------------------------------------------------------------------
std::atomic<uint16_t> g_hidButtons{0};
std::atomic<uint64_t> g_hidStamp{0};
std::atomic<bool> g_hidRun{false};
std::thread g_hidThread;

bool IsSony(USHORT vid, USHORT pid, bool& dualsense) {
  if (vid != 0x054C) return false;
  dualsense = pid == 0x0CE6 || pid == 0x0DF2;
  return dualsense || pid == 0x05C4 || pid == 0x09CC || pid == 0x0BA0;
}

// b0: d-pad hat (low nibble) + face buttons, b1: shoulders/triggers/options/sticks.
uint16_t SonyToX(uint8_t b0, uint8_t b1) {
  static const uint16_t hat[9] = {
      XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT,
      XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_DOWN,
      XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT,
      XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_LEFT, 0};
  uint16_t x = hat[(b0 & 0x0F) <= 8 ? (b0 & 0x0F) : 8];
  if (b0 & 0x10) x |= XINPUT_GAMEPAD_X;  // square
  if (b0 & 0x20) x |= XINPUT_GAMEPAD_A;  // cross
  if (b0 & 0x40) x |= XINPUT_GAMEPAD_B;  // circle
  if (b0 & 0x80) x |= XINPUT_GAMEPAD_Y;  // triangle
  if (b1 & 0x01) x |= XINPUT_GAMEPAD_LEFT_SHOULDER;
  if (b1 & 0x02) x |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
  if (b1 & 0x10) x |= XINPUT_GAMEPAD_BACK;   // share / create
  if (b1 & 0x20) x |= XINPUT_GAMEPAD_START;  // options
  if (b1 & 0x40) x |= XINPUT_GAMEPAD_LEFT_THUMB;
  if (b1 & 0x80) x |= XINPUT_GAMEPAD_RIGHT_THUMB;
  return x;
}

// Returns false if the report is not one we know.
bool ParseSony(const uint8_t* r, DWORD n, bool dualsense, USHORT capLen, uint16_t& out) {
  if (n < 10) return false;
  if (dualsense) {
    if (r[0] == 0x31 && n >= 12) { out = SonyToX(r[9], r[10]); return true; }      // Bluetooth, full report
    if (r[0] == 0x01 && capLen == 64) { out = SonyToX(r[8], r[9]); return true; }  // USB
    if (r[0] == 0x01) { out = SonyToX(r[5], r[6]); return true; }                  // Bluetooth, simple report
    return false;
  }
  if (r[0] == 0x01) { out = SonyToX(r[5], r[6]); return true; }             // DS4 USB / BT simple
  if (r[0] == 0x11 && n >= 10) { out = SonyToX(r[7], r[8]); return true; }  // DS4 Bluetooth
  return false;
}

struct SonyDev { HANDLE h = INVALID_HANDLE_VALUE; bool dualsense = false; USHORT capLen = 0; };

SonyDev OpenSony() {
  SonyDev d;
  GUID g;
  HidD_GetHidGuid(&g);
  HDEVINFO set = SetupDiGetClassDevsW(&g, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
  if (set == INVALID_HANDLE_VALUE) return d;
  SP_DEVICE_INTERFACE_DATA ifd{sizeof(ifd)};
  for (DWORD i = 0; d.h == INVALID_HANDLE_VALUE && SetupDiEnumDeviceInterfaces(set, nullptr, &g, i, &ifd); i++) {
    DWORD need = 0;
    SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
    if (!need) continue;
    std::vector<uint8_t> buf(need);
    auto* det = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
    det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
    if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, det, need, nullptr, nullptr)) continue;
    // Attribute queries work without read access; open for reading only after it matches.
    HANDLE q = CreateFileW(det->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (q == INVALID_HANDLE_VALUE) continue;
    HIDD_ATTRIBUTES a{sizeof(a)};
    bool ds = false;
    bool match = HidD_GetAttributes(q, &a) && IsSony(a.VendorID, a.ProductID, ds);
    USHORT capLen = 0;
    if (match) {
      PHIDP_PREPARSED_DATA pp = nullptr;
      HIDP_CAPS caps{};
      if (HidD_GetPreparsedData(q, &pp)) {
        if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS) capLen = caps.InputReportByteLength;
        HidD_FreePreparsedData(pp);
      }
      // Only the gamepad collection has a game-sized input report.
      match = capLen >= 10;
    }
    CloseHandle(q);
    if (!match) continue;
    HANDLE h = CreateFileW(det->DevicePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) continue;
    d.h = h;
    d.dualsense = ds;
    d.capLen = capLen;
    Log("input: %s found (pid %04X, report %u bytes)", ds ? "DualSense" : "DualShock 4", a.ProductID, capLen);
  }
  SetupDiDestroyDeviceInfoList(set);
  return d;
}

void HidLoop() {
  HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  SonyDev dev;
  uint64_t nextScan = 0;
  std::vector<uint8_t> buf;
  while (g_hidRun) {
    if (dev.h == INVALID_HANDLE_VALUE) {
      g_hidButtons = 0;
      uint64_t now = GetTickCount64();
      if (now < nextScan) { Sleep(100); continue; }
      nextScan = now + 3000;
      dev = OpenSony();
      if (dev.h == INVALID_HANDLE_VALUE) continue;
      buf.assign(std::max<USHORT>(dev.capLen, 64), 0);
    }
    OVERLAPPED ov{};
    ov.hEvent = ev;
    ResetEvent(ev);
    DWORD got = 0;
    BOOL ok = ReadFile(dev.h, buf.data(), (DWORD)buf.size(), &got, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
      if (WaitForSingleObject(ev, 200) != WAIT_OBJECT_0) {
        CancelIo(dev.h);
        GetOverlappedResult(dev.h, &ov, &got, TRUE);
        continue;
      }
      ok = GetOverlappedResult(dev.h, &ov, &got, FALSE);
    }
    if (!ok) {
      CloseHandle(dev.h);
      dev = {};
      continue;
    }
    uint16_t b = 0;
    if (ParseSony(buf.data(), got, dev.dualsense, dev.capLen, b)) {
      g_hidButtons = b;
      g_hidStamp = GetTickCount64();
    }
  }
  if (dev.h != INVALID_HANDLE_VALUE) { CancelIo(dev.h); CloseHandle(dev.h); }
  CloseHandle(ev);
  g_hidButtons = 0;
}

void StartHid() {
  if (g_hidRun.exchange(true)) return;
  g_hidThread = std::thread(HidLoop);
}
void StopHid() {
  if (!g_hidRun.exchange(false)) return;
  if (g_hidThread.joinable()) g_hidThread.join();
}

LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (Blocking()) {
    switch (msg) {
      case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        if (ui::IsNavKey((int)wp)) return 0;
        break;
      case WM_CHAR:
        if (ui::CapturingText()) return 0;
        break;
    }
  }
  return CallWindowProcW(g_origProc, h, msg, wp, lp);
}
}  // namespace

bool Install(HWND hwnd) {
  if (!hwnd || hwnd == g_hwnd) return g_hwnd != nullptr;
  if (g_hwnd && g_origProc) SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)g_origProc);
  g_hwnd = hwnd;
  g_origProc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)&WndProc);
  if (!o_GetAsyncKeyState) {
    HMODULE u = GetModuleHandleW(L"user32.dll");
    hook::Create("GetAsyncKeyState", (uintptr_t)GetProcAddress(u, "GetAsyncKeyState"), (void*)&HkGetAsyncKeyState, (void**)&o_GetAsyncKeyState);
    hook::Create("GetRawInputData", (uintptr_t)GetProcAddress(u, "GetRawInputData"), (void*)&HkGetRawInputData, (void**)&o_GetRawInputData);
    for (const wchar_t* dll : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
      HMODULE x = GetModuleHandleW(dll);
      if (!x) continue;
      auto fn = (uintptr_t)GetProcAddress(x, "XInputGetState");
      if (fn && hook::Create("XInputGetState", fn, (void*)&HkXInputGetState, (void**)&o_XInputGetState)) break;
    }
  }
  StartHid();
  Log("input: window %p subclassed", (void*)hwnd);
  return true;
}

void Uninstall() {
  if (g_hwnd && g_origProc) SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)g_origProc);
  g_hwnd = nullptr;
  g_origProc = nullptr;
  StopHid();
  // g_gi: the title's interface is not ours to release; one we created lives until unload of the process.
}

HWND Window() { return g_hwnd; }

bool Down(int vk) {
  if (vk <= 0 || vk > 0xFE) return false;
  SHORT s = o_GetAsyncKeyState ? o_GetAsyncKeyState(vk) : GetAsyncKeyState(vk);
  return (s & 0x8000) != 0;
}

bool GameFocused() {
  HWND fg = GetForegroundWindow();
  DWORD pid = 0;
  GetWindowThreadProcessId(fg, &pid);
  return pid == GetCurrentProcessId();
}

Pad PadState() {
  Pad p;
  // XInput
  XGS fn = o_XInputGetState;
  if (!fn) {
    if (!g_xinput) {
      HMODULE x = LoadLibraryW(L"xinput1_4.dll");
      if (x) g_xinput = (XGS)GetProcAddress(x, "XInputGetState");
    }
    fn = g_xinput;
  }
  if (fn) {
    XINPUT_STATE st{};
    for (DWORD i = 0; i < 4; i++) {
      if (fn(i, &st) == ERROR_SUCCESS) { p.connected = true; p.buttons |= st.Gamepad.wButtons; break; }
    }
  }
  // GameInput (what the game itself reads: covers PlayStation pads mapped by the host)
  bool gi = false;
  uint16_t gb = GameInputButtons(gi);
  if (gi) { p.connected = true; p.buttons |= gb; }
  // Sony HID fallback (thread started on first use)
  StartHid();
  if (g_hidStamp && GetTickCount64() - g_hidStamp < 1000) {
    p.connected = true;
    p.buttons |= g_hidButtons.load();
  }
  return p;
}
}  // namespace cpv::input
