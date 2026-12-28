// engine/buildplan.h —— ④b 第 4h 批：buildPlan 本体（offline-engine.js
// 2678-3307）
//
// 输入：{ sampleRate, total, formantWidth(controls), highFormantShift(-0.2),
// referenceHeight(178),
//   height(150), notes, stages, foundationPhones(key→phoneJson), cfEnvelopes? }
// 输出：{ sampleRate, total, stages(每项 ~35 键), chains =
// compileVoicedChains(chainInput) }。
// 默认路径固化：FT_SLOT_AMP/FT_FW/FT_HOF/SLOT_OVR/SLOT_IDX_OVR/SLOT_SYNTH/SLOT_ENDAMP/
//   FT_MORPH_LEFT/ATTACK_LEN_SAMPLES/REST_SRC_TAIL
//   全关；FT_SPLIT_LEFT/NS_INFLUENCE/POOL_AFTER_CF
//   （布局内）/ONSET_GAP_MODEL=2（布局后 GAP
//   修正）/FT_CHAIN_SPLIT/ATTACK_FT_125(×mul=r/2+1)/ FT_LEFT_RELEASE
//   预算/ftEndTail/ATTACK_CROSS（链内）全开（默认值）。
// ★透传字段（controls/nativeTimbreFilter/vocalMatrix/cfMatrix）不进引擎——adapter
// 层从输入 Jv
//   原样拷贝到输出（引擎只读 controls.formantWidth，由 opts.formantWidth
//   显式传入）。
// throw（JS → std::nullopt）：phoneOf 缺 key（Foundation has no
// phone）、foundationStageSlots/
//   buildStageLayout/compileVoicedChains 内部 throw。
#pragma once
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "supercharm/engine/foundation.h"
#include "supercharm/engine/stagelayout.h"
#include "supercharm/engine/voicedchain.h"

namespace supercharm::engine {

using PlanSlots = std::vector<FSlot>;  // 11 槽 [amp,lower,upper] | null

struct BuildPlanOptions {
  double sampleRate = 16000;
  std::optional<double> total;
  double formantWidth = 2;                 // controls.formantWidth
  std::optional<double> highFormantShift;  // 缺省 -0.2
  std::optional<double> referenceHeight;   // 缺省 178
  std::optional<double> height;            // 缺省 150
  std::vector<LayoutNoteInput> notes;
  std::vector<LayoutStageInput> stages;
  std::map<std::string, FoundationProbes>
      foundationPhones;  // key → phoneJson（Map|Obj 归一）
  // cfEnvelopes：可选数组（缺省 = null）
  bool hasCfEnvelopes = false;
  std::vector<std::optional<EnvSpec>> cfEnvelopes;
};

struct PlanStageOut {
  double i = 0;
  std::optional<std::string> key;  // JS key: src.key（可 undefined）
  std::optional<std::string> endKey;
  StageType stageType = StageType::Unknown;
  double sidx = 0;
  bool useEnd = false;
  double stageFirst = 0, stageEndEx = 0;  // stage: [L.first, L.endEx]
  double lFirst = 0, lEndEx = 0;          // l: 同 stage
  double contFirst = 0, contEnd = 0;
  double uFirst = 0, uEndEx = 0;  // laneWindow（voiced||cf||[first,endEx]）
  bool hasVoicedLane = false;
  double voicedLaneFirst = 0, voicedLaneEndEx = 0;
  bool hasCfLane = false;
  double cfLaneFirst = 0, cfLaneEndEx = 0;
  double tractScale = 1;
  // morph（4 控制量默认 0.3/-0.3/-0.1/0.1，短名 sct/ect/scf/ecf 回落）
  double startControlTime = 0.3, endControlTime = -0.3,
         startControlFrequency = -0.1, endControlFrequency = 0.1;
  bool selfLoop = true;
  PlanSlots startSlots, endSlots;
  bool hasNoteEndEx = false;
  double noteEndEx = 0;  // noteEndOf.get(note) ?? L.endEx
  bool hasLeftSlots = false;
  PlanSlots leftSlots;  // = prevEndSlots（上一 stage 的 endSlots）
  bool hasSplitSample = false;
  double splitSample = 0;
  bool originalStage = true;
  bool ftFromSegment = false, ftStandalone = false;
  std::string note;  // 空 = null
  bool afterPlatform = false;
  double srcPhonemeIndex = 0;
  Span samples;  // {first, last:endEx-1, endEx}
  std::optional<Span> voicedSamples, cfSamples;
  double cfGeo = 0;  // src.cfGeo != null ? : 0
  bool hasCfEnvelope = false;
  EnvSpec cfEnvelope;
  std::vector<EnvAnchor> volumeEnvelope;
  // 布局后预算块写入
  bool hasFtLeftReleaseSamples = false;
  double ftLeftReleaseSamples = 0;
  bool hasFtEndTail = false;
  double ftEndTail = 0;
};

struct BuildPlanResult {
  double sampleRate = 16000;
  std::optional<double> total;
  std::vector<PlanStageOut> stages;
  std::vector<VoicedChainOut> chains;
};

std::optional<BuildPlanResult> buildPlan(const BuildPlanOptions& opts);
std::optional<BuildPlanResult> buildPlan(
    const BuildPlanOptions& opts,
    const std::map<std::string, FoundationProbes>& phones,
    std::string* error);

}  // namespace supercharm::engine
