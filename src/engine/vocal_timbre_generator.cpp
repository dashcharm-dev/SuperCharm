#include "supercharm/engine/vocal_timbre_generator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "insight/ops/transpose_upload.h"
#include "supercharm/ops/timbre_ops.h"

namespace supercharm::engine {
namespace {

constexpr int kHarmonics = 50;
constexpr int kParam3 = 4;
constexpr int kRefF0 = 80;
constexpr int kBaseRate = 16000;
constexpr double kStepPi100 = 0.031415926535897934;

int count_breakpoints(double speed_value, double local4c) {
  double v = speed_value * local4c;
  v = v >= 0.0 ? v + 0.5 : v - 0.5;
  int old_count = static_cast<int>(v);
  if (old_count < 1) {
    old_count = 1;
  }
  int count = (kBaseRate - 1 + old_count) / old_count;
  if (count < 1) {
    count = 1;
  }
  if (count > kBaseRate) {
    count = kBaseRate;
  }
  return count;
}

struct HarmonicBinRange {
  int a4 = 3;
  int start = 0;
  int end = 0;
};

HarmonicBinRange harmonic_bin_range(int h) {
  HarmonicBinRange range;
  if (h >= 1 && h <= 11) {
    range.a4 = 12;
    range.start = h * 24 - 12;
    range.end = h * 24 + 11;
  } else if (h == 12) {
    range.a4 = 11;
    range.start = 253;
    range.end = 274;
  } else if (h == 13) {
    range.a4 = 10;
    range.start = 250;
    range.end = 269;
  } else if (h == 14) {
    range.a4 = 9;
    range.start = 243;
    range.end = 260;
  } else if (h == 15) {
    range.a4 = 8;
    range.start = 232;
    range.end = 247;
  } else if (h == 16) {
    range.a4 = 7;
    range.start = 217;
    range.end = 230;
  } else if (h == 17) {
    range.a4 = 6;
    range.start = 198;
    range.end = 209;
  } else if (h == 18) {
    range.a4 = 5;
    range.start = 175;
    range.end = 184;
  } else if (h == 19) {
    range.a4 = 4;
    range.start = 148;
    range.end = 155;
  } else {
    range.a4 = 3;
    range.start = 6 * h - 3;
    range.end = 6 * h + 2;
  }
  return range;
}

int max_used_band() {
  int max_band = 0;
  for (int h = 1; h <= kHarmonics; ++h) {
    const HarmonicBinRange range = harmonic_bin_range(h);
    const int n = range.a4 * kParam3 * 400 - 1;
    const int band = (range.end * 8000) / n;
    if (band > max_band) {
      max_band = band;
    }
  }
  return max_band;
}

std::vector<double> build_waveform(const TimbreCurves& curves,
                                   supercharm::ops::ShapeSampler* sampler,
                                   int h,
                                   uint32_t* rng_state,
                                   const ins::Place& place) {
  const size_t hi = static_cast<size_t>(h);
  const double local4c = kVocalTimbreSampleRate /
                         (static_cast<double>(h) * kVocalTimbreReferenceF0);
  const int count_amp = count_breakpoints(curves.amplitude_speed[hi], local4c);
  sampler->setup(
      {curves.amplitude_random_shape[hi], curves.amplitude[hi], 1.0, 0});
  const std::vector<double> amp_samples =
      sampler->sample_sequence(count_amp, rng_state);
  std::vector<double> amplitude(static_cast<size_t>(kVocalTimbreRows), -1.0);
  for (int i = 0; i < count_amp; ++i) {
    const int64_t index =
        (static_cast<int64_t>(kBaseRate) * static_cast<int64_t>(i) /
         static_cast<int64_t>(count_amp)) *
        kParam3;
    amplitude[static_cast<size_t>(index)] =
        1.0 - amp_samples[static_cast<size_t>(i)];
  }
  supercharm::ops::fill_sentinel_circular(amplitude);

  const int count_freq = count_breakpoints(curves.frequency_speed[hi], local4c);
  sampler->setup({curves.frequency_random_shape[hi],
                  curves.frequency_max[hi],
                  curves.frequency_max_value,
                  1});
  const std::vector<double> freq_samples =
      sampler->sample_sequence(count_freq, rng_state);
  std::vector<double> frequency(static_cast<size_t>(kVocalTimbreRows), -1.0);
  for (int i = 0; i < count_freq; ++i) {
    const int64_t index =
        (static_cast<int64_t>(kBaseRate) * static_cast<int64_t>(i) /
         static_cast<int64_t>(count_freq)) *
        kParam3;
    frequency[static_cast<size_t>(index)] =
        freq_samples[static_cast<size_t>(i)];
  }
  supercharm::ops::fill_sentinel_circular(frequency);
  frequency = supercharm::ops::center_sequence(frequency, place);
  const double step =
      (static_cast<double>(h) * kStepPi100) / static_cast<double>(kParam3);
  return supercharm::ops::synthesize_harmonic_waveform(
      amplitude, frequency, step, place);
}

bool harmonic_hits_bands(const HarmonicBinRange& range,
                         const std::vector<int>& selected_bands) {
  if (selected_bands.empty()) {
    return true;
  }
  const int n = range.a4 * kParam3 * 400 - 1;
  for (int bin = range.start; bin <= range.end; ++bin) {
    const int band = (bin * 8000) / n;
    if (std::binary_search(
            selected_bands.begin(), selected_bands.end(), band)) {
      return true;
    }
  }
  return false;
}

void accumulate_harmonic(const TimbreCurves& curves,
                         supercharm::ops::ShapeSampler* sampler,
                         int h,
                         uint32_t* rng_state,
                         const std::vector<int>& selected_bands,
                         std::vector<double>* band_matrix,
                         const ins::Place& place) {
  const HarmonicBinRange range = harmonic_bin_range(h);
  const std::vector<double> wave =
      build_waveform(curves, sampler, h, rng_state, place);
  if (!harmonic_hits_bands(range, selected_bands)) {
    return;
  }
  const int half_window = 800 * range.a4;
  const int n = range.a4 * kParam3 * 400 - 1;
  // Bin ranges and windows depend only on the harmonic. Publish each CPU
  // table once, including when several voice models are built concurrently.
  struct Spectrum {
    std::once_flag ready;
    supercharm::ops::HarmonicSpectrumTables tables;
  };
  static std::array<Spectrum, kHarmonics> spectra;
  auto& entry = spectra[static_cast<size_t>(h - 1)];
  const auto build = [&] {
    return supercharm::ops::make_harmonic_spectrum_tables(
        n, half_window, range.start, range.end, place);
  };
  supercharm::ops::HarmonicSpectrumTables device_tables;
  if (place.is_cpu()) {
    std::call_once(entry.ready, [&] { entry.tables = build(); });
  } else {
    device_tables = build();
  }
  const auto& tables = place.is_cpu() ? entry.tables : device_tables;
  supercharm::ops::HarmonicSpectrumSpec spec;
  spec.n = n;
  spec.half_window = half_window;
  spec.a4 = range.a4;
  spec.start_bin = range.start;
  spec.end_bin = range.end;
  spec.rows = kVocalTimbreRows;
  supercharm::ops::accumulate_harmonic_bands(
      wave, tables, spec, selected_bands, band_matrix->data());
}

void generate_band_matrix(const TimbreCurves& curves,
                          const std::vector<int>& selected_bands,
                          const ins::Place& place,
                          int used_bands,
                          std::vector<double>* band_matrix) {
  band_matrix->assign(
      static_cast<size_t>(used_bands) * static_cast<size_t>(kVocalTimbreRows),
      0.0);
  supercharm::ops::ShapeSampler sampler(place);
  uint32_t rng_state = 0;
  for (int h = 1; h <= kHarmonics; ++h) {
    accumulate_harmonic(
        curves, &sampler, h, &rng_state, selected_bands, band_matrix, place);
  }
}

std::vector<int> normalize_selected_bands(const std::vector<int>& bands) {
  std::vector<int> selected = bands;
  std::sort(selected.begin(), selected.end());
  selected.erase(std::unique(selected.begin(), selected.end()), selected.end());
  for (int band : selected) {
    if (band < 0 || band >= kVocalTimbreBands) {
      throw std::invalid_argument("selected timbre band index out of range: " +
                                  std::to_string(band));
    }
  }
  return selected;
}

}  // namespace

ins::Array generate_vocal_timbre_array(const TimbreCurves& curves,
                                       const ins::Place& place,
                                       ComputeDtype dtype) {
  const int used_bands = max_used_band() + 1;
  std::vector<double> band_matrix;
  generate_band_matrix(curves, {}, ins::CPUPlace(), used_bands, &band_matrix);
  if (dtype == ComputeDtype::F32) {
    std::vector<float> matrix_f32(band_matrix.size());
    std::transform(band_matrix.begin(),
                   band_matrix.end(),
                   matrix_f32.begin(),
                   [](double value) { return static_cast<float>(value); });
    return ins::transpose_upload(
        matrix_f32, used_bands, kVocalTimbreRows, place);
  }
  return ins::transpose_upload(
      band_matrix, used_bands, kVocalTimbreRows, place);
}

std::vector<double> generate_vocal_timbre_matrix(const TimbreCurves& curves) {
  const int used_bands = max_used_band() + 1;
  std::vector<double> band_matrix;
  generate_band_matrix(curves, {}, ins::CPUPlace(), used_bands, &band_matrix);
  return supercharm::ops::transpose_band_matrix(
      band_matrix.data(),
      used_bands,
      static_cast<int>(kVocalTimbreRows),
      static_cast<int>(kVocalTimbreBands),
      ins::CPUPlace());
}

std::vector<VocalTimbreBandColumn> generate_vocal_timbre_band_columns(
    const TimbreCurves& curves,
    const std::vector<int>& bands,
    const ins::Place& place) {
  const std::vector<int> selected = normalize_selected_bands(bands);
  const int used_bands = max_used_band() + 1;
  std::vector<double> band_matrix;
  generate_band_matrix(curves, selected, place, used_bands, &band_matrix);
  std::vector<VocalTimbreBandColumn> columns;
  columns.reserve(selected.size());
  for (int band : selected) {
    VocalTimbreBandColumn column;
    column.band = band;
    const double* start =
        band_matrix.data() +
        static_cast<size_t>(band) * static_cast<size_t>(kVocalTimbreRows);
    column.values.assign(start, start + kVocalTimbreRows);
    columns.push_back(std::move(column));
  }
  return columns;
}

}  // namespace supercharm::engine
