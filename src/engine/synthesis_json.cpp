#include "supercharm/engine/synthesis_json.h"

#include <cmath>
#include <cstdio>
#include <string>

#include "supercharm/engine/json.h"
#include "supercharm/engine/timbre_curves.h"

namespace supercharm::engine {
namespace {

const char* type_name(Jv::T type) {
  switch (type) {
    case Jv::NUL:
      return "null";
    case Jv::BOOL:
      return "boolean";
    case Jv::NUM:
      return "number";
    case Jv::STR:
      return "string";
    case Jv::ARR:
      return "array";
    case Jv::OBJ:
      return "object";
  }
  return "unknown";
}

std::string describe_value(const Jv& value) {
  switch (value.t) {
    case Jv::NUL:
      return "null";
    case Jv::BOOL:
      return value.b ? "true" : "false";
    case Jv::NUM: {
      char buffer[64];
      std::snprintf(buffer, sizeof(buffer), "%.17g", value.n);
      return buffer;
    }
    case Jv::STR:
      return "\"" + value.s + "\"";
    case Jv::ARR:
      return "array with " + std::to_string(value.a.size()) + " elements";
    case Jv::OBJ:
      return "object with " + std::to_string(value.o.size()) + " fields";
  }
  return "unknown";
}

bool fail(std::string* error, std::string message) {
  if (error) {
    *error = std::move(message);
  }
  return false;
}

std::string field_error(const std::string& path,
                        const char* key,
                        const std::string& expectation,
                        const Jv& actual) {
  const std::string full = path.empty() ? std::string(key) : path + "." + key;
  return "field \"" + full + "\": expected " + expectation + ", got " +
         type_name(actual.t) + " (" + describe_value(actual) + ")";
}

bool read_required_number(const Jv& object,
                          const char* key,
                          const std::string& path,
                          double& out,
                          std::string* error) {
  const Jv* value = object.get(key);
  if (!value) {
    return fail(error,
                "missing required field \"" +
                    (path.empty() ? std::string(key) : path + "." + key) +
                    "\"; expected a number");
  }
  if (value->t != Jv::NUM || !std::isfinite(value->n)) {
    return fail(error, field_error(path, key, "a finite number", *value));
  }
  out = value->n;
  return true;
}

bool read_recording(const Jv& source,
                    RecordedTimbre& result,
                    std::string* error) {
  const std::string path = "recorded_timbre";
  auto integer = [&](const Jv& object,
                     const char* field,
                     const std::string& at,
                     int lo,
                     int hi,
                     int& out) {
    double v = 0;
    if (!read_required_number(object, field, at, v, error)) return false;
    if (v < lo || v > hi || std::trunc(v) != v)
      return fail(error,
                  at + "." + field + " must be an integer from " +
                      std::to_string(lo) + " to " + std::to_string(hi));
    out = static_cast<int>(v);
    return true;
  };
  if (!integer(source, "sample_rate", path, 8000, 192000, result.sample_rate))
    return false;
  auto controls = [&](const char* name, double minimum, auto& target) {
    const auto* data = source.get(name);
    if (!data) return true;
    if (data->t != Jv::ARR || data->a.size() != target.size())
      return fail(error, path + "." + name + " expects 50 harmonic values");
    for (size_t i = 0; i < target.size(); ++i) {
      const auto& item = data->a[i];
      if (item.t != Jv::NUM || !(item.n >= minimum && item.n <= 1))
        return fail(error,
                    path + "." + name + " value outside supported range");
      target[i] = item.n;
    }
    return true;
  };
  if (!controls("thickness", -1, result.thickness) ||
      !controls("shaping", 0, result.shaping))
    return false;
  if (const auto* spectrum = source.get("spectrum")) {
    if (source.get("shaping"))
      return fail(error, "recorded_timbre.shaping requires PCM and regions");
    const auto at = path + ".spectrum";
    if (source.get("samples") || source.get("regions") ||
        result.sample_rate != 16000 || spectrum->t != Jv::OBJ)
      return fail(
          error, at + " expects 16000 Hz spectral data without PCM or markers");
    if (!integer(*spectrum, "frame_size", at, 8, 20000, result.frame_size) ||
        !read_required_number(
            *spectrum, "reference_hz", at, result.reference_hz, error))
      return false;
    auto read_table = [&](const char* key, size_t limit, auto& table) {
      const auto* data = spectrum->get(key);
      if (!data || data->t != Jv::ARR || data->a.empty() ||
          data->a.size() > limit)
        return fail(error,
                    at + "." + key + " is missing, empty or exceeds " +
                        std::to_string(limit) + " rows");
      for (const auto& row : data->a) {
        auto& dest = table.emplace_back();
        if (row.t != Jv::ARR || row.a.size() != dest.size())
          return fail(error,
                      at + "." + key + " expects rows of " +
                          std::to_string(dest.size()) + " numbers");
        for (size_t j = 0; j < dest.size(); ++j) {
          if (row.a[j].t != Jv::NUM || !std::isfinite(row.a[j].n))
            return fail(
                error,
                at + "." + key + " contains a non-finite or non-numeric entry");
          dest[j] = row.a[j].n;
        }
      }
      return true;
    };
    return read_table("bins",
                      static_cast<size_t>(result.frame_size / 2),
                      result.bins) &&
           read_table("peaks", 256, result.peaks) &&
           (!spectrum->get("knots") ||
            read_table("knots", 16384, result.knots));
  }
  const auto* pcm = source.get("samples");
  if (!pcm || pcm->t != Jv::ARR || pcm->a.empty() || pcm->a.size() > 960000)
    return fail(
        error, "recorded_timbre.samples must contain 1 to 960000 mono samples");
  result.samples.reserve(pcm->a.size());
  for (const auto& v : pcm->a) {
    if (v.t != Jv::NUM || !std::isfinite(v.n) || std::abs(v.n) > 8)
      return fail(
          error,
          "recorded_timbre.samples must be finite normalized PCM values");
    result.samples.push_back(v.n);
  }
  const auto* regions = source.get("regions");
  if (!regions || regions->t != Jv::ARR || regions->a.empty() ||
      regions->a.size() > 50)
    return fail(error,
                "recorded_timbre.regions must contain 1 to 50 marked regions");
  const int last = static_cast<int>(result.samples.size()) - 1;
  for (const auto& value : regions->a) {
    const auto at =
        path + ".regions[" + std::to_string(result.regions.size()) + "]";
    HarmonicRegion r;
    if (!integer(value, "start", at, 0, last, r.start) ||
        !integer(value, "end", at, r.start + 1, last, r.end) ||
        !integer(value, "multiplier", at, 1, 50, r.multiplier) ||
        !read_required_number(value, "start_hz", at, r.start_hz, error) ||
        !read_required_number(value, "end_hz", at, r.end_hz, error))
      return false;
    const auto* enabled = value.get("enabled");
    if (!enabled || enabled->t != Jv::ARR ||
        enabled->a.size() != r.enabled.size())
      return fail(error, at + ".enabled must contain exactly 50 boolean flags");
    for (size_t i = 0; i < r.enabled.size(); i++) {
      if (enabled->a[i].t != Jv::BOOL)
        return fail(error, at + ".enabled must only contain booleans");
      r.enabled[i] = enabled->a[i].b;
    }
    result.regions.push_back(r);
  }
  return true;
}

bool read_optional_number(const Jv& object,
                          const char* key,
                          const std::string& path,
                          double& out,
                          std::string* error) {
  const Jv* value = object.get(key);
  if (!value || value->t == Jv::NUL) {
    return true;
  }
  if (value->t != Jv::NUM || !std::isfinite(value->n)) {
    return fail(error, field_error(path, key, "a finite number", *value));
  }
  out = value->n;
  return true;
}

bool read_optional_number_opt(const Jv& object,
                              const char* key,
                              const std::string& path,
                              std::optional<double>& out,
                              std::string* error) {
  const Jv* value = object.get(key);
  if (!value || value->t == Jv::NUL) {
    out.reset();
    return true;
  }
  if (value->t != Jv::NUM || !std::isfinite(value->n)) {
    return fail(error, field_error(path, key, "a finite number", *value));
  }
  out = value->n;
  return true;
}

bool read_required_string(const Jv& object,
                          const char* key,
                          const std::string& path,
                          std::string& out,
                          std::string* error) {
  const Jv* value = object.get(key);
  if (!value) {
    return fail(error,
                "missing required field \"" +
                    (path.empty() ? std::string(key) : path + "." + key) +
                    "\"; expected a string");
  }
  if (value->t != Jv::STR) {
    return fail(error, field_error(path, key, "a string", *value));
  }
  out = value->s;
  return true;
}

bool read_optional_string(const Jv& object,
                          const char* key,
                          const std::string& path,
                          std::string& out,
                          std::string* error) {
  const Jv* value = object.get(key);
  if (!value || value->t == Jv::NUL) {
    return true;
  }
  if (value->t != Jv::STR) {
    return fail(error, field_error(path, key, "a string", *value));
  }
  out = value->s;
  return true;
}

bool read_optional_bool(const Jv& object,
                        const char* key,
                        const std::string& path,
                        bool& out,
                        std::string* error) {
  const Jv* value = object.get(key);
  if (!value || value->t == Jv::NUL) {
    return true;
  }
  if (value->t != Jv::BOOL) {
    return fail(error, field_error(path, key, "a boolean", *value));
  }
  out = value->b;
  return true;
}

bool read_note(const Jv& value,
               size_t index,
               SynthNote& note,
               std::string* error) {
  const std::string path = "notes[" + std::to_string(index) + "]";
  if (value.t != Jv::OBJ) {
    return fail(error,
                "field \"" + path + "\": expected an object, got " +
                    type_name(value.t) + " (" + describe_value(value) + ")");
  }
  note.id = "n" + std::to_string(index);
  if (!read_optional_string(value, "id", path, note.id, error) ||
      !read_optional_string(value, "lyric", path, note.lyric, error) ||
      !read_optional_number(value, "midi", path, note.midi, error) ||
      !read_required_number(
          value, "start_seconds", path, note.start_seconds, error) ||
      !read_required_number(
          value, "end_seconds", path, note.end_seconds, error) ||
      !read_optional_number(value,
                            "transition_left_seconds",
                            path,
                            note.transition_left_seconds,
                            error) ||
      !read_optional_number(value,
                            "transition_right_seconds",
                            path,
                            note.transition_right_seconds,
                            error) ||
      !read_optional_number_opt(
          value, "early_end_seconds", path, note.early_end_seconds, error) ||
      !read_optional_number_opt(
          value, "attack_seconds", path, note.attack_seconds, error) ||
      !read_optional_number_opt(
          value, "release_seconds", path, note.release_seconds, error) ||
      !read_optional_bool(value,
                          "put_clear_in_previous_note",
                          path,
                          note.put_clear_in_previous_note,
                          error) ||
      !read_optional_bool(value, "coda_stage", path, note.coda_stage, error)) {
    return false;
  }
  return true;
}

bool read_pitch_note(const Jv& value,
                     size_t index,
                     SynthPitchNote& note,
                     std::string* error) {
  const std::string path = "pitch_notes[" + std::to_string(index) + "]";
  if (value.t != Jv::OBJ) {
    return fail(error,
                "field \"" + path + "\": expected an object, got " +
                    type_name(value.t) + " (" + describe_value(value) + ")");
  }
  if (!read_optional_number(value, "midi", path, note.midi, error) ||
      !read_required_number(
          value, "start_seconds", path, note.start_seconds, error) ||
      !read_required_number(
          value, "end_seconds", path, note.end_seconds, error) ||
      !read_optional_number(value,
                            "transition_left_seconds",
                            path,
                            note.transition_left_seconds,
                            error) ||
      !read_optional_number(value,
                            "transition_right_seconds",
                            path,
                            note.transition_right_seconds,
                            error)) {
    return false;
  }
  return true;
}

bool read_pitch_curve_point(const Jv& value,
                            size_t index,
                            SynthPitchCurvePoint& point,
                            std::string* error) {
  const std::string path = "pitch_curve[" + std::to_string(index) + "]";
  if (value.t != Jv::OBJ) {
    return fail(error,
                "field \"" + path + "\": expected an object, got " +
                    type_name(value.t) + " (" + describe_value(value) + ")");
  }
  return read_required_number(
             value, "time_seconds", path, point.time_seconds, error) &&
         read_required_number(
             value, "midi_pitch", path, point.midi_pitch, error) &&
         read_optional_number(
             value, "interpolation", path, point.interpolation, error);
}

bool read_voice(const Jv& value, VoiceSlotParams& voice, std::string* error) {
  if (value.t != Jv::OBJ) {
    return fail(error,
                "field \"voice\": expected an object, got " +
                    std::string(type_name(value.t)) + " (" +
                    describe_value(value) + ")");
  }
  return read_optional_number(
             value, "formant_width", "voice", voice.formant_width, error) &&
         read_optional_number(value,
                              "high_formant_shift",
                              "voice",
                              voice.high_formant_shift,
                              error) &&
         read_optional_number(value, "height", "voice", voice.height, error) &&
         read_optional_bool(value,
                            "preserve_low_harmonics",
                            "voice",
                            voice.preserve_low_harmonics,
                            error) &&
         read_optional_number(value,
                              "first_harmonic_gain",
                              "voice",
                              voice.first_harmonic_gain,
                              error) &&
         read_optional_number(value,
                              "second_harmonic_gain",
                              "voice",
                              voice.second_harmonic_gain,
                              error) &&
         read_optional_bool(value,
                            "filter_follows_frequency",
                            "voice",
                            voice.filter_follows_frequency,
                            error);
}

bool read_optional_string_opt(const Jv& object,
                              const char* key,
                              const std::string& path,
                              std::optional<std::string>& out,
                              std::string* error) {
  const Jv* value = object.get(key);
  if (!value || value->t == Jv::NUL) {
    out.reset();
    return true;
  }
  if (value->t != Jv::STR) {
    return fail(error, field_error(path, key, "a string", *value));
  }
  out = value->s;
  return true;
}

bool read_baked_segment(const Jv& value,
                        const std::string& path,
                        BakedSeg& segment,
                        std::string* error) {
  if (value.t != Jv::OBJ) {
    return fail(error,
                "field \"" + path + "\": expected an object, got " +
                    type_name(value.t) + " (" + describe_value(value) + ")");
  }
  std::string stage_type_name;
  if (!read_required_string(
          value, "start_key", path, segment.startKey, error) ||
      !read_required_string(value, "end_key", path, segment.endKey, error) ||
      !read_required_string(value, "type", path, stage_type_name, error) ||
      !read_required_number(value, "duration", path, segment.geo, error)) {
    return false;
  }
  segment.stageType = stageTypeFromString(stage_type_name);
  if (segment.stageType == StageType::Unknown) {
    return fail(error,
                "field \"" + path + ".type\": unsupported stage type \"" +
                    stage_type_name + "\"");
  }
  segment.hasStartKey = true;
  segment.hasEndKey = true;
  segment.hasStageType = true;
  segment.hasGeo = true;
  if (!read_optional_number_opt(
          value, "clear_duration", path, segment.cfGeo, error) ||
      !read_optional_number_opt(
          value, "pre_voiced_duration", path, segment.preVoicedGeo, error) ||
      !read_optional_bool(value, "continues", path, segment.continues, error) ||
      !read_optional_bool(
          value, "to_continue", path, segment.toContinue, error) ||
      !read_optional_number_opt(
          value, "start_control_time", path, segment.sct, error) ||
      !read_optional_number_opt(
          value, "start_control_freq", path, segment.scf, error) ||
      !read_optional_number_opt(
          value, "end_control_time", path, segment.ect, error) ||
      !read_optional_number_opt(
          value, "end_control_freq", path, segment.ecf, error) ||
      !read_optional_string_opt(
          value, "start_influencer", path, segment.startInfluencer, error) ||
      !read_optional_number_opt(
          value, "start_influence", path, segment.startInfluence, error) ||
      !read_optional_string_opt(
          value, "end_influencer", path, segment.endInfluencer, error) ||
      !read_optional_number_opt(
          value, "end_influence", path, segment.endInfluence, error)) {
    return false;
  }
  const Jv* volume = value.get("volume_envelope");
  if (volume && volume->t != Jv::NUL) {
    if (volume->t != Jv::ARR) {
      return fail(error,
                  field_error(path, "volume_envelope", "an array", *volume));
    }
    for (size_t i = 0; i < volume->a.size(); i++) {
      const Jv& anchor = volume->a[i];
      const std::string anchor_path =
          path + ".volume_envelope[" + std::to_string(i) + "]";
      if (anchor.t != Jv::OBJ) {
        return fail(error,
                    "field \"" + anchor_path + "\": expected an object, got " +
                        type_name(anchor.t) + " (" + describe_value(anchor) +
                        ")");
      }
      EnvAnchor out;
      if (!read_optional_number(anchor, "x", anchor_path, out.X, error) ||
          !read_optional_number(anchor, "y", anchor_path, out.Y, error) ||
          !read_optional_number(
              anchor, "left_dx", anchor_path, out.LeftDx, error) ||
          !read_optional_number(
              anchor, "left_dy", anchor_path, out.LeftDy, error) ||
          !read_optional_number(
              anchor, "right_dx", anchor_path, out.RightDx, error) ||
          !read_optional_number(
              anchor, "right_dy", anchor_path, out.RightDy, error)) {
        return false;
      }
      segment.vol.push_back(out);
    }
  }
  return true;
}

bool read_baked_stages(const Jv& value, BakedMap& baked, std::string* error) {
  if (value.t != Jv::OBJ) {
    return fail(error,
                "field \"baked_stages\": expected an object keyed by note id");
  }
  for (const auto& entry : value.o) {
    const std::string path = "baked_stages." + entry.first;
    if (entry.second.t != Jv::OBJ) {
      return fail(error,
                  "field \"" + path + "\": expected an object, got " +
                      type_name(entry.second.t) + " (" +
                      describe_value(entry.second) + ")");
    }
    const Jv* core = entry.second.get("core");
    if (!core || core->t != Jv::ARR) {
      return fail(error,
                  "field \"" + path +
                      ".core\": expected an array of baked "
                      "stages");
    }
    BakedNote note;
    note.core.resize(core->a.size());
    for (size_t i = 0; i < core->a.size(); i++) {
      if (!read_baked_segment(core->a[i],
                              path + ".core[" + std::to_string(i) + "]",
                              note.core[i],
                              error)) {
        return false;
      }
    }
    baked[entry.first] = std::move(note);
  }
  return true;
}

bool read_phoneme_specs(const Jv& value,
                        std::map<std::string, std::vector<SpecEntry>>& specs,
                        std::string* error) {
  if (value.t != Jv::OBJ) {
    return fail(error,
                "field \"phoneme_specs\": expected an object keyed by note id");
  }
  for (const auto& entry : value.o) {
    const std::string path = "phoneme_specs." + entry.first;
    if (entry.second.t != Jv::ARR) {
      return fail(error,
                  "field \"" + path +
                      "\": expected an array of phoneme spec "
                      "objects, got " +
                      std::string(type_name(entry.second.t)) + " (" +
                      describe_value(entry.second) + ")");
    }
    std::vector<SpecEntry> parsed;
    parsed.reserve(entry.second.a.size());
    for (size_t i = 0; i < entry.second.a.size(); i++) {
      const Jv& item = entry.second.a[i];
      const std::string item_path = path + "[" + std::to_string(i) + "]";
      if (item.t != Jv::OBJ) {
        return fail(error,
                    "field \"" + item_path +
                        "\": expected a phoneme spec object, got " +
                        std::string(type_name(item.t)) + " (" +
                        describe_value(item) + ")");
      }
      SpecEntry spec;
      if (!read_required_string(item, "sym", item_path, spec.sym, error)) {
        return false;
      }
      if (spec.sym.empty()) {
        return fail(error,
                    "field \"" + item_path +
                        ".sym\": expected a non-empty phoneme symbol");
      }
      std::string role;
      if (!read_required_string(item, "role", item_path, role, error)) {
        return false;
      }
      if (role != "O" && role != "N" && role != "C") {
        return fail(error,
                    "field \"" + item_path +
                        ".role\": expected \"O\", \"N\", or \"C\", got \"" +
                        role + "\"");
      }
      spec.role = role;
      if (!read_optional_number_opt(
              item, "natural", item_path, spec.natural, error) ||
          !read_optional_number_opt(
              item, "stretch", item_path, spec.stretch, error)) {
        return false;
      }
      parsed.push_back(std::move(spec));
    }
    specs[entry.first] = std::move(parsed);
  }
  return true;
}

bool read_timbre_filter(const Jv& value, Gains& gains, std::string* error) {
  if (value.t == Jv::NUL) {
    return true;
  }
  if (value.t == Jv::ARR) {
    std::vector<double> values;
    values.reserve(value.a.size());
    for (size_t i = 0; i < value.a.size(); i++) {
      const Jv& item = value.a[i];
      if (item.t != Jv::NUM || !std::isfinite(item.n)) {
        return fail(
            error,
            field_error("timbre_filter", "values", "a finite number", item));
      }
      values.push_back(item.n);
    }
    if (!values.empty()) {
      gains.isNull = false;
      gains.harmonic = false;
      gains.arr = std::move(values);
    }
    return true;
  }
  if (value.t != Jv::OBJ) {
    return fail(error,
                "field \"timbre_filter\": expected null, an array of "
                "numbers, or an object, got " +
                    std::string(type_name(value.t)) + " (" +
                    describe_value(value) + ")");
  }
  bool harmonic = false;
  if (!read_optional_bool(
          value, "harmonic", "timbre_filter", harmonic, error)) {
    return false;
  }
  const Jv* points = value.get("points");
  if (!points || points->t != Jv::ARR) {
    return fail(error,
                "field \"timbre_filter.points\": expected an array of "
                "filter curve points");
  }
  Gains parsed;
  parsed.isNull = false;
  parsed.harmonic = harmonic;
  for (size_t i = 0; i < points->a.size(); i++) {
    const std::string path = "timbre_filter.points[" + std::to_string(i) + "]";
    const Jv& point_value = points->a[i];
    if (point_value.t != Jv::OBJ) {
      return fail(error,
                  "field \"" + path + "\": expected an object, got " +
                      std::string(type_name(point_value.t)) + " (" +
                      describe_value(point_value) + ")");
    }
    FilterCurvePoint point;
    if (!read_required_number(
            point_value, "start_x", path, point.startX, error) ||
        !read_required_number(
            point_value, "peak_x", path, point.peakX, error) ||
        !read_required_number(point_value, "end_x", path, point.endX, error) ||
        !read_required_number(
            point_value, "left_sharp", path, point.leftSharp, error) ||
        !read_required_number(
            point_value, "right_sharp", path, point.rightSharp, error) ||
        !read_required_number(point_value, "peak", path, point.peak, error) ||
        !read_optional_bool(
            point_value, "increase", path, point.increase, error)) {
      return false;
    }
    parsed.points.push_back(point);
  }
  gains = std::move(parsed);
  return true;
}

bool read_technique(const Jv& value,
                    size_t index,
                    TechniqueEvent& technique,
                    std::string* error) {
  const std::string path = "techniques[" + std::to_string(index) + "]";
  if (value.t != Jv::OBJ) {
    return fail(error,
                "field \"" + path + "\": expected an object, got " +
                    type_name(value.t) + " (" + describe_value(value) + ")");
  }
  if (!read_required_string(value, "type", path, technique.type, error) ||
      !read_optional_number(value, "start", path, technique.start, error) ||
      !read_optional_number(value, "end", path, technique.end, error) ||
      !read_optional_number(value, "peak", path, technique.peak, error) ||
      !read_optional_number(value, "rate", path, technique.rate, error) ||
      !read_optional_number(value, "phase", path, technique.phase, error) ||
      !read_optional_number(value, "sharp", path, technique.sharp, error) ||
      !read_optional_number(value, "peak_at", path, technique.peak_at, error) ||
      !read_optional_bool(value, "increase", path, technique.increase, error)) {
    return false;
  }
  if (const Jv* ratio = value.get("sine_ratio")) {
    if (ratio->t != Jv::NUL) {
      if (ratio->t != Jv::NUM || !std::isfinite(ratio->n) || ratio->n < 0.0 ||
          ratio->n > 1.0) {
        return fail(
            error,
            field_error(
                path, "sine_ratio", "a number in the range 0-1", *ratio));
      }
      technique.sine_ratio = ratio->n;
    }
  }
  return true;
}

}  // namespace

std::optional<SynthesisRequest> parse_synthesis_request_json(
    const std::string& text, std::string* error) {
  bool parsed = false;
  Jv root = JParser::parse(text, parsed);
  if (!parsed) {
    if (error) {
      *error = "invalid JSON request payload";
    }
    return std::nullopt;
  }
  if (root.t != Jv::OBJ) {
    if (error) {
      *error =
          "invalid synthesis request: expected a JSON object at the root, "
          "got " +
          std::string(type_name(root.t)) + " (" + describe_value(root) + ")";
    }
    return std::nullopt;
  }

  std::string format;
  if (!read_required_string(root, "format", "", format, error)) {
    return std::nullopt;
  }
  if (format != kSynthesisRequestFormat) {
    if (error) {
      *error = "unsupported synthesis request format \"" + format +
               "\"; supported format: \"" +
               std::string(kSynthesisRequestFormat) + "\"";
    }
    return std::nullopt;
  }

  SynthesisRequest request;
  if (!read_optional_number(
          root, "sample_rate", "", request.sample_rate, error) ||
      !read_optional_number(
          root, "total_seconds", "", request.total_seconds, error) ||
      !read_optional_number(root,
                            "clear_consonant_gain",
                            "",
                            request.clear_consonant_gain,
                            error) ||
      !read_optional_string(root, "voicebank", "", request.voicebank, error)) {
    return std::nullopt;
  }

  const Jv* notes = root.get("notes");
  if (!notes || notes->t != Jv::ARR) {
    if (error) {
      *error = "field \"notes\": expected an array of note objects";
    }
    return std::nullopt;
  }
  request.notes.resize(notes->a.size());
  for (size_t i = 0; i < notes->a.size(); i++) {
    if (!read_note(notes->a[i], i, request.notes[i], error)) {
      return std::nullopt;
    }
  }

  if (const Jv* baked_stages = root.get("baked_stages")) {
    if (baked_stages->t != Jv::NUL &&
        !read_baked_stages(*baked_stages, request.baked_stages, error)) {
      return std::nullopt;
    }
  }
  if (const Jv* phoneme_specs = root.get("phoneme_specs")) {
    if (phoneme_specs->t != Jv::NUL &&
        !read_phoneme_specs(*phoneme_specs, request.phoneme_specs, error)) {
      return std::nullopt;
    }
  }

  if (const Jv* pitch_notes = root.get("pitch_notes")) {
    if (pitch_notes->t != Jv::NUL) {
      if (pitch_notes->t != Jv::ARR) {
        if (error) {
          *error =
              "field \"pitch_notes\": expected an array of pitch note "
              "objects";
        }
        return std::nullopt;
      }
      request.pitch_notes.resize(pitch_notes->a.size());
      for (size_t i = 0; i < pitch_notes->a.size(); i++) {
        if (!read_pitch_note(
                pitch_notes->a[i], i, request.pitch_notes[i], error)) {
          return std::nullopt;
        }
      }
    }
  }

  if (const Jv* voice = root.get("voice")) {
    if (voice->t != Jv::NUL && !read_voice(*voice, request.voice, error)) {
      return std::nullopt;
    }
  }
  if (const Jv* timbre = root.get("timbre")) {
    if (timbre->t != Jv::NUL) {
      std::string timbre_error;
      auto parsed_timbre = parse_timbre_curves_json(*timbre, &timbre_error);
      if (!parsed_timbre.has_value()) {
        if (error) {
          *error = timbre_error.rfind("field \"timbre\"", 0) == 0
                       ? timbre_error
                       : "field \"timbre\": " + timbre_error;
        }
        return std::nullopt;
      }
      request.vocal_timbre = std::move(*parsed_timbre);
    }
  }
  if (const Jv* recording = root.get("recorded_timbre");
      recording && recording->t != Jv::NUL) {
    if (request.vocal_timbre) {
      fail(error, "Specify only one of timbre and recorded_timbre");
      return std::nullopt;
    }
    if (!read_recording(*recording, request.recorded_timbre.emplace(), error))
      return std::nullopt;
  }
  if (const Jv* filter = root.get("timbre_filter")) {
    if (!read_timbre_filter(*filter, request.timbre_filter, error)) {
      return std::nullopt;
    }
  }
  if (const Jv* pitch_curve = root.get("pitch_curve")) {
    if (pitch_curve->t != Jv::NUL) {
      if (pitch_curve->t != Jv::ARR) {
        if (error) {
          *error =
              "field \"pitch_curve\": expected an array of pitch curve points";
        }
        return std::nullopt;
      }
      request.pitch_curve.resize(pitch_curve->a.size());
      for (size_t i = 0; i < pitch_curve->a.size(); i++) {
        if (!read_pitch_curve_point(
                pitch_curve->a[i], i, request.pitch_curve[i], error)) {
          return std::nullopt;
        }
      }
    }
  }
  if (const Jv* techniques = root.get("techniques")) {
    if (techniques->t != Jv::NUL) {
      if (techniques->t != Jv::ARR) {
        if (error) {
          *error =
              "field \"techniques\": expected an array of technique "
              "objects";
        }
        return std::nullopt;
      }
      request.techniques.resize(techniques->a.size());
      for (size_t i = 0; i < techniques->a.size(); i++) {
        if (!read_technique(
                techniques->a[i], i, request.techniques[i], error)) {
          return std::nullopt;
        }
      }
    }
  }
  if (const Jv* following = root.get("following_transitions")) {
    if (following->t != Jv::NUL) {
      if (following->t != Jv::OBJ) {
        if (error) {
          *error =
              "field \"following_transitions\": expected an object keyed "
              "by note id";
        }
        return std::nullopt;
      }
      for (const auto& entry : following->o) {
        const std::string path = "following_transitions." + entry.first;
        if (entry.second.t != Jv::OBJ) {
          if (error) {
            *error = field_error("following_transitions",
                                 entry.first.c_str(),
                                 "an object",
                                 entry.second);
          }
          return std::nullopt;
        }
        FollowingTransitionParams params;
        if (!read_optional_bool(
                entry.second, "enabled", path, params.enabled, error) ||
            !read_optional_string(
                entry.second, "start_key", path, params.start_key, error) ||
            !read_optional_string(
                entry.second, "end_key", path, params.end_key, error) ||
            !read_optional_number(
                entry.second, "duration", path, params.duration, error) ||
            !read_optional_bool(entry.second,
                                "continues_from_left",
                                path,
                                params.continues_from_left,
                                error) ||
            !read_optional_bool(entry.second,
                                "continues_to_right",
                                path,
                                params.continues_to_right,
                                error)) {
          return std::nullopt;
        }
        request.following_transitions[entry.first] = params;
      }
    }
  }
  if (const Jv* continuations = root.get("core_continuations")) {
    if (continuations->t != Jv::NUL) {
      if (continuations->t != Jv::OBJ) {
        if (error) {
          *error =
              "field \"core_continuations\": expected an object keyed by "
              "note id";
        }
        return std::nullopt;
      }
      for (const auto& entry : continuations->o) {
        const std::string path = "core_continuations." + entry.first;
        if (entry.second.t != Jv::OBJ) {
          if (error) {
            *error = field_error("core_continuations",
                                 entry.first.c_str(),
                                 "an object",
                                 entry.second);
          }
          return std::nullopt;
        }
        CoreContinuationParams params;
        if (!read_optional_bool(
                entry.second, "from_left", path, params.from_left, error) ||
            !read_optional_bool(
                entry.second, "to_right", path, params.to_right, error)) {
          return std::nullopt;
        }
        request.core_continuations[entry.first] = params;
      }
    }
  }
  return request;
}

}  // namespace supercharm::engine
