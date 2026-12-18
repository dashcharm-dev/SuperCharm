#pragma once

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

namespace supercharm::io {

struct WavData {
  std::vector<double> samples;
  uint32_t sample_rate = 0;
  uint16_t channels = 0;
};

bool read_wav_file(const std::string& path,
                   WavData* out,
                   std::string* error = nullptr);

bool read_wav_bytes(const std::string& bytes,
                    WavData* out,
                    std::string* error = nullptr);

bool write_wav_mono16(const std::string& path,
                      const std::vector<double>& samples,
                      uint32_t sample_rate,
                      std::string* error = nullptr);

bool write_wav_mono16(std::ostream& out,
                      const std::vector<double>& samples,
                      uint32_t sample_rate,
                      std::string* error = nullptr);

}  // namespace supercharm::io
