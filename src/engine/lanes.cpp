// engine/lanes.cpp —— 第 4b 批前半：source lane 装配与包络规则（默认路径固化）
#include "supercharm/engine/lanes.h"

#include <cmath>
#include <cstdint>
#include <unordered_set>
#include <utility>

namespace supercharm::engine {

// §1.4b Compile @065A..@075B 的 stage plan lane 装配
LanePair sourceLanes(const LaneStage& stage,
                     const Span& samples,
                     bool resolvedClear,
                     const double* /*noteFirstSample*/) {
  const double anchorGeo = std::trunc(stage.geo);
  const double cfGeo = stage.hasCfGeo ? stage.cfGeo : 0;
  if (stage.isClearLane) {
    const bool usesResolved = resolvedClear || stage.usesResolvedClearExtent;
    std::optional<Span> cf;
    if (usesResolved) {
      cf = samples;
    } else {
      const double ext = std::fmax(anchorGeo, std::trunc(cfGeo));
      cf = scaleExtent(samples, anchorGeo, ext);
      // cf 为 nullopt（anchorGeo<=0 throw）时向上传——JS 里 throw
      // 穿出；这里由调用侧处理。 ★注意：sourceLanes 在 JS 里对 throw
      // 无捕获；C++ 版本在 nullopt 时保持 cf 空。
    }
    return LanePair{std::nullopt, cf};
  }
  const double preVoiced = stage.hasPreVoicedGeo ? stage.preVoicedGeo : 0;
  std::optional<Span> voiced;
  if (stage.stageType == "浊辅音前声带音" && preVoiced > 0) {
    voiced = scaleExtent(samples, anchorGeo, std::trunc(preVoiced));
  } else {
    voiced = samples;
  }
  std::optional<Span> cf;
  if (cfGeo > 0) cf = scaleExtent(samples, anchorGeo, std::trunc(cfGeo));
  return LanePair{voiced, cf};
}

// ---------- §1.4c 规则表（Set 成员判定）----------
static const std::unordered_set<std::string> VOICED_ENVELOPE_GROUP = {
    "普通声带音",
    "过度声带音",
    "浊辅音",
    "清辅音后的浊辅音",
    "爆破声带音",
    "英语bglr爆破音",
    "_9546",
    "浊辅音过度到元音",
    "爆破声带音过度到元音",
    "英语bglr爆破声带音过度到元音",
    "英语bglr过度音",
};
static const std::unordered_set<std::string> GEOMETRY_EXTENDED_TYPES = {
    "_9631", "过度到附属独立浊辅音_然后过度"};
static const std::unordered_set<std::string> GEOMETRY_EXTENDED2_TYPES = {
    "_9633", "过度到附属独立浊辅音_后跟两个浊辅音_然后过度"};
static const std::unordered_set<std::string> CLEAR_ANCHOR_PREV_TYPES = {
    "_9632",
    "_9634",
    "附属独立浊辅音_然后过度",
    "附属独立浊辅音_后跟浊辅音1_然后过度",
};
static const std::unordered_set<std::string> GEOMETRY_ONLY_CLEAR_TYPES = {
    "_9643", "_9644", "_9645"};
static const std::unordered_set<std::string> SUPPRESS_ALL_TYPES = {
    "_9647", "_9649", "_6378"};

std::optional<EnvelopeRule> resolveOriginalEnvelopeRule(
    const std::vector<RulePlanItem>& plans, size_t index) {
  if (index >= plans.size()) return std::nullopt;
  const RulePlanItem& st = plans[index];
  const std::string& t = st.stageType;
  const double geo = st.geo;
  const double cfGeo = st.hasCfGeo ? st.cfGeo : 0;
  auto relGeo = [&](int off) -> std::optional<double> {
    const size_t j = index + static_cast<size_t>(
                                 off);  // JS: index+off 越界 → undefined → null
    if (j >= plans.size()) return std::nullopt;
    return plans[j].geo;
  };
  auto rule = [](int lane,
                 double extentGeometry,
                 int anchorOffset,
                 int curveOffset,
                 const char* curvePortion,
                 bool suppressOtherLane) {
    return EnvelopeRule{lane,
                        extentGeometry,
                        anchorOffset,
                        curveOffset,
                        curvePortion,
                        suppressOtherLane};
  };
  const EnvelopeRule LANE_NONE_RULE =
      rule(ENVELOPE_LANE_NONE, 0, 0, 0, "Full", true);

  if (SUPPRESS_ALL_TYPES.count(t)) return LANE_NONE_RULE;
  if (GEOMETRY_ONLY_CLEAR_TYPES.count(t))
    return rule(ENVELOPE_LANE_CLEAR, geo, 0, 0, "Full", true);
  if (GEOMETRY_EXTENDED_TYPES.count(t)) {
    auto g = relGeo(1);
    if (!g.has_value()) return std::nullopt;
    return rule(ENVELOPE_LANE_VOICED, geo + *g, 0, 0, "Full", true);
  }
  if (GEOMETRY_EXTENDED2_TYPES.count(t)) {
    auto g1 = relGeo(1), g2 = relGeo(2);
    if (!g1.has_value() || !g2.has_value()) return std::nullopt;
    return rule(ENVELOPE_LANE_VOICED, geo + *g1 + *g2, 0, 0, "Full", true);
  }
  if (CLEAR_ANCHOR_PREV_TYPES.count(t))
    return rule(ENVELOPE_LANE_CLEAR, cfGeo, -1, 0, "Full", true);
  if (t == "浊辅音前声带音")
    return rule(ENVELOPE_LANE_VOICED, 0, 0, 0, "Full", false);
  if (t == "_9547")
    return rule(ENVELOPE_LANE_VOICED, geo, 0, 0, "SecondHalf", false);
  if (VOICED_ENVELOPE_GROUP.count(t)) {
    return cfGeo > 0 ? rule(ENVELOPE_LANE_CLEAR, cfGeo, 0, 0, "Full", false)
                     : std::optional<EnvelopeRule>(std::nullopt);
  }
  return cfGeo > 0 ? rule(ENVELOPE_LANE_CLEAR, cfGeo, 0, 0, "Full", true)
                   : LANE_NONE_RULE;
}

std::optional<std::vector<StagePlanItem>> applyOriginalEnvelopePlans(
    const std::vector<StagePlanItem>& plans) {
  std::vector<StagePlanItem> out = plans;
  for (size_t i = 0; i < plans.size(); i++) {
    const StagePlanItem& st = plans[i];
    auto rule = resolveOriginalEnvelopeRule(
        [&] {
          std::vector<RulePlanItem> r;
          r.reserve(plans.size());
          for (const auto& p : plans)
            r.push_back(RulePlanItem{p.stageType, p.geo, p.hasCfGeo, p.cfGeo});
          return r;
        }(),
        i);
    if (!rule.has_value()) continue;
    if (rule->lane == ENVELOPE_LANE_NONE) {
      out[i].voicedSamples = std::nullopt;
      out[i].cfSamples = std::nullopt;
      out[i].voicedEnvelope = std::nullopt;
      out[i].cfEnvelope = std::nullopt;
      continue;
    }
    // JS: plans[i + off] || null（i-1 越界 → undefined → anchor 为 null →
    // continue）
    auto idxAt = [&](int off) -> std::optional<size_t> {
      const int64_t j = static_cast<int64_t>(i) + static_cast<int64_t>(off);
      if (j < 0 || j >= static_cast<int64_t>(plans.size())) return std::nullopt;
      return static_cast<size_t>(j);
    };
    auto anchorIdx = idxAt(rule->anchorOffset);
    auto curveIdx = idxAt(rule->curveOffset);
    if (!anchorIdx.has_value() || !curveIdx.has_value()) continue;
    auto lane =
        scaleExtent(st.samples, plans[*anchorIdx].geo, rule->extentGeometry);
    if (!lane.has_value()) return std::nullopt;  // JS: throw 穿出
    const std::vector<EnvAnchor>& anchors = plans[*curveIdx].volumeEnvelope;
    std::optional<EnvSpec> env;
    if (anchors.size() >= 2) env = EnvSpec{*lane, rule->curvePortion, anchors};

    if (lane->count == 0) {
      if (rule->lane == ENVELOPE_LANE_CLEAR) {
        out[i].voicedSamples =
            rule->suppressOtherLane ? std::nullopt : st.voicedSamples;
        out[i].cfSamples = std::nullopt;
        out[i].voicedEnvelope = st.voicedEnvelope;  // st.voicedEnvelope || null
        out[i].cfEnvelope = std::nullopt;
      } else {
        out[i].voicedSamples = std::nullopt;
        out[i].cfSamples =
            rule->suppressOtherLane ? std::nullopt : st.cfSamples;
        out[i].voicedEnvelope = std::nullopt;
        out[i].cfEnvelope = st.cfEnvelope;
      }
      continue;
    }
    if (rule->lane == ENVELOPE_LANE_CLEAR) {
      out[i].voicedSamples =
          rule->suppressOtherLane ? std::nullopt : st.voicedSamples;
      out[i].cfSamples = lane;
      out[i].cfEnvelope = env;
    } else {
      out[i].voicedSamples = lane;
      out[i].cfSamples = rule->suppressOtherLane ? std::nullopt : st.cfSamples;
      out[i].voicedEnvelope = env;
    }
  }
  return out;
}

}  // namespace supercharm::engine
