#include "supercharm/engine/resampler.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "supercharm/core/base64.h"
#include "supercharm/engine/json.h"

namespace supercharm::engine {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr uint32_t kOutputSampleRate = 44100;

bool fail(std::string* error, std::string message) {
  if (error) {
    *error = std::move(message);
  }
  return false;
}

bool parse_double_value(const std::string& text,
                        const std::string& label,
                        double& out,
                        std::string* error) {
  try {
    std::size_t consumed = 0;
    const double value = std::stod(text, &consumed);
    if (consumed != text.size() || !std::isfinite(value)) {
      return fail(error,
                  "invalid " + label + " value \"" + text +
                      "\"; expected a finite number");
    }
    out = value;
    return true;
  } catch (const std::exception&) {
    return fail(error,
                "invalid " + label + " value \"" + text +
                    "\"; expected a finite number");
  }
}

int decode_base64_pitch_char(char c) {
  if (c >= 'A' && c <= 'Z') {
    return c - 'A';
  }
  if (c >= 'a' && c <= 'z') {
    return c - 'a' + 26;
  }
  if (c >= '0' && c <= '9') {
    return c - '0' + 52;
  }
  if (c == '+') {
    return 62;
  }
  if (c == '/') {
    return 63;
  }
  return -1;
}

bool decode_pitch_chunk(const std::string& chunk,
                        std::vector<int>& out,
                        std::string* error) {
  if ((chunk.size() % 2) != 0) {
    return fail(error,
                "invalid UTAU pitch string \"" + chunk +
                    "\": expected pairs of base64 characters");
  }
  for (std::size_t i = 0; i < chunk.size(); i += 2) {
    const int hi = decode_base64_pitch_char(chunk[i]);
    const int lo = decode_base64_pitch_char(chunk[i + 1]);
    if (hi < 0 || lo < 0) {
      return fail(error,
                  "invalid UTAU pitch character in \"" + chunk +
                      "\": supported characters are A-Z, a-z, 0-9, + and /");
    }
    int value = (hi << 6) | lo;
    if ((value & 0x800) != 0) {
      value -= 4096;
    }
    if (value < -2048 || value > 2047) {
      return fail(error,
                  "invalid UTAU pitch value " + std::to_string(value) +
                      "; expected an int12 value in -2048..2047");
    }
    out.push_back(value);
  }
  return true;
}

std::optional<double> detect_source_pitch_midi(
    const std::vector<double>& samples,
    uint32_t sample_rate,
    double start_seconds,
    double end_seconds) {
  if (samples.size() < 64 || sample_rate == 0) {
    return std::nullopt;
  }
  const int64_t n = static_cast<int64_t>(samples.size());
  const int64_t start_index = std::clamp<int64_t>(
      static_cast<int64_t>(std::llround(start_seconds * sample_rate)),
      0,
      n - 1);
  const int64_t end_index = std::clamp<int64_t>(
      static_cast<int64_t>(std::llround(end_seconds * sample_rate)),
      start_index + 1,
      n);
  const int64_t available = end_index - start_index;
  const int64_t window_size = std::min<int64_t>(2048, available);
  if (window_size < 256) {
    return std::nullopt;
  }
  const int64_t min_lag = std::max<int64_t>(8, sample_rate / 1200);
  const int64_t max_lag = std::min<int64_t>(window_size / 2, sample_rate / 50);
  if (max_lag <= min_lag) {
    return std::nullopt;
  }

  double best_score = 0.0;
  double best_frequency = 0.0;
  const int probes = 4;
  for (int probe = 0; probe < probes; ++probe) {
    const int64_t max_offset = std::max<int64_t>(0, available - window_size);
    const int64_t probe_offset =
        max_offset == 0 ? 0 : (max_offset * probe) / (probes - 1);
    const double* frame =
        samples.data() + static_cast<std::size_t>(start_index + probe_offset);
    double energy = 0.0;
    for (int64_t i = 0; i < window_size; ++i) {
      energy += frame[i] * frame[i];
    }
    if (energy <= 1e-10) {
      continue;
    }
    std::vector<double> correlations(static_cast<std::size_t>(max_lag + 1),
                                     0.0);
    for (int64_t lag = min_lag; lag <= max_lag; ++lag) {
      double numerator = 0.0;
      double energy_left = 0.0;
      double energy_right = 0.0;
      const int64_t count = window_size - lag;
      for (int64_t i = 0; i < count; ++i) {
        numerator += frame[i] * frame[i + lag];
        energy_left += frame[i] * frame[i];
        energy_right += frame[i + lag] * frame[i + lag];
      }
      if (energy_left <= 1e-10 || energy_right <= 1e-10) {
        continue;
      }
      correlations[static_cast<std::size_t>(lag)] =
          numerator / std::sqrt(energy_left * energy_right);
    }
    double probe_best = 0.0;
    for (int64_t lag = min_lag; lag <= max_lag; ++lag) {
      probe_best =
          std::max(probe_best, correlations[static_cast<std::size_t>(lag)]);
    }
    if (probe_best <= best_score || probe_best < 0.35) {
      continue;
    }
    int64_t best_lag = min_lag;
    const double threshold = probe_best * 0.9;
    for (int64_t lag = min_lag; lag <= max_lag; ++lag) {
      const double score = correlations[static_cast<std::size_t>(lag)];
      const bool local_peak =
          (lag == min_lag ||
           score >= correlations[static_cast<std::size_t>(lag - 1)]) &&
          (lag == max_lag ||
           score >= correlations[static_cast<std::size_t>(lag + 1)]);
      if (score >= threshold && local_peak) {
        best_lag = lag;
        probe_best = score;
        break;
      }
    }
    double refined_lag = static_cast<double>(best_lag);
    if (best_lag > min_lag && best_lag < max_lag) {
      const double left = correlations[static_cast<std::size_t>(best_lag - 1)];
      const double center = probe_best;
      const double right = correlations[static_cast<std::size_t>(best_lag + 1)];
      const double denom = left - 2.0 * center + right;
      if (std::fabs(denom) > 1e-12) {
        refined_lag += 0.5 * (left - right) / denom;
      }
    }
    if (refined_lag <= 0.0) {
      continue;
    }
    best_score = probe_best;
    best_frequency = static_cast<double>(sample_rate) / refined_lag;
  }
  if (best_frequency <= 0.0) {
    return std::nullopt;
  }
  return 69.0 + 12.0 * std::log2(best_frequency / 440.0);
}

double interpolate_sample(const std::vector<double>& samples, double index) {
  if (samples.empty()) {
    return 0.0;
  }
  if (index < 0.0 || index > static_cast<double>(samples.size() - 1)) {
    return 0.0;
  }
  const int64_t lo = static_cast<int64_t>(std::floor(index));
  const double frac = index - static_cast<double>(lo);
  const double a = samples[static_cast<std::size_t>(lo)];
  if (lo + 1 >= static_cast<int64_t>(samples.size()) || frac <= 0.0) {
    return a;
  }
  const double b = samples[static_cast<std::size_t>(lo + 1)];
  return a + (b - a) * frac;
}

struct ParsedResamplerFlags {
  int pitch_shift = 0;
  int amplitude_modulation = 0;
  bool has_normalize = false;
  int normalize = 0;
};

ParsedResamplerFlags parse_resampler_flags(const std::string& flags) {
  ParsedResamplerFlags parsed;
  static const std::vector<std::string> kTwoCharFlags = {
      "Hb", "Hv", "Ht", "Ho", "Hr", "He", "HG", "Mt", "Mb", "Mv"};
  static const std::string kOneCharFlags = "feflofvfpvevogtABGPSpRDCZ";
  std::size_t i = 0;
  while (i < flags.size()) {
    std::string key;
    if (i + 1 < flags.size()) {
      const std::string pair = flags.substr(i, 2);
      for (const std::string& candidate : kTwoCharFlags) {
        if (pair == candidate) {
          key = candidate;
          break;
        }
      }
    }
    if (key.empty() && kOneCharFlags.find(flags[i]) != std::string::npos) {
      key = flags.substr(i, 1);
    }
    if (key.empty()) {
      ++i;
      continue;
    }
    i += key.size();
    const std::size_t number_start = i;
    if (i < flags.size() && (flags[i] == '+' || flags[i] == '-')) {
      ++i;
    }
    while (i < flags.size() && flags[i] >= '0' && flags[i] <= '9') {
      ++i;
    }
    const bool has_number = i > number_start;
    int value = 0;
    if (has_number) {
      try {
        value = std::stoi(flags.substr(number_start, i - number_start));
      } catch (const std::exception&) {
        value = 0;
      }
    }
    if (key == "t" && has_number) {
      parsed.pitch_shift = std::clamp(value, -120, 120);
    } else if (key == "A" && has_number) {
      parsed.amplitude_modulation = std::clamp(value, -100, 100);
    } else if (key == "P") {
      parsed.has_normalize = true;
      parsed.normalize = has_number ? std::clamp(value, 0, 100) : 100;
    }
  }
  return parsed;
}

std::string json_number(double value) {
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%.17g", value);
  return buffer;
}

bool read_json_number(const Jv& object,
                      const char* key,
                      double& out,
                      std::string* error) {
  const Jv* value = object.get(key);
  if (!value || value->t != Jv::NUM || !std::isfinite(value->n)) {
    return fail(error,
                "field \"" + std::string(key) + "\": expected a finite number");
  }
  out = value->n;
  return true;
}

bool read_json_optional_number(const Jv& object,
                               const char* key,
                               double& out,
                               std::string* error) {
  const Jv* value = object.get(key);
  if (!value) {
    return true;
  }
  if (value->t != Jv::NUM || !std::isfinite(value->n)) {
    return fail(error,
                "field \"" + std::string(key) + "\": expected a finite number");
  }
  out = value->n;
  return true;
}

bool read_json_string(const Jv& object,
                      const char* key,
                      std::string& out,
                      bool required,
                      std::string* error) {
  const Jv* value = object.get(key);
  if (!value) {
    if (required) {
      return fail(error,
                  "missing required field \"" + std::string(key) +
                      "\"; expected a string");
    }
    return true;
  }
  if (value->t != Jv::STR) {
    return fail(error, "field \"" + std::string(key) + "\": expected a string");
  }
  out = value->s;
  return true;
}

}  // namespace

std::optional<int> parse_tone_name(const std::string& tone,
                                   std::string* error) {
  if (tone.empty()) {
    fail(error,
         "empty tone name; expected a note name such as C4 or A#3, or a MIDI "
         "note number");
    return std::nullopt;
  }
  bool all_digits = true;
  std::size_t digit_start = 0;
  if (tone[0] == '+' || tone[0] == '-') {
    digit_start = 1;
  }
  if (digit_start >= tone.size()) {
    all_digits = false;
  }
  for (std::size_t i = digit_start; i < tone.size(); ++i) {
    if (tone[i] < '0' || tone[i] > '9') {
      all_digits = false;
      break;
    }
  }
  if (all_digits) {
    try {
      const int midi = std::stoi(tone);
      if (midi < 0 || midi > 127) {
        fail(error,
             "MIDI tone number " + tone +
                 " is out of range; supported range is 0..127");
        return std::nullopt;
      }
      return midi;
    } catch (const std::exception&) {
      fail(error, "invalid tone value \"" + tone + "\"");
      return std::nullopt;
    }
  }
  const char letter = tone[0];
  static const std::map<char, int> base_offsets = {
      {'C', 0}, {'D', 2}, {'E', 4}, {'F', 5}, {'G', 7}, {'A', 9}, {'B', 11}};
  const auto base = base_offsets.find(letter);
  if (base == base_offsets.end()) {
    fail(error,
         "invalid tone name \"" + tone +
             "\"; expected a note name such as C4, C#4, Db4, or a MIDI note "
             "number in 0..127");
    return std::nullopt;
  }
  std::size_t octave_start = 1;
  int accidental = 0;
  if (octave_start < tone.size() &&
      (tone[octave_start] == '#' || tone[octave_start] == 'b')) {
    accidental = tone[octave_start] == '#' ? 1 : -1;
    octave_start++;
  }
  if (octave_start >= tone.size()) {
    fail(error,
         "invalid tone name \"" + tone + "\"; missing octave in note name");
    return std::nullopt;
  }
  int octave = 0;
  try {
    std::size_t consumed = 0;
    octave = std::stoi(tone.substr(octave_start), &consumed);
    if (consumed != tone.size() - octave_start) {
      throw std::invalid_argument("trailing characters");
    }
  } catch (const std::exception&) {
    fail(error,
         "invalid tone name \"" + tone +
             "\"; expected a note name such as C4, C#4, Db4, or a MIDI note "
             "number in 0..127");
    return std::nullopt;
  }
  const int midi = 12 * (octave + 1) + base->second + accidental;
  if (midi < 0 || midi > 127) {
    fail(error,
         "tone name \"" + tone + "\" resolves to MIDI " + std::to_string(midi) +
             ", outside supported range 0..127");
    return std::nullopt;
  }
  return midi;
}

std::optional<std::vector<int>> decode_pitch_string(const std::string& encoded,
                                                    std::string* error) {
  if (encoded.empty()) {
    return std::vector<int>{0};
  }
  std::vector<std::string> tokens;
  std::size_t start = 0;
  while (true) {
    const std::size_t pos = encoded.find('#', start);
    if (pos == std::string::npos) {
      tokens.push_back(encoded.substr(start));
      break;
    }
    tokens.push_back(encoded.substr(start, pos - start));
    start = pos + 1;
  }
  std::vector<int> values;
  std::size_t index = 0;
  while (index < tokens.size()) {
    const std::string& chunk = tokens[index];
    if (!chunk.empty()) {
      if (!decode_pitch_chunk(chunk, values, error)) {
        return std::nullopt;
      }
    }
    index++;
    if (index < tokens.size()) {
      const std::string& repeat = tokens[index];
      bool digits = !repeat.empty();
      for (char c : repeat) {
        if (c < '0' || c > '9') {
          digits = false;
          break;
        }
      }
      if (digits) {
        if (values.empty()) {
          fail(error,
               "invalid UTAU pitch string \"" + encoded +
                   "\": repeat count has no preceding pitch value");
          return std::nullopt;
        }
        int count = 0;
        try {
          const int parsed = std::stoi(repeat);
          count = std::min(parsed, 131072);
        } catch (const std::exception&) {
          fail(error, "invalid UTAU pitch repeat count \"" + repeat + "\"");
          return std::nullopt;
        }
        if (count < 0) {
          fail(error,
               "invalid UTAU pitch repeat count \"" + repeat +
                   "\"; expected a non-negative integer");
          return std::nullopt;
        }
        const int last = values.back();
        values.insert(values.end(), static_cast<std::size_t>(count), last);
        index++;
      }
    }
  }
  if (values.empty()) {
    values.push_back(0);
  }
  return values;
}

std::optional<ResamplerInvocation> parse_resampler_args(
    const std::vector<std::string>& args, std::string* error) {
  std::vector<std::string> positional = args;
  if (positional.size() == 12 && !positional.empty() &&
      positional[10].rfind("!", 0) == 0) {
    positional.insert(positional.begin() + 4, "");
  }
  if (positional.size() < 4) {
    fail(error,
         "resampler expects UTAU/OpenUtau positional arguments "
         "<input.wav> <output.wav> <tone> <velocity> [flags] [offset_ms] "
         "[required_ms] [consonant_ms] [cutoff_ms] [volume] [modulation] "
         "[!tempo_bpm] [pitch_int12]; got " +
             std::to_string(positional.size()) + " argument(s)");
    return std::nullopt;
  }
  ResamplerInvocation invocation;
  invocation.input_path = positional[0];
  invocation.output_path = positional[1];
  ResamplerParams& params = invocation.params;
  const auto tone = parse_tone_name(positional[2], error);
  if (!tone.has_value()) {
    return std::nullopt;
  }
  params.tone_midi = *tone;
  if (!parse_double_value(positional[3], "velocity", params.velocity, error)) {
    return std::nullopt;
  }
  if (positional.size() > 4) {
    params.flags = positional[4];
  }
  if (positional.size() > 5 &&
      !parse_double_value(
          positional[5], "offset_ms", params.offset_ms, error)) {
    return std::nullopt;
  }
  if (positional.size() > 6) {
    params.required_ms = 1000.0;
    if (!parse_double_value(
            positional[6], "required_ms", params.required_ms, error)) {
      return std::nullopt;
    }
  } else {
    params.required_ms = 1000.0;
  }
  if (positional.size() > 7 &&
      !parse_double_value(
          positional[7], "consonant_ms", params.consonant_ms, error)) {
    return std::nullopt;
  }
  if (positional.size() > 8 &&
      !parse_double_value(
          positional[8], "cutoff_ms", params.cutoff_ms, error)) {
    return std::nullopt;
  }
  if (positional.size() > 9 &&
      !parse_double_value(positional[9], "volume", params.volume, error)) {
    return std::nullopt;
  }
  if (positional.size() > 10 &&
      !parse_double_value(
          positional[10], "modulation", params.modulation, error)) {
    return std::nullopt;
  }
  if (positional.size() > 11) {
    std::string tempo_text = positional[11];
    if (!tempo_text.empty() && tempo_text[0] == '!') {
      tempo_text.erase(tempo_text.begin());
    }
    if (!parse_double_value(tempo_text, "tempo", params.tempo, error)) {
      return std::nullopt;
    }
  } else {
    params.tempo = 120.0;
  }
  if (params.tempo <= 0.0) {
    fail(error,
         "invalid tempo value " + json_number(params.tempo) +
             "; expected a positive BPM");
    return std::nullopt;
  }
  if (positional.size() > 12) {
    const auto pitches = decode_pitch_string(positional[12], error);
    if (!pitches.has_value()) {
      return std::nullopt;
    }
    params.pitch_cents = *pitches;
  } else {
    params.pitch_cents = {0};
  }
  return invocation;
}

std::optional<ResamplerRenderResult> render_resampler(
    const std::vector<double>& input_samples,
    uint32_t input_sample_rate,
    const ResamplerParams& params,
    std::string* error) {
  if (input_sample_rate == 0) {
    fail(error, "invalid input sample rate 0; expected a positive rate");
    return std::nullopt;
  }
  if (input_samples.empty()) {
    fail(error, "input WAV contains no audio samples; cannot resample");
    return std::nullopt;
  }
  if (params.tempo <= 0.0) {
    fail(error,
         "invalid tempo value " + json_number(params.tempo) +
             "; expected a positive BPM");
    return std::nullopt;
  }
  if (params.required_ms <= 0.0) {
    fail(error,
         "invalid required duration " + json_number(params.required_ms) +
             " ms; expected a positive value");
    return std::nullopt;
  }
  const double duration_s =
      static_cast<double>(input_samples.size()) / input_sample_rate;
  const double start_s = std::clamp(params.offset_ms / 1000.0, 0.0, duration_s);
  if (params.offset_ms / 1000.0 >= duration_s) {
    fail(error,
         "offset " + json_number(params.offset_ms) +
             " ms is not shorter than input duration " +
             json_number(duration_s * 1000.0) + " ms");
    return std::nullopt;
  }
  double end_s = params.cutoff_ms < 0.0
                     ? start_s - params.cutoff_ms / 1000.0
                     : duration_s - params.cutoff_ms / 1000.0;
  end_s = std::clamp(end_s, 0.0, duration_s);
  const double consonant_s = params.consonant_ms / 1000.0;
  const double con_s = start_s + consonant_s;
  const double required_s = params.required_ms / 1000.0;
  const double raw_stretch = end_s - con_s;
  const double stretch_ratio = raw_stretch > 1e-6 && raw_stretch < required_s
                                   ? required_s / raw_stretch
                                   : 1.0;
  const double velocity =
      std::clamp(std::pow(2.0, 1.0 - params.velocity / 100.0), 0.01, 100.0);
  const double output_seconds =
      required_s + std::max(0.0, consonant_s) * velocity;
  const int64_t output_frames = std::max<int64_t>(
      1,
      static_cast<int64_t>(std::llround(output_seconds * kOutputSampleRate)));

  const ParsedResamplerFlags parsed_flags = parse_resampler_flags(params.flags);
  const auto source_time = [&](double output_time) {
    double source = 0.0;
    const double consonant_output = std::max(0.0, consonant_s) * velocity;
    if (output_time < consonant_output) {
      source = start_s + output_time / velocity;
    } else {
      source = con_s + (output_time - consonant_output) / stretch_ratio;
    }
    const double limit = std::max(0.0, duration_s - 1.0 / input_sample_rate);
    return std::clamp(source, 0.0, limit);
  };

  const auto detected_midi = detect_source_pitch_midi(
      input_samples, input_sample_rate, start_s, std::max(end_s, con_s));
  const bool have_source_pitch = detected_midi.has_value();
  const double pitch_interval_s = 60.0 / (params.tempo * 96.0);
  const auto pitch_cents_at = [&](double output_time) {
    if (params.pitch_cents.empty()) {
      return 0.0;
    }
    if (params.pitch_cents.size() == 1) {
      return static_cast<double>(params.pitch_cents[0]);
    }
    const double position =
        std::clamp(output_time / pitch_interval_s,
                   0.0,
                   static_cast<double>(params.pitch_cents.size() - 1));
    const int64_t lo = static_cast<int64_t>(std::floor(position));
    const int64_t hi = std::min<int64_t>(
        lo + 1, static_cast<int64_t>(params.pitch_cents.size() - 1));
    const double frac = position - static_cast<double>(lo);
    return static_cast<double>(
               params.pitch_cents[static_cast<std::size_t>(lo)]) +
           (static_cast<double>(
                params.pitch_cents[static_cast<std::size_t>(hi)]) -
            static_cast<double>(
                params.pitch_cents[static_cast<std::size_t>(lo)])) *
               frac;
  };
  const auto pitch_ratio_at = [&](double output_time) {
    if (!have_source_pitch) {
      return 1.0;
    }
    const double target_midi =
        static_cast<double>(params.tone_midi) +
        static_cast<double>(parsed_flags.pitch_shift) / 10.0 +
        pitch_cents_at(output_time) / 100.0;
    return std::clamp(
        std::pow(2.0, (target_midi - *detected_midi) / 12.0), 0.05, 20.0);
  };

  bool needs_pitch_shift = false;
  if (have_source_pitch) {
    const size_t samples = 16;
    for (size_t i = 0; i < samples; ++i) {
      const double time = output_seconds * static_cast<double>(i) /
                          static_cast<double>(samples == 0 ? 1 : samples - 1);
      if (std::fabs(pitch_ratio_at(time) - 1.0) > 1e-4) {
        needs_pitch_shift = true;
        break;
      }
    }
  }

  std::vector<double> output(static_cast<std::size_t>(output_frames), 0.0);
  const double input_rate_over_output = static_cast<double>(input_sample_rate) /
                                        static_cast<double>(kOutputSampleRate);
  if (!needs_pitch_shift) {
    for (int64_t i = 0; i < output_frames; ++i) {
      const double time = static_cast<double>(i) / kOutputSampleRate;
      const double source_time_s = source_time(time);
      output[static_cast<std::size_t>(i)] =
          interpolate_sample(input_samples, source_time_s * input_sample_rate);
    }
  } else {
    const int64_t window =
        std::min<int64_t>(2048, std::max<int64_t>(64, output_frames));
    const int64_t half = window / 2;
    const int64_t hop = std::max<int64_t>(1, window / 4);
    const double source_frequency =
        440.0 * std::pow(2.0, (*detected_midi - 69.0) / 12.0);
    const double source_period_samples =
        static_cast<double>(input_sample_rate) / source_frequency;
    std::vector<double> weights(static_cast<std::size_t>(output_frames), 0.0);
    double previous_anchor = 0.0;
    double previous_ratio = 1.0;
    bool have_previous = false;
    for (int64_t center = 0; center - half < output_frames; center += hop) {
      const double center_time = std::clamp(
          static_cast<double>(center) / kOutputSampleRate, 0.0, output_seconds);
      const double desired_anchor =
          source_time(center_time) * static_cast<double>(input_sample_rate);
      const double ratio = pitch_ratio_at(center_time);
      double anchor = desired_anchor;
      if (have_previous && source_period_samples > 1.0) {
        const double continuation =
            previous_anchor +
            previous_ratio * static_cast<double>(hop) * input_rate_over_output;
        const double multiples =
            std::round((desired_anchor - continuation) / source_period_samples);
        anchor = continuation + multiples * source_period_samples;
      }
      have_previous = true;
      previous_anchor = anchor;
      previous_ratio = ratio;
      for (int64_t offset = -half; offset < half; ++offset) {
        const int64_t out_index = center + offset;
        if (out_index < 0 || out_index >= output_frames) {
          continue;
        }
        const double source_index = anchor + ratio *
                                                 static_cast<double>(offset) *
                                                 input_rate_over_output;
        const double w =
            0.5 * (1.0 + std::cos(kPi * static_cast<double>(offset) /
                                  static_cast<double>(half)));
        output[static_cast<std::size_t>(out_index)] +=
            interpolate_sample(input_samples, source_index) * w;
        weights[static_cast<std::size_t>(out_index)] += w;
      }
    }
    for (int64_t i = 0; i < output_frames; ++i) {
      const double weight = weights[static_cast<std::size_t>(i)];
      if (weight > 1e-8) {
        output[static_cast<std::size_t>(i)] /= weight;
      } else {
        output[static_cast<std::size_t>(i)] = 0.0;
      }
    }
  }

  const double volume = params.volume / 100.0;
  for (double& sample : output) {
    sample *= volume;
  }
  if (parsed_flags.amplitude_modulation != 0 && params.pitch_cents.size() > 1) {
    const double a = static_cast<double>(parsed_flags.amplitude_modulation);
    const double dt = 1.0 / static_cast<double>(kOutputSampleRate);
    for (int64_t i = 0; i < output_frames; ++i) {
      const double t = static_cast<double>(i) / kOutputSampleRate;
      const double left_time = t > dt ? t - dt : 0.0;
      const double right_time =
          t + dt < output_seconds ? t + dt : output_seconds;
      const double derivative =
          (pitch_cents_at(right_time) - pitch_cents_at(left_time)) /
          (100.0 * (right_time - left_time));
      const double gain = std::pow(5.0, 1e-4 * a * derivative);
      output[static_cast<std::size_t>(i)] *= gain;
    }
  }
  if (parsed_flags.has_normalize && parsed_flags.normalize > 0) {
    double peak = 0.0;
    for (double sample : output) {
      peak = std::max(peak, std::fabs(sample));
    }
    if (peak > 1e-9) {
      const double target_peak = 0.8912509381337456;
      const double strength =
          parsed_flags.normalize < 100
              ? static_cast<double>(parsed_flags.normalize) / 100.0
              : 1.0;
      const double gain = 1.0 + (target_peak / peak - 1.0) * strength;
      for (double& sample : output) {
        sample *= gain;
      }
    }
  }
  ResamplerRenderResult result;
  result.sample_rate = kOutputSampleRate;
  result.samples = std::move(output);
  return result;
}

std::string make_resampler_request_json(const ResamplerParams& params,
                                        const std::vector<uint8_t>& input_wav) {
  Jv root;
  root.t = Jv::OBJ;
  root.o.emplace_back("format", Jv::str("supercharm-resampler-request-v1"));
  root.o.emplace_back("tone_midi",
                      Jv::num(static_cast<double>(params.tone_midi)));
  root.o.emplace_back("velocity", Jv::num(params.velocity));
  root.o.emplace_back("flags", Jv::str(params.flags));
  root.o.emplace_back("offset_ms", Jv::num(params.offset_ms));
  root.o.emplace_back("required_ms", Jv::num(params.required_ms));
  root.o.emplace_back("consonant_ms", Jv::num(params.consonant_ms));
  root.o.emplace_back("cutoff_ms", Jv::num(params.cutoff_ms));
  root.o.emplace_back("volume", Jv::num(params.volume));
  root.o.emplace_back("modulation", Jv::num(params.modulation));
  root.o.emplace_back("tempo", Jv::num(params.tempo));
  Jv pitches;
  pitches.t = Jv::ARR;
  for (int cents : params.pitch_cents) {
    pitches.a.push_back(Jv::num(static_cast<double>(cents)));
  }
  root.o.emplace_back("pitch_cents", std::move(pitches));
  root.o.emplace_back("input_wav_base64", Jv::str(encode_base64(input_wav)));
  std::string out;
  jwrite(root, out);
  return out;
}

std::optional<ParsedResamplerHttpRequest> parse_resampler_request_json(
    const std::string& body, std::string* error) {
  bool ok = false;
  const Jv root = JParser::parse(body, ok);
  if (!ok || root.t != Jv::OBJ) {
    fail(error,
         "invalid resampler JSON request: expected a JSON object with fields "
         "\"format\", \"tone_midi\", and \"input_wav_base64\"");
    return std::nullopt;
  }
  std::string format;
  if (!read_json_string(root, "format", format, true, error)) {
    return std::nullopt;
  }
  if (format != "supercharm-resampler-request-v1") {
    fail(error,
         "unsupported resampler request format \"" + format +
             "\"; supported format: supercharm-resampler-request-v1");
    return std::nullopt;
  }
  ParsedResamplerHttpRequest request;
  double tone_midi = 60.0;
  if (!read_json_number(root, "tone_midi", tone_midi, error)) {
    return std::nullopt;
  }
  if (tone_midi < 0.0 || tone_midi > 127.0 ||
      std::fabs(tone_midi - std::round(tone_midi)) > 1e-9) {
    fail(error,
         "field \"tone_midi\": expected an integer MIDI note in 0..127, got " +
             json_number(tone_midi));
    return std::nullopt;
  }
  request.params.tone_midi = static_cast<int>(std::lround(tone_midi));
  if (!read_json_optional_number(
          root, "velocity", request.params.velocity, error) ||
      !read_json_optional_number(
          root, "offset_ms", request.params.offset_ms, error) ||
      !read_json_optional_number(
          root, "required_ms", request.params.required_ms, error) ||
      !read_json_optional_number(
          root, "consonant_ms", request.params.consonant_ms, error) ||
      !read_json_optional_number(
          root, "cutoff_ms", request.params.cutoff_ms, error) ||
      !read_json_optional_number(
          root, "volume", request.params.volume, error) ||
      !read_json_optional_number(
          root, "modulation", request.params.modulation, error) ||
      !read_json_optional_number(root, "tempo", request.params.tempo, error) ||
      !read_json_string(root, "flags", request.params.flags, false, error)) {
    return std::nullopt;
  }
  if (request.params.tempo <= 0.0) {
    fail(error,
         "field \"tempo\": expected a positive BPM, got " +
             json_number(request.params.tempo));
    return std::nullopt;
  }
  const Jv* pitches = root.get("pitch_cents");
  if (pitches) {
    if (pitches->t != Jv::ARR) {
      fail(error, "field \"pitch_cents\": expected an array of integers");
      return std::nullopt;
    }
    for (std::size_t i = 0; i < pitches->a.size(); ++i) {
      const Jv& value = pitches->a[i];
      if (value.t != Jv::NUM || !std::isfinite(value.n) || value.n < -2048.0 ||
          value.n > 2047.0 || std::fabs(value.n - std::round(value.n)) > 1e-9) {
        fail(error,
             "field \"pitch_cents[" + std::to_string(i) +
                 "]\": expected an int12 cents value in -2048..2047");
        return std::nullopt;
      }
      request.params.pitch_cents.push_back(
          static_cast<int>(std::lround(value.n)));
    }
  } else {
    request.params.pitch_cents = {0};
  }
  std::string wav_base64;
  if (!read_json_string(root, "input_wav_base64", wav_base64, true, error)) {
    return std::nullopt;
  }
  std::string decode_error;
  const auto decoded = decode_base64(wav_base64, &decode_error);
  if (!decoded.has_value()) {
    fail(error,
         "field \"input_wav_base64\": invalid base64 data: " + decode_error);
    return std::nullopt;
  }
  request.input_wav = *decoded;
  return request;
}

}  // namespace supercharm::engine
