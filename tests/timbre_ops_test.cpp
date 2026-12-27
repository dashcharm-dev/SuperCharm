#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "insight/init.h"
#include "supercharm/engine/envelope.h"
#include "supercharm/engine/primitives.h"
#include "supercharm/engine/spectral_parameters.h"
#include "supercharm/ops/timbre_ops.h"
#include "tests/insight_test_runtime.h"

namespace {

using supercharm::test_support::ensure_insight_initialized;

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

}  // namespace

TEST(EnvelopeTest, SmoothingPreservesWindowOrderAtEdgesAndAcrossGroups) {
  for (size_t n = 1; n <= 64; ++n) {
    std::vector<double> input(n);
    for (size_t i = 0; i < n; ++i) {
      input[i] = i % 5 == 0 ? 1e16 : (i % 5 == 2 ? -1e16 : 1.25);
    }
    for (int radius : {0, 2, 7, 12}) {
      auto actual = input;
      supercharm::engine::smoothInPlace(actual.data(), n, radius);
      for (size_t i = 0; i < n; ++i) {
        const size_t r =
            (std::min)({static_cast<size_t>(radius), i, n - 1 - i});
        double sum = 0;
        for (size_t j = i - r; j <= i + r; ++j) sum += input[j];
        EXPECT_EQ(actual[i], sum / static_cast<double>(2 * r + 1))
            << "length " << n << " radius " << radius << " index " << i;
      }
    }
  }
}

TEST(TimbreOpsTest, BandIndexPreservesHalfTiesAndAdjacentValues) {
  namespace engine = supercharm::engine;
  for (int i = -1; i <= 1001; ++i) {
    const double edge = 8.0 * i;
    for (double f :
         {std::nextafter(edge, -9000.0), edge, std::nextafter(edge, 9000.0)}) {
      EXPECT_EQ(engine::frequencyToBandIndex(f), std::round(f / 8 - 0.5));
    }
  }
}

TEST(TimbreOpsTest, BandEdgesMatchRoundedCosinesAtClippedBoundaries) {
  namespace engine = supercharm::engine;
  for (int width : {1, 2, 23, 24, 25, 127, 128, 129, 200}) {
    const double scale = engine::edgeWidthHz(2) / (8 * width);
    for (int lo : {0, 12, 240}) {
      const int hi = lo + 3;
      const double low = scale * engine::frequencyGridHz(lo);
      const double high = scale * engine::frequencyGridHz(hi);
      if (high > 8000) continue;
      for (int length : {0, 8, 241, 1000}) {
        SCOPED_TRACE(::testing::Message()
                     << width << " " << lo << " " << length);
        std::vector<double> weights(static_cast<size_t>(length), 0.25);
        auto expected = weights;
        int first = length;
        int last = -1;
        engine::addInterval(
            weights, 0.75, low, high, scale, 2, true, &first, &last);
        const int begin = (std::max)(0, lo - width);
        const int end = (std::min)(length - 1, hi + width);
        EXPECT_EQ(first, begin <= end ? begin : length);
        EXPECT_EQ(last, begin <= end ? end : -1);
        for (int j = begin; j <= end; ++j) {
          double factor = 1;
          if (j < lo || j > hi) {
            const double k =
                j < lo ? engine::mapInteger(49999, 0, lo - width - 1, lo, j)
                       : engine::mapInteger(0, 49999, hi, hi + width + 1, j);
            factor = (engine::edgeWindow(static_cast<int>(k)) + 1) * 0.5;
          }
          expected[static_cast<size_t>(j)] += 0.75 * factor;
        }
        // The multiply and add may be contracted in only one translation unit.
        ASSERT_EQ(weights.size(), expected.size());
        for (size_t j = 0; j < weights.size(); ++j) {
          EXPECT_DOUBLE_EQ(weights[j], expected[j]) << "band " << j;
        }
      }
    }
  }
}

TEST(TimbreOpsTest, VocalFilterReusesOnlyThePreviousActivePrefix) {
  namespace engine = supercharm::engine;
  engine::Gains gains;
  gains.isNull = false;
  gains.arr = {0.25, 0.95, 1.1, 0.8, 1.2};
  auto padded = gains;
  padded.arr.resize(1001, gains.arr.back());
  std::vector<double> reused(1000);
  int end = 0;
  for (double high : {7000., 300., 5500., 0.}) {
    const std::vector<std::optional<engine::Slot3>> slots{
        engine::Slot3{0.75, 4., high}};
    std::vector<double> expected(1000, 1.);
    const int expected_end = engine::fillVocalBandWeights(expected,
                                                          slots,
                                                          slots,
                                                          0.,
                                                          1.,
                                                          150.,
                                                          200.,
                                                          {},
                                                          gains,
                                                          1.,
                                                          nullptr,
                                                          true);
    end = engine::fillVocalBandWeights(reused,
                                       slots,
                                       slots,
                                       0.,
                                       1.,
                                       150.,
                                       200.,
                                       {},
                                       padded,
                                       1.,
                                       nullptr,
                                       true,
                                       end);
    EXPECT_EQ(end, expected_end);
    EXPECT_EQ(reused, expected);
  }
}

TEST(TimbreOpsTest, ClearBandsClipBeforeAccumulatingAndClearPreviousRange) {
  namespace engine = supercharm::engine;
  std::vector<double> weights(5);
  int first = 5;
  int last = -1;
  const auto fill =
      [&](const std::vector<std::optional<engine::Slot3>>& slots) {
        engine::fillClearBandWeights(
            weights, slots, slots, 0, 1, &first, &last);
      };
  fill({engine::Slot3{1, -1e30, 20}, engine::Slot3{2, 20, 80}});
  EXPECT_EQ(weights, (std::vector<double>{1, 1, 3, 2, 2}));
  EXPECT_EQ(first, 0);
  EXPECT_EQ(last, 4);
  fill({engine::Slot3{3, 12, 20}});
  EXPECT_EQ(weights, (std::vector<double>{0, 3, 3, 0, 0}));
  EXPECT_EQ(first, 1);
  EXPECT_EQ(last, 2);
  fill({engine::Slot3{1, 40, 80}, engine::Slot3{1, -20, -10}});
  EXPECT_EQ(weights, std::vector<double>(5));
  EXPECT_EQ(first, 5);
  EXPECT_EQ(last, -1);
}

TEST(TimbreOpsTest, SentinelFillHandlesInteriorAndWrap) {
  std::vector<double> interior = {1.0, -1.0, -1.0, 4.0};
  supercharm::ops::fill_sentinel_circular(interior);
  ASSERT_EQ(interior.size(), 4U);
  EXPECT_NEAR(interior[0], 1.0, 1e-15);
  EXPECT_NEAR(interior[1], 2.0, 1e-15);
  EXPECT_NEAR(interior[2], 3.0, 1e-15);
  EXPECT_NEAR(interior[3], 4.0, 1e-15);

  std::vector<double> wrapped = {-1.0, 2.0, -1.0, 4.0};
  supercharm::ops::fill_sentinel_circular(wrapped);
  EXPECT_NEAR(wrapped[0], 3.0, 1e-15);
  EXPECT_NEAR(wrapped[1], 2.0, 1e-15);
  EXPECT_NEAR(wrapped[2], 3.0, 1e-15);
  EXPECT_NEAR(wrapped[3], 4.0, 1e-15);

  std::vector<double> untouched = {-1.0, -1.0};
  supercharm::ops::fill_sentinel_circular(untouched);
  EXPECT_EQ(untouched, (std::vector<double>{-1.0, -1.0}));
}

TEST(TimbreOpsTest, ShapeSamplerIsDeterministicAndNormalized) {
  ensure_insight_initialized();
  supercharm::ops::ShapeSampler sampler;
  sampler.setup({0.0, 1.0, 1.0, 0});
  EXPECT_DOUBLE_EQ(sampler.norm(), 1.0);
  uint32_t state_a = 0;
  uint32_t state_b = 0;
  const std::vector<double> a = sampler.sample_sequence(8, &state_a);
  const std::vector<double> b = sampler.sample_sequence(8, &state_b);
  EXPECT_EQ(a, b);
  EXPECT_EQ(state_a, state_b);
  ASSERT_EQ(a.size(), 8U);
  for (double value : a) {
    EXPECT_TRUE(std::isfinite(value));
    EXPECT_GE(value, 0.0);
    EXPECT_LE(value, 1.0);
  }
}

TEST(TimbreOpsTest, CentersSequenceAndBuildsWaveform) {
  ensure_insight_initialized();
  const std::vector<double> centered =
      supercharm::ops::center_sequence({1.0, 2.0, 3.0, 4.0});
  ASSERT_EQ(centered.size(), 4U);
  EXPECT_NEAR(centered[0], -1.5, 1e-12);
  EXPECT_NEAR(centered[1], -0.5, 1e-12);
  EXPECT_NEAR(centered[2], 0.5, 1e-12);
  EXPECT_NEAR(centered[3], 1.5, 1e-12);

  const double step = kPi / 8.0;
  const std::vector<double> wave =
      supercharm::ops::synthesize_harmonic_waveform(
          {1.0, 1.0, 1.0, 1.0}, {0.0, 0.0, 0.0, 0.0}, step);
  ASSERT_EQ(wave.size(), 4U);
  double phase = 0.0;
  for (size_t i = 0; i < wave.size(); ++i) {
    EXPECT_NEAR(wave[i], std::sin(phase), 1e-12);
    phase = (0.0 + 1.0) * step + phase;
  }
}

TEST(TimbreOpsTest, BuildsHannAndDftTables) {
  ensure_insight_initialized();
  const int n = 7;
  const int half_window = 4;
  const auto tables =
      supercharm::ops::make_harmonic_spectrum_tables(n, half_window, 1, 2);
  ASSERT_EQ(tables.hann.size(), static_cast<size_t>(n));
  ASSERT_EQ(tables.cos_table.size(), static_cast<size_t>(2 * n));
  ASSERT_EQ(tables.sin_table.size(), static_cast<size_t>(2 * n));
  for (int k = 0; k < n; ++k) {
    const double dist = std::abs(k - (half_window - 1));
    const double expected =
        0.5 * (1.0 + std::cos((kPi * static_cast<double>(dist)) /
                              static_cast<double>(half_window)));
    EXPECT_NEAR(tables.hann[k], expected, 1e-12);
  }
  for (int bi = 0; bi < 2; ++bi) {
    const int bin = 1 + bi;
    for (int k = 0; k < n; ++k) {
      const double angle =
          ((static_cast<double>(k) / static_cast<double>(n)) * kTwoPi) *
          static_cast<double>(bin);
      const size_t index = static_cast<size_t>(bi * n + k);
      EXPECT_NEAR(tables.cos_table[index], std::cos(angle), 1e-12);
      EXPECT_NEAR(tables.sin_table[index], std::sin(angle), 1e-12);
    }
  }
}

TEST(TimbreOpsTest, TransposesBandMatrixWithPadding) {
  ensure_insight_initialized();
  const std::vector<double> band_major = {1.0, 2.0, 3.0, 4.0, 5.0, 6.0};
  const std::vector<double> row_major =
      supercharm::ops::transpose_band_matrix(band_major.data(), 2, 3, 4);
  const std::vector<double> expected = {
      1.0,
      4.0,
      0.0,
      0.0,
      2.0,
      5.0,
      0.0,
      0.0,
      3.0,
      6.0,
      0.0,
      0.0,
  };
  EXPECT_EQ(row_major, expected);
}
