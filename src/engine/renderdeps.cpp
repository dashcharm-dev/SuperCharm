// engine/renderdeps.cpp —— ④b 第 6a 批：render 直接依赖（逐行对齐）
#include "supercharm/engine/renderdeps.h"

#include <cmath>
#include <limits>

#include "supercharm/engine/primitives.h"
#include "supercharm/engine/raster.h"  // localSampleIndex

namespace supercharm::engine {
namespace {

const double NAN_D = std::numeric_limits<double>::quiet_NaN();

// JS clamp(x,0,1) 的手写形态（NaN 传播）
double jsClamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

}  // namespace

double originalSpectralTransitionFraction(const MorphCtl& stage,
                                          double sample,
                                          double stageStart,
                                          double stageEnd) {
  if (stage.isSelfLoop) return 0;
  if (stageEnd - stageStart <= 1) return 0;
  const double t =
      jsClamp01((sample - stageStart) / (stageEnd - stageStart - 1));
  // clamp(undefined, 0, 1) = NaN（缺字段传染）；clamp(1+undefined) 同
  const double sct =
      stage.startControlTime.has_value() ? *stage.startControlTime : NAN_D;
  const double ect =
      stage.endControlTime.has_value() ? *stage.endControlTime : NAN_D;
  const double scf = stage.startControlFrequency.has_value()
                         ? *stage.startControlFrequency
                         : NAN_D;
  const double ecf = stage.endControlFrequency.has_value()
                         ? *stage.endControlFrequency
                         : NAN_D;
  const double c1 = jsClamp01(sct);
  const double c2 = jsClamp01(1 + ect);
  const double f1 = scf;  // f1/f2 无 clamp（JS 原样）
  const double f2 = 1 + ecf;
  double lo = 0, hi = 1;
  for (int k = 0; k < 24; k++) {
    const double mid = (lo + hi) * 0.5;
    if (cubicUnit(c1, c2, mid) < t)
      lo = mid;
    else
      hi = mid;
  }
  return jsClamp01(cubicUnit(f1, f2, (lo + hi) * 0.5));
}

void fillOwner(std::vector<double>& owners,
               const OwnerStage& stage,
               double timelineStartSample) {
  // 兼容两种形状：voicedSamples（Span）优先，否则 voicedLane [first, endEx)
  bool hasSpan = false;
  double spanFirst = 0, spanEndEx = 0;
  if (stage.hasVoicedSamples) {
    hasSpan = true;
    spanFirst = stage.voicedSamples.first;
    spanEndEx = stage.voicedSamples.endEx;
  } else if (stage.hasVoicedLane) {
    hasSpan = true;
    spanFirst = stage.laneFirst;
    spanEndEx = stage.laneEndEx;
  }
  if (!hasSpan) return;
  const double n = static_cast<double>(owners.size());
  const double start = localSampleIndex(spanFirst, timelineStartSample, n);
  // localSampleIndex(endEx != null ? endEx : last + 1, ...)；endEx
  // 域内恒有限（0 也是值）
  const double end = localSampleIndex(spanEndEx, timelineStartSample, n);
  const double idx = stage.hasSrcPhonemeIndex
                         ? stage.srcPhonemeIndex
                         : (stage.hasSidx ? stage.sidx : stage.i);
  for (double i = start; i < end; i++)
    if (i >= 0 && i < n)
      owners[static_cast<size_t>(i)] = idx;  // JS Int32Array 越界写静默丢弃
}

std::vector<double> buildVoicedOwners(const std::vector<OwnerStage>& plans,
                                      double sampleCount,
                                      double timelineStartSample) {
  // Int32Array(sampleCount)：ToIndex（NaN→0、负小数→0、负整数/超界 throw →
  // 调用方保证域）
  size_t n = 0;
  if (!std::isnan(sampleCount) && sampleCount > 0 &&
      sampleCount <= 9007199254740991.0)
    n = static_cast<size_t>(std::trunc(sampleCount));
  std::vector<double> owners(n, -1.0);
  for (const auto& st : plans)
    fillOwner(owners, st, timelineStartSample == 0 ? 0 : timelineStartSample);
  return owners;
}

std::optional<double> advanceVocalCachePhase(
    const std::vector<double>& fundamentalHertz,
    const std::vector<double>& voicedOwners,
    double sampleRate,
    double initialPhase,
    std::vector<double>* output) {
  if (!std::isfinite(initialPhase))
    return std::nullopt;  // throw 'initialPhase must be finite.'
  if (output && output->size() != voicedOwners.size())
    return std::nullopt;  // throw 'align.'
  double phase = initialPhase;
  for (size_t i = 0; i < voicedOwners.size(); i++) {
    if (output) (*output)[i] = phase;
    if (voicedOwners[i] >= 0) {
      const double inc =
          (TWO_PI * fundamentalHertz[i]) / sampleRate;  // phaseIncrement 默认
      phase += inc;                                     // acc='' 普通累加
      if (std::fabs(phase) > 6283185.307179586)
        phase = std::fmod(phase, TWO_PI);
    }
  }
  return phase;
}

std::optional<std::vector<double>> buildVocalCachePhaseTable(
    const std::vector<double>& fundamentalHertz,
    const std::vector<double>& voicedOwners,
    double sampleRate,
    double initialPhase) {
  if (fundamentalHertz.size() != voicedOwners.size())
    return std::nullopt;  // throw 'align.'
  std::vector<double> out(voicedOwners.size(), 0.0);
  // JS initialPhase || 0：0/-0/NaN → 0（falsy 折叠）
  const double ip =
      (std::isnan(initialPhase) || initialPhase == 0) ? 0.0 : initialPhase;
  auto r = advanceVocalCachePhase(
      fundamentalHertz, voicedOwners, sampleRate, ip, &out);
  if (!r.has_value()) return std::nullopt;
  return out;
}

}  // namespace supercharm::engine
