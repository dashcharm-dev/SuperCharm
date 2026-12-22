#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "insight/init.h"
#include "supercharm/engine/synthesis_json.h"
#include "supercharm/engine/timbre_curves.h"
#include "supercharm/engine/timbre_model.h"
#include "supercharm/engine/vocal_timbre_generator.h"
#include "tests/insight_test_runtime.h"

#ifndef SUPERCHARM_FIXTURES_DIR
#error "SUPERCHARM_FIXTURES_DIR must be defined for fixture tests"
#endif

namespace {

using supercharm::test_support::ensure_insight_initialized;

std::string read_text_file(const std::string& path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    throw std::runtime_error("unable to open fixture: " + path);
  }
  return std::string((std::istreambuf_iterator<char>(stream)),
                     std::istreambuf_iterator<char>());
}

struct ExpectedPoint {
  int band;
  int row;
  double value;
};

}  // namespace

TEST(VocalTimbreCurvesTest, ParsesFixtureAndMatchesOriginChecksum) {
  const std::string text = read_text_file(std::string(SUPERCHARM_FIXTURES_DIR) +
                                          "/timbre_meinv8.json");
  std::string error;
  const auto curves =
      supercharm::engine::parse_timbre_curves_text(text, &error);
  ASSERT_TRUE(curves.has_value()) << error;
  EXPECT_EQ(supercharm::engine::timbre_curves_checksum(*curves),
            0x504a4c9119ab9226ULL);
}

TEST(VocalTimbreCurvesTest, RejectsMalformedDefinition) {
  std::string error;
  const auto missing =
      supercharm::engine::parse_timbre_curves_text("{}", &error);
  EXPECT_FALSE(missing.has_value());
  EXPECT_NE(error.find("amplitude"), std::string::npos) << error;
}

TEST(VocalTimbreGeneratorTest, SelectedBandsMatchOriginSamples) {
  ensure_insight_initialized();
  const std::string text = read_text_file(std::string(SUPERCHARM_FIXTURES_DIR) +
                                          "/timbre_meinv8.json");
  std::string error;
  const auto curves =
      supercharm::engine::parse_timbre_curves_text(text, &error);
  ASSERT_TRUE(curves.has_value()) << error;

  const std::vector<ExpectedPoint> expected = {
      {10, 0, -0.07849390775756632},
      {10, 200, 0.9008764145536434},
      {10, 63999, -0.08568809176264859},
      {70, 0, 0.15823158912913252},
      {70, 100, -0.05486464957706446},
      {70, 63999, 0.1450855045208144},
      {140, 10, 0.7750887573584463},
      {140, 1000, -0.40304865749478636},
      {200, 5000, -0.15719511653444537},
      {218, 0, -0.10438490350577989},
      {218, 20000, 0.03361239923239674},
      {400, 1, 0.2656417805889464},
      {400, 400, -0.0036352669503265777},
  };
  const std::vector<int> bands = {10, 70, 140, 200, 218, 400};
  const std::vector<supercharm::engine::VocalTimbreBandColumn> columns =
      supercharm::engine::generate_vocal_timbre_band_columns(*curves, bands);
  ASSERT_EQ(columns.size(), bands.size());
  for (const ExpectedPoint& point : expected) {
    const auto it =
        std::find_if(columns.begin(), columns.end(), [&](const auto& column) {
          return column.band == point.band;
        });
    ASSERT_NE(it, columns.end()) << "missing band " << point.band;
    ASSERT_EQ(it->values.size(),
              static_cast<size_t>(supercharm::engine::kVocalTimbreRows));
    EXPECT_NEAR(it->values[static_cast<size_t>(point.row)], point.value, 1e-9)
        << "band=" << point.band << " row=" << point.row;
  }
}

TEST(VocalTimbreGeneratorTest, CompactModelPreservesLogicalBandStride) {
  ensure_insight_initialized();
  std::string error;
  const auto curves = supercharm::engine::parse_timbre_curves_text(
      read_text_file(std::string(SUPERCHARM_FIXTURES_DIR) +
                     "/timbre_meinv8.json"),
      &error);
  ASSERT_TRUE(curves.has_value()) << error;
  const auto model =
      supercharm::engine::TimbreModel::from_timbre_curves(*curves);
  ASSERT_EQ(model.info().cols, 1000);
  ASSERT_LT(model.stored_bands(), 1000u);
  std::vector<double> weights(3000, 0.0);
  weights[10] = 1.0;
  weights[999] = 123.0;
  weights[1400] = 1.0;
  weights[2000 + model.stored_bands()] = 1.0;
  const auto values = model.sample_at_rows({200.0, 400.0, 0.0}, weights);
  ASSERT_EQ(values.size(), 3u);
  EXPECT_NEAR(values[0], 0.9008764145536434, 1e-9);
  EXPECT_NEAR(values[1], -0.0036352669503265777, 1e-9);
  EXPECT_EQ(values[2], 0.0);
  EXPECT_EQ(values[1], model.sample_at_row(400.0, weights.data() + 1000));
}

TEST(VocalTimbreRequestTest, ParsesTimbreFromStandardRequest) {
  const std::string fixture = read_text_file(
      std::string(SUPERCHARM_FIXTURES_DIR) + "/timbre_meinv8.json");
  const std::string payload =
      "{\"format\":\"supercharm-synthesis-request-v1\",\"notes\":[],"
      "\"timbre\":" +
      fixture + "}";
  std::string error;
  const auto request =
      supercharm::engine::parse_synthesis_request_json(payload, &error);
  ASSERT_TRUE(request.has_value()) << error;
  ASSERT_TRUE(request->vocal_timbre.has_value());
  EXPECT_EQ(supercharm::engine::timbre_curves_checksum(*request->vocal_timbre),
            0x504a4c9119ab9226ULL);
}

TEST(VocalTimbreRequestTest, RejectsMalformedTimbreWithFriendlyError) {
  const std::string payload =
      "{\"format\":\"supercharm-synthesis-request-v1\",\"notes\":[],"
      "\"timbre\":{}}";
  std::string error;
  const auto request =
      supercharm::engine::parse_synthesis_request_json(payload, &error);
  EXPECT_FALSE(request.has_value());
  EXPECT_NE(error.find("timbre"), std::string::npos) << error;
  EXPECT_NE(error.find("amplitude"), std::string::npos) << error;
}

TEST(VocalTimbreGeneratorTest, RejectsOutOfRangeBand) {
  const std::string text = read_text_file(std::string(SUPERCHARM_FIXTURES_DIR) +
                                          "/timbre_meinv8.json");
  std::string error;
  const auto curves =
      supercharm::engine::parse_timbre_curves_text(text, &error);
  ASSERT_TRUE(curves.has_value()) << error;
  EXPECT_THROW(
      supercharm::engine::generate_vocal_timbre_band_columns(*curves, {1000}),
      std::invalid_argument);
}
