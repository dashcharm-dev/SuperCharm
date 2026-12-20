#include "supercharm/engine/synthesis.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "supercharm/engine/laneenv.h"
#include "supercharm/engine/pitch.h"
#include "supercharm/engine/render.h"
#include "supercharm/engine/renderdeps.h"
#include "supercharm/engine/scoreplan.h"
#include "supercharm/engine/stagelayout.h"

namespace supercharm::engine {
namespace {

constexpr double kSampleRate = 16000.0;
constexpr double kReferenceHeight = 178.0;

LayoutStageInput stage_to_layout(const ExpandStage& stage) {
  LayoutStageInput out;
  out.i = stage.i;
  out.hasNote = true;
  out.note = stage.note;
  out.hasStageType = true;
  out.stageType = stage.stageType;
  out.hasKey = true;
  out.key = stage.key;
  out.geo = stage.geo;
  out.transGeo = stage.transGeo;
  out.hasPlacementStr = true;
  out.placementStr = stage.placement;
  out.indexInPlacement = 0;
  out.isClearLane = stage.isClearLane;
  out.isFollowingTransition = false;
  if (stage.volumeEnvelope.has_value()) {
    out.volumeEnvelope = *stage.volumeEnvelope;
  }
  out.baked = stage.kind == 1;
  out.hasCfGeo = true;
  out.cfGeo = stage.cfGeo;
  out.hasPreVoicedGeo = true;
  out.preVoicedGeo = stage.preVoicedGeo;
  out.continuesFromLeft = stage.continuesFromLeft;
  out.continuesToRight = stage.continuesToRight;
  out.startKey = stage.startKey;
  out.endKey = stage.endKey;
  out.startInfluencer = stage.startInfluencer;
  out.endInfluencer = stage.endInfluencer;
  out.startInfluence = stage.startInfluence;
  out.endInfluence = stage.endInfluence;
  out.sct = stage.sct;
  out.ect = stage.ect;
  out.scf = stage.scf;
  out.ecf = stage.ecf;
  out.attackSeconds = stage.attackSeconds;
  out.releaseSeconds = stage.releaseSeconds;
  out.noteDurationSeconds = stage.noteDurationSeconds;
  out.beatToSec = stage.beatToSec;
  out.ftFromSegment = stage.ftFromSegment;
  out.ftStandalone = stage.ftStandalone;
  out.codaStage = stage.hasCodaStage;
  return out;
}

LaneSpan lane_span_of(const Span& span) {
  LaneSpan out;
  out.first = span.first;
  out.last = span.last;
  out.hasEndEx = true;
  out.endEx = span.endEx;
  out.hasEndExclusive = true;
  out.endExclusive = span.endEx;
  return out;
}

SourcePlanStage source_stage_of(const PlanStageOut& stage) {
  SourcePlanStage out;
  out.hasOriginalStage = stage.originalStage;
  if (stage.voicedSamples.has_value()) {
    out.voicedSamples = lane_span_of(*stage.voicedSamples);
  }
  if (stage.cfSamples.has_value()) {
    out.cfSamples = lane_span_of(*stage.cfSamples);
  }
  out.samples = lane_span_of(stage.samples);
  out.symbol = stage.symbol;
  out.stageType = stage.symbol;
  out.key = stage.key;
  out.endKey = stage.endKey;
  if (!stage.note.empty()) {
    out.note = stage.note;
  }
  out.cfGeo = stage.cfGeo;
  if (stage.hasSplitSample) {
    out.splitSample = stage.splitSample;
  }
  out.ftFromSegment = stage.ftFromSegment;
  out.afterPlatform = stage.afterPlatform;
  if (stage.hasFtLeftReleaseSamples) {
    out.ftLeftReleaseSamples = stage.ftLeftReleaseSamples;
  }
  if (stage.hasCfEnvelope) {
    out.cfEnvelope = stage.cfEnvelope;
  }
  out.volumeEnvelope = stage.volumeEnvelope;
  return out;
}

ChainInput chain_input_of(const VoicedChainOut& chain) {
  ChainInput out;
  if (chain.hasAttack) {
    ChainEdge edge;
    edge.continuousFirstSample = chain.attack.continuousFirstSample;
    edge.continuousEndExclusiveSample =
        chain.attack.continuousEndExclusiveSample;
    edge.cross = chain.attack.cross;
    if (chain.attack.hasAttackPow) {
      edge.attackPow = chain.attack.attackPow;
    }
    out.attack = edge;
  }
  if (chain.hasRelease) {
    ChainEdge edge;
    edge.continuousFirstSample = chain.release.continuousFirstSample;
    edge.continuousEndExclusiveSample =
        chain.release.continuousEndExclusiveSample;
    out.release = edge;
  }
  return out;
}

OwnerStage owner_stage_of(const PlanStageOut& stage) {
  OwnerStage out;
  if (stage.voicedSamples.has_value()) {
    out.hasVoicedSamples = true;
    out.voicedSamples = *stage.voicedSamples;
  } else if (stage.hasVoicedLane) {
    out.hasVoicedLane = true;
    out.laneFirst = stage.voicedLaneFirst;
    out.laneEndEx = stage.voicedLaneEndEx;
  }
  out.hasSrcPhonemeIndex = true;
  out.srcPhonemeIndex = stage.srcPhonemeIndex;
  out.hasSidx = true;
  out.sidx = stage.sidx;
  out.i = stage.i;
  return out;
}

std::optional<std::vector<double>> render_voice(
    const SynthesisRequest& request,
    const VoicebankAssets& voicebank,
    const std::vector<ScoreNoteIn>& score_notes,
    const std::map<std::string, std::vector<SpecEntry>>& spec_table,
    const std::vector<ExpandStage>& stage_records,
    double total,
    const PitchEvaluator& pitch,
    const TimbreModel& vocal_model,
    const TimbreModel& fricative_model,
    std::string* error,
    const TimbreResponseEvaluator* evaluator) {
  const auto fail = [&](std::string message) {
    if (error) {
      *error = std::move(message);
    }
    return std::optional<std::vector<double>>(std::nullopt);
  };

  VocalControls controls;
  controls.formantWidth = request.voice.formant_width;
  controls.filterFollowsFrequency = request.voice.filter_follows_frequency;
  controls.preserveLowHarmonics = request.voice.preserve_low_harmonics;
  controls.firstHarmonicGain = request.voice.first_harmonic_gain;
  controls.secondHarmonicGain = request.voice.second_harmonic_gain;
  const double voiced_gain = 1.0;
  const double unvoiced_gain = request.clear_consonant_gain;

  ScorePlanOptions plan_options;
  plan_options.sampleRate = kSampleRate;
  plan_options.total = total;
  plan_options.formantWidth = request.voice.formant_width;
  plan_options.highFormantShift = request.voice.high_formant_shift;
  plan_options.referenceHeight = kReferenceHeight;
  plan_options.height = request.voice.height;
  plan_options.scoreNotes = score_notes;
  plan_options.stageRecords.reserve(stage_records.size());
  for (const auto& stage : stage_records) {
    plan_options.stageRecords.push_back(stage_to_layout(stage));
    if (!request.baked_stages.empty() && !stage.note.empty() &&
        stage.stageType == "普通声带音") {
      plan_options.nucleusOverride[stage.note] += 1.0;
    }
  }
  plan_options.specTable = spec_table;
  plan_options.foundationPhones = voicebank.foundation;
  auto plan_result = buildScorePlan(plan_options);
  if (!plan_result.has_value() || !plan_result->plan.has_value()) {
    return fail(
        "failed to build the synthesis plan; check note timings, phoneme "
        "metadata, and voicebank foundation data");
  }
  const BuildPlanResult& plan = *plan_result->plan;

  auto pitch_tables = buildPitchTables(pitch, total, 0, kSampleRate);
  if (!pitch_tables.has_value()) {
    return fail(
        "failed to build pitch tables; check note timings and pitch "
        "transitions");
  }
  std::vector<double> f0 = pitch_tables->fundamentalHertz;

  std::vector<double> trill_phase_add;
  constexpr bool kTrillPhase = true;
  constexpr bool kWobCos = true;
  for (const TechniqueEvent& technique : request.techniques) {
    const double first =
        std::max(0.0, std::round(technique.start * kSampleRate));
    const double last =
        std::min(total, std::round(technique.end * kSampleRate));
    if (!(last - first > 3)) {
      continue;
    }
    if (technique.type == "trill") {
      const double semis = technique.peak;
      const double rate = technique.rate;
      const double phase_beats = technique.phase;
      constexpr double kRateMul = 8.8;
      constexpr double kLinMul = 0.22;
      constexpr double kLinExp = 1.75;
      const double dome_start = technique.start;
      const double dome_peak =
          technique.peak_at != 0 ? technique.peak_at : technique.start;
      const double dome_end = technique.end;
      const double dome_exp = 5.0 * technique.sharp;
      const bool want_phase = kTrillPhase && technique.sine_ratio >= 1.0;
      double random_state = technique.phase * 1e6 +
                            std::round(technique.rate * 1e4) + 2654435769.0;
      const int64_t first_i = static_cast<int64_t>(first);
      const int64_t last_i = static_cast<int64_t>(last);
      for (int64_t i = first_i; i < last_i; i++) {
        const double local_time = (i - first_i) / kSampleRate;
        const double phase = rate * local_time * kRateMul + phase_beats;
        const double sine = std::sin(TWO_PI * phase);
        double wobble = sine;
        if (technique.sine_ratio < 1.0) {
          const double x = random_state * 1664525.0 + 1013904223.0;
          const uint32_t u32 =
              static_cast<uint32_t>(std::fmod(std::floor(x), 4294967296.0));
          random_state = static_cast<double>(u32);
          const double unit =
              (static_cast<double>(u32) / 4294967296.0) * 2.0 - 1.0;
          wobble =
              technique.sine_ratio * sine + (1.0 - technique.sine_ratio) * unit;
        }
        double dome = 1.0;
        if (dome_end > dome_peak) {
          const double abs_time = i / kSampleRate;
          double x;
          if (abs_time <= dome_start) {
            x = 0.0;
          } else if (abs_time <= dome_peak) {
            x = (abs_time - dome_start) /
                (dome_peak - dome_start != 0 ? dome_peak - dome_start : 1e-9);
          } else {
            x = (dome_end - abs_time) /
                (dome_end - dome_peak != 0 ? dome_end - dome_peak : 1e-9);
          }
          x = x < 0 ? 0 : (x > 1 ? 1 : x);
          dome = std::pow(std::sin(JS_PI * x / 2), dome_exp);
        }
        const double amp =
            kLinMul * std::pow(std::max(0.0, semis), kLinExp) * dome;
        if (want_phase) {
          const double mod_hz = rate * kRateMul;
          if (mod_hz > 1e-9) {
            if (trill_phase_add.empty()) {
              trill_phase_add.assign(static_cast<size_t>(std::max(0.0, total)),
                                     0.0);
            }
            const double wobble_phase =
                kWobCos ? -std::cos(TWO_PI * phase) : wobble;
            trill_phase_add[static_cast<size_t>(i)] +=
                (f0[static_cast<size_t>(i)] * amp * wobble_phase) / mod_hz;
          }
        } else {
          f0[static_cast<size_t>(i)] *= 1.0 + amp * wobble;
        }
      }
    } else if (technique.type == "frequency") {
      constexpr double kSemiMul = 4.0;
      const double semis =
          technique.peak * kSemiMul * (technique.increase ? 1.0 : -1.0);
      const double peak = std::max(
          first + 1,
          std::min(last - 1,
                   std::round((technique.peak_at != 0 ? technique.peak_at
                                                      : technique.start) *
                              kSampleRate)));
      const double sharp = technique.sharp;
      const bool use_cos = (!(sharp > 0) || std::fabs(sharp - 1.0) < 1e-9);
      const int64_t first_i = static_cast<int64_t>(first);
      const int64_t last_i = static_cast<int64_t>(last);
      const int64_t peak_i = static_cast<int64_t>(peak);
      for (int64_t i = first_i; i < last_i; i++) {
        const double x = (i < peak_i)
                             ? static_cast<double>(i - first_i) /
                                   static_cast<double>(peak_i - first_i)
                             : static_cast<double>(last_i - i) /
                                   static_cast<double>(last_i - peak_i);
        const double clamped = x < 0 ? 0 : (x > 1 ? 1 : x);
        const double shape = use_cos
                                 ? (1.0 - std::cos(JS_PI * clamped)) / 2.0
                                 : std::pow(clamped, sharp > 0 ? sharp : 1.0);
        f0[static_cast<size_t>(i)] *= std::pow(2.0, (semis * shape) / 12.0);
      }
    }
  }

  std::vector<OwnerStage> owner_stages;
  owner_stages.reserve(plan.stages.size());
  for (const auto& stage : plan.stages) {
    owner_stages.push_back(owner_stage_of(stage));
  }
  std::vector<double> owners = buildVoicedOwners(owner_stages, total, 0);
  auto cache_phases = buildVocalCachePhaseTable(f0, owners, kSampleRate, 0.0);
  if (!cache_phases.has_value()) {
    return fail("failed to build vocal cache phase table");
  }
  if (!trill_phase_add.empty()) {
    for (size_t i = 0; i < cache_phases->size(); i++) {
      (*cache_phases)[i] += trill_phase_add[i];
    }
  }

  std::vector<SourcePlanStage> source_stages;
  source_stages.reserve(plan.stages.size());
  for (const auto& stage : plan.stages) {
    source_stages.push_back(source_stage_of(stage));
  }
  std::vector<ChainInput> chains;
  chains.reserve(plan.chains.size());
  for (const auto& chain : plan.chains) {
    chains.push_back(chain_input_of(chain));
  }
  EdgeShape edge;
  edge.sinAttack = true;
  edge.cosRelease = true;
  auto voiced_control = buildSourceLaneEnvelope(
      source_stages, chains, total, 0, kSampleRate, true, &edge);
  if (!voiced_control.has_value()) {
    return fail("failed to build voiced lane envelope");
  }
  auto cf_control = buildSourceLaneEnvelope(
      source_stages, chains, total, 0, kSampleRate, false, nullptr);
  if (!cf_control.has_value()) {
    return fail("failed to build clear consonant lane envelope");
  }

  std::map<double, MorphCtl> morph_ctl;
  for (const auto& stage : plan.stages) {
    MorphCtl ctl;
    ctl.isSelfLoop = stage.selfLoop;
    ctl.startControlTime = stage.startControlTime;
    ctl.endControlTime = stage.endControlTime;
    ctl.startControlFrequency = stage.startControlFrequency;
    ctl.endControlFrequency = stage.endControlFrequency;
    morph_ctl[stage.i] = ctl;
  }

  RenderPlan render_plan;
  render_plan.total = total;
  render_plan.controls = controls;
  render_plan.voiced_gain = voiced_gain;
  render_plan.unvoiced_gain = unvoiced_gain;
  render_plan.stages = plan.stages;
  render_plan.gains = request.timbre_filter;

  RenderTables tables;
  tables.cache_phases = std::move(*cache_phases);
  tables.f0 = std::move(f0);
  tables.owners = std::move(owners);
  tables.voiced_control = std::move(*voiced_control);
  tables.cf_control = std::move(*cf_control);

  auto render_out = render(
      render_plan, tables, vocal_model, fricative_model, &morph_ctl, evaluator);
  if (!render_out.has_value()) {
    return fail("failed to render synthesis output");
  }
  return std::move(render_out->mix);
}

}  // namespace

std::optional<SynthesisResult> synthesize(
    const SynthesisRequest& request,
    const VoicebankAssets& voicebank,
    const TimbreModel& vocal_model,
    const TimbreModel& fricative_model,
    std::string* error,
    const TimbreResponseEvaluator* evaluator) {
  return synthesize(
      request, voicebank, &vocal_model, fricative_model, error, evaluator);
}

std::optional<SynthesisResult> synthesize(
    const SynthesisRequest& request,
    const VoicebankAssets& voicebank,
    const TimbreModel* vocal_model,
    const TimbreModel& fricative_model,
    std::string* error,
    const TimbreResponseEvaluator* evaluator) {
  const auto fail = [&](std::string message) {
    if (error) {
      *error = std::move(message);
    }
    return std::optional<SynthesisResult>(std::nullopt);
  };

  if (!std::isfinite(request.sample_rate) ||
      request.sample_rate != kSampleRate) {
    return fail("unsupported sample rate " +
                std::to_string(request.sample_rate) +
                "; supported sample rate: 16000");
  }
  if (!request.vocal_timbre.has_value() && vocal_model == nullptr) {
    return fail(
        "missing vocal timbre: include a \"timbre\" object with the six "
        "timbre curves in the synthesis request");
  }
  if (!std::isfinite(request.clear_consonant_gain)) {
    return fail("clear_consonant_gain must be finite, got " +
                std::to_string(request.clear_consonant_gain));
  }
  if (!std::isfinite(request.total_seconds) || request.total_seconds < 0.0) {
    return fail("invalid total_seconds: got " +
                std::to_string(request.total_seconds) +
                "; expected a non-negative finite number (0 derives the "
                "length from notes)");
  }
  for (size_t i = 0; i < request.notes.size(); i++) {
    const SynthNote& note = request.notes[i];
    if (!std::isfinite(note.midi) || !std::isfinite(note.start_seconds) ||
        !std::isfinite(note.end_seconds)) {
      return fail("note[" + std::to_string(i) +
                  "] has non-finite timing or pitch values");
    }
    if (note.lyric.empty()) {
      continue;
    }
    if (note.id.empty()) {
      return fail("note[" + std::to_string(i) +
                  "] has an empty id; note ids must be non-empty strings");
    }
    if (!(note.end_seconds > note.start_seconds)) {
      return fail("note[" + std::to_string(i) + "] \"" + note.id +
                  "\" has a non-positive duration: start_seconds=" +
                  std::to_string(note.start_seconds) +
                  ", end_seconds=" + std::to_string(note.end_seconds));
    }
  }
  for (size_t i = 0; i < request.pitch_notes.size(); i++) {
    const SynthPitchNote& note = request.pitch_notes[i];
    if (!std::isfinite(note.midi) || !std::isfinite(note.start_seconds) ||
        !std::isfinite(note.end_seconds)) {
      return fail("pitch_notes[" + std::to_string(i) +
                  "] has non-finite timing or pitch values");
    }
    if (!(note.end_seconds > note.start_seconds)) {
      return fail("pitch_notes[" + std::to_string(i) +
                  "] has a non-positive duration: start_seconds=" +
                  std::to_string(note.start_seconds) +
                  ", end_seconds=" + std::to_string(note.end_seconds));
    }
  }
  double total_seconds = request.total_seconds;
  if (total_seconds <= 0.0) {
    total_seconds = 0.0;
    for (const auto& note : request.notes) {
      total_seconds = std::max(total_seconds, note.end_seconds);
    }
  }
  const double total = std::round(total_seconds * kSampleRate);
  if (!std::isfinite(total) || total < 0 || total > 9007199254740991.0) {
    return fail("invalid synthesis length derived from total_seconds=" +
                std::to_string(total_seconds));
  }

  std::vector<ExpandNoteIn> notes_in;
  std::vector<ScoreNoteIn> score_notes;
  std::map<std::string, SynthNote> note_by_id;
  for (size_t i = 0; i < request.notes.size(); i++) {
    const auto& note = request.notes[i];
    if (note.lyric.empty()) {
      continue;
    }
    if (note_by_id.find(note.id) != note_by_id.end()) {
      return fail("note[" + std::to_string(i) + "] has duplicate id \"" +
                  note.id + "\"; note ids must be unique");
    }
    ExpandNoteIn expand_note;
    expand_note.id = note.id;
    expand_note.lyric = note.lyric;
    expand_note.hasMidi = true;
    expand_note.midi = note.midi;
    expand_note.codaStage = note.coda_stage;
    expand_note.putClearNotFalse = true;
    expand_note.startSeconds = note.start_seconds;
    expand_note.endSeconds = note.end_seconds;
    notes_in.push_back(expand_note);

    ScoreNoteIn score_note;
    score_note.id = note.id;
    score_note.lyric = note.lyric;
    score_note.startSeconds = note.start_seconds;
    score_note.endSeconds = note.end_seconds;
    score_note.putClearInPreviousNote = note.put_clear_in_previous_note;
    if (note.early_end_seconds.has_value() &&
        std::isfinite(*note.early_end_seconds) && *note.early_end_seconds > 0) {
      score_note.earlyEndSeconds = *note.early_end_seconds;
    }
    score_notes.push_back(score_note);
    note_by_id[note.id] = note;
  }

  if (score_notes.empty()) {
    SynthesisResult result;
    result.sample_rate = kSampleRate;
    result.samples.assign(static_cast<size_t>(total), 0.0);
    result.peak = 0.0;
    result.stages = 0;
    result.notes = 0;
    return result;
  }

  FtFlags ft_flags;
  for (const auto& entry : request.following_transitions) {
    FtFlag flag;
    flag.enabled = entry.second.enabled;
    flag.duration = entry.second.duration;
    flag.continuesFromLeft = entry.second.continues_from_left;
    flag.continuesToRight = entry.second.continues_to_right;
    ft_flags[entry.first] = flag;
  }
  std::optional<std::vector<ExpandStage>> stage_records_opt;
  if (!request.baked_stages.empty()) {
    stage_records_opt =
        expandNoteStagesFromBaked(notes_in, request.baked_stages, ft_flags);
    if (!stage_records_opt.has_value()) {
      return fail(
          "failed to expand baked note stages; check that every note has "
          "complete baked_stages entries");
    }
  } else {
    stage_records_opt = expandNoteStages(
        notes_in, voicebank.templates, voicebank.lexicon, ft_flags);
    if (!stage_records_opt.has_value()) {
      return fail(
          "failed to expand note stages; check that every lyric has a "
          "pronunciation and stage template in the voicebank");
    }
  }
  std::vector<ExpandStage>& stage_records = *stage_records_opt;

  for (auto& stage : stage_records) {
    if (stage.stageType != "过度声带音" ||
        stage.placement != "FollowingTransition") {
      continue;
    }
    auto it = request.following_transitions.find(stage.note);
    if (it == request.following_transitions.end() || !it->second.enabled) {
      continue;
    }
    if (!it->second.start_key.empty()) {
      stage.startKey = it->second.start_key;
    }
    if (!it->second.end_key.empty()) {
      stage.endKey = it->second.end_key;
    }
    if (std::isfinite(it->second.duration) && it->second.duration > 0) {
      stage.geo = it->second.duration + 100.0;
      stage.transGeo = 100.0;
      stage.ftFromSegment = true;
    }
  }

  if (!request.core_continuations.empty()) {
    std::set<std::string> notes_with_inserted_ft;
    for (const auto& stage : stage_records) {
      if (stage.placement == "FollowingTransition") {
        notes_with_inserted_ft.insert(stage.note);
      }
    }
    for (auto& stage : stage_records) {
      auto it = request.core_continuations.find(stage.note);
      if (it == request.core_continuations.end() ||
          stage.stageType != "普通声带音" ||
          notes_with_inserted_ft.count(stage.note) != 0 || stage.kind == 1) {
        continue;
      }
      stage.continuesFromLeft = it->second.from_left;
      stage.continuesToRight = it->second.to_right;
    }
  }

  for (auto& stage : stage_records) {
    auto it = note_by_id.find(stage.note);
    if (it == note_by_id.end()) {
      continue;
    }
    const SynthNote& note = it->second;
    if (note.attack_seconds.has_value() &&
        std::isfinite(*note.attack_seconds)) {
      stage.attackSeconds = std::max(0.0, *note.attack_seconds);
    }
    if (note.release_seconds.has_value() &&
        std::isfinite(*note.release_seconds)) {
      stage.releaseSeconds = std::max(0.0, *note.release_seconds);
    }
    if (note.attack_seconds.has_value() || note.release_seconds.has_value()) {
      stage.noteDurationSeconds = note.end_seconds - note.start_seconds;
      stage.beatToSec = 1.0;
    }
  }

  std::vector<std::string> lyrics;
  lyrics.reserve(score_notes.size());
  for (const auto& note : score_notes) {
    lyrics.push_back(note.lyric);
  }
  const std::map<std::string, PhonemeFields>* phoneme_fields =
      request.phoneme_fields.empty() ? nullptr : &request.phoneme_fields;
  auto spec_table =
      buildSpecTable(lyrics, voicebank.g2p, voicebank.lexicon, phoneme_fields);
  if (!spec_table.has_value()) {
    std::string message =
        "failed to build phoneme spec table; check the voicebank lexicon, "
        "G2P data, and optional phoneme_fields";
    for (const auto& lyric : lyrics) {
      const bool has_fields =
          phoneme_fields != nullptr &&
          phoneme_fields->find(lyric) != phoneme_fields->end();
      if (has_fields) {
        continue;
      }
      const auto lexicon_it = voicebank.lexicon.find(lyric);
      if (lexicon_it == voicebank.lexicon.end() || lexicon_it->second.empty()) {
        message += ": lyric \"" + lyric +
                   "\" is not in the lexicon and has no phoneme_fields entry";
        break;
      }
      const std::string& pinyin = lexicon_it->second.front();
      if (voicebank.g2p.syllables.find(pinyin) ==
          voicebank.g2p.syllables.end()) {
        message += ": lyric \"" + lyric + "\" maps to pinyin \"" + pinyin +
                   "\", which is not in G2P syllables, and the lyric has no "
                   "phoneme_fields entry";
        break;
      }
    }
    return fail(message);
  }

  std::vector<PitchNote> pitch_notes;
  if (!request.pitch_notes.empty()) {
    pitch_notes.reserve(request.pitch_notes.size());
    for (const auto& note : request.pitch_notes) {
      PitchNote pitch_note;
      pitch_note.midi = note.midi;
      pitch_note.startSeconds = note.start_seconds;
      pitch_note.endSeconds = note.end_seconds;
      pitch_note.hasOat = true;
      pitch_note.oat.hasLeft = true;
      pitch_note.oat.left = note.transition_left_seconds;
      pitch_note.oat.hasRight = true;
      pitch_note.oat.right = note.transition_right_seconds;
      pitch_notes.push_back(pitch_note);
    }
  } else {
    pitch_notes.reserve(score_notes.size());
    for (const auto& note : score_notes) {
      const SynthNote& source = note_by_id.at(note.id);
      PitchNote pitch_note;
      pitch_note.midi = source.midi;
      pitch_note.startSeconds = note.startSeconds;
      pitch_note.endSeconds = note.endSeconds;
      pitch_note.hasOat = true;
      pitch_note.oat.hasLeft = true;
      pitch_note.oat.left = source.transition_left_seconds;
      pitch_note.oat.hasRight = true;
      pitch_note.oat.right = source.transition_right_seconds;
      pitch_notes.push_back(pitch_note);
    }
  }
  std::optional<std::vector<PitchCurvePoint>> pitch_curve;
  if (!request.pitch_curve.empty()) {
    pitch_curve.emplace();
    pitch_curve->reserve(request.pitch_curve.size());
    for (size_t i = 0; i < request.pitch_curve.size(); i++) {
      const auto& source = request.pitch_curve[i];
      if (i > 0 &&
          !(source.time_seconds > request.pitch_curve[i - 1].time_seconds)) {
        return fail(
            "pitch_curve entries must be strictly increasing in time_seconds");
      }
      PitchCurvePoint point;
      point.timeSeconds = source.time_seconds;
      point.hasMidiPitch = true;
      point.midiPitch = source.midi_pitch;
      point.interpolation = source.interpolation;
      pitch_curve->push_back(point);
    }
  }
  PitchEvaluator pitch(pitch_notes, pitch_curve);

  std::optional<TimbreModel> generated_vocal;
  const TimbreModel* effective_vocal = vocal_model;
  if (effective_vocal == nullptr && request.vocal_timbre.has_value()) {
    generated_vocal.emplace(TimbreModel::from_timbre_curves(
        *request.vocal_timbre, fricative_model.place()));
    effective_vocal = &*generated_vocal;
  }
  if (effective_vocal == nullptr) {
    return fail(
        "missing vocal timbre: include a \"timbre\" object with the six "
        "timbre curves in the synthesis request");
  }
  std::string render_error;
  auto mix = render_voice(request,
                          voicebank,
                          score_notes,
                          *spec_table,
                          stage_records,
                          total,
                          pitch,
                          *effective_vocal,
                          fricative_model,
                          &render_error,
                          evaluator);
  if (!mix.has_value()) {
    return fail(render_error.empty() ? "synthesis failed" : render_error);
  }

  SynthesisResult result;
  result.sample_rate = kSampleRate;
  result.samples = std::move(*mix);
  result.peak = 0.0;
  for (double value : result.samples) {
    result.peak = std::max(result.peak, std::fabs(value));
  }
  result.stages = stage_records.size();
  result.notes = score_notes.size();
  return result;
}

}  // namespace supercharm::engine
