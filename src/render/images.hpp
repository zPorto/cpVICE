#pragma once
// Menu thumbnails (list previews): PNG files in an "images" folder next to cpVICE.dll, decoded
// with WIC on a background thread so a slow disk never stalls a frame. The overlay turns the
// decoded pixels into textures (see overlay::Image).
#include <cstdint>
#include <string>
#include <vector>

namespace cpv::images {
struct Decoded {
  std::string rel;            // "weapons/duke-1922.png"
  int w = 0, h = 0;
  std::vector<uint8_t> rgba;  // w * h * 4, straight alpha
  bool ok = false;            // false: missing or unreadable
};
void Request(const std::string& rel);  // queue a decode (render thread)
bool Take(Decoded& out);               // next finished decode, if any (render thread)
void Stop();                           // end the decoder thread (overlay shutdown)
}  // namespace cpv::images
