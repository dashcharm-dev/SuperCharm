// sf2player.cpp —— SoundFont 2 采样回放器（runtime/sf2-player.js 逐行对齐）
//
// 语义要点（全部与 JS 对拍锚定）：
//   · generator
//   编号：keyRange=43/velRange=44/sampleId=53/rootKey=58/sampleModes=54/
//     attenuation=48/fineTune=51/coarseTune=50（该 sf2 相对标准 ≥40 段整体
//     +1）。
//   · coarse/fine 的 `(amt << 16) >> 16` = int16 符号扩展。
//   · walk 的 chunk id `.trim()`（'pdta ' → 'pdta'）；sz 奇数补 1 对齐。
//   · pBag1 从 targetP+1 起扫第一个 bag number > pBag0 的 preset（非直接
//   targetP+1）。 · getSample 缓存键 `sampleId + '@' + (targetSr || 0)`。 ·
//   noteFrames：ratio = 2^(semi/12) × (s.sr/sr)；gain = 10^(-atten/200) ×
//   gainMul；
//     useLoop = loopLen>4 && (modes&1)；插值边界 i1 = i0+1<len ? i0+1 :
//     (useLoop ? loopStart : i0)。
#include "supercharm/engine/sf2player.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "supercharm/engine/pitch.h"  // JS_PI（JS Math.PI 3.141592653589793）

namespace supercharm::engine {

static uint16_t ru16(const std::vector<uint8_t>& b, uint32_t o) {
  return static_cast<uint16_t>(b[o] | (static_cast<uint16_t>(b[o + 1]) << 8));
}
static uint32_t ru32(const std::vector<uint8_t>& b, uint32_t o) {
  return static_cast<uint32_t>(b[o]) | (static_cast<uint32_t>(b[o + 1]) << 8) |
         (static_cast<uint32_t>(b[o + 2]) << 16) |
         (static_cast<uint32_t>(b[o + 3]) << 24);
}
static int16_t ri16(const std::vector<uint8_t>& b, uint32_t o) {
  return static_cast<int16_t>(ru16(b, o));
}

static std::string chunkIdTrim(const std::vector<uint8_t>& b,
                               uint32_t s,
                               uint32_t z) {
  std::string id;
  for (uint32_t i = 0; i < z; i++) {
    char ch = static_cast<char>(b[s + i]);
    if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r' && ch != '\0')
      id.push_back(ch);
    else
      break;  // JS trim 只去两端空白；chunk id 固定 4 字符，截断到首个空白等价
  }
  return id;
}

static void walk(const std::vector<uint8_t>& buf,
                 uint32_t p,
                 uint32_t end,
                 void (*cb)(const std::vector<uint8_t>&,
                            const std::string&,
                            uint32_t,
                            uint32_t,
                            void*),
                 void* ud) {
  while (p + 8 <= end) {
    const std::string id = chunkIdTrim(buf, p, 4);
    const uint32_t sz = ru32(buf, p + 4);
    cb(buf, id, p + 8, sz, ud);
    p += 8 + sz + (sz & 1);
  }
}

namespace {
struct TopWalk {
  std::map<std::string, Sf2Chunk>* top;
};
void topCb(const std::vector<uint8_t>& buf,
           const std::string& id,
           uint32_t s,
           uint32_t z,
           void* ud) {
  auto* t = static_cast<TopWalk*>(ud);
  if (id == "LIST") (*t->top)[chunkIdTrim(buf, s, 4)] = Sf2Chunk{s + 4, z - 4};
}
struct PdtaWalk {
  std::map<std::string, Sf2Chunk>* C;
};
void pdtaCb(const std::vector<uint8_t>& buf,
            const std::string& id,
            uint32_t s,
            uint32_t z,
            void* ud) {
  (void)buf;
  auto* t = static_cast<PdtaWalk*>(ud);
  (*t->C)[id] = Sf2Chunk{s, z};
}
struct SdtaWalk {
  uint32_t smpl;
  bool found;
};
void sdtaCb(const std::vector<uint8_t>& buf,
            const std::string& id,
            uint32_t s,
            uint32_t z,
            void* ud) {
  (void)buf;
  (void)z;
  auto* t = static_cast<SdtaWalk*>(ud);
  if (id == "smpl") {
    t->smpl = s;
    t->found = true;
  }
}
}  // namespace

static bool parseLayout(const std::vector<uint8_t>& buf, Sf2Layout& out) {
  std::map<std::string, Sf2Chunk> top;
  TopWalk tw{&top};
  walk(buf, 12, static_cast<uint32_t>(buf.size()), topCb, &tw);
  auto itP = top.find("pdta");
  if (itP == top.end()) return false;
  PdtaWalk pw{&out.C};
  walk(buf, itP->second.s, itP->second.s + itP->second.z, pdtaCb, &pw);
  auto itS = top.find("sdta");
  if (itS != top.end()) {
    SdtaWalk sw{0, false};
    walk(buf, itS->second.s, itS->second.s + itS->second.z, sdtaCb, &sw);
    out.smpl = sw.smpl;
    out.hasSmpl = sw.found;
  }
  return true;
}

static Sf2Shdr readShdr(const Sf2Handle& h, uint32_t i) {
  const std::vector<uint8_t>& buf = h.buf;
  const Sf2Chunk& shdrC = h.layout.C.at("shdr");
  const uint32_t o = shdrC.s + i * 46;
  Sf2Shdr s;
  s.start = ru32(buf, o + 20);
  s.end = ru32(buf, o + 24);
  s.startLoop = ru32(buf, o + 28);
  s.endLoop = ru32(buf, o + 32);
  s.sampleRate = ru32(buf, o + 36);
  s.originalPitch = buf[o + 40];
  s.pitchCorrection = static_cast<int8_t>(buf[o + 41]);
  return s;
}

std::optional<std::vector<Sf2Zone>> parsePresetZones(const Sf2Handle& h,
                                                     int program,
                                                     int bank) {
  const std::vector<uint8_t>& buf = h.buf;
  const auto& C = h.layout.C;
  auto gE = [&](const char* k) {
    auto it = C.find(k);
    return it == C.end() ? nullptr : &it->second;
  };
  const Sf2Chunk* phdr = gE("phdr");
  const Sf2Chunk* pbag = gE("pbag");
  const Sf2Chunk* pgen = gE("pgen");
  const Sf2Chunk* inst = gE("inst");
  const Sf2Chunk* ibag = gE("ibag");
  const Sf2Chunk* igen = gE("igen");
  if (!phdr || !pbag || !pgen || !inst || !ibag || !igen) return std::nullopt;
  const uint32_t phdrN = phdr->z / 38, pbagN = pbag->z / 4, pgenN = pgen->z / 4;
  const uint32_t instN = inst->z / 22, ibagN = ibag->z / 4, igenN = igen->z / 4;

  int targetP = -1;
  for (uint32_t i = 0; i < phdrN; i++) {
    const uint32_t o = phdr->s + i * 38;
    if (static_cast<int>(ru16(buf, o + 20)) == program &&
        static_cast<int>(ru16(buf, o + 22)) == bank) {
      targetP = static_cast<int>(i);
      break;
    }
  }
  if (targetP < 0) return std::nullopt;

  const int pBag0 = ru16(buf, phdr->s + targetP * 38 + 24);
  uint32_t pBag1 = pbagN;
  for (uint32_t i = targetP + 1; i < phdrN; i++) {
    const int bn = ru16(buf, phdr->s + i * 38 + 24);
    if (bn > pBag0) {
      pBag1 = static_cast<uint32_t>(bn);
      break;
    }
  }

  // preset 层：找 instrument（oper=41）——JS 覆盖写（多 zone 时取最后一个）
  int instIdx = -1;
  for (uint32_t zi = static_cast<uint32_t>(pBag0); zi < pBag1; zi++) {
    const uint32_t g0 = ru16(buf, pbag->s + zi * 4);
    const uint32_t g1 =
        (zi + 1 < pbagN) ? ru16(buf, pbag->s + (zi + 1) * 4) : pgenN;
    for (uint32_t gi = g0; gi < g1; gi++) {
      if (ru16(buf, pgen->s + gi * 4) == 41)
        instIdx = ru16(buf, pgen->s + gi * 4 + 2);
    }
  }
  if (instIdx < 0) return std::nullopt;

  const int iBag0 =
      ru16(buf, inst->s + static_cast<uint32_t>(instIdx) * 22 + 20);
  uint32_t iBag1 = ibagN;
  if (instIdx + 1 < static_cast<int>(instN))
    iBag1 = ru16(buf, inst->s + static_cast<uint32_t>(instIdx + 1) * 22 + 20);

  std::vector<Sf2Zone> zones;
  for (uint32_t bi = static_cast<uint32_t>(iBag0); bi < iBag1; bi++) {
    const uint32_t g0 = ru16(buf, ibag->s + bi * 4);
    const uint32_t g1 =
        (bi + 1 < ibagN) ? ru16(buf, ibag->s + (bi + 1) * 4) : igenN;
    bool hasKr = false;
    int krLo = 0, krHi = 0;
    bool hasVr = false;
    int vrLo = 0, vrHi = 127;
    int sampleId = -1, rootKey = -1, coarse = 0, fine = 0, atten = 0, modes = 0;
    for (uint32_t gi = g0; gi < g1; gi++) {
      const uint32_t oper = ru16(buf, igen->s + gi * 4);
      const uint32_t amt = ru16(buf, igen->s + gi * 4 + 2);
      if (oper == 43) {
        krLo = amt & 0xff;
        krHi = (amt >> 8) & 0xff;
        hasKr = true;
      } else if (oper == 44) {
        vrLo = amt & 0xff;
        vrHi = (amt >> 8) & 0xff;
        hasVr = true;
      } else if (oper == 53) {
        sampleId = static_cast<int>(amt);
      } else if (oper == 58) {
        rootKey = static_cast<int>(amt);
      } else if (oper == 50) {
        coarse = static_cast<int16_t>(amt);
      } else if (oper == 51) {
        fine = static_cast<int16_t>(amt);
      } else if (oper == 48) {
        atten = static_cast<int>(amt);
      } else if (oper == 54) {
        modes = static_cast<int>(amt);
      }
    }
    if (hasKr && sampleId >= 0) {
      Sf2Zone z;
      z.keyLo = krLo;
      z.keyHi = krHi;
      z.velLo = hasVr ? vrLo : 0;
      z.velHi = hasVr ? vrHi : 127;
      z.sampleId = sampleId;
      z.sh = readShdr(h, static_cast<uint32_t>(sampleId));
      z.rootKey = rootKey >= 0 ? rootKey : z.sh.originalPitch;
      z.coarse = coarse;
      z.fine = fine;
      z.atten = atten;
      z.modes = modes;
      zones.push_back(z);
    }
  }
  if (zones.empty()) return std::nullopt;
  return zones;
}

std::vector<double> sf2AntiAliasLP(const std::vector<double>& x,
                                   double sr,
                                   double targetSr) {
  if (!(sr > targetSr)) return x;
  const double fc = 0.5 * targetSr / sr;
  const int N = 63;
  const int half = (N - 1) / 2;
  std::vector<double> h(N, 0.0);
  double sum = 0;
  for (int i = 0; i < N; i++) {
    const double t = i - half;
    const double sinc =
        (t == 0) ? 2 * fc : std::sin(2 * JS_PI * fc * t) / (JS_PI * t);
    const double w = 0.42 - 0.5 * std::cos(2 * JS_PI * i / (N - 1)) +
                     0.08 * std::cos(4 * JS_PI * i / (N - 1));
    h[i] = sinc * w;
    sum += h[i];
  }
  for (int i = 0; i < N; i++) h[i] /= sum;
  std::vector<double> y(x.size(), 0.0);
  for (size_t i = 0; i < x.size(); i++) {
    double s = 0;
    const int64_t j0 = static_cast<int64_t>(i) - half;
    for (int k = 0; k < N; k++) {
      const int64_t j = j0 + k;
      if (j >= 0 && j < static_cast<int64_t>(x.size())) s += x[j] * h[k];
    }
    y[i] = s;
  }
  return y;
}

const Sf2Sample& sf2GetSample(const Sf2Handle& h,
                              const Sf2Zone& zone,
                              double targetSr) {
  const std::string key =
      std::to_string(zone.sampleId) + "@" +
      std::to_string(targetSr != 0 ? static_cast<int64_t>(targetSr) : 0);
  auto it = h.samples.find(key);
  if (it != h.samples.end()) return it->second;
  const Sf2Shdr& sh = zone.sh;
  const uint32_t n = sh.end > sh.start ? sh.end - sh.start : 0;
  std::vector<double> x(n);
  const uint32_t base = h.layout.smpl + sh.start * 2;
  for (uint32_t i = 0; i < n; i++) x[i] = ri16(h.buf, base + i * 2) / 32768.0;
  if (targetSr > 0) x = sf2AntiAliasLP(x, sh.sampleRate, targetSr);
  Sf2Sample s;
  s.x = std::move(x);
  s.sr = sh.sampleRate;
  s.rootKey = static_cast<uint32_t>(zone.rootKey);
  s.loopStart = sh.startLoop > sh.start ? sh.startLoop - sh.start : 0;
  s.loopEnd = sh.endLoop - sh.start < n ? sh.endLoop - sh.start : n;
  s.modes = zone.modes;
  return h.samples.emplace(key, std::move(s)).first->second;
}

const Sf2Zone* sf2PickZone(const std::vector<Sf2Zone>& zones,
                           int key,
                           int vel) {
  for (const Sf2Zone& z : zones)
    if (key >= z.keyLo && key <= z.keyHi && vel >= z.velLo && vel <= z.velHi)
      return &z;
  for (const Sf2Zone& z : zones)
    if (key >= z.keyLo && key <= z.keyHi) return &z;
  return zones.empty() ? nullptr : &zones[0];
}

std::optional<std::vector<double>> sf2NoteFrames(const Sf2Handle& h,
                                                 int program,
                                                 int key,
                                                 double durSec,
                                                 double sr,
                                                 const Sf2FrameOpts& o) {
  const std::string envMode = o.env ? o.env : "sine";
  const double releaseSec = o.releaseSec;
  const int vel = o.vel;
  const int bank = o.bank;
  const double gainMul = o.gain;

  char pk[32];
  snprintf(pk, sizeof(pk), "%d:%d", program, bank);
  auto it = h.presetZones.find(pk);
  if (it == h.presetZones.end())
    it = h.presetZones.emplace(pk, parsePresetZones(h, program, bank)).first;
  if (!it->second.has_value()) return std::nullopt;
  const std::vector<Sf2Zone>& zones = *it->second;

  const Sf2Zone* zp = sf2PickZone(zones, key, vel);
  if (!zp) return std::nullopt;
  const Sf2Zone& z = *zp;
  const Sf2Sample& s = sf2GetSample(h, z, sr);

  const int len = std::max(2, static_cast<int>(std::round(durSec * sr)));
  const int relN = static_cast<int>(std::round(releaseSec * sr));
  const int total = len + relN;
  std::vector<double> out(total, 0.0);

  const double semi =
      (key - static_cast<double>(s.rootKey)) + z.coarse + z.fine / 100.0;
  const double ratio =
      std::pow(2.0, semi / 12.0) * (static_cast<double>(s.sr) / sr);
  const double gain = std::pow(10.0, -z.atten / 200.0) * gainMul;

  const int loopLen =
      static_cast<int>(s.loopEnd) - static_cast<int>(s.loopStart);
  const bool useLoop = loopLen > 4 && (s.modes & 1) != 0;
  const std::vector<double>& xs = s.x;
  double pos = 0;
  for (int i = 0; i < total; i++) {
    double p0 = pos;
    if (useLoop && p0 >= static_cast<double>(s.loopEnd))
      p0 = static_cast<double>(s.loopStart) +
           std::fmod(p0 - static_cast<double>(s.loopStart),
                     static_cast<double>(loopLen));
    if (p0 >= static_cast<double>(xs.size())) break;
    const int i0 = static_cast<int>(std::floor(p0));
    const int i1 = (i0 + 1 < static_cast<int>(xs.size()))
                       ? i0 + 1
                       : (useLoop ? static_cast<int>(s.loopStart) : i0);
    const double fr = p0 - i0;
    const double v = xs[i0] * (1 - fr) + xs[i1] * fr;
    double env;
    if (envMode == "sample") {
      env =
          i < len
              ? 1.0
              : std::pow(1.0 - (i - len) / static_cast<double>(relN ? relN : 1),
                         1.5);
    } else {
      if (i < len)
        env = std::sin(JS_PI * 0.5 * (i + 1) / static_cast<double>(len + 1));
      else
        env = std::pow(1.0 - (i - len) / static_cast<double>(relN ? relN : 1),
                       1.5);
    }
    out[i] = v * env * gain;
    pos += ratio * (o.fMods && static_cast<size_t>(i) < o.fMods->size()
                        ? (*o.fMods)[i]
                        : 1.0);
  }
  return out;
}

// 进程级缓存：load 一次（61.8MB），shared 复用 0 拷贝
static std::map<std::string, std::shared_ptr<const Sf2Handle>> g_sf2Cache;

std::shared_ptr<const Sf2Handle> loadSf2(const std::string& path) {
  auto it = g_sf2Cache.find(path);
  if (it != g_sf2Cache.end()) return it->second;
  std::shared_ptr<const Sf2Handle> r;
  // ★loadSf2 的 path 是 UTF-8（含中文目录「乐器库/资源」）——Windows 系统码页
  // GBK 下 fopen 打不开，
  //   用 filesystem::u8path 转宽字符走 _wfopen 等价通道。
  std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
  if (f) {
    auto h = std::make_shared<Sf2Handle>();
    f.seekg(0, std::ios::end);
    const std::streamoff sz = f.tellg();
    f.seekg(0, std::ios::beg);
    if (sz > 0) {
      h->buf.resize(static_cast<size_t>(sz));
      f.read(reinterpret_cast<char*>(h->buf.data()), sz);
      if (f.gcount() == sz && parseLayout(h->buf, h->layout)) r = h;
    }
  }
  g_sf2Cache[path] = r;
  return r;
}

}  // namespace supercharm::engine
