// engine/stagelayout.cpp —— ④b 第 4e 批：buildStageLayout（逐行对齐
// offline-engine.js 1946-2393，默认路径）
#include "supercharm/engine/stagelayout.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

#include "supercharm/engine/planning.h"
#include "supercharm/engine/primitives.h"

namespace supercharm::engine {
namespace {

const double INF_D = std::numeric_limits<double>::infinity();
const double NAN_D = std::numeric_limits<double>::quiet_NaN();

bool isFtPlacement(
    const LayoutStageInput& s) {  // p === 'FollowingTransition' || p === 1
  if (s.hasPlacementStr && s.placementStr == "FollowingTransition") return true;
  if (s.hasPlacementNum && s.placementNum == 1) return true;
  return false;
}

// String(s.placement) !== '3'（数字 3 / 字符串 '3' 视为 Placement==3）
bool placementNot3(const LayoutStageInput& s) {
  if (s.hasPlacementNum) return s.placementNum != 3;
  if (s.hasPlacementStr) return s.placementStr != "3";
  return true;  // undefined → 'undefined' ≠ '3'
}

// Number(placement) || 0（数字原样；字符串 NaN → 0）
double placementNumOr0(const LayoutStageInput& s) {
  double v = 0;
  if (s.hasPlacementNum) {
    v = s.placementNum;
  } else if (s.hasPlacementStr) {
    char* end = nullptr;
    v = std::strtod(s.placementStr.c_str(), &end);
    if (end == s.placementStr.c_str()) v = 0;  // NaN → 0
  }
  if (std::isnan(v) || v == 0) return 0;
  return v;
}

double contribution(const LayoutStageInput& s, int mode) {
  if (mode == 0) return std::trunc(s.geo) - std::trunc(s.transGeo);
  if (mode == 1) return std::trunc(s.transGeo);
  return std::trunc(s.geo);
}

// String(s.stageType || s.symbol || '')
std::string typeOrSymbol(const LayoutStageInput& s) {
  if (s.hasStageType && !s.stageType.empty()) return s.stageType;
  if (s.hasSymbol && !s.symbol.empty()) return s.symbol;
  return std::string();
}

struct StState {
  bool hasContFirst = false, hasContEnd = false;
  double contFirst = 0, contEnd = 0;
  bool hasSplitCont = false;
  double splitCont = 0;
  bool resolvedClear = false, resolvedOnset = false, fallback = false;
};

}  // namespace

std::optional<std::vector<LayoutOutItem>> buildStageLayout(
    const std::vector<LayoutNoteInput>& notes,
    const std::vector<LayoutStageInput>& stages,
    double sampleRate) {
  const double SR = (sampleRate != 0 && !std::isnan(sampleRate))
                        ? sampleRate
                        : 16000;  // JS ||

  // byNote：note id → stage 下标（JS Map；未知名桶从不被查询）
  std::map<std::string, std::vector<size_t>> byNote;
  for (const auto& n : notes) byNote[n.id] = {};
  for (size_t si = 0; si < stages.size(); si++) {
    if (!stages[si].hasNote) continue;  // undefined 键桶不可达
    byNote[stages[si].note].push_back(si);
  }

  // state：s.i → {contFirst,contEnd,splitCont,...}（JS Map 按 i 去重）
  std::map<double, StState> state;
  for (const auto& s : stages) state[s.i] = StState{};
  auto apply = [&](size_t si, int mode, double a, double b) {
    StState& st = state[stages[si].i];
    if (mode == 1) {
      st.hasSplitCont = true;
      st.splitCont = b;
    }
    if (mode != 0) {
      st.hasContFirst = true;
      st.contFirst = a;
    }
    if (mode != 1) {
      st.hasContEnd = true;
      st.contEnd = b;
    }
  };

  // borrowed[k]：note k 借用 note k+1 的 clear stage（Placement != 3），按
  // (Placement, IndexInPlacement) 升序
  std::vector<std::vector<size_t>> borrowed(notes.size());
  for (size_t k = 0; k < notes.size(); k++) {
    if (k + 1 >= notes.size()) continue;
    const LayoutNoteInput& next = notes[k + 1];
    if (!next.putClearInPreviousNote) continue;
    auto it = byNote.find(next.id);
    if (it == byNote.end()) continue;
    std::vector<size_t> sel;
    for (size_t si : it->second)
      if (placementNot3(stages[si]) && stages[si].isClearLane)
        sel.push_back(si);
    std::stable_sort(sel.begin(), sel.end(), [&](size_t a, size_t b) {
      const double pa = placementNumOr0(stages[a]),
                   pb = placementNumOr0(stages[b]);
      if (pa != pb) return pa < pb;
      return stages[a].indexInPlacement < stages[b].indexInPlacement;
    });
    borrowed[k] = std::move(sel);
  }

  int64_t prevFT = -1;  // parts 里的 stage 下标（-1 = null）
  bool prevFTTerminal = false;

  // pinnedAutonomousNoteIds(notes)
  std::vector<PinnedNote> pn;
  pn.reserve(notes.size());
  for (const auto& n : notes) {
    PinnedNote p;
    p.id = n.id;
    p.hasOrigin = n.hasAcousticStageOrigin;
    p.acousticStageOrigin = n.acousticStageOrigin;
    p.hasStageCount = n.hasOriginalAcousticStageCount;
    p.originalAcousticStageCount = n.originalAcousticStageCount;
    p.hasStageArray = n.hasOriginalAcousticStagesArray;
    p.originalAcousticStagesLength =
        static_cast<size_t>(n.originalAcousticStagesLength);
    for (const auto& tm : n.phonemeTimingModes)
      if (tm.has_value()) p.phonemeTimingModes.push_back(*tm);
    pn.push_back(std::move(p));
  }
  const std::vector<std::string> pinnedVec = pinnedAutonomousNoteIds(pn);
  auto isPinned = [&](const std::string& id) {
    for (const auto& x : pinnedVec)
      if (x == id) return true;
    return false;
  };

  for (size_t k = 0; k < notes.size(); k++) {
    const LayoutNoteInput& n = notes[k];
    if (isPinned(n.id)) {
      prevFT = -1;
      prevFTTerminal = false;
      continue;
    }
    const std::vector<size_t> emptyPool;
    const std::vector<size_t>& poolRef = [&]() -> const std::vector<size_t>& {
      auto it = byNote.find(n.id);
      return it == byNote.end() ? emptyPool : it->second;
    }();
    const std::vector<size_t>& pool = poolRef;

    // note 把首清音放进前一个 note：Placement != 3 && IsClearLane && 未写 →
    // 秒域修补
    if (k != 0 && n.putClearInPreviousNote) {
      for (size_t si : pool) {
        const LayoutStageInput& s = stages[si];
        if (isFtPlacement(s)) continue;
        if (!s.isClearLane) continue;
        StState& st0 = state[s.i];
        if (st0.hasContFirst && st0.hasContEnd) continue;
        st0.hasContFirst = true;
        st0.contFirst = (s.hasStartS ? s.startS : 0) * SR;  // null*SR=0
        st0.hasContEnd = true;
        st0.contEnd = (s.hasEndS ? s.endS : 0) * SR;
        st0.resolvedClear = true;
      }
    }

    // ownFTs：FT 段按 indexInPlacement 升序（stable）；ownFT = 最后一条
    std::vector<size_t> ownFTs;
    for (size_t si : pool)
      if (isFtPlacement(stages[si])) ownFTs.push_back(si);
    std::stable_sort(ownFTs.begin(), ownFTs.end(), [&](size_t a, size_t b) {
      return stages[a].indexInPlacement < stages[b].indexInPlacement;
    });
    const int64_t ownFT =
        ownFTs.empty() ? -1 : static_cast<int64_t>(ownFTs.back());

    // ownFT 是否位于本音符末（其后无 Core 段）
    bool ownFTTerminal = false;
    if (ownFT >= 0) {
      ownFTTerminal = true;
      for (size_t si : pool) {
        if (static_cast<int64_t>(si) == ownFT || isFtPlacement(stages[si]))
          continue;
        if (stages[si].i > stages[static_cast<size_t>(ownFT)].i) {
          ownFTTerminal = false;
          break;
        }
      }
    }

    struct Part {
      size_t s;
      int mode;
    };
    std::vector<Part> parts;
    double onsetEndMax = -INF_D;
    if (prevFT >= 0) parts.push_back(Part{static_cast<size_t>(prevFT), 0});
    {
      const double noteStartSample =
          (n.hasStartS ? n.startS : n.first / SR) * SR;
      // ONSET_PIN 默认关 → onsetPinned 恒 false
      for (size_t si : pool) {
        const LayoutStageInput& s = stages[si];
        if (isFtPlacement(s)) continue;
        if (!s.hasStartS || !s.hasEndS) continue;
        if (s.startS * SR >= noteStartSample - 1e-9)
          continue;  // 核心段，留在比例池
        StState& st0 = state[s.i];
        if (st0.hasContFirst && st0.hasContEnd) continue;
        st0.hasContFirst = true;
        st0.contFirst = s.startS * SR;
        st0.hasContEnd = true;
        st0.contEnd = s.endS * SR;
        st0.resolvedOnset = true;
        (void)0;  // onsetPinned=false ⇒ onsetEndMax 不更新
      }
    }

    // Core 池
    std::vector<size_t> cores;
    std::vector<size_t> zeroCodas;
    for (size_t si : pool) {
      const LayoutStageInput& s = stages[si];
      if (isFtPlacement(s)) {
        if (static_cast<int64_t>(si) == ownFT && !ownFTTerminal) {
          cores.push_back(si);
          parts.push_back(Part{si, 2});
        }
        continue;
      }
      if (n.putClearInPreviousNote && s.isClearLane) continue;
      // CODA_ZERO 默认开；池模式 'core'
      if (s.codaStage) {
        // prevNonFt 在 pool 内回退（不是全 stages！）
        const LayoutStageInput* prevNonFt = nullptr;
        int64_t posInPool = -1;
        for (size_t q = 0; q < pool.size(); q++)
          if (pool[q] == si) {
            posInPool = static_cast<int64_t>(q);
            break;
          }
        for (int64_t q = posInPool - 1; q >= 0; q--) {
          const LayoutStageInput& p2 = stages[pool[static_cast<size_t>(q)]];
          if (p2.isFollowingTransition || isFtPlacement(p2)) continue;
          prevNonFt = &p2;
          break;
        }
        const bool ok = s.baked && prevNonFt && prevNonFt->hasStageType &&
                        prevNonFt->stageType == "普通声带音" &&
                        s.hasStageType && s.stageType == "浊辅音";
        if (ok) {
          zeroCodas.push_back(si);
          continue;
        }
      }
      if (state[s.i].resolvedOnset) continue;
      cores.push_back(si);
      parts.push_back(Part{si, 2});
    }

    // 借位清擦音：秒域定位（属主轮 k!==0 块对前一轮太晚，这里当场标）
    for (size_t si : borrowed[k]) {
      const LayoutStageInput& s = stages[si];
      StState& st0 = state[s.i];
      if (st0.hasContFirst && st0.hasContEnd) continue;
      st0.hasContFirst = true;
      st0.contFirst = (s.hasStartS ? s.startS : 0) * SR;
      st0.hasContEnd = true;
      st0.contEnd = (s.hasEndS ? s.endS : 0) * SR;
      st0.resolvedClear = true;
    }
    if (ownFT >= 0 && ownFTTerminal)
      parts.push_back(Part{static_cast<size_t>(ownFT), 1});

    // note 边界（邻居 pinned → ResolvedBoundary）
    const bool prevPinned = k > 0 && isPinned(notes[k - 1].id);
    const bool nextPinned = k + 1 < notes.size() && isPinned(notes[k + 1].id);
    const double noteStartS = n.hasStartS ? n.startS : n.first / SR;
    const double noteEndS = n.hasEndS ? n.endS : n.end / SR;
    double srcFirst = n.first;
    if (prevPinned) {
      std::vector<StageTiming> tim;
      for (size_t ci : cores)
        tim.push_back(
            StageTiming{stages[ci].hasStartS ? stages[ci].startS : NAN_D,
                        stages[ci].hasEndS ? stages[ci].endS : NAN_D});
      auto r = resolveBoundary(tim, true, noteStartS, SR);
      if (!r.has_value()) return std::nullopt;
      srcFirst = *r;
    }
    double srcEnd = n.end;
    if (nextPinned) {
      std::vector<StageTiming> tim;
      for (size_t ci : cores)
        tim.push_back(
            StageTiming{stages[ci].hasStartS ? stages[ci].startS : NAN_D,
                        stages[ci].hasEndS ? stages[ci].endS : NAN_D});
      auto r = resolveBoundary(tim, false, noteEndS, SR);
      if (!r.has_value()) return std::nullopt;
      srcEnd = *r;
    }

    // POOL_AFTER_CF（默认开）：行首摩擦类栅栏
    double poolFirst = srcFirst;
    if (!(parts.size() && parts[0].mode == 0)) {
      auto fricBarrier = [](const std::string& t) {
        return t.find("清摩擦音") != std::string::npos ||
               t.find("破擦音") != std::string::npos ||
               t.find("英语bglr清擦音") != std::string::npos;
      };
      for (size_t si : pool) {
        const LayoutStageInput& s = stages[si];
        if (isFtPlacement(s)) continue;
        bool inParts = false;
        for (const auto& p : parts)
          if (p.s == si) {
            inParts = true;
            break;
          }
        if (inParts) continue;
        if (!fricBarrier(typeOrSymbol(s))) continue;
        const StState& stB = state[s.i];
        bool hasFE = false;
        double fB = 0, eB = 0;
        if (stB.hasContFirst && stB.hasContEnd) {
          fB = stB.contFirst;
          eB = stB.contEnd;
          hasFE = true;
        } else if (s.hasStartS && s.hasEndS) {
          fB = s.startS * SR;
          eB = s.endS * SR;
          hasFE = true;
        }
        // SIBILANT_EXT 默认关：无延伸
        if (hasFE && eB > poolFirst) poolFirst = eB;
      }
    }
    if (onsetEndMax > poolFirst) poolFirst = onsetEndMax;

    double total = 0;
    for (const auto& p : parts) total += contribution(stages[p.s], p.mode);
    const double span = srcEnd - poolFirst;

    // FT_HALF_NOTE（默认开）：跨音符平台的 prevFT 右段恒占本音符前半
    std::vector<double> weights;
    weights.reserve(parts.size());
    for (const auto& p : parts)
      weights.push_back(contribution(stages[p.s], p.mode));
    if (prevFTTerminal && parts.size() > 1 && parts[0].mode == 0) {
      const double rest = total - weights[0];
      if (rest > 0 && std::fabs(weights[0] - total / 2) > 1e-9) {
        const double w0 = total / 2;
        const double kRest = (total - w0) / rest;
        for (size_t wi = 1; wi < weights.size(); wi++) weights[wi] *= kRest;
        weights[0] = w0;
      }
    }
    double cursor = 0;
    for (size_t pi = 0; pi < parts.size(); pi++) {
      const double c = weights[pi];
      apply(parts[pi].s,
            parts[pi].mode,
            poolFirst + (span * cursor) / total,
            poolFirst + (span * (cursor + c)) / total);
      cursor += c;
    }
    // CODA_TERMINATE 默认开：被排除的 coda 段放池尾零长
    {
      const double poolEnd = poolFirst + span;
      for (size_t si : zeroCodas) apply(si, 2, poolEnd, poolEnd);
    }
    prevFT = ownFTTerminal ? ownFT : -1;
    prevFTTerminal = ownFTTerminal;
  }

  // 未写满两端的 stage：秒域回落（MapAbsoluteSeconds(phoneme)）
  for (size_t si = 0; si < stages.size(); si++) {
    const LayoutStageInput& s = stages[si];
    StState& st = state[s.i];
    if (st.hasContFirst && st.hasContEnd) continue;
    const LayoutNoteInput* nn = nullptr;
    if (s.hasNote) {
      for (const auto& x : notes) {
        if (x.id == s.note) {
          nn = &x;
          break;
        }
      }
    }
    // JS Number.isFinite(s.startS)：null/缺失 → false（这里 hasStartS
    // 即"是数字"）
    const double sStart =
        s.hasStartS
            ? s.startS
            : (nn && nn->hasStartS ? nn->startS : (nn ? nn->first / SR : 0));
    const double sEnd =
        s.hasEndS ? s.endS
                  : (nn && nn->hasEndS ? nn->endS
                                       : (nn ? nn->end / SR : sStart + 1 / SR));
    st.hasContFirst = true;
    st.contFirst = sStart * SR;
    st.hasContEnd = true;
    st.contEnd = std::fmax(st.contFirst + 1, sEnd * SR);
    st.fallback = true;
  }

  // 中间 plans（applyOriginalEnvelopePlans 的输入）
  std::vector<StagePlanItem> plans;
  plans.reserve(stages.size());
  for (size_t si = 0; si < stages.size(); si++) {
    const LayoutStageInput& s = stages[si];
    const StState& st = state[s.i];
    const double first = roundHalfAway(st.contFirst);
    // CODA_ZERO 默认开、MAX=0 不限 → zeroCoda = codaStage === true
    const double endEx = s.codaStage ? first : roundHalfAway(st.contEnd);
    const double unit = (st.contEnd - st.contFirst) / s.geo;
    Span samples{
        first, endEx - 1, st.contFirst, st.contEnd, endEx, endEx - first};
    const LayoutNoteInput* nn = nullptr;
    if (s.hasNote) {
      for (const auto& x : notes) {
        if (x.id == s.note) {
          nn = &x;
          break;
        }
      }
    }
    const bool hasNoteFirst = nn && std::isfinite(nn->first);
    LaneStage ls;
    ls.stageType = s.hasStageType ? s.stageType : std::string();
    ls.geo = s.geo;
    ls.hasCfGeo = s.hasCfGeo;
    ls.cfGeo = s.cfGeo;
    ls.hasPreVoicedGeo = s.hasPreVoicedGeo;
    ls.preVoicedGeo = s.preVoicedGeo;
    ls.isClearLane = s.isClearLane;
    ls.usesResolvedClearExtent = s.usesResolvedClearExtent;
    const double noteFirst = hasNoteFirst ? nn->first : 0;
    LanePair lanes = sourceLanes(
        ls, samples, st.resolvedClear, hasNoteFirst ? &noteFirst : nullptr);

    StagePlanItem p;
    p.i = s.i;
    if (s.hasKey) p.key = s.key;
    p.symbol = s.hasSymbol ? s.symbol : std::string();
    p.stageType = s.hasStageType ? s.stageType : std::string();
    p.note = s.hasNote ? s.note : std::string();
    p.geo = s.geo;
    p.hasCfGeo = s.hasCfGeo;
    p.cfGeo = s.cfGeo;
    p.samples = samples;
    p.voicedSamples = lanes.voiced;
    p.cfSamples = lanes.cf;
    p.voicedEnvelope = std::nullopt;
    p.cfEnvelope = std::nullopt;
    p.volumeEnvelope = s.volumeEnvelope;
    if (nn && std::isfinite(nn->end)) p.noteEnd = nn->end;
    if (st.hasSplitCont) {
      p.splitCont = st.splitCont;
    }
    p.unit = unit;
    p.fallback = st.fallback;
    p.resolvedClear = st.resolvedClear;
    plans.push_back(std::move(p));
  }

  // Compile @07A4：ApplyOriginalEnvelopePlans（scaleExtent throw → nullopt）
  auto appliedOpt = applyOriginalEnvelopePlans(plans);
  if (!appliedOpt.has_value()) return std::nullopt;
  const std::vector<StagePlanItem>& applied = *appliedOpt;

  // 最终 out（REST_SRC_TAIL 默认关）
  std::vector<LayoutOutItem> out;
  out.reserve(applied.size());
  for (const auto& p : applied) {
    LayoutOutItem o;
    o.i = p.i;
    o.note = p.note;
    o.hasNoteEnd = p.noteEnd.has_value();
    o.noteEnd = p.noteEnd.value_or(0);
    o.contFirst = p.samples.contFirst;
    o.contEnd = p.samples.contEnd;
    o.hasSplitCont = p.splitCont.has_value();
    o.splitCont = p.splitCont.value_or(0);
    o.first = p.samples.first;
    o.endEx = p.samples.endEx;
    o.unit = p.unit;
    o.fallback = p.fallback;
    o.resolvedClear = p.resolvedClear;
    o.samples = p.samples;
    o.hasVoicedSamples = p.voicedSamples.has_value();
    if (p.voicedSamples.has_value()) o.voicedSamples = *p.voicedSamples;
    o.hasCfSamples = p.cfSamples.has_value();
    if (p.cfSamples.has_value()) o.cfSamples = *p.cfSamples;
    o.hasVoicedEnvelope = p.voicedEnvelope.has_value();
    if (p.voicedEnvelope.has_value()) o.voicedEnvelope = *p.voicedEnvelope;
    o.hasCfEnvelope = p.cfEnvelope.has_value();
    if (p.cfEnvelope.has_value()) o.cfEnvelope = *p.cfEnvelope;
    o.stageType = p.stageType;
    o.hasVoicedLane = p.voicedSamples.has_value();
    if (p.voicedSamples.has_value()) {
      o.voicedLaneFirst = p.voicedSamples->first;
      o.voicedLaneEndEx = p.voicedSamples->endEx;
    }
    o.hasCfLane = p.cfSamples.has_value();
    if (p.cfSamples.has_value()) {
      o.cfLaneFirst = p.cfSamples->first;
      o.cfLaneEndEx = p.cfSamples->endEx;
    }
    out.push_back(std::move(o));
  }
  return out;
}

}  // namespace supercharm::engine
