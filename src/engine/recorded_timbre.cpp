#include "supercharm/engine/recorded_timbre.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>
#include "insight/ops/transpose_upload.h"
#include "supercharm/engine/timbre_model.h"
#include "supercharm/ops/timbre_ops.h"

namespace supercharm::engine {
namespace {
using Signal = std::vector<double>;
constexpr double pi = 3.14159265358979323846;
constexpr int oversample = 4;
constexpr int band_count = 1000;
struct Cycle {
  int first, last;
};
struct Track {
  HarmonicRegion region;
  Signal wave;
  double period = 0;
  std::vector<Cycle> cycles;
};

int rounded(double v) { return static_cast<int>(std::round(v)); }
int length(const Signal& s) { return static_cast<int>(s.size()); }

double sample(const Signal& s, double x) {
  const int i = static_cast<int>(x);
  if (i < 0) return s.front();
  if (i >= length(s) - 1) return s.back();
  const double f = x - i;
  return s[i] * (1 - f) + s[i + 1] * f;
}

// Interpolate between measured cycle centers. The end points extend flat.
// Shrink both sides equally at the ends of each moving-average pass.
void envelope(Signal& s, int radius, int passes) {
  int prev = -1;
  for (int i = 0; i < length(s); ++i) {
    if (s[i] < 0) continue;
    if (prev < 0) {
      std::fill(s.begin(), s.begin() + i, s[i]);
    } else {
      for (int j = prev + 1; j < i; ++j)
        s[j] = s[prev] + (s[i] - s[prev]) * (j - prev) / (i - prev);
    }
    prev = i;
  }
  if (prev < 0)
    throw std::invalid_argument(
        "recorded_timbre: no complete periods in region");
  std::fill(s.begin() + prev + 1, s.end(), s[prev]);
  while (passes-- > 0) {
    Signal input = s;
    for (int i = 0; i < length(s); ++i) {
      const int r = std::min({radius, i, length(s) - 1 - i});
      double sum = 0;
      for (int j = i - r; j <= i + r; ++j) sum += input[j];
      s[i] = sum / (2 * r + 1);
    }
  }
}

int match(const Signal& wave,
          int base,
          int count,
          int boundary,
          int low,
          int high,
          bool backwards = false) {
  int best = low;
  double minimum = std::numeric_limits<double>::max();
  for (int n = low; n <= high; ++n) {
    const int start = backwards ? boundary - n : boundary;
    const double ratio = static_cast<double>(n - 1) / (count - 1);
    double diff = 0;
    for (int j = 0; j < count; ++j)
      diff += std::abs(wave[base + j] - sample(wave, start + j * ratio));
    diff /= count;
    if (diff < minimum) {
      minimum = diff;
      best = n;
    }
  }
  return best;
}

Track analyze(const RecordedTimbre& source, const HarmonicRegion& region) {
  Track out;
  out.region = region;
  const Signal input(source.samples.begin() + region.start,
                     source.samples.begin() + region.end + 1);
  const double rate =
      static_cast<double>(source.sample_rate) * region.multiplier;
  const double first = rate / region.start_hz, last = rate / region.end_hz;
  if (rounded(length(input) / ((first + last) * .5)) < 20)
    throw std::invalid_argument(
        "recorded_timbre: select at least 20 voiced periods");
  int n = rounded(first);
  Signal pitch(input.size(), -1);
  pitch[(n - 1) / 2] = n;
  double sum = n;
  int count = 1;
  int pos = 0;
  while (true) {
    const int next = pos + n;
    const int low = rounded(n * .9),
              high = std::min(rounded(n * 1.1), length(input) - next);
    if (high < n) break;
    n = match(input, pos, n, next, low, high);
    if (n < 8 || n > 1600)
      throw std::invalid_argument(
          "recorded_timbre: unstable pitch track; check harmonic number");
    pos = next;
    pitch[pos + n / 2] = n;
    sum += n;
    ++count;
  }
  if (last < rounded(n * .9) || last > rounded(n * 1.1))
    throw std::invalid_argument(
        "recorded_timbre: end frequency disagrees with the measured period; "
        "adjust the marker");
  const double mean = sum / count;
  envelope(pitch, rounded(mean * 6.5), 2);
  out.period = std::min(mean, 200.);
  auto& w = out.wave;
  for (double x = 0; rounded(x) < length(input);
       x += sample(pitch, x) / out.period)
    w.push_back(sample(input, x));

  const int stride = rounded(out.period * 2);
  Signal peaks(w.size(), -1);
  double total = 0;
  int frames = 0;
  for (int i = 0; i + stride <= length(w); i += stride) {
    double peak = 0;
    for (int j = 0; j < stride; ++j) peak = std::max(peak, std::abs(w[i + j]));
    peaks[i + (stride - 1) / 2] = peak;
    total += peak;
    ++frames;
  }
  if (!frames || total == 0)
    throw std::invalid_argument(
        "recorded_timbre: selected region contains no voiced samples");
  envelope(peaks, rounded(out.period * 2), 1);
  for (int i = 0; i < length(w); ++i)
    if (peaks[i] != 0) w[i] = total / frames * w[i] / peaks[i];

  const int keep = rounded(out.period * 217);
  if (length(w) > keep) {
    const int offset = (length(w) - keep) / 2;
    w = Signal(w.begin() + offset, w.begin() + offset + keep);
  }
  // Re-segment outwards from the center against one fixed reference cycle.
  n = rounded(out.period);
  const int anchor = (length(w) - 1) / 2 - rounded(out.period * .5);
  if (anchor < 0 || anchor + n > length(w))
    throw std::invalid_argument("recorded_timbre: region is too short");
  for (int i = anchor; i >= n;) {
    const int span = match(w, anchor, n, i, n - 5, std::min(n + 5, i), true);
    out.cycles.push_back({i - span, i - 1});
    i -= span;
  }
  std::reverse(out.cycles.begin(), out.cycles.end());
  out.cycles.push_back({anchor, anchor + n - 1});
  for (int i = anchor + n; length(w) - i >= n;) {
    const int span =
        match(w, anchor, n, i, n - 5, std::min(n + 5, length(w) - i));
    out.cycles.push_back({i, i + span - 1});
    i += span;
  }
  return out;
}

void loop(Track& track, int count, int samples) {
  auto& w = track.wave;
  auto& cycles = track.cycles;
  const int offset = (static_cast<int>(cycles.size()) - count - 7) / 2;
  const int start = cycles[offset].first;
  const int head_end = cycles[offset + 6].last;
  const int tail = cycles[offset + count].first;
  const int tail_end = cycles[offset + count + 6].last;
  for (int i = start; i <= head_end; ++i) {
    const double a =
        static_cast<double>(i - start + 1) / (head_end - start + 2);
    const double other = tail + static_cast<double>(i - start) *
                                    (tail_end - tail) / (head_end - start);
    w[i] = a * w[i] + (1 - a) * sample(w, other);
  }
  Signal resampled(samples);
  for (int i = 0; i < samples; ++i)
    resampled[i] = sample(
        w, start + static_cast<double>(tail - 1 - start) * i / (samples - 1));
  w.swap(resampled);
  const double scale = static_cast<double>(samples) / (tail - start);
  cycles = std::vector<Cycle>(cycles.begin() + offset,
                              cycles.begin() + offset + count);
  for (auto& c : cycles) {
    c.first = rounded((c.first - start) * scale);
    c.last = rounded((c.last - start) * scale);
  }
}

struct Window {
  int half, first, last, repeat;
};
Window window(Cycle cycle, int harmonic) {
  const int repeat = std::clamp(23 - harmonic, 3, 12);
  const int half = (cycle.last - cycle.first + 1) * repeat;
  return {half,
          std::max(1, (2 * harmonic - 1) * repeat),
          std::min((2 * harmonic + 1) * repeat - 1, half - 1),
          repeat};
}

int band(int bin, int n) { return (bin * 2000) / n; }

// Analyze the circular, pitch-aligned signal with a harmonic-dependent Hann
// window. Keep complex phase through reconstruction, including the sub-samples.
void accumulate(const Track& track,
                Cycle cycle,
                Window win,
                int rows,
                Signal& matrix,
                int harmonic,
                double thickness,
                double shaping) {
  const int n = 2 * win.half - 1;
  const int size = length(track.wave);
  const int center = cycle.first + (cycle.last - cycle.first + 1) / 2;
  const int start = (center - win.half + 1) % size + size;
  Signal windowed(n);
  for (int j = 0; j < n; ++j) {
    const double gain =
        (std::cos(std::abs(j - win.half + 1) * pi / win.half) + 1) * .5;
    windowed[j] = gain * track.wave[(start + j) % size];
  }
  for (int k = win.first; k <= win.last; ++k) {
    const int column = band(k, n);
    double re = 0, im = 0;
    for (int j = 0; j < n; ++j) {
      const double angle = static_cast<double>(j) / n * (2 * pi) * k;
      re += windowed[j] * std::cos(angle);
      im += windowed[j] * std::sin(angle);
    }
    const double magnitude = std::sqrt(re * re + im * im);
    if (!magnitude) continue;
    double phase = std::acos(std::clamp(re / magnitude, -1., 1.));
    if (im < 0) phase = 2 * pi - phase;
    // Attenuate energy away from the marked harmonic for noise shaping.
    // Thickness widens or narrows the sidebands without moving the center.
    const double distance = std::min(
        1., std::abs(static_cast<double>(k) / win.repeat - 2 * harmonic));
    const double gain =
        std::exp2(2 * thickness * distance) * (1 - shaping * distance);
    const double amplitude = (1. / (n * .5)) * magnitude / win.repeat * gain;
    double* output = matrix.data() + static_cast<size_t>(column) * rows;
    for (int j = 0; j < n; ++j) {
      const int base = ((start + j) % size) * oversample;
      for (int sub = 0; sub < oversample; ++sub) {
        const double angle =
            (-j - static_cast<double>(sub) / oversample) / n * (2 * pi) * k +
            phase;
        output[base + sub] += std::cos(angle) * amplitude;
      }
    }
  }
}
// Reference envelope for harmonics with fewer than three authored knots.
// Coordinates are frequency and amplitude, followed by relative handles.
struct Knot {
  double x, y, lx, ly, rx, ry;
};
constexpr Knot shape[] = {{2277.38362879606,
                           0.0001049831932773109,
                           -9.545935433506656,
                           -0.000009680548098242941,
                           9.545935433506656,
                           0.000009680548098242941},
                          {2315.5673705300865,
                           0.00013756302521008407,
                           -9.545935433506656,
                           -0.000005073777753093921,
                           0.5563913830069396,
                           2.9572861044135e-7},
                          {2317.792936062114,
                           0.00018821008403361347,
                           -0.5563913830069396,
                           -0.00003740948711392088,
                           0.8002077774070813,
                           0.000053802706964273944},
                          {2320.9937671717425,
                           0.0005403865546218488,
                           -0.8002077774070813,
                           -0.00007972666337832199,
                           1.040270110629308,
                           0.00010364466239182878},
                          {2325.15484761426,
                           0.0007215882352941177,
                           -1.040270110629308,
                           -0.000014592915202798087,
                           4.561184331220375,
                           0.00006398432050457008},
                          {2343.3995849391413,
                           0.0008103529411764705,
                           -4.561184331220375,
                           0.000002360056690181235,
                           3.3608726651098095,
                           -0.0000017389891401335724},
                          {2356.8430755995805,
                           0.0007345714285714286,
                           -3.3608726651098095,
                           0.000049389659862264375,
                           1.2803324438513073,
                           -0.00001881510851895714},
                          {2361.9644053749857,
                           0.0006180504201680673,
                           -1.2803324438513073,
                           0.000043421176084796785,
                           2.8807479986655835,
                           -0.00009769764619079759},
                          {2373.487397369648,
                           0.00014329411764705882,
                           -2.8807479986655835,
                           0.00006819674355487645,
                           1.5203947770734203,
                           -0.000035992725765071736},
                          {2379.5689764779418,
                           0.00009012605042016786,
                           -1.5203947770734203,
                           0.0000018669644656879841,
                           9.082802833446863,
                           -0.000011153202046337046},
                          {2415.900187811729,
                           0.00005973109243697489,
                           -9.082802833446863,
                           0,
                           9.082802833446863,
                           0}};
constexpr double peak = 0.0008104940790741348;

Signal raster(const std::vector<Knot>& points, double scale) {
  const auto x = [&](double v) { return v * scale - 1; };
  const int start = rounded(x(points.front().x)),
            end = rounded(x(points.back().x));
  Signal values(static_cast<size_t>(end - start + 1),
                std::numeric_limits<double>::quiet_NaN());
  for (size_t i = 1; i < points.size(); ++i) {
    const auto& a = points[i - 1];
    const auto& b = points[i];
    const int left = rounded(x(a.x)), right = rounded(x(b.x));
    values.at(static_cast<size_t>(left - start)) = a.y;
    const double step = std::max(.0001, .5 / (right - left + 1));
    for (double t = 0; t < 1; t += step) {
      const double u = 1 - t;
      const auto cubic = [&](double p, double q, double r, double s) {
        return 3 * q * t * u * u + u * u * u * p + 3 * r * t * t * u +
               t * t * t * s;
      };
      int k = rounded(cubic(x(a.x), x(a.x + a.rx), x(b.x + b.lx), x(b.x)));
      if (k >= left && k < right)
        values.at(static_cast<size_t>(k - start)) =
            cubic(a.y, a.y + a.ry, b.y + b.ly, b.y);
    }
  }
  values.back() = points.back().y;
  for (size_t i = 1; i + 1 < values.size(); ++i) {
    if (!std::isnan(values[i])) continue;
    size_t j = i + 1;
    while (j + 1 < values.size() && std::isnan(values[j])) ++j;
    values[i] = .5 * (values[i - 1] + values[j]);
  }
  return values;
}

// Rescale each side of the harmonic independently. The endpoints and
// authored center stay fixed as the two handles move with their knot.
double warp(double x, double center, double left, double right, double amount) {
  if (amount == 0 || x <= left || x >= right || x == center) return x;
  const double extent = x < center ? left - center : right - center;
  const double exponent = amount > 0 ? 1 - .8 * amount : 1 - 2 * amount;
  return center + extent * std::pow((x - center) / extent, exponent);
}

void adjust_peaks(const RecordedTimbre& s,
                  const Signal& hz,
                  const Signal& amp,
                  Signal& amplitudes) {
  if (std::all_of(s.thickness.begin(), s.thickness.end(), [](double v) {
        return v == 0;
      }))
    return;
  // Normalize the authored envelopes against the same spline used for bins.
  Signal query;
  for (const auto& p : s.knots) {
    for (double v : p)
      if (!(std::abs(v) <= 16000))
        throw std::invalid_argument("invalid spectral knot");
    query.insert(query.end(), {p[0], p[0] + p[2], p[0] + p[4]});
  }
  auto base = ops::spectral_envelope(hz, amp, query);
  const double scale = s.frame_size / 16000.;
  size_t offset = 0;
  for (size_t h = 0; h < hz.size(); ++h) {
    const size_t count = static_cast<size_t>(s.peaks[h][2]);
    if (count < 3) continue;
    const size_t first = offset;
    offset += count;
    if (offset > s.knots.size())
      throw std::invalid_argument(
          "recorded_timbre.spectrum: missing authored knots for thickness");
    const double control = s.thickness[std::min(h, size_t{49})];
    if (control == 0) continue;
    const double left = s.knots[first][0], right = s.knots[offset - 1][0];
    if (!(left >= 0 && left < hz[h] && hz[h] < right && right <= 16000))
      throw std::invalid_argument("spectral envelope must bracket its peak");
    std::vector<Knot> points;
    for (size_t i = first; i < offset; ++i) {
      const auto& p = s.knots[i];
      if (i > first && p[0] <= s.knots[i - 1][0])
        throw std::invalid_argument("expected ordered spectral knots");
      auto norm = [&](size_t k, double y) {
        return base[i * 3 + k] < 1e-12 ? 1. : y / base[i * 3 + k];
      };
      double y = norm(0, p[1]);
      points.push_back({p[0],
                        y,
                        p[2],
                        norm(1, p[1] + p[3]) - y,
                        p[4],
                        norm(2, p[1] + p[5]) - y});
    }
    // Use a finer grid for short frames so that a moved handle does not
    // round straight back to its previous bin. Sample at the original bins.
    const int factor = (right - left) * scale < 32 ? 8 : 1;
    const double grid = scale * factor;
    const auto original = raster(points, grid);
    auto move = [&](double x) { return warp(x, hz[h], left, right, control); };
    for (auto& p : points) {
      const double x = move(p.x);
      p.lx = move(p.x + p.lx) - x;
      p.rx = move(p.x + p.rx) - x;
      p.x = x;
    }
    const auto modified = raster(points, grid);
    const int start = rounded(left * scale - 1);
    const int origin = rounded(left * grid - 1);
    const int end =
        std::min(rounded(right * scale - 1), length(amplitudes) - 1);
    for (int i = std::max(0, start); i <= end; ++i) {
      const int j =
          std::clamp((i + 1) * factor - 1 - origin, 0, length(original) - 1);
      if (original[j] > 1e-12) amplitudes[i] *= modified[j] / original[j];
    }
  }
}

Signal default_envelope(double low, double high, double scale, double amount) {
  std::vector<Knot> points;
  const double dx = (high - low) / (shape[10].x - shape[0].x);
  auto move = [&](double v) {
    return warp(
        low + (v - shape[0].x) * dx, (low + high) * .5, low, high, amount);
  };
  for (auto p : shape) {
    const double x = move(p.x);
    points.push_back({x,
                      p.y / peak,
                      move(p.x + p.lx) - x,
                      p.ly / peak,
                      move(p.x + p.rx) - x,
                      p.ry / peak});
  }
  return raster(points, scale);
}

Signal spectrum_matrix(const RecordedTimbre& s) {
  const auto fail = []() {
    throw std::invalid_argument(
        "recorded_timbre.spectrum: expected a 16000 Hz frame, ordered harmonic "
        "peaks and finite phase/amplitude bins");
  };
  if (s.sample_rate != 16000 || s.frame_size < 8 || s.frame_size > 20000 ||
      !(s.reference_hz >= 10 && s.reference_hz <= 2000) || s.peaks.size() < 4 ||
      s.peaks.size() > 256 || s.bins.empty() ||
      s.bins.size() > static_cast<size_t>(s.frame_size / 2) ||
      !s.samples.empty() || !s.regions.empty())
    fail();
  Signal hz, amp, queries;
  for (const auto& p : s.peaks) {
    if (!(p[0] > 0 && p[0] <= 8000 && p[1] >= 0 && p[1] <= 100 && p[2] >= 0 &&
          p[2] <= 4096 && p[2] == std::floor(p[2])) ||
        (!hz.empty() && p[0] - hz.back() < 1e-6))
      fail();
    hz.push_back(p[0]);
    amp.push_back(p[1]);
  }
  const double scale = s.frame_size / 16000.;
  for (size_t i = 0; i < s.bins.size(); ++i) {
    if (!(std::abs(s.bins[i][0]) <= 2 * pi + 1e-6 &&
          std::abs(s.bins[i][1]) <= 100))
      fail();
    queries.push_back((16000. / s.frame_size) * static_cast<double>(i + 1));
  }
  auto amplitudes = ops::spectral_envelope(hz, amp, queries);
  for (size_t i = 0; i < s.bins.size(); ++i)
    amplitudes[i] = amplitudes[i] < 1e-12 ? 1. : s.bins[i][1] / amplitudes[i];
  int last = -1;
  for (size_t h = 0; h < s.peaks.size(); ++h) {
    if (s.peaks[h][2] >= 3) continue;
    const double low = (static_cast<double>(h) + .5) * s.reference_hz;
    if (low > 8000) break;
    const int start = rounded(low * scale - 1);
    const auto values = default_envelope(
        low, low + s.reference_hz, scale, s.thickness[std::min(h, size_t{49})]);
    for (int i = std::max({0, last + 1, start});
         i < start + length(values) && i < length(amplitudes);
         ++i) {
      amplitudes[i] *= values[i - std::max(0, start)];
      last = i;
    }
  }
  adjust_peaks(s, hz, amp, amplitudes);
  // Preserve the original phase quantization at each oversampled row.
  const int rows = s.frame_size * oversample;
  Signal table(100000);
  for (int i = 0; i < 100000; ++i) table[i] = std::cos(i * (2 * pi) / 100000.);
  Signal matrix(static_cast<size_t>(rows) * band_count);
  for (int i = 0; i < length(amplitudes); ++i) {
    const int col = rounded(queries[i] * 1000 / 8000 - .5);
    if (col < 0 || col >= band_count) continue;
    double* dst = matrix.data() + static_cast<size_t>(col) * rows;
    for (int j = 0; j < rows; ++j) {
      const double angle =
          (-static_cast<double>(j) / rows) * (2 * pi) * (i + 1) + s.bins[i][0];
      dst[j] += amplitudes[i] *
                table[rounded(std::abs(angle) * 100000 / (2 * pi)) % 100000];
    }
  }
  return matrix;
}
}  // namespace

TimbreModel TimbreModel::from_recording(const RecordedTimbre& source,
                                        const ins::Place& place) {
  if (source.frame_size != 0) {
    const auto matrix = spectrum_matrix(source);
    const int rows = source.frame_size * oversample;
    TimbreModel model;
    model.info_ = {rows, band_count, source.reference_hz};
    model.phase_rows_ = oversample * 16000. / source.reference_hz;
    model.place_ = place;
    model.dense_matrix_ =
        ins::transpose_upload(matrix, band_count, rows, place);
    return model;
  }
  if (source.sample_rate < 8000 || source.sample_rate > 192000 ||
      source.samples.size() > 960000 || source.regions.empty() ||
      source.regions.size() > 50)
    throw std::invalid_argument(
        "recorded_timbre: expected mono PCM at 8000–192000 Hz and 1–50 "
        "markers");
  auto regions = source.regions;
  for (const auto& r : regions) {
    if (r.start < 0 || r.end <= r.start || r.end >= length(source.samples) ||
        r.multiplier < 1 || r.multiplier > 50)
      throw std::invalid_argument(
          "recorded_timbre: marker must be inside the audio with multiplier "
          "1–50");
    for (double hz : {r.start_hz, r.end_hz}) {
      const double period =
          static_cast<double>(source.sample_rate) * r.multiplier / hz;
      if (!std::isfinite(period) || period < 8 || period > 1600)
        throw std::invalid_argument(
            "recorded_timbre: expected a fundamental period of 8 to 1600 "
            "samples");
    }
  }
  // Shorter, more specific annotations take priority for overlapping harmonics.
  std::vector<size_t> order;
  for (size_t i = 0; i < regions.size(); ++i) order.push_back(i);
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    return regions[a].end - regions[a].start <
           regions[b].end - regions[b].start;
  });
  std::array<bool, 50> assigned{};
  for (auto idx : order) {
    auto& r = regions[idx];
    for (size_t i = 0; i < assigned.size(); ++i) {
      if (assigned[i]) r.enabled[i] = false;
      if (r.enabled[i]) assigned[i] = true;
    }
  }
  for (int i = 0; i < 25; ++i)
    if (!assigned[i])
      throw std::invalid_argument("recorded_timbre: enable harmonic " +
                                  std::to_string(i + 1) +
                                  " in a marker; the first 25 must be covered");
  std::vector<Track> tracks;
  int count = 207;
  double period = 0;
  size_t budget = 0;
  for (const auto& r : regions) {
    if (std::none_of(
            r.enabled.begin(), r.enabled.end(), [](bool v) { return v; }))
      continue;
    budget += static_cast<size_t>(r.end - r.start + 1);
    if (budget > 960000)
      throw std::invalid_argument(
          "recorded_timbre: select at most 960000 samples across regions");
    tracks.push_back(analyze(source, r));
    count = std::min(count, static_cast<int>(tracks.back().cycles.size()));
    period = std::max(period, tracks.back().period);
  }
  if (count < 20)
    throw std::invalid_argument(
        "recorded_timbre: fewer than 20 usable cycles; extend the selected "
        "region");
  count -= 7;
  const int samples = rounded(count * period);
  const int rows = samples * oversample;
  int columns = 0;
  for (auto& track : tracks) {
    loop(track, count, samples);
    for (int h = 0; h <= 50; ++h) {
      if (!track.region.enabled[std::max(0, h - 1)]) continue;
      for (auto c : track.cycles) {
        const auto win = window(c, h);
        if (win.last >= win.first)
          columns = std::max(columns, band(win.last, win.half * 2 - 1) + 1);
      }
    }
  }
  if (columns < 1 || columns > band_count)
    throw std::invalid_argument("recorded_timbre: no usable frequency bins");
  Signal matrix(static_cast<size_t>(rows) * columns);
  for (const auto& track : tracks) {
    for (int h = 0; h <= 50; ++h) {
      if (!track.region.enabled[std::max(0, h - 1)]) continue;
      for (auto c : track.cycles) {
        const auto win = window(c, h);
        const int slot = std::max(0, h - 1);
        if (win.last >= win.first)
          accumulate(track,
                     c,
                     win,
                     rows,
                     matrix,
                     h,
                     source.thickness[slot],
                     source.shaping[slot]);
      }
    }
  }
  TimbreModel model;
  model.info_ = {rows, band_count, 16000. / period};
  model.phase_rows_ = oversample * period;
  model.place_ = place;
  model.dense_matrix_ = ins::transpose_upload(matrix, columns, rows, place);
  return model;
}
}  // namespace supercharm::engine
