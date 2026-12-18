// engine/foundation.h —— ④b 第 4g 批：FoundationPhone
// 求值机器（offline-engine.js 2540-2648）
//
// plan 的 startSlots/endSlots 来源链：
//   phoneJson → readFoundationPhone（6 probe × 5 role 加权均 →
//   parseFoundationRecord → 11 槽）
//             → evaluateFoundationPhone（宽度轴 × 高次轴 combine）→ 11 槽
//             [amp,lower,upper,0,0,flag] → foundationStageSlots（只取
//             [amp,lower,upper]，null 继承）
// 内部槽 = [amp, lower, upper, 0, 0, flag]（6 元素，[3][4] 恒 0）；null =
// 继承。 throw（JS Error/RangeError →
// std::nullopt）：fw<0.75、hof∉[-1,1]、probe 形状错、记录过短/尾值、非有限值。
#pragma once
#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace supercharm::engine {

using FSlot =
    std::optional<std::array<double, 6>>;  // [amp,lower,upper,0,0,flag]

// 6 个 probe 名的原始数组（各 probe：可选，nullopt = 非 Array；数组元素按
// probe[r][i] 取）
struct FoundationProbes {
  std::optional<std::vector<std::vector<double>>>
      probe[6];  // 顺序 = FOUNDATION_PROBE_NAMES
};

struct FoundationPhone {
  std::vector<FSlot> base, narrow, wide, far_wide, negative_high, high;
};

struct PhoneRecord {
  double codepoint = 0;
  std::vector<FSlot> slots;  // 11 槽
};

// 求值子函数（供独立对拍）
std::optional<std::vector<FSlot>> interpolatePhoneFormants(
    const std::vector<FSlot>& left, const std::vector<FSlot>& right, double t);
std::optional<std::vector<FSlot>> phoneWidthAxis(const FoundationPhone& phone,
                                                 double formantWidth);
std::optional<std::vector<FSlot>> phoneHighAxis(const FoundationPhone& phone,
                                                double highFormantShift);
std::optional<std::vector<FSlot>> combinePhoneAxes(
    const std::vector<FSlot>& base,
    const std::vector<FSlot>& width,
    const std::vector<FSlot>& high);
std::optional<std::vector<FSlot>> evaluateFoundationPhone(
    const FoundationPhone& phone, double formantWidth, double highFormantShift);

// 读表子函数
std::optional<std::vector<double>> readFoundationProbe(
    const std::optional<std::vector<std::vector<double>>>& probe,
    const char* probeName);
std::optional<PhoneRecord> parseFoundationRecord(
    const std::vector<double>& values);
std::optional<FoundationPhone> readFoundationPhone(
    const FoundationProbes& probes);

// 端到端：phoneJson → 11 槽 [amp,lower,upper] | null
std::optional<std::vector<FSlot>> foundationStageSlots(
    const FoundationProbes& probes,
    double formantWidth,
    double highFormantShift);

// probe 名表（供 adapter）
extern const char* const FOUNDATION_PROBE_NAMES[6];

}  // namespace supercharm::engine
