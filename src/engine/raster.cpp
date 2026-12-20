// engine/raster.cpp —— 第 4b 批后半（逐行对齐 offline-engine.js
// 1150-1374，默认路径）
#include "supercharm/engine/raster.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "supercharm/engine/primitives.h"

namespace supercharm::engine {

// Math.PI（最近 double；MSVC <cmath> 无 M_PI）
static const double PI_D = 3.141592653589793;

// LegacyStageEnvelope.Interpolate（线性 x→y）
static double interp(
    double lower, double upper, double lowerX, double upperX, double x) {
  return (upperX == lowerX
              ? lower
              : lower + ((upper - lower) * (x - lowerX)) / (upperX - lowerX));
}

// FillMissing：NaN 段线性补；端点缺失 → throw
static bool fillMissingEnvelopeSamples(std::vector<double>& out) {
  for (size_t i = 0; i < out.size(); i++) {
    if (!std::isnan(out[i])) continue;
    int64_t p = static_cast<int64_t>(i) - 1;
    while (p >= 0 && std::isnan(out[static_cast<size_t>(p)])) p--;
    size_t q = i + 1;
    while (q < out.size() && std::isnan(out[q])) q++;
    if (p < 0 || q >= out.size()) return false;  // 端点缺失抛
    out[i] = interp(out[static_cast<size_t>(p)],
                    out[q],
                    static_cast<double>(p),
                    static_cast<double>(q),
                    static_cast<double>(i));
  }
  return true;
}

std::optional<std::vector<double>> rasterizeEnvelope(
    const std::vector<EnvAnchor>& anchors,
    double firstSample,
    double lastSample) {
  if (anchors.size() < 2) return std::nullopt;
  if (lastSample < firstSample) return std::nullopt;
  for (const auto& a : anchors) {
    if (!std::isfinite(a.X) || !std::isfinite(a.Y) ||
        !std::isfinite(a.LeftDx) || !std::isfinite(a.LeftDy) ||
        !std::isfinite(a.RightDx) || !std::isfinite(a.RightDy))
      return std::nullopt;
  }
  const double count = lastSample - firstSample + 1;
  if (count > 2147483647) return std::nullopt;
  const double NaN = std::numeric_limits<double>::quiet_NaN();
  std::vector<double> out(static_cast<size_t>(count), NaN);
  const double span = lastSample - firstSample;
  auto setOut = [&](double idx, double v) {
    if (idx < 0 || idx >= static_cast<double>(out.size())) return;
    out[static_cast<size_t>(idx)] = v;
  };
  for (size_t seg = 1; seg < anchors.size(); seg++) {
    const EnvAnchor& a = anchors[seg - 1];
    const EnvAnchor& b = anchors[seg];
    const double x0 = firstSample + span * a.X;
    const double x1 = firstSample + span * b.X;
    auto sx0o = roundOriginal(x0);
    auto sx1o = roundOriginal(x1);
    if (!sx0o.has_value() || !sx1o.has_value()) return std::nullopt;
    const double sx0 = *sx0o, sx1 = *sx1o;
    setOut(sx0 - firstSample, a.Y);
    double step = 0.5 / ((sx1 - sx0) + 1);
    if (step < 0.0001) step = 0.0001;
    const double c1x = firstSample + span * (a.X + a.RightDx),
                 c1y = a.Y + a.RightDy;
    const double c2x = firstSample + span * (b.X + b.LeftDx),
                 c2y = b.Y + b.LeftDy;
    for (double t = 0; t < 1; t += step) {
      double pt[2];
      cubicCurvePoint(x0, a.Y, c1x, c1y, c2x, c2y, x1, b.Y, t, pt);
      auto xi = roundOriginal(pt[0]);
      if (!xi.has_value()) return std::nullopt;
      if (*xi >= sx0 && *xi < sx1) setOut(*xi - firstSample, pt[1]);
    }
    if (seg == anchors.size() - 1) out[static_cast<size_t>(count) - 1] = b.Y;
  }
  if (!fillMissingEnvelopeSamples(out)) return std::nullopt;
  return out;
}

std::optional<std::vector<double>> rasterizeOriginalEnvelope(
    const std::vector<EnvAnchor>& anchors,
    const std::string& curvePortion,
    const Span& span) {
  // curvePortionValue：数字 0/1/2 或字符串；Full=0 FirstHalf=1 SecondHalf=2
  int p = 0;
  if (curvePortion == "FirstHalf")
    p = 1;
  else if (curvePortion == "SecondHalf")
    p = 2;
  const double first = span.first, last = span.last;
  if (p == 1) {  // FirstHalf
    if (anchors.size() != 3) return std::nullopt;
    const EnvAnchor& a0 = anchors[0];
    const EnvAnchor& a1 = anchors[1];
    return rasterizeEnvelope(
        std::vector<EnvAnchor>{
            EnvAnchor{
                0, a0.Y, a0.LeftDx * 2, a0.LeftDy, a0.RightDx * 2, a0.RightDy},
            EnvAnchor{
                1, a1.Y, a1.LeftDx * 2, a1.LeftDy, a1.RightDx * 2, a1.RightDy},
        },
        first,
        last);
  }
  if (p == 2) {  // SecondHalf
    if (anchors.size() != 3) return std::nullopt;
    const EnvAnchor& a1 = anchors[1];
    const EnvAnchor& a2 = anchors[2];
    return rasterizeEnvelope(
        std::vector<EnvAnchor>{
            EnvAnchor{
                0, a1.Y, a1.LeftDx * 2, a1.LeftDy, a1.RightDx * 2, a1.RightDy},
            EnvAnchor{
                1, a2.Y, a2.LeftDx * 2, a2.LeftDy, a2.RightDx * 2, a2.RightDy},
        },
        first,
        last);
  }
  return rasterizeEnvelope(anchors, first, last);
}

std::optional<std::vector<double>> buildSourceEnvelopeCurve(
    const Span& span,
    const std::vector<EnvAnchor>& anchors,
    const std::string& curvePortion) {
  const double count = span.last - span.first + 1;
  if (count <= 0) return std::vector<double>{};
  if (anchors.size() < 2)
    return std::vector<double>(static_cast<size_t>(count), 1.0);
  return rasterizeOriginalEnvelope(anchors, curvePortion, span);
}

double localSampleIndex(double globalSample,
                        double timelineStartSample,
                        double length) {
  const double v = globalSample - timelineStartSample;
  const double cl = v < 0 ? 0 : v > length ? length : v;
  return cl;
}

void fillConstant(std::vector<double>& output,
                  const Span& span,
                  double timelineStartSample,
                  double value) {
  const double start = localSampleIndex(
      span.first, timelineStartSample, static_cast<double>(output.size()));
  const double end = localSampleIndex(
      span.endEx, timelineStartSample, static_cast<double>(output.size()));
  for (double i = start; i < end; i++) {
    const double cur = output[static_cast<size_t>(i)];
    output[static_cast<size_t>(i)] = cur > value ? cur : value;
  }
}

std::optional<std::vector<double>> fillOriginalVoicedEdge(
    std::vector<double>& output,
    const Span& span,
    double timelineStartSample,
    bool attack,
    const EdgeShape* shape) {
  // JS: const sh = shape || {}; Number.isFinite(sh.X) ? sh.X : default
  const double dx0 = (shape && std::isfinite(shape->dx0)) ? shape->dx0 : 0.2;
  const double dy0 = (shape && std::isfinite(shape->dy0)) ? shape->dy0 : 0.2;
  const double dx1 = (shape && std::isfinite(shape->dx1)) ? shape->dx1 : -0.2;
  const double rdx0 =
      (shape && std::isfinite(shape->releaseDx0)) ? shape->releaseDx0 : 0.2;
  const double rdy0 =
      (shape && std::isfinite(shape->releaseDy0)) ? shape->releaseDy0 : 0;
  std::vector<EnvAnchor> anchors;
  if (attack) {
    anchors = {EnvAnchor{0, 0, 0, 0, dx0, dy0}, EnvAnchor{1, 1, dx1, 0, 0, 0}};
  } else {
    anchors = {EnvAnchor{0, 1, 0, 0, rdx0, rdy0},
               EnvAnchor{1, 0, -0.2, 0, 0, 0}};
  }
  const double n = span.last - span.first + 1;
  auto edgeX = [](double i,
                  double nn) {  // EDGE_X('i1n1')=(i+1)/(n+1)；n<=1 → 1
    return nn <= 1 ? 1.0 : (i + 1.0) / (nn + 1.0);
  };
  std::vector<double> raster;
  const QuadCurve* quad = nullptr;
  if (attack && shape && shape->hasQuadAttack)
    quad = &shape->quadAttack;
  else if (!attack && shape && shape->hasQuadRelease)
    quad = &shape->quadRelease;
  const bool quadUsable = quad && std::isfinite(quad->b);
  const bool cosRel = !attack && shape && shape->cosRelease;
  const bool sinAtk = attack && shape && shape->sinAttack;
  // V8 new Float64Array(n)：截断（NaN/±0→0）；负整数/超 2^53-1 → throw。
  // ★JS 的曲线公式分母用原始 n（含小数），循环条件 i < n，越界写被 typed array
  // 忽略。
  auto lenOk = [](double nn, double& outLen) {
    outLen = std::isnan(nn) ? 0.0 : std::trunc(nn);
    return outLen >= 0 && outLen <= 9007199254740991.0;
  };
  double outLen = 0;
  if (quadUsable) {
    if (!lenOk(n, outLen)) return std::nullopt;
    raster.assign(static_cast<size_t>(outLen), 0.0);
    const double a = std::isfinite(quad->a) ? quad->a : 0;
    const double c = std::isfinite(quad->c) ? quad->c : 0;
    for (double i = 0; i < n; i++) {
      const double x = n <= 1 ? 1.0 : i / (n - 1);
      if (static_cast<size_t>(i) < raster.size())
        raster[static_cast<size_t>(i)] = a + quad->b * x + c * x * x;
    }
  } else if (cosRel) {
    if (!lenOk(n, outLen)) return std::nullopt;
    raster.assign(static_cast<size_t>(outLen), 0.0);
    for (double i = 0; i < n; i++) {
      const double x = edgeX(i, n);
      if (static_cast<size_t>(i) < raster.size())
        raster[static_cast<size_t>(i)] = (1.0 + std::cos(PI_D * x)) / 2.0;
    }
  } else if (sinAtk) {
    if (!lenOk(n, outLen)) return std::nullopt;
    raster.assign(static_cast<size_t>(outLen), 0.0);
    const double APOW =
        (shape && shape->hasAttackPow && std::isfinite(shape->attackPow) &&
         shape->attackPow > 0)
            ? shape->attackPow
            : 1.0;
    for (double i = 0; i < n; i++) {
      const double x = edgeX(i, n);
      if (static_cast<size_t>(i) < raster.size())
        raster[static_cast<size_t>(i)] =
            std::pow(std::sin(PI_D / 2.0 * x), APOW);
    }
  } else {
    auto r = rasterizeEnvelope(anchors, span.first, span.last);
    if (!r.has_value()) return std::nullopt;
    raster = std::move(*r);
  }
  for (size_t i = 0; i < raster.size(); i++) {
    const double g = span.first + static_cast<double>(i) - timelineStartSample;
    if (g >= 0 && g < static_cast<double>(output.size()) &&
        g == std::floor(g)) {
      const double v = raster[i];
      const double cl = v < 0 ? 0 : v > 1 ? 1 : v;
      output[static_cast<size_t>(g)] = cl;
    }
  }
  return output;
}

void fillSourceChainEnvelope(std::vector<double>& output,
                             double globalFirst,
                             double globalEndExclusive,
                             double timelineStartSample,
                             double sampleRate) {
  const double i0 = localSampleIndex(
      globalFirst, timelineStartSample, static_cast<double>(output.size()));
  const double i1 = localSampleIndex(globalEndExclusive,
                                     timelineStartSample,
                                     static_cast<double>(output.size()));
  const double count = i1 - i0;
  if (count <= 0) return;
  const double rampIn =
      std::fmin(std::fmax(1.0, std::trunc((count + 1) / 2)),
                std::fmax(1.0, std::trunc(sampleRate * 0.006)));
  const double rampOut =
      std::fmin(count, std::fmax(1.0, std::trunc(sampleRate * 0.012)));
  for (double i = i0; i < i1; i++) {
    const double a = (i - i0 + 1) / rampIn;
    const double b = (i1 - i) / rampOut;
    output[static_cast<size_t>(i)] = std::fmin(1.0, a) * std::fmin(1.0, b);
  }
}

// ---------- §1.4e fallback 链（批4c）----------
void fillFallbackSpanChains(std::vector<double>& output,
                            std::vector<FallbackSpan> spans,
                            double timelineStartSample,
                            double sampleRate) {
  std::stable_sort(spans.begin(),
                   spans.end(),
                   [](const FallbackSpan& a, const FallbackSpan& b) {
                     if (a.first != b.first) return a.first < b.first;
                     return a.last < b.last;
                   });
  if (spans.empty()) return;
  double first = spans[0].first;
  double last = spans[0].last;
  for (size_t i = 1; i <= spans.size(); i++) {
    if (i < spans.size() && spans[i].first <= last + 1) {
      last = std::fmax(last, spans[i].last);
    } else {
      fillSourceChainEnvelope(
          output, first, last + 1, timelineStartSample, sampleRate);
      if (i >= spans.size()) break;
      first = spans[i].first;
      last = spans[i].last;
    }
  }
}

void fillFallbackSourceLaneEnvelopes(std::vector<double>& output,
                                     const std::vector<FallbackPlan>& plans,
                                     double timelineStartSample,
                                     double sampleRate,
                                     bool voiced) {
  std::vector<FallbackSpan> spans;
  for (const auto& st : plans) {
    if (st.hasOriginalStage) {  // JS: st.originalStage !== false ⇒ 冲刷
      fillFallbackSpanChains(output, spans, timelineStartSample, sampleRate);
      spans.clear();
      continue;
    }
    const std::optional<Span>& lane = voiced ? st.voicedSamples : st.cfSamples;
    if (lane.has_value())
      spans.push_back(FallbackSpan{lane->first, lane->last});
  }
  fillFallbackSpanChains(output, spans, timelineStartSample, sampleRate);
}

Span chainEdgeWindow(double continuousFirstSample,
                     double continuousEndExclusiveSample) {
  auto first = roundOriginal(continuousFirstSample);
  auto endEx = roundOriginal(continuousEndExclusiveSample);
  const double f = first.has_value() ? *first : 0;
  const double e = endEx.has_value() ? *endEx : 0;
  return Span{f, e - 1, 0, 0, e, 0};
}

std::optional<std::vector<double>> fillOriginalClearEnvelope(
    std::vector<double>& output,
    const ClearEnvStage& stage,
    double timelineStartSample) {
  const bool hasPlan = stage.cfEnvelope.has_value();
  const std::vector<EnvAnchor>* anchorsPtr = nullptr;
  if (hasPlan && !stage.cfEnvelope->anchors.empty())
    anchorsPtr = &stage.cfEnvelope->anchors;
  std::optional<Span> span;
  if (hasPlan)
    span = stage.cfEnvelope->samples;
  else if (stage.cfSamples.has_value())
    span = stage.cfSamples;
  if (!span.has_value()) return output;
  const std::vector<EnvAnchor>& anchors =
      anchorsPtr ? *anchorsPtr : stage.volumeEnvelope;
  if (anchors.size() < 2) {
    fillConstant(output, *span, timelineStartSample, 1.0);
    return output;
  }
  const std::string portion = hasPlan ? stage.cfEnvelope->curvePortion : "Full";
  auto raster = rasterizeOriginalEnvelope(anchors, portion, *span);
  if (!raster.has_value()) return std::nullopt;
  for (size_t i = 0; i < raster->size(); i++) {
    const double g = span->first + static_cast<double>(i) - timelineStartSample;
    if (g < 0 || g >= static_cast<double>(output.size())) continue;
    const double v = (*raster)[i];
    const double cl = v > 0 ? v : 0;
    const double cur = output[static_cast<size_t>(g)];
    output[static_cast<size_t>(g)] = cur > cl ? cur : cl;
  }
  return output;
}

}  // namespace supercharm::engine
