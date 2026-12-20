#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace supercharm::ops::timbre_ops_cpu {

double shape_integral_sum(double shape, int steps);

void make_spectrum_tables(int n,
                          int half_window,
                          int start_bin,
                          int end_bin,
                          double* hann,
                          double* cos_table,
                          double* sin_table);

std::vector<double> sample_shape_sequence(double shape,
                                          double norm,
                                          double scale,
                                          int sign_flag,
                                          int count,
                                          uint32_t* rng_state);

void fill_sentinel_circular(double* values, size_t count);

void transpose_band_matrix(const double* band_matrix,
                           int used_bands,
                           int rows,
                           int bands,
                           double* row_major);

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
                               double* band_matrix);

std::vector<double> evaluate_natural_cubic_spline(const double* xs,
                                                  const double* ys,
                                                  int count,
                                                  const double* queries,
                                                  int query_count);

void accumulate_fricative_bands(const double* phases,
                                const double* normalized_amplitudes,
                                const int32_t* bands,
                                int bin_count,
                                int rows,
                                int cols,
                                double* band_matrix);

}  // namespace supercharm::ops::timbre_ops_cpu
