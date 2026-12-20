// engine/pitch.h —— ④b 第 5 批：音高（offline-engine.js 5185-5432）
//
// makePitchEvaluator（闭包族）+ buildPitchTables。
// 输入 notes 有序不重叠：{midi, startSeconds, endSeconds,
// oat:{leftTransitionSeconds?, rightTransitionSeconds?}}。 curve
// 可选：{points:[{timeSeconds, midiPitch|null,
// interpolation}]}（NativeHertzAtSample 走 TryCurveMidiAt 优先）。
// 默认路径固化：PITCH_GE=关（边界样本归后一音符）、XN=2（构造窗）、W0=0.5（仅
// CONSTRUCTED 窗的 sR 单点）、
//   WSC=1、DECL_GLIDE=''、phaseIncrement=原样
//   (TWO_PI*hz)/SR、phaseAccMode=''（普通累加）、 MIDDLE_C=261.63。
// ★NaN 语义：oat 缺字段 → Math.max(0, undefined) = NaN —— leftOf/rightOf 返回
// NaN（非 0！），
//   NaN 传染使 isTransitionAt/二分比较全部判否（与 JS 逐位一致；std::fmax 会吞
//   NaN，禁用）。
// throw（JS RangeError → nullopt）：nativeHertzAtSample 的
// sampleRate<=0（buildPitchTables 传播）、
//   buildPitchTables 的 sampleCount 为负整数或超 2^53−1（Float64Array 构造
//   throw）。
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace supercharm::engine {

// JS Math.PI（字面量直取，防 M_PI 表达式差异）
constexpr double JS_PI = 3.141592653589793;
// 1e6·2π（buildPitchTables 的 wrap 阈值；advanceVocalCachePhase 另有 |phase|
// 版）
constexpr double PITCH_WRAP_THRESHOLD = 6283185.307179586;

struct PitchOat {
  bool hasLeft = false;
  double left = 0;  // 缺 → leftOf = NaN
  bool hasRight = false;
  double right = 0;
};

struct PitchNote {
  double midi = 60;
  double startSeconds = 0, endSeconds = 0;
  bool hasOat = false;
  PitchOat oat;
};

struct PitchCurvePoint {
  double timeSeconds = 0;
  bool hasMidiPitch = false;
  double midiPitch = 0;  // null → 曲线失效（fallthrough 到 note 路径）
  double interpolation = 0;  // === 1 → 阶梯（取左点）
};

class PitchEvaluator {
 public:
  PitchEvaluator() = default;
  PitchEvaluator(std::vector<PitchNote> notes,
                 std::optional<std::vector<PitchCurvePoint>> curve);

  double midiToHz(double midi) const;      // = primitives::midiToHertz
  double notePitchAtTime(double t) const;  // notePitchAt
  std::optional<double> hertzAtSample(double sample, double sampleRate)
      const;  // nativeHertzAtSample（SR<=0 → nullopt）

 private:
  std::optional<double> tryCurveMidiAt(double t) const;
  bool isTransitionAt(int64_t i, double t) const;
  int64_t findTransitionAt(double t) const;
  int64_t findNativeTransitionAt(double sample, double sampleRate) const;
  double nativeNoteHertzAtSample(double sample,
                                 double sampleRate,
                                 double t) const;
  double leftOf(
      const PitchNote& n) const;  // hasOat&&hasLeft ? max(0,left) : NaN
  double rightOf(const PitchNote& n) const;

  std::vector<PitchNote> N_;
  bool hasCurve_ = false;
  std::vector<PitchCurvePoint> pts_;
};

struct PitchTables {
  std::vector<double> phases;
  std::vector<double> fundamentalHertz;
};

// JS throw（sampleCount 负整数/超界、sampleRate<=0 传播）→ nullopt
std::optional<PitchTables> buildPitchTables(const PitchEvaluator& pitch,
                                            double sampleCount,
                                            double timelineStartSample,
                                            double sampleRate);

}  // namespace supercharm::engine
