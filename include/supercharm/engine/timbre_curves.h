#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "supercharm/engine/json.h"

namespace supercharm::engine {

constexpr int kTimbreCurveLength = 51;

struct ValueCurvePoint {
  double harmonic = 0.0;
  double value = 0.0;
};

struct ValueCurve {
  double min_value = 0.0;
  double max_value = 0.0;
  std::vector<ValueCurvePoint> points;
};

struct FrequencyCurvePoint {
  double harmonic = 0.0;
  double min_value = 0.0;
  double max_value = 0.0;
};

struct FrequencyCurve {
  double min_value = 0.0;
  double max_value = 0.0;
  std::vector<FrequencyCurvePoint> points;
};

// Resolved 51-entry curves (harmonic indices 1..50, index 0 unused) matching
// the Dashichang "纯计算" timbre definition.
struct TimbreCurves {
  std::array<double, kTimbreCurveLength> amplitude{};
  std::array<double, kTimbreCurveLength> amplitude_speed{};
  std::array<double, kTimbreCurveLength> amplitude_random_shape{};
  double frequency_min_value = 0.0;
  double frequency_max_value = 0.0;
  std::array<double, kTimbreCurveLength> frequency_max{};
  std::array<double, kTimbreCurveLength> frequency_min{};
  std::array<double, kTimbreCurveLength> frequency_speed{};
  std::array<double, kTimbreCurveLength> frequency_random_shape{};
};

// Parses a timbre parameter object using the six engine curve fields:
// amplitude, amplitude_speed, amplitude_random, frequency, frequency_speed,
// frequency_random. This is engine data, not a .dsc project file.
std::optional<TimbreCurves> parse_timbre_curves_json(
    const Jv& object, std::string* error = nullptr);

std::optional<TimbreCurves> parse_timbre_curves_text(
    const std::string& text, std::string* error = nullptr);

// 64-bit checksum matching FUN_0041ee90 (the original cache header value).
uint64_t timbre_curves_checksum(const TimbreCurves& curves);

}  // namespace supercharm::engine
