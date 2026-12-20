// engine/pitch.cpp —— ④b 第 5 批：音高（offline-engine.js 5185-5432 逐行对齐）
#include "supercharm/engine/pitch.h"

#include <cmath>
#include <cstdint>
#include <limits>

#include "supercharm/engine/primitives.h"

namespace supercharm::engine {
namespace {

const double NAN_D = std::numeric_limits<double>::quiet_NaN();

bool isFtCurveAt(const PitchCurvePoint& p) { return p.interpolation == 1; }

}  // namespace

PitchEvaluator::PitchEvaluator(
    std::vector<PitchNote> notes,
    std::optional<std::vector<PitchCurvePoint>> curve)
    : N_(std::move(notes)) {
  if (curve.has_value()) {
    hasCurve_ = !curve->empty();
    pts_ = std::move(*curve);
  }
}

double PitchEvaluator::midiToHz(double midi) const { return midiToHertz(midi); }

// leftOf/rightOf：JS 为 Math.max(0, oat.x) —— oat 缺字段 → NaN（传染，禁用
// fmax）
double PitchEvaluator::leftOf(const PitchNote& n) const {
  if (!n.hasOat || !n.oat.hasLeft) return NAN_D;
  return n.oat.left < 0
             ? 0.0
             : n.oat.left;  // Math.max(0, NaN)=NaN（hasLeft 但值 NaN 在域外）
}
double PitchEvaluator::rightOf(const PitchNote& n) const {
  if (!n.hasOat || !n.oat.hasRight) return NAN_D;
  return n.oat.right < 0 ? 0.0 : n.oat.right;
}

std::optional<double> PitchEvaluator::tryCurveMidiAt(double t) const {
  if (!hasCurve_ || pts_.empty()) return std::nullopt;
  size_t lo = 0, hi = pts_.size();
  while (lo < hi) {
    const size_t mid = lo + ((hi - lo) >> 1);
    if (pts_[mid].timeSeconds >= t)
      hi = mid;
    else
      lo = mid + 1;
  }
  auto at = [&](size_t i) -> std::optional<double> {
    return pts_[i].hasMidiPitch ? std::optional<double>(pts_[i].midiPitch)
                                : std::nullopt;
  };
  if (lo == 0) return at(0);
  if (lo == pts_.size()) return at(pts_.size() - 1);
  if (isFtCurveAt(pts_[lo - 1])) return at(lo - 1);
  const PitchCurvePoint& a = pts_[lo - 1];
  const PitchCurvePoint& b = pts_[lo];
  if (!a.hasMidiPitch || !b.hasMidiPitch) return std::nullopt;
  const double f = (t - a.timeSeconds) / (b.timeSeconds - a.timeSeconds);
  return a.midiPitch + (b.midiPitch - a.midiPitch) * f;
}

bool PitchEvaluator::isTransitionAt(int64_t i, double t) const {
  if (i < 0 || i + 1 >= static_cast<int64_t>(N_.size())) return false;
  const PitchNote& a = N_[static_cast<size_t>(i)];
  const PitchNote& b = N_[static_cast<size_t>(i) + 1];
  if (std::fabs(a.endSeconds - b.startSeconds) > 1e-9) return false;
  const double tR = a.endSeconds - rightOf(a);
  const double tL = b.startSeconds + leftOf(b);
  return tL > tR && t >= tR && t <= tL;
}

int64_t PitchEvaluator::findTransitionAt(double t) const {
  int64_t i = 0, j = static_cast<int64_t>(N_.size()) - 1;
  while (i < j) {
    const int64_t mid = i + ((j - i) >> 1);
    if (N_[static_cast<size_t>(mid) + 1].startSeconds +
            leftOf(N_[static_cast<size_t>(mid) + 1]) <
        t)
      i = mid + 1;
    else
      j = mid;
  }
  return isTransitionAt(i, t) ? i : -1;
}

double PitchEvaluator::notePitchAtTime(double t) const {
  if (N_.empty()) return 60.0;
  const int64_t i = findTransitionAt(t);
  if (i >= 0) {
    const PitchNote& a = N_[static_cast<size_t>(i)];
    const PitchNote& b = N_[static_cast<size_t>(i) + 1];
    const double tR = a.endSeconds - rightOf(a);
    const double tL = b.startSeconds + leftOf(b);
    const double f = (t - tR) / (tL - tR);
    const double w = (1 - std::cos(JS_PI * f)) * 0.5;
    return a.midi + (b.midi - a.midi) * w;
  }
  size_t lo = 0, hi = N_.size();
  // PITCH_GE 默认关：endSeconds > t（边界样本归后一音符）
  while (lo < hi) {
    const size_t mid = lo + ((hi - lo) >> 1);
    if (N_[mid].endSeconds > t)
      hi = mid;
    else
      lo = mid + 1;
  }
  return N_[std::min(lo, N_.size() - 1)].midi;
}

int64_t PitchEvaluator::findNativeTransitionAt(double sample,
                                               double sampleRate) const {
  int64_t i = 0, j = static_cast<int64_t>(N_.size()) - 1;
  while (i < j) {
    const int64_t mid = i + ((j - i) >> 1);
    const PitchNote& n2 = N_[static_cast<size_t>(mid) + 1];
    if (nativeRound((n2.startSeconds + leftOf(n2)) * sampleRate) < sample)
      i = mid + 1;
    else
      j = mid;
  }
  if (i < 0 || i + 1 >= static_cast<int64_t>(N_.size())) return -1;
  const PitchNote& a = N_[static_cast<size_t>(i)];
  const PitchNote& b = N_[static_cast<size_t>(i) + 1];
  if (std::fabs(a.endSeconds - b.startSeconds) > 1e-9) return -1;
  const double sR = nativeRound((a.endSeconds - rightOf(a)) * sampleRate);
  double sL = nativeRound((b.startSeconds + leftOf(b)) * sampleRate);
  const double XN = 2;  // 默认（ALLSING_PITCH_XFADE 未设）
  const bool CONSTRUCTED = XN > 0 && sL <= sR;
  if (CONSTRUCTED) sL = sR + XN;
  if (sL <= sR || sample < sR || sample > sL) return -1;
  return i;
}

double PitchEvaluator::nativeNoteHertzAtSample(double sample,
                                               double sampleRate,
                                               double t) const {
  if (N_.empty()) return midiToHz(60);
  const int64_t i = findNativeTransitionAt(sample, sampleRate);
  if (i < 0) return midiToHz(notePitchAtTime(t));
  const PitchNote& a = N_[static_cast<size_t>(i)];
  const PitchNote& b = N_[static_cast<size_t>(i) + 1];
  const double sR = nativeRound((a.endSeconds - rightOf(a)) * sampleRate);
  double sL = nativeRound((b.startSeconds + leftOf(b)) * sampleRate);
  const double XN = 2;
  const bool CONSTRUCTED = XN > 0 && sL <= sR;
  if (CONSTRUCTED) sL = sR + XN;
  const double tmp = sample == sR ? 1 : sample - sR - 1;
  // 分母 = (sL − sR) + 2（常量），tmp 只作分子
  const double span = sL - sR + 2;
  const double f = nativeClamp01(tmp / span);
  const double WSC = 1;  // ALLSING_PITCH_XFADE_WSCALE 未设
  const double W0 = CONSTRUCTED ? 0.5 : NAN_D;  // null（非构造窗无单点覆盖）
  double w;
  if (!std::isnan(W0) && sample == sR)
    w = W0;
  else
    w = (1 - std::cos(JS_PI * f)) * 0.5 * WSC;
  const double hz1 = midiToHz(a.midi);
  const double hz2 = midiToHz(b.midi);
  return hz1 + (hz2 - hz1) * w;
}

std::optional<double> PitchEvaluator::hertzAtSample(double sample,
                                                    double sampleRate) const {
  if (!(sampleRate > 0))
    return std::nullopt;  // throw new RangeError('sampleRate')
  const double t = sample / sampleRate;
  const auto curveMidi = tryCurveMidiAt(t);
  if (curveMidi.has_value()) return midiToHz(*curveMidi);
  return nativeNoteHertzAtSample(sample, sampleRate, t);
}

std::optional<PitchTables> buildPitchTables(const PitchEvaluator& pitch,
                                            double sampleCount,
                                            double timelineStartSample,
                                            double sampleRate) {
  // Float64Array(sampleCount) 的 ToIndex 语义（批4d 定案）：
  //   NaN→0；[-1,0)（负小数）→0；负整数 → throw；> 2^53−1 → throw；其余截断。
  size_t n;
  if (std::isnan(sampleCount)) {
    n = 0;
  } else if (sampleCount < 0) {
    if (std::trunc(sampleCount) == sampleCount)
      return std::nullopt;  // 负整数 throw
    n = 0;
  } else if (sampleCount > 9007199254740991.0) {
    return std::nullopt;
  } else {
    n = static_cast<size_t>(std::trunc(sampleCount));
  }

  PitchTables out;
  out.phases.resize(n);
  out.fundamentalHertz.resize(n);
  double phase = 0, comp = 0;
  (void)comp;  // 默认 acc=''（普通累加，comp 不参与）
  // JS 上界 = 原始 sampleCount（非整数时多迭代、越界写被丢弃 → 输出等价截断）
  for (double i = 0; i < sampleCount; i++) {
    const auto hzOpt = pitch.hertzAtSample(timelineStartSample + i, sampleRate);
    if (!hzOpt.has_value()) return std::nullopt;  // throw 传播（sampleRate<=0）
    const double hz = *hzOpt;
    const size_t idx = static_cast<size_t>(i);
    if (idx < n) {
      out.phases[idx] = phase;
      out.fundamentalHertz[idx] = hz;
    }
    const double inc = (TWO_PI * hz) / sampleRate;  // phaseIncrement 默认
    phase += inc;                                   // acc='' → 普通累加
    if (phase > PITCH_WRAP_THRESHOLD) {
      phase = std::fmod(phase, TWO_PI);
      comp = 0;
    }
  }
  return out;
}

}  // namespace supercharm::engine
