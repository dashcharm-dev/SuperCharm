// engine/raster.h —— ④b 第 4b 批·后半：包络栅格化与 lane envelope
// 装配（§1.4d/§1.4e）
//
// 来源：offline-engine.js
// 1150-1244（rasterizeEnvelope/rasterizeOriginalEnvelope/buildSourceEnvelopeCurve）、
//       1246-1262（localSampleIndex/fillConstant）、1287-1360（fillOriginalVoicedEdge
//       默认路径）、 1365-1374（fillSourceChainEnvelope）。
// 默认路径固化：fillOriginalVoicedEdge 只移植 shape=null
// 默认链（quad/cosRelease/sinAttack 实验分支默认关）；
//   EDGE_X_* = 'i1n1'（(i+1)/(n+1)）默认。
// throw（anchors<2、last<first、锚点非有限、count 超界、协调器端点 NaN）→
// std::nullopt。
#pragma once
#include <optional>
#include <vector>

#include "supercharm/engine/lanes.h"     // EnvAnchor
#include "supercharm/engine/planning.h"  // Span

namespace supercharm::engine {

// LegacyStageEnvelope.Rasterize（closed [first,last]）
std::optional<std::vector<double>> rasterizeEnvelope(
    const std::vector<EnvAnchor>& anchors,
    double firstSample,
    double lastSample);

// RasterizeOriginalEnvelope：FirstHalf/SecondHalf 取相邻两锚 + X 归 0/1 +
// Dx×2；Full → rasterizeEnvelope
std::optional<std::vector<double>> rasterizeOriginalEnvelope(
    const std::vector<EnvAnchor>& anchors,
    const std::string& curvePortion,
    const Span& span);

// BuildSourceLaneEnvelope 的包络部分：anchors<2 → 全 1.0；否则
// RasterizeOriginal
std::optional<std::vector<double>> buildSourceEnvelopeCurve(
    const Span& span,
    const std::vector<EnvAnchor>& anchors,
    const std::string& curvePortion);

// LocalSampleIndex / FillConstant（Math.Max 只抬不降）
double localSampleIndex(double globalSample,
                        double timelineStartSample,
                        double length);
void fillConstant(std::vector<double>& output,
                  const Span& span,
                  double timelineStartSample,
                  double value);

// FillOriginalVoicedEdge（默认 shape：0→1 淡入 / 1→0 淡出，Clamp 覆盖写）
// 批4d 扩展：R4103/4104/4113/4141
// 的曲线分支（quadAttack/quadRelease/cosRelease/sinAttack/attackPow）
//   ——真实调用方 offline-ui.js:1138 传 {sinAttack:true,
//   cosRelease:true}，非默认 anchors 分支。 EDGE_X_* 固定
//   'i1n1'=(i+1)/(n+1)；ALLSING_RELEASE_XPOW 固定 1；ALLSING_ATTACK_POW 固定
//   1（默认）。
struct QuadCurve {
  double a = 0, b = 0, c = 0;
};
struct EdgeShape {
  double dx0 = 0.2, dy0 = 0.2, dx1 = -0.2, releaseDx0 = 0.2, releaseDy0 = 0;
  bool hasQuadAttack = false;
  QuadCurve quadAttack;
  bool hasQuadRelease = false;
  QuadCurve quadRelease;
  bool cosRelease = false;
  bool sinAttack = false;
  bool hasAttackPow = false;
  double attackPow = 1;
};
std::optional<std::vector<double>> fillOriginalVoicedEdge(
    std::vector<double>& output,
    const Span& span,
    double timelineStartSample,
    bool attack,
    const EdgeShape* shape);

// FillSourceChainEnvelope：三角窗（rampIn=(count+1)/2 上限 sr·0.006；rampOut
// 上限 sr·0.012）
void fillSourceChainEnvelope(std::vector<double>& output,
                             double globalFirst,
                             double globalEndExclusive,
                             double timelineStartSample,
                             double sampleRate);

// ---------- §1.4e fallback 链（批4c）----------
// FillFallbackSpanChains：按 First/Last 排序后把「First ≤ last+1」的 span
// 合链，逐链填三角窗
struct FallbackSpan {
  double first = 0, last = 0;
};
void fillFallbackSpanChains(std::vector<double>& output,
                            std::vector<FallbackSpan> spans,
                            double timelineStartSample,
                            double sampleRate);

// FillFallbackSourceLaneEnvelopes：OriginalStage !== false 的 plan 冲刷链；===
// false 的取 voiced/cf lane 入链
struct FallbackPlan {
  bool hasOriginalStage =
      true;  // JS: st.originalStage !== false ⇒ 冲刷（false 才入 fallback）
  std::optional<Span> voicedSamples;
  std::optional<Span> cfSamples;
};
void fillFallbackSourceLaneEnvelopes(std::vector<double>& output,
                                     const std::vector<FallbackPlan>& plans,
                                     double timelineStartSample,
                                     double sampleRate,
                                     bool voiced);

// ChainEdgeWindow：continuous →
// 离散（first=Round(contFirst)、last=Round(contEndEx)−1）
Span chainEdgeWindow(double continuousFirstSample,
                     double continuousEndExclusiveSample);

// FillOriginalClearEnvelope（默认路径：PLO_BURST2/CF_TAIL_FLAT/CF_SUSTAIN
// 全关）：
//   anchors<2 → FillConstant(1.0)；否则 out[g]=Math.Max(out[g], Math.Max(0,
//   raster[i])) rasterizeOriginalEnvelope throw → std::nullopt
struct ClearEnvStage {
  std::optional<EnvSpec> cfEnvelope;
  std::vector<EnvAnchor> volumeEnvelope;
  std::optional<Span> cfSamples;
};
std::optional<std::vector<double>> fillOriginalClearEnvelope(
    std::vector<double>& output,
    const ClearEnvStage& stage,
    double timelineStartSample);

}  // namespace supercharm::engine
