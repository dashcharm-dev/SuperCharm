#include <gtest/gtest.h>

#include <string>

#include "supercharm/engine/assets.h"
#include "supercharm/engine/synthesis.h"
#include "supercharm/engine/synthesis_json.h"
#include "supercharm/engine/timbre_model.h"
#include "supercharm/engine/voicedchain.h"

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

supercharm::engine::BakedNote make_baked_note() {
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
  return baked;
}

TEST(SynthesisRequestValidationTest, ReportsMissingFoundationPhoneAndNote) {
  supercharm::engine::SynthesisRequest request;
  request.total_seconds = 1.0;
  request.notes.push_back(make_note("n17", "a"));
  request.baked_stages["n17"] = make_baked_note();
  request.phoneme_specs["n17"].push_back({"a", "N", 0.1, 1.0});
  const std::string error = validate(request);
  EXPECT_NE(error.find("note \"n17\""), std::string::npos) << error;
  EXPECT_NE(error.find("start_key \"a\""), std::string::npos) << error;
  EXPECT_NE(error.find("not found in voicebank"), std::string::npos) << error;
}

TEST(SynthesisRequestValidationTest, ReportsInvalidVoicedStageGeometry) {
  supercharm::engine::ChainStageInput stage;
  stage.note = "n7";
  stage.hasVoicedSource = stage.hasOriginalStage = true;
  stage.stageType = supercharm::engine::StageType::VoicedCore;
  stage.geometryDuration = 0.5;
  std::string error;
  EXPECT_FALSE(supercharm::engine::compileVoicedChains({stage}, &error));
  EXPECT_NE(error.find("note \"n7\""), std::string::npos) << error;
  EXPECT_NE(error.find("voiced_core"), std::string::npos) << error;
  EXPECT_NE(error.find("duration >= 1"), std::string::npos) << error;
}

TEST(SynthesisRequestValidationTest, ReportsMissingBakedStages) {
  supercharm::engine::SynthesisRequest request;
  request.total_seconds = 1.0;
  request.notes.push_back(make_note("n0", "啊"));
  const std::string error = validate(request);
  EXPECT_NE(error.find("missing baked_stages"), std::string::npos) << error;
  EXPECT_NE(error.find("frontends must expand"), std::string::npos) << error;
}

TEST(SynthesisRequestValidationTest, ReportsMissingPhonemeSpecs) {
  supercharm::engine::SynthesisRequest request;
  request.total_seconds = 1.0;
  request.notes.push_back(make_note("n0", "啊"));
  request.baked_stages["n0"] = make_baked_note();
  const std::string error = validate(request);
  EXPECT_NE(error.find("missing phoneme_specs for note \"n0\""),
            std::string::npos)
      << error;
}

TEST(SynthesisRequestParsingTest, ParsesPhonemeSpecsPerNote) {
  const std::string json = R"json({
    "format": "supercharm-synthesis-request-v1",
    "notes": [
      {"id": "n0", "lyric": "啊", "start_seconds": 0.0, "end_seconds": 0.5}
    ],
    "phoneme_specs": {
      "n0": [
        {"sym": "ʔ", "role": "O", "natural": 0.07, "stretch": 0.0},
        {"sym": "a", "role": "N"},
        {"sym": "ŋ", "role": "C", "natural": 0.07, "stretch": 0.0}
      ]
    }
  })json";
  std::string error;
  const auto request =
      supercharm::engine::parse_synthesis_request_json(json, &error);
  ASSERT_TRUE(request.has_value()) << error;
  ASSERT_EQ(request->phoneme_specs.size(), 1u);
  const auto& specs = request->phoneme_specs.at("n0");
  ASSERT_EQ(specs.size(), 3u);
  EXPECT_EQ(specs[0].sym, "ʔ");
  EXPECT_EQ(specs[0].role.value_or(""), "O");
  EXPECT_DOUBLE_EQ(specs[0].natural.value_or(-1.0), 0.07);
  EXPECT_FALSE(specs[1].natural.has_value());
  EXPECT_FALSE(specs[1].stretch.has_value());
  EXPECT_EQ(specs[2].role.value_or(""), "C");
}

TEST(SynthesisRequestParsingTest, RejectsUnknownPhonemeRole) {
  const std::string json = R"json({
    "format": "supercharm-synthesis-request-v1",
    "notes": [
      {"id": "n0", "lyric": "啊", "start_seconds": 0.0, "end_seconds": 0.5}
    ],
    "phoneme_specs": {
      "n0": [{"sym": "a", "role": "X"}]
    }
  })json";
  std::string error;
  const auto request =
      supercharm::engine::parse_synthesis_request_json(json, &error);
  EXPECT_FALSE(request.has_value());
  EXPECT_NE(error.find("expected \"O\", \"N\", or \"C\""), std::string::npos)
      << error;
}

TEST(SynthesisRequestParsingTest, ParsesEnglishBakedStageTypes) {
  const std::string json = R"json({
    "format": "supercharm-synthesis-request-v1",
    "notes": [
      {"id": "n0", "lyric": "啊", "start_seconds": 0.0, "end_seconds": 0.5}
    ],
    "baked_stages": {
      "n0": {
        "core": [
          {"start_key": "a", "end_key": "a", "type": "voiced_core", "duration": 1000}
        ]
      }
    }
  })json";
  std::string error;
  const auto request =
      supercharm::engine::parse_synthesis_request_json(json, &error);
  ASSERT_TRUE(request.has_value()) << error;
  ASSERT_EQ(request->baked_stages.at("n0").core.size(), 1u);
  EXPECT_EQ(request->baked_stages.at("n0").core[0].stageType,
            supercharm::engine::StageType::VoicedCore);
}

TEST(SynthesisRequestParsingTest, RejectsUnknownBakedStageType) {
  const std::string json = R"json({
    "format": "supercharm-synthesis-request-v1",
    "notes": [
      {"id": "n0", "lyric": "啊", "start_seconds": 0.0, "end_seconds": 0.5}
    ],
    "baked_stages": {
      "n0": {
        "core": [
          {"start_key": "a", "end_key": "a", "type": "not_a_stage", "duration": 1000}
        ]
      }
    }
  })json";
  std::string error;
  const auto request =
      supercharm::engine::parse_synthesis_request_json(json, &error);
  EXPECT_FALSE(request.has_value());
  EXPECT_NE(error.find("unsupported stage type \"not_a_stage\""),
            std::string::npos)
      << error;
}

}  // namespace
