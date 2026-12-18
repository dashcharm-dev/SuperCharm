#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace supercharm::engine {

struct ResamplerParams {
  int tone_midi = 60;
  double velocity = 100.0;
  std::string flags;
  double offset_ms = 0.0;
  double required_ms = 0.0;
  double consonant_ms = 0.0;
  double cutoff_ms = 0.0;
  double volume = 100.0;
  double modulation = 0.0;
  double tempo = 120.0;
  std::vector<int> pitch_cents;
};

struct ResamplerInvocation {
  std::string input_path;
  std::string output_path;
  ResamplerParams params;
};

std::optional<int> parse_tone_name(const std::string& tone,
                                   std::string* error = nullptr);
std::optional<std::vector<int>> decode_pitch_string(
    const std::string& encoded, std::string* error = nullptr);
std::optional<ResamplerInvocation> parse_resampler_args(
    const std::vector<std::string>& args, std::string* error = nullptr);

struct ResamplerRenderResult {
  std::vector<double> samples;
  uint32_t sample_rate = 44100;
};

std::optional<ResamplerRenderResult> render_resampler(
    const std::vector<double>& input_samples,
    uint32_t input_sample_rate,
    const ResamplerParams& params,
    std::string* error = nullptr);

std::string make_resampler_request_json(const ResamplerParams& params,
                                        const std::vector<uint8_t>& input_wav);

struct ParsedResamplerHttpRequest {
  ResamplerParams params;
  std::vector<uint8_t> input_wav;
};

std::optional<ParsedResamplerHttpRequest> parse_resampler_request_json(
    const std::string& body, std::string* error = nullptr);

}  // namespace supercharm::engine
