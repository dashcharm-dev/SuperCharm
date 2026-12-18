// engine/inflate.h —— ④b 第 8a 批：gzip 解压（RFC1952 容器 + RFC1951 deflate）
//
// 发行自含最小实现（不引第三方）：gzip 头解析（FEXTRA/FNAME/FCOMMENT/FHCRC
// 跳过）→ puff 式
//   Huffman 解码（fixed/dynamic/stored 三种块）→ CRC32 + ISIZE 校验。
// 判据：解压字节与 Node zlib.gunzipSync 逐字节一致（size + crc32
// 全等即碰撞概率可忽略）。
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace supercharm::engine {

// 原始字节 gzip 解压（头部/CRC32/ISIZE 任一不符 → nullopt）
std::optional<std::vector<uint8_t>> gzipInflate(const uint8_t* data,
                                                size_t len);
// 文件版（读整个文件后 gzipInflate）
std::optional<std::vector<uint8_t>> gunzipFile(const std::string& path);
// 标准 CRC32（poly 0xEDB88320，供解压校验与对拍摘要）
uint32_t crc32(const uint8_t* data, size_t len);

}  // namespace supercharm::engine
