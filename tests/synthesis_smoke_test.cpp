#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "insight/init.h"
#include "supercharm/engine/assets.h"
#include "supercharm/engine/fricative_timbre_generator.h"
#include "supercharm/engine/synthesis.h"
#include "supercharm/engine/timbre_curves.h"
#include "supercharm/engine/timbre_model.h"
#include "tests/insight_test_runtime.h"

int main(int argc, char** argv) {
  if (argc < 3) {
    std::cout << "usage: synthesis_smoke_test <voicebank-dir> <timbre-json>\n";
    return 0;
  }
  try {
    supercharm::test_support::ensure_insight_initialized();
    auto voicebank = supercharm::engine::loadVoicebankAssets(argv[1]);
    if (!voicebank.has_value()) {
      std::cerr << "failed to load voicebank assets from " << argv[1] << "\n";
      return 1;
    }
    std::ifstream timbre_stream(argv[2], std::ios::binary);
    if (!timbre_stream) {
      std::cerr << "failed to open timbre JSON " << argv[2] << "\n";
      return 1;
    }
    const std::string timbre_text(
        (std::istreambuf_iterator<char>(timbre_stream)),
        std::istreambuf_iterator<char>());
    std::string error;
    auto timbre =
        supercharm::engine::parse_timbre_curves_text(timbre_text, &error);
    if (!timbre.has_value()) {
      std::cerr << "failed to parse timbre JSON: " << error << "\n";
      return 1;
    }
    const auto fricative_model =
        supercharm::engine::TimbreModel::from_fricative_source(
            supercharm::engine::resolve_fricative_source_path(argv[1]),
            ins::CPUPlace());

    supercharm::engine::SynthesisRequest request;
    request.vocal_timbre = std::move(*timbre);
    supercharm::engine::SynthNote note;
    note.id = "n0";
    note.lyric = "a";
    note.midi = 60.0;
    note.start_seconds = 0.05;
    note.end_seconds = 0.55;
    note.transition_left_seconds = 0.04;
    note.transition_right_seconds = 0.04;
    request.notes.push_back(note);
    request.total_seconds = 0.7;

    supercharm::engine::BakedNote baked;
    supercharm::engine::BakedSeg segment;
    segment.startKey = "a";
    segment.endKey = "a";
    segment.stageType = supercharm::engine::StageType::VoicedCore;
    segment.geo = 1000.0;
    segment.hasStartKey = true;
    segment.hasEndKey = true;
    segment.hasStageType = true;
    segment.hasGeo = true;
    baked.core.push_back(segment);
    request.baked_stages["n0"] = baked;

    supercharm::engine::SpecEntry spec;
    spec.sym = "a";
    spec.role = std::string("N");
    spec.natural = 0.1;
    spec.stretch = 1.0;
    request.phoneme_specs["n0"] = {spec};

    auto result = supercharm::engine::synthesize(
        request, *voicebank, nullptr, fricative_model, &error);
    if (!result.has_value()) {
      std::cerr << "synthesis failed: " << error << "\n";
      return 1;
    }
    size_t nonzero = 0;
    double energy = 0.0;
    for (double value : result->samples) {
      if (value != 0.0) {
        nonzero++;
      }
      energy += value * value;
    }
    std::cout << "samples=" << result->samples.size()
              << " stages=" << result->stages << " notes=" << result->notes
              << " peak=" << result->peak << " nonzero=" << nonzero
              << " rms=" << std::sqrt(energy / result->samples.size()) << "\n";
    if (result->samples.size() != 11200 || result->peak <= 0.0) {
      std::cerr << "unexpected synthesis output\n";
      return 1;
    }
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "synthesis_smoke_test failed: " << error.what() << "\n";
    return 1;
  }
}
