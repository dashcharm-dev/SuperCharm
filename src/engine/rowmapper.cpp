// engine/rowmapper.cpp —— ④b 第 8e 批：row-mapper.js 逐行移植（默认路径无 env
// 开关）
#include "supercharm/engine/rowmapper.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace supercharm::engine {
namespace {

const double NAN_D = std::numeric_limits<double>::quiet_NaN();
const double DEFAULT_EDGE = 0.09375;

// ---------- JS 语义小工具 ----------
bool jvBool2(const Jv* v) {
  return v && (v->t == Jv::BOOL ? v->b : (v->t == Jv::NUM && v->n != 0));
}

// 安全取键（n 非 OBJ → nullptr；JS 对非对象取属性=undefined）
const Jv* nk(const Jv& n, const char* k) {
  return n.t == Jv::OBJ ? n.get(k) : nullptr;
}
const Jv* getObj(const Jv* o, const char* k) {
  if (!o || o->t != Jv::OBJ) return nullptr;
  return o->get(k);
}
const Jv* getArr(const Jv* o, const char* k) {
  const Jv* v = getObj(o, k);
  return (v && v->t == Jv::ARR) ? v : nullptr;
}

// Number(x)：NUM → n；STR → 整串可解析则 strtod（空串/纯空白 → 0）；BOOL →
// 0/1；其它 NaN
double jsNumber(const Jv* v) {
  if (!v) return NAN_D;
  if (v->t == Jv::NUM) return v->n;
  if (v->t == Jv::STR) {
    const std::string& s = v->s;
    size_t a = 0, b = s.size();
    while (a < b &&
           (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r'))
      a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' ||
                     s[b - 1] == '\r'))
      b--;
    if (a == b) return 0;
    char* end = nullptr;
    const double v2 = std::strtod(s.c_str() + a, &end);
    if (end != s.c_str() + b) return NAN_D;
    return v2;
  }
  if (v->t == Jv::BOOL) return v->b ? 1 : 0;
  return NAN_D;
}
// Number(x) || 0（NaN/±0 → 0；Infinity 保留）
double numOr0(const Jv* v) {
  const double x = jsNumber(v);
  return (x == 0 || std::isnan(x)) ? 0.0 : x;
}
// typeof x === 'number' && Number.isFinite(x) ? x : fallback
double numIfFinite(const Jv* v, double fallback) {
  return (v && v->t == Jv::NUM && std::isfinite(v->n)) ? v->n : fallback;
}

// JS String(number)：最短往返（%.17g 不行——0.1 要是 "0.1"）
std::string jsNumToString(double x) {
  if (std::isnan(x)) return "NaN";
  if (std::isinf(x)) return x > 0 ? "Infinity" : "-Infinity";
  if (x == 0) return "0";
  char buf[64];
  for (int prec = 1; prec <= 17; prec++) {
    std::snprintf(buf, sizeof buf, "%.*g", prec, x);
    if (std::strtod(buf, nullptr) == x) break;
  }
  return buf;
}

// String(x || '')（truthy 原样 String()，falsy → ''）
std::string strOrEmpty(const Jv* v) {
  if (!v) return "";
  if (v->t == Jv::STR) return v->s;
  if (v->t == Jv::NUM) return v->n == 0 ? "" : jsNumToString(v->n);
  if (v->t == Jv::BOOL) return v->b ? "true" : "";
  return "";
}

std::string trimStr(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r'))
    a++;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' ||
                   s[b - 1] == '\r'))
    b--;
  return s.substr(a, b - a);
}

// ---------- evalCurve（row-mapper.js R4102，前端 _2694
// 曲线逐字复现）----------
double evalCurvePoint(const Jv& p, double x) {
  const double s = jsNumber(p.get("m开始x")), k = jsNumber(p.get("m峰的x")),
               e = jsNumber(p.get("m结束x"));
  if (x <= s || x >= e) return 0;
  double t, sharp;
  if (x <= k) {
    t = std::fabs(k - s) < 1e-12 ? 0 : -3.141592653589793 * (k - x) / (k - s);
    sharp = jsNumber(p.get("m左尖锐"));
  } else {
    t = std::fabs(k - e) < 1e-12 ? 0 : 3.141592653589793 * (x - k) / (e - k);
    sharp = jsNumber(p.get("m右尖锐"));
  }
  double v = (1 + std::cos(t)) / 2;
  v = std::pow(v, sharp);
  v *= jsNumber(p.get("m峰值"));
  const Jv* inc = p.get("m增加");
  if (!(inc && inc->t == Jv::BOOL && inc->b)) v = -v;
  return v;
}

double evalCurve(const Jv* filterJson, double x) {
  double sum = 0;
  const Jv* a = getArr(filterJson, "控制点数组");
  if (a) {
    for (const Jv& p : a->a) {
      if (p.t != Jv::OBJ) continue;
      const double s = jsNumber(p.get("m开始x")), e = jsNumber(p.get("m结束x"));
      if (s <= x && x <= e) sum += evalCurvePoint(p, x);
    }
  }
  return sum;
}

// resolveRowTone(project, rowJson)：角色[0] 名 → 音色 按名解析；解析不到回落
// 音色[0]
const Jv* resolveRowTone(const Jv& project, const Jv& rowJson) {
  const Jv* arr = getArr(&project, "音色");
  if (!arr || arr->a.empty()) return nullptr;
  const Jv* names = getArr(&rowJson, "角色");
  std::string want;
  if (names && !names->a.empty()) want = trimStr(strOrEmpty(&names->a[0]));
  if (!want.empty()) {
    for (const Jv& t : arr->a) {
      if (t.t != Jv::OBJ) continue;
      if (trimStr(strOrEmpty(t.get("名称"))) == want) return &t;
    }
  }
  return &arr->a[0];
}

// projectToneToVoiceParams（Number() 语义，可 NaN）
Jv toneParams(const Jv* t) {
  Jv o;
  o.t = Jv::OBJ;
  auto num = [&](const char* k) {
    return Jv::num(jsNumber(t ? t->get(k) : nullptr));
  };
  o.o.emplace_back("formantWidth", num("共振峰宽度"));
  o.o.emplace_back("highFormantShift", num("高阶共振峰频谱位置"));
  o.o.emplace_back("height", num("身高"));
  o.o.emplace_back("preserveLowHarmonics",
                   Jv::boolean(jvBool2(t ? t->get("保留低倍频") : nullptr)));
  o.o.emplace_back("firstHarmonicGain", num("第一倍频振幅"));
  o.o.emplace_back("secondHarmonicGain", num("第二倍频振幅"));
  o.o.emplace_back("filterFollowsFrequency",
                   Jv::boolean(jvBool2(t ? t->get("滤波跟随频率") : nullptr)));
  return o;
}

// toneToTimbreFilter(t0, bandCount)：无曲线 → nullopt；跟随频率 →
// {harmonic,points,length}；否则 1000 带数组
std::optional<Jv> toneToTimbreFilter(const Jv* t0, double bandCount) {
  if (!t0 || t0->t != Jv::OBJ) return std::nullopt;
  const Jv* f = getObj(t0, "滤波");
  const Jv* cps = getArr(f, "控制点数组");
  if (!cps || cps->a.empty()) return std::nullopt;
  if (jvBool2(t0->get("滤波跟随频率"))) {
    Jv o;
    o.t = Jv::OBJ;
    o.o.emplace_back("harmonic", Jv::boolean(true));
    o.o.emplace_back("points", Jv(*cps));
    o.o.emplace_back("length", Jv::num((double)cps->a.size()));
    return o;
  }
  Jv g;
  g.t = Jv::ARR;
  g.a.reserve((size_t)bandCount);
  for (double b = 0; b < bandCount; b++)
    g.a.push_back(Jv::num(1 + evalCurve(f, 8 * (b + 0.5))));
  return g;
}

struct ParsedInstrument {
  int prog = 0;
  int pitch = -1;  // 固定音高（"154,43" 的第二段；无则 -1）
  bool hasPitch = false;
};

// exe 实测：取最后一个 ✾ 后段。
//   "MidiInstrument✾defalult✾10"   → prog 10
//   "MidiInstrument✾defalult✾"      → prog 0（默认乐器）
//   "MidiInstrument✾defalult✾154,43" → prog 154 + 固定音高 43（prog≥128
//   走鼓通道 9）
std::optional<ParsedInstrument> parseInstrumentProgram(const std::string& s) {
  if (s.empty()) return std::nullopt;
  const std::string star = "\xE2\x9C\xBE";  // ✾ U+273E
  const size_t pos = s.rfind(star);
  if (pos == std::string::npos) return std::nullopt;
  size_t i = pos + star.size();
  auto ws = [&](size_t& j) {
    while (j < s.size() &&
           (s[j] == ' ' || s[j] == '\t' || s[j] == '\n' || s[j] == '\r'))
      j++;
  };
  auto parseInt = [&](size_t& j, int& out) -> bool {
    ws(j);
    const size_t numStart = j;
    if (j < s.size() && (s[j] == '-' || s[j] == '+')) j++;
    const size_t digStart = j;
    while (j < s.size() && std::isdigit((unsigned char)s[j])) j++;
    if (j == digStart) return false;
    out =
        (int)std::strtol(s.substr(numStart, j - numStart).c_str(), nullptr, 10);
    return true;
  };
  ParsedInstrument r;
  ws(i);
  if (i < s.size() && s[i] != ',') {
    if (!parseInt(i, r.prog)) return std::nullopt;
  }
  ws(i);
  if (i < s.size() && s[i] == ',') {
    i++;
    int pv = 0;
    if (parseInt(i, pv)) {
      r.pitch = pv;
      r.hasPitch = true;
    }
  }
  ws(i);
  if (i != s.size()) return std::nullopt;
  return r;
}

void pushField(Jv& o, const char* k, Jv v) {
  o.o.emplace_back(k, std::move(v));
}

Jv techniquesArray(const Jv& rowJson, double beatToSec) {
  Jv arr;
  arr.t = Jv::ARR;
  const Jv* techs = getArr(&rowJson, "技巧");
  if (!techs) return arr;
  for (const Jv& t : techs->a) {
    if (t.t != Jv::OBJ) continue;
    auto num2 = [&](const char* k) {
      return Jv::num(numIfFinite(t.get(k), 0));
    };
    Jv o;
    o.t = Jv::OBJ;
    pushField(o, "type", Jv::str(strOrEmpty(t.get("类型"))));
    pushField(o, "start", Jv::num(numIfFinite(t.get("开始"), 0) * beatToSec));
    pushField(
        o, "peakAt", Jv::num(numIfFinite(t.get("峰的时间"), 0) * beatToSec));
    pushField(o, "end", Jv::num(numIfFinite(t.get("结束"), 0) * beatToSec));
    pushField(o, "peak", num2("峰值"));
    pushField(o, "sharp", num2("峰尖锐"));
    pushField(o, "increase", Jv::boolean(jvBool2(t.get("频率增加"))));
    {
      const Jv* v = t.get("强度增加");
      if (!v || v->t == Jv::NUL)
        pushField(o, "strengthIncrease", Jv::nil());
      else
        pushField(o, "strengthIncrease", Jv::boolean(jvBool2(v)));
    }
    pushField(o, "rate", num2("颤音速度"));
    pushField(o, "phase", num2("颤音相位"));
    pushField(o, "rateGradient", num2("颤音速度渐变"));
    pushField(o, "sineRatio", num2("颤音正弦比例"));
    pushField(o,
              "echoDelaySec",
              Jv::num(numIfFinite(t.get("回音延迟"), 0) * beatToSec));
    pushField(o,
              "echoDurSec",
              Jv::num(numIfFinite(t.get("回音持续"), 0) * beatToSec));
    pushField(o, "echoStartFreq", num2("回音开始频率"));
    pushField(o, "echoEndFreq", num2("回音结束频率"));
    pushField(o, "echoShape", num2("回音形状"));
    pushField(o, "beatSec", Jv::num(beatToSec));
    arr.a.push_back(std::move(o));
  }
  return arr;
}

}  // namespace

std::optional<Jv> projectRowToEngineRow(const Jv& rowJson, const Jv& project) {
  if (rowJson.t != Jv::OBJ || project.t != Jv::OBJ) return std::nullopt;

  // ---- notes（简化格式：任一音符缺 音节发音 对象 ⇒ 休止音符整体剔除）----
  std::vector<const Jv*> notes;
  if (const Jv* a = getArr(&rowJson, "音符"))
    for (const Jv& n : a->a) notes.push_back(&n);
  bool simplifiedRow = false;
  for (const Jv* n : notes) {
    const Jv* syl = nk(*n, "音节发音");
    if (!(syl && syl->t == Jv::OBJ)) {
      simplifiedRow = true;
      break;
    }
  }
  if (simplifiedRow) {
    std::vector<const Jv*> kept;
    for (const Jv* n : notes) {
      const Jv* syl = nk(*n, "音节发音");
      if (syl && syl->t != Jv::OBJ) syl = nullptr;
      const bool sylRest = syl && jvBool2(syl->get("休止符"));
      const bool topRest = !syl && jvBool2(nk(*n, "休止符"));
      if (!(sylRest || topRest)) kept.push_back(n);
    }
    notes.swap(kept);
  }

  // ---- bpm → beatToSec（Number(x) || 120）----
  double bpm = numOr0(rowJson.get("每分钟拍数"));
  if (bpm == 0 || std::isnan(bpm)) bpm = 120;
  const double beatToSec = 60 / bpm;

  const size_t nn = notes.size();
  Jv diction;
  diction.t = Jv::OBJ;
  Jv baked;
  baked.t = Jv::OBJ;
  Jv phonemes;
  phonemes.t = Jv::OBJ;
  Jv coreCont;
  coreCont.t = Jv::OBJ;
  Jv following;
  following.t = Jv::OBJ;
  for (size_t idx = 0; idx < nn; idx++) {
    const Jv& n = *notes[idx];
    const std::string key = "n" + std::to_string(idx);
    const Jv* syl = nk(n, "音节发音");
    if (syl && syl->t != Jv::OBJ) syl = nullptr;
    const Jv* det = syl ? syl->get("发音详细参数") : nullptr;
    if (det && det->t != Jv::OBJ) det = nullptr;

    // diction（attack/release 缺省 DEFAULT_EDGE 拍；earlyEnd 缺省 0；滑音率
    // Number||0、时长缺省 DEFAULT_EDGE 拍）
    {
      Jv d;
      d.t = Jv::OBJ;
      const Jv* atkV = nk(n, "左侧吐字建立耗时");
      const Jv* relV = nk(n, "右侧吐字消失耗时");
      const Jv* eeV = nk(n, "右侧吐字提前结束");
      pushField(d,
                "attack",
                Jv::num((atkV && atkV->t == Jv::NUM && std::isfinite(atkV->n)
                             ? atkV->n
                             : DEFAULT_EDGE) *
                        beatToSec));
      pushField(d,
                "release",
                Jv::num((relV && relV->t == Jv::NUM && std::isfinite(relV->n)
                             ? relV->n
                             : DEFAULT_EDGE) *
                        beatToSec));
      pushField(
          d,
          "earlyEnd",
          Jv::num(
              (eeV && eeV->t == Jv::NUM && std::isfinite(eeV->n) ? eeV->n : 0) *
              beatToSec));
      pushField(
          d, "leftDropRate", Jv::num(numOr0(nk(n, "左侧频率沿着吐字降低率"))));
      pushField(
          d, "rightDropRate", Jv::num(numOr0(nk(n, "右侧频率沿着吐字降低率"))));
      const Jv* lds = nk(n, "左侧频率沿着吐字降低时长");
      const Jv* rds = nk(n, "右侧频率沿着吐字降低时长");
      pushField(d,
                "leftDropSec",
                Jv::num((lds && lds->t == Jv::NUM && std::isfinite(lds->n)
                             ? lds->n
                             : DEFAULT_EDGE) *
                        beatToSec));
      pushField(d,
                "rightDropSec",
                Jv::num((rds && rds->t == Jv::NUM && std::isfinite(rds->n)
                             ? rds->n
                             : DEFAULT_EDGE) *
                        beatToSec));
      diction.o.emplace_back(key, std::move(d));
    }

    // bakedStages（数组即发 {core:[…]}，含空数组——JS 空数组 truthy）
    {
      const Jv* segs = det ? det->get("核心发音小段数组") : nullptr;
      if (segs && segs->t == Jv::ARR) {
        Jv b;
        b.t = Jv::OBJ;
        b.o.emplace_back("core", Jv(*segs));
        baked.o.emplace_back(key, std::move(b));
      } else {
        baked.o.emplace_back(key, Jv::nil());
      }
    }

    // _notePhonemes（休止音符跳过；String(x||'')）
    if (!(syl && jvBool2(syl->get("休止符")))) {
      Jv p;
      p.t = Jv::OBJ;
      pushField(
          p, "o", Jv::str(strOrEmpty(syl ? syl->get("左核心辅音") : nullptr)));
      pushField(
          p, "nuc", Jv::str(strOrEmpty(syl ? syl->get("核心元音") : nullptr)));
      pushField(
          p, "c", Jv::str(strOrEmpty(syl ? syl->get("右核心辅音") : nullptr)));
      pushField(
          p, "la", Jv::str(strOrEmpty(syl ? syl->get("左附属辅音") : nullptr)));
      pushField(
          p, "ra", Jv::str(strOrEmpty(syl ? syl->get("右附属辅音") : nullptr)));
      phonemes.o.emplace_back(key, std::move(p));
    }

    // _coreContinuation（普通声带音段；找不到回落 segs[0]；无 segs → null）
    {
      const Jv* segs = det ? det->get("核心发音小段数组") : nullptr;
      if (segs && segs->t != Jv::ARR) segs = nullptr;
      const Jv* core = nullptr;
      if (segs && !segs->a.empty()) {
        for (const Jv& x : segs->a) {
          if (x.t != Jv::OBJ) continue;
          const Jv* ty = x.get("类型");
          if (ty && ty->t == Jv::STR && ty->s == "普通声带音") {
            core = &x;
            break;
          }
        }
        if (!core) core = &segs->a[0];
      }
      if (core) {
        Jv c;
        c.t = Jv::OBJ;
        pushField(c, "fromLeft", Jv::boolean(jvBool2(core->get("继续"))));
        pushField(c, "toRight", Jv::boolean(jvBool2(core->get("待续"))));
        coreCont.o.emplace_back(key, std::move(c));
      } else {
        coreCont.o.emplace_back(key, Jv::nil());
      }
    }

    // _followingTransitions（后面的音节过度发音小段）
    {
      const Jv* seg = det ? det->get("后面的音节过度发音小段") : nullptr;
      if (!seg || seg->t != Jv::OBJ) {
        following.o.emplace_back(key, Jv::nil());
      } else {
        Jv f;
        f.t = Jv::OBJ;
        pushField(
            f, "enabled", Jv::boolean(jvBool2(seg->get("用于过度时使能"))));
        pushField(f,
                  "duration",
                  Jv::num(jsNumber(seg->get("持续时间"))));  // Number()——可 NaN
        pushField(
            f, "continuesFromLeft", Jv::boolean(jvBool2(seg->get("继续"))));
        pushField(
            f, "continuesToRight", Jv::boolean(jvBool2(seg->get("待续"))));
        {
          const Jv* v = seg->get("开始音标");
          pushField(f, "startKey", v ? Jv(*v) : Jv::nil());
        }
        {
          const Jv* v = seg->get("结束音标");
          pushField(f, "endKey", v ? Jv(*v) : Jv::nil());
        }
        {
          const Jv* v = seg->get("开始控制点时间");
          pushField(f, "startControlTime", Jv::num(jsNumber(v)));
        }
        {
          const Jv* v = seg->get("开始控制点频率");
          pushField(f, "startControlFreq", Jv::num(jsNumber(v)));
        }
        {
          const Jv* v = seg->get("结束控制点时间");
          pushField(f, "endControlTime", Jv::num(jsNumber(v)));
        }
        {
          const Jv* v = seg->get("结束控制点频率");
          pushField(f, "endControlFreq", Jv::num(jsNumber(v)));
        }
        {
          const Jv* v = seg->get("音量包络");
          pushField(
              f, "volumeEnvelope", (v && v->t != Jv::NUL) ? Jv(*v) : Jv::nil());
        }
        following.o.emplace_back(key, std::move(f));
      }
    }
  }

  // ---- _1164（拍→秒；isRest=音节发音.休止符 ||
  // 顶层休止符；_coda=右核心辅音非空串）----
  Jv n1164;
  n1164.t = Jv::ARR;
  for (size_t idx = 0; idx < nn; idx++) {
    const Jv& n = *notes[idx];
    const Jv* syl = nk(n, "音节发音");
    if (syl && syl->t != Jv::OBJ) syl = nullptr;
    const bool isRest =
        (syl && jvBool2(syl->get("休止符"))) || jvBool2(nk(n, "休止符"));
    std::string lyric;
    if (!isRest) {
      lyric = strOrEmpty(syl ? syl->get("音符显示") : nullptr);
      if (lyric.empty()) lyric = strOrEmpty(nk(n, "歌词"));
    }
    Jv e;
    e.t = Jv::OBJ;
    {
      const Jv* v = nk(n, "音高");
      pushField(e, "_1634", Jv::num(v && v->t == Jv::NUM ? v->n : 60));
    }
    {
      const Jv* v = nk(n, "时长");
      pushField(
          e, "_1635", Jv::num((v && v->t == Jv::NUM ? v->n : 0) * beatToSec));
    }
    {
      const Jv* v = nk(n, "左侧过度时长");
      pushField(
          e, "_2426", Jv::num((v && v->t == Jv::NUM ? v->n : 0) * beatToSec));
    }
    {
      const Jv* v = nk(n, "右侧过度时长");
      pushField(
          e, "_2427", Jv::num((v && v->t == Jv::NUM ? v->n : 0) * beatToSec));
    }
    {
      Jv s;
      s.t = Jv::OBJ;
      pushField(s, "_1622", Jv::boolean(isRest));
      pushField(s, "_1640", Jv::str(lyric));
      pushField(e, "_1621", std::move(s));
    }
    pushField(e, "_1637", Jv::boolean(jvBool2(nk(n, "连音"))));
    {
      const std::string coda =
          strOrEmpty(syl ? syl->get("右核心辅音") : nullptr);
      pushField(e, "_coda", Jv::boolean(!coda.empty()));
    }
    n1164.a.push_back(std::move(e));
  }

  // ---- 行角色音色（resolveRowTone →
  // _voiceSlots/_timbreFilter/_voiceName）----
  const Jv* tone = resolveRowTone(project, rowJson);
  Jv voiceSlots;
  voiceSlots.t = Jv::NUL;
  Jv timbreFilter;
  timbreFilter.t = Jv::NUL;
  std::string voiceName;
  if (tone) {
    voiceName = strOrEmpty(tone->get("名称"));
    const Jv params = toneParams(tone);
    bool allFinite = true;
    for (const char* k : {"formantWidth",
                          "highFormantShift",
                          "height",
                          "firstHarmonicGain",
                          "secondHarmonicGain"}) {
      if (!std::isfinite(jsNumber(params.get(k)))) {
        allFinite = false;
        break;
      }
    }
    if (allFinite) {
      voiceSlots.t = Jv::ARR;
      for (int k = 0; k < 5; k++) voiceSlots.a.push_back(Jv(params));
    }
    if (auto tf = toneToTimbreFilter(tone, 1000)) timbreFilter = std::move(*tf);
  }

  // ---- 乐器槽（5 槽；'✾<prog>[,<固定音高>]'；"" = 空槽）----
  const bool instrumental = jvBool2(rowJson.get("纯音乐"));
  double midiProgram = 0;
  bool haveFirstInst = false;
  Jv midiSlots;
  midiSlots.t = Jv::ARR;
  Jv midiPrograms;
  midiPrograms.t = Jv::NUL;
  Jv midiPitches;
  midiPitches.t = Jv::NUL;
  {
    const Jv* raw = rowJson.get("乐器");
    std::vector<std::string> insList(5);
    if (raw && raw->t == Jv::ARR) {
      for (size_t k = 0; k < raw->a.size() && k < 5; k++)
        if (raw->a[k].t == Jv::STR) insList[k] = raw->a[k].s;
    } else if (raw && raw->t == Jv::STR) {
      insList[0] = raw->s;
    }
    std::vector<double> progs, pitches;
    for (size_t k = 0; k < 5; k++) {
      if (insList[k].empty()) {
        midiSlots.a.push_back(Jv::nil());
        continue;
      }
      auto pr = parseInstrumentProgram(insList[k]);
      if (!pr.has_value()) {
        midiSlots.a.push_back(Jv::nil());
        continue;
      }
      Jv obj;
      obj.t = Jv::OBJ;
      pushField(obj, "prog", Jv::num((double)pr->prog));
      pushField(obj, "pitch", Jv::num(pr->hasPitch ? (double)pr->pitch : -1.0));
      midiSlots.a.push_back(std::move(obj));
      if (!haveFirstInst) {
        midiProgram = (double)pr->prog;
        haveFirstInst = true;
      }
      progs.push_back((double)pr->prog);
      pitches.push_back(pr->hasPitch ? (double)pr->pitch : -1.0);
    }
    if (!progs.empty()) {
      midiPrograms.t = Jv::ARR;
      midiPitches.t = Jv::ARR;
      for (double p : progs) midiPrograms.a.push_back(Jv::num(p));
      for (double p : pitches) midiPitches.a.push_back(Jv::num(p));
    }
  }

  // ---- 组装 ----
  Jv out;
  out.t = Jv::OBJ;
  {
    const Jv* v = rowJson.get("当前音节开始的清擦音放在前面的音节");
    pushField(out, "_1159", Jv::boolean(!(v && v->t == Jv::BOOL && !v->b)));
  }
  {
    const Jv* v = rowJson.get("声乐曲清擦相对音量");
    pushField(
        out,
        "_cfRelativeGain",
        Jv::num((v && v->t == Jv::NUM && std::isfinite(v->n)) ? v->n : 1));
  }
  pushField(out, "_1164", std::move(n1164));
  pushField(out, "_beatToSec", Jv::num(beatToSec));
  pushField(out, "_dictionEdgeSeconds", std::move(diction));
  pushField(out, "_bakedStages", std::move(baked));
  pushField(out, "_notePhonemes", std::move(phonemes));
  pushField(out, "_followingTransitions", std::move(following));
  pushField(out, "_coreContinuation", std::move(coreCont));
  pushField(out, "_techniques", techniquesArray(rowJson, beatToSec));
  pushField(out, "_voiceSlots", std::move(voiceSlots));
  pushField(out, "_timbreFilter", std::move(timbreFilter));
  pushField(out, "_voiceName", Jv::str(voiceName));
  pushField(out, "_instrumental", Jv::boolean(instrumental));
  pushField(out, "_midiProgram", Jv::num(midiProgram));
  pushField(out, "_midiPrograms", std::move(midiPrograms));
  pushField(out, "_midiPitches", std::move(midiPitches));
  pushField(out, "_midiSlots", std::move(midiSlots));
  return out;
}

std::optional<Jv> projectToneToVoiceSlots(const Jv& project) {
  const Jv* arr = getArr(&project, "音色");
  if (!arr || arr->a.empty() || arr->a[0].t != Jv::OBJ) return std::nullopt;
  const Jv params = toneParams(&arr->a[0]);
  Jv out;
  out.t = Jv::ARR;
  for (int k = 0; k < 5; k++) out.a.push_back(Jv(params));
  return out;
}

}  // namespace supercharm::engine
