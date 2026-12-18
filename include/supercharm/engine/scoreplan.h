// engine/scoreplan.h —— ④b 第 7a 批：buildScorePlan
// 的直接依赖（offline-engine.js 3300-3358 / 3562-3665）
//
// onset 族：stageSpanKind / isVoicedOnsetType / SPAN_ONSET_TYPES /
// onsetSubGeometries / onsetCfRatios spec 族：SPEC_ROLE_CODE /
// createAutomaticSpecs / buildSpecTable / splitIpaSymbols /
// specFromPhonemeFields
//
// 默认路径固化：VOICED_ONSET_SPAN=true（env '0' 才关）。
// ★JS undefined 语义：r.geo / g2p.symbolNatural[sym] / syl.roles[i] 缺失 →
// std::optional（输出 null，
//   对拍按 undefined==null 归一）；lexicon/g2p 缺项 → JS throw →
//   std::nullopt（adapter 输出 {__err}）。
#pragma once
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "supercharm/engine/buildplan.h"
#include "supercharm/engine/stagelayout.h"

namespace supercharm::engine {

// ---------- onset 族 ----------
struct StageRecIn {  // buildScorePlan/onset 族消费的子集
  std::string
      note;  // 键（域收敛：恒字符串；JS r.note undefined 时键为 'undefined'）
  std::optional<std::string> stageType;
  bool isFollowingTransition = false;
  std::optional<double> geo;
  std::optional<double> cfGeo;
};

bool isVoicedOnsetType(const std::optional<std::string>& stageType);
std::string stageSpanKind(const std::optional<std::string>&
                              stageType);  // "transition"|"onset"|"core"

// {note: [geo...]}（VOICED_ONSET_SPAN=true：音符首段为浊辅音时也收作 onset
// 成员）
std::map<std::string, std::vector<std::optional<double>>> onsetSubGeometries(
    const std::vector<StageRecIn>& recs);
// {note: [cfGeo/geo ratio...]}（与 onsetSubGeometries 同序；无 leadingVoiced
// 分支）
std::map<std::string, std::vector<double>> onsetCfRatios(
    const std::vector<StageRecIn>& recs);

// ---------- spec 族 ----------
struct SpecEntry {
  std::string sym;
  std::optional<std::string>
      roleName;  // 'Onset'|'Nucleus'|'Coda'（syl.roles[i] 可能缺）
  std::optional<std::string> role;  // 'O'|'N'|'C'（SPEC_ROLE_CODE[roleName]）
  std::optional<double> natural;  // g2p.symbolNatural[sym]（缺 → undefined）
  std::optional<double> stretch;
};

struct G2pSyllable {
  std::vector<std::string> syms;
  std::vector<std::optional<std::string>>
      roles;  // 与 syms 同长（缺 → undefined）
};

struct G2p {
  std::map<std::string, G2pSyllable>
      syllables;  // pinyin → syllable（缺 = JS throw）
  std::map<std::string, double> symbolNatural;
  std::map<std::string, double> symbolStretch;
};

using Lexicon =
    std::map<std::string, std::vector<std::string>>;  // lyric → pinyins

struct PhonemeFields {  // fieldByLyric 值（row-mapper 的角色字段）
  std::optional<std::string> o, nuc, c, la, ra;
};

// throw 语义：lexicon 无 pinyin / g2p 无 syllable → nullopt
std::optional<std::vector<SpecEntry>> createAutomaticSpecs(
    const std::string& lyric, const G2p& g2p, const Lexicon& lexicon);

// JS try/catch：createAutomaticSpecs 失败且有 field 覆盖 →
// specFromPhonemeFields；否则整表 throw → nullopt
std::optional<std::map<std::string, std::vector<SpecEntry>>> buildSpecTable(
    const std::vector<std::string>& lyrics,
    const G2p& g2p,
    const Lexicon& lexicon,
    const std::map<std::string, PhonemeFields>* fieldByLyric);

// 贪心最长匹配（字母表 = g2p.symbolNatural 键 +
// IPA_EXTRA_SYMBOLS，按长度降序稳定排序）
std::vector<std::string> splitIpaSymbols(const std::optional<std::string>& str,
                                         const G2p& g2p);

// {o,nuc,c,la,ra} → spec[]（role O/N/C；coda = c+ra 合成一段，natural 累加 /
// stretch 取 max）
std::vector<SpecEntry> specFromPhonemeFields(const PhonemeFields& f,
                                             const G2p& g2p);

// ---------- expander 几何族（offline-engine.js 4386-4468，EXPANDER_GEO IL
// 字面常量）---------- 未知 stageType → null（std::nullopt）
struct ExpanderOpts {
  bool wordInitial = false;
  std::optional<double> prevBurstGeo;  // 缺 → G.nucleus
  bool aspirated = false;
};

std::optional<double> expanderStageGeometry(const std::string& ipa,
                                            const std::string& stageType,
                                            const ExpanderOpts& opts);
// 爆破清音/清摩擦音 之外 → null
std::optional<double> expanderClearGeometry(const std::string& ipa,
                                            const std::string& stageType,
                                            double geometry,
                                            const std::string& vowelIpa,
                                            const ExpanderOpts& opts);

// ---------- mapGeometry（3962-3969：几何坐标 → 采样坐标，连续量）----------
struct GeometryMap {
  double continuousFirstSample = 0;
  double continuousEndExclusiveSample = 0;
};
GeometryMap mapGeometry(double sourceFirst,
                        double sourceEndExclusive,
                        double totalGeometry,
                        double geometryStart,
                        double geometryEnd);

// ---------- buildPhonemeSeconds（offline-engine.js 4469-5088，62.738
// 秒域模型）---------- env
// 实验开关全部按默认路径固化（GEO_SHARE/ONSET_SPLIT/PLACE_PLOSIVE/RESERVE_CLEAR/CODA_NOSPACE/
//   GAP_MODE='2'/CLAMP_BORROW/EARLY_ON
//   转默认开；VOICED_NAT/ONSET_CAP_BAKED/CODA_GEO/RESERVE_CF_RATIO/
//   CAP_BAKED=1/RESERVE_ZERO/FRIC_ONLY/PLACE_CF/CF_EXT 转默认关）。
struct PhonemeSpan {            // （与 planning.h 的布局 Span 区分）
  std::string note, kind, sym;  // sym 仅 onset/core/coda
  double start = 0, end = 0;
  bool hasSub = false;    // 仅 transition
  std::string sub;        // 'internal' | 'boundary'
  bool reserved = false;  // 仅 coda
};

struct NoteIn {
  std::string id, lyric;
  double startSeconds = 0, endSeconds = 0;
  std::optional<double> earlyEndSeconds;  // 缺 → 非有限 → 0
};

struct LastStageInfo {
  std::string stageType, endKey;
};

struct BuildPhonemeOpts {
  double sampleRate = 16000;
  std::optional<double> limitSeconds;                // 缺 → 0.09375
  std::optional<double> coreGeometry;                // 缺 → 1000
  std::optional<double> internalTransitionGeometry;  // 缺 → 100
  std::map<std::string, std::vector<std::optional<double>>>
      onsetSubGeos;  // 缺 → [1]
  // mainVoicedGeometry：空 → 2*CORE
  std::function<double(const std::string& noteId)> mainVoicedGeometry;
  std::map<std::string, double> noteGeoById;
  std::map<std::string, std::vector<std::string>> onsetTypeById;
  std::map<std::string, bool> bakedById;
  std::map<std::string, double> codaGeoById;
  std::map<std::string, LastStageInfo> lastStageById;
  std::map<std::string, double> nucleusOverride;
  std::map<std::string, std::vector<double>> onsetCfRatios;
  std::map<std::string, bool> codaPrevIsCoreById;
};

// spans（note/kind/sym/sub/start/end/reserved；JS undefined 值 → Jv::nil()）
std::vector<PhonemeSpan> buildPhonemeSeconds(
    const std::vector<NoteIn>& notes,
    const std::map<std::string, std::vector<SpecEntry>>& specTable,
    const BuildPhonemeOpts& opts);

// ---------- buildScorePlan（offline-engine.js 3359-3565，62.763
// 泛化版）----------
struct ScoreNoteIn {
  std::string id, lyric;
  double startSeconds = 0, endSeconds = 0;
  bool putClearInPreviousNote = false;
  std::optional<double>
      earlyEndSeconds;  // dictionEdgeSeconds.earlyEnd（缺 → 非有限 → 0）
};

struct ScorePlanOptions {
  double sampleRate = 16000;
  std::vector<ScoreNoteIn> scoreNotes;
  std::vector<LayoutStageInput> stageRecords;
  std::map<std::string, std::vector<SpecEntry>> specTable;
  std::map<std::string, double> nucleusOverride;
  std::optional<double> limitSeconds, coreGeometry, internalTransitionGeometry;
  // buildPlan 透传
  std::optional<double> total;
  double formantWidth = 2;
  std::optional<double> highFormantShift, referenceHeight, height;
  std::map<std::string, FoundationProbes> foundationPhones;
  bool hasCfEnvelopes = false;
  std::vector<std::optional<EnvSpec>> cfEnvelopes;
};

struct ScorePlanResult {
  std::optional<BuildPlanResult> plan;  // nullopt → JS throw
  std::vector<PhonemeSpan> scoreSpans;
  std::vector<LayoutStageInput>
      stageRecords;  // 回填后（诊断字段 plan.stageRecords）
  std::vector<std::string> secondsWritebackWarnings;
};

std::optional<ScorePlanResult> buildScorePlan(const ScorePlanOptions& o);

}  // namespace supercharm::engine
