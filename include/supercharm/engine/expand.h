// engine/expand.h —— ④b 第 7d 批：expand 族（offline-engine.js 3666-3961）
//
// expandSyllableStages：lyric → 模板 stage
// 记录（volumeEnvelope/continuesFromLeft/ToRight 派生） expandNoteStages
// ：notes × 模板 → stageRecords（assembleNoteStages 装配）
// expandNoteStagesFromBaked：pre-expanded baked core segments →
// stageRecords（TYPE_MAP 默认两条） assembleNoteStages  ：CODA_ZERO（默认开）+
// 逐 note 入列 + 跨 note 过度声带音插入（FT_SAMELYRIC 默认开）
//
// 默认路径固化（env
// 实验开关全部取默认）：CODA_ZERO=true、ZERO_BORROW=true、BORROW_RATIO=0.5、
//   DROP_CODA=关、FT_FIRST_CHANGE/FT_SAMEPITCH=关、FT_SAMELYRIC=开、FT_RULE=''（独立段判据）、
//   NO_XNOTE_FT=关、XNOTE_FT_GEO/TRANSGEO=缺省（200/100）。
// throw 语义（JS Error/TypeError → std::nullopt）：lexicon 无 pinyin / 模板无该
// pinyin / baked core 缺失 /
//   next.stages 为空时取 [0].stageType 的 TypeError。
// ★JS undefined 语义：vol 键可缺（缺 → 无 vol 键，volumeEnvelope=null）⇒
// volKeyPresent 区分；
//   startInfluencer = seg[...] || null（null 可能）。
#pragma once
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "supercharm/engine/lanes.h"  // EnvAnchor

namespace supercharm::engine {

// ---------- 模板 / 烘焙 / FT 共用的 stage 记录 ----------
struct ExpandStage {
  // 模板字段（voicebank/mandarin-stage-templates.json 逐项实证，18 键）
  std::string key, stageType;
  double geo = 0, transGeo = 0, cfGeo = 0, preVoicedGeo = 0;
  std::string placement;  // 'Core' | 'FollowingTransition'
  double idx = 0;
  std::string startKey, endKey;
  bool cfl = false, ctr = false, ift = false;
  double sct = 0.3, ect = -0.3, scf = -0.1, ecf = 0.1;
  std::optional<std::vector<EnvAnchor>> vol;
  // expandSyllableStages 派生
  std::optional<std::vector<EnvAnchor>> volumeEnvelope;  // = vol || null
  bool continuesFromLeft = false, continuesToRight = false;
  // baked 路径专用
  std::optional<std::string> startInfluencer, endInfluencer;  // || null
  double startInfluence = 0, endInfluence = 0;
  // synthesizeRow 写入（row._dictionEdgeSeconds 覆盖）
  std::optional<double> attackSeconds, releaseSeconds, noteDurationSeconds,
      beatToSec;
  // assemble 写入
  double i = 0;
  std::string note;
  bool isClearLane = false;
  bool ftStandalone = false;
  bool ftFromSegment =
      false;  // row._followingTransitions 已使能覆盖（synthesizeRow 写入）
  bool hasCodaStage = false;  // CODA_ZERO 标记（=true 才发 codaStage 键）
  // 来源（adapter 键集用）：0=模板 1=烘焙 2=FT
  int kind = 0;
};

struct StageTemplate {
  std::vector<ExpandStage> stages;
};
using StageTemplates = std::map<std::string, StageTemplate>;  // pinyin → 模板
using ExpandLexicon =
    std::map<std::string, std::vector<std::string>>;  // lyric → pinyin[]

// ---------- expandSyllableStages ----------
std::optional<std::vector<ExpandStage>> expandSyllableStages(
    const std::string& lyric,
    const StageTemplates* templates,
    const ExpandLexicon& lexicon);

// ---------- note 输入（expandNoteStages / assembleNoteStages 共用）----------
struct ExpandNoteIn {
  std::string id, lyric;
  bool hasMidi = false;
  double midi = 0;
  bool codaStage = false;
  bool putClearNotFalse = true;  // note.putClear !== false（缺省 true）
  double startSeconds = 0,
         endSeconds = 0;  // Number.isFinite 判据（缺省给 NaN 表示 undefined）
};

struct FtFlag {
  bool enabled = false;
  double duration = 0;
  bool continuesFromLeft = false, continuesToRight = false;
};
using FtFlags = std::map<std::string, FtFlag>;

struct PerNoteIn {
  ExpandNoteIn note;
  std::vector<ExpandStage> stages;
};

// ---------- expandNoteStages ----------
std::optional<std::vector<ExpandStage>> expandNoteStages(
    const std::vector<ExpandNoteIn>& notes,
    const StageTemplates& templates,
    const ExpandLexicon& lexicon,
    const FtFlags& ftFlags);

// ---------- 预展开核心段（一项）----------
struct BakedSeg {
  bool hasStartKey = false;
  std::string startKey;  // '开始音标'
  bool hasEndKey = false;
  std::string endKey;  // '结束音标'
  bool hasStageType = false;
  std::string stageType;  // '类型'
  bool hasGeo = false;
  double geo = 0;  // '持续时间'
  std::optional<double> cfGeo,
      preVoicedGeo;  // '清擦音实际长度'/'浊辅音前声带音实际长度'
  bool continues = false, toContinue = false;  // '继续'/'待续' === true
  std::optional<double> sct, scf, ect, ecf;  // 控制点（缺 → 0.3/-0.1/-0.3/0.1）
  std::optional<std::string> startInfluencer, endInfluencer;
  std::optional<double> startInfluence, endInfluence;
  std::vector<EnvAnchor> vol;  // pre-expanded volume envelope（缺 → 空）
};

struct BakedNote {
  std::vector<BakedSeg> core;
};
using BakedMap = std::map<std::string, BakedNote>;

// ---------- expandNoteStagesFromBaked ----------
std::optional<std::vector<ExpandStage>> expandNoteStagesFromBaked(
    const std::vector<ExpandNoteIn>& notes,
    const BakedMap& baked,
    const FtFlags& ftFlags);

// ---------- assembleNoteStages（perNote 会被原地改动，输出为平铺 stage
// 列表）----------
std::optional<std::vector<ExpandStage>> assembleNoteStages(
    std::vector<PerNoteIn>& perNote, const FtFlags& ftFlags);

}  // namespace supercharm::engine
