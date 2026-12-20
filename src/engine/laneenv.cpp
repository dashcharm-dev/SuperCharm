// engine/laneenv.cpp —— ④b 第 4d 批：buildSourceLaneEnvelope 本体（逐行对齐
// offline-engine.js 1421-1870）
#include "supercharm/engine/laneenv.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>

#include "supercharm/engine/primitives.h"

namespace supercharm::engine {
namespace {

const double NAN_D = std::numeric_limits<double>::quiet_NaN();
const double INF_D = std::numeric_limits<double>::infinity();

// st.symbol != null ? st.symbol : st.stageType（undefined 两个都缺 →
// ""，mapStageKind→0）
std::string symOf(const SourcePlanStage& st) {
  if (st.symbol.has_value()) return *st.symbol;
  if (st.stageType.has_value()) return *st.stageType;
  return std::string();
}

// /^n(\d+)$/ → Number(digits)；不匹配 → NaN（JS 语义：nan !== x 恒真 ⇒
// 门控跳过）
double noteIdxOf(const std::optional<std::string>& nm) {
  if (!nm.has_value()) return NAN_D;
  const std::string& s = *nm;
  if (s.size() < 2 || s[0] != 'n') return NAN_D;
  for (size_t i = 1; i < s.size(); i++)
    if (!(s[i] >= '0' && s[i] <= '9')) return NAN_D;
  return std::strtod(s.c_str() + 1, nullptr);
}

// chainEdgeWindow 的 throw 版（roundOriginal 非有限/越界 → nullopt）
std::optional<Span> chainEdgeWindowChecked(double contFirst, double contEndEx) {
  auto f = roundOriginal(contFirst);
  if (!f.has_value()) return std::nullopt;
  auto e = roundOriginal(contEndEx);
  if (!e.has_value()) return std::nullopt;
  return Span{*f, *e - 1.0, 0, 0, *e, 0};
}

// CF_FRIC = /清摩擦音|破擦音|英语bglr清擦音/ 作用于 String(stageType??'') +
// String(symbol??'')
bool cfFric(const SourcePlanStage& st) {
  std::string s;
  if (st.stageType.has_value()) s += *st.stageType;
  if (st.symbol.has_value()) s += *st.symbol;
  return s.find("清摩擦音") != std::string::npos ||
         s.find("破擦音") != std::string::npos ||
         s.find("英语bglr清擦音") != std::string::npos;
}

inline bool isIntegerIn(double t, size_t len) {
  return t >= 0 && t < static_cast<double>(len) && t == std::floor(t);
}

bool containsTok(const std::vector<std::string>& v, const char* tok) {
  for (const auto& x : v)
    if (x == tok) return true;
  return false;
}

}  // namespace

std::optional<std::vector<double>> buildSourceLaneEnvelope(
    const std::vector<SourcePlanStage>& plans,
    const std::vector<ChainInput>& chains,
    double sampleCount,
    double timelineStartSample,
    double sampleRate,
    bool voiced,
    const EdgeShape* edgeShape) {
  // new Float64Array(sampleCount)：V8 ToIndex
  // 语义——截断（12.5→12、-0.5→0、NaN→0）； 负整数 / 超 2^53-1 才
  // RangeError（2026-12-10 实测）
  double lenD = std::trunc(sampleCount);
  if (std::isnan(sampleCount)) lenD = 0;
  if (!(lenD >= 0) || lenD > 9007199254740991.0) return std::nullopt;
  std::vector<double> output(static_cast<size_t>(lenD), 0.0);

  // ---- 1) fallback 链（fillFallbackSourceLaneEnvelopes）----
  {
    std::vector<FallbackPlan> fp;
    fp.reserve(plans.size());
    for (const auto& st : plans) {
      FallbackPlan f;
      f.hasOriginalStage = st.hasOriginalStage;
      if (st.voicedSamples.has_value())
        f.voicedSamples = Span{st.voicedSamples->first,
                               st.voicedSamples->last,
                               0,
                               0,
                               st.voicedSamples->voiceEnd(),
                               0};
      if (st.cfSamples.has_value())
        f.cfSamples = Span{st.cfSamples->first,
                           st.cfSamples->last,
                           0,
                           0,
                           st.cfSamples->voiceEnd(),
                           0};
      fp.push_back(std::move(f));
    }
    fillFallbackSourceLaneEnvelopes(
        output, fp, timelineStartSample, sampleRate, voiced);
  }

  if (voiced) {
    // ---- 2) control lane 基线 1.0 ----
    for (const auto& st : plans) {
      if (!st.hasOriginalStage || !st.voicedSamples) continue;
      Span sp{st.voicedSamples->first,
              st.voicedSamples->last,
              0,
              0,
              st.voicedSamples->voiceEnd(),
              0};
      fillConstant(output, sp, timelineStartSample, 1.0);
    }

    // ---- 3) 链边缘窗（cross attack 推迟）----
    struct PendingAttack {
      ChainEdge edge;
      EdgeShape shape;
    };
    std::vector<PendingAttack> crossAttacks;
    for (const auto& chain : chains) {
      if (chain.attack.has_value()) {
        EdgeShape atkShape = edgeShape ? *edgeShape : EdgeShape{};
        if (chain.attack->attackPow.has_value()) {
          atkShape.hasAttackPow = true;
          atkShape.attackPow = *chain.attack->attackPow;
        }
        if (chain.attack->cross) {
          crossAttacks.push_back(PendingAttack{*chain.attack, atkShape});
        } else {
          auto win = chainEdgeWindowChecked(
              chain.attack->continuousFirstSample,
              chain.attack->continuousEndExclusiveSample);
          if (!win.has_value()) return std::nullopt;
          auto r = fillOriginalVoicedEdge(
              output, *win, timelineStartSample, true, &atkShape);
          if (!r.has_value()) return std::nullopt;
        }
      }
      if (chain.release.has_value()) {
        // REL_INTO_REST / BURST_REL_ZERO 默认关 → relEdge = chain.release 原样
        auto win =
            chainEdgeWindowChecked(chain.release->continuousFirstSample,
                                   chain.release->continuousEndExclusiveSample);
        if (!win.has_value()) return std::nullopt;
        auto r = fillOriginalVoicedEdge(
            output, *win, timelineStartSample, false, edgeShape);
        if (!r.has_value()) return std::nullopt;
      }
    }

    // ---- 4) FT 左段 release（未使能过渡段 kind6；FT_OFF=16）----
    for (const auto& st : plans) {
      if (!st.hasOriginalStage || !st.voicedSamples) continue;
      if (mapStageKind(symOf(st)) != 6 || st.ftFromSegment) continue;
      if (!st.splitSample.has_value()) continue;
      if (!st.afterPlatform) continue;
      const double endEx = *st.splitSample - 16.0;
      const double LEN =
          (st.ftLeftReleaseSamples.has_value() && *st.ftLeftReleaseSamples > 0)
              ? *st.ftLeftReleaseSamples
              : 0.0;
      const double first = LEN > 0 ? endEx - LEN : st.voicedSamples->first;
      if (!(endEx > first + 1)) continue;
      Span win{first, endEx - 1.0, 0, 0, endEx, 0};
      auto r = fillOriginalVoicedEdge(
          output, win, timelineStartSample, false, edgeShape);
      if (!r.has_value()) return std::nullopt;
    }

    // ---- 5) 跨进过渡段的 attack（最后写，抬回 1.0 之后）----
    for (const auto& p : crossAttacks) {
      auto win = chainEdgeWindowChecked(p.edge.continuousFirstSample,
                                        p.edge.continuousEndExclusiveSample);
      if (!win.has_value()) return std::nullopt;
      auto r = fillOriginalVoicedEdge(
          output, *win, timelineStartSample, true, &p.shape);
      if (!r.has_value()) return std::nullopt;
    }

    // ---- 6) kind6 平台右段填充 1.0（cross attack 之后）----
    for (const auto& st : plans) {
      if (!st.hasOriginalStage || !st.voicedSamples) continue;
      if (mapStageKind(symOf(st)) != 6) continue;
      const LaneSpan& vs = *st.voicedSamples;
      const double first =
          st.splitSample.has_value() ? *st.splitSample : vs.first;
      const double endEx = vs.voiceEnd();
      if (!(endEx > first)) continue;
      Span sp{first, endEx - 1.0, 0, 0, endEx, 0};
      fillConstant(output, sp, timelineStartSample, 1.0);
    }

    // ---- 7) 借位清擦音前的元音截断（CF_TAIL_CUT，fade 448 线性）----
    for (const auto& st : plans) {
      if (st.voicedSamples.has_value() || !st.cfSamples.has_value()) continue;
      if (!cfFric(st)) continue;
      const double stNoteIdx = noteIdxOf(st.note);
      const double cfGeo =
          st.cfGeo.has_value() ? *st.cfGeo : 0.0;  // Number(undefined)||0
      if (!(cfGeo > 0)) continue;
      const double cfStart = st.cfSamples->first;
      const double cut = cfStart - std::trunc(cfGeo);
      if (!(cut > 0)) continue;
      for (const auto& other : plans) {
        if (!other.voicedSamples.has_value()) continue;
        // other.note === st.note（含双 undefined → 相等跳过）
        if (other.note == st.note) continue;
        if (!(noteIdxOf(other.note) == stNoteIdx - 1))
          continue;  // NaN !== x → 跳过
        const LaneSpan& vs = *other.voicedSamples;
        const double oe = vs.sampleEnd();  // samplesEndExclusive
        if (oe >= cfStart && vs.first < cfStart) {
          const double from = std::fmax(cut, vs.first);
          const double toIdx = std::fmin(oe, cfStart + cfGeo * 4.0);
          for (double t = from; t < toIdx; t++) {
            if (!isIntegerIn(t, output.size()))
              continue;  // JS 越界/非整数写 = no-op
            const double x = (t - from) / 448.0;  // CF_TAIL_FADE 默认 448
            output[static_cast<size_t>(t)] =
                x >= 1 ? 0.0 : output[static_cast<size_t>(t)] * (1.0 - x);
          }
        }
      }
    }

    // ---- 8) 段级控制增益（SEG_CTL_GAIN 默认表）----
    for (const auto& st : plans) {
      if (!st.hasOriginalStage || !st.voicedSamples) continue;
      double gain = 0;
      bool hit = false;
      if (st.symbol.has_value() && st.key.has_value()) {
        const std::string k = *st.symbol + ":" + *st.key;
        if (k == "浊辅音:ռ") {
          gain = 0.7;
          hit = true;
        } else if (k == "浊辅音:麼") {
          gain = 1.03;
          hit = true;
        }
      }
      if (!hit || gain == 1) continue;
      const double a = localSampleIndex(st.voicedSamples->first,
                                        timelineStartSample,
                                        static_cast<double>(output.size()));
      const double b = localSampleIndex(st.voicedSamples->voiceEnd(),
                                        timelineStartSample,
                                        static_cast<double>(output.size()));
      for (double i = a; i < b; i++) output[static_cast<size_t>(i)] *= gain;
    }

    // ---- 9) 元音→鼻尾滑变段下降斜坡（A2N_CTL 默认 0.71 / P0=0.30 /
    // P1=0.75）----
    {
      const double A2N = 0.71, P0 = 0.30, P1 = 0.75;
      for (const auto& st : plans) {
        if (!st.hasOriginalStage || !st.voicedSamples) continue;
        const std::string sym =
            st.symbol.has_value()
                ? *st.symbol
                : (st.stageType.has_value() ? *st.stageType : std::string());
        if (sym != "浊辅音") continue;
        if (!(st.key.has_value() && (*st.key == "a" || *st.key == "ɑ")))
          continue;
        const double a = localSampleIndex(st.voicedSamples->first,
                                          timelineStartSample,
                                          static_cast<double>(output.size()));
        const double b = localSampleIndex(st.voicedSamples->voiceEnd(),
                                          timelineStartSample,
                                          static_cast<double>(output.size()));
        const double n = b - a;
        if (n < 200) continue;
        for (double i = a; i < b; i++) {
          const double p = (i - a) / n;
          if (p <= P0) continue;
          double t = (p - P0) / std::fmax(1e-6, P1 - P0);
          t = t < 0 ? 0 : t > 1 ? 1 : t;
          const double s = t * t * (3 - 2 * t);
          output[static_cast<size_t>(i)] *= 1 - (1 - A2N) * s;
        }
      }
    }

    // ---- 10) 单段鼻音尾控制层衰减（NEND_CTL 代码默认 0.71 / NP0=0 /
    // NP1=1）----
    {
      const double NEND = 0.71, NP0 = 0.0, NP1 = 1.0;
      for (const auto& st : plans) {
        if (!st.hasOriginalStage || !st.voicedSamples) continue;
        const std::string ek =
            st.endKey.has_value() ? *st.endKey : std::string();
        if (!(ek == "ŋ" || ek == "n" || ek == "ng" || ek == "ռ")) continue;
        const double a = localSampleIndex(st.voicedSamples->first,
                                          timelineStartSample,
                                          static_cast<double>(output.size()));
        const double b = localSampleIndex(st.voicedSamples->voiceEnd(),
                                          timelineStartSample,
                                          static_cast<double>(output.size()));
        const double n = b - a;
        if (n < 200) continue;
        for (double i = a; i < b; i++) {
          const double p = (i - a) / n;
          if (p <= NP0) continue;
          double t = (p - NP0) / std::fmax(1e-6, NP1 - NP0);
          t = t < 0 ? 0 : t > 1 ? 1 : t;
          const double s = t * t * (3 - 2 * t);
          output[static_cast<size_t>(i)] *= 1 - (1 - NEND) * s;
        }
      }
    }

    // ---- 11) 借位 m 起音条件增益（ONSET_COND 默认开）----
    {
      struct OcEntry {
        double first = INF_D, last = -INF_D;
        std::vector<std::string> syms;
        double nucLen = 0;
      };
      std::vector<std::pair<std::string, OcEntry>> order;  // Map 插入序
      auto findNote = [&](const std::string& k) -> int64_t {
        for (size_t q = 0; q < order.size(); q++)
          if (order[q].first == k) return static_cast<int64_t>(q);
        return -1;
      };
      for (const auto& st : plans) {
        if (!st.hasOriginalStage || !st.samples.has_value() ||
            !st.note.has_value())
          continue;
        const LaneSpan& s = *st.samples;
        int64_t q = findNote(*st.note);
        if (q < 0) {
          order.emplace_back(*st.note, OcEntry{});
          q = static_cast<int64_t>(order.size()) - 1;
        }
        OcEntry& e = order[static_cast<size_t>(q)].second;
        e.first = std::fmin(e.first, s.first);
        const double end = s.voiceEnd();
        e.last = std::fmax(e.last, end);
        if (st.symbol.has_value() && !st.symbol->empty())
          e.syms.push_back(*st.symbol);
        if (st.symbol.has_value() && *st.symbol == "普通声带音")
          e.nucLen += end - s.first;
      }
      // JS Array.sort 稳定；keys 为 e.first 数值比较
      std::stable_sort(order.begin(),
                       order.end(),
                       [](const std::pair<std::string, OcEntry>& x,
                          const std::pair<std::string, OcEntry>& y) {
                         return x.second.first < y.second.first;
                       });
      std::vector<std::pair<std::string, const OcEntry*>> prevOf;
      for (size_t k = 1; k < order.size(); k++)
        prevOf.emplace_back(order[k].first, &order[k - 1].second);
      auto prevGet = [&](const std::string& note) -> const OcEntry* {
        for (const auto& kv : prevOf)
          if (kv.first == note) return kv.second;
        return nullptr;
      };
      const double G_PLOS = 0.62, G_FRIC = 0.81, OC_MAXLEN = 1500.0,
                   PREVNUC_MAX = 4000.0;
      for (const auto& st : plans) {
        if (!st.hasOriginalStage || !st.voicedSamples) continue;
        if (!(st.symbol.has_value() && *st.symbol == "浊辅音")) continue;
        if (!(st.key.has_value() && (*st.key == "詸" || *st.key == "遤")))
          continue;
        if (!st.note.has_value()) continue;
        const OcEntry* prev = prevGet(*st.note);
        if (!prev) continue;
        if (!st.samples.has_value())
          return std::nullopt;  // JS TypeError（st.samples.first）
        if (st.samples->first >= prev->last) continue;  // 非借位
        const bool isPlos = containsTok(prev->syms, "爆破声带音");
        const bool isFric = containsTok(prev->syms, "清摩擦音");
        if (isPlos && PREVNUC_MAX > 0 && prev->nucLen > PREVNUC_MAX) continue;
        const double segLen =
            st.voicedSamples->voiceEnd() - st.voicedSamples->first;
        if (segLen > OC_MAXLEN) continue;
        const double g = isPlos ? G_PLOS : (isFric ? G_FRIC : 1.0);
        if (g == 1) continue;
        const double a = localSampleIndex(st.voicedSamples->first,
                                          timelineStartSample,
                                          static_cast<double>(output.size()));
        const double b = localSampleIndex(st.voicedSamples->voiceEnd(),
                                          timelineStartSample,
                                          static_cast<double>(output.size()));
        for (double i = a; i < b; i++) output[static_cast<size_t>(i)] *= g;
      }
    }
  } else {
    // ---- cf lane：fillOriginalClearEnvelope（CF_ATK 默认关）----
    for (const auto& st : plans) {
      if (!st.hasOriginalStage || !st.cfSamples) continue;
      ClearEnvStage cs;
      cs.cfEnvelope = st.cfEnvelope;
      cs.volumeEnvelope = st.volumeEnvelope;
      cs.cfSamples = Span{st.cfSamples->first,
                          st.cfSamples->last,
                          0,
                          0,
                          st.cfSamples->voiceEnd(),
                          0};
      auto r = fillOriginalClearEnvelope(output, cs, timelineStartSample);
      if (!r.has_value()) return std::nullopt;
    }
  }

  return output;
}

}  // namespace supercharm::engine
