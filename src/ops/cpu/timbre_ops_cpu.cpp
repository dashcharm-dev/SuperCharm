#include "cpu/timbre_ops_cpu.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace supercharm::ops::timbre_ops_cpu {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

class MsvcRand {
 public:
  explicit MsvcRand(uint32_t* state) : state_(state) {}

  uint32_t next() {
    *state_ = *state_ * 214013U + 2531011U;
    return (*state_ >> 16) & 0x7fffU;
  }

  uint32_t u32() {
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
      value = (value << 8) | (next() & 0xffU);
    }
    return value;
  }

 private:
  uint32_t* state_;
};

double shape_fn(double shape, double x, double norm, double scale) {
  const double denom = norm * scale;
  double r = std::fabs(x) / denom;
  if (!(r < 1.0 || std::isnan(r))) {
    return 0.0;
  }
  r *= kPi;
  if (shape < -0.5) {
    const double exponent = -1.0 - 4.0 * shape;
    return std::pow(std::sin(r), exponent);
  }
  if (shape < 0.0) {
    const double a = 2.0 * shape + 1.0;
    return a + (1.0 - a) * std::sin(r);
  }
  if (shape < 0.5) {
    return (1.0 - 2.0 * shape) + 2.0 * shape * std::cos(r * 0.5);
  }
  return std::pow(std::cos(r * 0.5), 4.0 * shape - 1.0);
}

bool contains_band(const int* selected_bands, int selected_count, int band) {
  if (selected_bands == nullptr || selected_count == 0) {
    return true;
  }
  return std::binary_search(
      selected_bands, selected_bands + selected_count, band);
}

int wrap_row(int row, int rows) {
  int idx = row % rows;
  if (idx < 0) {
    idx += rows;
  }
  return idx;
}

}  // namespace

void transpose_band_matrix(const double* band_matrix,
                           int used_bands,
                           int rows,
                           int bands,
                           double* row_major) {
  constexpr int kTile = 32;
  for (int band_start = 0; band_start < used_bands; band_start += kTile) {
    const int band_end = std::min(band_start + kTile, used_bands);
    for (int row_start = 0; row_start < rows; row_start += kTile) {
      const int row_end = std::min(row_start + kTile, rows);
      for (int band = band_start; band < band_end; ++band) {
        const double* column =
            band_matrix + static_cast<size_t>(band) * static_cast<size_t>(rows);
        for (int row = row_start; row < row_end; ++row) {
          row_major[static_cast<size_t>(row) * static_cast<size_t>(bands) +
                    static_cast<size_t>(band)] = column[row];
        }
      }
    }
  }
  if (used_bands < bands) {
    for (int row = 0; row < rows; ++row) {
      double* dst =
          row_major + static_cast<size_t>(row) * static_cast<size_t>(bands);
      std::fill(dst + used_bands, dst + bands, 0.0);
    }
  }
}

double shape_integral_sum(double shape, int steps) {
  double sum = 0.0;
  const double step = 1.0 / static_cast<double>(steps);
  for (int i = 0; i < steps; ++i) {
    const double x = (static_cast<double>(i) + 0.5) * step;
    sum += shape_fn(shape, x, 1.0, 1.0) * step;
  }
  return sum;
}

void make_spectrum_tables(int n,
                          int half_window,
                          int start_bin,
                          int end_bin,
                          double* hann,
                          double* cos_table,
                          double* sin_table) {
  for (int k = 0; k < n; ++k) {
    const double dist = static_cast<double>(std::abs(k - (half_window - 1)));
    hann[k] =
        0.5 * (1.0 + std::cos((kPi * dist) / static_cast<double>(half_window)));
  }
  const int bin_count = end_bin - start_bin + 1;
  for (int bi = 0; bi < bin_count; ++bi) {
    const int bin = start_bin + bi;
    double* cos_row =
        cos_table + static_cast<size_t>(bi) * static_cast<size_t>(n);
    double* sin_row =
        sin_table + static_cast<size_t>(bi) * static_cast<size_t>(n);
    for (int k = 0; k < n; ++k) {
      const double angle =
          ((static_cast<double>(k) / static_cast<double>(n)) * kTwoPi) *
          static_cast<double>(bin);
      cos_row[k] = std::cos(angle);
      sin_row[k] = std::sin(angle);
    }
  }
}

std::vector<double> sample_shape_sequence(double shape,
                                          double norm,
                                          double scale,
                                          int sign_flag,
                                          int count,
                                          uint32_t* rng_state) {
  std::vector<double> samples(static_cast<size_t>(std::max(0, count)));
  if (count <= 0) {
    return samples;
  }
  MsvcRand rand(rng_state);
  const double range = norm * scale;
  for (int i = 0; i < count; ++i) {
    double value = 0.0;
    for (;;) {
      const uint32_t u1 = rand.u32();
      value = (static_cast<double>(u1) / 4294967295.0) * range;
      const double density = shape_fn(shape, value, norm, scale);
      const uint32_t u2 = rand.u32();
      if (!((static_cast<double>(u2) / 4294967295.0) > density)) {
        break;
      }
    }
    if (sign_flag != 0) {
      const uint32_t u3 = rand.u32();
      if ((u3 & 8U) != 0U) {
        value = -value;
      }
    }
    samples[static_cast<size_t>(i)] = value;
  }
  return samples;
}

void fill_sentinel_circular(double* values, size_t count) {
  const int len = static_cast<int>(count);
  constexpr double kSentinel = -1.0;
  int first = 0;
  while (first < len && values[first] == kSentinel) {
    ++first;
  }
  if (first >= len) {
    return;
  }
  int cur = 0;
  do {
    int left = cur;
    while (left < len && values[left] == kSentinel) {
      ++left;
      if (left >= len) {
        return;
      }
    }
    const int next_start = left + 1;
    int right = next_start;
    while (right - len < len && values[right % len] == kSentinel) {
      ++right;
    }
    const int right_mod = right % len;
    const double v1 = values[left];
    const double v2 = values[right_mod];
    if (right < len) {
      for (int i = next_start; i < right; ++i) {
        values[i] = ((static_cast<double>(i - left)) * (v2 - v1)) /
                        static_cast<double>(right - left) +
                    v1;
      }
    } else {
      for (int i = next_start; i < len; ++i) {
        values[i] = ((static_cast<double>(i - left)) * (v2 - v1)) /
                        static_cast<double>(right - left) +
                    v1;
      }
      const int wrap_count = right - len;
      for (int j = 0; j < wrap_count; ++j) {
        values[j] = ((static_cast<double>(j - (left - len))) * (v2 - v1)) /
                        static_cast<double>(wrap_count - (left - len)) +
                    v1;
      }
    }
    cur = right;
  } while (cur < len);
}

void accumulate_harmonic_bands(const double* wave,
                               const double* hann,
                               const double* cos_table,
                               const double* sin_table,
                               int n,
                               int half_window,
                               int a4,
                               int start_bin,
                               int end_bin,
                               int rows,
                               const int* selected_bands,
                               int selected_count,
                               double* band_matrix) {
  const int i_var10 = 4 * 200;
  const int i_var13 = half_window;
  const double d_var20 = 1.0 / (static_cast<double>(n) * 0.5);
  const int bin_count = end_bin - start_bin + 1;
  const int first_band = (start_bin * 8000) / n;
  const int last_band = (end_bin * 8000) / n;
  std::vector<int> first_bin(static_cast<size_t>(last_band - first_band + 1),
                             -1);
  std::vector<int> last_bin(first_bin.size(), -1);
  for (int bi = 0; bi < bin_count; ++bi) {
    const int band = ((start_bin + bi) * 8000) / n;
    const size_t band_index = static_cast<size_t>(band - first_band);
    if (first_bin[band_index] < 0) {
      first_bin[band_index] = bi;
    }
    last_bin[band_index] = bi;
  }
#pragma omp parallel for schedule(dynamic, 1)
  for (int band = first_band; band <= last_band; ++band) {
    if (!contains_band(selected_bands, selected_count, band)) {
      continue;
    }
    const size_t band_index = static_cast<size_t>(band - first_band);
    const int first_bi = first_bin[band_index];
    const int last_bi = last_bin[band_index];
    if (first_bi < 0) {
      continue;
    }
    double* band_column =
        band_matrix + static_cast<size_t>(band) * static_cast<size_t>(rows);
    for (int block = 0; block < 80; ++block) {
      const int center = i_var10 / 2 + block * i_var10;
      const int row_start = center - i_var13 + 1;
      for (int bi = first_bi; bi <= last_bi; ++bi) {
        const size_t base = static_cast<size_t>(bi) * static_cast<size_t>(n);
        const double* cos_row = cos_table + base;
        const double* sin_row = sin_table + base;
        double real = 0.0;
        double imag = 0.0;
        // Split circular windows into linear spans. Each dot keeps the
        // original summation order and the inner loops need no wrap test.
        const int start = wrap_row(row_start, rows);
        int offset = start;
        for (int k = 0; k < n;) {
          const int length = std::min(n - k, rows - offset);
          for (int j = 0; j < length; ++j) {
            const double sample = hann[k + j] * wave[offset + j];
            real += sample * cos_row[k + j];
            imag += sample * sin_row[k + j];
          }
          k += length;
          offset = 0;
        }
        const double mag = std::sqrt(real * real + imag * imag);
        double phase = 0.0;
        if (mag != 0.0) {
          phase = std::acos(real / mag);
          if (imag < 0.0) {
            phase = kTwoPi - phase;
          }
        }
        const double amp_factor = (d_var20 * mag) / static_cast<double>(a4);
        if (amp_factor == 0.0) {
          continue;
        }
        const double cos_phase = std::cos(phase);
        const double sin_phase = std::sin(phase);
        offset = start;
        for (int k = 0; k < n;) {
          const int length = std::min(n - k, rows - offset);
          for (int j = 0; j < length; ++j) {
            const double angle =
                cos_phase * cos_row[k + j] + sin_phase * sin_row[k + j];
            band_column[offset + j] += angle * amp_factor;
          }
          k += length;
          offset = 0;
        }
      }
    }
  }
}

std::vector<double> evaluate_natural_cubic_spline(const double* xs,
                                                  const double* ys,
                                                  int count,
                                                  const double* queries,
                                                  int query_count) {
  std::vector<double> y2(static_cast<size_t>(count), 0.0);
  std::vector<double> u(static_cast<size_t>(count), 0.0);
  for (int i = 1; i < count - 1; ++i) {
    const double h0 = xs[i] - xs[i - 1];
    const double h1 = xs[i + 1] - xs[i];
    const double sig = h0 / (xs[i + 1] - xs[i - 1]);
    const double p = sig * y2[static_cast<size_t>(i - 1)] + 2.0;
    y2[static_cast<size_t>(i)] = (sig - 1.0) / p;
    const double slope_i = (ys[i + 1] - ys[i]) / h1;
    const double slope_im1 = (ys[i] - ys[i - 1]) / h0;
    u[static_cast<size_t>(i)] =
        (6.0 * (slope_i - slope_im1) / (xs[i + 1] - xs[i - 1]) -
         sig * u[static_cast<size_t>(i - 1)]) /
        p;
  }
  y2[static_cast<size_t>(count - 1)] = 0.0;
  for (int k = count - 2; k >= 0; --k) {
    y2[static_cast<size_t>(k)] =
        y2[static_cast<size_t>(k)] * y2[static_cast<size_t>(k + 1)] +
        u[static_cast<size_t>(k)];
  }

  std::vector<double> result(static_cast<size_t>(query_count));
  for (int qi = 0; qi < query_count; ++qi) {
    const double x = queries[qi];
    int klo = 0;
    int khi = count - 1;
    while (khi - klo > 1) {
      const int k = (khi + klo) >> 1;
      if (xs[k] > x) {
        khi = k;
      } else {
        klo = k;
      }
    }
    const double h = xs[khi] - xs[klo];
    const double a = (xs[khi] - x) / h;
    const double b = (x - xs[klo]) / h;
    result[static_cast<size_t>(qi)] =
        a * ys[klo] + b * ys[khi] +
        ((a * a * a - a) * y2[static_cast<size_t>(klo)] +
         (b * b * b - b) * y2[static_cast<size_t>(khi)]) *
            h * h / 6.0;
  }
  return result;
}

void accumulate_fricative_bands(const double* phases,
                                const double* normalized_amplitudes,
                                const int32_t* bands,
                                int bin_count,
                                int rows,
                                int cols,
                                double* band_matrix) {
  if (bin_count <= 0 || rows <= 0 || cols <= 0) {
    return;
  }
  const double omega_step = kTwoPi / static_cast<double>(rows);
  for (int i = 0; i < bin_count; ++i) {
    const int band = bands[i];
    if (band < 0 || band >= cols) {
      continue;
    }
    const double amplitude = normalized_amplitudes[i];
    if (amplitude == 0.0) {
      continue;
    }
    double* column =
        band_matrix + static_cast<size_t>(band) * static_cast<size_t>(rows);
    const double theta = omega_step * static_cast<double>(i + 1);
    const double start_angle = -phases[i];
    double cos_value = std::cos(start_angle);
    double sin_value = std::sin(start_angle);
    const double cos_step = std::cos(theta);
    const double sin_step = std::sin(theta);
    for (int r = 0; r < rows; ++r) {
      column[r] += amplitude * cos_value;
      const double next_cos = cos_value * cos_step - sin_value * sin_step;
      sin_value = sin_value * cos_step + cos_value * sin_step;
      cos_value = next_cos;
    }
  }
}

}  // namespace supercharm::ops::timbre_ops_cpu
