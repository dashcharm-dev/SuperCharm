#pragma once

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

namespace supercharm::io {

bool write_wav_mono16(const std::string& path,
                      const std::vector<double>& samples,
                      uint32_t sample_rate,
                      std::string* error = nullptr);

bool write_wav_mono16(std::ostream& out,
                      const std::vector<double>& samples,
                      uint32_t sample_rate,
                      std::string* error = nullptr);

}  // namespace supercharm::io
