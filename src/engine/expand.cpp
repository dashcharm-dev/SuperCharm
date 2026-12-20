// engine/expand.cpp —— ④b 第 7d 批（逐行对齐 offline-engine.js
// 3666-3961；默认路径固化）
#include "supercharm/engine/expand.h"

#include <cmath>
#include <limits>

namespace supercharm::engine {
namespace {

const double NAN_D = std::numeric_limits<double>::quiet_NaN();

// SPAN_ONSET_TYPES（同 scoreplan.cpp isSpanOnsetType）
bool isSpanOnsetTypeX(const std::string& t) {
  return t == "爆破清音" || t == "英语bglr清擦音" || t == "清摩擦音" ||
         t == "破擦音" || t == "清辅音后的浊辅音" || t == "爆破声带音" ||
         t == "_9548" || t == "_9549";
}

// assemble 的 isClearLane：onset 集合去掉 清辅音后的浊辅音 / 爆破声带音
bool isClearLaneType(const std::string& t) {
  return isSpanOnsetTypeX(t) && t != "清辅音后的浊辅音" && t != "爆破声带音";
}

// CROSS_NOTE_TRANSITION_TYPES
bool isCrossNoteTransitionType(const std::string& t) {
  return t == "普通声带音" || t == "浊辅音" || t == "浊辅音过度到元音";
}

// CLEAR_TYPES（CODA_ZERO 借位判据）
bool isClearType(const std::string& t) {
  return t == "爆破清音" || t == "英语bglr清擦音" || t == "清摩擦音" ||
         t == "破擦音" || t == "_9548" || t == "_9549";
}

// Number(x) || 0：NaN/0 → 0（Infinity 保留）
double numOr0(double v) { return (std::isnan(v) || v == 0) ? 0.0 : v; }

}  // namespace

std::optional<std::vector<ExpandStage>> expandSyllableStages(
    const std::string& lyric,
    const StageTemplates* templates,
    const ExpandLexicon& lexicon) {
  const auto lIt = lexicon.find(lyric);
  if (lIt == lexicon.end() || lIt->second.empty())
    return std::nullopt;  // throw: Lexicon has no pinyin
  const std::string& pinyin = lIt->second[0];
  if (!templates) return std::nullopt;
  const auto tIt = templates->find(pinyin);
  if (tIt == templates->end()) return std::nullopt;  // throw: No stage template
  std::vector<ExpandStage> out;
  out.reserve(tIt->second.stages.size());
  for (const ExpandStage& s : tIt->second.stages) {
    ExpandStage o = s;
    o.volumeEnvelope = s.vol;  // s.vol || null（optional 直接透传）
    o.continuesFromLeft = s.cfl;
    o.continuesToRight = s.ctr;
    o.kind = 0;
    out.push_back(std::move(o));
  }
  return out;
}

std::optional<std::vector<ExpandStage>> expandNoteStages(
    const std::vector<ExpandNoteIn>& notes,
    const StageTemplates& templates,
    const ExpandLexicon& lexicon,
    const FtFlags& ftFlags) {
  std::vector<PerNoteIn> perNote;
  perNote.reserve(notes.size());
  for (const auto& n : notes) {
    auto st = expandSyllableStages(n.lyric, &templates, lexicon);
    if (!st.has_value()) return std::nullopt;
    perNote.push_back({n, std::move(*st)});
  }
  return assembleNoteStages(perNote, ftFlags);
}

std::optional<std::vector<ExpandStage>> expandNoteStagesFromBaked(
    const std::vector<ExpandNoteIn>& notes,
    const BakedMap& baked,
    const FtFlags& ftFlags) {
  // TYPE_MAP（默认两条；ALLSING_BAKED_TYPE_MAP 实验覆盖不进默认路径）
  auto mapType = [](const std::string& t) -> std::string {
    if (t == "_9824") return "浊辅音过度到元音";
    if (t == "_9755") return "爆破声带音过度到元音";
    return t;
  };
  std::vector<PerNoteIn> perNote;
  perNote.reserve(notes.size());
  for (size_t k = 0; k < notes.size(); k++) {
    const ExpandNoteIn& n = notes[k];
    // ★按 note.id 取烘焙段；id 缺失才退回位置键 'n'+k（JS n.id != null ?
    // String(n.id) : 'n'+k）
    const std::string bkey = n.id.empty() ? ("n" + std::to_string(k)) : n.id;
    const auto bIt = baked.find(bkey);
    if (bIt == baked.end() || bIt->second.core.empty())
      return std::nullopt;  // throw: Baked core segments missing
    std::vector<ExpandStage> stages;
    stages.reserve(bIt->second.core.size());
    for (size_t i = 0; i < bIt->second.core.size(); i++) {
      const BakedSeg& seg = bIt->second.core[i];
      if (!seg.hasStartKey || !seg.hasEndKey || !seg.hasStageType ||
          !seg.hasGeo)
        return std::nullopt;  // required()
                              // throw（开始音标/结束音标/类型/持续时间）
      ExpandStage st;
      st.key = seg.startKey;
      st.stageType = mapType(seg.stageType);
      st.geo = seg.geo;
      st.transGeo = -1;
      st.cfGeo = seg.cfGeo.value_or(0);
      st.preVoicedGeo = seg.preVoicedGeo.value_or(0);
      st.placement = "Core";
      st.idx = (double)i;
      st.startKey = seg.startKey;
      st.endKey = seg.endKey;
      st.cfl = seg.continues;
      st.ctr = seg.toContinue;
      st.ift = false;
      st.continuesFromLeft = seg.continues;
      st.continuesToRight = seg.toContinue;
      st.sct = seg.sct.value_or(0.3);
      st.scf = seg.scf.value_or(-0.1);
      st.ect = seg.ect.value_or(-0.3);
      st.ecf = seg.ecf.value_or(0.1);
      st.startInfluencer = seg.startInfluencer;  // || null
      st.startInfluence = seg.startInfluence.value_or(0);
      st.endInfluencer = seg.endInfluencer;
      st.endInfluence = seg.endInfluence.value_or(0);
      st.vol = seg.vol.size() >= 2
                   ? std::optional<std::vector<EnvAnchor>>(seg.vol)
                   : std::nullopt;
      st.volumeEnvelope = st.vol;  // vol.length >= 2 ? vol : null
      st.kind = 1;                 // kind=1 ⇒ pre-expanded baked path
      stages.push_back(std::move(st));
    }
    perNote.push_back({n, std::move(stages)});
  }
  return assembleNoteStages(perNote, ftFlags);
}

std::optional<std::vector<ExpandStage>> assembleNoteStages(
    std::vector<PerNoteIn>& perNote, const FtFlags& ftFlags) {
  constexpr bool CODA_ZERO = true;  // 默认开（ALLSING_CODA_ZERO !== '0'）
  constexpr bool ZERO_BORROW =
      true;  // 默认开（ALLSING_CODA_ZERO_BORROW !== '0'）
  constexpr double BORROW_RATIO = 0.5;

  std::vector<ExpandStage> out;

  // ---- CODA_ZERO：下一音符清擦音借位时，末段（非 普通声带音）标 codaStage
  // ----
  if (CODA_ZERO) {
    for (size_t k = 0; k < perNote.size(); k++) {
      PerNoteIn& notePlan = perNote[k];
      if (!notePlan.note.codaStage || notePlan.stages.empty()) continue;
      const PerNoteIn* next =
          (k + 1 < perNote.size()) ? &perNote[k + 1] : nullptr;
      bool nextBorrowsClear = false;
      if (next && next->note.putClearNotFalse) {
        for (const auto& s : next->stages)
          if (isClearType(s.stageType)) {
            nextBorrowsClear = true;
            break;
          }
      }
      if (!nextBorrowsClear) continue;
      if (ZERO_BORROW) {
        const ExpandNoteIn& nA = notePlan.note;
        const ExpandNoteIn& nB = next->note;
        const double durA =
            (std::isfinite(nA.endSeconds) && std::isfinite(nA.startSeconds))
                ? (nA.endSeconds - nA.startSeconds)
                : 0.0;
        const double durB =
            (std::isfinite(nB.endSeconds) && std::isfinite(nB.startSeconds))
                ? (nB.endSeconds - nB.startSeconds)
                : 0.0;
        double geoA = 0, geoB = 0;
        for (const auto& s : notePlan.stages) geoA += numOr0(s.geo);
        for (const auto& s : next->stages) geoB += numOr0(s.geo);
        geoA = geoA != 0 ? geoA : 1;  // geoOf(stages) || 1
        geoB = geoB != 0 ? geoB : 1;
        double borrowGeo = 0;
        for (const auto& s : next->stages)
          if (isClearType(s.stageType)) borrowGeo += numOr0(s.geo);
        // codaGeoOf：最后一个 普通声带音 之后的非 普通声带音 geo 和（无 core →
        // 0）
        bool hasCore = false;
        size_t lastCore = 0;
        for (size_t i = 0; i < notePlan.stages.size(); i++)
          if (notePlan.stages[i].stageType == "普通声带音") {
            hasCore = true;
            lastCore = i;
          }
        double codaGeo = 0;
        if (hasCore)
          for (size_t i = lastCore + 1; i < notePlan.stages.size(); i++)
            if (notePlan.stages[i].stageType != "普通声带音")
              codaGeo += numOr0(notePlan.stages[i].geo);
        const double codaS = durA * (codaGeo / geoA);
        const double borrowS = durB * (borrowGeo / geoB);
        const double ratio = codaS > 0 ? borrowS / codaS : 0.0;
        if (ratio < BORROW_RATIO) continue;
      }
      ExpandStage& last = notePlan.stages.back();
      if (last.stageType != "普通声带音") {
        last.hasCodaStage = true;
      }
    }
  }

  // ---- 逐 note 入列 + 跨 note 过度声带音插入 ----
  bool prevHadCrossTransition = false;
  for (size_t k = 0; k < perNote.size(); k++) {
    PerNoteIn& notePlan = perNote[k];
    // 右首 cfl：前一 note 末尾插了跨 note 过渡 ⇒ 本 note 首 stage 与过渡相接
    if (prevHadCrossTransition && !notePlan.stages.empty()) {
      notePlan.stages[0].cfl = true;
      notePlan.stages[0].continuesFromLeft = true;
    }
    for (const auto& s : notePlan.stages) {
      ExpandStage o = s;
      o.i = (double)out.size();
      o.note = notePlan.note.id;
      o.isClearLane = isClearLaneType(o.stageType);
      out.push_back(std::move(o));
    }
    const PerNoteIn* next =
        (k + 1 < perNote.size()) ? &perNote[k + 1] : nullptr;
    prevHadCrossTransition = false;
    if (!next) continue;
    if (next->stages.empty())
      return std::nullopt;  // JS next.stages[0].stageType → TypeError
    if (!isCrossNoteTransitionType(next->stages[0].stageType)) continue;
    const FtFlag* ftFlag = nullptr;
    const auto fIt = ftFlags.find(notePlan.note.id);
    if (fIt != ftFlags.end()) ftFlag = &fIt->second;
    bool standaloneFT = false;
    if (ftFlag && ftFlag->enabled) {
      // FT_RULE 默认 ''（独立段判据）：继续/待续 均 !== true
      standaloneFT =
          ftFlag->continuesFromLeft != true && ftFlag->continuesToRight != true;
    }
    if (!standaloneFT) {
      // FT_SAMELYRIC（默认开）：同音高且同音节才插
      const bool samePitch = notePlan.note.hasMidi && next->note.hasMidi &&
                             notePlan.note.midi == next->note.midi;
      const bool sameLyric = !notePlan.note.lyric.empty() &&
                             notePlan.note.lyric == next->note.lyric;
      if (!(samePitch && sameLyric)) continue;
    }
    const std::string lastEnd = notePlan.stages.back().endKey;
    const std::string nextStart = next->stages[0].startKey;
    if (out.empty())
      return std::nullopt;  // JS out[out.length-1].ctr → TypeError
    out.back().ctr = true;  // 左末 cR=1（与过渡时间相接）
    out.back().continuesToRight = true;
    double ftCount = 0;
    for (const auto& s : notePlan.stages)
      if (s.stageType == "过度声带音") ftCount += 1;
    ExpandStage ft;
    ft.i = (double)out.size();
    ft.note = notePlan.note.id;
    ft.key = lastEnd;
    ft.stageType = "过度声带音";
    ft.geo = 200;       // EXPANDER_GEO.transition
    ft.transGeo = 100;  // (geo || 200) / 2
    ft.cfGeo = 0;
    ft.preVoicedGeo = 0;
    ft.placement = "FollowingTransition";
    ft.idx = ftCount;
    ft.ftStandalone = standaloneFT;
    ft.cfl = true;
    ft.ctr = true;
    ft.ift = true;
    ft.continuesFromLeft = true;
    ft.continuesToRight = true;
    ft.sct = 0.3;
    ft.ect = -0.3;
    ft.scf = -0.1;
    ft.ecf = 0.1;
    ft.vol = std::nullopt;  // vol: null（键在）
    ft.isClearLane = false;
    ft.startKey = lastEnd;
    ft.endKey = nextStart;
    ft.kind = 2;
    out.push_back(std::move(ft));
    prevHadCrossTransition = true;
  }
  return out;
}

}  // namespace supercharm::engine
