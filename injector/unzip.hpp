#pragma once
// Minimal in-memory zip reader for the launcher's updater: finds named files in the central
// directory and returns their bytes (stored or deflate, RFC 1951), each checked against its CRC-32.
// Only exact root-level names are looked up, so no path from the archive ever reaches the disk.
#include <cstdint>
#include <cstring>
#include <string>

namespace unzip {

namespace detail {

inline uint32_t U16(const std::string& z, size_t at) { return (uint8_t)z[at] | (uint8_t)z[at + 1] << 8; }
inline uint32_t U32(const std::string& z, size_t at) { return U16(z, at) | U16(z, at + 2) << 16; }

inline uint32_t Crc32(const std::string& s) {
  static uint32_t table[256];
  static bool init = false;
  if (!init) {
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
    init = true;
  }
  uint32_t c = 0xFFFFFFFFu;
  for (unsigned char b : s) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}

struct Huff { short count[16]; short symbol[288]; };

class Inflater {
 public:
  Inflater(const uint8_t* in, size_t len, size_t outMax) : in_(in), len_(len), max_(outMax) { out.reserve(outMax); }
  std::string out;

  bool Run() {
    int last;
    do {
      last = Bits(1);
      const int type = Bits(2);
      if (err_) return false;
      bool ok = type == 0 ? Stored() : type == 1 ? Fixed() : type == 2 ? Dynamic() : false;
      if (!ok || err_) return false;
    } while (!last);
    return true;
  }

 private:
  const uint8_t* in_;
  size_t len_, pos_ = 0, max_;
  uint32_t buf_ = 0;
  int cnt_ = 0;
  bool err_ = false;

  int Bits(int need) {
    uint32_t v = buf_;
    while (cnt_ < need) {
      if (pos_ >= len_) { err_ = true; return 0; }
      v |= (uint32_t)in_[pos_++] << cnt_;
      cnt_ += 8;
    }
    buf_ = v >> need;
    cnt_ -= need;
    return (int)(v & ((1u << need) - 1));
  }

  int Decode(const Huff& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; ++len) {
      code |= Bits(1);
      if (err_) return -1;
      const int count = h.count[len];
      if (code - count < first) return h.symbol[index + (code - first)];
      index += count;
      first = (first + count) << 1;
      code <<= 1;
    }
    return -1;
  }

  // Returns 0 for a complete code, > 0 incomplete, < 0 over-subscribed.
  static int Build(Huff& h, const short* length, int n) {
    for (short& c : h.count) c = 0;
    for (int s = 0; s < n; ++s) h.count[length[s]]++;
    if (h.count[0] == n) return 0;
    int left = 1;
    for (int l = 1; l < 16; ++l) {
      left = (left << 1) - h.count[l];
      if (left < 0) return left;
    }
    short offs[16] = {};
    for (int l = 1; l < 15; ++l) offs[l + 1] = offs[l] + h.count[l];
    for (int s = 0; s < n; ++s)
      if (length[s]) h.symbol[offs[length[s]]++] = (short)s;
    return left;
  }

  bool Stored() {
    buf_ = 0;
    cnt_ = 0;
    if (pos_ + 4 > len_) return false;
    const uint32_t n = in_[pos_] | in_[pos_ + 1] << 8;
    if ((in_[pos_ + 2] | in_[pos_ + 3] << 8) != (~n & 0xFFFF)) return false;
    pos_ += 4;
    if (pos_ + n > len_ || out.size() + n > max_) return false;
    out.append((const char*)in_ + pos_, n);
    pos_ += n;
    return true;
  }

  bool Codes(const Huff& lens, const Huff& dists) {
    static const short lbase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const short lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const short dbase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
                                    513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const short dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
      int sym = Decode(lens);
      if (sym < 0) return false;
      if (sym == 256) return true;
      if (sym < 256) {
        if (out.size() >= max_) return false;
        out.push_back((char)sym);
        continue;
      }
      sym -= 257;
      if (sym >= 29) return false;
      const size_t len = lbase[sym] + Bits(lext[sym]);
      const int ds = Decode(dists);
      if (ds < 0 || ds >= 30) return false;
      const size_t dist = dbase[ds] + Bits(dext[ds]);
      if (err_ || dist > out.size() || out.size() + len > max_) return false;
      const size_t from = out.size() - dist;
      for (size_t i = 0; i < len; ++i) out.push_back(out[from + i]);
    }
  }

  bool Fixed() {
    static Huff lens, dists;
    static bool init = false;
    if (!init) {
      short l[288];
      int s = 0;
      for (; s < 144; ++s) l[s] = 8;
      for (; s < 256; ++s) l[s] = 9;
      for (; s < 280; ++s) l[s] = 7;
      for (; s < 288; ++s) l[s] = 8;
      Build(lens, l, 288);
      for (s = 0; s < 30; ++s) l[s] = 5;
      Build(dists, l, 30);
      init = true;
    }
    return Codes(lens, dists);
  }

  bool Dynamic() {
    static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    const int nlen = Bits(5) + 257, ndist = Bits(5) + 1, ncode = Bits(4) + 4;
    if (err_ || nlen > 286 || ndist > 30) return false;
    short lengths[320] = {};
    for (int i = 0; i < ncode; ++i) lengths[order[i]] = (short)Bits(3);
    Huff lens, dists;
    if (err_ || Build(lens, lengths, 19) != 0) return false;
    for (int index = 0; index < nlen + ndist;) {
      int sym = Decode(lens);
      if (sym < 0) return false;
      if (sym < 16) { lengths[index++] = (short)sym; continue; }
      short len = 0;
      if (sym == 16) {
        if (index == 0) return false;
        len = lengths[index - 1];
        sym = 3 + Bits(2);
      } else if (sym == 17) sym = 3 + Bits(3);
      else sym = 11 + Bits(7);
      if (err_ || index + sym > nlen + ndist) return false;
      while (sym--) lengths[index++] = len;
    }
    if (lengths[256] == 0) return false;
    int e = Build(lens, lengths, nlen);
    if (e < 0 || (e > 0 && nlen - lens.count[0] != 1)) return false;
    e = Build(dists, lengths + nlen, ndist);
    if (e < 0 || (e > 0 && ndist - dists.count[0] != 1)) return false;
    return Codes(lens, dists);
  }
};

}  // namespace detail

// Finds `name` (exact, case-insensitive, root of the archive) in `zip` and puts its bytes in `out`.
// False when it is missing, larger than maxSize, uses another method, or fails its CRC-32.
inline bool Extract(const std::string& zip, const char* name, std::string& out, size_t maxSize = 64u << 20) {
  using namespace detail;
  if (zip.size() < 22) return false;
  size_t eocd = std::string::npos;
  const size_t stop = zip.size() > 22 + 65535 ? zip.size() - 22 - 65535 : 0;
  for (size_t at = zip.size() - 22;; --at) {
    if (U32(zip, at) == 0x06054B50) { eocd = at; break; }
    if (at == stop) break;
  }
  if (eocd == std::string::npos) return false;
  const uint32_t entries = U16(zip, eocd + 10);
  size_t at = U32(zip, eocd + 16);
  const size_t nameLen = strlen(name);
  for (uint32_t i = 0; i < entries; ++i) {
    if (at + 46 > zip.size() || U32(zip, at) != 0x02014B50) return false;
    const uint32_t method = U16(zip, at + 10), crc = U32(zip, at + 16), csize = U32(zip, at + 20),
                   usize = U32(zip, at + 24), n = U16(zip, at + 28), x = U16(zip, at + 30),
                   c = U16(zip, at + 32), local = U32(zip, at + 42);
    if (at + 46 + n > zip.size()) return false;
    const bool match = n == nameLen && _strnicmp(zip.data() + at + 46, name, n) == 0;
    at += 46 + n + x + c;
    if (!match) continue;
    if (usize > maxSize || local + 30 > zip.size() || U32(zip, local) != 0x04034B50) return false;
    const size_t data = local + 30 + U16(zip, local + 26) + U16(zip, local + 28);
    if (data + csize > zip.size()) return false;
    if (method == 0) {
      if (csize != usize) return false;
      out.assign(zip, data, csize);
    } else if (method == 8) {
      Inflater inf((const uint8_t*)zip.data() + data, csize, usize);
      if (!inf.Run()) return false;
      out = std::move(inf.out);
    } else {
      return false;
    }
    return out.size() == usize && Crc32(out) == crc;
  }
  return false;
}

}  // namespace unzip
