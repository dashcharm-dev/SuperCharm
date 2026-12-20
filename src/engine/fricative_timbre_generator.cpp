#include "supercharm/engine/fricative_timbre_generator.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "supercharm/engine/json.h"
#include "supercharm/ops/timbre_ops.h"

namespace supercharm::engine {
namespace {

std::string join_path(const std::string& directory, const std::string& name) {
  if (directory.empty()) {
    return name;
  }
  return (std::filesystem::path(directory) / name).string();
}

bool is_absolute_path(const std::string& path) {
  return std::filesystem::path(path).is_absolute();
}

std::vector<unsigned char> read_binary_file(const std::string& path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    throw std::runtime_error("unable to open clear-fricative source file: " +
                             path);
  }
  const std::vector<unsigned char> data(
      (std::istreambuf_iterator<char>(stream)),
      std::istreambuf_iterator<char>());
  if (stream.bad()) {
    throw std::runtime_error(
        "failed while reading clear-fricative source file: " + path);
  }
  return data;
}

class ByteReader {
 public:
  ByteReader(const std::vector<unsigned char>& data, std::string path)
      : data_(data), path_(std::move(path)) {}

  uint32_t u32_be(const char* field) {
    require(4, field);
    const uint32_t value = (static_cast<uint32_t>(data_[offset_]) << 24) |
                           (static_cast<uint32_t>(data_[offset_ + 1]) << 16) |
                           (static_cast<uint32_t>(data_[offset_ + 2]) << 8) |
                           static_cast<uint32_t>(data_[offset_ + 3]);
    offset_ += 4;
    return value;
  }

  double f64_le(const char* field) {
    require(8, field);
    uint64_t bits = 0;
    for (size_t i = 0; i < 8; ++i) {
      bits |= static_cast<uint64_t>(data_[offset_ + i]) << (8 * i);
    }
    offset_ += 8;
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
  }

  void skip(size_t bytes, const char* field) {
    require(bytes, field);
    offset_ += bytes;
  }

  size_t remaining() const { return data_.size() - offset_; }

 private:
  void require(size_t bytes, const char* field) const {
    if (bytes > data_.size() - offset_) {
      throw std::runtime_error(
          "clear-fricative source is truncated while reading " +
          std::string(field) + ": " + path_);
    }
  }

  const std::vector<unsigned char>& data_;
  std::string path_;
  size_t offset_ = 0;
};

}  // namespace

FricativeSourceData load_fricative_source(const std::string& path) {
  const std::vector<unsigned char> data = read_binary_file(path);
  ByteReader reader(data, path);

  const uint32_t name_units = reader.u32_be("source name length");
  if (name_units > (std::numeric_limits<size_t>::max() / 4)) {
    throw std::runtime_error(
        "invalid clear-fricative source name length: got " +
        std::to_string(name_units) +
        " UTF-32 units; value is too large: " + path);
  }
  reader.skip(static_cast<size_t>(name_units) * 4, "source name characters");

  const uint32_t sample_rate_u = reader.u32_be("sample rate");
  const uint32_t rows_u = reader.u32_be("row count");
  if (sample_rate_u == 0 ||
      sample_rate_u > static_cast<uint32_t>(std::numeric_limits<int>::max())) {
    throw std::runtime_error(
        "invalid clear-fricative source sample rate: got " +
        std::to_string(sample_rate_u) +
        "; expected a positive integer no greater than " +
        std::to_string(std::numeric_limits<int>::max()) + ": " + path);
  }
  if (rows_u == 0) {
    throw std::runtime_error(
        "invalid clear-fricative source row count: got 0; expected a positive "
        "count: " +
        path);
  }
  FricativeSourceData source;
  source.sample_rate = static_cast<int>(sample_rate_u);
  source.rows = static_cast<int64_t>(rows_u);

  reader.skip(static_cast<size_t>(source.rows) * sizeof(double),
              "source waveform");

  const uint32_t bin_count = reader.u32_be("DFT bin count");
  if (bin_count == 0) {
    throw std::runtime_error(
        "invalid clear-fricative source DFT bin count: got 0; expected a "
        "positive count: " +
        path);
  }
  source.phases.resize(bin_count);
  source.amplitudes.resize(bin_count);
  for (uint32_t i = 0; i < bin_count; ++i) {
    const double phase = reader.f64_le("DFT phase");
    const double amplitude = reader.f64_le("DFT amplitude");
    if (!std::isfinite(phase) || !std::isfinite(amplitude)) {
      throw std::runtime_error(
          "invalid clear-fricative source DFT pair at index " +
          std::to_string(i) + ": expected finite phase and amplitude: " + path);
    }
    source.phases[i] = phase;
    source.amplitudes[i] = amplitude;
  }

  const uint32_t control_count = reader.u32_be("envelope control count");
  if (control_count < 2) {
    throw std::runtime_error(
        "invalid clear-fricative source envelope control count: got " +
        std::to_string(control_count) + "; expected at least 2: " + path);
  }
  source.envelope_frequencies.resize(control_count);
  source.envelope_amplitudes.resize(control_count);
  for (uint32_t i = 0; i < control_count; ++i) {
    const double frequency = reader.f64_le("envelope frequency");
    const double amplitude = reader.f64_le("envelope amplitude");
    if (!std::isfinite(frequency) || !std::isfinite(amplitude)) {
      throw std::runtime_error(
          "invalid clear-fricative source envelope control point at index " +
          std::to_string(i) +
          ": expected finite frequency and amplitude: " + path);
    }
    if (i > 0 && !(frequency > source.envelope_frequencies[i - 1])) {
      throw std::runtime_error(
          "invalid clear-fricative source envelope control frequencies: "
          "expected strictly increasing frequencies, but control point " +
          std::to_string(i) + " has " + std::to_string(frequency) +
          " Hz; previous control point " + std::to_string(i - 1) + " has " +
          std::to_string(source.envelope_frequencies[i - 1]) + " Hz: " + path);
    }
    source.envelope_frequencies[i] = frequency;
    source.envelope_amplitudes[i] = amplitude;
  }
  if (reader.remaining() != 0) {
    throw std::runtime_error(
        "invalid clear-fricative source: unexpected trailing data of " +
        std::to_string(reader.remaining()) + " bytes: " + path);
  }
  return source;
}

std::vector<double> generate_fricative_timbre_matrix(
    const FricativeSourceData& source) {
  if (source.sample_rate <= 0) {
    throw std::invalid_argument(
        "invalid clear-fricative source sample rate: got " +
        std::to_string(source.sample_rate) + "; expected a positive integer");
  }
  if (source.rows <= 0) {
    throw std::invalid_argument(
        "invalid clear-fricative source row count: got " +
        std::to_string(source.rows) + "; expected a positive count");
  }
  if (source.phases.size() != source.amplitudes.size()) {
    throw std::invalid_argument(
        "invalid clear-fricative source spectral data: phases=" +
        std::to_string(source.phases.size()) + ", amplitudes=" +
        std::to_string(source.amplitudes.size()) + "; expected equal lengths");
  }
  if (source.envelope_frequencies.size() != source.envelope_amplitudes.size() ||
      source.envelope_frequencies.size() < 2) {
    throw std::invalid_argument(
        "invalid clear-fricative source envelope: frequencies=" +
        std::to_string(source.envelope_frequencies.size()) +
        ", amplitudes=" + std::to_string(source.envelope_amplitudes.size()) +
        "; expected equal lengths of at least 2");
  }
  for (size_t i = 1; i < source.envelope_frequencies.size(); ++i) {
    if (!(source.envelope_frequencies[i] >
          source.envelope_frequencies[i - 1])) {
      throw std::invalid_argument(
          "invalid clear-fricative source envelope frequencies: control "
          "point " +
          std::to_string(i) + " is not strictly greater than control point " +
          std::to_string(i - 1));
    }
  }

  const size_t bin_count = source.phases.size();
  std::vector<double> bin_frequencies(bin_count);
  std::vector<int32_t> bands(bin_count);
  const double frequency_scale = static_cast<double>(source.sample_rate) /
                                 static_cast<double>(source.rows);
  for (size_t i = 0; i < bin_count; ++i) {
    const double frequency = static_cast<double>(i + 1) * frequency_scale;
    bin_frequencies[i] = frequency;
    double band = std::floor(frequency / kFricativeBandWidthHz);
    if (band < 0.0) {
      band = 0.0;
    } else if (band >= static_cast<double>(kFricativeTimbreBands)) {
      band = static_cast<double>(kFricativeTimbreBands - 1);
    }
    bands[i] = static_cast<int32_t>(band);
  }

  const std::vector<double> normalized =
      supercharm::ops::normalize_fricative_amplitudes(
          bin_frequencies,
          source.amplitudes,
          source.envelope_frequencies,
          source.envelope_amplitudes,
          ins::CPUPlace());

  const size_t rows = static_cast<size_t>(source.rows);
  const size_t cols = static_cast<size_t>(kFricativeTimbreBands);
  std::vector<double> band_matrix(cols * rows, 0.0);
  supercharm::ops::accumulate_fricative_bands(source.phases,
                                              normalized,
                                              bands,
                                              static_cast<int>(rows),
                                              static_cast<int>(cols),
                                              band_matrix.data());
  return supercharm::ops::transpose_band_matrix(band_matrix.data(),
                                                static_cast<int>(cols),
                                                static_cast<int>(rows),
                                                static_cast<int>(cols),
                                                ins::CPUPlace());
}

std::vector<double> generate_fricative_timbre_matrix(
    const std::string& source_path) {
  return generate_fricative_timbre_matrix(load_fricative_source(source_path));
}

std::string resolve_fricative_source_path(const std::string& voicebank_dir) {
  const std::string default_path =
      join_path(voicebank_dir, "unfiltered-clear-fricative.bin");
  const std::string manifest_path = join_path(voicebank_dir, "voicebank.json");
  std::ifstream stream(manifest_path, std::ios::binary);
  if (!stream) {
    return default_path;
  }
  const std::string text((std::istreambuf_iterator<char>(stream)),
                         std::istreambuf_iterator<char>());
  bool ok = false;
  const Jv root = JParser::parse(text, ok);
  if (!ok || root.t != Jv::OBJ) {
    throw std::runtime_error("invalid voicebank manifest \"" + manifest_path +
                             "\": expected a JSON object");
  }
  const Jv* field = root.get("fricativeSource");
  if (!field) {
    return default_path;
  }
  if (field->t != Jv::STR || field->s.empty()) {
    throw std::runtime_error("invalid voicebank manifest \"" + manifest_path +
                             "\": field \"fricativeSource\" must be a "
                             "non-empty string");
  }
  return is_absolute_path(field->s) ? field->s
                                    : join_path(voicebank_dir, field->s);
}

}  // namespace supercharm::engine
