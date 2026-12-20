#include "supercharm/engine/timbre_curves.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace supercharm::engine {
namespace {

bool fail(std::string* error, std::string message) {
  if (error != nullptr) {
    *error = std::move(message);
  }
  return false;
}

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

bool read_number(const Jv& object,
                 const char* key,
                 const std::string& path,
                 double& out,
                 std::string* error) {
  const Jv* value = object.get(key);
  const std::string full =
      path.empty() ? std::string(key) : path + "." + std::string(key);
  if (value == nullptr) {
    return fail(
        error,
        "missing required field \"" + full + "\"; expected a finite number");
  }
  if (value->t != Jv::NUM || !std::isfinite(value->n)) {
    return fail(error,
                "field \"" + full + "\": expected a finite number, got " +
                    type_name(value->t));
  }
  out = value->n;
  return true;
}

std::array<double, kTimbreCurveLength> eval_piecewise_curve(
    const std::vector<double>& xs, const std::vector<double>& values) {
  std::array<double, kTimbreCurveLength> out{};
  const size_t n = xs.size();
  if (n == 0) {
    return out;
  }
  if (n == 1) {
    out.fill(values[0]);
    return out;
  }
  int first_end = static_cast<int>(std::floor(xs[0]));
  first_end = std::min(first_end, kTimbreCurveLength - 1);
  for (int i = 0; i <= first_end; ++i) {
    out[static_cast<size_t>(i)] = values[0];
  }
  for (size_t j = 1; j < n; ++j) {
    const double x0 = xs[j - 1];
    const double x1 = xs[j];
    const double v0 = values[j - 1];
    const double v1 = values[j];
    int start = static_cast<int>(std::ceil(x0));
    if (start < 0) {
      start = 0;
    }
    int end = static_cast<int>(std::floor(x1));
    end = std::min(end, kTimbreCurveLength - 1);
    if (start <= end) {
      if (x1 == x0) {
        const double avg = (v1 + v0) * 0.5;
        for (int i = start; i <= end; ++i) {
          out[static_cast<size_t>(i)] = avg;
        }
      } else {
        for (int i = start; i <= end; ++i) {
          out[static_cast<size_t>(i)] =
              ((static_cast<double>(i) - x0) * (v1 - v0)) / (x1 - x0) + v0;
        }
      }
    }
    if (j == n - 1) {
      int last_start = static_cast<int>(std::ceil(x1));
      if (last_start < 0) {
        last_start = 0;
      }
      for (int i = last_start; i < kTimbreCurveLength; ++i) {
        out[static_cast<size_t>(i)] = v1;
      }
    }
  }
  return out;
}

bool parse_value_curve(const Jv& root,
                       const char* key,
                       std::array<double, kTimbreCurveLength>& out,
                       std::string* error) {
  const Jv* curve = root.get(key);
  if (curve == nullptr) {
    return fail(error,
                "missing required field \"" + std::string(key) +
                    "\"; expected a timbre curve object");
  }
  if (curve->t != Jv::OBJ) {
    return fail(error,
                "field \"" + std::string(key) + "\": expected an object, got " +
                    type_name(curve->t));
  }
  const std::string path = key;
  double min_value = 0.0;
  double max_value = 0.0;
  if (!read_number(*curve, "min_value", path, min_value, error) ||
      !read_number(*curve, "max_value", path, max_value, error)) {
    return false;
  }
  const Jv* points = curve->get("points");
  if (points == nullptr || points->t != Jv::ARR) {
    return fail(
        error,
        "field \"" + path + ".points\": expected an array of curve points");
  }
  std::vector<double> xs;
  std::vector<double> values;
  xs.reserve(points->a.size());
  values.reserve(points->a.size());
  for (size_t i = 0; i < points->a.size(); ++i) {
    const Jv& point = points->a[i];
    const std::string point_path = path + ".points[" + std::to_string(i) + "]";
    if (point.t != Jv::OBJ) {
      return fail(error,
                  "field \"" + point_path + "\": expected an object, got " +
                      type_name(point.t));
    }
    double harmonic = 0.0;
    double value = 0.0;
    if (!read_number(point, "harmonic", point_path, harmonic, error) ||
        !read_number(point, "value", point_path, value, error)) {
      return false;
    }
    xs.push_back(harmonic);
    values.push_back(min_value + (max_value - min_value) * value);
  }
  out = eval_piecewise_curve(xs, values);
  return true;
}

bool parse_frequency_curve(const Jv& root,
                           TimbreCurves& curves,
                           std::string* error) {
  const Jv* curve = root.get("frequency");
  if (curve == nullptr) {
    return fail(error,
                "missing required field \"frequency\"; expected a timbre curve "
                "object");
  }
  if (curve->t != Jv::OBJ) {
    return fail(error,
                "field \"frequency\": expected an object, got " +
                    std::string(type_name(curve->t)));
  }
  const std::string path = "frequency";
  if (!read_number(
          *curve, "min_value", path, curves.frequency_min_value, error) ||
      !read_number(
          *curve, "max_value", path, curves.frequency_max_value, error)) {
    return false;
  }
  const Jv* points = curve->get("points");
  if (points == nullptr || points->t != Jv::ARR) {
    return fail(error,
                "field \"frequency.points\": expected an array of "
                "curve points");
  }
  std::vector<double> xs;
  std::vector<double> max_values;
  std::vector<double> min_values;
  xs.reserve(points->a.size());
  max_values.reserve(points->a.size());
  min_values.reserve(points->a.size());
  for (size_t i = 0; i < points->a.size(); ++i) {
    const Jv& point = points->a[i];
    const std::string point_path = path + ".points[" + std::to_string(i) + "]";
    if (point.t != Jv::OBJ) {
      return fail(error,
                  "field \"" + point_path + "\": expected an object, got " +
                      type_name(point.t));
    }
    double harmonic = 0.0;
    double min_value = 0.0;
    double max_value = 0.0;
    if (!read_number(point, "harmonic", point_path, harmonic, error) ||
        !read_number(point, "min_value", point_path, min_value, error) ||
        !read_number(point, "max_value", point_path, max_value, error)) {
      return false;
    }
    xs.push_back(harmonic);
    const double range =
        curves.frequency_max_value - curves.frequency_min_value;
    min_values.push_back(curves.frequency_min_value +
                         range * (min_value + 1.0) * 0.5);
    max_values.push_back(curves.frequency_min_value +
                         range * (max_value + 1.0) * 0.5);
  }
  curves.frequency_max = eval_piecewise_curve(xs, max_values);
  curves.frequency_min = eval_piecewise_curve(xs, min_values);
  return true;
}

uint64_t double_bits(double value) {
  uint64_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  return bits;
}

}  // namespace

std::optional<TimbreCurves> parse_timbre_curves_json(const Jv& object,
                                                     std::string* error) {
  if (object.t != Jv::OBJ) {
    fail(error,
         "field \"timbre\": expected an object, got " +
             std::string(type_name(object.t)));
    return std::nullopt;
  }
  TimbreCurves curves;
  if (!parse_value_curve(object, "amplitude", curves.amplitude, error) ||
      !parse_value_curve(
          object, "amplitude_speed", curves.amplitude_speed, error) ||
      !parse_value_curve(
          object, "amplitude_random", curves.amplitude_random_shape, error) ||
      !parse_frequency_curve(object, curves, error) ||
      !parse_value_curve(
          object, "frequency_speed", curves.frequency_speed, error) ||
      !parse_value_curve(
          object, "frequency_random", curves.frequency_random_shape, error)) {
    return std::nullopt;
  }
  return curves;
}

std::optional<TimbreCurves> parse_timbre_curves_text(const std::string& text,
                                                     std::string* error) {
  bool ok = false;
  const Jv root = JParser::parse(text, ok);
  if (!ok) {
    fail(error, "invalid JSON timbre curve definition");
    return std::nullopt;
  }
  return parse_timbre_curves_json(root, error);
}

uint64_t timbre_curves_checksum(const TimbreCurves& curves) {
  uint64_t sum = 0;
  for (int i = 0; i < kTimbreCurveLength; ++i) {
    const size_t idx = static_cast<size_t>(i);
    const uint64_t a = double_bits(curves.amplitude[idx]) +
                       double_bits(curves.frequency_min[idx]);
    const uint64_t b = double_bits(curves.frequency_speed[idx]) +
                       double_bits(curves.amplitude_speed[idx]);
    const uint64_t c = double_bits(curves.frequency_random_shape[idx]);
    const uint64_t d = double_bits(curves.amplitude_random_shape[idx]);
    const uint64_t e = double_bits(curves.frequency_max[idx]);
    const uint64_t v =
        a * 67ULL + b * 61ULL + c * 53ULL + d * 57ULL + e * 71ULL;
    sum += v * static_cast<uint64_t>(i + 1);
  }
  return sum;
}

}  // namespace supercharm::engine
