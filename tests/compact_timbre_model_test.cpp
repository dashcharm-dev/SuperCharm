#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "insight/init.h"
#include "supercharm/engine/compact_timbre_model.h"

namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;

void write_u32(std::ofstream& stream, uint32_t value) {
  stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void write_u64(std::ofstream& stream, uint64_t value) {
  stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void write_f32(std::ofstream& stream, float value) {
  stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void write_f64(std::ofstream& stream, double value) {
  stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void write_header(std::ofstream& stream,
                  uint64_t rows,
                  uint64_t cols,
                  uint64_t block_width,
                  uint64_t segments,
                  uint64_t active_bands,
                  const char* dtype_name = "float32") {
  const char magic[8] = {'S', 'C', 'T', 'M', '0', '0', '0', '3'};
  stream.write(magic, sizeof(magic));
  write_u32(stream, 3);
  char dtype[16] = {};
  const size_t dtype_len = std::strlen(dtype_name);
  if (dtype_len >= sizeof(dtype)) {
    throw std::runtime_error("test dtype name is too long");
  }
  std::memcpy(dtype, dtype_name, dtype_len);
  stream.write(dtype, sizeof(dtype));
  write_u64(stream, rows);
  write_u64(stream, cols);
  write_u64(stream, block_width);
  write_u64(stream, segments);
  write_u64(stream, rows / segments);
  write_u64(stream, active_bands);
  write_f64(stream, 80.0);
  write_f64(stream, 0.01);
  write_f64(stream, 0.05);
}

std::filesystem::path synthetic_model_path() {
  const std::filesystem::path path = std::filesystem::temp_directory_path() /
                                     "supercharm_compact_timbre_test.sctm";
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  write_header(stream, 8, 3, 3, 2, 2);
  write_u32(stream, 0);
  write_u32(stream, 2);
  write_f64(stream, 0.0);
  write_f64(stream, 16.0);
  const std::vector<float> c1 = {1.0f, 0.5f, -0.25f, 0.75f};
  const std::vector<float> c2 = {0.0f, 0.25f, 1.0f, -0.5f};
  for (float value : c1) {
    write_f32(stream, value);
  }
  for (float value : c2) {
    write_f32(stream, value);
  }
  return path;
}

double reference_value(const std::vector<double>& phases,
                       const std::vector<double>& weights,
                       double row_mult) {
  constexpr int64_t rows = 8;
  constexpr int64_t cols = 3;
  constexpr int64_t segment_length = 4;
  constexpr double ref_f0 = 80.0;
  const int64_t bands[2] = {0, 2};
  const int64_t cycles[2] = {0, 16};
  const double c1[2][2] = {{1.0, 0.5}, {-0.25, 0.75}};
  const double c2[2][2] = {{0.0, 0.25}, {1.0, -0.5}};
  double acc = 0.0;
  for (size_t s = 0; s < phases.size(); ++s) {
    const double rm = row_mult != 0.0 ? row_mult : 1.0;
    double row_f = std::fmod((phases[s] / kTwoPi) * (rows / ref_f0) * rm,
                             static_cast<double>(rows));
    if (row_f < 0.0) {
      row_f += rows;
    }
    const double lo = std::floor(row_f);
    const double frac = row_f - lo;
    const double hi = lo == rows - 1 ? 0.0 : lo + 1.0;
    const size_t seg_lo = static_cast<size_t>(lo) / segment_length;
    const size_t seg_hi = static_cast<size_t>(hi) / segment_length;
    for (size_t b = 0; b < 2; ++b) {
      const double omega = cycles[b] * kTwoPi / rows;
      const double pred_lo = c1[b][seg_lo] * std::sin(omega * lo) +
                             c2[b][seg_lo] * std::cos(omega * lo);
      const double pred_hi = c1[b][seg_hi] * std::sin(omega * hi) +
                             c2[b][seg_hi] * std::cos(omega * hi);
      acc +=
          (pred_lo + (pred_hi - pred_lo) * frac) * weights[s * cols + bands[b]];
    }
  }
  return acc;
}

void require_close(double actual, double expected, const char* label) {
  if (std::fabs(actual - expected) > 1e-10) {
    throw std::runtime_error(std::string(label) +
                             " mismatch: " + std::to_string(actual) + " vs " +
                             std::to_string(expected));
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    ins::init();
    std::filesystem::path model_path;
    bool remove_after = false;
    if (argc > 1) {
      model_path = argv[1];
    } else {
      model_path = synthetic_model_path();
      remove_after = true;
    }

    const supercharm::engine::CompactTimbreModel model =
        supercharm::engine::CompactTimbreModel::load(model_path.string(),
                                                     ins::CPUPlace());
    const auto& info = model.info();
    if (argc > 1) {
      std::cout << "loaded " << model_path.string() << ": rows=" << info.rows
                << " cols=" << info.cols << " segments=" << info.segments
                << " active_bands=" << info.active_bands
                << " rms_rel=" << info.rms_rel << "\n";
      const size_t probe_count = 9;
      std::vector<double> phases(probe_count);
      for (size_t i = 0; i < probe_count; ++i) {
        phases[i] = -3.0 + 7.3 * static_cast<double>(i);
      }
      std::vector<double> weights(probe_count * static_cast<size_t>(info.cols));
      for (size_t i = 0; i < probe_count; ++i) {
        for (int64_t b = 0; b < info.cols; ++b) {
          weights[i * static_cast<size_t>(info.cols) + static_cast<size_t>(b)] =
              static_cast<double>((i * 37 + static_cast<size_t>(b) * 11) % 97) /
              97.0;
        }
      }
      for (double row_mult : {1.0, 2.0}) {
        const std::vector<double> batch =
            model.sample_at_phases(phases, weights, row_mult);
        double max_scalar_diff = 0.0;
        for (size_t i = 0; i < probe_count; ++i) {
          const double scalar = model.sample_at_phase(
              phases[i],
              weights.data() + i * static_cast<size_t>(info.cols),
              row_mult);
          max_scalar_diff =
              std::max(max_scalar_diff, std::fabs(batch[i] - scalar));
        }
        std::cout << std::setprecision(17) << "row_mult=" << row_mult
                  << " max_scalar_diff=" << max_scalar_diff << " probes=";
        for (double value : batch) {
          std::cout << value << ",";
        }
        std::cout << "\n";
      }
    } else {
      if (info.rows != 8 || info.cols != 3 || info.segments != 2 ||
          info.active_bands != 2) {
        throw std::runtime_error("unexpected synthetic model metadata");
      }
      const std::vector<double> phases = {0.0, 0.5, 2.0, 12.0, 63.0};
      std::vector<double> weights;
      for (size_t i = 0; i < phases.size(); ++i) {
        weights.push_back(0.5 + 0.1 * static_cast<double>(i));
        weights.push_back(100.0);
        weights.push_back(0.25 + 0.05 * static_cast<double>(i));
      }
      for (double row_mult : {1.0, 0.0, 2.0}) {
        const std::vector<double> batch =
            model.sample_at_phases(phases, weights, row_mult);
        for (size_t i = 0; i < phases.size(); ++i) {
          const double scalar = model.sample_at_phase(
              phases[i], weights.data() + i * info.cols, row_mult);
          const std::vector<double> single_phase = {phases[i]};
          const std::vector<double> single_weights(
              weights.begin() + i * info.cols,
              weights.begin() + (i + 1) * info.cols);
          const double expected =
              reference_value(single_phase, single_weights, row_mult);
          require_close(batch[i], expected, "batched");
          require_close(scalar, expected, "scalar");
        }
      }

      const std::filesystem::path bad_dtype_path =
          std::filesystem::temp_directory_path() /
          "supercharm_bad_dtype_test.sctm";
      {
        std::ofstream bad_stream(bad_dtype_path,
                                 std::ios::binary | std::ios::trunc);
        write_header(bad_stream, 8, 3, 3, 2, 2, "float16");
      }
      bool rejected = false;
      try {
        (void)supercharm::engine::CompactTimbreModel::load(
            bad_dtype_path.string(), ins::CPUPlace());
      } catch (const std::runtime_error& error) {
        rejected = true;
        const std::string message = error.what();
        if (message.find("got \"float16\"") == std::string::npos ||
            message.find("supported dtypes: float32, float64") ==
                std::string::npos) {
          throw std::runtime_error("dtype error message is not friendly: " +
                                   message);
        }
      }
      std::filesystem::remove(bad_dtype_path);
      if (!rejected) {
        throw std::runtime_error(
            "unsupported dtype model should have been rejected");
      }
    }

    if (remove_after) {
      std::filesystem::remove(model_path);
    }
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "compact_timbre_model_test failed: " << error.what() << "\n";
    return 1;
  }
}
