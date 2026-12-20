// engine/lanes.h —— ④b 第 4b 批·前半：source lane 装配与包络规则（§1.4b/§1.4c）
//
// 来源：offline-engine.js
// 968-992（sourceLanes）、1026-1101（resolveOriginalEnvelopeRule）、
//       1105-1150（applyOriginalEnvelopePlans）。
// 默认路径固化：CF_ANCHOR_END=关（借位平移不移植）、CODA_SILENT=关、DROP_CVP=关、
//   PLO_BURST2 默认 frac=0 ⇒ bl=0 恒 no-op（不移植）。
// scaleExtent 的 throw（anchor.geo<=0）在 JS 穿出 applyOriginalEnvelopePlans ——
// C++ 返回 nullopt。
#pragma once
#include <optional>
#include <string>
#include <vector>

#include "supercharm/engine/planning.h"
#include "supercharm/engine/stage_type.h"

namespace supercharm::engine {

// ---------- sourceLanes 的 stage 输入 ----------
struct LaneStage {
  StageType stageType = StageType::Unknown;
  double geo = 0;
  bool hasCfGeo = false;
  double cfGeo = 0;
  bool hasPreVoicedGeo = false;
  double preVoicedGeo = 0;
  bool isClearLane = false;
  bool usesResolvedClearExtent = false;
};

struct LanePair {
  std::optional<Span> voiced;
  std::optional<Span> cf;
};

LanePair sourceLanes(const LaneStage& stage,
                     const Span& samples,
                     bool resolvedClear,
                     const double* noteFirstSample = nullptr);

// ---------- 包络规则 ----------
struct EnvelopeRule {
  int lane = 0;  // 0=None 1=Voiced 2=Clear
  double extentGeometry = 0;
  int anchorOffset = 0;
  int curveOffset = 0;
  std::string curvePortion;  // "Full" / "FirstHalf" / "SecondHalf"
  bool suppressOtherLane = true;
};

constexpr int ENVELOPE_LANE_NONE = 0;
constexpr int ENVELOPE_LANE_VOICED = 1;
constexpr int ENVELOPE_LANE_CLEAR = 2;

struct RulePlanItem {  // resolveOriginalEnvelopeRule 只消费这三个字段
  StageType stageType = StageType::Unknown;
  double geo = 0;
  bool hasCfGeo = false;
  double cfGeo = 0;
};

std::optional<EnvelopeRule> resolveOriginalEnvelopeRule(
    const std::vector<RulePlanItem>& plans, size_t index);

// ---------- applyOriginalEnvelopePlans 的 plan 项 ----------
struct EnvAnchor {  // rasterizeEnvelope 的三次锚点（§1.4d，批4c 消费）
  double X, Y, LeftDx, LeftDy, RightDx, RightDy;
};

struct EnvSpec {
  Span samples;
  std::string curvePortion;
  std::vector<EnvAnchor> anchors;
};

struct StagePlanItem {
  StageType stageType = StageType::Unknown;
  std::string note;
  double geo = 0;
  bool hasCfGeo = false;
  double cfGeo = 0;
  Span samples;  // applyOriginalEnvelopePlans 要求存在
  bool hasSamples = true;
  std::optional<Span> voicedSamples;
  std::optional<Span> cfSamples;
  std::optional<EnvSpec> voicedEnvelope;
  std::optional<EnvSpec> cfEnvelope;
  std::vector<EnvAnchor> volumeEnvelope;  // curve 消费
  // ---- 批4e：buildStageLayout 的直通字段（applyOriginalEnvelopePlans 的
  // copy-on-write 自动保留）----
  double i = 0;
  std::optional<std::string> key;
  std::optional<double> noteEnd;
  std::optional<double> splitCont;
  double unit = 0;
  bool fallback = false;
  bool resolvedClear = false;
};

// applyOriginalEnvelopePlans：返回新数组（JS 语义：不改入参）；scaleExtent
// throw → nullopt
std::optional<std::vector<StagePlanItem>> applyOriginalEnvelopePlans(
    const std::vector<StagePlanItem>& plans);

}  // namespace supercharm::engine
