#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "supercharm/core/base64.h"
#include "supercharm/engine/resampler.h"
#include "supercharm/io/wav.h"

namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;

std::vector<double> make_sine(double frequency,
                              double seconds,
                              uint32_t sample_rate,
                              double amplitude = 0.5) {
  const size_t frames =
      static_cast<size_t>(std::llround(seconds * sample_rate));
  std::vector<double> samples(frames);
  for (size_t i = 0; i < frames; ++i) {
    const double t = static_cast<double>(i) / sample_rate;
    samples[i] = amplitude * std::sin(kTwoPi * frequency * t);
  }
  return samples;
}

double estimate_frequency(const std::vector<double>& samples,
                          uint32_t sample_rate) {
  size_t crossings = 0;
  for (size_t i = 1; i < samples.size(); ++i) {
    if ((samples[i - 1] <= 0.0 && samples[i] > 0.0) ||
        (samples[i - 1] >= 0.0 && samples[i] < 0.0)) {
      crossings++;
    }
  }
  if (samples.empty()) {
    return 0.0;
  }
  return static_cast<double>(crossings) * sample_rate /
         (2.0 * static_cast<double>(samples.size()));
}

}  // namespace

TEST(Base64Test, RoundTripAndErrors) {
  const std::vector<uint8_t> bytes = {0, 1, 2, 250, 251, 252, 253};
  const std::string encoded = supercharm::encode_base64(bytes);
  std::string error;
  const auto decoded = supercharm::decode_base64(encoded, &error);
  ASSERT_TRUE(decoded.has_value()) << error;
  EXPECT_EQ(*decoded, bytes);
  EXPECT_FALSE(supercharm::decode_base64("A", &error).has_value());
  EXPECT_NE(error.find("multiple of 4"), std::string::npos) << error;
}

TEST(ResamplerArgsTest, ParsesToneNames) {
  std::string error;
  EXPECT_EQ(supercharm::engine::parse_tone_name("C4", &error), 60);
  EXPECT_EQ(supercharm::engine::parse_tone_name("A#3", &error), 58);
  EXPECT_EQ(supercharm::engine::parse_tone_name("Db4", &error), 61);
  EXPECT_EQ(supercharm::engine::parse_tone_name("C-1", &error), 0);
  EXPECT_EQ(supercharm::engine::parse_tone_name("69", &error), 69);
  EXPECT_FALSE(supercharm::engine::parse_tone_name("H4", &error).has_value());
  EXPECT_NE(error.find("expected a note name"), std::string::npos) << error;
}

TEST(ResamplerArgsTest, DecodesUtauPitchStrings) {
  std::string error;
  auto pitches = supercharm::engine::decode_pitch_string("AA", &error);
  ASSERT_TRUE(pitches.has_value()) << error;
  EXPECT_EQ(*pitches, std::vector<int>({0}));
  pitches = supercharm::engine::decode_pitch_string("AA#1#", &error);
  ASSERT_TRUE(pitches.has_value()) << error;
  EXPECT_EQ(*pitches, std::vector<int>({0, 0}));
  pitches = supercharm::engine::decode_pitch_string("AA#1#AB#1#", &error);
  ASSERT_TRUE(pitches.has_value()) << error;
  EXPECT_EQ(*pitches, std::vector<int>({0, 0, 1, 1}));
  pitches = supercharm::engine::decode_pitch_string("f/", &error);
  ASSERT_TRUE(pitches.has_value()) << error;
  EXPECT_EQ(*pitches, std::vector<int>({2047}));
  pitches = supercharm::engine::decode_pitch_string("gA", &error);
  ASSERT_TRUE(pitches.has_value()) << error;
  EXPECT_EQ(*pitches, std::vector<int>({-2048}));
  EXPECT_FALSE(
      supercharm::engine::decode_pitch_string("A?", &error).has_value());
  EXPECT_NE(error.find("invalid UTAU pitch character"), std::string::npos)
      << error;
}

TEST(ResamplerArgsTest, ParsesOpenUtauInvocationAndEmptyFlagsQuirk) {
  std::string error;
  auto parsed = supercharm::engine::parse_resampler_args({"in.wav",
                                                          "out.wav",
                                                          "C4",
                                                          "100",
                                                          "",
                                                          "12",
                                                          "500",
                                                          "50",
                                                          "-100",
                                                          "80",
                                                          "3",
                                                          "!120",
                                                          "AA#1#"},
                                                         &error);
  ASSERT_TRUE(parsed.has_value()) << error;
  EXPECT_EQ(parsed->input_path, "in.wav");
  EXPECT_EQ(parsed->output_path, "out.wav");
  EXPECT_EQ(parsed->params.tone_midi, 60);
  EXPECT_DOUBLE_EQ(parsed->params.offset_ms, 12.0);
  EXPECT_DOUBLE_EQ(parsed->params.required_ms, 500.0);
  EXPECT_DOUBLE_EQ(parsed->params.consonant_ms, 50.0);
  EXPECT_DOUBLE_EQ(parsed->params.cutoff_ms, -100.0);
  EXPECT_DOUBLE_EQ(parsed->params.volume, 80.0);
  EXPECT_DOUBLE_EQ(parsed->params.modulation, 3.0);
  EXPECT_DOUBLE_EQ(parsed->params.tempo, 120.0);
  EXPECT_EQ(parsed->params.pitch_cents, std::vector<int>({0, 0}));

  parsed = supercharm::engine::parse_resampler_args({"in.wav",
                                                     "out.wav",
                                                     "C4",
                                                     "100",
                                                     "12",
                                                     "500",
                                                     "50",
                                                     "0",
                                                     "100",
                                                     "0",
                                                     "!120",
                                                     "AA"},
                                                    &error);
  ASSERT_TRUE(parsed.has_value()) << error;
  EXPECT_TRUE(parsed->params.flags.empty());
  EXPECT_DOUBLE_EQ(parsed->params.offset_ms, 12.0);
  EXPECT_DOUBLE_EQ(parsed->params.required_ms, 500.0);
  EXPECT_DOUBLE_EQ(parsed->params.consonant_ms, 50.0);
  EXPECT_DOUBLE_EQ(parsed->params.tempo, 120.0);
}

TEST(ResamplerRenderTest, ResamplesDurationAndPitch) {
  const std::vector<double> input = make_sine(220.0, 0.4, 44100);
  supercharm::engine::ResamplerParams params;
  params.tone_midi = 69;
  params.velocity = 100.0;
  params.offset_ms = 0.0;
  params.required_ms = 200.0;
  params.consonant_ms = 0.0;
  params.cutoff_ms = 0.0;
  params.volume = 100.0;
  params.tempo = 120.0;
  params.pitch_cents = {0};

  std::string error;
  auto result =
      supercharm::engine::render_resampler(input, 44100, params, &error);
  ASSERT_TRUE(result.has_value()) << error;
  EXPECT_EQ(result->sample_rate, 44100u);
  EXPECT_EQ(result->samples.size(), 8820u);
  double peak = 0.0;
  for (double sample : result->samples) {
    ASSERT_TRUE(std::isfinite(sample));
    peak = std::max(peak, std::fabs(sample));
  }
  EXPECT_GT(peak, 0.2);
  const double frequency =
      estimate_frequency(result->samples, result->sample_rate);
  EXPECT_NEAR(frequency, 440.0, 25.0);

  params.consonant_ms = 50.0;
  params.volume = 50.0;
  result = supercharm::engine::render_resampler(input, 44100, params, &error);
  ASSERT_TRUE(result.has_value()) << error;
  EXPECT_EQ(result->samples.size(), 11025u);
  double half_peak = 0.0;
  for (double sample : result->samples) {
    half_peak = std::max(half_peak, std::fabs(sample));
  }
  EXPECT_NEAR(half_peak, peak * 0.5, 0.05);
}

TEST(ResamplerRenderTest, AppliesPitchShiftAndNormalizeFlags) {
  const std::vector<double> input = make_sine(220.0, 0.4, 44100, 0.5);
  supercharm::engine::ResamplerParams params;
  params.tone_midi = 57;
  params.velocity = 100.0;
  params.offset_ms = 0.0;
  params.required_ms = 300.0;
  params.consonant_ms = 0.0;
  params.cutoff_ms = 0.0;
  params.volume = 50.0;
  params.tempo = 120.0;
  params.pitch_cents = {0};
  params.flags = "t10";
  std::string error;
  auto result =
      supercharm::engine::render_resampler(input, 44100, params, &error);
  ASSERT_TRUE(result.has_value()) << error;
  const double shifted_frequency =
      estimate_frequency(result->samples, result->sample_rate);
  EXPECT_NEAR(shifted_frequency, 233.08, 20.0);

  params.flags = "P100";
  result = supercharm::engine::render_resampler(input, 44100, params, &error);
  ASSERT_TRUE(result.has_value()) << error;
  double peak = 0.0;
  for (double sample : result->samples) {
    peak = std::max(peak, std::fabs(sample));
  }
  EXPECT_NEAR(peak, 0.8912509381, 0.01);
}

TEST(ResamplerRenderTest, ReportsUnreadableArguments) {
  std::string error;
  EXPECT_FALSE(
      supercharm::engine::parse_resampler_args({"only-one-arg"}, &error)
          .has_value());
  EXPECT_NE(error.find("expects UTAU/OpenUtau positional arguments"),
            std::string::npos)
      << error;
  supercharm::engine::ResamplerParams params;
  params.required_ms = 100.0;
  const auto result =
      supercharm::engine::render_resampler({}, 44100, params, &error);
  EXPECT_FALSE(result.has_value());
  EXPECT_NE(error.find("contains no audio samples"), std::string::npos)
      << error;
}

TEST(WavIoTest, WritesAndReadsMono16) {
  const std::vector<double> samples = {0.0, 0.25, -0.5, 1.0, -1.0};
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "supercharm_wav_io_test.wav";
  std::string error;
  ASSERT_TRUE(
      supercharm::io::write_wav_mono16(path.string(), samples, 44100, &error))
      << error;
  supercharm::io::WavData wav;
  ASSERT_TRUE(supercharm::io::read_wav_file(path.string(), &wav, &error))
      << error;
  EXPECT_EQ(wav.sample_rate, 44100u);
  EXPECT_EQ(wav.channels, 1u);
  ASSERT_EQ(wav.samples.size(), samples.size());
  for (size_t i = 0; i < samples.size(); ++i) {
    EXPECT_NEAR(wav.samples[i], samples[i], 1e-4);
  }
  std::error_code ec;
  std::filesystem::remove(path, ec);
}

TEST(ResamplerJsonTest, RoundTripsRequestAndWavBytes) {
  supercharm::engine::ResamplerParams params;
  params.tone_midi = 64;
  params.velocity = 90.0;
  params.flags = "g-5";
  params.offset_ms = 5.0;
  params.required_ms = 250.0;
  params.consonant_ms = 20.0;
  params.cutoff_ms = -30.0;
  params.volume = 95.0;
  params.modulation = 10.0;
  params.tempo = 133.0;
  params.pitch_cents = {0, 100, -50};
  const std::vector<uint8_t> wav_bytes = {'R', 'I', 'F', 'F', 1, 2, 3, 4};
  const std::string json =
      supercharm::engine::make_resampler_request_json(params, wav_bytes);
  std::string error;
  const auto parsed =
      supercharm::engine::parse_resampler_request_json(json, &error);
  ASSERT_TRUE(parsed.has_value()) << error;
  EXPECT_EQ(parsed->params.tone_midi, 64);
  EXPECT_DOUBLE_EQ(parsed->params.velocity, 90.0);
  EXPECT_EQ(parsed->params.flags, "g-5");
  EXPECT_DOUBLE_EQ(parsed->params.cutoff_ms, -30.0);
  EXPECT_EQ(parsed->params.pitch_cents, std::vector<int>({0, 100, -50}));
  EXPECT_EQ(parsed->input_wav, wav_bytes);
}
