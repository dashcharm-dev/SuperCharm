// engine/planning.cpp —— 第 4a 批规划原语（逐行对齐 offline-engine.js 837-968 /
// 2393-2444）
#include "supercharm/engine/planning.h"

#include <cmath>
#include <limits>

#include "supercharm/engine/primitives.h"

namespace supercharm::engine {

std::vector<double> allocateDurations(const std::vector<double>& durations,
                                      const std::vector<double>& stretchWeights,
                                      double space) {
  double sum = 0;
  for (size_t i = 0; i < durations.size(); i++) {
    // JS: stretchWeights[i] 越界 = undefined → NaN（污染 sum ⇒ !(sum>0) ⇒ 全
    // 0）
    const double w = i < stretchWeights.size()
                         ? stretchWeights[i]
                         : std::numeric_limits<double>::quiet_NaN();
    sum += w * durations[i];
  }
  std::vector<double> out(durations.size());
  if (!(sum > 0)) return out;  // 全 0（含 NaN sum）
  for (size_t i = 0; i < durations.size(); i++) {
    out[i] = (space * stretchWeights[i] * durations[i]) / sum;
  }
  return out;
}

double transitionShare(double noteDuration,
                       double coreGeometry,
                       double transitionGeometry,
                       double limitSeconds) {
  if (!(noteDuration > 0) || !(coreGeometry > 0) || !(transitionGeometry > 0))
    return 0;
  const double share =
      (noteDuration * transitionGeometry) / (coreGeometry + transitionGeometry);
  // JS: Math.min(Math.max(0, limitSeconds), share) —— 先把下限抬到 0 再与 share
  // 取小（limitSeconds 可为负）
  const double lim = limitSeconds > 0 ? limitSeconds : 0;
  return share < lim ? share : lim;
}

std::optional<double> roundOriginal(double value) {
  if (!std::isfinite(value)) return std::nullopt;
  if (value > 9223372036854775807.0 || value < -9223372036854775808.0)
    return std::nullopt;
  return roundHalfAway(value);
}

std::optional<Span> mapAbsoluteSeconds(double startSeconds,
                                       double endSeconds,
                                       double sampleRate) {
  const double SR = (sampleRate != 0 && !std::isnan(sampleRate))
                        ? sampleRate
                        : 16000.0;  // JS: sampleRate || 16000
  if (!std::isfinite(startSeconds)) return std::nullopt;
  if (!std::isfinite(endSeconds) || !(endSeconds > startSeconds))
    return std::nullopt;
  const double contFirst = startSeconds * SR;
  const double contEnd = endSeconds * SR;
  auto first = roundOriginal(contFirst);
  auto endEx = roundOriginal(contEnd);
  if (!first.has_value() || !endEx.has_value()) return std::nullopt;
  return Span{*first, *endEx - 1, contFirst, contEnd, *endEx, *endEx - *first};
}

std::optional<double> resolveBoundary(const std::vector<StageTiming>& stages,
                                      bool start,
                                      double fallbackSeconds,
                                      double sampleRate) {
  const double SR =
      (sampleRate != 0 && !std::isnan(sampleRate)) ? sampleRate : 16000.0;
  if (stages.empty()) return roundOriginal(fallbackSeconds * SR);
  std::optional<double> best;
  for (const auto& s : stages) {
    auto span = mapAbsoluteSeconds(s.startS, s.endS, SR);
    if (!span.has_value())
      return std::nullopt;  // JS 里 MapAbsoluteSeconds 抛错会穿出
                            // resolveBoundary
    const double v = start ? span->first : span->endEx;
    if (!best.has_value() || (start ? v < *best : v > *best)) best = v;
  }
  return best;
}

std::vector<std::string> pinnedAutonomousNoteIds(
    const std::vector<PinnedNote>& notes) {
  std::vector<std::string> out;
  for (const auto& n : notes) {
    if (!n.hasOrigin || n.acousticStageOrigin != 2) continue;
    const double originals =
        n.hasStageCount
            ? n.originalAcousticStageCount
            : (n.hasStageArray
                   ? static_cast<double>(n.originalAcousticStagesLength)
                   : 0);
    if (originals == 0 || std::isnan(originals))
      continue;  // JS !originals（0 与 NaN 都跳过）
    bool anyPinned = false;
    for (double tm : n.phonemeTimingModes) {
      if (tm == 1) {
        anyPinned = true;
        break;
      }
    }
    if (!anyPinned) continue;
    out.push_back(n.id);
  }
  return out;
}

std::optional<Span> scaleExtent(const Span& anchor,
                                double anchorGeometry,
                                double envelopeGeometry) {
  if (!std::isfinite(anchorGeometry) || !(anchorGeometry > 0))
    return std::nullopt;
  if (!std::isfinite(envelopeGeometry) || envelopeGeometry < 0)
    return std::nullopt;
  auto lenOpt =
      roundOriginal(((anchor.contEnd - anchor.contFirst) * envelopeGeometry) /
                    anchorGeometry);
  if (!lenOpt.has_value()) return std::nullopt;
  const double len = *lenOpt;
  return Span{anchor.first,
              anchor.first + len - 1,
              anchor.contFirst,
              anchor.contFirst + len,
              anchor.first + len,
              len};
}

double attackFraction(double kind) {
  const double d = kind - 1;
  if (d >= 0 && d <= 2) return 0.2;
  const double e = kind - 4;
  if (e >= 0 && e <= 1) return 0.1;
  return 0;
}

double releaseFraction(double kind) {
  const double d = kind - 1;
  return (d >= 0 && d <= 3) ? 0.2 : 0;
}

// IL 直读常量（accelprojz18）：ldc.r8 26100.908615 / 4322.363385000001 / 178 /
// −61.4
static const double MHTF_REF_HEIGHT = 178;
static const double MHTF_F0 = 26100.908615;
static const double MHTF_SLOPE = 4322.363385000001 / -61.4;

double mapHeightToFrequency(double height) {
  return MHTF_F0 + MHTF_SLOPE * (height - MHTF_REF_HEIGHT);
}

double calculateVocalTractScale(double referenceHeight, double height) {
  return (mapHeightToFrequency(height) /
          mapHeightToFrequency(referenceHeight)) *
         (referenceHeight / height);
}

// MapStageKind（STAGE_KIND_BY_TYPE 反射表；查不到 → 0）
int mapStageKind(const std::string& stageType) {
  if (stageType == "普通声带音") return 1;
  if (stageType == "浊辅音") return 2;
  if (stageType == "清辅音后的浊辅音") return 3;
  if (stageType == "爆破声带音") return 4;
  if (stageType == "英语bglr爆破音") return 5;
  if (stageType == "过度声带音") return 6;
  if (stageType == "_9547") return 6;
  return 0;
}

}  // namespace supercharm::engine
