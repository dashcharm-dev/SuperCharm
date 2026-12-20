#include <gtest/gtest.h>

#include <string>

#include "supercharm/engine/assets.h"
#include "supercharm/engine/synthesis.h"
#include "supercharm/engine/timbre_model.h"

namespace {

supercharm::engine::SynthNote make_note(const std::string& id,
                                        const std::string& lyric) {
  supercharm::engine::SynthNote note;
  note.id = id;
  note.lyric = lyric;
  note.start_seconds = 0.0;
  note.end_seconds = 0.5;
  return note;
}

std::string validate(const supercharm::engine::SynthesisRequest& request) {
  const supercharm::engine::VoicebankAssets voicebank;
  const supercharm::engine::TimbreModel vocal_model;
  const supercharm::engine::TimbreModel fricative_model;
  std::string error;
  const auto result = supercharm::engine::synthesize(
      request, voicebank, vocal_model, fricative_model, &error);
  EXPECT_FALSE(result.has_value());
  return error;
}

TEST(SynthesisRequestValidationTest, RejectsNegativeTotalSeconds) {
  supercharm::engine::SynthesisRequest request;
  request.total_seconds = -1.0;
  request.notes.push_back(make_note("n0", "啊"));
  const std::string error = validate(request);
  EXPECT_NE(error.find("invalid total_seconds"), std::string::npos) << error;
  EXPECT_NE(error.find("-1.000000"), std::string::npos) << error;
}

TEST(SynthesisRequestValidationTest, RejectsDuplicateAndEmptyNoteIds) {
  {
    supercharm::engine::SynthesisRequest request;
    request.total_seconds = 1.0;
    request.notes.push_back(make_note("n0", "啊"));
    request.notes.push_back(make_note("n0", "啊"));
    const std::string error = validate(request);
    EXPECT_NE(error.find("duplicate id \"n0\""), std::string::npos) << error;
  }
  {
    supercharm::engine::SynthesisRequest request;
    request.total_seconds = 1.0;
    request.notes.push_back(make_note("", "啊"));
    const std::string error = validate(request);
    EXPECT_NE(error.find("empty id"), std::string::npos) << error;
  }
}

TEST(SynthesisRequestValidationTest, RejectsNonPositivePitchNote) {
  supercharm::engine::SynthesisRequest request;
  request.total_seconds = 1.0;
  supercharm::engine::SynthPitchNote pitch_note;
  pitch_note.midi = 60.0;
  pitch_note.start_seconds = 0.5;
  pitch_note.end_seconds = 0.1;
  request.pitch_notes.push_back(pitch_note);
  const std::string error = validate(request);
  EXPECT_NE(error.find("pitch_notes[0] has a non-positive duration"),
            std::string::npos)
      << error;
}

TEST(SynthesisRequestValidationTest, ReportsMissingPhonemeEntry) {
  supercharm::engine::SynthesisRequest request;
  request.total_seconds = 1.0;
  request.notes.push_back(make_note("n0", "啊"));
  supercharm::engine::BakedNote baked;
  supercharm::engine::BakedSeg segment;
  segment.startKey = "a";
  segment.endKey = "a";
  segment.stageType = "普通声带音";
  segment.geo = 1000.0;
  segment.hasStartKey = true;
  segment.hasEndKey = true;
  segment.hasStageType = true;
  segment.hasGeo = true;
  baked.core.push_back(segment);
  request.baked_stages["n0"] = baked;
  const std::string error = validate(request);
  EXPECT_NE(error.find("lyric \"啊\" is not in the lexicon"), std::string::npos)
      << error;
  EXPECT_NE(error.find("phoneme_fields"), std::string::npos) << error;
}

}  // namespace
