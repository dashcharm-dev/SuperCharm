// engine/buildplan.cpp —— ④b 第 4h 批：buildPlan 本体（逐行对齐
// offline-engine.js 2678-3307）
#include "supercharm/engine/buildplan.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <set>

#include "supercharm/engine/planning.h"
#include "supercharm/engine/primitives.h"

namespace supercharm::engine {
namespace {

const double INF_D = std::numeric_limits<double>::infinity();
const double NAN_D = std::numeric_limits<double>::quiet_NaN();

// src.placement === 'FollowingTransition'（字符串型）
bool placementIsFollowingTransition(const LayoutStageInput& s) {
  return s.hasPlacementStr && s.placementStr == "FollowingTransition";
}
bool isFtStage(const LayoutStageInput& s) {
  return (s.hasStageType && s.stageType == StageType::VoicedTransition) ||
         placementIsFollowingTransition(s);
}

// blendSlots（NS_INFLUENCE）：3 元组逐分量 lerp；null 继承
PlanSlots blendSlots(const PlanSlots& a, const PlanSlots& b, double w) {
  if (a.empty() || b.empty() || !(w > 0)) return a;
  const double ww = std::fmin(1.0, w);
  const size_t n = static_cast<size_t>(
      std::fmax(static_cast<double>(a.size()), static_cast<double>(b.size())));
  PlanSlots out(n, std::nullopt);
  for (size_t i = 0; i < n; i++) {
    const FSlot x = (i < a.size()) ? a[i] : FSlot{};
    const FSlot y = (i < b.size()) ? b[i] : FSlot{};
    if (!x.has_value()) {
      out[i] = y;
      continue;
    }
    if (!y.has_value()) {
      out[i] = x;
      continue;
    }
    std::array<double, 6> r{(*x)[0] * (1 - ww) + (*y)[0] * ww,
                            (*x)[1] * (1 - ww) + (*y)[1] * ww,
                            (*x)[2] * (1 - ww) + (*y)[2] * ww,
                            0,
                            0,
                            (*x)[5]};
    out[i] = r;
  }
  return out;
}

}  // namespace

std::optional<BuildPlanResult> buildPlan(const BuildPlanOptions& opts) {
  return buildPlan(opts, opts.foundationPhones, nullptr);
}

std::optional<BuildPlanResult> buildPlan(
    const BuildPlanOptions& opts,
    const std::map<std::string, FoundationProbes>& phones,
    std::string* error) {
  const double SR = opts.sampleRate;
  const double formantWidth = opts.formantWidth;
  const double highFormantShift =
      opts.highFormantShift.has_value() ? *opts.highFormantShift : -0.2;
  const double referenceHeight =
      opts.referenceHeight.has_value() ? *opts.referenceHeight : 178;
  const double height = opts.height.has_value() ? *opts.height : 150;
  const double tractScale = calculateVocalTractScale(referenceHeight, height);

  // layout = buildStageLayout(notes, stages, SR)
  auto layout = buildStageLayout(opts.notes, opts.stages, SR);
  if (!layout) {
    if (error) {
      *error =
          "invalid stage timing or volume envelope; check segment "
          "durations and envelope anchor positions";
    }
    return std::nullopt;
  }

  // Voice controls are constant within a plan. Evaluate each phone only once.
  std::map<std::string, PlanSlots> slots;
  auto slotsFor = [&](const std::string& key,
                      const LayoutStageInput& stage,
                      const char* field) -> const PlanSlots* {
    auto cached = slots.find(key);
    if (cached != slots.end()) return &cached->second;
    auto phone = phones.find(key);
    if (phone != phones.end()) {
      auto value =
          foundationStageSlots(phone->second, formantWidth, highFormantShift);
      if (value) return &slots.emplace(key, std::move(*value)).first->second;
    }
    if (error) {
      *error = "note \"" + stage.note + "\", " +
               stageTypeName(stage.stageType) + " " + field + " \"" + key +
               "\": " +
               (phone == phones.end()
                    ? "phone not found in voicebank; select a supported phoneme"
                    : "invalid voicebank data for this phone; check foundation "
                      "probes");
    }
    return nullptr;
  };

  // 默认：FT_SLOT_AMP/FT_FW/FT_HOF 全 null ⇒ slotsForFt ≡
  // slotsFor；SLOT_OVR/SLOT_IDX_OVR/
  //   SLOT_SYNTH/SLOT_ENDAMP/FT_MORPH_LEFT 全关。
  const bool FT_SPLIT_LEFT = true;
  const bool NS_INFLUENCE = true;

  // noteOrder：stages 顺序首次出现的 note（缺失 note → 空串占位）
  std::vector<std::string> noteOrder;
  std::map<std::string, int64_t> stageOrder;
  for (const auto& s : opts.stages) {
    const std::string note = s.hasNote ? s.note : std::string();
    if (stageOrder.try_emplace(note, static_cast<int64_t>(noteOrder.size()))
            .second)
      noteOrder.push_back(note);
  }
  auto noteOrderIndexOf = [&](const std::string& note) -> int64_t {
    const auto it = stageOrder.find(note);
    return it == stageOrder.end() ? -1 : it->second;
  };
  // platformNotes（R4158 平台接收音符）
  std::set<std::string> platformNotes;
  for (const auto& s : opts.stages) {
    if (!s.ftFromSegment) continue;
    const std::string note = s.hasNote ? s.note : std::string();
    const int64_t idx = noteOrderIndexOf(note);
    if (idx >= 0 && static_cast<size_t>(idx + 1) < noteOrder.size())
      platformNotes.insert(noteOrder[static_cast<size_t>(idx + 1)]);
  }
  // noteSamplesOf / noteEndOf
  std::map<std::string, double> noteSamplesOf, noteEndOf;
  for (const auto& n : opts.notes) {
    noteSamplesOf[n.id] = std::fabs(n.end - n.first);
    noteEndOf[n.id] = std::fmax(n.first, n.end);
  }

  std::optional<PlanSlots> prevEndSlots;  // R4126（默认关：只透传给 leftSlots）
  auto noteSamplesOr = [&](const std::string& note, double dflt) {
    auto it = noteSamplesOf.find(note);
    return it == noteSamplesOf.end() ? dflt : it->second;
  };

  std::vector<PlanStageOut> stages;
  stages.reserve(layout->size());
  for (size_t i = 0; i < layout->size(); i++) {
    const LayoutOutItem& L = (*layout)[i];  // buildStageLayout 输出项
    const LayoutStageInput& src = opts.stages[i];
    PlanStageOut st;
    st.i = L.i;
    st.sidx = L.i;  // JS sidx = stageSourcePhonemeIndex(L.i) = L.i
    st.srcPhonemeIndex = L.i;
    st.key = src.hasKey ? std::optional<std::string>(src.key) : std::nullopt;
    st.endKey = src.endKey;
    st.stageType = src.hasStageType ? src.stageType : StageType::Unknown;
    const bool isFt = isFtStage(src);
    // startSlots/endSlots（默认 slotsFor）
    auto startKeyStr = src.startKey.has_value() ? *src.startKey : std::string();
    auto endKeyStr = src.endKey.has_value() ? *src.endKey : std::string();
    const auto* ss = slotsFor(startKeyStr, src, "start_key");
    if (!ss) return std::nullopt;
    const auto* es = slotsFor(endKeyStr, src, "end_key");
    if (!es) return std::nullopt;
    PlanSlots startSlots = *ss, endSlots = *es;
    // NS_INFLUENCE（默认开，非 FT）
    if (NS_INFLUENCE && !isFt) {
      if (src.startInfluencer.has_value() && !src.startInfluencer->empty() &&
          src.startInfluence.has_value() && *src.startInfluence > 0) {
        const auto* donor =
            slotsFor(*src.startInfluencer, src, "start_influencer");
        if (!donor) return std::nullopt;
        startSlots = blendSlots(startSlots, *donor, *src.startInfluence);
      }
      if (src.endInfluencer.has_value() && !src.endInfluencer->empty() &&
          src.endInfluence.has_value() && *src.endInfluence > 0) {
        const auto* donor = slotsFor(*src.endInfluencer, src, "end_influencer");
        if (!donor) return std::nullopt;
        endSlots = blendSlots(endSlots, *donor, *src.endInfluence);
      }
    }
    st.useEnd = src.startKey.has_value() && src.endKey.has_value() &&
                *src.startKey != *src.endKey;
    const bool selfLoop = !st.useEnd;  // FT_MORPH_LEFT 关

    // FT 左尾槽位切分（R4127，默认开）：ftLeftSlots = 上一 stage 的
    // endSlots（先捕获再更新）
    const bool ftLeftSlots =
        (isFt && FT_SPLIT_LEFT && prevEndSlots.has_value() && L.hasSplitCont &&
         selfLoop);
    const double noteSamples =
        noteSamplesOr(src.hasNote ? src.note : std::string(), 16000);
    // JS `(noteSamplesOf.get(note) || 16000)`：缺省或 0 → 16000
    double nsVal = noteSamples;
    if (nsVal == 0) nsVal = 16000.0;
    const double ftSplitOffset = std::fmax(0.0, std::round(nsVal / 1000.0));
    if (ftLeftSlots) {
      st.hasSplitSample = true;
      st.splitSample = roundHalfAway(L.splitCont) + ftSplitOffset;
      st.hasLeftSlots = true;
      st.leftSlots = *prevEndSlots;
    }
    prevEndSlots = endSlots;  // 下一轮的 prevEndSlots（当前 stage 的 endSlots）

    st.startSlots = std::move(startSlots);
    st.endSlots = std::move(endSlots);

    st.contFirst = L.contFirst;
    st.contEnd = L.contEnd;
    // lanes
    if (L.hasVoicedSamples) {
      st.hasVoicedLane = true;
      st.voicedLaneFirst = L.voicedLaneFirst;
      st.voicedLaneEndEx = L.voicedLaneEndEx;
    }
    if (L.hasCfSamples) {
      st.hasCfLane = true;
      st.cfLaneFirst = L.cfLaneFirst;
      st.cfLaneEndEx = L.cfLaneEndEx;
    }
    if (st.hasVoicedLane) {
      st.uFirst = st.voicedLaneFirst;
      st.uEndEx = st.voicedLaneEndEx;
    } else if (st.hasCfLane) {
      st.uFirst = st.cfLaneFirst;
      st.uEndEx = st.cfLaneEndEx;
    } else {
      st.uFirst = L.first;
      st.uEndEx = L.endEx;
    }
    st.stageFirst = L.first;
    st.stageEndEx = L.endEx;
    st.lFirst = L.first;
    st.lEndEx = L.endEx;
    st.tractScale = tractScale;
    // morph 控制量（短名 sct/ect/scf/ecf 回落）
    st.startControlTime = src.startControlTime.has_value()
                              ? *src.startControlTime
                              : (src.sct.has_value() ? *src.sct : 0.3);
    st.endControlTime = src.endControlTime.has_value()
                            ? *src.endControlTime
                            : (src.ect.has_value() ? *src.ect : -0.3);
    st.startControlFrequency = src.startControlFrequency.has_value()
                                   ? *src.startControlFrequency
                                   : (src.scf.has_value() ? *src.scf : -0.1);
    st.endControlFrequency = src.endControlFrequency.has_value()
                                 ? *src.endControlFrequency
                                 : (src.ecf.has_value() ? *src.ecf : 0.1);
    st.selfLoop = selfLoop;
    // noteEndEx（R4171h157）
    const std::string srcNote = src.hasNote ? src.note : std::string();
    {
      auto it = noteEndOf.find(srcNote);
      st.hasNoteEndEx = true;
      st.noteEndEx = (it != noteEndOf.end()) ? it->second : L.endEx;
    }
    st.originalStage = true;
    st.ftFromSegment = src.ftFromSegment;
    st.ftStandalone = src.ftStandalone;
    st.note = srcNote;
    st.afterPlatform = platformNotes.count(srcNote) > 0;
    // samples = {first, last: endEx-1, endEx}（JS 3 键；GAP 修正会改 first）
    st.samples = Span{L.first, L.endEx - 1, 0, 0, L.endEx, L.endEx - L.first};
    st.voicedSamples = L.hasVoicedSamples ? std::optional<Span>(L.voicedSamples)
                                          : std::nullopt;
    st.cfSamples =
        L.hasCfSamples ? std::optional<Span>(L.cfSamples) : std::nullopt;
    st.cfGeo = src.hasCfGeo ? src.cfGeo : 0.0;
    if (opts.hasCfEnvelopes && i < opts.cfEnvelopes.size() &&
        opts.cfEnvelopes[i].has_value()) {
      st.hasCfEnvelope = true;
      st.cfEnvelope = *opts.cfEnvelopes[i];
    }
    st.volumeEnvelope = src.volumeEnvelope;
    stages.push_back(std::move(st));
  }

  // ---- R4171h326/h327（默认开）：布局后 GAP 修正 onset 擦音借位段 ----
  {
    std::map<std::string, double> voicedEndOf, stageEndOf, stageFirstOf;
    for (const auto& st : stages) {
      if (st.voicedSamples.has_value()) {
        const double ve = st.voicedSamples->endEx;
        auto it = voicedEndOf.find(st.note);
        if (it == voicedEndOf.end() || ve > it->second)
          voicedEndOf[st.note] = ve;
      }
      {
        auto it = stageEndOf.find(st.note);
        if (it == stageEndOf.end() || st.samples.endEx > it->second)
          stageEndOf[st.note] = st.samples.endEx;
      }
      {
        auto it = stageFirstOf.find(st.note);
        if (it == stageFirstOf.end() || st.samples.first < it->second)
          stageFirstOf[st.note] = st.samples.first;
      }
    }
    for (auto& st : stages) {
      const StageType sym = st.stageType;
      if (!(sym == StageType::ClearFricative ||
            sym == StageType::EnglishBglrClearFricative))
        continue;
      auto sfIt = stageFirstOf.find(st.note);
      if (sfIt == stageFirstOf.end() || st.samples.first != sfIt->second)
        continue;  // 只处理该 note 的首段擦音
      const int64_t idx = noteOrderIndexOf(st.note);
      if (idx <= 0) continue;  // 行首无借位
      const std::string prevId = noteOrder[static_cast<size_t>(idx - 1)];
      auto bIt = noteEndOf.find(prevId);
      auto pvIt = voicedEndOf.find(prevId);
      if (bIt == noteEndOf.end() || pvIt == voicedEndOf.end()) continue;
      const double gap = bIt->second - pvIt->second;
      const double share = st.samples.endEx - st.samples.first;
      // rec = opts.stages 中 note 同且 stageType === sym 且 cfGeo && geo
      // 的第一条
      double recGeo = 0, recCfGeo = 0;
      bool recFound = false;
      for (const auto& x : opts.stages) {
        const std::string xn = x.hasNote ? x.note : std::string();
        if (xn != st.note) continue;
        if (!(x.hasStageType && x.stageType == sym)) continue;
        if (!(x.hasCfGeo && x.cfGeo != 0)) continue;
        if (!(x.geo != 0)) continue;
        recFound = true;
        recGeo = x.geo;
        recCfGeo = x.cfGeo;
        break;
      }
      (void)recFound;
      const double capR = 1500.0 * (recGeo != 0 ? (recCfGeo / recGeo) : 1.0);
      const double target = std::fmin(share, std::fmax(gap, capR));
      if (!(target > 0) || target >= share) continue;
      const double newFirst = st.samples.endEx - std::round(target);
      if (newFirst <= st.samples.first) continue;
      const double delta = newFirst - st.samples.first;
      st.samples.first = newFirst;
      st.stageFirst = newFirst;
      st.lFirst = newFirst;
      if (st.cfSamples.has_value()) {
        st.cfSamples->first =
            std::fmin(st.cfSamples->endEx, st.cfSamples->first + delta);
        st.cfSamples->last = st.cfSamples->endEx - 1;
      }
    }
  }

  // ---- R4160：FT-left release 窗预算 + R4162 ftEndTail ----
  {
    std::map<std::string, double> coreGeoSum, prevFtRightGeo;
    for (const auto& s : opts.stages) {
      if (isFtStage(s)) {
        if (s.ftFromSegment) {
          const std::string note = s.hasNote ? s.note : std::string();
          const int64_t idx = noteOrderIndexOf(note);
          if (idx >= 0 && static_cast<size_t>(idx + 1) < noteOrder.size()) {
            prevFtRightGeo[noteOrder[static_cast<size_t>(idx + 1)]] =
                std::trunc(s.geo) - std::trunc(s.transGeo);
          }
        }
        continue;
      }
      const std::string note = s.hasNote ? s.note : std::string();
      auto it = coreGeoSum.find(note);
      coreGeoSum[note] =
          (it == coreGeoSum.end() ? 0.0 : it->second) + std::trunc(s.geo);
    }
    for (size_t k = 0; k < stages.size(); k++) {
      PlanStageOut& st = stages[k];
      if (st.ftFromSegment || !st.hasSplitSample || !st.afterPlatform) continue;
      if (mapStageKind(st.stageType) != 6) continue;
      const LayoutStageInput& src = opts.stages[k];
      const double rel =
          (src.releaseSeconds.has_value() && std::isfinite(*src.releaseSeconds))
              ? *src.releaseSeconds
              : 0.0;
      if (!(rel > 0)) continue;
      const std::string note = src.hasNote ? src.note : std::string();
      auto pg = prevFtRightGeo.find(note);
      auto cg = coreGeoSum.find(note);
      // JS `(x || 1000)`：缺省或 0 → 1000
      double pv = (pg != prevFtRightGeo.end()) ? pg->second : 0.0;
      double cv = (cg != coreGeoSum.end()) ? cg->second : 0.0;
      if (pv == 0) pv = 1000.0;
      if (cv == 0) cv = 1000.0;
      const double platGeo = pv + cv;
      st.hasFtLeftReleaseSamples = true;
      st.ftLeftReleaseSamples = std::round((rel * SR * 1000.0) / platGeo);
    }
    for (auto& st : stages) {
      if (!st.hasSplitSample) continue;
      if (mapStageKind(st.stageType) != 6) continue;
      const int64_t idx = noteOrderIndexOf(st.note);
      const std::string nxt =
          (idx >= 0 && static_cast<size_t>(idx + 1) < noteOrder.size())
              ? noteOrder[static_cast<size_t>(idx + 1)]
              : std::string();
      const bool hasNxt = !nxt.empty();
      const double dNxt = hasNxt ? noteSamplesOr(nxt, 0.0) : 0.0;
      if (dNxt > 0) {
        st.hasFtEndTail = true;
        st.ftEndTail = std::floor(dNxt / 4000.0);
      }
    }
  }

  // ---- chainInput 组装（R4130 FT_CHAIN_SPLIT
  // 默认开；ATTACK_FT_125×attackFtMulNew 默认开）----
  std::set<std::string> hasEnabledFT;
  for (const auto& s : opts.stages)
    if (s.ftFromSegment)
      hasEnabledFT.insert(s.hasNote ? s.note : std::string());
  // Score order can differ from the first appearance in the stage list.
  std::map<std::string, size_t> scoreOrder;
  for (size_t i = 0; i < opts.notes.size(); ++i)
    scoreOrder.try_emplace(opts.notes[i].id, i);
  auto attackFtMulNew = [&](const std::string& noteId) -> double {
    const auto it = scoreOrder.find(noteId);
    if (it == scoreOrder.end() || it->second + 1 >= opts.notes.size())
      return 1.5;
    const size_t idx = it->second;
    const double d0 = opts.notes[idx].end - opts.notes[idx].first;
    const double d1 = opts.notes[idx + 1].end - opts.notes[idx + 1].first;
    if (!(d0 > 0) || !(d1 > 0)) return 1.5;
    return std::fmax(1.25, d1 / (2 * d0) + 1);
  };

  // R4171h346/h362：noteEndSample = endS×SR（或 end）——★与
  // noteEndOf（max(first,end)）不同源；
  //   noteSpanSamples = 同口径 e − s0（e>s0 才记）。
  std::map<std::string, double> noteEndSampleOf, noteSpanOf;
  for (const auto& nn : opts.notes) {
    const double e = (nn.hasEndS && std::isfinite(nn.endS))
                         ? std::round(nn.endS * SR)
                         : (std::isfinite(nn.end) ? nn.end : INF_D);
    const double s0 = std::isfinite(nn.first)
                          ? nn.first
                          : ((nn.hasStartS && std::isfinite(nn.startS))
                                 ? std::round(nn.startS * SR)
                                 : INF_D);
    if (std::isfinite(e)) noteEndSampleOf[nn.id] = e;
    if (std::isfinite(e) && std::isfinite(s0) && e > s0)
      noteSpanOf[nn.id] = e - s0;
  }

  std::vector<ChainStageInput> chainInput;
  chainInput.reserve(stages.size());
  for (size_t i = 0; i < stages.size(); i++) {
    const PlanStageOut& st = stages[i];
    const LayoutStageInput& src = opts.stages[i];
    const LayoutOutItem& L = (*layout)[i];
    const std::string note = src.hasNote ? src.note : std::string();
    ChainStageInput base;
    base.srcPhonemeIndex = L.i;
    base.note = src.hasNote ? std::optional<std::string>(note) : std::nullopt;
    {
      auto it = noteEndSampleOf.find(note);
      base.noteEndSample = it != noteEndSampleOf.end()
                               ? std::optional<double>(it->second)
                               : std::nullopt;
    }
    {
      auto it = noteSpanOf.find(note);
      base.noteSpanSamples = it != noteSpanOf.end()
                                 ? std::optional<double>(it->second)
                                 : std::nullopt;
    }
    // ★JS 用 layout 项 L.samples（GAP 修正不回写 layout）
    base.samples.first = L.samples.first;
    base.samples.last = L.samples.last;
    base.samples.hasEndExclusive = true;
    base.samples.endExclusive = L.samples.endEx;
    base.samples.continuousFirst = L.contFirst;
    base.samples.continuousEndExclusive = L.contEnd;
    base.hasVoicedSource =
        L.hasVoicedSamples;  // voicedSource = L.voicedSamples
    base.hasOriginalStage = true;
    base.stageType = src.hasStageType ? src.stageType : StageType::Unknown;
    base.geometryDuration = std::trunc(src.geo);
    base.continuesFromLeft = src.continuesFromLeft;
    base.continuesToRight = src.continuesToRight;
    base.ftFromSegment = src.ftFromSegment;
    base.ftStandalone = src.ftStandalone;
    base.attackSeconds =
        (src.attackSeconds.has_value() && std::isfinite(*src.attackSeconds))
            ? std::optional<double>(*src.attackSeconds)
            : std::nullopt;
    base.releaseSeconds =
        (src.releaseSeconds.has_value() && std::isfinite(*src.releaseSeconds))
            ? std::optional<double>(*src.releaseSeconds)
            : std::nullopt;
    base.noteDurationSeconds =
        (src.noteDurationSeconds.has_value() &&
         std::isfinite(*src.noteDurationSeconds))
            ? std::optional<double>(*src.noteDurationSeconds)
            : std::nullopt;
    base.beatToSec = (src.beatToSec.has_value() &&
                      std::isfinite(*src.beatToSec) && *src.beatToSec > 0)
                         ? *src.beatToSec
                         : 1.0;
    base.sampleRate = SR;
    base.ftAttackNote = hasEnabledFT.count(note) > 0;
    if (base.ftAttackNote && base.attackSeconds.has_value())
      base.attackSeconds = *base.attackSeconds * attackFtMulNew(note);
    // FT_CHAIN_SPLIT（默认开）：JS 判据用 L.samples（布局原始值）与
    // st.splitSample
    const bool splittable = src.ftFromSegment && st.hasLeftSlots &&
                            st.hasSplitSample &&
                            st.splitSample > L.samples.first + 1 &&
                            st.splitSample < L.samples.endEx - 1;
    if (!splittable) {
      chainInput.push_back(base);
      continue;
    }
    const double split = st.splitSample;  // CHAIN_SPLIT_OFF = 0
    const double geoLeft = std::trunc(src.transGeo);
    const double geoRight = std::trunc(src.geo) - geoLeft;
    const double contSplit = L.hasSplitCont ? L.splitCont : split;
    ChainStageInput left = base;
    left.samples.first = L.samples.first;
    left.samples.last = split - 1;
    left.samples.hasEndExclusive = true;
    left.samples.endExclusive = split;
    left.samples.continuousFirst = L.contFirst;
    left.samples.continuousEndExclusive = contSplit;
    left.attackSeconds = std::nullopt;
    left.releaseSeconds = 0.0;
    left.geometryDuration = geoLeft;
    left.continuesFromLeft = false;
    left.continuesToRight = false;
    chainInput.push_back(std::move(left));
    ChainStageInput right = base;
    right.samples.first = split;
    right.samples.last = L.samples.last;
    right.samples.hasEndExclusive = true;
    right.samples.endExclusive = L.samples.endEx;
    right.samples.continuousFirst = contSplit;
    right.samples.continuousEndExclusive = L.contEnd;
    right.attackSeconds = 0.0;
    right.releaseSeconds = std::nullopt;
    right.geometryDuration = geoRight;
    right.continuesFromLeft = false;
    right.continuesToRight = true;
    chainInput.push_back(std::move(right));
  }

  auto chains = compileVoicedChains(chainInput, error);
  if (!chains.has_value()) return std::nullopt;

  BuildPlanResult out;
  out.sampleRate = SR;
  out.total = opts.total;
  out.stages = std::move(stages);
  out.chains = std::move(*chains);
  return out;
}

}  // namespace supercharm::engine
