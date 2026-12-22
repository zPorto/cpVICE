#pragma once
#include <string>
namespace cpv::overlay {
bool Install();   // hook DXGI/D3D12 (call from the bootstrap thread)
void Shutdown();  // remove hooks and release GPU objects
// Menu thumbnail, e.g. "weapons/duke-1922.png" under the "images" folder next to cpVICE.dll.
// Render thread only (inside the menu frame). Returns 1 when ready (tex = ImTextureID, w/h =
// pixel size), 0 while it is being loaded, -1 when the file is missing or cannot be read (that
// is logged once per file and never retried).
int Image(const std::string& rel, unsigned long long& tex, int& w, int& h);
}  // namespace cpv::overlay
