#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace supercharm {

std::string encode_base64(const std::vector<uint8_t>& data);
std::string encode_base64(const std::string& data);

std::optional<std::vector<uint8_t>> decode_base64(const std::string& text,
                                                  std::string* error = nullptr);

}  // namespace supercharm
