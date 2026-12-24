#include "supercharm/engine/spectral_parameters.h"

#include <algorithm>
#include <cmath>

namespace supercharm::engine {

int applyLowHarmonicRetention(std::vector<double>& weights,
                              double ref_f0,
                              const VocalControls& controls,
                              double scale,
                              double eff_mult,
                              const double* tail_fade) {
  if (!controls.preserveLowHarmonics || weights.empty()) {
    return 0;
  }
  const double k1 = controls.firstHarmonicGain;
  const double k2 = controls.secondHarmonicGain;
  const double a1 = k1 * 0.178;
  double a2 = k2;
  if (eff_mult > 1) {
    a2 = a2 / (eff_mult * eff_mult);
  }
  if (tail_fade != nullptr && *tail_fade < 1) {
    const double fade = *tail_fade;
    a2 *= fade > 0 ? fade : 0;
  }

  const double max_index = static_cast<double>(weights.size() - 1);
  double n1 = std::fmin(max_index, std::ceil((ref_f0 * 1.5) / 8.0) - 1);
  if (eff_mult > 1) {
    const double narrowed =
        std::fmin(max_index, std::floor((ref_f0 * 2.5) / (8.0 * eff_mult) - 1));
    if (narrowed < n1) {
      n1 = narrowed;
    }
  }
  double n2 = std::ceil((ref_f0 * 2.5) / 8.0) - 1;
  if (max_index < n2) {
    n2 = max_index;
  }
  if (scale > 0) {
    const double limit = std::ceil(8000.0 / (8.0 * scale)) - 1;
    if (limit < n2) {
      n2 = limit;
    }
  }
  if (n2 < n1) {
    n2 = n1;
  }
  const double n2_start =
      (eff_mult > 1)
          ? std::fmax(n1 + 1,
                      std::fmin(max_index, std::ceil((ref_f0 * 2.0) / 8.0) - 1))
          : n1 + 1;
  for (double i = 0; i <= n1; i++) {
    weights[static_cast<size_t>(i)] += a1;
  }
  for (double i = n2_start; i <= n2; i++) {
    weights[static_cast<size_t>(i)] += a2;
  }
  return static_cast<int>(n2) + 1;
}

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
                         bool fixed_weights,
                         int previous_end) {
  const size_t clear_count =
      previous_end < 0
          ? weights.size()
          : std::min(weights.size(), static_cast<size_t>(previous_end));
  std::fill_n(weights.begin(), clear_count, 0.0);
  const double scale = fundamental_hz / ref_f0;
  const double eff_mult = row_mult > 1 ? row_mult : 1;
  int touched_lo = static_cast<int>(weights.size());
  int touched_hi = -1;
  const size_t slot_count = std::max(start_slots.size(), end_slots.size());
  for (size_t i = 0; i < slot_count; i++) {
    const std::optional<Slot3> slot_a =
        i < start_slots.size() ? start_slots[i] : std::nullopt;
    const std::optional<Slot3> slot_b =
        i < end_slots.size() ? end_slots[i] : std::nullopt;
    const auto fields = slotFields(slot_a, slot_b, morph);
    if (!fields.has_value()) {
      continue;
    }
    const double amplitude = fields->amp;
    const double low = fields->lo;
    const double high = fields->hi;
    if (!(amplitude > 0) || high < low) {
      continue;
    }
    const double amp_scale =
        (controls.hasSlotAmpScale && i < controls.slotAmpScale.size() &&
         std::isfinite(controls.slotAmpScale[i]))
            ? controls.slotAmpScale[i]
            : 1.0;
    if (!(amp_scale > 0)) {
      continue;
    }
    if (eff_mult > 1) {
      const double out_low = low * tract_scale * eff_mult;
      const double out_high = high * tract_scale * eff_mult;
      if (out_high <= fundamental_hz || out_low > 2.5 * fundamental_hz) {
        continue;
      }
    }
    addInterval(weights,
                amplitude * amp_scale,
                low * tract_scale,
                high * tract_scale,
                scale,
                controls.formantWidth,
                fixed_weights,
                &touched_lo,
                &touched_hi);
  }
  constexpr double kFilterStrength = 2.0;
  const double band_scale = scale * eff_mult;
  if (touched_hi >= touched_lo) {
    const bool use_array_filter =
        !gains.isNull && !gains.harmonic && !controls.filterFollowsFrequency;
    const double* gain_array =
        use_array_filter && !gains.arr.empty() ? gains.arr.data() : nullptr;
    const double gain_count =
        gain_array != nullptr ? static_cast<double>(gains.arr.size()) : 0.0;
    const double last_gain_index = gain_count > 0 ? gain_count - 1 : 0;
    // Positive scale makes both coordinates monotone. Check the last
    // band once when the entire interval lies inside the filter and cutoff.
    if (gain_array && scale > 0 &&
        frequencyGridHz(touched_hi) * band_scale <= 8000 &&
        scale * touched_hi < last_gain_index) {
      for (int b = touched_lo; b <= touched_hi; ++b) {
        double& weight = weights[static_cast<size_t>(b)];
        if (weight <= 0) continue;
        const double band = scale * b;
        const auto i = static_cast<size_t>(band);
        const double gain =
            gain_array[i] + (gain_array[i + 1] - gain_array[i]) *
                                (band - static_cast<double>(i));
        const double filtered = weight * (1 + kFilterStrength * (gain - 1));
        weight = filtered < 1e-8 ? 0 : filtered;
      }
    } else {
      for (int b = touched_lo; b <= touched_hi; ++b) {
        double& weight = weights[static_cast<size_t>(b)];
        if (weight <= 0) {
          continue;
        }
        const double center_hz = frequencyGridHz(b) * band_scale;
        if (center_hz > 8000) {
          weight = 0;
          continue;
        }
        double gain;
        if (!gains.isNull && gains.harmonic) {
          gain = 1 + evalFilterCurve(
                         gains.points,
                         fundamental_hz > 0 ? center_hz / fundamental_hz : 0);
        } else if (controls.filterFollowsFrequency) {
          gain = 1;
        } else if (gain_array != nullptr) {
          double band = scale * static_cast<double>(b);
          if (band < 0.0) {
            band = 0.0;
          } else if (band > last_gain_index) {
            band = last_gain_index;
          }
          // The clamped band is nonnegative, so truncation gives floor.
          const auto i0 = static_cast<size_t>(band);
          const auto i1 = std::min(i0 + 1, gains.arr.size() - 1);
          gain = gain_array[i0] + (gain_array[i1] - gain_array[i0]) *
                                      (band - static_cast<double>(i0));
        } else {
          gain = 1;
        }
        gain = 1 + kFilterStrength * (gain - 1);
        const double filtered = weight * gain;
        weight = filtered < 1e-8 ? 0 : filtered;
      }
    }
  }
  const int retained = applyLowHarmonicRetention(weights,
                                                 ref_f0,
                                                 controls,
                                                 scale * eff_mult,
                                                 eff_mult,
                                                 low_harmonic_tail_fade);
  int end = std::max(retained, touched_hi + 1);
  while (end > 0 && weights[static_cast<size_t>(end - 1)] == 0) --end;
  return end;
}

void fillClearBandWeights(std::vector<double>& weights,
                          const std::vector<std::optional<Slot3>>& start_slots,
                          const std::vector<std::optional<Slot3>>& end_slots,
                          double morph,
                          double tract_scale,
                          int* active_lo,
                          int* active_hi) {
  const double band_count = static_cast<double>(weights.size());
  const double hz_limit = band_count * 8.0;
  if (active_lo != nullptr && active_hi != nullptr) {
    const int previous_lo =
        std::clamp(*active_lo, 0, static_cast<int>(weights.size()));
    const int previous_hi =
        std::clamp(*active_hi, -1, static_cast<int>(weights.size()) - 1);
    if (previous_hi >= previous_lo) {
      std::fill(weights.begin() + previous_lo,
                weights.begin() + previous_hi + 1,
                0.0);
    }
    *active_lo = static_cast<int>(weights.size());
    *active_hi = -1;
  } else {
    std::fill(weights.begin(), weights.end(), 0.0);
  }
  const size_t slot_count = std::max(start_slots.size(), end_slots.size());
  for (size_t i = 0; i < slot_count; i++) {
    const std::optional<Slot3> slot_a =
        i < start_slots.size() ? start_slots[i] : std::nullopt;
    const std::optional<Slot3> slot_b =
        i < end_slots.size() ? end_slots[i] : std::nullopt;
    const auto fields = slotFields(slot_a, slot_b, morph);
    if (!fields.has_value()) {
      continue;
    }
    const double amplitude = fields->amp;
    double low = fields->lo;
    double high = fields->hi;
    if (!(amplitude > 0) || high < low || low > hz_limit) {
      continue;
    }
    low *= tract_scale;
    high *= tract_scale;
    const double j0 = roundHalfAway(low / 8.0 - 0.5);
    const double j1 = roundHalfAway(std::fmin(hz_limit, high) / 8.0 - 0.5);
    // Clip before converting to integers. Very large negative lower bounds
    // can otherwise take unbounded time to advance to the first valid band.
    if (!(j0 <= j1 && j0 < band_count && j1 >= 0) || weights.empty()) continue;
    const int first = static_cast<int>(std::max(0.0, j0));
    const int last = static_cast<int>(std::min(band_count - 1, j1));
    if (active_lo && active_hi) {
      *active_lo = std::min(*active_lo, first);
      *active_hi = std::max(*active_hi, last);
    }
    for (int band = first; band <= last; ++band) {
      weights[static_cast<size_t>(band)] += amplitude;
    }
  }
}

}  // namespace supercharm::engine
