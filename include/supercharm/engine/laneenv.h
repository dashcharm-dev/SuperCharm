// engine/laneenv.h —— ④b 第 4d 批：buildSourceLaneEnvelope
// 本体（offline-engine.js 1421-1870）
//
// 默认路径固化（env 实验开关全部取默认值）：
//   REL_INTO_REST=关、BURST_REL_ZERO=关、FT_LEFT_RELEASE=开（FT_OFF=16）、KIND6_FILL=开、
//   CF_TAIL_CUT=开（FADE=448，CF_TAIL_SHAPE=null）、SEG_CTL_GAIN
//   默认表（浊辅音:ռ=0.7;浊辅音:麼=1.03）、
//   A2N_CTL=0.71（P0=0.30/P1=0.75）、NEND_CTL=0.71（NP0=0/NP1=1，★代码默认即
//   0.71 开）、
//   ONSET_COND=开（PLOS=0.62/FRIC=0.81/MAXLEN=1500/PREVNUC_MAX=4000/KEYS=詸,遤）、CF_ATK=关。
// throw 语义：JS 抛 RangeError/TypeError（roundOriginal 非有限、Float64Array
// 非整数长度、
//   st.samples 缺失、rasterize throw）→ C++ std::nullopt（harness 归一化为
//   __err）。
// ★JS 数组语义：CF_TAIL_CUT 直接写 output[t]（全局样本号）——越界/非整数索引写是
// no-op，保真守卫。
#pragma once
#include <optional>
#include <string>
#include <vector>

#include "supercharm/engine/lanes.h"     // EnvSpec / EnvAnchor
#include "supercharm/engine/planning.h"  // Span
#include "supercharm/engine/raster.h"  // EdgeShape / FillFallbackSourceLaneEnvelopes

namespace supercharm::engine {

// JS span 形状 {first,last,endEx?}（A2N 等用 endEx）与
// {...,endExclusive?}（CF_TAIL_CUT 的 samplesEndExclusive）
struct LaneSpan {
  double first = 0, last = 0;
  bool hasEndEx = false;
  double endEx = 0;
  bool hasEndExclusive = false;
  double endExclusive = 0;
  double voiceEnd() const {
    return hasEndEx ? endEx : last + 1;
  }  // endEx != null ? endEx : last+1
  double sampleEnd() const { return hasEndExclusive ? endExclusive : last + 1; }
};

struct SourcePlanStage {
  bool hasOriginalStage = true;           // JS: st.originalStage !== false
  std::optional<LaneSpan> voicedSamples;  // null/undefined → nullopt
  std::optional<LaneSpan> cfSamples;
  std::optional<LaneSpan>
      samples;  // st.samples（ONSET byNote / 第二遍比较；缺失时按 JS 语义抛）
  std::optional<std::string> symbol;  // null/undefined → nullopt
  std::optional<std::string> stageType;
  std::optional<std::string> key;
  std::optional<std::string> endKey;
  std::optional<std::string> note;
  std::optional<double> cfGeo;
  std::optional<double> splitSample;
  bool ftFromSegment = false;  // === true
  bool afterPlatform = false;  // === true
  std::optional<double> ftLeftReleaseSamples;
  // voiced=false 分支（fillOriginalClearEnvelope）用
  std::optional<EnvSpec> cfEnvelope;
  std::vector<EnvAnchor> volumeEnvelope;
};

struct ChainEdge {
  double continuousFirstSample = 0, continuousEndExclusiveSample = 0;
  bool cross = false;  // === true
  std::optional<double> attackPow;
};

struct ChainInput {
  std::optional<ChainEdge> attack;
  std::optional<ChainEdge> release;
};

// JS throw → std::nullopt
std::optional<std::vector<double>> buildSourceLaneEnvelope(
    const std::vector<SourcePlanStage>& plans,
    const std::vector<ChainInput>& chains,
    double sampleCount,
    double timelineStartSample,
    double sampleRate,
    bool voiced,
    const EdgeShape* edgeShape);

}  // namespace supercharm::engine
