// engine/stagelayout.h —— ④b 第 4e 批：buildStageLayout（offline-engine.js
// 1946-2393）
//
// 布局主循环：notes × stages → 每 stage 的
// {contFirst,contEnd,samples,lanes,...}。
// 默认路径固化：ONSET_PIN=关、CODA_POOL='core'（CODA_ZERO=开、MAX=0
// 不限）、SIBILANT_EXT=关、
//   POOL_AFTER_CF=开、FT_HALF_NOTE=开、CODA_TERMINATE=开、REST_SRC_TAIL=关、CF_ANCHOR_END=关。
// throw 语义（JS RangeError/TypeError → std::nullopt）：resolveBoundary 内
// mapAbsoluteSeconds 非有限、
//   sourceLanes/applyOriginalEnvelopePlans 的 scaleExtent throw、roundOriginal
//   越界。
// ★JS 语义注意：s.startS == null → null*SR = 0（不是 NaN；undefined 才是
// NaN——harness 用例域
//   统一显式给 startS/endS（number 或 null），C++ 缺失按 0 处理）。
#pragma once
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "supercharm/engine/lanes.h"  // StagePlanItem / EnvAnchor / EnvSpec

namespace supercharm::engine {

// ---------- 输入：note ----------
struct LayoutNoteInput {
  std::string id;
  double first = 0, end = 0;
  bool hasStartS = false;
  double startS = 0;  // null → false
  bool hasEndS = false;
  double endS = 0;
  bool putClearInPreviousNote = false;  // === true
  // pinnedAutonomousNoteIds 消费的字段（PINNED_AUTONOMOUS_ORIGIN=2 /
  // PINNED_TIMING_MODE=1）
  bool hasAcousticStageOrigin = false;
  double acousticStageOrigin = 0;
  bool hasOriginalAcousticStageCount = false;
  double originalAcousticStageCount = 0;
  bool hasOriginalAcousticStagesArray = false;
  double originalAcousticStagesLength = 0;
  std::vector<std::optional<double>>
      phonemeTimingModes;  // 每音素 timingMode（1=Pinned）
};

// ---------- 输入：stage ----------
struct LayoutStageInput {
  double i = 0;
  bool hasNote = false;
  std::string note;
  bool hasStageType = false;
  std::string stageType;
  bool hasSymbol = false;
  std::string symbol;
  bool hasKey = false;
  std::string key;
  double geo = 0;  // 真实域 >0（unit=(contEnd-contFirst)/geo 要有限）
  double transGeo = 0;
  bool hasPlacementNum = false;
  double placementNum = 0;  // 数字型（1 = FollowingTransition）
  bool hasPlacementStr = false;
  std::string placementStr;  // 'FollowingTransition' 字符串型
  double indexInPlacement = 0;
  bool isClearLane = false;
  bool hasStartS = false;
  double startS = 0;
  bool hasEndS = false;
  double endS = 0;
  bool codaStage = false;              // === true
  bool baked = false;                  // === true
  bool isFollowingTransition = false;  // === true
  bool hasPairedSpanKind = false;
  std::string pairedSpanKind;
  bool hasCfGeo = false;
  double cfGeo = 0;
  bool hasPreVoicedGeo = false;
  double preVoicedGeo = 0;
  bool usesResolvedClearExtent = false;
  bool continuesFromLeft = false;  // continuation flag from the request (passed
                                   // through, not read by buildStageLayout)
  bool continuesToRight = false;
  std::vector<EnvAnchor> volumeEnvelope;  // null → 空
  // ---- 批4h：buildPlan 专用字段（buildStageLayout 不读，仅供 buildPlan
  // 消费）----
  std::optional<std::string> startKey, endKey;
  std::optional<std::string> startInfluencer, endInfluencer;
  std::optional<double> startInfluence, endInfluence;
  std::optional<double> startControlTime, endControlTime;  // 长名（优先）
  std::optional<double> startControlFrequency,
      endControlFrequency;                   // 长名（优先）
  std::optional<double> sct, ect, scf, ecf;  // short-name fallback aliases
  std::optional<double> attackSeconds, releaseSeconds, noteDurationSeconds;
  std::optional<double> beatToSec;
  bool ftFromSegment = false;  // === true
  bool ftStandalone = false;   // === true
};

// ---------- 输出（JS out.push 19 键 + voicedLane/cfLane）----------
struct LayoutOutItem {
  double i = 0;
  std::string note;  // 空 = null
  bool hasNoteEnd = false;
  double noteEnd = 0;
  double contFirst = 0, contEnd = 0;
  bool hasSplitCont = false;
  double splitCont = 0;
  double first = 0, endEx = 0, unit = 0;
  bool fallback = false, resolvedClear = false;
  Span samples;
  bool hasVoicedSamples = false;
  Span voicedSamples;
  bool hasCfSamples = false;
  Span cfSamples;
  bool hasVoicedEnvelope = false;
  EnvSpec voicedEnvelope;
  bool hasCfEnvelope = false;
  EnvSpec cfEnvelope;
  std::string
      stageType;  // 空 = null（JS undefined 键值 → compare 与 null 等价）
  bool hasVoicedLane = false;
  double voicedLaneFirst = 0, voicedLaneEndEx = 0;
  bool hasCfLane = false;
  double cfLaneFirst = 0, cfLaneEndEx = 0;
};

std::optional<std::vector<LayoutOutItem>> buildStageLayout(
    const std::vector<LayoutNoteInput>& notes,
    const std::vector<LayoutStageInput>& stages,
    double sampleRate);

}  // namespace supercharm::engine
