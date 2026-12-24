// engine/primitives.cpp —— 第 1 批纯数学原语（逐行对齐 offline-engine.js
// 默认路径）
#define _USE_MATH_DEFINES
#include "supercharm/engine/primitives.h"

#include <algorithm>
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

double frequencyToBandIndex(double f) {
  // For positive grid coordinates, half-away rounding of f/8 - 0.5
  // selects the containing 8 Hz band. Keep the original zero tie at -1.
  if (f >= 4 && f <= 8000) return static_cast<int>(f / 8);
  return roundHalfAway(f / 8 - 0.5);
}

double mapInteger(double o0, double o1, double i0, double i1, double v) {
  if (i0 == i1) return toInt32((o0 + o1) / 2);
  const double d = ((v - i0) * (o1 - o0)) / (i1 - i0);
  return o0 + roundHalfAway(d);
}

namespace {

// The rounded band endpoints make the edge shape depend only on its
// integer width. Keep separate directions because half steps round away
// from zero before the output offset is added.
constexpr int kCachedWidth = 128;
struct EdgeWindows {
  double left[kCachedWidth + 1][kCachedWidth];
  double right[kCachedWidth + 1][kCachedWidth];

  EdgeWindows() {
    for (int width = 1; width <= kCachedWidth; ++width) {
      for (int i = 0; i < width; ++i) {
        const int k =
            static_cast<int>(mapInteger(0, 49999, 0, width + 1, i + 1));
        left[width][i] = (edgeWindow(49999 - k) + 1) * 0.5;
        right[width][i] = (edgeWindow(k) + 1) * 0.5;
      }
    }
  }
};

}  // namespace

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
  const double hiD = frequencyToBandIndex(std::min(8000.0, upperHz) / scale);
  const double hiClamped = hiD < 999 ? hiD : 999.0;
  const int lo = static_cast<int>(loClamped);
  const int hi = static_cast<int>(hiClamped);
  if (lo >= 1000 || hi < 0 || hi < lo) return;

  // JS 数组自动扩容语义：写入前补零到 1000（Float64Array=fixedLength
  // 时越界写丢弃、不扩容）
  if (!fixedLength && weights.size() < 1000) {
    weights.resize(1000, 0.0);
  }
  const int limit = static_cast<int>(std::min<size_t>(weights.size(), 1000));
  auto mark = [&](int first, int last) {
    if (touched_lo != nullptr && first < *touched_lo) *touched_lo = first;
    if (touched_hi != nullptr && last > *touched_hi) *touched_hi = last;
  };
  const int last = std::min(hi, limit - 1);
  if (lo <= last) {
    mark(lo, last);
    for (int j = lo; j <= last; ++j) weights[static_cast<size_t>(j)] += amp;
  }

  static const EdgeWindows windows;
  auto add_edge = [&](int first, int end, double width, bool left) {
    end = std::min(end, limit);
    if (first >= end) return;
    mark(first, end - 1);
    if (width >= 1 && width <= kCachedWidth) {
      const int n = static_cast<int>(width);
      // Clipping at zero removes the beginning of the left edge.
      const double* factors =
          left ? windows.left[n] + (first - lo + n) : windows.right[n];
      for (int j = first; j < end; ++j) {
        weights[static_cast<size_t>(j)] += amp * factors[j - first];
      }
    } else {
      for (int j = first; j < end; ++j) {
        const double k = left ? mapInteger(49999, 0, lo - width - 1, lo, j)
                              : mapInteger(0, 49999, hi, hi + width + 1, j);
        weights[static_cast<size_t>(j)] +=
            amp * ((edgeWindow(static_cast<int>(k)) + 1) * 0.5);
      }
    }
  };
  const double ew = edgeWidthHz(formantWidth);
  const double leftHz = scale * frequencyGridHz(lo) - ew;
  const double idx4 = frequencyToBandIndex(leftHz / scale);
  const int idx5 = idx4 > 0 ? static_cast<int>(idx4) : 0;
  add_edge(idx5, lo, lo - idx4, true);
  const double rightHz = scale * frequencyGridHz(hi) + ew;
  const double idx7 = frequencyToBandIndex(rightHz / scale);
  const double idx8Raw =
      rightHz <= 8000 ? idx7 : frequencyToBandIndex(8000 / scale);
  const int idx8 = idx8Raw < 999 ? static_cast<int>(idx8Raw) : 999;
  add_edge(hi + 1, idx8 + 1, idx7 - hi, false);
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
