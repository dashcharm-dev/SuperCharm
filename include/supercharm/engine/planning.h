// engine/planning.h —— ④b 第 4a 批：规划原语（§1.3–§1.6b）
//
// 来源：offline-engine.js
// 837-968（allocateDurations/transitionShare/roundOriginal/
//       mapAbsoluteSeconds/resolveBoundary/pinnedAutonomousNoteIds/scaleExtent）、
//       2393-2425（attackFraction/releaseFraction）、2426-2444（mapHeightToFrequency/
//       calculateVocalTractScale，IL 直读常量）+ makeSilentVocalMatrix（批3
//       补漏）。
// ★throw 语义：JS 版抛 RangeError（非有限/越
// Int64/end<=start/anchorGeometry<=0）。
//   C++ 发行形态走错误码（std::optional）——harness 把 nullopt 与 JS throw
//   归一化为 __err 比对。
#pragma once
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace supercharm::engine {

// ---------- §1.5 DurationAllocator.Allocate ----------
// stretchWeights 比 durations 短时（JS undefined 参与求和 → sum=NaN →
// !(NaN>0)）返回全 0。
std::vector<double> allocateDurations(const std::vector<double>& durations,
                                      const std::vector<double>& stretchWeights,
                                      double space);

// ---------- §1.5 TransitionShare ----------
double transitionShare(double noteDuration,
                       double coreGeometry,
                       double transitionGeometry,
                       double limitSeconds);

// ---------- §1.4 RoundOriginal ----------
// JS throw（非有限 / 超 Int64）→ nullopt。
std::optional<double> roundOriginal(double value);

struct Span {
  double first, last, contFirst, contEnd, endEx, count;
};

// ---------- §1.4 MapAbsoluteSeconds ----------
// JS throw（start 非有限 / end 非有限或 <=start）→ nullopt。sampleRate<=0 或
// NaN → 16000（JS || 语义）。
std::optional<Span> mapAbsoluteSeconds(double startSeconds,
                                       double endSeconds,
                                       double sampleRate);

// ---------- §1.4 ResolvedBoundary ----------
struct StageTiming {
  double startS, endS;
};
// 空表 → roundOriginal(fallbackSeconds * SR)（其自身可 nullopt——整体返回
// optional 套 optional 不便， 这里 fallback 非法时返回 nullopt）
std::optional<double> resolveBoundary(const std::vector<StageTiming>& stages,
                                      bool start,
                                      double fallbackSeconds,
                                      double sampleRate);

// ---------- §1.4 PinnedAutonomousNoteIds ----------
struct PinnedNote {
  std::string id;
  bool hasOrigin = false;
  double acousticStageOrigin = 0;
  bool hasStageCount = false;
  double originalAcousticStageCount = 0;
  bool hasStageArray = false;
  size_t originalAcousticStagesLength = 0;
  std::vector<double> phonemeTimingModes;  // JS 还接受字符串 'Pinned'，见
                                           // .cpp（harness 传数字）
};
std::vector<std::string> pinnedAutonomousNoteIds(
    const std::vector<PinnedNote>& notes);

// ---------- §1.4b ScaleExtent ----------
// JS throw（anchorGeometry 非有限/<=0、envelopeGeometry 非有限/<0）→ nullopt
std::optional<Span> scaleExtent(const Span& anchor,
                                double anchorGeometry,
                                double envelopeGeometry);

// ---------- §1.6 起音/收音份额 ----------
double attackFraction(double kind);  // kind∈[1,3]→0.2；[4,5]→0.1；否则 0
double releaseFraction(double kind);  // kind∈[1,4]→0.2；否则 0

// ---------- MapStageKind（C# string-switch 反射表）----------
// 普通声带音=1/浊辅音=2/清辅音后的浊辅音=3/爆破声带音=4/英语bglr爆破音=5/过度声带音=_9547=6/其余=0
int mapStageKind(const std::string& stageType);

// ---------- §1.6b 声道长度缩放 ----------
double mapHeightToFrequency(
    double height);  // 26100.908615 + (4322.363385000001/-61.4)·(h−178)
double calculateVocalTractScale(double referenceHeight, double height);

}  // namespace supercharm::engine
