// engine/renderdeps.h —— ④b 第 6a 批：render 直接依赖（offline-engine.js
// 540-559/5083-5109/5150-5183）
//
// originalSpectralTransitionFraction（morph 值：24 轮二分反解 cubicUnit
// 时间映射）+ fillOwner/buildVoicedOwners（owners 覆盖写，兼容
// voicedSamples/voicedLane 两种形状）+
// advanceVocalCachePhase/buildVocalCachePhaseTable（owner>=0 样本按 f0
// 推进相位；wrap 阈值 |phase| 版）。 ★JS NaN 语义：ctl 缺 control 字段 →
// clamp(undefined)=NaN → morph=NaN（NaN 传染是合法行为，对拍按非有限=null）。
//   buildVocalCachePhaseTable 的 initialPhase||0：0/-0/NaN → 0。
// throw（JS RangeError → nullopt）：advance 的 initialPhase 非有限、output
// 长度≠owners；
//   buildVocalCachePhaseTable 的 f0 长度≠owners 长度。
#pragma once
#include <optional>
#include <vector>

#include "supercharm/engine/planning.h"  // Span

namespace supercharm::engine {

// originalSpectralTransitionFraction 的 stage（morph ctl；render 侧 fallback
// 只带 isSelfLoop）
struct MorphCtl {
  bool isSelfLoop = false;
  std::optional<double> startControlTime,
      endControlTime;  // 缺 → NaN（JS undefined）
  std::optional<double> startControlFrequency, endControlFrequency;  // 缺 → NaN
};

double originalSpectralTransitionFraction(const MorphCtl& stage,
                                          double sample,
                                          double stageStart,
                                          double stageEnd);

// fillOwner/buildVoicedOwners 的 stage 形状（voicedSamples Span 或 voicedLane
// [first,endEx)）
struct OwnerStage {
  bool hasVoicedSamples = false;
  Span voicedSamples;
  bool hasVoicedLane = false;
  double laneFirst = 0, laneEndEx = 0;
  bool hasSrcPhonemeIndex = false;
  double srcPhonemeIndex = 0;
  bool hasSidx = false;
  double sidx = 0;
  double i = 0;
};

void fillOwner(std::vector<double>& owners,
               const OwnerStage& stage,
               double timelineStartSample);
std::vector<double> buildVoicedOwners(const std::vector<OwnerStage>& plans,
                                      double sampleCount,
                                      double timelineStartSample);

// advanceVocalCachePhase：output 可为 null（只返回末相位）；JS throw → nullopt
std::optional<double> advanceVocalCachePhase(
    const std::vector<double>& fundamentalHertz,
    const std::vector<double>& voicedOwners,
    double sampleRate,
    double initialPhase,
    std::vector<double>* output);

// JS throw（f0 长度≠owners 长度）→ nullopt
std::optional<std::vector<double>> buildVocalCachePhaseTable(
    const std::vector<double>& fundamentalHertz,
    const std::vector<double>& voicedOwners,
    double sampleRate,
    double initialPhase);

}  // namespace supercharm::engine
