#include "supercharm/core/base64.h"

#include <array>

namespace supercharm {
namespace {

constexpr char kAlphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int decode_char(unsigned char c) {
  if (c >= 'A' && c <= 'Z') {
    return c - 'A';
  }
  if (c >= 'a' && c <= 'z') {
    return c - 'a' + 26;
  }
  if (c >= '0' && c <= '9') {
    return c - '0' + 52;
  }
  if (c == '+') {
    return 62;
  }
  if (c == '/') {
    return 63;
  }
  return -1;
}

}  // namespace

std::string encode_base64(const std::vector<uint8_t>& data) {
  std::string out;
  out.reserve(((data.size() + 2) / 3) * 4);
  std::size_t i = 0;
  while (i + 2 < data.size()) {
    const uint32_t value = (static_cast<uint32_t>(data[i]) << 16) |
                           (static_cast<uint32_t>(data[i + 1]) << 8) |
                           static_cast<uint32_t>(data[i + 2]);
    out.push_back(kAlphabet[(value >> 18) & 0x3F]);
    out.push_back(kAlphabet[(value >> 12) & 0x3F]);
    out.push_back(kAlphabet[(value >> 6) & 0x3F]);
    out.push_back(kAlphabet[value & 0x3F]);
    i += 3;
  }
  const std::size_t remaining = data.size() - i;
  if (remaining == 1) {
    const uint32_t value = static_cast<uint32_t>(data[i]) << 16;
    out.push_back(kAlphabet[(value >> 18) & 0x3F]);
    out.push_back(kAlphabet[(value >> 12) & 0x3F]);
    out.push_back('=');
    out.push_back('=');
  } else if (remaining == 2) {
    const uint32_t value = (static_cast<uint32_t>(data[i]) << 16) |
                           (static_cast<uint32_t>(data[i + 1]) << 8);
    out.push_back(kAlphabet[(value >> 18) & 0x3F]);
    out.push_back(kAlphabet[(value >> 12) & 0x3F]);
    out.push_back(kAlphabet[(value >> 6) & 0x3F]);
    out.push_back('=');
  }
  return out;
}

std::string encode_base64(const std::string& data) {
  return encode_base64(std::vector<uint8_t>(data.begin(), data.end()));
}

std::optional<std::vector<uint8_t>> decode_base64(const std::string& text,
                                                  std::string* error) {
  std::vector<uint8_t> out;
  out.reserve((text.size() / 4) * 3);
  std::array<int, 4> quad{};
  int quad_len = 0;
  int padding = 0;
  for (unsigned char c : text) {
    if (c == ' ' || c == '\r' || c == '\n' || c == '\t') {
      continue;
    }
    if (c == '=') {
      if (quad_len < 2) {
        if (error) {
          *error = "invalid base64 padding at character " +
                   std::to_string(out.size());
        }
        return std::nullopt;
      }
      quad[quad_len++] = 0;
      padding++;
    } else {
      if (padding > 0) {
        if (error) {
          *error = "unexpected base64 character after padding";
        }
        return std::nullopt;
      }
      const int value = decode_char(c);
      if (value < 0) {
        if (error) {
          *error = std::string("invalid base64 character '") +
                   static_cast<char>(c) + "'";
        }
        return std::nullopt;
      }
      quad[quad_len++] = value;
    }
    if (quad_len == 4) {
      const uint32_t value = (static_cast<uint32_t>(quad[0]) << 18) |
                             (static_cast<uint32_t>(quad[1]) << 12) |
                             (static_cast<uint32_t>(quad[2]) << 6) |
                             static_cast<uint32_t>(quad[3]);
      out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
      if (padding < 2) {
        out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
      }
      if (padding < 1) {
        out.push_back(static_cast<uint8_t>(value & 0xFF));
      }
      quad_len = 0;
      if (padding > 0) {
        padding = 0;
      }
    }
  }
  if (quad_len != 0) {
    if (error) {
      *error = "base64 input length is not a multiple of 4 characters";
    }
    return std::nullopt;
  }
  return out;
}

}  // namespace supercharm
