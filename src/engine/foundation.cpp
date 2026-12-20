// engine/foundation.cpp —— ④b 第 4g 批：FoundationPhone 求值机器（逐行对齐
// offline-engine.js 2540-2648）
#include "supercharm/engine/foundation.h"

#include <cmath>

namespace supercharm::engine {

const char* const FOUNDATION_PROBE_NAMES[6] = {
    "base", "narrow", "wide", "far_wide", "negative_high", "high"};

namespace {
const double FOUNDATION_SENTINEL = 4.650811661917958e-05;

double slotCenter(const std::array<double, 6>& s) {
  return (s[1] + s[2]) * 0.5;
}
double slotBandwidth(const std::array<double, 6>& s) { return s[2] - s[1]; }
double phoneLerp(double a, double b, double t) { return a + (b - a) * t; }

// checkedInteger：非有限 / |v−round(v)|>1e-5 → throw
std::optional<double> checkedInteger(double value) {
  if (!std::isfinite(value)) return std::nullopt;
  const double r = std::round(
      value);  // JS Math.round（半向上；负方向不同，但这里是整数附近）
  if (std::fabs(value - r) > 1e-5) return std::nullopt;
  return r;
}
}  // namespace

std::optional<std::vector<FSlot>> interpolatePhoneFormants(
    const std::vector<FSlot>& left, const std::vector<FSlot>& right, double t) {
  std::vector<FSlot> out;
  out.reserve(left.size());
  for (size_t i = 0; i < left.size(); i++) {
    const FSlot& s = left[i];
    const FSlot o = (i < right.size()) ? right[i] : FSlot{};
    if (!s.has_value() || !o.has_value()) {
      out.push_back(std::nullopt);
      continue;
    }
    std::array<double, 6> r{phoneLerp((*s)[0], (*o)[0], t),
                            phoneLerp((*s)[1], (*o)[1], t),
                            phoneLerp((*s)[2], (*o)[2], t),
                            0,
                            0,
                            (*s)[5]};
    out.push_back(r);
  }
  return out;
}

std::optional<std::vector<FSlot>> phoneWidthAxis(const FoundationPhone& phone,
                                                 double formantWidth) {
  if (formantWidth <= 1.0)
    return interpolatePhoneFormants(
        phone.base, phone.narrow, (1.0 - formantWidth) / 0.25);
  if (formantWidth <= 1.3)
    return interpolatePhoneFormants(
        phone.base, phone.wide, (formantWidth - 1.0) / 0.3);
  if (formantWidth <= 2.0)
    return interpolatePhoneFormants(
        phone.wide, phone.far_wide, (formantWidth - 1.3) / 0.7);
  return phone.far_wide;
}

std::optional<std::vector<FSlot>> phoneHighAxis(const FoundationPhone& phone,
                                                double highFormantShift) {
  const double t = std::fabs(highFormantShift);
  if (t == 0) return phone.base;
  return highFormantShift < 0
             ? interpolatePhoneFormants(phone.negative_high, phone.base, 1 - t)
             : interpolatePhoneFormants(phone.base, phone.high, t);
}

std::optional<std::vector<FSlot>> combinePhoneAxes(
    const std::vector<FSlot>& base,
    const std::vector<FSlot>& width,
    const std::vector<FSlot>& high) {
  std::vector<FSlot> out;
  out.reserve(base.size());
  for (size_t i = 0; i < base.size(); i++) {
    const FSlot& b = base[i];
    const FSlot w = (i < width.size()) ? width[i] : FSlot{};
    const FSlot h = (i < high.size()) ? high[i] : FSlot{};
    if (!b.has_value() || !w.has_value() || !h.has_value()) {
      out.push_back(w.has_value() ? w : h);
      continue;
    }
    const double amp =
        (*b)[0] > 0 ? ((*w)[0] * (*h)[0]) / (*b)[0] : (*w)[0] + (*h)[0];
    const double center = slotCenter(*w) + slotCenter(*h) - slotCenter(*b);
    const double bw = std::fmax(
        0, (slotBandwidth(*w) + slotBandwidth(*h) - slotBandwidth(*b)) * 0.5);
    const bool flag = ((*w)[5] == 1 || (*h)[5] == 1);
    std::array<double, 6> r{
        std::fmax(0, amp), center - bw, center + bw, 0, 0, flag ? 1.0 : 0.0};
    out.push_back(r);
  }
  return out;
}

std::optional<std::vector<FSlot>> evaluateFoundationPhone(
    const FoundationPhone& phone,
    double formantWidth,
    double highFormantShift) {
  if (!(formantWidth >= 0.75)) return std::nullopt;
  if (!(highFormantShift >= -1 && highFormantShift <= 1)) return std::nullopt;
  auto width = phoneWidthAxis(phone, formantWidth);
  if (!width.has_value()) return std::nullopt;
  auto high = phoneHighAxis(phone, highFormantShift);
  if (!high.has_value()) return std::nullopt;
  return combinePhoneAxes(phone.base, *width, *high);
}

std::optional<std::vector<double>> readFoundationProbe(
    const std::optional<std::vector<std::vector<double>>>& probe,
    const char* /*probeName*/) {
  if (!probe.has_value() || probe->size() != 5) return std::nullopt;
  const size_t size = (*probe)[0].size();
  for (const auto& r : *probe)
    if (r.size() != size) return std::nullopt;
  std::vector<double> out(size, 0.0);
  for (size_t i = 0; i < size; i++) {
    double sum = 0;
    for (size_t r = 0; r < 5; r++) {
      // w = (((r*(3+size) + 3 + i) % 3) == 1) ? SENTINEL : 1.0
      const double w = (static_cast<double>((r * (3 + size) + 3 + i) % 3) == 1)
                           ? FOUNDATION_SENTINEL
                           : 1.0;
      sum += (*probe)[r][i] / w;
    }
    out[i] = sum / 5;
  }
  return out;
}

std::optional<PhoneRecord> parseFoundationRecord(
    const std::vector<double>& values) {
  if (values.size() < 12) return std::nullopt;
  auto cp = checkedInteger(values[0]);
  if (!cp.has_value()) return std::nullopt;
  PhoneRecord rec;
  rec.codepoint = *cp;
  rec.slots.assign(11, std::nullopt);
  size_t cur = 1;
  for (int slot = 0; slot < 11; slot++) {
    if (cur >= values.size())
      return std::nullopt;  // cur++ 越界（JS undefined → checkedInteger throw）
    auto presenceO = checkedInteger(values[cur++]);
    if (!presenceO.has_value()) return std::nullopt;
    const double presence = *presenceO;
    if (presence == 0) continue;
    if (presence != 1 || cur + 4 > values.size()) return std::nullopt;
    const double amp = values[cur++];
    auto flagO = checkedInteger(values[cur++]);
    if (!flagO.has_value()) return std::nullopt;
    const bool flag = *flagO != 0;
    const double lower = values[cur++];
    const double upper = values[cur++];
    if (!std::isfinite(amp) || !std::isfinite(lower) || !std::isfinite(upper))
      return std::nullopt;
    rec.slots[static_cast<size_t>(slot)] =
        std::array<double, 6>{amp, lower, upper, 0, 0, flag ? 1.0 : 0.0};
  }
  if (cur != values.size()) return std::nullopt;
  return rec;
}

std::optional<FoundationPhone> readFoundationPhone(
    const FoundationProbes& probes) {
  FoundationPhone phone;
  std::vector<FSlot>* dst[6] = {&phone.base,
                                &phone.narrow,
                                &phone.wide,
                                &phone.far_wide,
                                &phone.negative_high,
                                &phone.high};
  for (int k = 0; k < 6; k++) {
    auto values =
        readFoundationProbe(probes.probe[k], FOUNDATION_PROBE_NAMES[k]);
    if (!values.has_value()) return std::nullopt;
    auto rec = parseFoundationRecord(*values);
    if (!rec.has_value()) return std::nullopt;
    *dst[k] = rec->slots;
  }
  return phone;
}

std::optional<std::vector<FSlot>> foundationStageSlots(
    const FoundationProbes& probes,
    double formantWidth,
    double highFormantShift) {
  auto phone = readFoundationPhone(probes);
  if (!phone.has_value()) return std::nullopt;
  auto evaluated =
      evaluateFoundationPhone(*phone, formantWidth, highFormantShift);
  if (!evaluated.has_value()) return std::nullopt;
  std::vector<FSlot> out;
  out.reserve(evaluated->size());
  for (const auto& s : *evaluated) {
    if (!s.has_value()) {
      out.push_back(std::nullopt);
      continue;
    }
    out.push_back(std::array<double, 6>{(*s)[0], (*s)[1], (*s)[2], 0, 0, 0});
  }
  return out;
}

}  // namespace supercharm::engine
