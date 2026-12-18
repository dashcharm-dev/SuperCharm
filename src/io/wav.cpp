#include "supercharm/io/wav.h"

#include <cmath>
#include <fstream>
#include <limits>

namespace supercharm::io {
namespace {

void write_u16(std::ostream& out, uint16_t value) {
  const char bytes[2] = {static_cast<char>(value & 0xFF),
                         static_cast<char>((value >> 8) & 0xFF)};
  out.write(bytes, sizeof(bytes));
}

void write_u32(std::ostream& out, uint32_t value) {
  const char bytes[4] = {static_cast<char>(value & 0xFF),
                         static_cast<char>((value >> 8) & 0xFF),
                         static_cast<char>((value >> 16) & 0xFF),
                         static_cast<char>((value >> 24) & 0xFF)};
  out.write(bytes, sizeof(bytes));
}

}  // namespace

bool write_wav_mono16(std::ostream& out,
                      const std::vector<double>& samples,
                      uint32_t sample_rate,
                      std::string* error) {
  const uint64_t data_bytes = static_cast<uint64_t>(samples.size()) * 2;
  if (data_bytes + 36 > std::numeric_limits<uint32_t>::max()) {
    if (error) {
      *error = "WAV output is too large: got " +
               std::to_string(samples.size()) +
               " samples; maximum supported size is 4 GiB";
    }
    return false;
  }
  const uint32_t data_size = static_cast<uint32_t>(data_bytes);
  const uint32_t riff_size = data_size + 36;
  out.write("RIFF", 4);
  write_u32(out, riff_size);
  out.write("WAVE", 4);
  out.write("fmt ", 4);
  write_u32(out, 16);
  write_u16(out, 1);
  write_u16(out, 1);
  write_u32(out, sample_rate);
  write_u32(out, sample_rate * 2);
  write_u16(out, 2);
  write_u16(out, 16);
  out.write("data", 4);
  write_u32(out, data_size);
  for (double sample : samples) {
    double clamped = std::isfinite(sample) ? sample : 0.0;
    clamped = clamped < -1.0 ? -1.0 : (clamped > 1.0 ? 1.0 : clamped);
    const long value = std::lround(clamped * 32767.0);
    write_u16(out, static_cast<uint16_t>(static_cast<int16_t>(value)));
  }
  if (!out) {
    if (error) {
      *error = "failed while writing WAV data";
    }
    return false;
  }
  return true;
}

bool write_wav_mono16(const std::string& path,
                      const std::vector<double>& samples,
                      uint32_t sample_rate,
                      std::string* error) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    if (error) {
      *error = "unable to open output WAV file: " + path;
    }
    return false;
  }
  if (!write_wav_mono16(out, samples, sample_rate, error)) {
    return false;
  }
  out.close();
  if (!out) {
    if (error) {
      *error = "failed to flush output WAV file: " + path;
    }
    return false;
  }
  return true;
}

}  // namespace supercharm::io
