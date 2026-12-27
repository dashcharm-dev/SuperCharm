// engine/envelope.cpp —— 第 2 批包络/归一化族（逐行对齐 offline-engine.js
// 575-837，默认路径）
#include "supercharm/engine/envelope.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

#include "supercharm/engine/primitives.h"

namespace supercharm::engine {

std::vector<Extremum> findExtrema(const double* source,
                                  size_t len,
                                  const double* f0,
                                  bool findMaximum) {
  std::vector<Extremum> out;
  size_t j = 0;
  while (j < len) {
    const double win = roundedPeriod(f0[j], 1.2);
    if (!(win > 0) || win > static_cast<double>(len - j)) break;
    double best = findMaximum ? -1e100 : 1e100;
    double bestIdx = static_cast<double>(j);
    const size_t end = j + static_cast<size_t>(win);
    for (size_t ki = j; ki < end; ++ki) {
      const double v = source[ki];
      if (findMaximum ? v > best : v < best) {
        best = v;
        bestIdx = static_cast<double>(ki);
      }
    }
    if (std::isfinite(best) && (out.empty() || out.back().sample != bestIdx)) {
      out.push_back(Extremum{bestIdx, best});
    }
    const double step = roundedPeriod(f0[j], 1.0);
    if (!(step > 0) || step > 2147483647.0 - static_cast<double>(j)) break;
    j = static_cast<size_t>(j + step);
  }
  return out;
}

void smoothExtrema(std::vector<Extremum>& extrema, int radius) {
  std::vector<double> vals(extrema.size());
  for (size_t i = 0; i < extrema.size(); i++) vals[i] = extrema[i].value;
  for (size_t i = 0; i < extrema.size(); i++) {
    // JS: r = Math.min(2, i, len-1-i)；i 为 number，三个都是整数
    const int64_t r =
        std::min<int64_t>({radius,
                           static_cast<int64_t>(i),
                           static_cast<int64_t>(extrema.size() - 1 - i)});
    double s = 0;
    for (int64_t k = i - r; k <= static_cast<int64_t>(i) + r; k++)
      s += vals[static_cast<size_t>(k)];
    extrema[i].value = s / (2.0 * r + 1.0);
  }
}

// Use independent accumulators for neighboring outputs. A rolling sum
// would change rounding and propagate nonfinite values outside their window.
static void smoothSamples(const double* input,
                          double* output,
                          size_t len,
                          int maxRadius) {
  size_t i = 0;
  while (i < len) {
    if (maxRadius == 7 && i >= 7 && len - i >= 11) {
      double sums[4] = {};
      for (size_t k = i - 7; k <= i + 7; ++k) {
        for (size_t lane = 0; lane < 4; ++lane) sums[lane] += input[k + lane];
      }
      for (size_t lane = 0; lane < 4; ++lane)
        output[i + lane] = sums[lane] / 15.0;
      i += 4;
      continue;
    }
    const int64_t r = std::min<int64_t>({maxRadius,
                                         static_cast<int64_t>(i),
                                         static_cast<int64_t>(len - 1 - i)});
    double s = 0;
    for (int64_t k = static_cast<int64_t>(i) - r;
         k <= static_cast<int64_t>(i) + r;
         ++k)
      s += input[static_cast<size_t>(k)];
    output[i++] = s / (2.0 * r + 1.0);
  }
}

void smoothInPlace(double* values, size_t len, int maxRadius) {
  std::vector<double> snap(values, values + len);
  smoothSamples(snap.data(), values, len, maxRadius);
}

static double lerpSamples(double a, double b, double sa, double sb, double s) {
  return sa == sb ? (a + b) * 0.5 : a + ((b - a) * (s - sa)) / (sb - sa);
}

std::optional<std::vector<double>> buildEnvelope(const double* source,
                                                 size_t len,
                                                 const double* f0,
                                                 bool findMaximum) {
  std::vector<Extremum> ext = findExtrema(source, len, f0, findMaximum);
  if (ext.size() < 3) return std::nullopt;
  smoothExtrema(ext);
  smoothExtrema(ext);
  std::vector<double> values(len);
  const Extremum& e0 = ext.front();
  for (double i = 0; i < e0.sample; i++)
    values[static_cast<size_t>(i)] = e0.value;
  for (size_t k = 0; k + 1 < ext.size(); k++) {
    const Extremum& a = ext[k];
    const Extremum& b = ext[k + 1];
    for (double j = a.sample; j < b.sample; j++) {
      values[static_cast<size_t>(j)] =
          lerpSamples(a.value, b.value, a.sample, b.sample, j);
    }
  }
  const Extremum& last = ext.back();
  for (double i = last.sample; i < static_cast<double>(len); i++)
    values[static_cast<size_t>(i)] = last.value;
  std::vector<double> result(len);
  smoothSamples(values.data(), result.data(), len, 7);
  return result;
}

double mapSample(double s, double lower, double upper) {
  return lower == upper
             ? 0
             : -2.0 / 3.0 + ((4.0 / 3.0) * (s - lower)) / (upper - lower);
}

void holdPeriodEnergy(double* source,
                      size_t len,
                      const double* f0,
                      bool oneSided) {
  std::vector<Extremum> ext = findExtrema(source, len, f0, true);
  if (ext.size() < 3) return;
  std::vector<double> segs{0};
  for (size_t k = 1; k < ext.size(); k++)
    segs.push_back(std::round((ext[k - 1].sample + ext[k].sample) / 2));
  segs.push_back(static_cast<double>(len));
  struct SegInfo {
    double a, b, r, cf;
  };
  std::vector<SegInfo> segsInfo;
  for (size_t k = 0; k + 1 < segs.size(); k++) {
    const double a = segs[k], b = segs[k + 1];
    if (b - a < 2) continue;
    double s = 0;
    for (double i = a; i < b; i++)
      s += source[static_cast<size_t>(i)] * source[static_cast<size_t>(i)];
    segsInfo.push_back(SegInfo{a, b, std::sqrt(s / (b - a)), 0});
  }
  if (segsInfo.empty()) return;
  for (auto& seg : segsInfo) {
    if (seg.b - seg.a < 2) continue;
    double s = 0, p = 0;
    for (double i = seg.a; i < seg.b; i++) {
      const double v = source[static_cast<size_t>(i)];
      s += v * v;
      const double a = std::fabs(v);
      if (a > p) p = a;
    }
    seg.cf = std::sqrt(s / (seg.b - seg.a)) / (p > 0 ? p : 1e-12);
  }
  std::vector<double> refCfCand;
  for (size_t k = 0; k < std::min<size_t>(3, segsInfo.size()); k++)
    refCfCand.push_back(segsInfo[k].cf);
  std::sort(refCfCand.begin(), refCfCand.end());
  const double refCf = refCfCand[refCfCand.size() / 2];
  std::vector<double> refRmsCand;
  for (size_t k = 0; k < std::min<size_t>(3, segsInfo.size()); k++)
    refRmsCand.push_back(segsInfo[k].r);
  std::sort(refRmsCand.begin(), refRmsCand.end());
  const double refRms = refRmsCand[refRmsCand.size() / 2];
  if (!(refCf > 0) || !(refRms > 0)) return;
  const double CRISE = 1.10;
  for (const auto& seg : segsInfo) {
    if (!(seg.cf > refCf * CRISE)) continue;
    const double g = oneSided ? std::min(1.0, refRms / seg.r) : refRms / seg.r;
    if (!(g < 1)) continue;
    for (double i = seg.a; i < seg.b; i++) source[static_cast<size_t>(i)] *= g;
  }
}

void voicedNormalizeRun(double* source,
                        size_t len,
                        const double* f0,
                        bool energyHold,
                        bool oneSided) {
  auto upper = buildEnvelope(source, len, f0, true);
  auto lower = buildEnvelope(source, len, f0, false);
  if (!upper.has_value() || !lower.has_value()) return;
  for (size_t i = 0; i < len; i++)
    source[i] = mapSample(source[i], (*lower)[i], (*upper)[i]);
  if (energyHold) holdPeriodEnergy(source, len, f0, oneSided);
}

void voicedNormalizeActiveRuns(std::vector<double>& source,
                               std::vector<double>& f0,
                               const std::vector<double>& control,
                               const std::vector<int64_t>* breaks) {
  const size_t len = source.size();
  std::unordered_set<int64_t> brk;
  if (breaks)
    for (int64_t b : *breaks) brk.insert(b);
  size_t i = 0;
  while (i < len) {
    while (i < len && control[i] == 0) i++;
    if (i == len) return;
    size_t start = i;
    while (i < len && control[i] != 0) {
      if (breaks && brk.count(static_cast<int64_t>(i)) && i > start) {
        const size_t n = i - start;
        voicedNormalizeRun(
            source.data() + start, n, f0.data() + start, false, false);
        start = i;
      }
      i++;
    }
    const size_t n = i - start;
    if (n > 0)
      voicedNormalizeRun(
          source.data() + start, n, f0.data() + start, false, false);
  }
}

static double cfLerp(double a, double b, double f) { return a + (b - a) * f; }

void clearFricativeNormalizeRun(double* source,
                                size_t len,
                                size_t firstSample,
                                size_t sampleCount) {
  const size_t blocks = sampleCount / 20;
  if (blocks == 0) return;
  std::vector<double> peaks(blocks);
  for (size_t b = 0; b < blocks; b++) {
    const size_t base = firstSample + b * 20;
    double p = 0;
    for (size_t k = 0; k < 20; k++) {
      const size_t idx = base + k;
      if (idx >= len)
        continue;  // JS 越界读 undefined→NaN 不参与 max（真实链路不触发）
      const double a = std::fabs(source[idx]);
      if (a > p) p = a;
    }
    peaks[b] = p;
  }
  std::vector<double> tmp(blocks);
  for (int pass = 0; pass < 4; pass++) {
    tmp.swap(peaks);
    for (size_t i = 0; i < blocks; i++) {
      const int64_t r = std::min<int64_t>(
          {12, static_cast<int64_t>(i), static_cast<int64_t>(blocks - 1 - i)});
      double s = 0;
      for (int64_t k = i - r; k <= static_cast<int64_t>(i) + r; k++)
        s += tmp[static_cast<size_t>(k)];
      peaks[i] = s / (2.0 * r + 1.0);
    }
  }
  for (size_t i = 0; i < blocks; i++) {
    const double cur = peaks[i];
    const double prev = i > 0 ? peaks[i - 1] : cur;
    const double next = i + 1 < blocks ? peaks[i + 1] : cur;
    if (std::fabs(prev) < 1e-9 || std::fabs(cur) < 1e-9 ||
        std::fabs(next) < 1e-9)
      continue;
    const double a = 1.0 / prev;
    const double b2 = 1.0 / cur;
    const double c = 1.0 / next;
    const size_t base = firstSample + i * 20;
    for (size_t k = 0; k < 10; k++) {
      const size_t idx = base + k;
      if (idx >= len) continue;  // 同上：真实链路不触发，防御 fuzz 域
      source[idx] *= cfLerp(a, b2, static_cast<double>(k) / 9.0);
    }
    for (size_t k = 10; k < 20; k++) {
      const size_t idx = base + k;
      if (idx >= len) continue;
      source[idx] *= cfLerp(b2, c, static_cast<double>(k - 10) / 9.0);
    }
  }
}

void clearFricativeNormalizeActiveRuns(std::vector<double>& source,
                                       const std::vector<double>& control) {
  size_t i = 0;
  const size_t len = source.size();
  while (i < len) {
    while (i < len && control[i] == 0) i++;
    if (i == len) return;
    const size_t start = i;
    while (i < len && control[i] != 0) i++;
    clearFricativeNormalizeRun(source.data(), source.size(), start, i - start);
  }
}

}  // namespace supercharm::engine
