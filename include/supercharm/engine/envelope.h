// engine/envelope.h —— ④b 第 2 批：包络 / 归一化族（§6.1 / §6.2）
//
// 来源：offline-engine.js 575-837
// 行（findExtrema…clearFricativeNormalizeActiveRuns）。
// 默认路径固化：normExtR=2；ALLSING_NORM_ENERGY 关（voicedNormalizeRun 不调
// holdPeriodEnergy， voicedNormalizeActiveRuns 的 energyHold=false）；CF
// passes=4/alpha=1/minBlocks=0/normGain=1。
// 探针钩子（global.__ALLSING_NORM_RUNS/__ALLSING_NORMENV/__ALLSING_CF_RUNS）是诊断专用，不进发行形态。
// 本族全部为 +−*/ 与 sqrt（IEEE 精确舍入），预期与 Node oracle 逐位一致。
#pragma once
#include <cstdint>
#include <optional>
#include <vector>

namespace supercharm::engine {

struct Extremum {
  double sample;  // number（JS 里存 number，整数值域）
  double value;
};

// VoicedPeriodicEnvelopeNormalizer.findExtrema —— 周期窗扫描极值点（首达严格
// >/<）
std::vector<Extremum> findExtrema(const double* source,
                                  size_t len,
                                  const double* f0,
                                  bool findMaximum);

// 极值平滑（默认半径 normExtR=2）
void smoothExtrema(std::vector<Extremum>& extrema, int radius = 2);

// 数组就地平滑（buildEnvelope 末段用 maxRadius=7）
void smoothInPlace(double* values, size_t len, int maxRadius);

// BuildEnvelope —— 极值 <3 返回 nullopt（JS null）
std::optional<std::vector<double>> buildEnvelope(const double* source,
                                                 size_t len,
                                                 const double* f0,
                                                 bool findMaximum);

// mapSample：峰值钉 [−2/3, 4/3]（lower==upper → 0）
double mapSample(double s, double lower, double upper);

// holdPeriodEnergy（ALLSING_NORM_ENERGY=1/att 才被调；CRISE 默认 1.10）
void holdPeriodEnergy(double* source,
                      size_t len,
                      const double* f0,
                      bool oneSided);

// voicedNormalizeRun：就地归一化（energyHold=false 默认链 = 仅 mapSample）
void voicedNormalizeRun(double* source,
                        size_t len,
                        const double* f0,
                        bool energyHold = false,
                        bool oneSided = false);

// voicedNormalizeActiveRuns：control!=0 的连续 run
// 各自归一化；breaks=全局索引断点集合（可空）
void voicedNormalizeActiveRuns(std::vector<double>& source,
                               std::vector<double>& f0,
                               const std::vector<double>& control,
                               const std::vector<int64_t>* breaks = nullptr);

// §6.2 ClearFricativeNormalizer：20 样本块峰值 → 4 趟半径 12 平滑 → 前中后
// 1/peak 线性插值缩放
void clearFricativeNormalizeRun(double* source,
                                size_t len,
                                size_t firstSample,
                                size_t sampleCount);
void clearFricativeNormalizeActiveRuns(std::vector<double>& source,
                                       const std::vector<double>& control);

}  // namespace supercharm::engine
