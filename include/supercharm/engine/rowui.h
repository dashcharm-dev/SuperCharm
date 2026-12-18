// engine/rowui.h —— ④b 第 8c 批：编排层入口/出口（offline-ui.js
// notesFromRow/composeReady）
//
// notesFromRow：行对象（web/_446.js 工程 JSON：_1164 音符数组/_1159
// 清擦音前置/_coda）→ scoreNotes composeReady：五通道 + hash + index → Ready
// payload 字节流（R3512 线格式：wStr=4B BE len + 每 char
//   4B BE UTF-16 code unit；wF64s=4B BE count + count×f64 LE；mod/bml/bdr 空或
//   null → w32(0)）
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "supercharm/engine/json.h"

namespace supercharm::engine {

// notesFromRow 输出（JS
// {id,lyric,midi,startSeconds,endSeconds,oat{left,right},putClearInPreviousNote,codaStage}）
struct RowScoreNote {
  std::string id, lyric;
  double midi = 60, startSeconds = 0, endSeconds = 0;
  double oatLeft = 0, oatRight = 0;
  bool putClearInPreviousNote = false;
  bool codaStage = false;
};

struct RowNotesResult {
  std::vector<RowScoreNote> notes;
  std::vector<RowScoreNote> pitchNotes;
  double totalSeconds = 0;
};

// row：行 JSON（_1164 数组；_1159 === true → 全部 note putClearInPreviousNote）
std::optional<RowNotesResult> notesFromRow(const Jv& row);

// composeReady 通道（null 或空数组 → w32(0)；hasIndex=false → 写 0）
struct ReadyChannels {
  std::vector<double> mainVocal;
  std::vector<std::vector<double>> timbres;
  std::string hash;
  bool hasIndex = false;
  double index = 0;
  std::vector<double> mod, beatMelody, beatDrum;
};

std::optional<std::vector<uint8_t>> composeReady(const ReadyChannels& ch);

// ---- 批8e：Ready 重排（engine-bridge.cjs reLayoutReadyForUi）----
// R4163：main 全零 + slot0 承载 + 未用槽 count=0；extras[c-1] 填
// slot1+（c≥1）；
//   audio = (main 峰>0 且 slot0 峰=0) ? main : slot0（tims[0] 空数组 → null）；
//   mod/bml/bdr 原长度全零重写（wF64s 恒写长度）；cmd/hash 的 UTF-16 code units
//   原样回放。
// payload 截断/字段越界（真实链不产生）→ nullopt。
std::optional<std::vector<uint8_t>> reLayoutReadyForUi(
    const std::vector<uint8_t>& payload,
    const std::vector<std::vector<double>>& extraSlots);

// 槽位对齐版：base 音频放到 baseSlot，slotAudios[i] 直接对应槽 i（空数组 =
// 等长全零）。
std::optional<std::vector<uint8_t>> reLayoutReadyForUiSlots(
    const std::vector<uint8_t>& payload,
    int baseSlot,
    const std::vector<std::vector<double>>& slotAudios);

}  // namespace supercharm::engine
