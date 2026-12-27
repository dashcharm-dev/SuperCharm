#pragma once
#include "supercharm/engine/recorded_timbre.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "supercharm/engine/assets.h"
#include "supercharm/engine/expand.h"
#include "supercharm/engine/render.h"
#include "supercharm/engine/scoreplan.h"
#include "supercharm/engine/spectral_parameters.h"
#include "supercharm/engine/timbre_curves.h"
#include "supercharm/engine/timbre_model.h"

namespace supercharm::engine {

struct SynthNote {
  std::string id;
  std::string lyric;
  double midi = 60.0;
  double start_seconds = 0.0;
  double end_seconds = 0.0;
  double transition_left_seconds = 0.0;
  double transition_right_seconds = 0.0;
  bool put_clear_in_previous_note = false;
  bool coda_stage = false;
  std::optional<double> early_end_seconds;
  std::optional<double> attack_seconds;
  std::optional<double> release_seconds;
};

struct SynthPitchNote {
  double midi = 60.0;
  double start_seconds = 0.0;
  double end_seconds = 0.0;
  double transition_left_seconds = 0.0;
  double transition_right_seconds = 0.0;
};

struct VoiceSlotParams {
  double formant_width = 3.0;
  double high_formant_shift = -0.2;
  double height = 150.1;
  bool preserve_low_harmonics = true;
  double first_harmonic_gain = 1.32;
  double second_harmonic_gain = 1.32;
  bool filter_follows_frequency = false;
};

struct TechniqueEvent {
  std::string type;
  double start = 0.0;
  double end = 0.0;
  double peak = 0.0;
  double rate = 0.0;
  double phase = 0.0;
  double sharp = 0.0;
  double peak_at = 0.0;
  double sine_ratio = 1.0;
  bool increase = false;
};

struct FollowingTransitionParams {
  bool enabled = false;
  std::string start_key;
  std::string end_key;
  double duration = 0.0;
  bool continues_from_left = false;
  bool continues_to_right = false;
};

struct CoreContinuationParams {
  bool from_left = false;
  bool to_right = false;
};

struct SynthPitchCurvePoint {
  double time_seconds = 0.0;
  double midi_pitch = 60.0;
  double interpolation = 0.0;
};

struct SynthesisRequest {
  double sample_rate = 16000.0;
  double total_seconds = 0.0;
  std::string voicebank;
  std::vector<SynthNote> notes;
  std::vector<SynthPitchNote> pitch_notes;
  std::vector<SynthPitchCurvePoint> pitch_curve;
  VoiceSlotParams voice;
  std::optional<TimbreCurves> vocal_timbre;
  std::optional<RecordedTimbre> recorded_timbre;
  Gains timbre_filter;
  std::vector<TechniqueEvent> techniques;
  double clear_consonant_gain = 1.0;
  std::map<std::string, FollowingTransitionParams> following_transitions;
  std::map<std::string, CoreContinuationParams> core_continuations;
  BakedMap baked_stages;
  // Phoneme specs keyed by note id (frontends perform G2P and template
  // expansion before sending a request).
  std::map<std::string, std::vector<SpecEntry>> phoneme_specs;
};

struct SynthesisResult {
  double sample_rate = 16000.0;
  std::vector<double> samples;
  double peak = 0.0;
  std::size_t stages = 0;
  std::size_t notes = 0;
};

std::optional<SynthesisResult> synthesize(
    const SynthesisRequest& request,
    const VoicebankAssets& voicebank,
    const TimbreModel& vocal_model,
    const TimbreModel& fricative_model,
    std::string* error = nullptr,
    const TimbreResponseEvaluator* evaluator = nullptr);

// Vocal model may be omitted when request.vocal_timbre is provided; the exact
// matrix is then generated on the fly for this synthesis and discarded.
std::optional<SynthesisResult> synthesize(
    const SynthesisRequest& request,
    const VoicebankAssets& voicebank,
    const TimbreModel* vocal_model,
    const TimbreModel& fricative_model,
    std::string* error = nullptr,
    const TimbreResponseEvaluator* evaluator = nullptr);

}  // namespace supercharm::engine
