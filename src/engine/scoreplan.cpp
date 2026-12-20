// engine/scoreplan.cpp —— ④b 第 7a/7b 批：onset 族 + spec 族 + expander 几何族
// + buildPhonemeSeconds
// （逐行对齐 offline-engine.js 3300-3358 / 3562-3665 / 4386-4468 /
// 4469-5088；默认路径固化）
#include "supercharm/engine/scoreplan.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "supercharm/engine/planning.h"  // allocateDurations / transitionShare

namespace supercharm::engine {
namespace {

const double NAN_D = std::numeric_limits<double>::quiet_NaN();

// VOICED_ONSET_SPAN 默认开（ALLSING_VOICED_ONSET_SPAN === '0'
// 才关；offline-engine.js:3300）
constexpr bool VOICED_ONSET_SPAN = true;

// SPAN_ONSET_TYPES（offline-engine.js:3303）
bool isSpanOnsetType(const std::string& t) {
  return t == "爆破清音" || t == "英语bglr清擦音" || t == "清摩擦音" ||
         t == "破擦音" || t == "清辅音后的浊辅音" || t == "爆破声带音" ||
         t == "_9548" || t == "_9549";
}

// g2p
// 符号表里没有的音素（offline-engine.js:3620-3621，供按角色定自然时长的兜底分类）
const char* IPA_EXTRA_SYMBOLS[] = {
    "ʋ", "ɔ", "w", "j", "ɹ", "ɪ", "ʊ", "ɐ", "ʌ", "ɒ", "ɵ", "ɘ", "ɚ", "ɝ",
    "ɶ", "œ", "ø", "ʉ", "æ", "ɜ", "ɨ", "ɯ", "ᵭ", "Ȝ", "ɀ", "ɫ", "ռ",
};

// JS String.prototype.trim()（域收敛：ASCII 空白）
std::string jsTrim(const std::string& s) {
  size_t b = 0, e = s.size();
  while (b < e && static_cast<unsigned char>(s[b]) <= ' ') b++;
  while (e > b && static_cast<unsigned char>(s[e - 1]) <= ' ') e--;
  return s.substr(b, e - b);
}

// UTF-8 code point 数（= JS UTF-16 code unit 数，域内全 BMP）
size_t cpLen(const std::string& s) {
  size_t n = 0;
  for (unsigned char c : s)
    if ((c & 0xC0) != 0x80) n++;
  return n;
}

// JS s.startsWith(sym, i)（BMP 域：UTF-8 字节前缀匹配）
bool startsAt(const std::string& s, const std::string& sym, size_t byteIdx) {
  return s.compare(byteIdx, sym.size(), sym) == 0;
}

bool containsAny(const std::string& s,
                 std::initializer_list<const char*> subs) {
  for (const char* k : subs)
    if (s.find(k) != std::string::npos) return true;
  return false;
}

// UTF-8 首 code point
unsigned cpFirst(const std::string& s) {
  if (s.empty()) return 0;
  unsigned cp = static_cast<unsigned char>(s[0]);
  if (cp < 0x80) return cp;
  size_t len = 1;
  if ((cp & 0xE0) == 0xC0) {
    cp &= 0x1F;
    len = 2;
  } else if ((cp & 0xF0) == 0xE0) {
    cp &= 0x0F;
    len = 3;
  } else if ((cp & 0xF8) == 0xF0) {
    cp &= 0x07;
    len = 4;
  }
  for (size_t k = 1; k < len && k < s.size(); k++)
    cp = (cp << 6) | (static_cast<unsigned char>(s[k]) & 0x3F);
  return cp;
}

// subGeos[note] || [1]
std::vector<double> geosOf(const BuildPhonemeOpts& o, const std::string& id) {
  auto it = o.onsetSubGeos.find(id);
  if (it == o.onsetSubGeos.end() || it->second.empty()) return {1.0};
  std::vector<double> out;
  for (const auto& g : it->second) out.push_back(g.has_value() ? *g : NAN_D);
  return out;
}

}  // namespace

bool isVoicedOnsetType(const std::optional<std::string>& stageType) {
  return stageType.has_value() &&
         (*stageType == "浊辅音" || *stageType == "浊辅音过度到元音");
}

std::string stageSpanKind(const std::optional<std::string>& stageType) {
  if (!stageType.has_value()) return "core";
  if (*stageType == "过度声带音") return "transition";
  return isSpanOnsetType(*stageType) ? "onset" : "core";
}

std::map<std::string, std::vector<std::optional<double>>> onsetSubGeometries(
    const std::vector<StageRecIn>& recs) {
  std::map<std::string, std::vector<std::optional<double>>> out;
  std::map<std::string, bool>
      collecting;  // true = 已遇 core（JS collecting[k] === false）
  for (const StageRecIn& r : recs) {
    const auto cIt = collecting.find(r.note);
    if (cIt != collecting.end() && cIt->second)
      continue;  // collecting[noteId] === false
    // leadingVoiced = VOICED_ONSET_SPAN && collecting[noteId] === undefined &&
    // isVoicedOnsetType(...)
    const bool leadingVoiced = VOICED_ONSET_SPAN && cIt == collecting.end() &&
                               isVoicedOnsetType(r.stageType);
    if (!leadingVoiced && stageSpanKind(r.stageType) == "core") {
      collecting[r.note] = true;
      continue;
    }
    if (r.isFollowingTransition) continue;
    out[r.note].push_back(r.geo);
  }
  return out;
}

std::map<std::string, std::vector<double>> onsetCfRatios(
    const std::vector<StageRecIn>& recs) {
  std::map<std::string, std::vector<double>> out;
  std::map<std::string, bool> collecting;
  for (const StageRecIn& r : recs) {
    const auto cIt = collecting.find(r.note);
    if (cIt != collecting.end() && cIt->second) continue;
    if (stageSpanKind(r.stageType) == "core") {
      collecting[r.note] = true;
      continue;
    }
    if (r.isFollowingTransition) continue;
    // Number(r.geo) || 0：undefined/NaN/0 → 0
    const double g = (r.geo.has_value() && *r.geo != 0 && !std::isnan(*r.geo))
                         ? *r.geo
                         : 0.0;
    const double c =
        (r.cfGeo.has_value() && *r.cfGeo != 0 && !std::isnan(*r.cfGeo))
            ? *r.cfGeo
            : 0.0;
    out[r.note].push_back(g > 0 && c > g ? c / g : 1.0);
  }
  return out;
}

std::optional<std::vector<SpecEntry>> createAutomaticSpecs(
    const std::string& lyric, const G2p& g2p, const Lexicon& lexicon) {
  const auto lIt = lexicon.find(lyric);
  if (lIt == lexicon.end() || lIt->second.empty())
    return std::nullopt;  // throw 'Lexicon has no pinyin'
  const std::string& pinyin = lIt->second[0];
  const auto sIt = g2p.syllables.find(pinyin);
  if (sIt == g2p.syllables.end())
    return std::nullopt;  // throw 'g2p has no entry'
  const G2pSyllable& syl = sIt->second;
  std::vector<SpecEntry> out;
  out.reserve(syl.syms.size());
  for (size_t i = 0; i < syl.syms.size(); i++) {
    SpecEntry e;
    e.sym = syl.syms[i];
    e.roleName = i < syl.roles.size()
                     ? syl.roles[i]
                     : std::optional<std::string>(std::nullopt);
    // SPEC_ROLE_CODE = { Onset:'O', Nucleus:'N', Coda:'C' }（缺 → undefined）
    if (e.roleName.has_value()) {
      if (*e.roleName == "Onset")
        e.role = std::string("O");
      else if (*e.roleName == "Nucleus")
        e.role = std::string("N");
      else if (*e.roleName == "Coda")
        e.role = std::string("C");
    }
    const auto nIt = g2p.symbolNatural.find(e.sym);
    if (nIt != g2p.symbolNatural.end()) e.natural = nIt->second;
    const auto xIt = g2p.symbolStretch.find(e.sym);
    if (xIt != g2p.symbolStretch.end()) e.stretch = xIt->second;
    out.push_back(std::move(e));
  }
  return out;
}

std::optional<std::map<std::string, std::vector<SpecEntry>>> buildSpecTable(
    const std::vector<std::string>& lyrics,
    const G2p& g2p,
    const Lexicon& lexicon,
    const std::map<std::string, PhonemeFields>* fieldByLyric) {
  std::map<std::string, std::vector<SpecEntry>> out;
  std::vector<std::string> uniq;  // new Set(lyrics)：去重保序
  for (const std::string& ly : lyrics) {
    if (std::find(uniq.begin(), uniq.end(), ly) == uniq.end())
      uniq.push_back(ly);
  }
  for (const std::string& ly : uniq) {
    auto specs = createAutomaticSpecs(ly, g2p, lexicon);
    if (specs.has_value()) {
      out[ly] = std::move(*specs);
      continue;
    }
    const PhonemeFields* f = nullptr;
    if (fieldByLyric) {
      auto fIt = fieldByLyric->find(ly);
      if (fIt != fieldByLyric->end()) f = &fIt->second;
    }
    if (!f) return std::nullopt;  // throw e（无 field 覆盖）
    out[ly] = specFromPhonemeFields(*f, g2p);
  }
  return out;
}

std::vector<std::string> splitIpaSymbols(const std::optional<std::string>& str,
                                         const G2p& g2p) {
  const std::string s =
      str.has_value() ? *str : std::string();  // String(str || '')
  std::vector<std::string> alphabet;
  for (const auto& kv : g2p.symbolNatural) alphabet.push_back(kv.first);
  for (const char* extra : IPA_EXTRA_SYMBOLS) {
    const std::string k(extra);
    if (std::find(alphabet.begin(), alphabet.end(), k) == alphabet.end())
      alphabet.push_back(k);
  }
  // 稳定排序：按长度降序（JS Array.sort 稳定）
  std::stable_sort(alphabet.begin(),
                   alphabet.end(),
                   [](const std::string& a, const std::string& b) {
                     return cpLen(b) < cpLen(a);
                   });
  std::vector<std::string> out;
  size_t i = 0;
  while (i < s.size()) {
    std::string hit;
    for (const std::string& sym : alphabet) {
      if (sym.empty()) continue;
      if (startsAt(s, sym, i)) {
        hit = sym;
        break;
      }
    }
    if (!hit.empty()) {
      out.push_back(hit);
      i += hit.size();
    } else {
      // s[i]：取当前位置一个 code point（BMP 域 = 一个 UTF-16 code unit）
      size_t len = 1;
      const unsigned char c = static_cast<unsigned char>(s[i]);
      if ((c & 0xE0) == 0xC0)
        len = 2;
      else if ((c & 0xF0) == 0xE0)
        len = 3;
      else if ((c & 0xF8) == 0xF0)
        len = 4;
      out.push_back(s.substr(i, len));
      i += len;
    }
  }
  return out;
}

std::vector<SpecEntry> specFromPhonemeFields(const PhonemeFields& f,
                                             const G2p& g2p) {
  auto nat = [&](const std::string& sym, double dflt) {
    auto it = g2p.symbolNatural.find(sym);
    return it != g2p.symbolNatural.end()
               ? it->second
               : dflt;  // S[sym] != null ? S[sym] : dflt
  };
  auto str = [&](const std::string& sym, double dflt) {
    auto it = g2p.symbolStretch.find(sym);
    return it != g2p.symbolStretch.end() ? it->second : dflt;
  };
  std::vector<SpecEntry> out;
  // onset = trim(f.o) || trim(f.la)
  std::string onset = jsTrim(f.o.has_value() ? *f.o : std::string());
  if (onset.empty()) onset = jsTrim(f.la.has_value() ? *f.la : std::string());
  if (!onset.empty()) {
    SpecEntry e;
    e.sym = onset;
    e.roleName = std::string("Onset");
    e.role = std::string("O");
    e.natural = nat(onset, 0.07);
    e.stretch = str(onset, 0.0);
    out.push_back(std::move(e));
  }
  for (const std::string& sym : splitIpaSymbols(f.nuc, g2p)) {
    SpecEntry e;
    e.sym = sym;
    e.roleName = std::string("Nucleus");
    e.role = std::string("N");
    e.natural = nat(sym, 0.1);
    e.stretch = str(sym, 1.0);
    out.push_back(std::move(e));
  }
  // coda = trim(f.c) + trim(f.ra)（filter(Boolean) 后 join）
  const std::string coda = jsTrim(f.c.has_value() ? *f.c : std::string()) +
                           jsTrim(f.ra.has_value() ? *f.ra : std::string());
  if (!coda.empty()) {
    double natural = 0, stretch = 0;
    for (const std::string& sym : splitIpaSymbols(coda, g2p)) {
      natural += nat(sym, 0.07);
      stretch = std::fmax(stretch, str(sym, 0.0));
    }
    SpecEntry e;
    e.sym = coda;
    e.roleName = std::string("Coda");
    e.role = std::string("C");
    e.natural = natural;
    e.stretch = stretch;
    out.push_back(std::move(e));
  }
  return out;
}

// ---------- expander 几何族（EXPANDER_GEO 全 IL 字面常量，offline-engine.js
// 4391-4408）----------
namespace {

struct ExpanderGeo {
  double nucleus = 1000;
  double transition = 200;
  std::map<std::string, double> stop = {{"p", 7}, {"t", 10}};
  double stopDefault = 18;
  std::map<std::string, double> stopWordInitial = {{"p", 132}, {"t", 374}};
  double stopWordInitialDefault = 258;
  double burst = 97, burstWordInitialDefault = 97;
  std::map<std::string, double> burstWordInitial = {{"p", 140}};
  double clearExtraNonP = 24.25, clearExtraPNonI = 19.4,
         clearMulWordInitial = 1.25;
  double sibilantGeo = 500, sibilantClear = 625;
  double affricateFricGeo = 520, affricateFricGeoPlain = 33,
         affricateClear = 645, affricateClearPlain = 78;
  double sibilantVoicedGeo = 250, affricateVoicedGeo = 249.9812495312383;
};

const ExpanderGeo& expanderGeo() {
  static const ExpanderGeo G;
  return G;
}

// isAffricateIpa：/^t[ʂɕsʃ]/ —— 't' 后跟 ʂ(U+0282)/ɕ(U+0255)/s/ʃ(U+0283)
bool isAffricateIpa(const std::string& ipa) {
  if (ipa.empty() || ipa[0] != 't') return false;
  if (ipa.size() == 1) return false;
  const unsigned char c1 = static_cast<unsigned char>(ipa[1]);
  if (c1 < 0x80) return c1 == 's';  // ASCII 's'
  size_t len = 1;
  unsigned cp = c1;
  if ((c1 & 0xE0) == 0xC0) {
    cp &= 0x1F;
    len = 2;
  } else if ((c1 & 0xF0) == 0xE0) {
    cp &= 0x0F;
    len = 3;
  }
  for (size_t k = 1; k < len && 1 + k < ipa.size(); k++)
    cp = (cp << 6) | (static_cast<unsigned char>(ipa[1 + k]) & 0x3F);
  return cp == 0x0282 || cp == 0x0255 || cp == 0x0283;  // ʂ ɕ ʃ
}

double jsInterp(
    double lower, double upper, double lowerX, double upperX, double x) {
  return upperX == lowerX
             ? lower
             : lower + ((upper - lower) * (x - lowerX)) / (upperX - lowerX);
}

}  // namespace

std::optional<double> expanderStageGeometry(const std::string& ipa,
                                            const std::string& stageType,
                                            const ExpanderOpts& opts) {
  const ExpanderGeo& G = expanderGeo();
  if (stageType == "过度声带音") return G.transition;
  if (stageType == "普通声带音" || stageType == "浊辅音")
    return opts.prevBurstGeo.has_value() ? G.nucleus - *opts.prevBurstGeo
                                         : G.nucleus;
  if (stageType == "爆破清音") {
    if (opts.wordInitial) {
      auto it = G.stopWordInitial.find(ipa);
      return it != G.stopWordInitial.end() ? it->second
                                           : G.stopWordInitialDefault;
    }
    auto it = G.stop.find(ipa);
    return it != G.stop.end() ? it->second : G.stopDefault;
  }
  if (stageType == "爆破声带音") {
    if (opts.wordInitial) {
      auto it = G.burstWordInitial.find(ipa);
      return it != G.burstWordInitial.end() ? it->second
                                            : G.burstWordInitialDefault;
    }
    return G.burst;
  }
  if (stageType == "清摩擦音")
    return isAffricateIpa(ipa)
               ? (opts.aspirated ? G.affricateFricGeo : G.affricateFricGeoPlain)
               : G.sibilantGeo;
  if (stageType == "清辅音后的浊辅音")
    return isAffricateIpa(ipa) ? G.affricateVoicedGeo : G.sibilantVoicedGeo;
  return std::nullopt;
}

std::optional<double> expanderClearGeometry(const std::string& ipa,
                                            const std::string& stageType,
                                            double geometry,
                                            const std::string& vowelIpa,
                                            const ExpanderOpts& opts) {
  const ExpanderGeo& G = expanderGeo();
  if (stageType == "爆破清音") {
    if (opts.wordInitial) return geometry * G.clearMulWordInitial;
    const double extra =
        ipa != "p" ? G.clearExtraNonP
                   : (vowelIpa != "i" ? G.clearExtraPNonI : G.clearExtraNonP);
    return geometry + extra;
  }
  if (stageType == "清摩擦音")
    return isAffricateIpa(ipa)
               ? (opts.aspirated ? G.affricateClear : G.affricateClearPlain)
               : G.sibilantClear;
  return std::nullopt;
}

GeometryMap mapGeometry(double sourceFirst,
                        double sourceEndExclusive,
                        double totalGeometry,
                        double geometryStart,
                        double geometryEnd) {
  GeometryMap m;
  m.continuousFirstSample = jsInterp(
      sourceFirst, sourceEndExclusive, 0, totalGeometry, geometryStart);
  m.continuousEndExclusiveSample =
      jsInterp(sourceFirst, sourceEndExclusive, 0, totalGeometry, geometryEnd);
  return m;
}

// ---------- buildPhonemeSeconds（4469-5088，62.738 秒域模型；env
// 实验开关按默认路径固化）----------
std::vector<PhonemeSpan> buildPhonemeSeconds(
    const std::vector<NoteIn>& notes,
    const std::map<std::string, std::vector<SpecEntry>>& specTable,
    const BuildPhonemeOpts& o) {
  const double SR = o.sampleRate != 0 ? o.sampleRate : 16000;
  const double LIMIT = o.limitSeconds.has_value() ? *o.limitSeconds : 0.09375;
  const double CORE = o.coreGeometry.has_value() ? *o.coreGeometry : 1000;
  const double TINT = o.internalTransitionGeometry.has_value()
                          ? *o.internalTransitionGeometry
                          : 100;
  std::vector<PhonemeSpan> out;

  auto specOf = [&](const std::string& lyric) -> const std::vector<SpecEntry>* {
    auto it = specTable.find(lyric);
    return it != specTable.end() ? &it->second : nullptr;
  };
  auto findRole = [](const std::vector<SpecEntry>& specs,
                     const char* role) -> const SpecEntry* {
    for (const auto& s : specs)
      if (s.role.has_value() && *s.role == role) return &s;
    return nullptr;
  };
  auto mainGeo = [&](const NoteIn& n) {
    return o.mainVoicedGeometry ? o.mainVoicedGeometry(n.id) : 2 * CORE;
  };

  for (size_t k = 0; k < notes.size(); k++) {
    const NoteIn& n = notes[k];
    const double noteStart = n.startSeconds, noteEnd = n.endSeconds;
    const double noteDur = noteEnd - noteStart;
    const std::vector<SpecEntry>* specsP = specOf(n.lyric);
    const std::vector<SpecEntry> emptySpecs;
    const std::vector<SpecEntry>& specs = specsP ? *specsP : emptySpecs;
    const SpecEntry* onsetSpec = findRole(specs, "O");
    const SpecEntry* codaSpec = findRole(specs, "C");
    std::vector<const SpecEntry*> nuclei;
    for (const auto& s : specs)
      if (s.role.has_value() && *s.role == "N") nuclei.push_back(&s);
    const NoteIn* next = k + 1 < notes.size() ? &notes[k + 1] : nullptr;
    double nextOnsetNat = 0;
    if (next) {
      const std::vector<SpecEntry>* nSpecs = specOf(next->lyric);
      const SpecEntry* on = nSpecs ? findRole(*nSpecs, "O") : nullptr;
      // (find(...) || {natural: 0}).natural：无 O → 0；有 O 但 natural 缺 →
      // undefined
      nextOnsetNat =
          on ? (on->natural.has_value() ? *on->natural : NAN_D) : 0.0;
    }

    double headShift = 0;
    if (onsetSpec) {
      const std::vector<double> geos = geosOf(o, n.id);
      double totalGeo = 0;
      for (double g : geos) totalGeo += g;
      const auto ngIt = o.noteGeoById.find(n.id);
      const double noteGeo = ngIt != o.noteGeoById.end() ? ngIt->second : 0;
      std::vector<std::string> types;
      if (auto tIt = o.onsetTypeById.find(n.id); tIt != o.onsetTypeById.end())
        types = tIt->second;
      const double onsetNat =
          onsetSpec->natural.has_value() ? *onsetSpec->natural : NAN_D;

      // durs：GEO_SHARE=true；VOICED_NAT=false；FRIC_ONLY=false
      std::vector<double> durs(geos.size());
      for (size_t s = 0; s < geos.size(); s++) {
        const bool useGeo = noteGeo > 0;
        durs[s] = useGeo
                      ? noteDur * (geos[s] / noteGeo)
                      : onsetNat * (geos[s] / (totalGeo != 0 ? totalGeo : 1));
      }

      // ONSET_MAX（R4171er 默认开，capS=LIMIT*16000）+
      // GAP_MODE='2'：行内摩擦类全部跳过； 仅行首破擦音（affr）裁
      // capEff（ONSET_CAP_BAKED=false ⇒ capEff=capS）。
      {
        const double capS = LIMIT * 16000;
        const bool affr =
            onsetSpec->sym.size() > 0 && ([](const std::string& sym) {
              unsigned c = cpFirst(sym);
              return c == 't' || c == 'd' || c == 'p' || c == 'b' || c == 'k' ||
                     c == 0x0261;
            })(onsetSpec->sym);
        if (capS > 0) {
          for (size_t s = 0; s < durs.size(); s++) {
            const std::string& tt = s < types.size() ? types[s] : std::string();
            if (!containsAny(tt, {"清摩擦音", "英语bglr清擦音", "破擦音"}))
              continue;
            const double ownSmp = durs[s] * 16000;
            if (k == 0) {
              if (!affr) continue;
              if (ownSmp > capS) durs[s] = capS / 16000;
              continue;
            }
            // GAP_MODE='2' ⇒ continue（布局后由 buildPlan 布局段收口）
          }
        }
      }

      double onsetTotal = 0;
      for (double d : durs) onsetTotal += d;

      // preIdx/postIdx：ONSET_SPLIT=true
      std::vector<size_t> preIdx, postIdx;
      {
        bool hasPlosive = false;
        for (const std::string& t : types)
          if (t.find("爆破清音") != std::string::npos) {
            hasPlosive = true;
            break;
          }
        const bool bakedOnsetNote =
            o.bakedById.count(n.id) && o.bakedById.at(n.id);
        const bool PLOSIVE_ALL = hasPlosive &&
                                 (!(LIMIT * 16000 > 0) ||
                                  onsetTotal * 16000 <= LIMIT * 16000 + 1e-6) &&
                                 !(true && bakedOnsetNote);
        // VOICED_BORROW（默认 'vowel'）
        bool VOICED_BORROW = false;
        if (k > 0) {
          const NoteIn& prev = notes[k - 1];
          const bool contiguous =
              std::fabs(prev.endSeconds - noteStart) < 2 / SR;
          const auto lsIt = o.lastStageById.find(prev.id);
          const LastStageInfo ls =
              lsIt != o.lastStageById.end() ? lsIt->second : LastStageInfo();
          const unsigned c = cpFirst(ls.endKey);
          const bool nasal = c == 0x014B || c == 0x0272 || c == 0x006E ||
                             c == 0x006D || c == 0x2C71 || c == 0x0235 ||
                             c == 0x0273;
          VOICED_BORROW = contiguous && ls.stageType == "普通声带音" && !nasal;
        }
        bool voicedOnly = !types.empty();
        for (const std::string& t : types)
          if (!containsAny(t, {"浊辅音"})) {
            voicedOnly = false;
            break;
          }  // /浊辅音|浊辅音过度到元音/：子串匹配
        for (size_t s = 0; s < geos.size(); s++) {
          if (PLOSIVE_ALL) {
            preIdx.push_back(s);
            continue;
          }
          if (VOICED_BORROW && voicedOnly) {
            preIdx.push_back(s);
            continue;
          }
          const std::string& tt = s < types.size() ? types[s] : std::string();
          // PRE_RE（PLACE_PLOSIVE=true）：清摩擦音|英语bglr清擦音|破擦音|爆破清音
          if (containsAny(tt,
                          {"清摩擦音", "英语bglr清擦音", "破擦音", "爆破清音"}))
            preIdx.push_back(s);
          else
            postIdx.push_back(s);
        }
      }
      double preTotal = 0;
      for (size_t s : preIdx) preTotal += durs[s];
      const double c0raw = noteStart - preTotal;
      headShift = c0raw < 0 ? -c0raw : 0;
      double c0 = c0raw + headShift;
      for (size_t s : preIdx) {
        out.push_back(PhonemeSpan{
            n.id, "onset", onsetSpec->sym, c0, c0 + durs[s], false, "", false});
        c0 += durs[s];
      }
      {
        double c1 = c0;
        for (size_t s : postIdx) {
          out.push_back(PhonemeSpan{n.id,
                                    "onset",
                                    onsetSpec->sym,
                                    c1,
                                    c1 + durs[s],
                                    false,
                                    "",
                                    false});
          c1 += durs[s];
        }
      }
    }

    // [2] nuclei 分配（CODA_GEO=false；CODA_NOSPACE='core' 门控）
    const double codaNat =
        codaSpec ? (codaSpec->natural.has_value() ? *codaSpec->natural : NAN_D)
                 : 0;
    const bool codaPrevIsCore =
        o.codaPrevIsCoreById.count(n.id) && o.codaPrevIsCoreById.at(n.id);
    bool codaSwallowed = false;
    {
      std::vector<std::string> nextOnsetTypes;
      if (next) {
        if (auto tIt = o.onsetTypeById.find(next->id);
            tIt != o.onsetTypeById.end()) {
          nextOnsetTypes = tIt->second;
        }
      }
      bool nextClear = false;
      for (const std::string& t : nextOnsetTypes)
        if (containsAny(t,
                        {"爆破清音", "清摩擦音", "破擦音", "英语bglr清擦音"})) {
          nextClear = true;
          break;
        }
      codaSwallowed = codaPrevIsCore && codaSpec && next && nextClear;
    }
    const double codaNatEff = codaSwallowed ? 0.0 : codaNat;

    double reserveTail =
        std::fmax(0, std::fmin(nextOnsetNat, noteDur - codaNat));
    if (next) {
      // JS: subGeos[next.id] || []（缺省空数组——与 [1] 的 onset 默认不同！）
      std::vector<double> nGeos;
      if (auto gIt = o.onsetSubGeos.find(next->id); gIt != o.onsetSubGeos.end())
        for (const auto& g : gIt->second)
          nGeos.push_back(g.has_value() ? *g : NAN_D);
      std::vector<std::string> nTypes;
      if (auto tIt = o.onsetTypeById.find(next->id);
          tIt != o.onsetTypeById.end())
        nTypes = tIt->second;
      double totalG = 0;
      for (double g : nGeos) totalG += g;
      const auto nngIt = o.noteGeoById.find(next->id);
      const double nNoteGeo = nngIt != o.noteGeoById.end() ? nngIt->second : 0;
      const double nextDur = next->endSeconds - next->startSeconds;
      const double preAllShare =
          (nNoteGeo > 0) ? nextDur * (totalG / nNoteGeo) : nextOnsetNat;
      bool nHasPlosive = false;
      for (const std::string& t : nTypes)
        if (t.find("爆破清音") != std::string::npos) {
          nHasPlosive = true;
          break;
        }
      const bool preAll =
          nHasPlosive &&
          (!(LIMIT * 16000 > 0) || preAllShare * 16000 <= LIMIT * 16000 + 1e-6);
      double fricG = 0;
      if (preAll) {
        fricG = totalG;
      } else {
        for (size_t i = 0; i < nGeos.size(); i++) {
          const std::string& tt = i < nTypes.size() ? nTypes[i] : std::string();
          if (containsAny(tt,
                          {"清摩擦音", "英语bglr清擦音", "破擦音", "爆破清音"}))
            fricG += nGeos[i];
        }
      }
      if (totalG > 0) {
        if (fricG > 0) {
          // RESERVE_CLEAR=true（烘焙下一音符只留清声子段）+
          // RESERVE_CF_RATIO=false + RESERVE_CAP=1500
          const bool bakedNextR =
              o.bakedById.count(next->id) && o.bakedById.at(next->id);
          double clearG = 0;
          for (size_t i = 0; i < nGeos.size(); i++) {
            const std::string& tt =
                i < nTypes.size() ? nTypes[i] : std::string();
            if (containsAny(
                    tt, {"爆破清音", "清摩擦音", "破擦音", "英语bglr清擦音"}))
              clearG += nGeos[i];
          }
          const double preAllClear = (bakedNextR && clearG > 0)
                                         ? preAllShare * (clearG / totalG)
                                         : preAllShare;
          double preShare =
              preAll ? preAllClear
                     : ((nNoteGeo > 0) ? preAllShare * (fricG / totalG)
                                       : nextOnsetNat * (fricG / totalG));
          const double capS2 = LIMIT * 16000;
          const double shortPrevCap =
              (noteDur * 16000 < 4000) ? noteDur * 16000 * 0.375 : 0;
          if (capS2 > 0) preShare = std::fmin(preShare, capS2 / 16000);
          if (shortPrevCap > 0)
            preShare = std::fmin(preShare, shortPrevCap / 16000);
          reserveTail = std::fmax(0, std::fmin(preShare, noteDur - codaNat));
        } else {
          // RESERVE_ZERO=false；VOICED_BORROW='vowel'（末段浊辅音 → 预留
          // 0）；CLAMP_BORROW=true
          const bool contiguous2 =
              std::fabs(next->startSeconds - noteEnd) < 2 / SR;
          const auto ls2It = o.lastStageById.find(n.id);
          const LastStageInfo ls2 =
              ls2It != o.lastStageById.end() ? ls2It->second : LastStageInfo();
          const unsigned c2 = cpFirst(ls2.endKey);
          const bool nasal2 = c2 == 0x014B || c2 == 0x0272 || c2 == 0x006E ||
                              c2 == 0x006D || c2 == 0x2C71 || c2 == 0x0235 ||
                              c2 == 0x0273;
          const bool vowelEnd = ls2.stageType == "普通声带音" && !nasal2;
          if (!contiguous2 || !vowelEnd) reserveTail = 0;
          const double borrowLen =
              (nNoteGeo > 0) ? nextDur * (totalG / nNoteGeo) : 0;
          if (borrowLen > 0 && borrowLen < reserveTail) reserveTail = borrowLen;
        }
      }
    }

    const double space =
        std::fmax(1 / SR, noteDur - codaNatEff - reserveTail - headShift);

    // nucleusOverride（仅 baked 路径；>0 且 != nuclei.length 时替换为 natural=1
    // 的占位）
    double nOverride = 0;
    if (auto it = o.nucleusOverride.find(n.id);
        it != o.nucleusOverride.end() && std::isfinite(it->second))
      nOverride = it->second;
    std::vector<double> nucNatural, nucStretch;
    std::vector<std::string> nucSym;
    if (nOverride > 0 && static_cast<size_t>(nOverride) != nuclei.size()) {
      for (size_t i = 0; i < static_cast<size_t>(nOverride); i++) {
        const SpecEntry* src = i < nuclei.size()
                                   ? nuclei[i]
                                   : (!nuclei.empty() ? nuclei[0] : nullptr);
        nucSym.push_back(src ? src->sym : std::string());
        nucNatural.push_back(1.0);
        nucStretch.push_back(1.0);
      }
    } else {
      for (const SpecEntry* s : nuclei) {
        nucSym.push_back(s->sym);
        nucNatural.push_back(s->natural.has_value() ? *s->natural : NAN_D);
        nucStretch.push_back(s->stretch.has_value() ? *s->stretch : NAN_D);
      }
    }
    const std::vector<double> alloc =
        allocateDurations(nucNatural, nucStretch, space);
    struct NSpan {
      double t0, t1;
    };
    std::vector<NSpan> spans;
    double cur = noteStart + headShift;
    for (size_t i = 0; i < nucSym.size(); i++) {
      spans.push_back({cur, cur + alloc[i]});
      cur += alloc[i];
    }

    // [3] note 内过渡对称切分
    std::vector<NSpan> internalShares;
    for (size_t i = 1; i < nucSym.size(); i++) {
      const double boundary = spans[i].t0;
      const double share =
          std::fmin(transitionShare(noteDur, CORE, TINT, LIMIT),
                    2 * std::fmin(alloc[i - 1], alloc[i]));
      spans[i - 1].t1 = boundary - share / 2;
      spans[i].t0 = boundary + share / 2;
      internalShares.push_back({boundary - share / 2, boundary + share / 2});
    }

    // [4] 末尾裁剪（ONSET_SPLIT → reserveTail）+ EARLY_ON
    double tailCut = 0;
    if (nextOnsetNat > 0)
      tailCut = reserveTail;
    else if (next)
      tailCut = transitionShare(noteDur, mainGeo(n), TINT, LIMIT) +
                transitionShare(next->endSeconds - next->startSeconds,
                                mainGeo(*next),
                                TINT,
                                LIMIT);
    const double earlyEndSec =
        (n.earlyEndSeconds.has_value() && std::isfinite(*n.earlyEndSeconds))
            ? std::fmax(0, *n.earlyEndSeconds)
            : 0;
    if (earlyEndSec > tailCut) tailCut = earlyEndSec;
    if (!spans.empty())
      spans.back().t1 = std::fmin(spans.back().t1, noteEnd - tailCut);

    for (size_t i = 0; i < nucSym.size(); i++)
      out.push_back(PhonemeSpan{
          n.id, "core", nucSym[i], spans[i].t0, spans[i].t1, false, "", false});
    for (const auto& s : internalShares)
      out.push_back(PhonemeSpan{
          n.id, "transition", "", s.t0, s.t1, true, "internal", false});
    if (next && nextOnsetNat == 0 && tailCut > 0)
      out.push_back(PhonemeSpan{n.id,
                                "transition",
                                "",
                                noteEnd - tailCut,
                                noteEnd,
                                true,
                                "boundary",
                                false});

    // [5] coda（reserved=true；codaSwallowed 时不产生）
    if (codaSpec && !codaSwallowed)
      out.push_back(PhonemeSpan{n.id,
                                "coda",
                                codaSpec->sym,
                                noteEnd - codaNat,
                                noteEnd,
                                false,
                                "",
                                true});

    // earlyEnd 二次裁剪（core/coda）
    if (earlyEndSec > 0) {
      const double cutEndS = noteEnd - tailCut;
      for (auto& sp : out) {
        if (sp.note != n.id) continue;
        if ((sp.kind == "core" || sp.kind == "coda") && sp.end > cutEndS)
          sp.end = std::fmax(sp.start + 1 / SR, cutEndS);
      }
    }

    // 退化夹到 ≥1 样本（!(end>start) 含 NaN）
    for (auto& sp : out) {
      if (sp.note != n.id) continue;
      if (!(sp.end > sp.start)) sp.end = sp.start + 1 / SR;
    }
  }
  return out;
}

// ---------- buildScorePlan（3359-3565）----------
namespace {

// stageRecords（LayoutStageInput）→ onset 族输入形状
std::vector<StageRecIn> toRecs(const std::vector<LayoutStageInput>& sts) {
  std::vector<StageRecIn> out;
  out.reserve(sts.size());
  for (const auto& s : sts) {
    StageRecIn r;
    if (s.hasNote)
      r.note = s.note;  // JS r.note == null → 'null'/'undefined' 键（域收敛）
    r.stageType =
        s.hasStageType ? s.stageType : std::optional<std::string>(std::nullopt);
    r.isFollowingTransition = s.isFollowingTransition;
    r.geo = s.geo;
    r.cfGeo = s.hasCfGeo ? s.cfGeo : std::optional<double>(std::nullopt);
    out.push_back(std::move(r));
  }
  return out;
}

}  // namespace

std::optional<ScorePlanResult> buildScorePlan(const ScorePlanOptions& o) {
  const std::vector<LayoutStageInput>& stageRecords = o.stageRecords;
  const std::vector<ScoreNoteIn>& scoreNotes = o.scoreNotes;
  const double SR = o.sampleRate != 0 ? o.sampleRate : 16000;

  // ---- 内联查询表（JS 3390-3476 的六个 IIFE；onsetSubGeos/onsetCfRatios
  // 走导出函数）----
  const auto recs = toRecs(stageRecords);
  const auto subGeos = onsetSubGeometries(recs);
  const auto cfRatios = onsetCfRatios(recs);

  // noteGeoById：非 FollowingTransition 段 geo 累加（不限段类型）
  std::map<std::string, double> noteGeoById;
  {
    std::map<std::string, double> m;
    for (const auto& s : stageRecords) {
      if (!s.hasNote) continue;
      if (s.isFollowingTransition) continue;
      const double g = (std::isfinite(s.geo) && s.geo != 0)
                           ? s.geo
                           : 0.0;  // Number(r.geo)||0
      m[s.note] += g;
    }
    noteGeoById = std::move(m);
  }

  // onsetTypeById：onsetSubGeometries 同结构但 push stageType
  std::map<std::string, std::vector<std::string>> onsetTypeById;
  {
    std::map<std::string, bool> collecting;
    for (const auto& s : stageRecords) {
      if (!s.hasNote) continue;
      const auto cIt = collecting.find(s.note);
      if (cIt != collecting.end() && cIt->second)
        continue;  // collecting[r.note] === false
      const bool leadingVoiced = VOICED_ONSET_SPAN && cIt == collecting.end() &&
                                 s.hasStageType &&
                                 isVoicedOnsetType(s.stageType);
      if (!leadingVoiced &&
          stageSpanKind(s.hasStageType ? s.stageType
                                       : std::optional<std::string>(
                                             std::nullopt)) == "core") {
        collecting[s.note] = true;
        continue;
      }
      if (s.isFollowingTransition) continue;
      onsetTypeById[s.note].push_back(s.hasStageType ? s.stageType
                                                     : std::string());
    }
  }

  // lastStageById：每 note 最后一个非过渡段（isFollowingTransition 与
  // placement==='FollowingTransition'）
  std::map<std::string, LastStageInfo> lastStageById;
  for (const auto& s : stageRecords) {
    if (!s.hasNote) continue;
    if (s.isFollowingTransition ||
        (s.hasPlacementStr && s.placementStr == "FollowingTransition"))
      continue;
    LastStageInfo info;
    info.stageType = s.hasStageType ? s.stageType : std::string();
    info.endKey =
        s.endKey.value_or("");  // JS 存 undefined；消费端 String(x||'')=''
    lastStageById[s.note] = std::move(info);
  }

  // bakedById
  std::map<std::string, bool> bakedById;
  for (const auto& s : stageRecords) {
    if (!s.hasNote) continue;
    if (s.isFollowingTransition ||
        (s.hasPlacementStr && s.placementStr == "FollowingTransition"))
      continue;
    if (s.baked)
      bakedById[s.note] = true;
    else if (!bakedById.count(s.note))
      bakedById[s.note] = false;
  }

  // codaPrevIsCoreById：末段 浊辅音（stageType 缺失兜底 symbol）∧ 前段
  // 普通声带音
  std::map<std::string, bool> codaPrevIsCoreById;
  {
    std::map<std::string, std::vector<const LayoutStageInput*>> perNote;
    for (const auto& s : stageRecords) {
      if (!s.hasNote) continue;
      if (s.isFollowingTransition ||
          (s.hasPlacementStr && s.placementStr == "FollowingTransition"))
        continue;
      perNote[s.note].push_back(&s);
    }
    auto stType = [](const LayoutStageInput* s) -> std::string {
      if (s->hasStageType) return s->stageType;
      return s->hasSymbol ? s->symbol : std::string();
    };
    for (const auto& kv : perNote) {
      const LayoutStageInput* last = kv.second.back();
      if (stType(last) != "浊辅音") {
        codaPrevIsCoreById[kv.first] = false;
        continue;
      }
      // TMPL_SWALLOW 默认开（'1'）：last.baked !== true 也让时
      if (kv.second.size() < 2) {
        codaPrevIsCoreById[kv.first] = false;
        continue;
      }
      const LayoutStageInput* prev = kv.second[kv.second.size() - 2];
      codaPrevIsCoreById[kv.first] = stType(prev) == "普通声带音";
    }
  }

  // codaGeoById：最后一个 普通声带音 之后的非过渡段 geo 之和
  std::map<std::string, double> codaGeoById;
  {
    std::map<std::string, size_t> lastCoreIdx;
    for (size_t k = 0; k < stageRecords.size(); k++) {
      const auto& s = stageRecords[k];
      if (!s.hasNote || s.isFollowingTransition) continue;
      if (s.hasStageType && s.stageType == "普通声带音")
        lastCoreIdx[s.note] = k;
    }
    for (size_t k = 0; k < stageRecords.size(); k++) {
      const auto& s = stageRecords[k];
      if (!s.hasNote || s.isFollowingTransition) continue;
      const auto it = lastCoreIdx.find(s.note);
      if (it == lastCoreIdx.end() || k <= it->second) continue;
      if (s.hasStageType && s.stageType == "普通声带音") continue;
      codaGeoById[s.note] += s.geo;
    }
  }

  // ---- spans ----
  std::vector<NoteIn> pn;
  for (const auto& n : scoreNotes)
    pn.push_back(
        NoteIn{n.id, n.lyric, n.startSeconds, n.endSeconds, n.earlyEndSeconds});
  BuildPhonemeOpts ph;
  ph.sampleRate = o.sampleRate;
  ph.onsetSubGeos = subGeos;
  ph.onsetCfRatios = cfRatios;
  ph.noteGeoById = noteGeoById;
  ph.onsetTypeById = onsetTypeById;
  ph.lastStageById = lastStageById;
  ph.bakedById = bakedById;
  ph.codaGeoById = codaGeoById;
  ph.nucleusOverride = o.nucleusOverride;
  ph.limitSeconds = o.limitSeconds.has_value() ? *o.limitSeconds : 0.09375;
  ph.coreGeometry = o.coreGeometry.has_value() ? *o.coreGeometry : 1000;
  ph.internalTransitionGeometry = o.internalTransitionGeometry.has_value()
                                      ? *o.internalTransitionGeometry
                                      : 100;
  ph.codaPrevIsCoreById = codaPrevIsCoreById;
  ph.mainVoicedGeometry = [](const std::string&) {
    return 2000.0;
  };  // opts.mainVoicedGeometry || (() => 2000)
  const auto spans = buildPhonemeSeconds(pn, o.specTable, ph);

  // ---- ① note 边界（含 onset 借用归属；DROP_CODA_WIN 默认关）----
  std::vector<LayoutNoteInput> planNotes;
  for (size_t ni = 0; ni < scoreNotes.size(); ni++) {
    const ScoreNoteIn& n = scoreNotes[ni];
    std::vector<PhonemeSpan> own;
    for (const auto& x : spans)
      if (x.note == n.id) own.push_back(x);
    std::vector<StageTiming> set;
    for (const auto& x : own)
      if (!(x.kind == "onset" && n.putClearInPreviousNote && ni > 0))
        set.push_back({x.start, x.end});
    auto first = resolveBoundary(set, true, n.startSeconds, SR);
    if (!first.has_value()) return std::nullopt;
    auto end = resolveBoundary(set, false, n.endSeconds, SR);
    if (!end.has_value()) return std::nullopt;
    LayoutNoteInput nn;
    nn.id = n.id;
    nn.first = *first;
    nn.end = *end;
    nn.hasStartS = true;
    nn.startS = n.startSeconds;
    nn.hasEndS = true;
    nn.endS = n.endSeconds;
    nn.putClearInPreviousNote = n.putClearInPreviousNote;
    planNotes.push_back(std::move(nn));
  }

  // ---- ② 秒域写回（1:1 配对；baked 记 pairedSpanKind）----
  std::vector<LayoutStageInput> stagesIn = stageRecords;
  std::vector<std::string> warnings;
  for (const auto& n : scoreNotes) {
    std::vector<size_t> recIdx;
    for (size_t i = 0; i < stagesIn.size(); i++)
      if (stagesIn[i].hasNote && stagesIn[i].note == n.id) recIdx.push_back(i);
    std::vector<const PhonemeSpan*> js;
    for (const auto& x : spans)
      if (x.note == n.id) js.push_back(&x);
    std::stable_sort(
        js.begin(), js.end(), [](const PhonemeSpan* a, const PhonemeSpan* b) {
          return a->start < b->start;
        });
    const size_t paired = std::min(recIdx.size(), js.size());
    for (size_t k = 0; k < paired; k++) {
      stagesIn[recIdx[k]].hasStartS = true;
      stagesIn[recIdx[k]].startS = js[k]->start;
      stagesIn[recIdx[k]].hasEndS = true;
      stagesIn[recIdx[k]].endS = js[k]->end;
      if (stagesIn[recIdx[k]].baked) {
        stagesIn[recIdx[k]].hasPairedSpanKind = true;
        stagesIn[recIdx[k]].pairedSpanKind = js[k]->kind;
      } else {
        stagesIn[recIdx[k]].hasPairedSpanKind = false;
        stagesIn[recIdx[k]].pairedSpanKind.clear();
      }
    }
    if (recIdx.size() != js.size()) {
      warnings.push_back("note " + n.id + ": stage " +
                         std::to_string(recIdx.size()) + " 条 vs 秒域 span " +
                         std::to_string(js.size()) + " 条（回填前 " +
                         std::to_string(paired) + " 条，其余由 layout 计算）");
    }
  }

  // ---- buildPlan ----
  BuildPlanOptions bp;
  bp.sampleRate = o.sampleRate;
  bp.total = o.total;
  bp.formantWidth = o.formantWidth;
  bp.highFormantShift = o.highFormantShift;
  bp.referenceHeight = o.referenceHeight;
  bp.height = o.height;
  bp.notes = std::move(planNotes);
  bp.stages = stagesIn;
  bp.foundationPhones = o.foundationPhones;
  bp.hasCfEnvelopes = o.hasCfEnvelopes;
  bp.cfEnvelopes = o.cfEnvelopes;
  auto plan = buildPlan(bp);
  if (!plan.has_value()) return std::nullopt;

  ScorePlanResult out;
  out.plan = std::move(*plan);
  out.scoreSpans = spans;
  out.stageRecords = stagesIn;
  out.secondsWritebackWarnings = std::move(warnings);
  return out;
}

}  // namespace supercharm::engine
