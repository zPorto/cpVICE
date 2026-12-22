// cpVICE launcher: a small window that loads cpVICE.dll (next to this exe) into the running
// GTA VI host and unloads it again, whenever the user wants.
//
//   cpVICE.exe              detect a known host (vodka.exe, larp.exe, ...)
//   cpVICE.exe <name.exe>   use this process name instead
//
// Talks to the DLL through two named events in the user's session (pid = game process id):
//   Local\cpVICE.unload.<pid>  set by us: the DLL shuts down and frees itself
//   Local\cpVICE.menu.<pid>    set by the DLL once its menu can draw ("press F8")
//
// The window is drawn with plain GDI in the trainer's colours (no extra libraries): a header,
// a status card, Load / Unload, an auto-load switch and an EN | PT | ES language switch.
// Settings live in %LOCALAPPDATA%\cpVICE\injector.ini (autoload, lang). Until a language is
// picked here, it follows the trainer's own setting (set.lang in settings.ini).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "msimg32.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

// ---- text (EN / PT-BR / ES) ----------------------------------------------------------------
enum Str {
  S_SUB, S_GAME, S_TRAINER, S_LOAD, S_UNLOAD, S_LOG, S_FOLDER, S_AUTO,
  S_G_NONE, S_G_FOUND,
  S_T_OFF, S_T_LOADING, S_T_WAIT, S_T_WAIT_LONG, S_T_READY, S_T_UNLOADING, S_T_OLD,
  S_E_DLL, S_E_OPEN, S_E_LOAD, S_E_UNLOAD, S_E_OLD,
  S_HINT, S_COUNT
};
const wchar_t* kText[S_COUNT][3] = {
  {L"Trainer launcher", L"Inicializador do trainer", L"Lanzador del trainer"},
  {L"Game", L"Jogo", L"Juego"},
  {L"Trainer", L"Trainer", L"Trainer"},
  {L"Load", L"Carregar", L"Cargar"},
  {L"Unload", L"Descarregar", L"Descargar"},
  {L"Open log", L"Abrir log", L"Abrir registro"},
  {L"Settings folder", L"Pasta de configurações", L"Carpeta de ajustes"},
  {L"Load automatically when the game starts", L"Carregar automaticamente quando o jogo abrir", L"Cargar automáticamente al abrir el juego"},
  {L"Not running. Start the game.", L"Não está aberto. Inicie o jogo.", L"No está abierto. Inicia el juego."},
  {L"Running: %s", L"Aberto: %s", L"Abierto: %s"},
  {L"Not loaded", L"Não carregado", L"No cargado"},
  {L"Loading...", L"Carregando...", L"Cargando..."},
  {L"Loaded. Switch to the game window: the menu starts after a few game frames...", L"Carregado. Volte para a janela do jogo: o menu inicia após alguns quadros...", L"Cargado. Vuelve a la ventana del juego: el menú empieza tras unos fotogramas..."},
  {L"Loaded, but the menu has not started. Check the log, or Unload and Load again.", L"Carregado, mas o menu não iniciou. Veja o log, ou Descarregue e Carregue de novo.", L"Cargado, pero el menú no empezó. Mira el registro, o Descarga y Carga de nuevo."},
  {L"Ready: press F8 in game  (controller: RB/R1 + D-pad right)", L"Pronto: aperte F8 no jogo  (controle: RB/R1 + direcional direito)", L"Listo: pulsa F8 en el juego  (mando: RB/R1 + cruceta derecha)"},
  {L"Unloading...", L"Descarregando...", L"Descargando..."},
  {L"Loaded (older version: unload it from its menu, or restart the game)", L"Carregado (versão antiga: descarregue pelo menu ou reinicie o jogo)", L"Cargado (versión antigua: descárgalo desde su menú o reinicia el juego)"},
  {L"cpVICE.dll was not found next to cpVICE.exe. Keep both files in the same folder.", L"cpVICE.dll não foi encontrado ao lado do cpVICE.exe. Mantenha os dois arquivos na mesma pasta.", L"No se encontró cpVICE.dll junto a cpVICE.exe. Mantén ambos archivos en la misma carpeta."},
  {L"Could not open the game process (error %lu). Try running cpVICE.exe as administrator.", L"Não foi possível abrir o processo do jogo (erro %lu). Tente executar o cpVICE.exe como administrador.", L"No se pudo abrir el proceso del juego (error %lu). Prueba a ejecutar cpVICE.exe como administrador."},
  {L"Loading failed (error %lu). See the log for details.", L"Falha ao carregar (erro %lu). Veja o log.", L"Error al cargar (error %lu). Mira el registro."},
  {L"The trainer did not unload within 20 seconds. See the log.", L"O trainer não descarregou em 20 segundos. Veja o log.", L"El trainer no se descargó en 20 segundos. Mira el registro."},
  {L"This copy is an older version without remote unload. Use Settings > Unload in its menu, or restart the game.", L"Esta cópia é uma versão antiga sem descarregamento remoto. Use Configurações > Descarregar no menu ou reinicie o jogo.", L"Esta copia es una versión antigua sin descarga remota. Usa Ajustes > Descargar en su menú o reinicia el juego."},
  {L"Log and settings are in %LOCALAPPDATA%\\cpVICE", L"Log e configurações ficam em %LOCALAPPDATA%\\cpVICE", L"Registro y ajustes están en %LOCALAPPDATA%\\cpVICE"},
};
const wchar_t* kLangCode[3] = {L"EN", L"PT", L"ES"};
int g_lang = 0;
const wchar_t* T(Str s) { return kText[s][g_lang]; }

// ---- files -----------------------------------------------------------------------------------
std::wstring g_dataDir, g_dll, g_only, g_snapshot;  // --snapshot <file.bmp>: draw once, save, exit

std::wstring DataDir() {
  wchar_t* p = nullptr;
  std::wstring d;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p))) d = std::wstring(p) + L"\\cpVICE\\";
  CoTaskMemFree(p);
  return d;
}
std::wstring Ini() { return g_dataDir + L"injector.ini"; }
int TrainerLanguage() {
  // settings.ini holds "set.lang=<0 EN | 1 PT-BR | 2 ES>" under [values].
  FILE* f = nullptr;
  int lang = 0;
  if (_wfopen_s(&f, (g_dataDir + L"settings.ini").c_str(), L"r") || !f) return lang;
  char line[256];
  while (fgets(line, sizeof line, f))
    if (!strncmp(line, "set.lang=", 9)) { int v = atoi(line + 9); if (v >= 0 && v <= 2) lang = v; }
  fclose(f);
  return lang;
}
void LoadPrefs(bool& autoload) {
  const int l = GetPrivateProfileIntW(L"injector", L"lang", -1, Ini().c_str());
  g_lang = (l >= 0 && l <= 2) ? l : TrainerLanguage();
  autoload = GetPrivateProfileIntW(L"injector", L"autoload", 0, Ini().c_str()) != 0;
}
void SavePref(const wchar_t* key, int v) {
  CreateDirectoryW(g_dataDir.c_str(), nullptr);
  WritePrivateProfileStringW(L"injector", key, std::to_wstring(v).c_str(), Ini().c_str());
}

// ---- game process ----------------------------------------------------------------------------
const wchar_t* kHosts[] = {L"larp.exe", L"vodka.exe", L"victory.exe", L"leonida.exe", L"vesper.exe",
                           L"jaxe.exe", L"darner.exe", L"minixs.exe", L"viper.exe", L"foxhound.exe",
                           L"game_scarlett_master.exe"};

DWORD FindHost(std::wstring& name) {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return 0;
  PROCESSENTRY32W pe{sizeof pe};
  DWORD pid = 0;
  for (BOOL ok = Process32FirstW(snap, &pe); ok && !pid; ok = Process32NextW(snap, &pe)) {
    bool match = false;
    if (!g_only.empty()) match = !_wcsicmp(pe.szExeFile, g_only.c_str());
    else {
      for (auto h : kHosts) if (!_wcsicmp(pe.szExeFile, h)) match = true;
      if (!_wcsnicmp(pe.szExeFile, L"furrvi", 6)) match = true;
    }
    if (match) { pid = pe.th32ProcessID; name = pe.szExeFile; }
  }
  CloseHandle(snap);
  return pid;
}

bool DllLoaded(DWORD pid) {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
  if (snap == INVALID_HANDLE_VALUE) return false;
  MODULEENTRY32W me{sizeof me};
  bool found = false;
  for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me))
    if (!_wcsicmp(me.szModule, L"cpVICE.dll")) { found = true; break; }
  CloseHandle(snap);
  return found;
}

std::wstring EventName(const wchar_t* what, DWORD pid) {
  wchar_t n[64];
  swprintf_s(n, L"Local\\cpVICE.%s.%lu", what, pid);
  return n;
}
bool MenuReady(DWORD pid) {
  HANDLE e = OpenEventW(SYNCHRONIZE, FALSE, EventName(L"menu", pid).c_str());
  if (!e) return false;
  const bool set = WaitForSingleObject(e, 0) == WAIT_OBJECT_0;
  CloseHandle(e);
  return set;
}
bool CanUnload(DWORD pid) {
  HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, EventName(L"unload", pid).c_str());
  if (e) CloseHandle(e);
  return e != nullptr;
}
bool SignalUnload(DWORD pid) {
  HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, EventName(L"unload", pid).c_str());
  if (!e) return false;
  SetEvent(e);
  CloseHandle(e);
  return true;
}

// LoadLibraryW in the game process. Returns 0 on success, else a Windows error code.
DWORD Inject(DWORD pid, bool& openFailed) {
  openFailed = false;
  HANDLE p = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
                             PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
  if (!p) { openFailed = true; return GetLastError(); }
  const size_t bytes = (g_dll.size() + 1) * sizeof(wchar_t);
  void* mem = VirtualAllocEx(p, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  DWORD err = 0;
  if (!mem || !WriteProcessMemory(p, mem, g_dll.c_str(), bytes, nullptr)) err = GetLastError();
  HANDLE t = nullptr;
  if (!err) {
    auto load = (LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    t = CreateRemoteThread(p, nullptr, 0, load, mem, 0, nullptr);
    if (!t) err = GetLastError();
  }
  if (t) {
    DWORD code = 0;
    WaitForSingleObject(t, 15000);
    GetExitCodeThread(t, &code);
    CloseHandle(t);
    if (!code) err = ERROR_MOD_NOT_FOUND;  // LoadLibraryW returned null inside the game
  }
  if (mem) VirtualFreeEx(p, mem, 0, MEM_RELEASE);
  CloseHandle(p);
  return err;
}

// ---- look ------------------------------------------------------------------------------------
const COLORREF kBg = RGB(11, 11, 16), kCard = RGB(21, 21, 30), kCardEdge = RGB(38, 38, 52);
const COLORREF kInk = RGB(240, 241, 246), kDim = RGB(148, 152, 168), kFaint = RGB(96, 98, 112);
const COLORREF kPink = RGB(255, 61, 129), kPurple = RGB(139, 92, 255);
const COLORREF kGreen = RGB(52, 211, 120), kAmber = RGB(245, 170, 50), kRed = RGB(240, 80, 90), kGrey = RGB(110, 112, 128);

UINT g_dpi = 96;
int S(int v) { return MulDiv(v, (int)g_dpi, 96); }

HFONT g_fTitle, g_fTitleLight, g_fBody, g_fBold, g_fSmall;
HFONT MakeFont(int pt, int weight, const wchar_t* face = L"Segoe UI") {
  return CreateFontW(-MulDiv(pt, (int)g_dpi, 72), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
}
void MakeFonts() {
  for (HFONT f : {g_fTitle, g_fTitleLight, g_fBody, g_fBold, g_fSmall}) if (f) DeleteObject(f);
  g_fTitle = MakeFont(18, FW_BLACK);
  g_fTitleLight = MakeFont(18, FW_LIGHT);
  g_fBody = MakeFont(10, FW_NORMAL);
  g_fBold = MakeFont(10, FW_SEMIBOLD);
  g_fSmall = MakeFont(9, FW_NORMAL);
}

void Fill(HDC dc, RECT r, COLORREF c, int radius) {
  HBRUSH b = CreateSolidBrush(c);
  HPEN p = CreatePen(PS_SOLID, 1, c);
  HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
  RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
  SelectObject(dc, ob); SelectObject(dc, op);
  DeleteObject(b); DeleteObject(p);
}
void Outline(HDC dc, RECT r, COLORREF c, int radius) {
  HPEN p = CreatePen(PS_SOLID, std::max(1, S(1)), c);
  HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH)), op = SelectObject(dc, p);
  RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
  SelectObject(dc, ob); SelectObject(dc, op);
  DeleteObject(p);
}
// Horizontal pink -> purple gradient clipped to a rounded rectangle.
void Gradient(HDC dc, RECT r, int radius, float alpha = 1.f, COLORREF a = kPink, COLORREF b = kPurple) {
  auto mix = [alpha](COLORREF c, int ch) {
    const int v = ch == 0 ? GetRValue(c) : ch == 1 ? GetGValue(c) : GetBValue(c);
    const int bg = ch == 0 ? GetRValue(kBg) : ch == 1 ? GetGValue(kBg) : GetBValue(kBg);
    return (COLOR16)((bg + (v - bg) * alpha) * 256);
  };
  HRGN rgn = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, radius, radius);
  SelectClipRgn(dc, rgn);
  TRIVERTEX v[2] = {{r.left, r.top, mix(a, 0), mix(a, 1), mix(a, 2), 0xFF00},
                    {r.right, r.bottom, mix(b, 0), mix(b, 1), mix(b, 2), 0xFF00}};
  GRADIENT_RECT g{0, 1};
  GradientFill(dc, v, 2, &g, 1, GRADIENT_FILL_RECT_H);
  SelectClipRgn(dc, nullptr);
  DeleteObject(rgn);
}
void Text(HDC dc, const std::wstring& s, RECT r, HFONT f, COLORREF c, UINT fmt) {
  SelectObject(dc, f);
  SetTextColor(dc, c);
  SetBkMode(dc, TRANSPARENT);
  DrawTextW(dc, s.c_str(), (int)s.size(), &r, fmt | DT_NOPREFIX);
}
void Dot(HDC dc, int cx, int cy, int rad, COLORREF c) {
  HBRUSH b = CreateSolidBrush(c);
  HPEN p = CreatePen(PS_SOLID, 1, c);
  HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
  Ellipse(dc, cx - rad, cy - rad, cx + rad + 1, cy + rad + 1);
  SelectObject(dc, ob); SelectObject(dc, op);
  DeleteObject(b); DeleteObject(p);
}

// ---- state -----------------------------------------------------------------------------------
enum Id { ID_LOAD = 101, ID_UNLOAD, ID_AUTO, ID_LOG, ID_FOLDER, ID_LANG0, ID_LANG1, ID_LANG2, TIMER_POLL = 1 };
enum class Phase { Idle, Loading, Unloading };

HWND g_wnd, g_btn[8];  // index = id - ID_LOAD
HICON g_iconBig;
Phase g_phase = Phase::Idle;
DWORD g_pid = 0, g_lastPid = 0;
std::wstring g_gameName;
bool g_loaded = false, g_auto = false, g_autoDoneForPid = false;
ULONGLONG g_phaseSince = 0, g_loadedSince = 0, g_gameSince = 0;
std::wstring g_error;
std::wstring g_trainerText;
COLORREF g_trainerDot = kGrey;
HWND g_hot = nullptr;  // button under the mouse

std::wstring Fmt(const wchar_t* f, ...) {
  wchar_t b[512];
  va_list a;
  va_start(a, f);
  _vsnwprintf_s(b, _TRUNCATE, f, a);
  va_end(a);
  return b;
}

void DoLoad() {
  if (!g_pid || g_phase != Phase::Idle) return;
  if (GetFileAttributesW(g_dll.c_str()) == INVALID_FILE_ATTRIBUTES) { g_error = T(S_E_DLL); return; }
  bool openFailed = false;
  const DWORD err = Inject(g_pid, openFailed);
  if (err) { g_error = Fmt(T(openFailed ? S_E_OPEN : S_E_LOAD), err); return; }
  g_error.clear();
  g_phase = Phase::Loading;
  g_phaseSince = GetTickCount64();
}

void DoUnload() {
  if (!g_pid || g_phase != Phase::Idle) return;
  if (!SignalUnload(g_pid)) { g_error = T(S_E_OLD); return; }
  g_error.clear();
  g_phase = Phase::Unloading;
  g_phaseSince = GetTickCount64();
}

void Poll() {
  std::wstring name;
  g_pid = FindHost(name);
  g_gameName = name;
  const ULONGLONG now = GetTickCount64();
  if (g_pid != g_lastPid) {  // game started, closed or restarted
    g_lastPid = g_pid;
    g_autoDoneForPid = false;
    g_gameSince = now;
    g_phase = Phase::Idle;
    g_error.clear();
  }
  g_loaded = g_pid && DllLoaded(g_pid);
  if (g_loaded && !g_loadedSince) g_loadedSince = now;
  if (!g_loaded) g_loadedSince = 0;

  if (g_phase == Phase::Loading && (g_loaded || now - g_phaseSince > 15000)) g_phase = Phase::Idle;
  if (g_phase == Phase::Unloading) {
    if (!g_loaded) g_phase = Phase::Idle;
    else if (now - g_phaseSince > 20000) { g_phase = Phase::Idle; g_error = T(S_E_UNLOAD); }
  }
  // Auto load: once per game process, after the host had a few seconds to map the title.
  if (g_pid && !g_loaded && g_phase == Phase::Idle && !g_autoDoneForPid && g_auto && now - g_gameSince > 4000) {
    g_autoDoneForPid = true;
    DoLoad();
  }
  if (g_loaded) g_autoDoneForPid = true;  // never re-load something the user unloaded

  if (g_phase == Phase::Loading) { g_trainerText = T(S_T_LOADING); g_trainerDot = kAmber; }
  else if (g_phase == Phase::Unloading) { g_trainerText = T(S_T_UNLOADING); g_trainerDot = kAmber; }
  else if (!g_loaded) { g_trainerText = T(S_T_OFF); g_trainerDot = kGrey; }
  else if (MenuReady(g_pid)) { g_trainerText = T(S_T_READY); g_trainerDot = kGreen; }
  else if (!CanUnload(g_pid)) { g_trainerText = T(S_T_OLD); g_trainerDot = kAmber; }
  else if (now - g_loadedSince > 45000) { g_trainerText = T(S_T_WAIT_LONG); g_trainerDot = kRed; }
  else { g_trainerText = T(S_T_WAIT); g_trainerDot = kAmber; }

  EnableWindow(g_btn[ID_LOAD - ID_LOAD], g_pid && !g_loaded && g_phase == Phase::Idle);
  EnableWindow(g_btn[ID_UNLOAD - ID_LOAD], g_pid && g_loaded && g_phase == Phase::Idle);
  InvalidateRect(g_wnd, nullptr, FALSE);
  for (HWND b : g_btn) if (b) InvalidateRect(b, nullptr, FALSE);
}

void OpenPath(const std::wstring& p) { ShellExecuteW(g_wnd, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

// ---- layout (96-dpi units, scaled by S()) ----------------------------------------------------
constexpr int kW = 520, kH = 360;
struct Box { int id, x, y, w, h; };
const Box kBoxes[] = {
  {ID_LOAD, 24, 196, 228, 44}, {ID_UNLOAD, 268, 196, 228, 44},
  {ID_AUTO, 24, 254, 472, 30},
  {ID_LOG, 24, 296, 110, 26}, {ID_FOLDER, 140, 296, 150, 26},
  {ID_LANG0, 380, 26, 38, 26}, {ID_LANG1, 419, 26, 38, 26}, {ID_LANG2, 458, 26, 38, 26},
};

void PaintWindow(HDC dc, RECT rc) {
  HBRUSH bg = CreateSolidBrush(kBg);
  FillRect(dc, &rc, bg);
  DeleteObject(bg);
  // accent stripe along the top
  Gradient(dc, {0, 0, rc.right, S(3)}, 0);

  // header: icon, "cp" + "VICE", subtitle
  if (g_iconBig) DrawIconEx(dc, S(24), S(20), g_iconBig, S(40), S(40), 0, nullptr, DI_NORMAL);
  SelectObject(dc, g_fTitleLight);
  SIZE cp{};
  GetTextExtentPoint32W(dc, L"cp", 2, &cp);
  Text(dc, L"cp", {S(76), S(16), S(76) + cp.cx + S(2), S(50)}, g_fTitleLight, kPink, DT_LEFT | DT_SINGLELINE);
  Text(dc, L"VICE", {S(76) + cp.cx + S(1), S(16), S(260), S(50)}, g_fTitle, kInk, DT_LEFT | DT_SINGLELINE);
  Text(dc, T(S_SUB), {S(77), S(46), S(360), S(66)}, g_fSmall, kDim, DT_LEFT | DT_SINGLELINE);

  // status card
  RECT card{S(24), S(82), S(496), S(180)};
  Fill(dc, card, kCard, S(14));
  Outline(dc, card, kCardEdge, S(14));
  const COLORREF gameDot = g_pid ? kGreen : kGrey;
  const std::wstring game = g_pid ? Fmt(T(S_G_FOUND), g_gameName.c_str()) : std::wstring(T(S_G_NONE));
  Text(dc, T(S_GAME), {S(40), S(96), S(120), S(118)}, g_fBold, kDim, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
  Dot(dc, S(128), S(107), S(5), gameDot);
  Text(dc, game, {S(142), S(96), S(484), S(118)}, g_fBody, kInk, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
  Text(dc, T(S_TRAINER), {S(40), S(130), S(120), S(152)}, g_fBold, kDim, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
  Dot(dc, S(128), S(141), S(5), g_trainerDot);
  Text(dc, g_trainerText, {S(142), S(131), S(484), S(172)}, g_fBody, g_trainerDot == kGrey ? kInk : g_trainerDot,
       DT_LEFT | DT_WORDBREAK);

  // footer message: error in red, otherwise the data folder hint
  const bool err = !g_error.empty();
  Text(dc, err ? g_error : std::wstring(T(S_HINT)), {S(24), S(328), S(496), S(356)}, g_fSmall, err ? kRed : kFaint,
       DT_LEFT | DT_WORDBREAK);
}

void PaintButton(const DRAWITEMSTRUCT& d) {
  HDC dc = d.hDC;
  RECT r = d.rcItem;
  const int id = (int)d.CtlID;
  const bool disabled = d.itemState & ODS_DISABLED, pressed = d.itemState & ODS_SELECTED;
  const bool hot = d.hwndItem == g_hot && !disabled, focus = d.itemState & ODS_FOCUS;
  HBRUSH bg = CreateSolidBrush(id == ID_AUTO || id == ID_LOG || id == ID_FOLDER ? kBg : kBg);
  FillRect(dc, &r, bg);
  DeleteObject(bg);
  RECT in = r;
  if (pressed) OffsetRect(&in, 0, S(1));

  if (id == ID_LOAD || id == ID_UNLOAD) {
    const bool primary = id == ID_LOAD;
    const std::wstring label = T(primary ? S_LOAD : S_UNLOAD);
    if (disabled) {
      Fill(dc, in, RGB(26, 26, 34), S(12));
      Outline(dc, in, kCardEdge, S(12));
      Text(dc, label, in, g_fBold, kFaint, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else if (primary) {
      Gradient(dc, in, S(12), hot ? 1.f : 0.88f);
      Text(dc, label, in, g_fBold, RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
      Fill(dc, in, hot ? RGB(34, 30, 44) : kCard, S(12));
      Outline(dc, in, kPink, S(12));
      Text(dc, label, in, g_fBold, kInk, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    if (focus && !disabled) { RECT f = in; InflateRect(&f, -S(4), -S(4)); Outline(dc, f, RGB(255, 255, 255), S(9)); }
    return;
  }
  if (id == ID_AUTO) {  // switch + label
    const int sw = S(40), sh = S(22), sy = in.top + (in.bottom - in.top - sh) / 2;
    RECT track{in.left, sy, in.left + sw, sy + sh};
    if (g_auto) Gradient(dc, track, sh); else Fill(dc, track, RGB(44, 44, 58), sh);
    const int knob = sh - S(6), kx = g_auto ? track.right - S(3) - knob : track.left + S(3);
    Dot(dc, kx + knob / 2, sy + sh / 2, knob / 2, RGB(250, 250, 252));
    RECT t{in.left + sw + S(12), in.top, in.right, in.bottom};
    Text(dc, T(S_AUTO), t, g_fBody, hot ? kInk : RGB(214, 216, 226), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (focus) { RECT f = track; InflateRect(&f, S(2), S(2)); Outline(dc, f, kInk, sh + S(4)); }
    return;
  }
  if (id == ID_LOG || id == ID_FOLDER) {  // link-style buttons
    const std::wstring label = T(id == ID_LOG ? S_LOG : S_FOLDER);
    Fill(dc, in, hot ? RGB(30, 30, 40) : kBg, S(8));
    Outline(dc, in, hot ? kPurple : kCardEdge, S(8));
    Text(dc, label, in, g_fSmall, hot ? kInk : kDim, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    return;
  }
  // language switch: EN | PT | ES
  const int lang = id - ID_LANG0;
  const bool sel = lang == g_lang;
  if (sel) Gradient(dc, in, S(8));
  else { Fill(dc, in, hot ? RGB(34, 34, 46) : kCard, S(8)); Outline(dc, in, kCardEdge, S(8)); }
  Text(dc, kLangCode[lang], in, sel ? g_fBold : g_fSmall, sel ? RGB(255, 255, 255) : (hot ? kInk : kDim),
       DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

// Track which button the mouse is over (for the hover look).
LRESULT CALLBACK ButtonProc(HWND b, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
  if (m == WM_MOUSEMOVE && g_hot != b) {
    HWND old = g_hot;
    g_hot = b;
    if (old) InvalidateRect(old, nullptr, FALSE);
    InvalidateRect(b, nullptr, FALSE);
    TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, b, 0};
    TrackMouseEvent(&t);
  } else if (m == WM_MOUSELEAVE && g_hot == b) {
    g_hot = nullptr;
    InvalidateRect(b, nullptr, FALSE);
  } else if (m == WM_SETCURSOR) {
    SetCursor(LoadCursorW(nullptr, IsWindowEnabled(b) ? IDC_HAND : IDC_ARROW));
    return TRUE;
  } else if (m == WM_ERASEBKGND) {
    return 1;
  }
  return DefSubclassProc(b, m, wp, lp);
}

void Build(HWND w) {
  g_wnd = w;
  g_dpi = GetDpiForWindow(w);
  MakeFonts();
  for (const Box& b : kBoxes) {
    HWND h = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                             S(b.x), S(b.y), S(b.w), S(b.h), w, (HMENU)(INT_PTR)b.id, GetModuleHandleW(nullptr), nullptr);
    SetWindowSubclass(h, ButtonProc, 1, 0);
    g_btn[b.id - ID_LOAD] = h;
  }
  Poll();
  SetTimer(w, TIMER_POLL, 500, nullptr);
}

void Relayout(HWND w) {
  g_dpi = GetDpiForWindow(w);
  MakeFonts();
  for (const Box& b : kBoxes) SetWindowPos(g_btn[b.id - ID_LOAD], nullptr, S(b.x), S(b.y), S(b.w), S(b.h), SWP_NOZORDER);
  InvalidateRect(w, nullptr, TRUE);
}

LRESULT CALLBACK WndProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case WM_CREATE: Build(w); return 0;
    case WM_TIMER: if (wp == TIMER_POLL) Poll(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(w, &ps);
      RECT rc;
      GetClientRect(w, &rc);
      HDC mem = CreateCompatibleDC(dc);  // double buffered: no flicker on the 2 Hz refresh
      HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
      HGDIOBJ old = SelectObject(mem, bmp);
      PaintWindow(mem, rc);
      BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
      SelectObject(mem, old);
      DeleteObject(bmp);
      DeleteDC(mem);
      EndPaint(w, &ps);
      return 0;
    }
    case WM_DRAWITEM: PaintButton(*(const DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_COMMAND:
      switch (LOWORD(wp)) {
        case ID_LOAD: DoLoad(); break;
        case ID_UNLOAD: DoUnload(); break;
        case ID_AUTO: g_auto = !g_auto; SavePref(L"autoload", g_auto ? 1 : 0); break;
        case ID_LOG: OpenPath(g_dataDir + L"log.txt"); break;
        case ID_FOLDER: CreateDirectoryW(g_dataDir.c_str(), nullptr); OpenPath(g_dataDir); break;
        case ID_LANG0: case ID_LANG1: case ID_LANG2:
          g_lang = LOWORD(wp) - ID_LANG0;
          SavePref(L"lang", g_lang);
          break;
      }
      Poll();
      return 0;
    case WM_DPICHANGED: {
      const RECT* r = (const RECT*)lp;
      SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      Relayout(w);
      return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(w, m, wp, lp);
}
}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  int argc = 0;
  if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
    for (int i = 1; i < argc; i++) {
      if (!wcscmp(argv[i], L"--snapshot") && i + 1 < argc) g_snapshot = argv[++i];
      else g_only = argv[i];
    }
    LocalFree(argv);
  }
  // Only one launcher at a time: bring the existing one forward instead.
  HANDLE single = g_snapshot.empty() ? CreateMutexW(nullptr, TRUE, L"Local\\cpVICE.launcher") : nullptr;
  if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
    if (HWND other = FindWindowW(L"cpVICE_launcher", nullptr)) { ShowWindow(other, SW_RESTORE); SetForegroundWindow(other); }
    return 0;
  }

  wchar_t self[MAX_PATH];
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  g_dll = self;
  g_dll = g_dll.substr(0, g_dll.find_last_of(L'\\') + 1) + L"cpVICE.dll";
  g_dataDir = DataDir();
  LoadPrefs(g_auto);

  const UINT dpi = GetDpiForSystem();
  g_iconBig = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, MulDiv(48, dpi, 96), MulDiv(48, dpi, 96), 0);
  WNDCLASSEXW wc{sizeof wc};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
  wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
  wc.lpszClassName = L"cpVICE_launcher";
  RegisterClassExW(&wc);

  RECT r{0, 0, MulDiv(kW, dpi, 96), MulDiv(kH, dpi, 96)};
  const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
  AdjustWindowRectExForDpi(&r, style, FALSE, 0, dpi);
  HWND w = CreateWindowExW(0, wc.lpszClassName, L"cpVICE", style, CW_USEDEFAULT, CW_USEDEFAULT,
                           r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
  // Dark title bar on Windows 10 20H1+ / 11 (attribute 20 = DWMWA_USE_IMMERSIVE_DARK_MODE).
  if (HMODULE dwm = LoadLibraryW(L"dwmapi.dll")) {
    using SetAttr = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    if (auto set = (SetAttr)GetProcAddress(dwm, "DwmSetWindowAttribute")) { BOOL on = TRUE; set(w, 20, &on, sizeof on); }
  }
  if (!g_snapshot.empty()) {  // developer aid: render the window into a .bmp and quit
    ShowWindow(w, SW_SHOWNOACTIVATE);
    UpdateWindow(w);
    RECT rc;
    GetWindowRect(w, &rc);
    const int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
    HDC sdc = GetDC(nullptr), mdc = CreateCompatibleDC(sdc);
    HBITMAP bmp = CreateCompatibleBitmap(sdc, cw, ch);
    SelectObject(mdc, bmp);
    PrintWindow(w, mdc, 2 /* PW_RENDERFULLCONTENT */);
    BITMAPINFOHEADER bi{sizeof bi, cw, -ch, 1, 32, BI_RGB};
    std::string px((size_t)cw * ch * 4, '\0');
    GetDIBits(mdc, bmp, 0, ch, px.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS);
    BITMAPFILEHEADER fh{0x4D42, (DWORD)(sizeof fh + sizeof bi + px.size()), 0, 0, sizeof fh + sizeof bi};
    FILE* f = nullptr;
    if (!_wfopen_s(&f, g_snapshot.c_str(), L"wb") && f) {
      fwrite(&fh, sizeof fh, 1, f); fwrite(&bi, sizeof bi, 1, f); fwrite(px.data(), 1, px.size(), f); fclose(f);
    }
    DeleteObject(bmp); DeleteDC(mdc); ReleaseDC(nullptr, sdc);
    return 0;
  }
  ShowWindow(w, show);
  UpdateWindow(w);

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0)) {
    if (IsDialogMessageW(w, &msg)) continue;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  if (single) CloseHandle(single);
  CoUninitialize();
  return 0;
}
