// engine/voicedchain.h —— ④b 第 4f 批：compileVoicedChains
// 家族（offline-engine.js 3969-4297）
//
// compileVoicedChains（filter/sort/贪心相连）→ addVoicedChainMember →
// compileVoicedChain（总几何/跨度/ attack・release 边缘窗/攻击
// CAP/NOINFLATE/REL_TAIL_FIX/attackPow）。
// 默认路径固化：FT_IN_CHAIN=开、EDGE_NOMINAL_1000=开、NO_SHRINK=开（NO_SHRINK_MIN=1001）、
//   ATTACK_CROSS=开（CAP=3）、ATK_MULTINOTE=开、ATK_NOINFLATE=开（FRAG_MIN=0.5）、REL_TAIL_FIX=开、
//   EDGE_FT_SHRINK=开（只剩 ftStandalone 压缩）、POW_FT=1；
//   EDGE_NOTE_SEC/REL_SPAN_FRAC/REL_SCALE/ATK_ALL/ATTACK_FROM_VOICED/REL_AFTER/RELEASE_LEN_SAMPLES
//   全关。
// throw（JS Error → std::nullopt）：members 空 / geometryLength 非有限或 ≤0 /
// stageKind==0。
#pragma once
#include <optional>
#include <string>
#include <vector>

#include "supercharm/engine/stage_type.h"

namespace supercharm::engine {

struct ChainSamples {
  double first = 0, last = 0;
  bool hasEndExclusive = true;
  double endExclusive = 0;
  double continuousFirst = 0, continuousEndExclusive = 0;
};

struct ChainStageInput {
  double srcPhonemeIndex = 0;
  ChainSamples samples;
  bool hasVoicedSource = false;
  bool hasOriginalStage = false;
  StageType stageType = StageType::Unknown;  // originalStage.stageType
  double geometryDuration = 0;               // originalStage.geometryDuration
  bool continuesFromLeft = false, continuesToRight = false;
  bool ftFromSegment = false, ftStandalone = false;
  std::optional<std::string>
      originalNote;  // originalStage.note（addVoicedChainMember 的 note 回落）
  std::optional<std::string> note;  // stage.note
  std::optional<double> attackSeconds, releaseSeconds, noteDurationSeconds;
  double beatToSec = 1;
  double sampleRate = 16000;
  bool ftAttackNote = false;
  std::optional<double> noteEndSample, noteSpanSamples;
};

struct ChainEdgeOut {
  double geometryLength = 0;
  double continuousFirstSample = 0, continuousEndExclusiveSample = 0;
  bool hasAttackPow = false;
  double attackPow = 1;  // attack 专有（JS 1 或 null）
  bool cross = false;    // attack 专有
};

struct VoicedChainOut {
  std::vector<double> stageIndices;
  ChainSamples samples;
  double totalGeometry = 0;
  bool hasAttack = false;
  ChainEdgeOut attack;
  bool hasRelease = false;
  ChainEdgeOut release;
};

bool isVoicedChainKind(StageType stageType);

// JS throw → std::nullopt
std::optional<std::vector<VoicedChainOut>> compileVoicedChains(
    const std::vector<ChainStageInput>& stages, std::string* error = nullptr);

}  // namespace supercharm::engine
