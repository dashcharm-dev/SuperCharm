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
constexpr double kTwoPi = 6.283185307179586476925286766559;
constexpr size_t kResponseBatchSize = 2048;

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
                             StageType stageType) {
  int keep_mode = -1;
  if (stageType == StageType::VoicedConsonantToVowel) {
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

bool isConsonantSymbol(StageType stageType,
                       const std::optional<std::string>& key) {
  return (stageType == StageType::VoicedConsonant ||
          stageType == StageType::VoicedConsonantToVowel) &&
         key.has_value() && *key == "骊";
}

}  // namespace

std::optional<RenderOut> render(
    const RenderPlan& plan,
    const RenderTables& tables,
    const TimbreModel& vocal_model,
    const TimbreModel& fricative_model,
    const std::map<double, MorphCtl>* stage_morph_ctl,
    const TimbreResponseEvaluator* evaluator) {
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

  const double vocal_rows = static_cast<double>(vocal_model.info().rows);
  const double vocal_row_scale = vocal_rows / ref_f0;
  const auto normalized_phase_row = [&](double phase, double row_mult) {
    const double rm = row_mult != 0.0 ? row_mult : 1.0;
    double row = std::fmod((phase / kTwoPi) * vocal_row_scale * rm, vocal_rows);
    if (row < 0.0) {
      row += vocal_rows;
    }
    return row;
  };

  std::vector<double> pending_voiced_rows;
  std::vector<double> pending_voiced_weights;
  std::vector<size_t> pending_voiced_indices;
  pending_voiced_rows.reserve(kResponseBatchSize);
  pending_voiced_weights.reserve(kResponseBatchSize * voiced_weights.size());
  pending_voiced_indices.reserve(kResponseBatchSize);

  std::vector<double> pending_cf_rows;
  std::vector<double> pending_cf_weights;
  std::vector<size_t> pending_cf_indices;
  pending_cf_rows.reserve(kResponseBatchSize);
  pending_cf_weights.reserve(kResponseBatchSize * cf_weights.size());
  pending_cf_indices.reserve(kResponseBatchSize);

  std::vector<double> pending_tail_rows;
  std::vector<double> pending_tail_weights;
  std::vector<size_t> pending_tail_indices;
  int cf_active_lo = static_cast<int>(cf_weights.size());
  int cf_active_hi = -1;
  pending_tail_rows.reserve(kResponseBatchSize);
  pending_tail_weights.reserve(kResponseBatchSize * voiced_weights.size());
  pending_tail_indices.reserve(kResponseBatchSize);

  const auto evaluate_batch = [&](const TimbreModel& model,
                                  std::vector<double>& rows,
                                  std::vector<double>& weights) {
    if (evaluator != nullptr) {
      return (*evaluator)(model, std::move(rows), std::move(weights));
    }
    return model.sample_at_rows(rows, weights);
  };

  const auto flush_voiced_add = [&]() {
    if (pending_voiced_indices.empty()) {
      return;
    }
    const std::vector<double> values = evaluate_batch(
        vocal_model, pending_voiced_rows, pending_voiced_weights);
    for (size_t i = 0; i < values.size(); i++) {
      voiced_source[pending_voiced_indices[i]] += values[i];
    }
    pending_voiced_rows.clear();
    pending_voiced_weights.clear();
    pending_voiced_indices.clear();
  };

  const auto flush_cf_add = [&]() {
    if (pending_cf_indices.empty()) {
      return;
    }
    const std::vector<double> values =
        evaluate_batch(fricative_model, pending_cf_rows, pending_cf_weights);
    for (size_t i = 0; i < values.size(); i++) {
      cf_source[pending_cf_indices[i]] += values[i];
    }
    pending_cf_rows.clear();
    pending_cf_weights.clear();
    pending_cf_indices.clear();
  };

  const auto flush_tail_replace = [&]() {
    if (pending_tail_indices.empty()) {
      return;
    }
    const std::vector<double> values =
        evaluate_batch(vocal_model, pending_tail_rows, pending_tail_weights);
    for (size_t i = 0; i < values.size(); i++) {
      voiced_source[pending_tail_indices[i]] = values[i];
    }
    pending_tail_rows.clear();
    pending_tail_weights.clear();
    pending_tail_indices.clear();
  };

  const auto push_voiced = [&](size_t index, double phase, double row_mult) {
    pending_voiced_indices.push_back(index);
    pending_voiced_rows.push_back(normalized_phase_row(phase, row_mult));
    pending_voiced_weights.insert(pending_voiced_weights.end(),
                                  voiced_weights.begin(),
                                  voiced_weights.end());
    if (pending_voiced_indices.size() >= kResponseBatchSize) {
      flush_voiced_add();
    }
  };

  const auto push_cf = [&](size_t index, double row_position) {
    pending_cf_indices.push_back(index);
    pending_cf_rows.push_back(row_position);
    pending_cf_weights.insert(
        pending_cf_weights.end(), cf_weights.begin(), cf_weights.end());
    if (pending_cf_indices.size() >= kResponseBatchSize) {
      flush_cf_add();
    }
  };

  const auto push_tail = [&](size_t index, double phase) {
    pending_tail_indices.push_back(index);
    pending_tail_rows.push_back(normalized_phase_row(phase, 1.0));
    pending_tail_weights.insert(pending_tail_weights.end(),
                                voiced_weights.begin(),
                                voiced_weights.end());
    if (pending_tail_indices.size() >= kResponseBatchSize) {
      flush_tail_replace();
    }
  };

  for (PlanStageOut& stage : stages) {
    const MorphCtl ctl = ctl_of(stage);
    if (stage.stageType == StageType::VoicedConsonant &&
        stage.key.has_value() && *stage.key == "麼") {
      applyDefaultSlotOverride(stage.startSlots);
      applyDefaultSlotOverride(stage.endSlots);
    }

    const double stage_start = stage.stageFirst;
    const double stage_end = stage.stageEndEx;
    const bool consonant_mode = isConsonantSymbol(stage.stageType, stage.key);

    std::optional<bool> high_f0;
    if (consonant_mode && stage.startSlots.size() > 1 &&
        stage.startSlots[1].has_value()) {
      const size_t t_index =
          stage.uFirst > 0 ? static_cast<size_t>(stage.uFirst) : 0;
      high_f0 = f0_at(t_index) > (*stage.startSlots[1])[1] * stage.tractScale;
    }
    const bool do_lh =
        consonant_mode &&
        (high_f0.has_value() ? stage.stageType == StageType::VoicedConsonant
                             : false);
    const bool do_f1 = consonant_mode && high_f0.has_value() && !*high_f0;

    VocalControls stage_controls = plan.controls;
    if (do_lh && consonant_mode) {
      stage_controls.preserveLowHarmonics = true;
    }

    const bool use_note_end =
        stage.stageType == StageType::VoicedCore && stage.hasNoteEndEx &&
        !(stage.endKey.has_value() && !nasalKeyStart(*stage.endKey));
    const double morph_start = stage_start;
    const double morph_end = use_note_end ? stage.noteEndEx : stage_end;
    const auto stage_start_slots = toSlot3(stage.startSlots);
    const auto stage_end_slots = toSlot3(stage.endSlots);
    const auto stage_left_slots = toSlot3(stage.leftSlots);
    const bool precompute_trimmed_slots = do_f1 && consonant_mode;
    std::array<std::vector<std::optional<Slot3>>, 3> trimmed_start_modes;
    std::array<std::vector<std::optional<Slot3>>, 3> trimmed_end_modes;
    std::array<std::vector<std::optional<Slot3>>, 3> trimmed_left_modes;
    if (precompute_trimmed_slots) {
      constexpr std::array<double, 3> kTrimModeMorphs = {0.0, 0.5, 1.0};
      for (size_t mode = 0; mode < kTrimModeMorphs.size(); ++mode) {
        trimmed_start_modes[mode] = toSlot3(trimConsonantSlots(
            stage.startSlots, kTrimModeMorphs[mode], stage.stageType));
        trimmed_end_modes[mode] = toSlot3(trimConsonantSlots(
            stage.endSlots, kTrimModeMorphs[mode], stage.stageType));
        if (stage.hasLeftSlots) {
          trimmed_left_modes[mode] = toSlot3(trimConsonantSlots(
              stage.leftSlots, kTrimModeMorphs[mode], stage.stageType));
        }
      }
    }
    bool voiced_cache_valid = false;
    const void* voiced_cached_start = nullptr;
    const void* voiced_cached_end = nullptr;
    double voiced_cached_morph = 0.0;
    double voiced_cached_tract = 0.0;
    double voiced_cached_f0 = 0.0;
    double voiced_cached_row_mult = 0.0;
    double voiced_cached_tail_fade = 0.0;
    bool cf_cache_valid = false;
    const void* cf_cached_start = nullptr;
    const void* cf_cached_end = nullptr;
    double cf_cached_morph = 0.0;
    double cf_cached_tract = 0.0;

    for (double t = stage.uFirst; t < stage.uEndEx; t++) {
      const size_t t_index =
          t > 0 ? static_cast<size_t>(t) : static_cast<size_t>(0);
      const double morph =
          originalSpectralTransitionFraction(ctl, t, morph_start, morph_end);
      const bool use_left =
          stage.hasLeftSlots && stage.hasSplitSample && t < stage.splitSample;
      if (stage.hasVoicedLane && t_index < owners.size() &&
          owners[t_index] == stage.sidx && t_index < total) {
        const std::vector<std::optional<Slot3>>* start3 = &stage_start_slots;
        const std::vector<std::optional<Slot3>>* end3 = &stage_end_slots;
        const std::vector<std::optional<Slot3>>* left3 = &stage_left_slots;
        if (precompute_trimmed_slots) {
          const size_t mode = morph < 0.3 ? 0 : (morph < 0.7 ? 1 : 2);
          start3 = &trimmed_start_modes[mode];
          end3 = &trimmed_end_modes[mode];
          if (stage.hasLeftSlots) {
            left3 = &trimmed_left_modes[mode];
          }
        }
        const double band_f0 = f0_at(t_index);
        const double tract = stage.tractScale;
        const bool double_row =
            stage.key.has_value() && *stage.key == "骊" &&
            (stage.stageType == StageType::VoicedConsonant ||
             stage.stageType == StageType::VoicedConsonantToVowel) &&
            high_f0.has_value() && *high_f0;
        const double row_mult = double_row ? 2.0 : 1.0;
        const double fade_raw = (stage.stageEndEx - t) / kLowHarmonicTail;
        const double tail_fade =
            std::isnan(fade_raw)
                ? kNan
                : (fade_raw < 0 ? 0.0 : (fade_raw > 1 ? 1.0 : fade_raw));
        const auto& slots_start = use_left ? *left3 : *start3;
        const auto& slots_end = use_left ? *left3 : *end3;
        const bool trimmed_active = do_f1 && consonant_mode;
        const bool voiced_hit =
            !trimmed_active && voiced_cache_valid &&
            &slots_start == voiced_cached_start &&
            &slots_end == voiced_cached_end && morph == voiced_cached_morph &&
            tract == voiced_cached_tract && band_f0 == voiced_cached_f0 &&
            row_mult == voiced_cached_row_mult &&
            tail_fade == voiced_cached_tail_fade;
        if (!voiced_hit) {
          fillVocalBandWeights(voiced_weights,
                               slots_start,
                               slots_end,
                               morph,
                               tract,
                               band_f0,
                               ref_f0,
                               stage_controls,
                               gains,
                               row_mult,
                               &tail_fade,
                               true);
          if (trimmed_active) {
            voiced_cache_valid = false;
          } else {
            voiced_cache_valid = true;
            voiced_cached_start = &slots_start;
            voiced_cached_end = &slots_end;
            voiced_cached_morph = morph;
            voiced_cached_tract = tract;
            voiced_cached_f0 = band_f0;
            voiced_cached_row_mult = row_mult;
            voiced_cached_tail_fade = tail_fade;
          }
        }
        push_voiced(t_index, phase_at(t_index), row_mult);
      }
      if (stage.hasCfLane && t >= stage.cfLaneFirst && t < stage.cfLaneEndEx &&
          t_index < total) {
        const auto& clear_start =
            use_left ? stage_left_slots : stage_start_slots;
        const auto& clear_end = use_left ? stage_left_slots : stage_end_slots;
        const bool cf_hit = cf_cache_valid && &clear_start == cf_cached_start &&
                            &clear_end == cf_cached_end &&
                            morph == cf_cached_morph &&
                            stage.tractScale == cf_cached_tract;
        if (!cf_hit) {
          fillClearBandWeights(cf_weights,
                               clear_start,
                               clear_end,
                               morph,
                               stage.tractScale,
                               &cf_active_lo,
                               &cf_active_hi);
          cf_cache_valid = true;
          cf_cached_start = &clear_start;
          cf_cached_end = &clear_end;
          cf_cached_morph = morph;
          cf_cached_tract = stage.tractScale;
        }
        push_cf(t_index, t);
      }
    }
  }
  flush_voiced_add();
  flush_cf_add();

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
    const auto tail_start_slots = toSlot3(stage.startSlots);
    const auto tail_end_slots = toSlot3(stage.endSlots);
    for (double t = end_ex; t < end_ex + tail && t < static_cast<double>(total);
         t++) {
      const size_t t_index = static_cast<size_t>(t);
      const double morph = originalSpectralTransitionFraction(
          ctl, t, stage.stageFirst, stage.stageEndEx);
      fillVocalBandWeights(voiced_weights,
                           tail_start_slots,
                           tail_end_slots,
                           morph,
                           stage.tractScale,
                           f0_at(t_index),
                           ref_f0,
                           plan.controls,
                           gains,
                           1.0,
                           nullptr,
                           true);
      push_tail(t_index, phase_at(t_index));
    }
  }
  flush_tail_replace();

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
