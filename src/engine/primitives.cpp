// engine/primitives.cpp —— 第 1 批纯数学原语（逐行对齐 offline-engine.js
// 默认路径）
#define _USE_MATH_DEFINES
#include "supercharm/engine/primitives.h"

#include <array>
#include <cmath>

namespace supercharm::engine {

double clamp(double v, double lo, double hi) {
  return v < lo ? lo : v > hi ? hi : v;
}

double roundHalfAway(double x) {
  return x < 0 ? -std::round(-x) : std::round(x);
}

double nativeRound(double x) { return x < 0 ? -std::round(-x) : std::round(x); }

double nativeClamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

int toInt32(double x) { return static_cast<int>(x); }

double extraWidth(double fw) { return clamp((fw - 2) / 3, 0, 1); }

double edgeWidthHz(double fw) { return 195 + 1005 * extraWidth(fw); }

double frequencyGridHz(int i) { return 8 * (static_cast<double>(i) + 0.5); }

double edgeWindow(int k) {
  if (k >= 0 && k < 50000) {
    static const std::array<double, 50000> kTable = [] {
      std::array<double, 50000> table{};
      for (int i = 0; i < 50000; ++i) {
        table[static_cast<size_t>(i)] = std::cos((M_PI * i) / 50000);
      }
      return table;
    }();
    return kTable[static_cast<size_t>(k)];
  }
  return std::cos((M_PI * k) / 50000);
}

double frequencyToBandIndex(double f) { return roundHalfAway(f / 8 - 0.5); }

double mapInteger(double o0, double o1, double i0, double i1, double v) {
  if (i0 == i1) return toInt32((o0 + o1) / 2);
  const double d = ((v - i0) * (o1 - o0)) / (i1 - i0);
  return o0 + roundHalfAway(d);
}

// JS 源 43-77 行逐语句转写（FLOOR_HI=0 默认路径）
// NaN 输入下 JS 的各比较均 false、循环条件 NaN 比较 false ⇒
// 净效果为无操作；这里显式早退等价。
void addInterval(std::vector<double>& weights,
                 double amp,
                 double lowerHz,
                 double upperHz,
                 double scale,
                 double formantWidth,
                 bool fixedLength,
                 int* touched_lo,
                 int* touched_hi) {
  if (!std::isfinite(amp) || !std::isfinite(lowerHz) || !std::isfinite(upperHz))
    return;
  if (!(scale > 0) || upperHz < lowerHz) return;
  if (amp == 0 || lowerHz > 8000 || upperHz < 0) return;
  const double loD = frequencyToBandIndex(lowerHz / scale);
  const double loClamped =
      loD > 0 ? loD : 0.0;  // Math.max(0, ...)（输出可为负）
  const double hiD = frequencyToBandIndex(std::fmin(8000, upperHz) / scale);
  const double hiClamped = hiD < 999 ? hiD : 999.0;
  const int lo = static_cast<int>(loClamped);
  const int hi = static_cast<int>(hiClamped);
  if (lo >= 1000 || hi < 0 || hi < lo) return;

  // JS 数组自动扩容语义：写入前补零到 1000（Float64Array=fixedLength
  // 时越界写丢弃、不扩容）
  if (!fixedLength && weights.size() < 1000) {
    weights.resize(1000, 0.0);
  }
  const int weight_limit =
      fixedLength ? static_cast<int>(weights.size()) : 1000000;
  auto put = [&](int idx, double v) {
    if (idx < 0 || idx >= weight_limit) return;
    weights[static_cast<size_t>(idx)] += v;
    if (touched_lo != nullptr && idx < *touched_lo) {
      *touched_lo = idx;
    }
    if (touched_hi != nullptr && idx > *touched_hi) {
      *touched_hi = idx;
    }
  };

  for (int j = lo; j <= hi; ++j) put(j, amp);

  const double ew = edgeWidthHz(formantWidth);
  const double leftHz = scale * frequencyGridHz(lo) - ew;
  const double idx4 = frequencyToBandIndex(leftHz / scale);
  const double leftFloor = leftHz > 0 ? leftHz : 0;
  const double idx5Raw = frequencyToBandIndex(leftFloor / scale);
  const int idx5 = idx5Raw > 0 ? static_cast<int>(idx5Raw) : 0;
  for (int j = idx5; j < lo; ++j) {
    const double k = mapInteger(49999, 0, idx4 - 1, lo, j);
    put(j, amp * ((edgeWindow(static_cast<int>(k)) + 1) * 0.5));
  }
  const double rightHz = scale * frequencyGridHz(hi) + ew;
  const double idx7 = frequencyToBandIndex(rightHz / scale);
  const double idx8Raw = frequencyToBandIndex(std::fmin(8000, rightHz) / scale);
  const int idx8 = idx8Raw < 999 ? static_cast<int>(idx8Raw) : 999;
  for (int j = hi + 1; j <= idx8; ++j) {
    const double k = mapInteger(0, 49999, hi, idx7 + 1, j);
    put(j, amp * ((edgeWindow(static_cast<int>(k)) + 1) * 0.5));
  }
}

double cubicUnit(double c1, double c2, double t) {
  const double u = 1 - t;
  return 3 * c1 * t * u * u + 3 * c2 * t * t * u + t * t * t;
}

std::optional<Slot3> slotFields(const std::optional<Slot3>& sa,
                                const std::optional<Slot3>& sb,
                                double morph) {
  if (!sa.has_value() && !sb.has_value()) return std::nullopt;
  double amp, lo, hi;
  if (!sa.has_value()) {
    amp = sb->amp * morph;
    lo = sb->lo;
    hi = sb->hi;
  } else if (!sb.has_value()) {
    amp = sa->amp * (1 - morph);
    lo = sa->lo;
    hi = sa->hi;
  } else {
    amp = sa->amp + (sb->amp - sa->amp) * morph;
    lo = sa->lo + (sb->lo - sa->lo) * morph;
    hi = sa->hi + (sb->hi - sa->hi) * morph;
  }
  return Slot3{amp, lo, hi};
}

double sampleNativeTimbreFilter(const std::vector<double>& gains,
                                double bandCoordinate) {
  const double n = static_cast<double>(gains.size());
  if (n == 0) return 1;
  const double band = clamp(bandCoordinate, 0, n - 1);
  const double i0 = std::floor(band);
  const double i1 = std::fmin(n - 1, i0 + 1);
  return gains[static_cast<size_t>(i0)] +
         (gains[static_cast<size_t>(i1)] - gains[static_cast<size_t>(i0)]) *
             (band - i0);
}

double evalFilterCurvePoint(const FilterCurvePoint& p, double x) {
  const double s = p.startX, k = p.peakX, e = p.endX;
  if (x <= s || x >= e) return 0;
  double t, sharp;
  if (x <= k) {
    t = std::fabs(k - s) < 1e-12 ? 0 : -M_PI * (k - x) / (k - s);
    sharp = p.leftSharp;
  } else {
    t = std::fabs(k - e) < 1e-12 ? 0 : M_PI * (x - k) / (e - k);
    sharp = p.rightSharp;
  }
  double v = (1 + std::cos(t)) / 2;
  v = std::pow(v, sharp);
  v *= p.peak;
  if (!p.increase) v = -v;
  return v;
}

double evalFilterCurve(const std::vector<FilterCurvePoint>& points, double x) {
  double sum = 0;
  for (const auto& p : points) {
    if (p.startX <= x && x <= p.endX) sum += evalFilterCurvePoint(p, x);
  }
  return sum;
}

double roundedPeriod(double f0, double scale) {
  if (!std::isfinite(f0) || !(f0 > 0)) return 0;
  const double v = (16000 / f0) * scale;
  if (!std::isfinite(v) || v >= 2147483647) return 0;
  return std::trunc(v + 0.5);
}

void cubicCurvePoint(double sx,
                     double sy,
                     double c1x,
                     double c1y,
                     double c2x,
                     double c2y,
                     double ex,
                     double ey,
                     double t,
                     double out[2]) {
  const double t2 = t * t, t3 = t2 * t;
  const double u = 1 - t, u2 = u * u, u3 = u2 * u;
  out[0] = sx * u3 + 3 * c1x * t * u2 + 3 * c2x * t2 * u + ex * t3;
  out[1] = sy * u3 + 3 * c1y * t * u2 + 3 * c2y * t2 * u + ey * t3;
}

double PITCH_MIDDLE_C_HERTZ =
    261.63;  // NativeMiddleCHertz [static]（JS 默认，env 覆盖在发行形态不实现）

double midiToHertz(double midi) {
  return PITCH_MIDDLE_C_HERTZ * std::pow(2, (midi - 60) / 12);
}

}  // namespace supercharm::engine
