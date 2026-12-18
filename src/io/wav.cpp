#include "supercharm/io/wav.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>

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

uint16_t read_u16_le(const std::string& bytes, std::size_t offset) {
  return static_cast<uint16_t>(
      static_cast<unsigned char>(bytes[offset]) |
      (static_cast<uint16_t>(static_cast<unsigned char>(bytes[offset + 1]))
       << 8));
}

uint32_t read_u32_le(const std::string& bytes, std::size_t offset) {
  return static_cast<uint32_t>(static_cast<unsigned char>(bytes[offset])) |
         (static_cast<uint32_t>(static_cast<unsigned char>(bytes[offset + 1]))
          << 8) |
         (static_cast<uint32_t>(static_cast<unsigned char>(bytes[offset + 2]))
          << 16) |
         (static_cast<uint32_t>(static_cast<unsigned char>(bytes[offset + 3]))
          << 24);
}

bool read_wav_impl(const std::string& bytes, WavData* out, std::string* error) {
  if (!out) {
    if (error) {
      *error = "WAV reader received a null output pointer";
    }
    return false;
  }
  out->samples.clear();
  out->sample_rate = 0;
  out->channels = 0;
  if (bytes.size() < 12 || bytes.compare(0, 4, "RIFF") != 0 ||
      bytes.compare(8, 4, "WAVE") != 0) {
    if (error) {
      *error = "invalid WAV data: missing RIFF/WAVE header";
    }
    return false;
  }

  bool have_fmt = false;
  uint16_t format_tag = 0;
  uint16_t channels = 0;
  uint32_t sample_rate = 0;
  uint16_t block_align = 0;
  uint16_t bits_per_sample = 0;
  std::size_t data_offset = 0;
  std::size_t data_size = 0;
  bool have_data = false;

  std::size_t offset = 12;
  while (offset + 8 <= bytes.size()) {
    const std::string chunk_id = bytes.substr(offset, 4);
    const uint32_t chunk_size = read_u32_le(bytes, offset + 4);
    offset += 8;
    const std::size_t available = bytes.size() - offset;
    const std::size_t payload_size =
        std::min<std::size_t>(chunk_size, available);
    if (chunk_id == "fmt ") {
      if (payload_size < 16) {
        if (error) {
          *error = "invalid WAV data: fmt chunk is too short";
        }
        return false;
      }
      format_tag = read_u16_le(bytes, offset);
      channels = read_u16_le(bytes, offset + 2);
      sample_rate = read_u32_le(bytes, offset + 4);
      block_align = read_u16_le(bytes, offset + 12);
      bits_per_sample = read_u16_le(bytes, offset + 14);
      have_fmt = true;
      if (format_tag == 0xFFFE && payload_size >= 40) {
        format_tag = read_u16_le(bytes, offset + 24);
      }
    } else if (chunk_id == "data" && !have_data) {
      data_offset = offset;
      data_size = payload_size;
      have_data = true;
    }
    offset += payload_size + (payload_size & 1U);
  }

  if (!have_fmt || !have_data) {
    if (error) {
      *error = "invalid WAV data: missing fmt or data chunk";
    }
    return false;
  }
  if (format_tag != 1 && format_tag != 3) {
    if (error) {
      *error = "unsupported WAV format tag: got " + std::to_string(format_tag) +
               "; supported formats: 1 (PCM), "
               "3 (IEEE float)";
    }
    return false;
  }
  if (channels == 0) {
    if (error) {
      *error = "invalid WAV data: channel count is 0; expected at least 1";
    }
    return false;
  }
  if (sample_rate == 0) {
    if (error) {
      *error = "invalid WAV data: sample rate is 0; expected a positive rate";
    }
    return false;
  }
  const bool is_float = format_tag == 3;
  const bool valid_bits =
      (!is_float && (bits_per_sample == 8 || bits_per_sample == 16 ||
                     bits_per_sample == 24 || bits_per_sample == 32)) ||
      (is_float && (bits_per_sample == 32 || bits_per_sample == 64));
  if (!valid_bits) {
    if (error) {
      *error = "unsupported WAV sample format: got " +
               std::to_string(bits_per_sample) + "-bit " +
               (is_float ? "IEEE float" : "PCM") +
               "; supported formats: 8/16/24/32-bit PCM and 32/64-bit float";
    }
    return false;
  }
  const std::size_t bytes_per_sample = bits_per_sample / 8;
  const std::size_t expected_align = bytes_per_sample * channels;
  if (block_align != expected_align || block_align == 0) {
    if (error) {
      *error = "invalid WAV data: block_align=" + std::to_string(block_align) +
               " does not match channels=" + std::to_string(channels) +
               " and bits_per_sample=" + std::to_string(bits_per_sample) +
               " (expected " + std::to_string(expected_align) + ")";
    }
    return false;
  }

  const std::size_t frame_size = block_align;
  const std::size_t frame_count = data_size / frame_size;
  out->samples.resize(frame_count);
  out->sample_rate = sample_rate;
  out->channels = channels;
  std::size_t cursor = data_offset;
  for (std::size_t frame = 0; frame < frame_count; ++frame) {
    double sum = 0.0;
    for (uint16_t channel = 0; channel < channels; ++channel) {
      double value = 0.0;
      if (!is_float) {
        switch (bits_per_sample) {
          case 8:
            value =
                (static_cast<int>(static_cast<unsigned char>(bytes[cursor])) -
                 128) /
                128.0;
            break;
          case 16: {
            const int16_t raw = static_cast<int16_t>(
                static_cast<uint16_t>(
                    static_cast<unsigned char>(bytes[cursor])) |
                (static_cast<uint16_t>(
                     static_cast<unsigned char>(bytes[cursor + 1]))
                 << 8));
            value = static_cast<double>(raw) / 32768.0;
            break;
          }
          case 24: {
            int32_t raw = static_cast<int32_t>(
                              static_cast<unsigned char>(bytes[cursor])) |
                          (static_cast<int32_t>(
                               static_cast<unsigned char>(bytes[cursor + 1]))
                           << 8) |
                          (static_cast<int32_t>(
                               static_cast<unsigned char>(bytes[cursor + 2]))
                           << 16);
            if ((raw & 0x800000) != 0) {
              raw |= ~0xFFFFFF;
            }
            value = static_cast<double>(raw) / 8388608.0;
            break;
          }
          case 32: {
            const uint32_t raw =
                static_cast<uint32_t>(
                    static_cast<unsigned char>(bytes[cursor])) |
                (static_cast<uint32_t>(
                     static_cast<unsigned char>(bytes[cursor + 1]))
                 << 8) |
                (static_cast<uint32_t>(
                     static_cast<unsigned char>(bytes[cursor + 2]))
                 << 16) |
                (static_cast<uint32_t>(
                     static_cast<unsigned char>(bytes[cursor + 3]))
                 << 24);
            int32_t signed_raw = 0;
            std::memcpy(&signed_raw, &raw, sizeof(raw));
            value = static_cast<double>(signed_raw) / 2147483648.0;
            break;
          }
          default:
            break;
        }
      } else if (bits_per_sample == 32) {
        uint32_t raw =
            static_cast<uint32_t>(static_cast<unsigned char>(bytes[cursor])) |
            (static_cast<uint32_t>(
                 static_cast<unsigned char>(bytes[cursor + 1]))
             << 8) |
            (static_cast<uint32_t>(
                 static_cast<unsigned char>(bytes[cursor + 2]))
             << 16) |
            (static_cast<uint32_t>(
                 static_cast<unsigned char>(bytes[cursor + 3]))
             << 24);
        float raw_float = 0.0f;
        std::memcpy(&raw_float, &raw, sizeof(raw_float));
        value = static_cast<double>(raw_float);
      } else {
        uint64_t raw = 0;
        for (int byte = 0; byte < 8; ++byte) {
          raw |= static_cast<uint64_t>(static_cast<unsigned char>(
                     bytes[cursor + static_cast<std::size_t>(byte)]))
                 << (byte * 8);
        }
        double raw_double = 0.0;
        std::memcpy(&raw_double, &raw, sizeof(raw_double));
        value = raw_double;
      }
      cursor += bytes_per_sample;
      sum += value;
    }
    out->samples[frame] = sum / static_cast<double>(channels);
  }
  return true;
}

}  // namespace

bool read_wav_bytes(const std::string& bytes,
                    WavData* out,
                    std::string* error) {
  return read_wav_impl(bytes, out, error);
}

bool read_wav_file(const std::string& path, WavData* out, std::string* error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    if (error) {
      *error = "unable to open input WAV file \"" + path +
               "\": file does not exist or is not readable";
    }
    return false;
  }
  std::ostringstream buffer;
  buffer << in.rdbuf();
  if (!in.good() && !in.eof()) {
    if (error) {
      *error = "failed while reading input WAV file \"" + path + "\"";
    }
    return false;
  }
  std::string read_error;
  if (!read_wav_impl(buffer.str(), out, &read_error)) {
    if (error) {
      *error = "invalid WAV file \"" + path + "\": " + read_error;
    }
    return false;
  }
  return true;
}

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
    const int64_t value = std::lround(clamped * 32767.0);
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
