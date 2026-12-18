#include "supercharm/engine/render.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "supercharm/engine/envelope.h"
#include "supercharm/engine/primitives.h"

namespace supercharm::engine {
namespace {

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
constexpr double kLowHarmonicTail = 300.0;

std::vector<std::optional<Slot3>> toSlot3(const PlanSlots& slots) {
  std::vector<std::optional<Slot3>> out;
  out.reserve(slots.size());
  for (const auto& slot : slots) {
    if (!slot.has_value()) {
      out.push_back(std::nullopt);
      continue;
    }
    out.push_back(Slot3{(*slot)[0], (*slot)[1], (*slot)[2]});
  }
  return out;
}

void applyDefaultSlotOverride(PlanSlots& slots) {
  const auto set_slot = [&](size_t idx, double amp, double lo, double hi) {
    if (slots.size() <= idx) {
      slots.resize(idx + 1, std::nullopt);
    }
    slots[idx] = std::array<double, 6>{amp, lo, hi, 0, 0, 0};
  };
  set_slot(1, 0.06, 900, 1450);
  set_slot(6, 0.0133, 31, 385);
}

PlanSlots trimConsonantSlots(const PlanSlots& slots,
                             double morph,
                             const std::string& symbol) {
  int keep_mode = -1;
  if (symbol == "浊辅音过度到元音") {
    keep_mode = morph < 0.3 ? 0 : (morph < 0.7 ? 1 : 2);
  }
  PlanSlots out = slots;
  for (size_t i = 0; i < out.size(); i++) {
    if (i < 1 || i > 3) {
      continue;
    }
    bool cut = true;
    switch (keep_mode) {
      case 0:
        cut = (i == 1 || i == 3);
        break;
      case 1:
        cut = (i == 2 || i == 3);
        break;
      case 2:
        cut = (i == 2);
        break;
      default:
        cut = true;
        break;
    }
    if (cut) {
      out[i] = std::nullopt;
    }
  }
  return out;
}

bool nasalKeyStart(const std::string& value) {
  if (value.empty()) {
    return false;
  }
  unsigned code_point = static_cast<unsigned char>(value[0]);
  size_t len = 1;
  if ((code_point & 0xE0) == 0xC0) {
    code_point &= 0x1F;
    len = 2;
  } else if ((code_point & 0xF0) == 0xE0) {
    code_point &= 0x0F;
    len = 3;
  } else if ((code_point & 0xF8) == 0xF0) {
    code_point &= 0x07;
    len = 4;
  }
  for (size_t k = 1; k < len && k < value.size(); k++) {
    code_point =
        (code_point << 6) | (static_cast<unsigned char>(value[k]) & 0x3F);
  }
  switch (code_point) {
    case 0x014B:
    case 0x0272:
    case 0x006E:
    case 0x006D:
    case 0x029B:
    case 0x0273:
    case 0x0235:
    case 0x057C:
    case 0x1D30:
    case 0x9EBC:
      return true;
    default:
      return false;
  }
}

bool isConsonantSymbol(const std::string& symbol,
                       const std::optional<std::string>& key) {
  return (symbol == "浊辅音" || symbol == "浊辅音过度到元音") &&
         key.has_value() && *key == "骊";
}

}  // namespace

std::optional<RenderOut> render(
    const RenderPlan& plan,
    const RenderTables& tables,
    const CompactTimbreModel& vocal_model,
    const CompactTimbreModel& fricative_model,
    const std::map<double, MorphCtl>* stage_morph_ctl) {
  size_t total;
  if (std::isnan(plan.total)) {
    total = 0;
  } else if (plan.total < 0) {
    if (std::trunc(plan.total) == plan.total) {
      return std::nullopt;
    }
    total = 0;
  } else if (plan.total > 9007199254740991.0) {
    return std::nullopt;
  } else {
    total = static_cast<size_t>(std::trunc(plan.total));
  }

  const double ref_f0 = vocal_model.info().ref_f0;
  std::vector<double> voiced_source(total, 0.0);
  std::vector<double> cf_source(total, 0.0);
  std::vector<double> voiced_weights(
      static_cast<size_t>(std::max<int64_t>(0, vocal_model.info().cols)), 0.0);
  std::vector<double> cf_weights(
      static_cast<size_t>(std::max<int64_t>(0, fricative_model.info().cols)),
      0.0);
  const std::vector<double>& owners = tables.owners;
  const std::vector<double>& phases = tables.cache_phases;
  const std::vector<double>& f0 = tables.f0;
  const Gains& gains = plan.gains;

  std::vector<PlanStageOut> stages = plan.stages;

  const auto ctl_of = [&](const PlanStageOut& stage) -> MorphCtl {
    if (stage_morph_ctl) {
      auto it = stage_morph_ctl->find(stage.i);
      if (it != stage_morph_ctl->end()) {
        return it->second;
      }
    }
    MorphCtl morph_ctl;
    morph_ctl.isSelfLoop = !stage.useEnd;
    return morph_ctl;
  };
  const auto phase_at = [&](size_t index) {
    return index < phases.size() ? phases[index] : kNan;
  };
  const auto f0_at = [&](size_t index) {
    return index < f0.size() ? f0[index] : kNan;
  };

  for (PlanStageOut& stage : stages) {
    const MorphCtl ctl = ctl_of(stage);
    if (stage.symbol == "浊辅音" && stage.key.has_value() &&
        *stage.key == "麼") {
      applyDefaultSlotOverride(stage.startSlots);
      applyDefaultSlotOverride(stage.endSlots);
    }

    const double stage_start = stage.stageFirst;
    const double stage_end = stage.stageEndEx;
    const double type_gain = 1.0;
    const bool consonant_mode = isConsonantSymbol(stage.symbol, stage.key);

    std::optional<bool> high_f0;
    if (consonant_mode && stage.startSlots.size() > 1 &&
        stage.startSlots[1].has_value()) {
      const size_t t_index =
          stage.uFirst > 0 ? static_cast<size_t>(stage.uFirst) : 0;
      high_f0 = f0_at(t_index) > (*stage.startSlots[1])[1] * stage.tractScale;
    }
    const bool do_lh = consonant_mode &&
                       (high_f0.has_value() ? stage.symbol == "浊辅音" : false);
    const bool do_f1 = consonant_mode && high_f0.has_value() && !*high_f0;

    VocalControls stage_controls = plan.controls;
    if (do_lh && consonant_mode) {
      stage_controls.preserveLowHarmonics = true;
    }

    const bool use_note_end =
        stage.symbol == "普通声带音" && stage.hasNoteEndEx &&
        !(stage.endKey.has_value() && !nasalKeyStart(*stage.endKey));
    const double morph_start = stage_start;
    const double morph_end = use_note_end ? stage.noteEndEx : stage_end;

    for (double t = stage.uFirst; t < stage.uEndEx; t++) {
      const size_t t_index =
          t > 0 ? static_cast<size_t>(t) : static_cast<size_t>(0);
      const double morph =
          originalSpectralTransitionFraction(ctl, t, morph_start, morph_end);
      const bool use_left =
          stage.hasLeftSlots && stage.hasSplitSample && t < stage.splitSample;
      if (stage.hasVoicedLane && t_index < owners.size() &&
          owners[t_index] == stage.sidx && t_index < total) {
        PlanSlots start_slots = stage.startSlots;
        PlanSlots end_slots = stage.endSlots;
        PlanSlots left_slots = stage.leftSlots;
        if (do_f1 && consonant_mode) {
          start_slots = trimConsonantSlots(start_slots, morph, stage.symbol);
          end_slots = trimConsonantSlots(end_slots, morph, stage.symbol);
          if (stage.hasLeftSlots) {
            left_slots = trimConsonantSlots(left_slots, morph, stage.symbol);
          }
        }
        const double band_f0 = f0_at(t_index);
        const double tract = stage.tractScale;
        const bool double_row =
            stage.key.has_value() && *stage.key == "骊" &&
            (stage.symbol == "浊辅音" || stage.symbol == "浊辅音过度到元音") &&
            high_f0.has_value() && *high_f0;
        const double row_mult = double_row ? 2.0 : 1.0;
        const double fade_raw = (stage.stageEndEx - t) / kLowHarmonicTail;
        const double tail_fade =
            std::isnan(fade_raw)
                ? kNan
                : (fade_raw < 0 ? 0.0 : (fade_raw > 1 ? 1.0 : fade_raw));
        const PlanSlots& slots_start = use_left ? left_slots : start_slots;
        const PlanSlots& slots_end = use_left ? left_slots : end_slots;
        fillVocalBandWeights(voiced_weights,
                             toSlot3(slots_start),
                             toSlot3(slots_end),
                             morph,
                             tract,
                             band_f0,
                             ref_f0,
                             stage_controls,
                             gains,
                             row_mult,
                             &tail_fade,
                             true);
        voiced_source[t_index] +=
            type_gain * vocal_model.sample_at_phase(
                            phase_at(t_index), voiced_weights.data(), row_mult);
      }
      if (stage.hasCfLane && t >= stage.cfLaneFirst && t < stage.cfLaneEndEx &&
          t_index < total) {
        const PlanSlots& clear_start =
            use_left ? stage.leftSlots : stage.startSlots;
        const PlanSlots& clear_end =
            use_left ? stage.leftSlots : stage.endSlots;
        fillClearBandWeights(cf_weights,
                             toSlot3(clear_start),
                             toSlot3(clear_end),
                             morph,
                             stage.tractScale);
        cf_source[t_index] +=
            fricative_model.sample_at_row(t, cf_weights.data());
      }
    }
  }

  for (const PlanStageOut& stage : stages) {
    if (!stage.hasVoicedLane || !stage.hasLeftSlots) {
      continue;
    }
    const double end_ex = stage.uEndEx;
    const double ft_len = std::fmax(0.0, stage.uEndEx - stage.uFirst);
    const double ft_right =
        stage.hasSplitSample ? std::fmax(0.0, stage.uEndEx - stage.splitSample)
                             : ft_len;
    const double tail =
        stage.hasFtEndTail ? stage.ftEndTail : std::round(ft_right / 2000.0);
    if (!(tail > 0)) {
      continue;
    }
    const MorphCtl ctl = ctl_of(stage);
    for (double t = end_ex; t < end_ex + tail && t < static_cast<double>(total);
         t++) {
      const size_t t_index = static_cast<size_t>(t);
      const double morph = originalSpectralTransitionFraction(
          ctl, t, stage.stageFirst, stage.stageEndEx);
      fillVocalBandWeights(voiced_weights,
                           toSlot3(stage.startSlots),
                           toSlot3(stage.endSlots),
                           morph,
                           stage.tractScale,
                           f0_at(t_index),
                           ref_f0,
                           plan.controls,
                           gains,
                           1.0,
                           nullptr,
                           true);
      voiced_source[t_index] = vocal_model.sample_at_phase(
          phase_at(t_index), voiced_weights.data(), 1.0);
    }
  }

  std::vector<double> norm_mask(total, 0.0);
  for (size_t i = 0; i < total; i++) {
    norm_mask[i] = (i < owners.size() && owners[i] >= 0) ? 1.0 : 0.0;
  }
  std::vector<double> norm_f0 = f0;
  if (norm_f0.size() < total) {
    norm_f0.resize(total, 0.0);
  }
  std::map<double, std::string> key_of;
  for (const auto& stage : stages) {
    key_of[stage.i] = stage.key.has_value() ? *stage.key : std::string();
  }
  std::vector<int64_t> breaks;
  for (size_t i = 1; i < total; i++) {
    const double a0 = i - 1 < owners.size() ? owners[i - 1] : -1.0;
    const double b0 = i < owners.size() ? owners[i] : -1.0;
    if (a0 >= 0 && b0 >= 0 && a0 != b0 && key_of[a0] != key_of[b0]) {
      breaks.push_back(static_cast<int64_t>(i));
    }
  }
  voicedNormalizeActiveRuns(voiced_source, norm_f0, norm_mask, &breaks);
  clearFricativeNormalizeActiveRuns(cf_source, tables.cf_control);

  RenderOut out;
  out.voiced_source = std::move(voiced_source);
  out.cf_source = std::move(cf_source);
  out.mix.resize(total, 0.0);
  for (size_t i = 0; i < total; i++) {
    const double voiced_control =
        i < tables.voiced_control.size() ? tables.voiced_control[i] : 0.0;
    const double cf_control =
        i < tables.cf_control.size() ? tables.cf_control[i] : 0.0;
    out.mix[i] = out.voiced_source[i] * voiced_control * plan.voiced_gain +
                 out.cf_source[i] * cf_control * plan.unvoiced_gain;
  }
  return out;
}

}  // namespace supercharm::engine
