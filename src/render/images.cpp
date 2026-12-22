// Background PNG decoder for menu thumbnails. One worker thread with its own COM apartment
// (the game's render thread is never touched by COM), started on the first request.
// The pictures are embedded in cpVICE.dll as RCDATA resources (scripts\pack_images.ps1: resource 1
// is a "<id>\t<path>" index, the PNGs are 100 and up). A file with the same path in an "images"
// folder next to the DLL, if present, is used instead (handy for swapping a picture).
#include "images.hpp"
#include "../core/common.hpp"
#include <objbase.h>
#include <wincodec.h>
#include <condition_variable>
#include <deque>
#include <thread>
#include <unordered_map>

#pragma comment(lib, "windowscodecs.lib")

namespace cpv::images {
namespace {
std::mutex g_mx;
std::condition_variable g_cv;
std::deque<std::string> g_in;
std::deque<Decoded> g_out;
// Heap-held on purpose: a std::thread still joinable in a static destructor (process exit without
// an unload) would call std::terminate.
std::thread* g_worker = nullptr;
bool g_stop = false;
constexpr int kMaxSide = 1024;  // thumbnails are small; refuse anything absurd

HMODULE Self() {
  HMODULE self = nullptr;
  GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                     reinterpret_cast<LPCWSTR>(&Self), &self);
  return self;
}

// Embedded resource bytes (resources stay mapped while the DLL is loaded: no copy needed).
bool Resource(int id, const uint8_t*& data, DWORD& size) {
  const HMODULE m = Self();
  HRSRC r = FindResourceW(m, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
  HGLOBAL g = r ? LoadResource(m, r) : nullptr;
  data = g ? static_cast<const uint8_t*>(LockResource(g)) : nullptr;
  size = r ? SizeofResource(m, r) : 0;
  return data && size;
}

// path (lower case, forward slashes) -> resource id, from the embedded index.
std::unordered_map<std::string, int> LoadIndex() {
  std::unordered_map<std::string, int> map;
  const uint8_t* p = nullptr;
  DWORD n = 0;
  if (!Resource(1, p, n)) { Log("images: no embedded pictures in this build"); return map; }
  std::string text(reinterpret_cast<const char*>(p), n);
  size_t at = 0;
  while (at < text.size()) {
    size_t end = text.find('\n', at);
    if (end == std::string::npos) end = text.size();
    const std::string line = text.substr(at, end - at);
    const size_t tab = line.find('\t');
    if (tab != std::string::npos) map[line.substr(tab + 1)] = std::atoi(line.substr(0, tab).c_str());
    at = end + 1;
  }
  Log("images: %zu embedded picture(s)", map.size());
  return map;
}

std::string Lower(std::string s) {
  for (auto& c : s) { if (c == '\\') c = '/'; else if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a'); }
  return s;
}

// "<folder of cpVICE.dll>\images\" (optional override)
std::wstring Folder() {
  HMODULE self = Self();
  wchar_t path[MAX_PATH * 2] = {};
  DWORD n = GetModuleFileNameW(self, path, (DWORD)std::size(path));
  std::wstring dir(path, n);
  dir = dir.substr(0, dir.find_last_of(L'\\') + 1);
  return dir + L"images\\";
}

std::wstring PathOf(const std::wstring& folder, const std::string& rel) {
  int n = MultiByteToWideChar(CP_UTF8, 0, rel.c_str(), (int)rel.size(), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, rel.c_str(), (int)rel.size(), w.data(), n);
  for (auto& c : w) if (c == L'/') c = L'\\';
  return folder + w;
}

template <class T> void Release(T*& p) { if (p) { p->Release(); p = nullptr; } }

// From a file (override folder) or, with path empty, from embedded bytes.
bool Decode(IWICImagingFactory* fac, const std::wstring& path, const uint8_t* bytes, DWORD size, Decoded& d) {
  if (!fac) return false;
  IWICBitmapDecoder* dec = nullptr;
  IWICStream* stream = nullptr;
  IWICBitmapFrameDecode* frame = nullptr;
  IWICBitmapSource* rgba = nullptr;
  bool ok = false;
  UINT w = 0, h = 0;
  bool opened = false;
  if (!path.empty()) {
    opened = GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES &&
             SUCCEEDED(fac->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec));
  } else if (bytes && size) {
    opened = SUCCEEDED(fac->CreateStream(&stream)) &&
             SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes), size)) &&
             SUCCEEDED(fac->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &dec));
  }
  if (opened && SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h && w <= kMaxSide && h <= kMaxSide &&
      SUCCEEDED(WICConvertBitmapSource(GUID_WICPixelFormat32bppRGBA, frame, &rgba))) {
    d.w = (int)w;
    d.h = (int)h;
    d.rgba.resize((size_t)w * h * 4);
    ok = SUCCEEDED(rgba->CopyPixels(nullptr, w * 4, (UINT)d.rgba.size(), d.rgba.data()));
  }
  Release(rgba);
  Release(frame);
  Release(dec);
  Release(stream);
  if (!ok) d.rgba.clear();
  return ok;
}

void Worker() {
  const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  IWICImagingFactory* fac = nullptr;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) {
    fac = nullptr;
    Log("images: Windows Imaging Component unavailable - menu images off");
  }
  const std::wstring folder = Folder();
  const std::unordered_map<std::string, int> index = LoadIndex();
  for (;;) {
    std::string rel;
    {
      std::unique_lock lk(g_mx);
      g_cv.wait(lk, [] { return g_stop || !g_in.empty(); });
      if (g_stop) break;
      rel = std::move(g_in.front());
      g_in.pop_front();
    }
    Decoded d;
    d.rel = rel;
    // A key names a .png; the same picture may also be stored as .jpg (vehicle photos are, to keep the DLL small).
    std::string alt;
    if (rel.size() > 4 && Lower(rel.substr(rel.size() - 4)) == ".png") alt = rel.substr(0, rel.size() - 4) + ".jpg";
    bool found = false;
    for (const std::string* name : {&rel, &alt}) {   // override next to the DLL wins over the embedded copy
      if (name->empty()) continue;
      const std::wstring file = PathOf(folder, *name);
      if (GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES) {
        d.ok = Decode(fac, file, nullptr, 0, d);
        found = true;
        break;
      }
    }
    for (const std::string* name : {&rel, &alt}) {
      if (found || name->empty()) continue;
      const auto it = index.find(Lower(*name));
      const uint8_t* bytes = nullptr;
      DWORD size = 0;
      if (it == index.end()) continue;
      found = true;
      d.ok = Resource(it->second, bytes, size) && Decode(fac, L"", bytes, size, d);
    }
    std::lock_guard lk(g_mx);
    g_out.push_back(std::move(d));
  }
  Release(fac);
  if (SUCCEEDED(co)) CoUninitialize();
}
}  // namespace

void Request(const std::string& rel) {
  std::lock_guard lk(g_mx);
  if (g_stop) return;
  if (!g_worker) g_worker = new std::thread(Worker);
  g_in.push_back(rel);
  g_cv.notify_one();
}

bool Take(Decoded& out) {
  std::lock_guard lk(g_mx);
  if (g_out.empty()) return false;
  out = std::move(g_out.front());
  g_out.pop_front();
  return true;
}

void Stop() {
  {
    std::lock_guard lk(g_mx);
    g_stop = true;
    g_in.clear();
  }
  g_cv.notify_all();
  if (g_worker) {
    g_worker->join();
    delete g_worker;
    g_worker = nullptr;
  }
  std::lock_guard lk(g_mx);
  g_out.clear();
}
}  // namespace cpv::images
