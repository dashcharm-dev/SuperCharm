#include <cmath>
#include <iostream>
#include <string>

#include "insight/init.h"
#include "supercharm/engine/acceleration_matrix.h"
#include "supercharm/engine/assets.h"
#include "supercharm/engine/synthesis.h"

int main(int argc, char** argv) {
  if (argc < 4) {
    std::cout << "usage: synthesis_smoke_test <voicebank-dir> <vocal-model> "
                 "<fricative-model>\n";
    return 0;
  }
  try {
    ins::init();
    auto voicebank = supercharm::engine::loadVoicebankAssets(argv[1]);
    if (!voicebank.has_value()) {
      std::cerr << "failed to load voicebank assets from " << argv[1] << "\n";
      return 1;
    }
    std::string lyric;
    std::string pinyin;
    for (const auto& entry : voicebank->lexicon) {
      for (const auto& candidate : entry.second) {
        if (voicebank->templates.find(candidate) !=
            voicebank->templates.end()) {
          lyric = entry.first;
          pinyin = candidate;
          break;
        }
      }
      if (!lyric.empty()) {
        break;
      }
    }
    if (lyric.empty()) {
      std::cerr
          << "no lyric with a matching stage template found in voicebank\n";
      return 1;
    }

    const auto matrices =
        supercharm::engine::load_voicebank_acceleration_matrices(
            argv[1], argv[2], argv[3]);
    if (!matrices.vocal.has_value() || !matrices.fricative.has_value()) {
      std::cerr << "failed to load acceleration matrices: " << matrices.error
                << "\n";
      return 1;
    }
    const auto& vocal_model = *matrices.vocal;
    const auto& fricative_model = *matrices.fricative;

    supercharm::engine::SynthesisRequest request;
    supercharm::engine::SynthNote note;
    note.id = "n0";
    note.lyric = lyric;
    note.midi = 60.0;
    note.start_seconds = 0.05;
    note.end_seconds = 0.55;
    note.transition_left_seconds = 0.04;
    note.transition_right_seconds = 0.04;
    request.notes.push_back(note);
    request.total_seconds = 0.7;

    std::string error;
    auto result = supercharm::engine::synthesize(
        request, *voicebank, vocal_model, fricative_model, &error);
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
    std::cout << "lyric=" << lyric << " pinyin=" << pinyin
              << " samples=" << result->samples.size()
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
