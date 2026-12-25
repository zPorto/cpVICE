// cpVICE launcher: a small window that loads cpVICE.dll (next to this exe) into the running
// GTA VI host and unloads it again, whenever the user wants.
//
//   cpVICE.exe              detect a known host (vodka.exe, larp.exe, ...)
//   cpVICE.exe <name.exe>   use this process name instead
//
// Talks to the DLL through two named events in the user's session (pid = game process id):
//   Local\cpVICE.unload.<pid>  set by us: the DLL shuts down and frees itself
//   Local\cpVICE.menu.<pid>    set by the DLL once its menu can draw ("Ready: press <key>")
//
// The window is drawn with plain GDI in the trainer's colours (no extra libraries): a header,
// a status card, Load / Unload, auto-load and close-after-loading switches and an EN | PT | ES
// language switch. Settings live in %LOCALAPPDATA%\cpVICE\injector.ini (autoload, closeafter, lang).
// Until a language is picked here, it follows the trainer's own setting (set.lang in settings.ini).
//
// Update: on start, a background thread asks GitHub for the repository's latest release
// (api.github.com/repos/<CPV_REPO>/releases/latest, WinHTTP, 6 s timeouts, no login). When its tag is
// newer than CPV_VERSION, a window shows that release's changelog (the release text on GitHub) with
// "Update now and restart", and an "Update" pill stays in the header to open it again. Updating downloads the release zip (only from github.com/<CPV_REPO>/releases/download/,
// SHA-256 checked against the digest GitHub lists), unpacks it with Windows' own tar.exe into
// %TEMP%\cpVICE-update, unloads the trainer if it is loaded, renames the current files to *.old
// (allowed even while in use), moves the new ones in, restarts the launcher and loads the trainer
// again. Any failure rolls back and opens the release page instead. *.old files are removed on the
// next start. Check failures (offline, rate limit) are silent.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <winhttp.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <bcrypt.h>

#include "../src/core/version.hpp"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "msimg32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

// ---- text (EN / PT-BR / ES) ----------------------------------------------------------------
enum Str {
  S_SUB, S_GAME, S_TRAINER, S_LOAD, S_UNLOAD, S_LOG, S_FOLDER, S_AUTO,
  S_G_NONE, S_G_FOUND,
  S_T_OFF, S_T_LOADING, S_T_WAIT, S_T_WAIT_LONG, S_T_READY, S_T_UNLOADING, S_T_OLD,
  S_E_DLL, S_E_OPEN, S_E_LOAD, S_E_UNLOAD, S_E_OLD,
  S_HINT, S_UPD_BTN, S_UPD_TITLE, S_UPD_ASK, S_CLOSE,
  S_UPD_NOW, S_UPD_PAGE, S_UPD_LATER, S_N_TITLE, S_N_EMPTY, S_U_DL, S_U_INSTALL, S_U_UNLOAD, S_U_FAIL, S_U_DONE, S_U_LOCKED, S_COUNT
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
  {L"Ready: press %s in game  (controller: RB/R1 + D-pad right)", L"Pronto: aperte %s no jogo  (controle: RB/R1 + direcional direito)", L"Listo: pulsa %s en el juego  (mando: RB/R1 + cruceta derecha)"},
  {L"Unloading...", L"Descarregando...", L"Descargando..."},
  {L"Loaded (older version: unload it from its menu, or restart the game)", L"Carregado (versão antiga: descarregue pelo menu ou reinicie o jogo)", L"Cargado (versión antigua: descárgalo desde su menú o reinicia el juego)"},
  {L"cpVICE.dll was not found next to cpVICE.exe. Keep both files in the same folder.", L"cpVICE.dll não foi encontrado ao lado do cpVICE.exe. Mantenha os dois arquivos na mesma pasta.", L"No se encontró cpVICE.dll junto a cpVICE.exe. Mantén ambos archivos en la misma carpeta."},
  {L"Could not open the game process (error %lu). Try running cpVICE.exe as administrator.", L"Não foi possível abrir o processo do jogo (erro %lu). Tente executar o cpVICE.exe como administrador.", L"No se pudo abrir el proceso del juego (error %lu). Prueba a ejecutar cpVICE.exe como administrador."},
  {L"Loading failed (error %lu). See the log for details.", L"Falha ao carregar (erro %lu). Veja o log.", L"Error al cargar (error %lu). Mira el registro."},
  {L"The trainer did not unload within 20 seconds. See the log.", L"O trainer não descarregou em 20 segundos. Veja o log.", L"El trainer no se descargó en 20 segundos. Mira el registro."},
  {L"This copy is an older version without remote unload. Use Settings > Unload in its menu, or restart the game.", L"Esta cópia é uma versão antiga sem descarregamento remoto. Use Configurações > Descarregar no menu ou reinicie o jogo.", L"Esta copia es una versión antigua sin descarga remota. Usa Ajustes > Descargar en su menú o reinicia el juego."},
  {L"Log and settings are in %LOCALAPPDATA%\\cpVICE", L"Log e configurações ficam em %LOCALAPPDATA%\\cpVICE", L"Registro y ajustes están en %LOCALAPPDATA%\\cpVICE"},
  {L"Update v%s", L"Atualizar v%s", L"Actualizar v%s"},
  {L"cpVICE update", L"Atualização do cpVICE", L"Actualización de cpVICE"},
  {L"A new version is available. You have v%s.",
   L"Há uma nova versão disponível. Você tem a v%s.",
   L"Hay una nueva versión disponible. Tienes la v%s."},
  {L"Close this window after loading", L"Fechar esta janela depois de carregar", L"Cerrar esta ventana después de cargar"},
  {L"Update now and restart", L"Atualizar agora e reiniciar", L"Actualizar ahora y reiniciar"},
  {L"Open on GitHub", L"Abrir no GitHub", L"Abrir en GitHub"},
  {L"Later", L"Depois", L"Más tarde"},
  {L"What's new in v%s", L"Novidades da v%s", L"Novedades de la v%s"},
  {L"This version has no notes. Open it on GitHub for details.", L"Esta versão não tem notas. Abra no GitHub para ver detalhes.", L"Esta versión no tiene notas. Ábrela en GitHub para ver los detalles."},
  {L"Downloading update... %d%%", L"Baixando atualização... %d%%", L"Descargando actualización... %d%%"},
  {L"Installing update...", L"Instalando atualização...", L"Instalando actualización..."},
  {L"Unloading the trainer to update it...", L"Descarregando o trainer para atualizar...", L"Descargando el trainer para actualizarlo..."},
  {L"Update failed (%s). The download page was opened instead.", L"A atualização falhou (%s). A página de download foi aberta.", L"La actualización falló (%s). Se abrió la página de descarga."},
  {L"Updated to v%s.", L"Atualizado para a v%s.", L"Actualizado a la v%s."},
  {L"Updated to v%s. The game still has the old trainer: Unload and Load to use the new one.", L"Atualizado para a v%s. O jogo ainda está com o trainer antigo: Descarregue e Carregue para usar o novo.", L"Actualizado a la v%s. El juego aún tiene el trainer antiguo: Descarga y Carga para usar el nuevo."},
};
const wchar_t* kLangCode[3] = {L"EN", L"PT", L"ES"};
int g_lang = 0;
const wchar_t* T(Str s) { return kText[s][g_lang]; }

// ---- files -----------------------------------------------------------------------------------
std::wstring g_dataDir, g_appDir, g_self, g_dll, g_only;
std::wstring g_snapshot, g_newsFile;   // developer aid: --snapshot <file.bmp> [--news <notes.md | release.json>]: draw once, save, exit
HANDLE g_single = nullptr;   // single-instance mutex (released before an update restarts us)

std::wstring DataDir() {
  wchar_t* p = nullptr;
  std::wstring d;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p))) d = std::wstring(p) + L"\\cpVICE\\";
  CoTaskMemFree(p);
  return d;
}
std::wstring Ini() { return g_dataDir + L"injector.ini"; }

// The key that opens the trainer menu: the user's own (settings.ini, written by the DLL) or Insert.
std::wstring MenuKeyName() {
  const UINT vk = GetPrivateProfileIntW(L"cpvice", L"menu_key", VK_INSERT, (g_dataDir + L"settings.ini").c_str());
  switch (vk) {   // GetKeyNameText would name the numpad twin of these
    case VK_INSERT: return L"Insert"; case VK_DELETE: return L"Delete"; case VK_HOME: return L"Home";
    case VK_END: return L"End"; case VK_PRIOR: return L"PgUp"; case VK_NEXT: return L"PgDn";
    case VK_UP: return L"Up"; case VK_DOWN: return L"Down"; case VK_LEFT: return L"Left"; case VK_RIGHT: return L"Right";
    case VK_DIVIDE: return L"Num /"; case VK_XBUTTON1: return L"Mouse 4"; case VK_XBUTTON2: return L"Mouse 5"; case VK_MBUTTON: return L"Mouse 3";
  }
  if (vk >= VK_F1 && vk <= VK_F24) return L"F" + std::to_wstring(vk - VK_F1 + 1);
  if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return L"Num " + std::to_wstring(vk - VK_NUMPAD0);
  wchar_t n[64] = {};
  const UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
  return sc && GetKeyNameTextW((LONG)(sc << 16), n, 64) > 0 ? std::wstring(n) : L"Insert";
}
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
void LoadPrefs(bool& autoload, bool& closeAfter) {
  const int l = GetPrivateProfileIntW(L"injector", L"lang", -1, Ini().c_str());
  g_lang = (l >= 0 && l <= 2) ? l : TrainerLanguage();
  autoload = GetPrivateProfileIntW(L"injector", L"autoload", 0, Ini().c_str()) != 0;
  closeAfter = GetPrivateProfileIntW(L"injector", L"closeafter", 0, Ini().c_str()) != 0;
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

// ---- update ----------------------------------------------------------------------------------
constexpr UINT WM_UPDATE = WM_APP + 1;     // posted by the checker when a newer release exists
constexpr UINT WM_UPD_STEP = WM_APP + 2;   // download progress (repaint)
constexpr UINT WM_UPD_DONE = WM_APP + 3;   // download finished: wParam 1 = files ready, 0 = failed
// Written by the worker threads before they post.
std::wstring g_newVer, g_newUrl, g_newNotes, g_zipUrl, g_zipDigest, g_updErr;
std::atomic<int> g_updPct{0};
enum class Upd { None, Downloading, WaitUnload, Failed } g_upd = Upd::None;
ULONGLONG g_updSince = 0;
std::wstring g_note;            // green footer line ("Updated to v1.2.3")

std::wstring UpdDir() {
  wchar_t t[MAX_PATH];
  const DWORD n = GetTempPathW(MAX_PATH, t);
  return std::wstring(t, n) + L"cpVICE-update\\";
}

// "1.2.3" or "v1.2.3" -> {1,2,3}; anything after the numbers ("-beta") is ignored.
void ParseVer(const std::wstring& s, int out[3]) {
  out[0] = out[1] = out[2] = 0;
  size_t i = (!s.empty() && (s[0] == L'v' || s[0] == L'V')) ? 1 : 0;
  for (int k = 0; k < 3 && i < s.size() && iswdigit(s[i]); ++k) {
    out[k] = _wtoi(s.c_str() + i);
    while (i < s.size() && iswdigit(s[i])) ++i;
    if (i < s.size() && s[i] == L'.') ++i;
    else break;
  }
}
bool Newer(const std::wstring& remote, const std::wstring& local) {
  int a[3], b[3];
  ParseVer(remote, a);
  ParseVer(local, b);
  for (int k = 0; k < 3; ++k) if (a[k] != b[k]) return a[k] > b[k];
  return false;
}

// GET https://<host><path> (redirects followed); false on any failure or a body over `limit` bytes.
bool HttpsGet(const wchar_t* host, const std::wstring& path, std::string& body, size_t limit,
              const wchar_t* headers, std::atomic<int>* pct = nullptr) {
  body.clear();
  HINTERNET ses = WinHttpOpen(L"cpVICE-launcher/" TEXT(CPV_VERSION), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!ses) return false;
  WinHttpSetTimeouts(ses, 6000, 6000, 6000, pct ? 30000 : 6000);
  HINTERNET con = WinHttpConnect(ses, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
  HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
  DWORD status = 0, len = sizeof status;
  bool ok = false;
  if (req && WinHttpSendRequest(req, headers, headers ? (DWORD)-1L : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
      WinHttpReceiveResponse(req, nullptr) &&
      WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                          &status, &len, WINHTTP_NO_HEADER_INDEX) &&
      status == 200) {
    DWORD total = 0, tl = sizeof total;
    WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &total, &tl, WINHTTP_NO_HEADER_INDEX);
    ok = true;
    for (DWORD avail = 0; WinHttpQueryDataAvailable(req, &avail) && avail;) {
      if (body.size() + avail > limit) { ok = false; break; }
      const size_t at = body.size();
      body.resize(at + avail);
      DWORD got = 0;
      if (!WinHttpReadData(req, body.data() + at, avail, &got) || !got) { body.resize(at); ok = false; break; }
      body.resize(at + got);
      if (pct && total) pct->store((int)std::min<uint64_t>(99, body.size() * 100ull / total));
    }
    if (ok && total && body.size() != total) ok = false;
  }
  if (req) WinHttpCloseHandle(req);
  if (con) WinHttpCloseHandle(con);
  WinHttpCloseHandle(ses);
  return ok;
}

std::wstring FromUtf8(const std::string& u) {
  const int n = MultiByteToWideChar(CP_UTF8, 0, u.data(), (int)u.size(), nullptr, 0);
  std::wstring w(n > 0 ? n : 0, L'\0');
  if (n > 0) MultiByteToWideChar(CP_UTF8, 0, u.data(), (int)u.size(), w.data(), n);
  return w;
}

// Value of the first "key":"value" string pair at or after `from`, unescaped (enough for tag_name,
// html_url, body, assets). Empty when it is missing, not a string or longer than `limit`.
std::wstring JsonString(const std::string& j, const char* key, size_t from = 0, size_t* at = nullptr, size_t limit = 400) {
  const std::string k = std::string("\"") + key + "\"";
  size_t p = j.find(k, from);
  if (p == std::string::npos) return L"";
  if (at) *at = p;
  p = j.find_first_not_of(" \t\r\n", p + k.size());
  if (p == std::string::npos || j[p] != ':') return L"";
  p = j.find_first_not_of(" \t\r\n", p + 1);
  if (p == std::string::npos || j[p] != '"') return L"";   // null, number...
  std::wstring out;
  std::string raw;   // UTF-8 bytes between escapes
  auto flush = [&] { out += FromUtf8(raw); raw.clear(); };
  for (size_t i = p + 1; i < j.size() && i - p <= limit; ++i) {
    if (j[i] == '"') { flush(); return out; }
    if (j[i] != '\\') { raw += j[i]; continue; }
    if (++i >= j.size()) break;
    switch (j[i]) {
      case 'n': raw += '\n'; break;
      case 't': raw += ' '; break;
      case 'r': case 'b': case 'f': break;
      case 'u': {
        if (i + 4 >= j.size()) return L"";
        flush();
        out += (wchar_t)strtoul(j.substr(i + 1, 4).c_str(), nullptr, 16);   // surrogate pairs arrive as two escapes
        i += 4;
        break;
      }
      default: raw += j[i];   // \" \\ \/
    }
  }
  return L"";
}

// The release zip of the latest release and its "sha256:" digest, when GitHub lists one.
void FindZip(const std::string& body) {
  const std::wstring prefix = L"https://github.com/" TEXT(CPV_REPO) L"/releases/download/";
  const size_t assets = body.find("\"assets\"");
  if (assets == std::string::npos) return;
  size_t at = 0;
  for (size_t prev = assets;; prev = at + 1) {
    const std::wstring url = JsonString(body, "browser_download_url", prev, &at);
    if (url.empty()) return;
    if (url.compare(0, prefix.size(), prefix) || url.size() < 4 || _wcsicmp(url.c_str() + url.size() - 4, L".zip")) continue;
    g_zipUrl = url;
    size_t d = 0;   // the digest sits inside the same asset object, before its download url
    const std::wstring dig = JsonString(body, "digest", prev, &d);
    if (!dig.empty() && d < at && !dig.compare(0, 7, L"sha256:")) g_zipDigest = dig.substr(7);
    return;
  }
}

void CheckForUpdate(HWND w) {
  std::thread([w] {
    std::string body;
    if (!HttpsGet(L"api.github.com", L"/repos/" TEXT(CPV_REPO) L"/releases/latest", body, 1u << 20,
                  L"Accept: application/vnd.github+json\r\n"))
      return;
    const std::wstring tag = JsonString(body, "tag_name");
    if (tag.empty() || !Newer(tag, TEXT(CPV_VERSION))) return;
    std::wstring url = JsonString(body, "html_url");
    const std::wstring expect = L"https://github.com/" TEXT(CPV_REPO) L"/releases/";
    if (url.compare(0, expect.size(), expect) != 0) url = expect + L"tag/" + tag;  // only ever open our own page
    g_newVer = (tag[0] == L'v' || tag[0] == L'V') ? tag.substr(1) : tag;
    g_newUrl = url;
    g_newNotes = JsonString(body, "body", 0, nullptr, 60000);
    FindZip(body);
    PostMessageW(w, WM_UPDATE, 0, 0);
  }).detach();
}

std::wstring Sha256Hex(const std::string& data) {
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE h = nullptr;
  unsigned char out[32] = {};
  const bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
                  BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0 &&
                  BCryptHashData(h, (PUCHAR)data.data(), (ULONG)data.size(), 0) == 0 &&
                  BCryptFinishHash(h, out, sizeof out, 0) == 0;
  if (h) BCryptDestroyHash(h);
  if (alg) BCryptCloseAlgorithmProvider(alg, 0);
  if (!ok) return L"";
  wchar_t hex[65] = {};
  for (int i = 0; i < 32; ++i) swprintf_s(hex + i * 2, 3, L"%02x", out[i]);
  return hex;
}

bool WriteAll(const std::wstring& path, const std::string& data) {
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"wb") || !f) return false;
  const bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
  return fclose(f) == 0 && ok;
}
bool LooksLikePe(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA a{};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) || a.nFileSizeHigh || a.nFileSizeLow < 65536) return false;
  FILE* f = nullptr;
  char mz[2] = {};
  if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return false;
  const bool ok = fread(mz, 1, 2, f) == 2 && mz[0] == 'M' && mz[1] == 'Z';
  fclose(f);
  return ok;
}

// Worker: download, check and unpack the release into UpdDir(). Posts WM_UPD_DONE.
void DownloadUpdate(HWND w) {
  g_upd = Upd::Downloading;
  g_updPct = 0;
  g_updSince = GetTickCount64();
  const std::wstring zipUrl = g_zipUrl, digest = g_zipDigest;
  std::thread([w, zipUrl, digest] {
    auto fail = [w](const wchar_t* why) { g_updErr = why; PostMessageW(w, WM_UPD_DONE, 0, 0); };
    if (zipUrl.empty()) return fail(L"no download in the release");
    URL_COMPONENTS uc{sizeof uc};
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(zipUrl.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) return fail(L"bad link");
    std::string zip;
    if (!HttpsGet(host, path, zip, 64u << 20, nullptr, &g_updPct)) return fail(L"download");
    if (!digest.empty() && _wcsicmp(Sha256Hex(zip).c_str(), digest.c_str())) return fail(L"checksum");
    g_updPct = 100;
    PostMessageW(w, WM_UPD_STEP, 0, 0);
    const std::wstring dir = UpdDir();
    CreateDirectoryW(dir.c_str(), nullptr);
    for (const wchar_t* n : {L"update.zip", L"cpVICE.dll", L"cpVICE.exe", L"README.txt"}) DeleteFileW((dir + n).c_str());
    if (!WriteAll(dir + L"update.zip", zip)) return fail(L"temp folder");
    // Windows 10 1803+ ships bsdtar, which reads zip files and refuses absolute or ".." paths.
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    const std::wstring tar = std::wstring(sys) + L"\\tar.exe";
    std::wstring cmd = L"\"" + tar + L"\" -xf \"" + dir + L"update.zip\" -C \"" + dir.substr(0, dir.size() - 1) + L"\"";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(tar.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
      return fail(L"unpack");
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    DeleteFileW((dir + L"update.zip").c_str());
    if (code || !LooksLikePe(dir + L"cpVICE.dll") || !LooksLikePe(dir + L"cpVICE.exe")) return fail(L"unpack");
    PostMessageW(w, WM_UPD_DONE, 1, 0);
  }).detach();
}

// Leftovers of an earlier update (cpVICE.exe.old, cpVICE.dll.old.<n>); a file still in use stays.
void CleanupOld() {
  WIN32_FIND_DATAW fd;
  HANDLE f = FindFirstFileW((g_appDir + L"cpVICE.*.old*").c_str(), &fd);
  if (f == INVALID_HANDLE_VALUE) return;
  do DeleteFileW((g_appDir + fd.cFileName).c_str());
  while (FindNextFileW(f, &fd));
  FindClose(f);
}

// Moves UpdDir()\name over g_appDir\name and keeps the current file as name.old (renaming works even
// while the file is in use). On failure everything is put back.
bool SwapIn(const wchar_t* name, std::wstring& oldOut) {
  const std::wstring cur = g_appDir + name, neu = UpdDir() + name;
  oldOut.clear();
  if (GetFileAttributesW(cur.c_str()) != INVALID_FILE_ATTRIBUTES) {
    std::wstring old = cur + L".old";
    DeleteFileW(old.c_str());
    if (GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES) old += L"." + std::to_wstring(GetTickCount64());
    if (!MoveFileExW(cur.c_str(), old.c_str(), 0)) return false;
    oldOut = old;
  }
  if (MoveFileExW(neu.c_str(), cur.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) return true;
  if (!oldOut.empty()) MoveFileExW(oldOut.c_str(), cur.c_str(), 0);
  oldOut.clear();
  return false;
}

// ---- look ------------------------------------------------------------------------------------
const COLORREF kBg = RGB(11, 11, 16), kCard = RGB(21, 21, 30), kCardEdge = RGB(38, 38, 52);
const COLORREF kInk = RGB(240, 241, 246), kDim = RGB(148, 152, 168), kFaint = RGB(96, 98, 112);
const COLORREF kPink = RGB(255, 61, 129), kPurple = RGB(139, 92, 255);
const COLORREF kGreen = RGB(52, 211, 120), kAmber = RGB(245, 170, 50), kRed = RGB(240, 80, 90), kGrey = RGB(110, 112, 128);

UINT g_dpi = 96;
int S(int v) { return MulDiv(v, (int)g_dpi, 96); }

HFONT g_fTitle, g_fTitleLight, g_fBody, g_fBold, g_fSmall, g_fHead;
HFONT MakeFont(int pt, int weight, const wchar_t* face = L"Segoe UI", DWORD quality = CLEARTYPE_QUALITY) {
  return CreateFontW(-MulDiv(pt, (int)g_dpi, 72), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, quality, 0, face);
}
void MakeFonts() {
  for (HFONT f : {g_fTitle, g_fTitleLight, g_fBody, g_fBold, g_fSmall, g_fHead}) if (f) DeleteObject(f);
  // The wordmark is drawn through an alpha mask (GradientText): grey-scale anti-aliasing, not ClearType.
  g_fTitle = MakeFont(22, FW_BLACK, L"Segoe UI", ANTIALIASED_QUALITY);
  g_fTitleLight = MakeFont(22, FW_LIGHT, L"Segoe UI", ANTIALIASED_QUALITY);
  g_fBody = MakeFont(10, FW_NORMAL);
  g_fBold = MakeFont(10, FW_SEMIBOLD);
  g_fSmall = MakeFont(9, FW_NORMAL);
  g_fHead = MakeFont(12, FW_SEMIBOLD);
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

// Premultiplied 32-bit drawing surface for the smooth parts of the logo (glow, gradient text).
struct Layer {
  HDC dc = nullptr;
  HBITMAP bmp = nullptr;
  HGDIOBJ old = nullptr;
  uint32_t* px = nullptr;
  int w = 0, h = 0;
  Layer(int cw, int ch) : w(cw), h(ch) {
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
    dc = CreateCompatibleDC(nullptr);
    bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void**)&px, nullptr, 0);
    if (bmp) old = SelectObject(dc, bmp);
  }
  ~Layer() {
    if (bmp) { SelectObject(dc, old); DeleteObject(bmp); }
    DeleteDC(dc);
  }
  void Blend(HDC dst, int x, int y) const {
    if (!bmp) return;
    GdiFlush();
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    AlphaBlend(dst, x, y, w, h, dc, 0, 0, w, h, bf);
  }
};
uint32_t Premul(COLORREF c, int a) {
  return (uint32_t)a << 24 | (uint32_t)(GetRValue(c) * a / 255) << 16 | (uint32_t)(GetGValue(c) * a / 255) << 8 |
         (uint32_t)(GetBValue(c) * a / 255);
}
COLORREF Lerp(COLORREF a, COLORREF b, float t) {
  auto ch = [t](int x, int y) { return (BYTE)(x + (y - x) * t); };
  return RGB(ch(GetRValue(a), GetRValue(b)), ch(GetGValue(a), GetGValue(b)), ch(GetBValue(a), GetBValue(b)));
}
// Soft radial light (pink centre fading to purple, then to nothing) behind the logo mark.
void Glow(HDC dc, int cx, int cy, int rad, float strength) {
  Layer l(rad * 2, rad * 2);
  if (!l.px) return;
  for (int y = 0; y < l.h; y++)
    for (int x = 0; x < l.w; x++) {
      const float dx = (x + 0.5f - rad) / rad, dy = (y + 0.5f - rad) / rad, d = std::sqrt(dx * dx + dy * dy);
      const float f = d >= 1.f ? 0.f : (1.f - d) * (1.f - d) * strength;
      l.px[y * l.w + x] = Premul(Lerp(kPink, kPurple, std::min(1.f, d * 1.4f)), (int)(255 * f));
    }
  l.Blend(dc, cx - rad, cy - rad);
}
// Anti-aliased text filled with a left-to-right colour gradient. Returns its width.
int GradientText(HDC dc, const wchar_t* s, HFONT f, int x, int y, COLORREF a, COLORREF b) {
  HDC probe = CreateCompatibleDC(nullptr);
  HGDIOBJ of = SelectObject(probe, f);
  SIZE sz{};
  GetTextExtentPoint32W(probe, s, (int)wcslen(s), &sz);
  SelectObject(probe, of);
  DeleteDC(probe);
  Layer l(sz.cx + 4, sz.cy);
  if (!l.px) return sz.cx;
  SelectObject(l.dc, f);
  SetTextColor(l.dc, RGB(255, 255, 255));
  SetBkMode(l.dc, TRANSPARENT);
  TextOutW(l.dc, 0, 0, s, (int)wcslen(s));
  GdiFlush();
  for (int py = 0; py < l.h; py++)
    for (int px = 0; px < l.w; px++) {
      uint32_t& p = l.px[py * l.w + px];
      const int cov = std::max({(int)(p & 0xFF), (int)(p >> 8 & 0xFF), (int)(p >> 16 & 0xFF)});
      p = cov ? Premul(Lerp(a, b, (float)px / l.w), cov) : 0;
    }
  l.Blend(dc, x, y);
  return sz.cx;
}

// ---- state -----------------------------------------------------------------------------------
enum Id { ID_LOAD = 101, ID_UNLOAD, ID_AUTO, ID_LOG, ID_FOLDER, ID_LANG0, ID_LANG1, ID_LANG2, ID_UPDATE, ID_CLOSE, TIMER_POLL = 1 };
enum class Phase { Idle, Loading, Unloading };

HWND g_wnd, g_btn[10];  // index = id - ID_LOAD
HICON g_iconBig;
Phase g_phase = Phase::Idle;
DWORD g_pid = 0, g_lastPid = 0;
std::wstring g_gameName;
bool g_loaded = false, g_auto = false, g_autoDoneForPid = false;
bool g_closeAfter = false;   // close the launcher once a load started here shows the menu
bool g_closeArmed = false;   // a load was started by this launcher
bool g_reload = false;       // --reload: restarted by an update, load the trainer again
bool g_wasLoaded = false;    // the trainer was loaded when the update started
ULONGLONG g_phaseSince = 0, g_loadedSince = 0, g_gameSince = 0, g_start = 0, g_readySince = 0;
std::wstring g_error;
std::wstring g_trainerText;
COLORREF g_trainerDot = kGrey;
HWND g_hot = nullptr;  // button under the mouse
HWND g_news = nullptr; // the changelog window while it is open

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
  g_closeArmed = true;
}

void DoUnload() {
  if (!g_pid || g_phase != Phase::Idle) return;
  if (!SignalUnload(g_pid)) { g_error = T(S_E_OLD); return; }
  g_error.clear();
  g_phase = Phase::Unloading;
  g_phaseSince = GetTickCount64();
}

void FinishUpdate(bool reload);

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
  if (!g_loaded) { g_loadedSince = 0; g_readySince = 0; }

  if (g_phase == Phase::Loading && (g_loaded || now - g_phaseSince > 15000)) g_phase = Phase::Idle;
  if (g_phase == Phase::Unloading) {
    if (!g_loaded) g_phase = Phase::Idle;
    else if (now - g_phaseSince > 20000) { g_phase = Phase::Idle; g_error = T(S_E_UNLOAD); }
  }
  if (now - g_start < 15000) CleanupOld();   // the old launcher may still be closing
  // An update waits for the trainer to unload, then swaps the files (after 25 s it swaps anyway).
  if (g_upd == Upd::WaitUnload && g_phase == Phase::Idle) {
    if (g_loaded && now - g_updSince < 25000) {
      if (SignalUnload(g_pid)) { g_phase = Phase::Unloading; g_phaseSince = now; }
      else { FinishUpdate(false); return; }
    } else {
      FinishUpdate(!g_loaded);
      return;
    }
  }
  // Auto load: once per game process, after the host had a few seconds to map the title.
  if (g_pid && !g_loaded && g_phase == Phase::Idle && !g_autoDoneForPid && (g_auto || g_reload) && now - g_gameSince > 4000) {
    g_reload = false;
    g_autoDoneForPid = true;
    DoLoad();
  }
  if (g_loaded) g_autoDoneForPid = true;  // never re-load something the user unloaded

  if (g_phase == Phase::Loading) { g_trainerText = T(S_T_LOADING); g_trainerDot = kAmber; }
  else if (g_phase == Phase::Unloading) { g_trainerText = T(S_T_UNLOADING); g_trainerDot = kAmber; }
  else if (!g_loaded) { g_trainerText = T(S_T_OFF); g_trainerDot = kGrey; }
  else if (MenuReady(g_pid)) {
    g_trainerText = Fmt(T(S_T_READY), MenuKeyName().c_str());
    g_trainerDot = kGreen;
    // Close after loading: give the user a moment to see "Ready", then go.
    if (!g_readySince) g_readySince = now;
    if (g_closeAfter && g_closeArmed && g_upd == Upd::None && !g_news && now - g_readySince > 1500 && g_snapshot.empty()) {
      DestroyWindow(g_wnd);
      return;
    }
  }
  else if (!CanUnload(g_pid)) { g_trainerText = T(S_T_OLD); g_trainerDot = kAmber; }
  else if (now - g_loadedSince > 45000) { g_trainerText = T(S_T_WAIT_LONG); g_trainerDot = kRed; }
  else { g_trainerText = T(S_T_WAIT); g_trainerDot = kAmber; }

  const bool updating = g_upd == Upd::Downloading || g_upd == Upd::WaitUnload;
  EnableWindow(g_btn[ID_LOAD - ID_LOAD], g_pid && !g_loaded && g_phase == Phase::Idle && !updating);
  EnableWindow(g_btn[ID_UNLOAD - ID_LOAD], g_pid && g_loaded && g_phase == Phase::Idle && !updating);
  EnableWindow(g_btn[ID_UPDATE - ID_LOAD], !updating);
  InvalidateRect(g_wnd, nullptr, FALSE);
  for (HWND b : g_btn) if (b) InvalidateRect(b, nullptr, FALSE);
}

void OpenPath(const std::wstring& p) { ShellExecuteW(g_wnd, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

void UpdateFailed(const std::wstring& why) {
  g_upd = Upd::Failed;
  g_error = Fmt(T(S_U_FAIL), why.c_str());
  if (!g_newUrl.empty()) OpenPath(g_newUrl);
}

// The new files are unpacked; the trainer is unloaded (reload = load it again after the restart) or
// could not be (the game keeps the old copy in memory until it is loaded again). Swap the files in
// and start the new launcher.
void FinishUpdate(bool reload) {
  std::wstring oldDll, oldExe;
  if (!SwapIn(L"cpVICE.dll", oldDll)) return UpdateFailed(L"cpVICE.dll in use");
  if (!SwapIn(L"cpVICE.exe", oldExe)) {
    MoveFileExW((g_appDir + L"cpVICE.dll").c_str(), (UpdDir() + L"cpVICE.dll").c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
    if (!oldDll.empty()) MoveFileExW(oldDll.c_str(), (g_appDir + L"cpVICE.dll").c_str(), 0);
    return UpdateFailed(L"cpVICE.exe");
  }
  if (GetFileAttributesW((g_appDir + L"README.txt").c_str()) != INVALID_FILE_ATTRIBUTES)
    CopyFileW((UpdDir() + L"README.txt").c_str(), (g_appDir + L"README.txt").c_str(), FALSE);
  g_upd = Upd::None;
  if (g_single) { CloseHandle(g_single); g_single = nullptr; }   // let the new launcher start
  std::wstring cmd = L"\"" + g_self + L"\" --updated";
  if (!reload) cmd += L" --stale";
  else if (g_wasLoaded) cmd += L" --reload";
  if (!g_only.empty()) cmd += L" \"" + g_only + L"\"";
  STARTUPINFOW si{sizeof si};
  PROCESS_INFORMATION pi{};
  if (CreateProcessW(g_self.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, g_appDir.c_str(), &si, &pi)) {
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    DestroyWindow(g_wnd);
    return;
  }
  g_note = Fmt(T(S_U_DONE), g_newVer.c_str());   // files are in place: the next start runs the new launcher
}

void StartUpdate() {
  if (g_upd == Upd::Downloading || g_upd == Upd::WaitUnload) return;
  g_error.clear();
  g_wasLoaded = g_loaded;
  DownloadUpdate(g_wnd);
  Poll();
}

// ---- layout (96-dpi units, scaled by S()) ----------------------------------------------------
constexpr int kW = 520, kH = 392;
struct Box { int id, x, y, w, h; };
const Box kBoxes[] = {
  {ID_LOAD, 24, 196, 228, 44}, {ID_UNLOAD, 268, 196, 228, 44},
  {ID_AUTO, 24, 252, 472, 30}, {ID_CLOSE, 24, 284, 472, 30},
  {ID_LOG, 24, 326, 110, 26}, {ID_FOLDER, 140, 326, 150, 26},
  {ID_LANG0, 380, 26, 38, 26}, {ID_LANG1, 419, 26, 38, 26}, {ID_LANG2, 458, 26, 38, 26},
  {ID_UPDATE, 254, 26, 118, 26},  // hidden until a newer release is found
};

void PaintWindow(HDC dc, RECT rc) {
  HBRUSH bg = CreateSolidBrush(kBg);
  FillRect(dc, &rc, bg);
  DeleteObject(bg);
  // accent stripe along the top
  Gradient(dc, {0, 0, rc.right, S(3)}, 0);

  // header: the sunset mark (same image as the .exe icon) on a soft glow, then the wordmark:
  // "cp" in the pink -> purple gradient, "VICE" in white, subtitle under it.
  Glow(dc, S(49), S(43), S(50), 0.8f);
  if (g_iconBig) DrawIconEx(dc, S(25), S(19), g_iconBig, S(48), S(48), 0, nullptr, DI_NORMAL);
  const int cpW = GradientText(dc, L"cp", g_fTitleLight, S(86), S(12), RGB(255, 92, 150), RGB(176, 120, 255));
  GradientText(dc, L"VICE", g_fTitle, S(86) + cpW + S(2), S(12), RGB(255, 255, 255), RGB(236, 230, 255));
  Text(dc, T(S_SUB), {S(88), S(50), S(370), S(70)}, g_fSmall, kDim, DT_LEFT | DT_SINGLELINE);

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

  // footer message: error in red, update progress / result in green, otherwise the data folder hint
  std::wstring foot = T(S_HINT);
  COLORREF fc = kFaint;
  if (!g_error.empty()) { foot = g_error; fc = kRed; }
  else if (g_upd == Upd::Downloading) { foot = g_updPct >= 100 ? std::wstring(T(S_U_INSTALL)) : Fmt(T(S_U_DL), g_updPct.load()); fc = kGreen; }
  else if (g_upd == Upd::WaitUnload) { foot = T(S_U_UNLOAD); fc = kGreen; }
  else if (!g_note.empty()) { foot = g_note; fc = kGreen; }
  Text(dc, foot, {S(24), S(360), S(496), S(388)}, g_fSmall, fc, DT_LEFT | DT_WORDBREAK);
}

void PaintButton(const DRAWITEMSTRUCT& d) {
  HDC dc = d.hDC;
  RECT r = d.rcItem;
  const int id = (int)d.CtlID;
  const bool disabled = d.itemState & ODS_DISABLED, pressed = d.itemState & ODS_SELECTED;
  const bool hot = d.hwndItem == g_hot && !disabled, focus = d.itemState & ODS_FOCUS;
  HBRUSH bg = CreateSolidBrush(kBg);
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
  if (id == ID_AUTO || id == ID_CLOSE) {  // switch + label
    const bool on = id == ID_AUTO ? g_auto : g_closeAfter;
    const int sw = S(40), sh = S(22), sy = in.top + (in.bottom - in.top - sh) / 2;
    RECT track{in.left, sy, in.left + sw, sy + sh};
    if (on) Gradient(dc, track, sh); else Fill(dc, track, RGB(44, 44, 58), sh);
    const int knob = sh - S(6), kx = on ? track.right - S(3) - knob : track.left + S(3);
    Dot(dc, kx + knob / 2, sy + sh / 2, knob / 2, RGB(250, 250, 252));
    RECT t{in.left + sw + S(12), in.top, in.right, in.bottom};
    Text(dc, T(id == ID_AUTO ? S_AUTO : S_CLOSE), t, g_fBody, hot ? kInk : RGB(214, 216, 226), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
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
  if (id == ID_UPDATE) {  // "Update v1.2.3" pill
    Gradient(dc, in, S(13), hot ? 1.f : 0.85f, kGreen, RGB(40, 170, 220));
    Text(dc, Fmt(T(S_UPD_BTN), g_newVer.c_str()), in, g_fBold, RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (focus) { RECT f = in; InflateRect(&f, -S(3), -S(3)); Outline(dc, f, RGB(255, 255, 255), S(10)); }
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

// Draws through an off-screen bitmap: no flicker.
template <class F> void Buffered(HWND w, HDC dc, F paint) {
  RECT rc;
  GetClientRect(w, &rc);
  HDC mem = CreateCompatibleDC(dc);
  HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
  HGDIOBJ old = SelectObject(mem, bmp);
  paint(mem);
  BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
  SelectObject(mem, old);
  DeleteObject(bmp);
  DeleteDC(mem);
}
// Dark title bar on Windows 10 20H1+ / 11 (attribute 20 = DWMWA_USE_IMMERSIVE_DARK_MODE).
void DarkTitle(HWND w) {
  HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
  if (!dwm) return;
  using SetAttr = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
  if (auto set = (SetAttr)GetProcAddress(dwm, "DwmSetWindowAttribute")) { BOOL on = TRUE; set(w, 20, &on, sizeof on); }
}

// ---- changelog window --------------------------------------------------------------------------
// Shown when a newer release exists: what is new in it (the release text from GitHub, simple Markdown)
// and "Update now and restart" / "Open on GitHub" / "Later". Same look as the main window.
constexpr int kNW = 580, kNH = 560;
enum NewsId { ID_N_NOW = 201, ID_N_PAGE, ID_N_LATER };
struct Piece { int x, y; std::wstring text; HFONT font; COLORREF color; };   // one word group; y from the top of the text
struct News {
  std::vector<Piece> pieces;
  std::vector<POINT> bullets;
  int height = 0, scroll = 0, dragFrom = -1, dragScroll = 0, result = 0;
  HWND btn[3] = {};
} N;

RECT NewsCard(HWND w) {
  RECT rc;
  GetClientRect(w, &rc);
  return {S(24), S(84), rc.right - S(24), rc.bottom - S(76)};
}
RECT NewsText(HWND w) {
  RECT c = NewsCard(w);
  return {c.left + S(18), c.top + S(12), c.right - S(24), c.bottom - S(12)};
}
int NewsMax(HWND w) { const RECT t = NewsText(w); return std::max(0, N.height - (int)(t.bottom - t.top)); }
void NewsScroll(HWND w, int to) {
  to = std::clamp(to, 0, NewsMax(w));
  if (to == N.scroll) return;
  N.scroll = to;
  InvalidateRect(w, nullptr, FALSE);
}
bool NewsThumb(HWND w, RECT& r) {
  const int mx = NewsMax(w);
  if (!mx) return false;
  const RECT c = NewsCard(w);
  const int top = c.top + S(12), len = c.bottom - S(12) - top;
  const int h = std::max(S(28), MulDiv(len, len, len + mx)), y = top + MulDiv(len - h, N.scroll, mx);
  r = {c.right - S(13), y, c.right - S(7), y + h};
  return true;
}

// Words of one paragraph: **bold** switches the font; `code`, *stars* and [text](link) lose their marks.
struct Word { std::wstring t; bool bold, space; };
std::vector<Word> SplitWords(const std::wstring& s) {
  std::vector<Word> out;
  std::wstring cur;
  bool bold = false, space = false;
  auto push = [&] { if (!cur.empty()) { out.push_back({cur, bold, space}); cur.clear(); space = false; } };
  for (size_t i = 0; i < s.size(); ++i) {
    const wchar_t c = s[i];
    if (c == L' ') { push(); space = true; }
    else if (c == L'*' && i + 1 < s.size() && s[i + 1] == L'*') { push(); bold = !bold; ++i; }
    else if (c == L'`' || c == L'*') continue;
    else if (c == L'[' && s.find(L"](", i) != std::wstring::npos && s.find(L"](", i) < s.find(L']', i) + 1) continue;
    else if (c == L']' && i + 1 < s.size() && s[i + 1] == L'(') {
      const size_t e = s.find(L')', i);
      if (e != std::wstring::npos) i = e;
    }
    else cur += c;
  }
  push();
  return out;
}

void NewsLayout(HWND w) {
  N.pieces.clear();
  N.bullets.clear();
  // Join wrapped lines: a paragraph ends at an empty line, a heading or the next bullet.
  struct Para { int kind; std::wstring text; };   // 0 text, 1 heading, 2 bullet, 3 nested bullet
  std::vector<Para> paras;
  bool open = false;
  std::wstring line;
  const std::wstring src = (g_newNotes.find_first_not_of(L" \n") == std::wstring::npos ? std::wstring(T(S_N_EMPTY)) : g_newNotes) + L"\n";
  for (wchar_t c : src) {
    if (c == L'\r') continue;
    if (c != L'\n') { line += c == L'\t' ? L' ' : c; continue; }
    const size_t in = line.find_first_not_of(L' ');
    const std::wstring t = in == std::wstring::npos ? L"" : line.substr(in);
    line.clear();
    if (t.empty()) { open = false; continue; }
    if (t[0] == L'#') {
      const size_t h = t.find_first_not_of(L"# ");
      if (h != std::wstring::npos) paras.push_back({1, t.substr(h)});
      open = false;
    } else if (t.size() > 2 && (t[0] == L'-' || t[0] == L'*' || t[0] == L'+') && t[1] == L' ') {
      paras.push_back({in >= 2 ? 3 : 2, t.substr(2)});
      open = true;
    } else if (iswdigit(t[0]) && t.find(L". ") < 3) { paras.push_back({0, t}); open = true; }   // numbered step
    else if (open) paras.back().text += L" " + t;
    else { paras.push_back({0, t}); open = true; }
  }

  HDC dc = GetDC(w);
  HGDIOBJ keep = SelectObject(dc, g_fBody);
  const RECT area = NewsText(w);
  const int width = area.right - area.left;
  int y = 0;
  for (size_t p = 0; p < paras.size(); ++p) {
    const Para& para = paras[p];
    const bool head = para.kind == 1;
    const int left = para.kind == 2 ? S(16) : para.kind == 3 ? S(32) : 0;
    if (p) y += head ? S(12) : S(6);
    const HFONT base = head ? g_fHead : g_fBody;
    SelectObject(dc, base);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    const int lh = tm.tmHeight + S(2);
    if (left) N.bullets.push_back({left - S(10), y + lh / 2});
    int x = left;
    for (const Word& wd : SplitWords(para.text)) {
      const HFONT f = head ? g_fHead : wd.bold ? g_fBold : g_fBody;
      const COLORREF col = head ? RGB(255, 110, 160) : wd.bold ? kInk : RGB(196, 199, 212);
      SelectObject(dc, f);
      SIZE sp{}, sz{};
      GetTextExtentPoint32W(dc, L" ", 1, &sp);
      GetTextExtentPoint32W(dc, wd.t.c_str(), (int)wd.t.size(), &sz);
      if (wd.space && x > left) x += sp.cx;
      if (x > left && x + sz.cx > width) { x = left; y += lh; }
      N.pieces.push_back({x, y, wd.t, f, col});
      x += sz.cx;
    }
    y += lh;
  }
  SelectObject(dc, keep);
  ReleaseDC(w, dc);
  N.height = y;
  N.scroll = std::clamp(N.scroll, 0, NewsMax(w));
}

void NewsPlace(HWND w) {
  RECT rc;
  GetClientRect(w, &rc);
  const int y = rc.bottom - S(60), h = S(40);
  const bool can = !g_zipUrl.empty();   // no zip in the release: only the page can help
  const int later = S(110), page = S(150);
  SetWindowPos(N.btn[2], nullptr, rc.right - S(24) - later, y, later, h, SWP_NOZORDER);
  SetWindowPos(N.btn[1], nullptr, rc.right - S(36) - later - page, y, page, h, SWP_NOZORDER);
  SetWindowPos(N.btn[0], nullptr, S(24), y, rc.right - S(72) - later - page, h, SWP_NOZORDER);
  ShowWindow(N.btn[0], can ? SW_SHOW : SW_HIDE);
}

void PaintNews(HWND w, HDC dc) {
  RECT rc;
  GetClientRect(w, &rc);
  HBRUSH bg = CreateSolidBrush(kBg);
  FillRect(dc, &rc, bg);
  DeleteObject(bg);
  Gradient(dc, {0, 0, rc.right, S(3)}, 0);
  Glow(dc, S(49), S(43), S(50), 0.8f);
  if (g_iconBig) DrawIconEx(dc, S(27), S(21), g_iconBig, S(44), S(44), 0, nullptr, DI_NORMAL);
  GradientText(dc, Fmt(T(S_N_TITLE), g_newVer.c_str()).c_str(), g_fTitleLight, S(86), S(12), RGB(255, 92, 150), RGB(176, 120, 255));
  Text(dc, Fmt(T(S_UPD_ASK), TEXT(CPV_VERSION)), {S(88), S(50), rc.right - S(24), S(70)}, g_fSmall, kDim, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

  const RECT card = NewsCard(w), area = NewsText(w);
  Fill(dc, card, kCard, S(14));
  Outline(dc, card, kCardEdge, S(14));
  HRGN clip = CreateRectRgn(card.left + S(2), area.top, card.right - S(2), area.bottom);
  SelectClipRgn(dc, clip);
  SetBkMode(dc, TRANSPARENT);
  const int oy = area.top - N.scroll;
  for (const POINT& b : N.bullets) Dot(dc, area.left + b.x, oy + b.y, S(2), kPink);
  for (const Piece& p : N.pieces) {
    if (oy + p.y > area.bottom || oy + p.y + S(30) < area.top) continue;
    SelectObject(dc, p.font);
    SetTextColor(dc, p.color);
    TextOutW(dc, area.left + p.x, oy + p.y, p.text.c_str(), (int)p.text.size());
  }
  SelectClipRgn(dc, nullptr);
  DeleteObject(clip);
  RECT th;
  if (NewsThumb(w, th)) Fill(dc, th, N.dragFrom >= 0 ? kPurple : RGB(74, 74, 96), S(6));
}

void PaintNewsButton(const DRAWITEMSTRUCT& d) {
  RECT in = d.rcItem;
  const bool hot = d.hwndItem == g_hot, primary = d.CtlID == ID_N_NOW;
  HBRUSH bg = CreateSolidBrush(kBg);
  FillRect(d.hDC, &in, bg);
  DeleteObject(bg);
  if (d.itemState & ODS_SELECTED) OffsetRect(&in, 0, S(1));
  if (primary) Gradient(d.hDC, in, S(12), hot ? 1.f : 0.88f);
  else { Fill(d.hDC, in, hot ? RGB(34, 30, 44) : kCard, S(12)); Outline(d.hDC, in, hot ? kPurple : kCardEdge, S(12)); }
  Text(d.hDC, T(primary ? S_UPD_NOW : d.CtlID == ID_N_PAGE ? S_UPD_PAGE : S_UPD_LATER), in, g_fBold,
       primary ? RGB(255, 255, 255) : kInk, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  if (d.itemState & ODS_FOCUS) { RECT f = in; InflateRect(&f, -S(4), -S(4)); Outline(d.hDC, f, RGB(255, 255, 255), S(9)); }
}

bool NewsKey(HWND w, WPARAM key) {
  const RECT t = NewsText(w);
  const int page = t.bottom - t.top - S(30);
  switch (key) {
    case VK_UP: NewsScroll(w, N.scroll - S(40)); return true;
    case VK_DOWN: NewsScroll(w, N.scroll + S(40)); return true;
    case VK_PRIOR: NewsScroll(w, N.scroll - page); return true;
    case VK_NEXT: NewsScroll(w, N.scroll + page); return true;
    case VK_HOME: NewsScroll(w, 0); return true;
    case VK_END: NewsScroll(w, N.height); return true;
    case VK_ESCAPE: DestroyWindow(w); return true;
    case VK_RETURN: if (HWND f = GetFocus(); f && GetParent(f) == w) SendMessageW(f, BM_CLICK, 0, 0); return true;
  }
  return false;
}

LRESULT CALLBACK NewsProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case WM_CREATE:
      N = News{};
      for (int i = 0; i < 3; ++i) {
        N.btn[i] = CreateWindowExW(0, L"BUTTON", T(i == 0 ? S_UPD_NOW : i == 1 ? S_UPD_PAGE : S_UPD_LATER),
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 10, 10, w,
                                   (HMENU)(INT_PTR)(ID_N_NOW + i), GetModuleHandleW(nullptr), nullptr);
        SetWindowSubclass(N.btn[i], ButtonProc, 1, 0);
      }
      NewsPlace(w);
      NewsLayout(w);
      return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(w, &ps);
      Buffered(w, dc, [w](HDC mem) { PaintNews(w, mem); });
      EndPaint(w, &ps);
      return 0;
    }
    case WM_DRAWITEM: PaintNewsButton(*(const DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_MOUSEWHEEL: NewsScroll(w, N.scroll - MulDiv(GET_WHEEL_DELTA_WPARAM(wp), S(60), WHEEL_DELTA)); return 0;
    case WM_LBUTTONDOWN: {
      RECT th;
      const POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      if (!NewsThumb(w, th) || pt.x < th.left - S(8) || pt.x > th.right + S(8)) return 0;
      if (pt.y < th.top) NewsKey(w, VK_PRIOR);
      else if (pt.y > th.bottom) NewsKey(w, VK_NEXT);
      else { N.dragFrom = pt.y; N.dragScroll = N.scroll; SetCapture(w); InvalidateRect(w, nullptr, FALSE); }
      return 0;
    }
    case WM_MOUSEMOVE:
      if (N.dragFrom >= 0) {
        RECT th;
        const RECT c = NewsCard(w);
        if (NewsThumb(w, th)) {
          const int track = (c.bottom - c.top - S(24)) - (th.bottom - th.top);
          if (track > 0) NewsScroll(w, N.dragScroll + MulDiv(GET_Y_LPARAM(lp) - N.dragFrom, NewsMax(w), track));
        }
      }
      return 0;
    case WM_LBUTTONUP: if (N.dragFrom >= 0) ReleaseCapture(); return 0;
    case WM_CAPTURECHANGED: N.dragFrom = -1; InvalidateRect(w, nullptr, FALSE); return 0;
    case WM_COMMAND:
      if (LOWORD(wp) >= ID_N_NOW && LOWORD(wp) <= ID_N_LATER) { N.result = LOWORD(wp); DestroyWindow(w); }
      return 0;
    case WM_CLOSE: DestroyWindow(w); return 0;
    case WM_DESTROY:
      // Enable the launcher before this window goes, so Windows gives the focus back to it.
      if (HWND o = GetWindow(w, GW_OWNER)) EnableWindow(o, TRUE);
      g_hot = nullptr;
      g_news = nullptr;
      return 0;
  }
  return DefWindowProcW(w, m, wp, lp);
}

HWND OpenNews(HWND owner) {
  static bool reg = false;
  if (!reg) {
    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = NewsProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = (HICON)GetClassLongPtrW(owner, GCLP_HICON);
    wc.hIconSm = (HICON)GetClassLongPtrW(owner, GCLP_HICONSM);
    wc.lpszClassName = L"cpVICE_news";
    reg = RegisterClassExW(&wc) != 0;
  }
  MONITORINFO mi{sizeof mi};
  GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &mi);
  const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
  RECT r{0, 0, S(kNW), S(kNH)}, o;
  AdjustWindowRectExForDpi(&r, style, FALSE, 0, g_dpi);
  GetWindowRect(owner, &o);
  const int cw = std::min(r.right - r.left, mi.rcWork.right - mi.rcWork.left), ch = std::min(r.bottom - r.top, mi.rcWork.bottom - mi.rcWork.top);
  const int x = std::clamp((int)(o.left + o.right - cw) / 2, (int)mi.rcWork.left, (int)mi.rcWork.right - cw);
  const int y = std::clamp((int)(o.top + o.bottom - ch) / 2, (int)mi.rcWork.top, (int)mi.rcWork.bottom - ch);
  g_news = CreateWindowExW(0, L"cpVICE_news", T(S_UPD_TITLE), style, x, y, cw, ch, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (g_news) DarkTitle(g_news);
  return g_news;
}

void AskUpdate(HWND owner) {
  if (g_news) { SetForegroundWindow(g_news); return; }
  HWND w = OpenNews(owner);
  if (!w) { OpenPath(g_newUrl); return; }
  EnableWindow(owner, FALSE);
  ShowWindow(w, SW_SHOW);
  SetFocus(N.btn[g_zipUrl.empty() ? 1 : 0]);
  MSG msg;
  while (g_news) {
    if (GetMessageW(&msg, nullptr, 0, 0) <= 0) { PostQuitMessage((int)msg.wParam); return; }
    if (msg.message == WM_KEYDOWN && (msg.hwnd == w || IsChild(w, msg.hwnd)) && NewsKey(w, msg.wParam)) continue;
    if (IsDialogMessageW(w, &msg)) continue;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  if (N.result == ID_N_NOW) StartUpdate();
  else if (N.result == ID_N_PAGE) OpenPath(g_newUrl);
}

void Build(HWND w) {
  g_wnd = w;
  g_dpi = GetDpiForWindow(w);
  MakeFonts();
  for (const Box& b : kBoxes) {
    const DWORD vis = b.id == ID_UPDATE ? 0 : WS_VISIBLE;
    HWND h = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | vis | WS_TABSTOP | BS_OWNERDRAW,
                             S(b.x), S(b.y), S(b.w), S(b.h), w, (HMENU)(INT_PTR)b.id, GetModuleHandleW(nullptr), nullptr);
    SetWindowSubclass(h, ButtonProc, 1, 0);
    g_btn[b.id - ID_LOAD] = h;
  }
  Poll();
  SetTimer(w, TIMER_POLL, 500, nullptr);
  if (g_snapshot.empty()) CheckForUpdate(w);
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
      Buffered(w, dc, [w](HDC mem) { RECT rc; GetClientRect(w, &rc); PaintWindow(mem, rc); });   // repainted at 2 Hz
      EndPaint(w, &ps);
      return 0;
    }
    case WM_DRAWITEM: PaintButton(*(const DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_UPDATE:
      ShowWindow(g_btn[ID_UPDATE - ID_LOAD], SW_SHOW);
      AskUpdate(w);
      return 0;
    case WM_UPD_STEP: InvalidateRect(w, nullptr, FALSE); return 0;
    case WM_UPD_DONE:
      if (!wp) { UpdateFailed(g_updErr); Poll(); return 0; }
      g_upd = Upd::WaitUnload;   // Poll unloads the trainer if needed, then swaps the files
      g_updSince = GetTickCount64();
      Poll();
      return 0;
    case WM_COMMAND:
      switch (LOWORD(wp)) {
        case ID_LOAD: DoLoad(); break;
        case ID_UNLOAD: DoUnload(); break;
        case ID_AUTO: g_auto = !g_auto; SavePref(L"autoload", g_auto ? 1 : 0); break;
        case ID_CLOSE: g_closeAfter = !g_closeAfter; SavePref(L"closeafter", g_closeAfter ? 1 : 0); break;
        case ID_LOG: OpenPath(g_dataDir + L"log.txt"); break;
        case ID_FOLDER: CreateDirectoryW(g_dataDir.c_str(), nullptr); OpenPath(g_dataDir); break;
        case ID_UPDATE: if (!g_newUrl.empty()) AskUpdate(w); break;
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

  int argc = 0, forceLang = -1;
  if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
    for (int i = 1; i < argc; i++) {
      if (!wcscmp(argv[i], L"--snapshot") && i + 1 < argc) g_snapshot = argv[++i];
      else if (!wcscmp(argv[i], L"--news") && i + 1 < argc) g_newsFile = argv[++i];
      else if (!wcscmp(argv[i], L"--lang") && i + 1 < argc) forceLang = _wtoi(argv[++i]);
      else if (!wcscmp(argv[i], L"--updated")) { if (g_note.empty()) g_note = L"ok"; }   // texts set once the language is known
      else if (!wcscmp(argv[i], L"--stale")) g_note = L"stale";
      else if (!wcscmp(argv[i], L"--reload")) g_reload = true;
      else g_only = argv[i];
    }
    LocalFree(argv);
  }
  // Only one launcher at a time: bring the existing one forward instead.
  // After an update the old launcher may still be closing: wait for it briefly.
  HANDLE single = nullptr;
  DWORD singleErr = 0;
  for (int i = 0; g_snapshot.empty() && i < (g_note.empty() ? 1 : 30); ++i) {
    if (single) { CloseHandle(single); Sleep(100); }
    single = CreateMutexW(nullptr, TRUE, L"Local\\cpVICE.launcher");
    singleErr = GetLastError();
    if (!single || singleErr != ERROR_ALREADY_EXISTS) break;
  }
  g_single = single;
  if (single && singleErr == ERROR_ALREADY_EXISTS) {
    if (HWND other = FindWindowW(L"cpVICE_launcher", nullptr)) { ShowWindow(other, SW_RESTORE); SetForegroundWindow(other); }
    return 0;
  }

  wchar_t self[MAX_PATH];
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  g_self = self;
  g_appDir = g_self.substr(0, g_self.find_last_of(L'\\') + 1);
  g_dll = g_appDir + L"cpVICE.dll";
  g_dataDir = DataDir();
  g_start = GetTickCount64();
  LoadPrefs(g_auto, g_closeAfter);
  if (forceLang >= 0 && forceLang <= 2) g_lang = forceLang;   // snapshots of the other languages
  if (!g_note.empty()) g_note = Fmt(T(g_note == L"stale" ? S_U_LOCKED : S_U_DONE), TEXT(CPV_VERSION));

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
  DarkTitle(w);
  if (!g_snapshot.empty()) {  // developer aid: render the window into a .bmp and quit
    if (!g_newsFile.empty()) {
      FILE* nf = nullptr;
      std::string t;
      if (!_wfopen_s(&nf, g_newsFile.c_str(), L"rb") && nf) {
        for (int c; (c = fgetc(nf)) != EOF;) t += (char)c;
        fclose(nf);
      }
      const bool json = !t.empty() && t[0] == '{';
      const std::wstring tag = json ? JsonString(t, "tag_name") : L"";
      g_newVer = tag.empty() ? std::wstring(TEXT(CPV_VERSION)) : tag.substr(1);
      g_newNotes = json ? JsonString(t, "body", 0, nullptr, 60000) : FromUtf8(t);
      g_zipUrl = L"-";
      if (HWND n = OpenNews(w)) w = n;
    }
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
  if (g_single) CloseHandle(g_single);
  CoUninitialize();
  return 0;
}
