#pragma once

#include <array>
#include <vector>

namespace supercharm::engine {
struct HarmonicRegion {
  int start = 0;
  int end = 0;
  double start_hz = 0;
  double end_hz = 0;
  int multiplier = 1;
  std::array<bool, 50> enabled{};
  bool operator==(const HarmonicRegion& r) const {
    return start == r.start && end == r.end && start_hz == r.start_hz &&
           end_hz == r.end_hz && multiplier == r.multiplier &&
           enabled == r.enabled;
  }
};
struct RecordedTimbre {
  int sample_rate = 16000;
  int frame_size = 0;
  double reference_hz = 0;
  std::vector<std::array<double, 2>> bins;
  std::vector<std::array<double, 3>> peaks;
  std::vector<std::array<double, 6>> knots;
  std::array<double, 50> thickness{};
  std::array<double, 50> shaping{};
  std::vector<double> samples;
  std::vector<HarmonicRegion> regions;
};
}  // namespace supercharm::engine
