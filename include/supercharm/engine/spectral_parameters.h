#pragma once

#include <optional>
#include <vector>

#include "supercharm/engine/primitives.h"

namespace supercharm::engine {

struct VocalControls {
  double formantWidth = 2;
  bool filterFollowsFrequency = false;
  bool preserveLowHarmonics = false;
  double firstHarmonicGain = 0.95;
  double secondHarmonicGain = 0.3;
  bool hasSlotAmpScale = false;
  std::vector<double> slotAmpScale;
};

struct Gains {
  bool isNull = true;
  bool harmonic = false;
  std::vector<double> arr;
  std::vector<FilterCurvePoint> points;
};

int applyLowHarmonicRetention(std::vector<double>& weights,
                              double ref_f0,
                              const VocalControls& controls,
                              double scale,
                              double eff_mult,
                              const double* tail_fade);

// For a reused zero-initialized buffer, pass the previous return value
// so only the prefix that can contain nonzero weights needs clearing.
int fillVocalBandWeights(std::vector<double>& weights,
                         const std::vector<std::optional<Slot3>>& start_slots,
                         const std::vector<std::optional<Slot3>>& end_slots,
                         double morph,
                         double tract_scale,
                         double fundamental_hz,
                         double ref_f0,
                         const VocalControls& controls,
                         const Gains& gains,
                         double row_mult,
                         const double* low_harmonic_tail_fade,
                         bool fixed_weights = false,
                         int previous_end = -1);

void fillClearBandWeights(std::vector<double>& weights,
                          const std::vector<std::optional<Slot3>>& start_slots,
                          const std::vector<std::optional<Slot3>>& end_slots,
                          double morph,
                          double tract_scale,
                          int* active_lo = nullptr,
                          int* active_hi = nullptr);

}  // namespace supercharm::engine
