// engine/primitives.h —— ④b 引擎 C++ 移植·第 1 批（纯数学原语）
//
// 来源：E:\code\AllSing\runtime\offline-engine.js（参考引擎，位级对齐）
// 原则：函数名与 JS
// 保持一致，数值语义逐条对齐（见下）；只移植默认路径（env
// 实验开关在发行形态固化）。
//
// JS→C++ 数值语义映射表（移植任何函数前必读）：
//   JS double            → C++ double（同一 IEEE754 binary64）
//   Math.round(x)        → std::round(x)（同为 half-away-from-zero）
//   roundHalfAway(x)     → x<0 ? -std::round(-x) : std::round(x)（JS
//   Math.round(-0.5) = -0 的镜像写法） Math.trunc           → std::trunc
//   Math.floor           → std::floor
//   Math.ceil            → std::ceil
//   `x | 0`              → (int32 truncation)
//   Math.fround(x)       → (double)(float)x
//   Math.pow(a,b)        → std::pow(a,b)  ★V8 的 pow 与 CRT 有 1ulp
//   级差异，对拍见 engine-diff 阈值 Math.cos             → std::cos ★同上
//   Number.isFinite      → std::isfinite
//   x < 0 ? 0 : x > 1 ? 1 : x （clamp 手写，保 NaN 传播：NaN 时返回 NaN）
//
// 环境开关（JS 侧 process.env 实验）在 C++ 侧不实现，取**默认值**：
//   ALLSING_EW_UNCLAMP 默认关 → extraWidth 保留 clamp
//   ALLSING_EW_FLOOR_HI 默认关 → addInterval 上边缘用 roundHalfAway
//   ALLSING_AMP_MORPH_POW 默认 1 → slotFields 幅度插值分数 = morph
#pragma once
#include <cstddef>
#include <optional>
#include <vector>

namespace supercharm::engine {

// ---------- 基础常量 ----------
// JS: const TWO_PI = 6.283185307179586;（字面量直取，避免 M_PI*2 的表达式差异）
constexpr double TWO_PI = 6.283185307179586;

// ---------- 基础标量 ----------
double clamp(double v, double lo, double hi);
double roundHalfAway(double x);
double nativeRound(double x);  // Math.Round(v, AwayFromZero)，与 roundHalfAway
                               // 同义（分名保源文件可读性）
double nativeClamp01(double v);
int toInt32(double x);  // `x | 0`

double extraWidth(double formantWidth);   // clamp((fw-2)/3, 0, 1)
double edgeWidthHz(double formantWidth);  // 195 + 1005 * extraWidth(fw)
constexpr double frequencyGridHz(int i) {
  return 8 * (static_cast<double>(i) + 0.5);
}
double edgeWindow(int k);               // cos(PI*k/50000)
double frequencyToBandIndex(double f);  // roundHalfAway(f/8 - 0.5)
double mapInteger(double o0, double o1, double i0, double i1, double v);

// ---------- §4.2 AddInterval ----------
// weights 视为 1000 带权重表；越界 j 按 JS 数组扩容语义补 0
// 后写入（调用方一般传 1000 长）。 fixedLength=true：模拟 Float64Array
// 越界写静默丢弃（render 的 bwV 语义，长度不扩容）。
void addInterval(std::vector<double>& weights,
                 double amp,
                 double lowerHz,
                 double upperHz,
                 double scale,
                 double formantWidth,
                 bool fixedLength = false,
                 int* touched_lo = nullptr,
                 int* touched_hi = nullptr);

// ---------- §4.1 morph / 槽字段 ----------
double cubicUnit(double c1, double c2, double t);

struct Slot3 {
  double amp, lo, hi;
};
// sa/sb 为 null 时对应 optional 为空（对应 JS 的 null）。返回 nullopt 时对应 JS
// 返回 null。
std::optional<Slot3> slotFields(const std::optional<Slot3>& sa,
                                const std::optional<Slot3>& sb,
                                double morph);

// ---------- §4.3 音色滤波 ----------
double sampleNativeTimbreFilter(const std::vector<double>& gains,
                                double bandCoordinate);

struct FilterCurvePoint {
  double startX, peakX, endX;
  double leftSharp, rightSharp;
  double peak;
  bool increase;
};
double evalFilterCurvePoint(const FilterCurvePoint& p, double x);
double evalFilterCurve(const std::vector<FilterCurvePoint>& points, double x);

// ---------- §6.1 周期网格 ----------
// roundedPeriod(f0, scale)：!(f0>0) 或非有限 → 0；v=(16000/f0)*scale；非有限或
// ≥2147483647 → 0； 否则 trunc(v+0.5)。注意 f0<=0 用 `!(f0 > 0)` 判（NaN 也走
// 0）。
double roundedPeriod(double f0, double scale);

// ---------- §1.4d 2D 三次贝塞尔 ----------
void cubicCurvePoint(double sx,
                     double sy,
                     double c1x,
                     double c1y,
                     double c2x,
                     double c2y,
                     double ex,
                     double ey,
                     double t,
                     double out[2]);

// ---------- §7 音高 ----------
extern double PITCH_MIDDLE_C_HERTZ;  // 默认 261.63（NativeMiddleCHertz）
double midiToHertz(double midi);

}  // namespace supercharm::engine
