// engine/rowmapper.h —— ④b 第 8e 批：工程 JSON 行 → engineRow（row-mapper.js
// 权威映射器移植）
//
// projectRowToEngineRow(rowJson, project) → engineRow Jv（键集与 row-mapper.js
// 完全一致：
//   _1159/_cfRelativeGain/_1164/_beatToSec/_dictionEdgeSeconds/_bakedStages/_notePhonemes/
//   _followingTransitions/_coreContinuation/_techniques/_voiceSlots/_timbreFilter/_voiceName/
//   _instrumental/_midiProgram/_midiPrograms）——synthesizeRow(const Jv&)
//   直接消费。
// projectToneToVoiceSlots(project) → 五槽 Jv（音色[0]；桥接层在 engineRow 无
// _voiceSlots 时用）。
//
// 关键语义（与 JS 逐条对齐）：
//   ★时长单位是**拍**——秒 = 拍 × 60 ÷ 每分钟拍数（bpm 缺省 120）；
//   ★简化格式行（任一音符缺 音节发音 对象）→ 休止音符从时间轴整体剔除；
//   ★吐字边沿缺省 0.09375 拍（DEFAULT_EDGE）；技巧字段缺省 0（num2）；
//   ★继续/待续 取「普通声带音」段的旗标（找不到才回落 segs[0]）；
//   ★bakedStages 空数组仍是 {core:[]}（truthy；useBaked 在 synthesizeRow 内判
//   length>0）； ★_voiceSlots 需五数值字段全有限才发（否则 null
//   交给上层兜底）； ★_timbreFilter：滤波跟随频率=true →
//   {harmonic,points,length}；否则 1000 带数组 1+evalCurve。 Number(x)||0 /
//   String(x||'') / trim / ✾\d+$ 乐器解析等 JS 语义按源实现。
#pragma once
#include <optional>
#include <string>

#include "supercharm/engine/json.h"

namespace supercharm::engine {

// rowJson/project：工程 JSON 的行对象 / 工程根对象。返回 engineRow Jv（OBJ）。
std::optional<Jv> projectRowToEngineRow(const Jv& rowJson, const Jv& project);

// project['音色'][0] → 五槽（null 当工程无音色）
std::optional<Jv> projectToneToVoiceSlots(const Jv& project);

}  // namespace supercharm::engine
