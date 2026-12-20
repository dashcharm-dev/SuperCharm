// engine/inflate.cpp —— ④b 第 8a 批（puff 式 deflate 参考实现改写，确定性输出与
// zlib 一致）
#include "supercharm/engine/inflate.h"

#include <cstdint>
#include <cstdio>

namespace supercharm::engine {
namespace {

// ---- 位读取（LSB-first，puff::bits 同序）----
struct Bits {
  const uint8_t* d;
  size_t n;
  size_t pos;
  uint32_t buf = 0;
  int cnt = 0;
  bool err = false;
  int bit() {
    if (!cnt) {
      if (pos >= n) {
        err = true;
        return 0;
      }
      buf = d[pos++];
      cnt = 8;
    }
    int b = static_cast<int>(buf & 1);
    buf >>= 1;
    cnt--;
    return b;
  }
  int need(int k) {
    int v = 0;
    for (int i = 0; i < k; i++) v |= bit() << i;
    return v;
  }
};

// ---- 规范 Huffman（puff::decode 同构）----
struct Huffman {
  int16_t count[16] = {0};
  std::vector<int16_t> symbol;

  bool build(const int16_t* length, int n) {
    for (int len = 0; len < 16; len++) count[len] = 0;
    for (int s = 0; s < n; s++) count[length[s]]++;
    if (count[0] == n) return true;  // 无码（空表）
    int left = 1;
    for (int len = 1; len < 16; len++) {
      left <<= 1;
      left -= count[len];
      if (left < 0) return false;
    }
    int16_t offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = offs[len] + count[len];
    symbol.assign(static_cast<size_t>(n), 0);
    for (int s = 0; s < n; s++)
      if (length[s])
        symbol[static_cast<size_t>(offs[length[s]]++)] =
            static_cast<int16_t>(s);
    return true;
  }
  int decode(Bits& b) const {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
      code |= b.bit();
      if (b.err) return -1;
      int c = count[len];
      if (code - first < c)
        return symbol[static_cast<size_t>(index + (code - first))];
      index += c;
      first += c;
      first <<= 1;
      code <<= 1;
    }
    return -1;
  }
};

const int16_t LEN_BASE[29] = {3,  4,  5,  6,   7,   8,   9,   10,  11, 13,
                              15, 17, 19, 23,  27,  31,  35,  43,  51, 59,
                              67, 83, 99, 115, 131, 163, 195, 227, 258};
const int16_t LEN_EXTRA[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                               2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const int16_t DIST_BASE[30] = {1,    2,    3,    4,     5,     7,    9,    13,
                               17,   25,   33,   49,    65,    97,   129,  193,
                               257,  385,  513,  769,   1025,  1537, 2049, 3073,
                               4097, 6145, 8193, 12289, 16385, 24577};
const int16_t DIST_EXTRA[30] = {0, 0, 0,  0,  1,  1,  2,  2,  3,  3,
                                4, 4, 5,  5,  6,  6,  7,  7,  8,  8,
                                9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
const int CODELEN_ORDER[19] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

// 一个块的符号解码（codes 部分）
bool codesBlock(Bits& b,
                const Huffman& lencode,
                const Huffman& distcode,
                std::vector<uint8_t>& out) {
  for (;;) {
    int sym = lencode.decode(b);
    if (sym < 0) return false;
    if (sym < 256) {
      out.push_back(static_cast<uint8_t>(sym));
    } else if (sym == 256) {
      return !b.err;
    } else {
      sym -= 257;
      if (sym >= 29) return false;
      size_t len = static_cast<size_t>(LEN_BASE[sym]) +
                   static_cast<size_t>(b.need(LEN_EXTRA[sym]));
      int dsym = distcode.decode(b);
      if (dsym < 0 || dsym >= 30) return false;
      size_t dist = static_cast<size_t>(DIST_BASE[dsym]) +
                    static_cast<size_t>(b.need(DIST_EXTRA[dsym]));
      if (b.err) return false;
      if (dist > out.size()) return false;
      size_t from = out.size() - dist;
      if (from + len < from || from + len > out.size() + len)
        return false;  // 防溢出（len 上限 258）
      for (size_t k = 0; k < len; k++) out.push_back(out[from + k]);
    }
    if (b.err) return false;
  }
}

// 压缩数据 → 解压流（inPos = deflate 起点）。成功后 b.pos 停在流尾。
bool inflateRaw(const uint8_t* in,
                size_t inLen,
                size_t inPos,
                std::vector<uint8_t>& out) {
  Bits b{in, inLen, inPos};
  int last = 0;
  do {
    last = b.bit();
    if (b.err) return false;
    int type = b.need(2);
    if (b.err) return false;
    if (type == 0) {  // stored：跳到字节边界 + LEN/NLEN
      b.cnt = 0;
      if (b.pos + 4 > inLen) return false;
      unsigned len = in[b.pos] | (static_cast<unsigned>(in[b.pos + 1]) << 8);
      b.pos += 2;
      unsigned nlen = in[b.pos] | (static_cast<unsigned>(in[b.pos + 1]) << 8);
      b.pos += 2;
      if ((len ^ 0xFFFFu) != nlen) return false;
      if (b.pos + len > inLen) return false;
      out.insert(out.end(), in + b.pos, in + b.pos + len);
      b.pos += len;
    } else if (type == 1 || type == 2) {
      Huffman lencode, distcode;
      if (type == 1) {  // fixed
        int16_t lens[288];
        for (int s = 0; s < 144; s++) lens[s] = 8;
        for (int s = 144; s < 256; s++) lens[s] = 9;
        for (int s = 256; s < 280; s++) lens[s] = 7;
        for (int s = 280; s < 288; s++) lens[s] = 8;
        if (!lencode.build(lens, 288)) return false;
        int16_t dlens[30];
        for (int s = 0; s < 30; s++) dlens[s] = 5;
        if (!distcode.build(dlens, 30)) return false;
      } else {  // dynamic
        int hlit = b.need(5) + 257, hdist = b.need(5) + 1,
            hclen = b.need(4) + 4;
        if (b.err || hlit > 286 || hdist > 30) return false;
        int16_t clens[19] = {0};
        for (int i = 0; i < hclen; i++)
          clens[CODELEN_ORDER[i]] = static_cast<int16_t>(b.need(3));
        if (b.err) return false;
        Huffman codelen;
        if (!codelen.build(clens, 19)) return false;
        int16_t lens[320] = {0};
        int idx = 0, total = hlit + hdist;
        while (idx < total) {
          int s = codelen.decode(b);
          if (s < 0) return false;
          if (s < 16) {
            lens[idx++] = static_cast<int16_t>(s);
          } else if (s == 16) {
            if (idx == 0) return false;
            int16_t prev = lens[idx - 1];
            int rep = 3 + b.need(2);
            while (rep-- && idx < total) lens[idx++] = prev;
          } else if (s == 17) {
            int rep = 3 + b.need(3);
            while (rep-- && idx < total) lens[idx++] = 0;
          } else {
            int rep = 11 + b.need(7);
            while (rep-- && idx < total) lens[idx++] = 0;
          }
          if (b.err) return false;
        }
        if (!lencode.build(lens, hlit)) return false;
        if (!distcode.build(lens + hlit, hdist)) return false;
      }
      if (!codesBlock(b, lencode, distcode, out)) return false;
    } else {
      return false;
    }
  } while (!last);
  return true;
}

}  // namespace

uint32_t crc32(const uint8_t* data, size_t len) {
  static uint32_t table[256];
  static bool init = false;
  if (!init) {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++)
        c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
      table[i] = c;
    }
    init = true;
  }
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) c = table[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}

std::optional<std::vector<uint8_t>> gzipInflate(const uint8_t* d, size_t n) {
  if (n < 18) return std::nullopt;  // 头 10 + 尾 8 最小
  if (d[0] != 0x1f || d[1] != 0x8b) return std::nullopt;
  if (d[2] != 8) return std::nullopt;  // CM 必为 deflate
  unsigned flg = d[3];
  size_t p = 10;
  if (flg & 4u) {  // FEXTRA
    if (p + 2 > n) return std::nullopt;
    size_t xlen =
        static_cast<size_t>(d[p]) | (static_cast<size_t>(d[p + 1]) << 8);
    if (p + 2 + xlen > n) return std::nullopt;
    p += 2 + xlen;
  }
  if (flg & 8u) {
    if (p >= n) return std::nullopt;
    while (p < n && d[p]) p++;
    p++;
  }  // FNAME
  if (flg & 16u) {
    if (p >= n) return std::nullopt;
    while (p < n && d[p]) p++;
    p++;
  }  // FCOMMENT
  if (flg & 2u) {
    p += 2;
  }  // FHCRC（不校验内容）
  if (p >= n || n - p < 8) return std::nullopt;
  std::vector<uint8_t> out;
  out.reserve(n * 6);
  if (!inflateRaw(d, n, p, out)) return std::nullopt;
  // trailer（末 8 字节）：CRC32 + ISIZE（LE）
  uint32_t crcStored = static_cast<uint32_t>(d[n - 8]) |
                       (static_cast<uint32_t>(d[n - 7]) << 8) |
                       (static_cast<uint32_t>(d[n - 6]) << 16) |
                       (static_cast<uint32_t>(d[n - 5]) << 24);
  uint32_t isize = static_cast<uint32_t>(d[n - 4]) |
                   (static_cast<uint32_t>(d[n - 3]) << 8) |
                   (static_cast<uint32_t>(d[n - 2]) << 16) |
                   (static_cast<uint32_t>(d[n - 1]) << 24);
  if (static_cast<uint32_t>(out.size()) != isize) return std::nullopt;
  if (crc32(out.data(), out.size()) != crcStored) return std::nullopt;
  return out;
}

std::optional<std::vector<uint8_t>> gunzipFile(const std::string& path) {
  FILE* f = nullptr;
#ifdef _WIN32
  if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return std::nullopt;
#else
  f = fopen(path.c_str(), "rb");
  if (!f) return std::nullopt;
#endif
  std::vector<uint8_t> data;
  uint8_t chunk[65536];
  size_t r;
  while ((r = fread(chunk, 1, sizeof chunk, f)) > 0)
    data.insert(data.end(), chunk, chunk + r);
  bool err = ferror(f) != 0;
  fclose(f);
  if (err) return std::nullopt;
  return gzipInflate(data.data(), data.size());
}

}  // namespace supercharm::engine
