// engine/voicedchain.cpp —— ④b 第 4f 批：compileVoicedChains 家族（逐行对齐
// offline-engine.js 3969-4297）
#include "supercharm/engine/voicedchain.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

#include "supercharm/engine/planning.h"
#include "supercharm/engine/primitives.h"

namespace supercharm::engine {
namespace {

const double NAN_D = std::numeric_limits<double>::quiet_NaN();
const double INF_D = std::numeric_limits<double>::infinity();

// Math.trunc（nativeGeometry）
double nativeGeometry(double geo) { return std::trunc(geo); }

double srOr(double sr) {
  return (sr != 0 && !std::isnan(sr)) ? sr : 16000;
}  // JS (sampleRate || 16000)

double mapGeometryFirst(double sourceFirst,
                        double sourceEndExclusive,
                        double totalGeometry,
                        double geoStart) {
  const double ux = totalGeometry, lx = 0.0;
  return (ux == lx) ? sourceFirst
                    : sourceFirst + ((sourceEndExclusive - sourceFirst) *
                                     (geoStart - lx)) /
                                        (ux - lx);
}
double mapGeometryEndEx(double sourceFirst,
                        double sourceEndExclusive,
                        double totalGeometry,
                        double geoEnd) {
  const double ux = totalGeometry, lx = 0.0;
  return (ux == lx) ? sourceFirst
                    : sourceFirst +
                          ((sourceEndExclusive - sourceFirst) * (geoEnd - lx)) /
                              (ux - lx);
}

double samplesEndExclusive(const ChainSamples& s) {
  return s.hasEndExclusive ? s.endExclusive : s.last + 1;
}

double attackFractionOf(int kind) {
  const double d = kind - 1;
  if (d >= 0 && d <= 2) return 0.2;
  const double e = kind - 4;
  if (e >= 0 && e <= 1) return 0.1;
  return 0;
}
double releaseFractionOf(int kind) {
  const double d = kind - 1;
  return (d >= 0 && d <= 3) ? 0.2 : 0;
}

// edgeGeometryFromSeconds(seconds, samples, totalGeo, sampleRate, unclipped,
// noShrinkAllowed)
double edgeGeometryFromSeconds(double seconds,
                               const ChainSamples& samples,
                               double totalGeo,
                               double sampleRate,
                               bool unclipped,
                               bool noShrinkAllowed) {
  const double spanSamples = samplesEndExclusive(samples) - samples.first;
  if (!(spanSamples > 0) || !(seconds > 0)) return 0;
  const double sr =
      sampleRate != 0 && !std::isnan(sampleRate) ? sampleRate : 16000;
  const double nominal = 1000;      // EDGE_NOMINAL_1000 默认开
  const bool noShrink = true;       // 默认开
  const double noShrinkMin = 1001;  // 默认 1001
  const double nominalEff = (noShrink && noShrinkAllowed &&
                             totalGeo >= noShrinkMin && totalGeo > nominal)
                                ? totalGeo
                                : nominal;
  const double geo = (seconds * sr) * nominalEff / spanSamples;
  return unclipped ? geo : std::fmin(totalGeo, geo);
}

struct ChainMember {
  double stageIndex = 0;
  ChainSamples samples;
  std::optional<std::string> note;
  double geometryLength = 0;
  int stageKind = 0;
  bool continuesVoicedFromLeft = false, continuesVoicedToRight = false;
  std::optional<double> attackSeconds, releaseSeconds, noteDurationSeconds;
  double beatToSec = 1;
  double sampleRate = 16000;
  bool ftAttackNote = false;
  std::optional<double> noteEndSample, noteSpanSamples;
  bool ftFromSegment = false, ftStandalone = false;
};

void addMember(std::vector<ChainMember>& members, const ChainStageInput& s) {
  ChainMember m;
  m.stageIndex = s.srcPhonemeIndex;
  m.samples = s.samples;
  // (stage.note != null ? stage.note : (o && o.note)) || null
  if (s.note.has_value() && !s.note->empty())
    m.note = s.note;
  else if (!s.note.has_value() && s.originalNote.has_value() &&
           !s.originalNote->empty())
    m.note = s.originalNote;
  m.geometryLength = nativeGeometry(s.geometryDuration);
  m.stageKind = mapStageKind(s.stageType);
  m.continuesVoicedFromLeft = s.continuesFromLeft;
  m.continuesVoicedToRight = s.continuesToRight;
  m.attackSeconds = s.attackSeconds;
  m.releaseSeconds = s.releaseSeconds;
  m.noteDurationSeconds = s.noteDurationSeconds;
  m.beatToSec =
      (std::isfinite(s.beatToSec) && s.beatToSec > 0) ? s.beatToSec : 1;
  m.sampleRate = std::isfinite(s.sampleRate) ? s.sampleRate : 16000;
  m.ftAttackNote = s.ftAttackNote;
  m.noteEndSample = s.noteEndSample;
  m.noteSpanSamples = s.noteSpanSamples;
  m.ftFromSegment = s.ftFromSegment;
  m.ftStandalone = s.ftStandalone;
  members.push_back(std::move(m));
}

// compileVoicedChain(members)：JS throw → nullopt
std::optional<VoicedChainOut> compileChain(
    const std::vector<ChainMember>& members) {
  if (members.empty()) return std::nullopt;
  double totalGeo = 0;
  for (const auto& m : members) {
    totalGeo += m.geometryLength;
  }
  const ChainMember& first = members.front();
  const ChainMember& last = members.back();
  // FT_SHRINK 默认开 + FT_SHRINK_STANDALONE_ONLY 默认开
  bool chainHasFT = false;
  for (const auto& m : members)
    if (m.ftStandalone) {
      chainHasFT = true;
      break;
    }
  const bool noShrinkOK = !chainHasFT;
  const bool lastZeroLen =
      samplesEndExclusive(last.samples) <= last.samples.first;
  ChainSamples samples;
  samples.first = first.samples.first;
  samples.last = last.samples.last;
  samples.hasEndExclusive = true;
  samples.endExclusive = samplesEndExclusive(last.samples);
  samples.continuousFirst = first.samples.continuousFirst;
  samples.continuousEndExclusive =
      lastZeroLen ? last.samples.first : last.samples.continuousEndExclusive;

  // ATTACK_CROSS 默认开
  double aLen;
  if (first.continuesVoicedFromLeft)
    aLen = 0;
  else if (first.attackSeconds.has_value())
    aLen = edgeGeometryFromSeconds(*first.attackSeconds,
                                   samples,
                                   totalGeo,
                                   first.sampleRate,
                                   true,
                                   noShrinkOK);
  else
    aLen = totalGeo * attackFractionOf(first.stageKind);

  // ATK_MULTINOTE 默认开
  if (first.attackSeconds.has_value() && aLen > 0) {
    std::set<std::optional<std::string>> notes;
    for (const auto& m : members) notes.insert(m.note);
    const double spanS = samplesEndExclusive(samples) - samples.first;
    if (notes.size() >= 3 && spanS > 0)
      aLen = (*first.attackSeconds * srOr(first.sampleRate)) * totalGeo / spanS;
  }

  // CAP 默认 3
  const double spanSamples = samplesEndExclusive(samples) - samples.first;
  const double CAP = 3;
  if (CAP > 0 && aLen > totalGeo && spanSamples > 0) {
    const double windowSamples = aLen / totalGeo * spanSamples;
    if (windowSamples > CAP * spanSamples) aLen = CAP * totalGeo;
  }

  // ATK_NOINFLATE 默认开（FRAG_MIN 0.5）
  if (first.attackSeconds.has_value() && aLen > 0 && totalGeo < 1000 &&
      spanSamples > 0) {
    // Number(noteSpanSamples) || (Number(noteDurationSeconds)||0)*sr
    double noteSpan = 0;
    if (first.noteSpanSamples.has_value() &&
        std::isfinite(*first.noteSpanSamples) && *first.noteSpanSamples != 0) {
      noteSpan = *first.noteSpanSamples;
    } else {
      const double nd = (first.noteDurationSeconds.has_value() &&
                         std::isfinite(*first.noteDurationSeconds))
                            ? *first.noteDurationSeconds
                            : 0;
      noteSpan = (nd != 0 ? nd : 0) * srOr(first.sampleRate);
    }
    const double FRAG_MIN = 0.5;
    const bool isFragment =
        !(noteSpan > 0 && spanSamples >= FRAG_MIN * noteSpan);
    if (isFragment)
      aLen = (*first.attackSeconds * srOr(first.sampleRate)) * totalGeo /
             spanSamples;
  }

  // ATK_ALL / EDGE_NOTE_SEC / REL_SPAN_FRAC / REL_SCALE / RELEASE_LEN_SAMPLES
  // 默认关（略）

  // release
  double rLen;
  if (last.continuesVoicedToRight)
    rLen = 0;
  else if (last.releaseSeconds.has_value())
    rLen = edgeGeometryFromSeconds(*last.releaseSeconds,
                                   samples,
                                   totalGeo,
                                   last.sampleRate,
                                   false,
                                   noShrinkOK);
  else
    rLen = totalGeo * releaseFractionOf(last.stageKind);

  // REL_TAIL_FIX 默认开（单成员短元音段链 release 封顶 448 样本）
  if (members.size() == 1 && last.stageKind == 1 &&
      last.geometryLength < 1000 && last.releaseSeconds.has_value() &&
      !last.continuesVoicedToRight && last.noteEndSample.has_value() &&
      std::isfinite(*last.noteEndSample) &&
      samplesEndExclusive(samples) < *last.noteEndSample) {
    const double spanSFix =
        std::fmax(1, samplesEndExclusive(samples) - samples.first);
    const double capGeo = 448 * totalGeo / spanSFix;
    if (rLen > capGeo) rLen = capGeo;
  }

  // POW_FT 默认 1
  const bool attackPowEnabled = (1 > 0) && first.ftAttackNote;
  const bool attackCross = aLen > totalGeo + 1e-9;

  VoicedChainOut out;
  for (const auto& m : members) out.stageIndices.push_back(m.stageIndex);
  out.samples = samples;
  out.totalGeometry = totalGeo;
  if (aLen != 0) {
    out.hasAttack = true;
    out.attack.geometryLength = aLen;
    out.attack.continuousFirstSample =
        mapGeometryFirst(samples.first, samples.endExclusive, totalGeo, 0);
    out.attack.continuousEndExclusiveSample =
        mapGeometryEndEx(samples.first, samples.endExclusive, totalGeo, aLen);
    out.attack.hasAttackPow = attackPowEnabled;
    out.attack.attackPow = 1;
    out.attack.cross = attackCross;
  }
  if (rLen != 0) {
    out.hasRelease = true;
    out.release.geometryLength = rLen;
    out.release.continuousFirstSample = mapGeometryFirst(
        samples.first, samples.endExclusive, totalGeo, totalGeo - rLen);
    out.release.continuousEndExclusiveSample = mapGeometryEndEx(
        samples.first, samples.endExclusive, totalGeo, totalGeo);
  }
  return out;
}

}  // namespace

bool isVoicedChainKind(StageType stageType) {
  return isVoicedChainKindStageType(stageType);
}

std::optional<std::vector<VoicedChainOut>> compileVoicedChains(
    const std::vector<ChainStageInput>& stages, std::string* error) {
  const bool FT_IN_CHAIN = true;  // 默认开（ALLSING_FT_CHAIN_SPLIT !== '0'）
  std::vector<size_t> filtered;
  for (size_t k = 0; k < stages.size(); k++) {
    const auto& s = stages[k];
    if (!s.hasVoicedSource || !s.hasOriginalStage) continue;
    const bool kindOK =
        isVoicedChainKind(s.stageType) ||
        (FT_IN_CHAIN && s.stageType == StageType::VoicedTransition &&
         s.ftFromSegment);
    if (!kindOK) continue;
    if (mapStageKind(s.stageType) == 0 || !std::isfinite(s.geometryDuration) ||
        nativeGeometry(s.geometryDuration) <= 0) {
      if (error) {
        *error = "note \"" + s.note.value_or("") + "\", stage " +
                 stageTypeName(s.stageType) +
                 (mapStageKind(s.stageType) == 0
                      ? " cannot form a voiced chain; check the stage type"
                      : " requires duration >= 1, got " +
                            std::to_string(s.geometryDuration));
      }
      return std::nullopt;
    }
    filtered.push_back(k);
  }
  std::stable_sort(filtered.begin(), filtered.end(), [&](size_t a, size_t b) {
    if (stages[a].samples.first != stages[b].samples.first)
      return stages[a].samples.first < stages[b].samples.first;
    return stages[a].samples.last < stages[b].samples.last;
  });

  std::vector<VoicedChainOut> chains;
  size_t i = 0;
  while (i < filtered.size()) {
    std::vector<ChainMember> members;
    addMember(members, stages[filtered[i]]);
    while (i + 1 < filtered.size()) {
      const ChainStageInput& left = stages[filtered[i]];
      const ChainStageInput& right = stages[filtered[i + 1]];
      if (!(left.continuesToRight && right.continuesFromLeft)) break;
      // hasFallbackStageBetween 用 left/right 的 srcPhonemeIndex（= 成员
      // stageIndex）
      {
        const double lo =
            std::fmin(left.srcPhonemeIndex, right.srcPhonemeIndex) + 1;
        const double hi =
            std::fmax(left.srcPhonemeIndex, right.srcPhonemeIndex);
        bool fallback = false;
        for (double k = lo; k < hi; k += 1) {
          if (k != std::floor(k) || k < 0 ||
              k >= static_cast<double>(stages.size()) ||
              !stages[static_cast<size_t>(k)].hasOriginalStage) {
            fallback = true;
            break;
          }
        }
        if (fallback) break;
      }
      if (samplesEndExclusive(left.samples) != right.samples.first) break;
      i++;
      addMember(members, stages[filtered[i]]);
    }
    auto c = compileChain(members);
    if (!c.has_value()) return std::nullopt;
    chains.push_back(std::move(*c));
    i++;
  }
  return chains;
}

}  // namespace supercharm::engine
