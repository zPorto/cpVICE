// D3D12 overlay: hooks IDXGISwapChain::Present/ResizeBuffers and captures the game's direct
// command queue from ID3D12CommandQueue::ExecuteCommandLists, then draws ImGui on the back buffer.
#include "overlay.hpp"
#include "input.hpp"
#include "images.hpp"
#include "../game/game.hpp"
#include "../ui/ui_internal.hpp"
#include <d3d12.h>
#include <dxgi1_4.h>
#include "imgui.h"
#include "backends/imgui_impl_dx12.h"
#include "backends/imgui_impl_win32.h"
#include <thread>
#include <unordered_map>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")

namespace cpv::overlay {
namespace {
using PresentFn = HRESULT(WINAPI*)(IDXGISwapChain3*, UINT, UINT);
using Present1Fn = HRESULT(WINAPI*)(IDXGISwapChain3*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeFn = HRESULT(WINAPI*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using ExecFn = void(WINAPI*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
PresentFn o_Present = nullptr;
Present1Fn o_Present1 = nullptr;
// Diagnostics: how often each hook fired (logged by the status thread until the menu is ready).
std::atomic<uint64_t> g_presents{0}, g_presents1{0}, g_renders{0};
std::thread g_status;
thread_local bool t_inPresent = false;  // Present1 may route through Present: draw once
thread_local bool t_inResize = false;
// Second route: our own copy of the game swapchain's vtable. Something in the game process
// (another overlay, the host) can rewrite the inline Present hook after its first call; a
// per-object vtable swap is not affected by that.
constexpr int kVtblSlots = 40;
void* g_vtCopy[kVtblSlots];
void** g_vtOrig = nullptr;
std::atomic<uint64_t> g_vpresents{0};
uint8_t g_presentTarget[8]{};             // prologue bytes right after our inline hook went in
const uint8_t* g_presentAddr = nullptr;
void InstallVtable(IDXGISwapChain3* sc);
ResizeFn o_Resize = nullptr;
ExecFn o_Exec = nullptr;

std::atomic<ID3D12CommandQueue*> g_queue{nullptr};
// DIRECT queues the game submitted work to (the swapchain's own queue is picked from these).
struct SeenQueue { ID3D12CommandQueue* q; uint64_t uses; };
std::mutex g_seenMx;
SeenQueue g_seen[16];
int g_seenCount = 0;
int g_pickFrames = 0;
ULONGLONG g_waitSince = 0;             // first Present we waited on a queue (ms)
ULONGLONG g_waitLogged = 0;
void* g_queueVtbl = nullptr;            // ID3D12CommandQueue vtable, taken from our probe queue
std::atomic<uint64_t> g_execCalls{0};   // ExecuteCommandLists calls seen while waiting
uint64_t g_waitFrames = 0;              // Presents seen before the overlay was ready
HANDLE g_readyEvent = nullptr;          // "Local\cpVICE.menu.<pid>": set once the menu can draw
IDXGISwapChain3* g_sc = nullptr;  // the one swapchain we draw on (the game window's)
ID3D12Device* g_device = nullptr;
bool g_ready = false, g_failed = false;
std::atomic<bool> g_shutdown{false};

struct FrameCtx { ID3D12CommandAllocator* alloc = nullptr; ID3D12Resource* rt = nullptr; D3D12_CPU_DESCRIPTOR_HANDLE rtv{}; UINT64 fence = 0; };
std::vector<FrameCtx> g_frames;
ID3D12DescriptorHeap* g_rtvHeap = nullptr;
ID3D12DescriptorHeap* g_srvHeap = nullptr;
ID3D12GraphicsCommandList* g_list = nullptr;
ID3D12Fence* g_fence = nullptr;
HANDLE g_fenceEvent = nullptr;
UINT64 g_fenceValue = 0;
UINT g_srvNext = 0, g_srvInc = 0;
std::vector<UINT> g_srvFree;
LARGE_INTEGER g_freq{}, g_last{};
constexpr UINT kSrvCount = 64;

void SrvAlloc(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
  UINT i = g_srvFree.empty() ? g_srvNext++ : g_srvFree.back();
  if (!g_srvFree.empty()) g_srvFree.pop_back();
  cpu->ptr = g_srvHeap->GetCPUDescriptorHandleForHeapStart().ptr + (SIZE_T)i * g_srvInc;
  gpu->ptr = g_srvHeap->GetGPUDescriptorHandleForHeapStart().ptr + (UINT64)i * g_srvInc;
}
void SrvFree(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE) {
  g_srvFree.push_back((UINT)((cpu.ptr - g_srvHeap->GetCPUDescriptorHandleForHeapStart().ptr) / g_srvInc));
}

// ---- menu images ---------------------------------------------------------------------------
// A small LRU of thumbnail textures (list previews). PNGs are decoded on the images:: worker;
// here, on the render thread, each decoded image becomes a default-heap texture whose upload is
// recorded into the overlay's own command list right before the menu is drawn (no extra submit,
// no wait). Evicted textures and finished upload buffers are released only after the GPU fence
// shows that no frame in flight still uses them.
struct Tex {
  ID3D12Resource* res = nullptr;
  ID3D12Resource* upload = nullptr;  // released once uploadFence has passed
  UINT srv = 0;
  int w = 0, h = 0;
  uint64_t lastUse = 0;
  UINT64 uploadFence = 0;
  bool needCopy = false;
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
};
struct RetiredTex { ID3D12Resource* res; ID3D12Resource* upload; UINT srv; UINT64 fence; };
std::unordered_map<std::string, Tex> g_tex;           // resident textures, by relative path
std::unordered_map<std::string, bool> g_texWait;      // true: decoding, false: missing/failed
std::vector<RetiredTex> g_texRetired;
uint64_t g_texFrame = 0;
constexpr size_t kMaxTex = 16;         // resident thumbnails (SRV heap has kSrvCount slots)
constexpr size_t kMaxTexWaiting = 8;   // decodes queued at once

bool SrvTake(UINT& i) {
  if (!g_srvFree.empty()) { i = g_srvFree.back(); g_srvFree.pop_back(); return true; }
  if (g_srvNext >= kSrvCount) return false;
  i = g_srvNext++;
  return true;
}
void RetireTex(Tex& t) {
  // The frame being built signals g_fenceValue + 1: after that, nothing can still sample it.
  g_texRetired.push_back({t.res, t.upload, t.srv, g_fenceValue + 1});
  t.res = t.upload = nullptr;
}
void ReapTextures(bool all) {
  const UINT64 done = g_fence ? g_fence->GetCompletedValue() : 0;
  for (size_t i = 0; i < g_texRetired.size();) {
    RetiredTex& r = g_texRetired[i];
    if (!all && done < r.fence) { i++; continue; }
    if (r.res) r.res->Release();
    if (r.upload) r.upload->Release();
    g_srvFree.push_back(r.srv);
    g_texRetired[i] = g_texRetired.back();
    g_texRetired.pop_back();
  }
  for (auto& [rel, t] : g_tex)
    if (t.upload && !t.needCopy && (all || done >= t.uploadFence)) { t.upload->Release(); t.upload = nullptr; }
}
bool CreateTex(images::Decoded& d) {
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = (UINT64)d.w;
  desc.Height = (UINT)d.h;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
  Tex t;
  t.w = d.w;
  t.h = d.h;
  UINT rows = 0;
  UINT64 rowBytes = 0, total = 0;
  g_device->GetCopyableFootprints(&desc, 0, 1, 0, &t.fp, &rows, &rowBytes, &total);
  if (!total || rows != (UINT)d.h) return false;
  D3D12_HEAP_PROPERTIES def{D3D12_HEAP_TYPE_DEFAULT}, up{D3D12_HEAP_TYPE_UPLOAD};
  if (FAILED(g_device->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&t.res))))
    return false;
  D3D12_RESOURCE_DESC buf{};
  buf.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  buf.Width = total;
  buf.Height = 1;
  buf.DepthOrArraySize = 1;
  buf.MipLevels = 1;
  buf.SampleDesc.Count = 1;
  buf.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  void* map = nullptr;
  D3D12_RANGE none{0, 0};
  if (FAILED(g_device->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &buf, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&t.upload))) ||
      FAILED(t.upload->Map(0, &none, &map))) {
    if (t.upload) t.upload->Release();
    t.res->Release();
    return false;
  }
  for (int y = 0; y < d.h; y++)
    memcpy((uint8_t*)map + t.fp.Offset + (size_t)y * t.fp.Footprint.RowPitch, d.rgba.data() + (size_t)y * d.w * 4, (size_t)d.w * 4);
  t.upload->Unmap(0, nullptr);
  // Make room: drop the least recently shown texture (it is released once the GPU is done).
  while (g_tex.size() >= kMaxTex) {
    auto old = g_tex.begin();
    for (auto it = g_tex.begin(); it != g_tex.end(); ++it)
      if (it->second.lastUse < old->second.lastUse) old = it;
    RetireTex(old->second);
    g_tex.erase(old);
  }
  if (!SrvTake(t.srv)) {
    t.upload->Release();
    t.res->Release();
    return false;
  }
  D3D12_SHADER_RESOURCE_VIEW_DESC sv{};
  sv.Format = desc.Format;
  sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  sv.Texture2D.MipLevels = 1;
  sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  D3D12_CPU_DESCRIPTOR_HANDLE cpu{g_srvHeap->GetCPUDescriptorHandleForHeapStart().ptr + (SIZE_T)t.srv * g_srvInc};
  g_device->CreateShaderResourceView(t.res, &sv, cpu);
  t.needCopy = true;
  t.lastUse = g_texFrame;
  g_tex[d.rel] = t;
  return true;
}
// Start of a frame: release what the GPU is done with, then turn finished decodes into textures.
void PumpTextures() {
  g_texFrame++;
  ReapTextures(false);
  images::Decoded d;
  for (int n = 0; n < 2 && images::Take(d); n++) {  // at most two new textures per frame
    const bool ok = d.ok && CreateTex(d);
    if (ok) g_texWait.erase(d.rel);
    else {
      g_texWait[d.rel] = false;
      static int missing = 0;  // some list entries simply have no picture: log the first few, not all of them
      if (d.ok || missing < 8)
        Log("images: %s %s - no picture for it", d.rel.c_str(), d.ok ? "could not be uploaded" : "is missing or unreadable");
      if (!d.ok && ++missing == 8) Log("images: further missing pictures are not logged");
    }
  }
}
// Record the pending uploads into this frame's command list, before anything samples them.
void RecordTextureCopies(ID3D12GraphicsCommandList* list) {
  for (auto& [rel, t] : g_tex) {
    if (!t.needCopy) continue;
    D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
    dst.pResource = t.res;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.pResource = t.upload;
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint = t.fp;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = t.res;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    list->ResourceBarrier(1, &b);
    t.needCopy = false;
    t.uploadFence = g_fenceValue + 1;
  }
}
void ReleaseTextures() {
  for (auto& [rel, t] : g_tex) RetireTex(t);
  g_tex.clear();
  g_texWait.clear();
  ReapTextures(true);
}

void ReleaseTargets() {
  for (auto& f : g_frames) { if (f.rt) f.rt->Release(); f.rt = nullptr; }
}
void WaitGpu() {
  if (!g_fence || !g_queue) return;
  g_queue.load()->Signal(g_fence, ++g_fenceValue);
  if (g_fence->GetCompletedValue() < g_fenceValue) {
    g_fence->SetEventOnCompletion(g_fenceValue, g_fenceEvent);
    WaitForSingleObject(g_fenceEvent, 2000);
  }
}
bool CreateTargets(IDXGISwapChain3* sc) {
  for (UINT i = 0; i < g_frames.size(); i++) {
    if (FAILED(sc->GetBuffer(i, IID_PPV_ARGS(&g_frames[i].rt)))) return false;
    g_device->CreateRenderTargetView(g_frames[i].rt, nullptr, g_frames[i].rtv);
  }
  return true;
}

int ReadQwords(const void* p, uint64_t* out, int n) {
  __try {
    memcpy(out, p, n * sizeof(uint64_t));
    return n;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}

// The queue a D3D12 swapchain presents with is stored inside the swapchain object. Find which
// of the queues seen in ExecuteCommandLists it references; drawing on any other queue (for
// example a frame-generation or upscaler queue) races the present and can crash the GPU.
ID3D12CommandQueue* PickQueue(IDXGISwapChain3* sc) {
  ID3D12Device* dev = nullptr;
  if (FAILED(sc->GetDevice(IID_PPV_ARGS(&dev)))) return nullptr;
  SeenQueue seen[16];
  int n;
  {
    std::lock_guard lk(g_seenMx);
    n = g_seenCount;
    memcpy(seen, g_seen, sizeof seen);
  }
  ID3D12CommandQueue* pick = nullptr;
  const char* how = "";
  static uint64_t mem[0x200];
  int words = ReadQwords(sc, mem, 0x200);
  for (int w = 0; w < words && !pick; w++)
    for (int i = 0; i < n; i++)
      if (mem[w] == (uint64_t)(uintptr_t)seen[i].q) { pick = seen[i].q; how = "referenced by the swapchain"; break; }
  // Fallback 1: the swapchain may hold its queue even if ExecuteCommandLists was never seen
  // (hosts that submit through another path). Look for an object with the queue vtable, in the
  // swapchain itself or one pointer deeper. Throttled: this only runs until a queue is found.
  if (!pick && g_queueVtbl && (g_pickFrames % 30) == 0) {
    auto isQueue = [](uint64_t v) -> ID3D12CommandQueue* {
      if (v < 0x10000 || v > 0x7FFFFFFFFFFFull || (v & 7)) return nullptr;
      uint64_t vt = 0;
      if (!ReadQwords((const void*)v, &vt, 1) || vt != (uint64_t)(uintptr_t)g_queueVtbl) return nullptr;
      auto* q = (ID3D12CommandQueue*)v;
      return q->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT ? q : nullptr;
    };
    for (int w = 0; w < words && !pick; w++) {
      if ((pick = isQueue(mem[w]))) { how = "found inside the swapchain"; break; }
      if (mem[w] < 0x10000 || mem[w] > 0x7FFFFFFFFFFFull || (mem[w] & 7)) continue;
      uint64_t inner[0x40];
      int iw = ReadQwords((const void*)mem[w], inner, 0x40);
      for (int k = 0; k < iw && !pick; k++)
        if ((pick = isQueue(inner[k]))) how = "found one level inside the swapchain";
    }
  }
  // Fallback 2: the busiest DIRECT queue on the swapchain's device. Time-based, not frame-based:
  // while the game window is in the background the host may present only a few frames a second.
  ++g_pickFrames;
  if (!pick && GetTickCount64() - g_waitSince > 1500) {
    uint64_t best = 0;
    for (int i = 0; i < n; i++) {
      ID3D12Device* qd = nullptr;
      if (SUCCEEDED(seen[i].q->GetDevice(IID_PPV_ARGS(&qd)))) {
        if (qd == dev && seen[i].uses > best) { best = seen[i].uses; pick = seen[i].q; how = "busiest queue on the device"; }
        qd->Release();
      }
    }
  }
  dev->Release();
  if (pick) Log("overlay: drawing on queue %p (%s; %d direct queue(s) seen)", (void*)pick, how, n);
  return pick;
}

bool Init(IDXGISwapChain3* sc) {
  if (FAILED(sc->GetDevice(IID_PPV_ARGS(&g_device)))) return false;
  DXGI_SWAP_CHAIN_DESC desc{};
  sc->GetDesc(&desc);
  UINT n = desc.BufferCount ? desc.BufferCount : 2;
  g_frames.resize(n);
  D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, n, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
  if (FAILED(g_device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&g_rtvHeap)))) return false;
  D3D12_DESCRIPTOR_HEAP_DESC sd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kSrvCount, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
  if (FAILED(g_device->CreateDescriptorHeap(&sd, IID_PPV_ARGS(&g_srvHeap)))) return false;
  g_srvInc = g_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  UINT rtvInc = g_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
  for (UINT i = 0; i < n; i++) {
    if (FAILED(g_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_frames[i].alloc)))) return false;
    g_frames[i].rtv.ptr = g_rtvHeap->GetCPUDescriptorHandleForHeapStart().ptr + (SIZE_T)i * rtvInc;
  }
  if (FAILED(g_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_frames[0].alloc, nullptr, IID_PPV_ARGS(&g_list)))) return false;
  g_list->Close();
  if (FAILED(g_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence)))) return false;
  g_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  if (!CreateTargets(sc)) return false;

  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
  ui::LoadFonts();
  ImGui_ImplWin32_Init(desc.OutputWindow);
  ImGui_ImplDX12_InitInfo info;
  info.Device = g_device;
  info.CommandQueue = g_queue;
  info.NumFramesInFlight = (int)n;
  info.RTVFormat = desc.BufferDesc.Format;
  info.DSVFormat = DXGI_FORMAT_UNKNOWN;
  info.SrvDescriptorHeap = g_srvHeap;
  info.SrvDescriptorAllocFn = &SrvAlloc;
  info.SrvDescriptorFreeFn = &SrvFree;
  if (!ImGui_ImplDX12_Init(&info)) return false;
  if (DebugFlag("input")) input::Install(desc.OutputWindow);
  else Log("input: off in debug.ini - menu keys are read but not kept from the game");
  QueryPerformanceFrequency(&g_freq);
  QueryPerformanceCounter(&g_last);
  Log("overlay: ready (%ux%u, %u buffers, format %d, queue %p)", desc.BufferDesc.Width, desc.BufferDesc.Height, n, desc.BufferDesc.Format, (void*)g_queue.load());
  {
    wchar_t name[64];
    swprintf_s(name, L"Local\\cpVICE.menu.%lu", GetCurrentProcessId());
    if (!g_readyEvent) g_readyEvent = CreateEventW(nullptr, TRUE, FALSE, name);
    if (g_readyEvent) SetEvent(g_readyEvent);  // the injector shows "Ready: press <key>" from here on
  }
  ui::NotifyKey("ui.welcome", ui::MenuKeyName().c_str());
  return true;
}

void Render(IDXGISwapChain3* sc) {
  if (g_failed || g_shutdown) return;
  g_renders++;
  Crumb("overlay: first Present");
  if (!g_sc) {
    DXGI_SWAP_CHAIN_DESC d{};
    if (FAILED(sc->GetDesc(&d)) || !IsWindowVisible(d.OutputWindow) || d.BufferDesc.Width < 640) return;
    g_sc = sc;
    Log("overlay: using swapchain %p (window %p, %ux%u)", (void*)sc, (void*)d.OutputWindow, d.BufferDesc.Width, d.BufferDesc.Height);
    InstallVtable(sc);
  }
  if (sc != g_sc) return;  // another swapchain (host UI, upscaler...): leave it alone
  if (!g_queue) {
    if (!g_waitSince) g_waitSince = GetTickCount64();
    g_queue = PickQueue(sc);
    if (!g_queue) {  // wait until the swapchain's queue is known
      ++g_waitFrames;
      const ULONGLONG now = GetTickCount64();
      if (now - g_waitLogged >= 5000 && now - g_waitSince >= 3000) {
        g_waitLogged = now;
        int seen;
        { std::lock_guard lk(g_seenMx); seen = g_seenCount; }
        Log("overlay: still waiting for the game's draw queue (%llu frames, %llu submits seen, %d direct queue(s))",
            (unsigned long long)g_waitFrames, (unsigned long long)g_execCalls.load(), seen);
      }
      return;
    }
  }
  if (!g_ready) {
    if (!Init(sc)) { g_failed = true; Log("overlay: init failed - overlay disabled"); return; }
    g_ready = true;
  }
  UINT bi = sc->GetCurrentBackBufferIndex();
  if (bi >= g_frames.size()) return;
  FrameCtx& fc = g_frames[bi];
  if (!fc.rt && !CreateTargets(sc)) return;
  if (g_fence->GetCompletedValue() < fc.fence) {
    g_fence->SetEventOnCompletion(fc.fence, g_fenceEvent);
    WaitForSingleObject(g_fenceEvent, 100);
  }

  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  float dt = std::min(0.1f, (float)(now.QuadPart - g_last.QuadPart) / (float)g_freq.QuadPart);
  g_last = now;

  PumpTextures();
  ImGui_ImplDX12_NewFrame();
  ImGui_ImplWin32_NewFrame();
  ImGui::NewFrame();
  ui::Frame(dt);
  ImGui::Render();
  Crumb("overlay: first menu frame built");

  fc.alloc->Reset();
  g_list->Reset(fc.alloc, nullptr);
  D3D12_RESOURCE_BARRIER b{};
  b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  b.Transition.pResource = fc.rt;
  b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
  b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
  g_list->ResourceBarrier(1, &b);
  RecordTextureCopies(g_list);
  g_list->OMSetRenderTargets(1, &fc.rtv, FALSE, nullptr);
  g_list->SetDescriptorHeaps(1, &g_srvHeap);
  ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_list);
  std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
  g_list->ResourceBarrier(1, &b);
  g_list->Close();
  ID3D12CommandList* lists[] = {g_list};
  o_Exec(g_queue, 1, lists);
  g_queue.load()->Signal(g_fence, ++g_fenceValue);
  fc.fence = g_fenceValue;
  Crumb("overlay: first frame submitted to the GPU");
}

int SafeRender(IDXGISwapChain3* sc) {
  __try {
    Render(sc);
    return 1;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}

void DrawOnPresent(IDXGISwapChain3* sc, UINT flags) {
  if ((flags & DXGI_PRESENT_TEST) || t_inPresent) return;
  if (!SafeRender(sc)) {
    g_failed = true;
    Log("overlay: exception while drawing - overlay disabled, the game keeps running");
  }
}

HRESULT WINAPI HkPresent(IDXGISwapChain3* sc, UINT sync, UINT flags) {
  g_presents++;
  DrawOnPresent(sc, flags);
  const bool outer = !t_inPresent;
  t_inPresent = true;
  HRESULT hr = o_Present(sc, sync, flags);
  if (outer) t_inPresent = false;
  return hr;
}

// Some hosts present with Present1 (dirty rects / HDR paths) instead of Present.
HRESULT WINAPI HkPresent1(IDXGISwapChain3* sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
  g_presents1++;
  DrawOnPresent(sc, flags);
  const bool outer = !t_inPresent;
  t_inPresent = true;
  HRESULT hr = o_Present1(sc, sync, flags, p);
  if (outer) t_inPresent = false;
  return hr;
}

// Until the menu is ready, say every 5 s what the render hooks see. Tells apart "the game does
// not present through our hooks" from "we present but cannot find the draw queue".
bool CopyBytes(void* dst, const void* src, size_t n) {
  __try { memcpy(dst, src, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void StatusLoop() {
  ULONGLONG start = GetTickCount64(), next = start + 5000;
  while (!g_shutdown && !g_ready && !g_failed) {
    Sleep(100);
    const ULONGLONG now = GetTickCount64();
    if (now < next) continue;
    next = now + 5000;
    int seen;
    { std::lock_guard lk(g_seenMx); seen = g_seenCount; }
    uint8_t cur[8]{};
    bool rewritten = false;
    if (g_presentAddr) {
      if (CopyBytes(cur, g_presentAddr, 8)) rewritten = memcmp(cur, g_presentTarget, 8) != 0;
    }
    Log("overlay: not ready after %llu s - Present %llu, Present1 %llu, vtable %llu, draw attempts %llu, swapchain %s, submits %llu, direct queues %d, present hook %s (%02X %02X %02X %02X %02X)",
        (unsigned long long)((now - start) / 1000), (unsigned long long)g_presents.load(), (unsigned long long)g_presents1.load(),
        (unsigned long long)g_vpresents.load(), (unsigned long long)g_renders.load(), g_sc ? "chosen" : "none yet",
        (unsigned long long)g_execCalls.load(), seen, rewritten ? "REWRITTEN by something else" : "intact",
        cur[0], cur[1], cur[2], cur[3], cur[4]);
  }
}

HRESULT DoResize(ResizeFn orig, IDXGISwapChain3* sc, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT fl) {
  if (sc != g_sc || t_inResize) return orig(sc, n, w, h, f, fl);
  if (g_ready) { WaitGpu(); ReleaseTargets(); }
  t_inResize = true;
  HRESULT hr = orig(sc, n, w, h, f, fl);
  t_inResize = false;
  if (g_ready && SUCCEEDED(hr)) {
    DXGI_SWAP_CHAIN_DESC d{};
    sc->GetDesc(&d);
    if (d.BufferCount != g_frames.size()) { g_failed = true; Log("overlay: buffer count changed - overlay disabled"); }
    else CreateTargets(sc);
  }
  return hr;
}

HRESULT WINAPI HkResize(IDXGISwapChain3* sc, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT fl) {
  return DoResize(o_Resize, sc, n, w, h, f, fl);
}

HRESULT WINAPI HkVPresent(IDXGISwapChain3* sc, UINT sync, UINT flags) {
  g_vpresents++;
  DrawOnPresent(sc, flags);
  const bool outer = !t_inPresent;
  t_inPresent = true;
  HRESULT hr = ((PresentFn)g_vtOrig[8])(sc, sync, flags);
  if (outer) t_inPresent = false;
  return hr;
}
HRESULT WINAPI HkVPresent1(IDXGISwapChain3* sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
  g_vpresents++;
  DrawOnPresent(sc, flags);
  const bool outer = !t_inPresent;
  t_inPresent = true;
  HRESULT hr = ((Present1Fn)g_vtOrig[22])(sc, sync, flags, p);
  if (outer) t_inPresent = false;
  return hr;
}
HRESULT WINAPI HkVResize(IDXGISwapChain3* sc, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT fl) {
  return DoResize((ResizeFn)g_vtOrig[13], sc, n, w, h, f, fl);
}

void InstallVtable(IDXGISwapChain3* sc) {
  __try {
    void** vt = *reinterpret_cast<void***>(sc);
    memcpy(g_vtCopy, vt, sizeof g_vtCopy);
    g_vtOrig = vt;
    g_vtCopy[8] = (void*)&HkVPresent;
    g_vtCopy[13] = (void*)&HkVResize;
    g_vtCopy[22] = (void*)&HkVPresent1;
    InterlockedExchangePointer(reinterpret_cast<void* volatile*>(sc), (void*)g_vtCopy);
    Log("overlay: swapchain vtable route installed (Present %p, original vtable %p)", vt[8], (void*)vt);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    g_vtOrig = nullptr;
    Log("overlay: swapchain vtable route failed");
  }
}

void RemoveVtable() {
  if (!g_sc || !g_vtOrig) return;
  __try {
    InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(g_sc), (void*)g_vtOrig, (void*)g_vtCopy);
  } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void WINAPI HkExec(ID3D12CommandQueue* q, UINT n, ID3D12CommandList* const* l) {
  if (!g_queue) g_execCalls++;
  if (!g_queue && q->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
    std::lock_guard lk(g_seenMx);
    int i = 0;
    while (i < g_seenCount && g_seen[i].q != q) i++;
    if (i == g_seenCount && g_seenCount < 16) g_seen[g_seenCount++] = {q, 0};
    if (i < g_seenCount) g_seen[i].uses++;
  }
  o_Exec(q, n, l);
}
}  // namespace

int Image(const std::string& rel, unsigned long long& tex, int& w, int& h) {
  if (!g_ready || g_failed || rel.empty()) return -1;
  auto it = g_tex.find(rel);
  if (it != g_tex.end()) {
    Tex& t = it->second;
    t.lastUse = g_texFrame;
    tex = g_srvHeap->GetGPUDescriptorHandleForHeapStart().ptr + (UINT64)t.srv * g_srvInc;
    w = t.w;
    h = t.h;
    return 1;
  }
  auto wt = g_texWait.find(rel);
  if (wt != g_texWait.end()) return wt->second ? 0 : -1;
  // Only plain relative paths inside the images folder.
  if (rel.find("..") != std::string::npos || rel.find(':') != std::string::npos || rel[0] == '/' || rel[0] == '\\') {
    g_texWait[rel] = false;
    return -1;
  }
  size_t waiting = 0;
  for (auto& [k, v] : g_texWait) waiting += v;
  if (waiting >= kMaxTexWaiting) return 0;  // try again next frame
  g_texWait[rel] = true;
  images::Request(rel);
  return 0;
}

bool Install() {
  WNDCLASSEXW wc{sizeof wc, CS_CLASSDC, DefWindowProcW, 0, 0, GetModuleHandleW(nullptr), nullptr, nullptr, nullptr, nullptr, L"cpVICE_probe", nullptr};
  RegisterClassExW(&wc);
  HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
  bool ok = false;
  IDXGIFactory4* fac = nullptr;
  ID3D12Device* dev = nullptr;
  ID3D12CommandQueue* q = nullptr;
  IDXGISwapChain1* sc1 = nullptr;
  const uint8_t* presentAddr = nullptr;
  do {
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&fac)))) break;
    if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)))) break;
    D3D12_COMMAND_QUEUE_DESC qd{};
    if (FAILED(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&q)))) break;
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = 64; sd.Height = 64; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (FAILED(fac->CreateSwapChainForHwnd(q, hwnd, &sd, nullptr, nullptr, &sc1))) break;
    void** scv = *reinterpret_cast<void***>(sc1);
    presentAddr = (const uint8_t*)scv[8];
    void** qv = *reinterpret_cast<void***>(q);
    if (!hook::Create("dxgi_present1", (uintptr_t)scv[22], (void*)&HkPresent1, (void**)&o_Present1))
      Log("overlay: Present1 hook not installed (Present only)");
    ok = hook::Create("dxgi_present", (uintptr_t)scv[8], (void*)&HkPresent, (void**)&o_Present) &&
         hook::Create("dxgi_resize", (uintptr_t)scv[13], (void*)&HkResize, (void**)&o_Resize) &&
         hook::Create("d3d12_execute", (uintptr_t)qv[10], (void*)&HkExec, (void**)&o_Exec);
    g_queueVtbl = qv;
  } while (false);
  if (sc1) sc1->Release();
  if (q) q->Release();
  if (dev) dev->Release();
  if (fac) fac->Release();
  DestroyWindow(hwnd);
  UnregisterClassW(wc.lpszClassName, wc.hInstance);
  if (ok) {
    g_presentAddr = presentAddr;
    CopyBytes(g_presentTarget, g_presentAddr, 8);
  }
  Log("overlay: render hooks %s", ok ? "installed" : "FAILED");
  if (ok) g_status = std::thread(StatusLoop);
  return ok;
}

void Shutdown() {
  g_shutdown = true;
  RemoveVtable();
  hook::Remove("dxgi_present1");
  hook::Remove("dxgi_present");
  hook::Remove("dxgi_resize");
  hook::Remove("d3d12_execute");
  Sleep(100);
  if (g_status.joinable()) g_status.join();
  if (g_readyEvent) { ResetEvent(g_readyEvent); CloseHandle(g_readyEvent); g_readyEvent = nullptr; }
  input::Uninstall();
  images::Stop();
  if (g_ready) {
    WaitGpu();
    ReleaseTextures();
    ImGui_ImplDX12_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    ReleaseTargets();
    for (auto& f : g_frames) if (f.alloc) f.alloc->Release();
    if (g_list) g_list->Release();
    if (g_rtvHeap) g_rtvHeap->Release();
    if (g_srvHeap) g_srvHeap->Release();
    if (g_fence) g_fence->Release();
    if (g_device) g_device->Release();
    if (g_fenceEvent) CloseHandle(g_fenceEvent);
    g_ready = false;
  }
}
}  // namespace cpv::overlay
