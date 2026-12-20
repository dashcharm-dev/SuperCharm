// engine/assets.cpp —— ④b 第 8a 批（voicebank 资产加载；逐字段对齐
// runtime/offline-ui.js loadAssets）
#include "supercharm/engine/assets.h"

#include <cstdio>
#include <cstring>

#include "supercharm/engine/inflate.h"

namespace supercharm::engine {
namespace {

std::optional<std::string> readFileBytes(const std::string& path) {
  FILE* f = nullptr;
#ifdef _WIN32
  if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return std::nullopt;
#else
  f = fopen(path.c_str(), "rb");
  if (!f) return std::nullopt;
#endif
  std::string data;
  char chunk[65536];
  size_t r;
  while ((r = fread(chunk, 1, sizeof chunk, f)) > 0) data.append(chunk, r);
  bool err = ferror(f) != 0;
  fclose(f);
  if (err) return std::nullopt;
  return data;
}

// .gz 后缀 → 解压；否则原文
std::optional<std::string> readMaybeGzText(const std::string& path,
                                           std::string* error) {
  const bool is_gz =
      path.size() >= 3 && path.compare(path.size() - 3, 3, ".gz") == 0;
  if (is_gz) {
    auto raw = gunzipFile(path);
    if (!raw) {
      if (error) {
        *error = "unable to read or decompress voicebank file: " + path;
      }
      return std::nullopt;
    }
    return std::string(reinterpret_cast<const char*>(raw->data()), raw->size());
  }
  auto text = readFileBytes(path);
  if (!text && error) {
    *error = "unable to read voicebank file: " + path;
  }
  return text;
}

std::optional<Jv> readJsonFile(const std::string& path, std::string* error) {
  auto text = readMaybeGzText(path, error);
  if (!text) return std::nullopt;
  bool ok = false;
  Jv v = JParser::parse(*text, ok);
  if (!ok) {
    if (error) {
      *error = "voicebank file is not valid JSON: " + path;
    }
    return std::nullopt;
  }
  return v;
}

// 模板 stage Jv → ExpandStage（voicebank 文件的 18 键；缺省与 offlne-ui 一致）
ExpandStage stageFromJv(const Jv& v) {
  ExpandStage s;
  if (const Jv* x = v.get("key"))
    if (x->t == Jv::STR) s.key = x->s;
  if (const Jv* x = v.get("stageType"))
    if (x->t == Jv::STR) s.stageType = x->s;
  s.geo = v.numOr("geo", 0);
  s.transGeo = v.numOr("transGeo", 0);
  s.cfGeo = v.numOr("cfGeo", 0);
  s.preVoicedGeo = v.numOr("preVoicedGeo", 0);
  if (const Jv* x = v.get("placement"))
    if (x->t == Jv::STR) s.placement = x->s;
  s.idx = v.numOr("idx", 0);
  if (const Jv* x = v.get("startKey"))
    if (x->t == Jv::STR) s.startKey = x->s;
  if (const Jv* x = v.get("endKey"))
    if (x->t == Jv::STR) s.endKey = x->s;
  auto bo = [&v](const char* k) {
    const Jv* x = v.get(k);
    return x && (x->t == Jv::BOOL ? x->b : (x->t == Jv::NUM && x->n != 0));
  };
  s.cfl = bo("cfl");
  s.ctr = bo("ctr");
  s.ift = bo("ift");
  s.sct = v.numOr("sct", 0.3);
  s.ect = v.numOr("ect", -0.3);
  s.scf = v.numOr("scf", -0.1);
  s.ecf = v.numOr("ecf", 0.1);
  if (const Jv* x = v.get("vol")) {
    if (x->t == Jv::ARR) {
      std::vector<EnvAnchor> a;
      for (const Jv& y : x->a) {
        EnvAnchor an;
        an.X = y.numOr("X", 0);
        an.Y = y.numOr("Y", 0);
        an.LeftDx = y.numOr("LeftDx", 0);
        an.LeftDy = y.numOr("LeftDy", 0);
        an.RightDx = y.numOr("RightDx", 0);
        an.RightDy = y.numOr("RightDy", 0);
        a.push_back(an);
      }
      s.vol = std::move(a);
    }
  }
  s.kind = 0;
  return s;
}

FoundationProbes probesFromJv(const Jv* phoneJson) {
  FoundationProbes p;
  if (!phoneJson || phoneJson->t != Jv::OBJ) return p;
  for (int k = 0; k < 6; k++) {
    const Jv* pv = phoneJson->get(FOUNDATION_PROBE_NAMES[k]);
    if (!pv || pv->t != Jv::ARR) continue;
    std::vector<std::vector<double>> probe;
    for (const Jv& role : pv->a) {
      std::vector<double> r;
      if (role.t == Jv::ARR)
        for (const Jv& x : role.a) r.push_back(x.t == Jv::NUM ? x.n : 0.0);
      probe.push_back(std::move(r));
    }
    p.probe[k] = std::move(probe);
  }
  return p;
}

}  // namespace

VoicebankLoadResult loadVoicebankAssetsChecked(const std::string& dir) {
  VoicebankLoadResult result;
  const auto fail = [&](std::string message) {
    result.error = std::move(message);
    return result;
  };
  std::string error;
  auto templatesJv =
      readJsonFile(dir + "/mandarin-stage-templates.json", &error);
  if (!templatesJv) return fail(error);
  auto g2pJv = readJsonFile(dir + "/mandarin-g2p.json", &error);
  if (!g2pJv) return fail(error);
  auto lexiconJv = readJsonFile(dir + "/mandarin-lexicon.json.gz", &error);
  if (!lexiconJv) return fail(error);
  auto foundationJv = readJsonFile(dir + "/tts-foundation-v1.json.gz", &error);
  if (!foundationJv) return fail(error);

  VoicebankAssets A;

  // ---- templates ----
  const Jv* tpl = templatesJv->get("templates");
  if (!tpl || tpl->t != Jv::OBJ) {
    return fail("invalid voicebank file " + dir +
                "/mandarin-stage-templates.json: expected an object "
                "field \"templates\"");
  }
  for (const auto& kv : tpl->o) {
    if (kv.second.t != Jv::OBJ) continue;
    A.rawTemplates[kv.first] = kv.second;  // 回显拷贝
    StageTemplate t;
    if (const Jv* st = kv.second.get("stages"))
      if (st->t == Jv::ARR)
        for (const Jv& x : st->a)
          if (x.t == Jv::OBJ) t.stages.push_back(stageFromJv(x));
    A.templates[kv.first] = std::move(t);
  }

  // ---- g2p ----
  if (const Jv* syl = g2pJv->get("syllables")) {
    if (syl->t == Jv::OBJ) {
      for (const auto& kv : syl->o) {
        if (kv.second.t != Jv::OBJ) continue;
        G2pSyllable s;
        if (const Jv* a = kv.second.get("syms"))
          if (a->t == Jv::ARR)
            for (const Jv& x : a->a)
              s.syms.push_back(x.t == Jv::STR ? x.s : std::string());
        if (const Jv* a = kv.second.get("roles"))
          if (a->t == Jv::ARR)
            for (const Jv& x : a->a)
              s.roles.push_back(x.t == Jv::STR ? std::optional<std::string>(x.s)
                                               : std::nullopt);
        A.g2p.syllables[kv.first] = std::move(s);
      }
    }
  }
  if (const Jv* sn = g2pJv->get("symbolNatural"))
    if (sn->t == Jv::OBJ)
      for (const auto& kv : sn->o)
        if (kv.second.t == Jv::NUM) A.g2p.symbolNatural[kv.first] = kv.second.n;
  if (const Jv* ss = g2pJv->get("symbolStretch"))
    if (ss->t == Jv::OBJ)
      for (const auto& kv : ss->o)
        if (kv.second.t == Jv::NUM) A.g2p.symbolStretch[kv.first] = kv.second.n;

  // ---- lexicon ----
  if (lexiconJv->t != Jv::OBJ) {
    return fail("invalid voicebank file " + dir +
                "/mandarin-lexicon.json.gz: expected a JSON object mapping "
                "lyrics to pinyin arrays");
  }
  for (const auto& kv : lexiconJv->o) {
    if (kv.second.t != Jv::ARR) continue;
    std::vector<std::string> ps;
    for (const Jv& p : kv.second.a)
      ps.push_back(p.t == Jv::STR ? p.s : std::string());
    A.lexicon[kv.first] = std::move(ps);
  }

  // ---- foundation ----
  const Jv* phones = foundationJv->get("phones");
  if (!phones || phones->t != Jv::OBJ) {
    return fail("invalid voicebank file " + dir +
                "/tts-foundation-v1.json.gz: expected an object field "
                "\"phones\"");
  }
  for (const auto& kv : phones->o)
    A.foundation[kv.first] = probesFromJv(&kv.second);

  result.assets = std::move(A);
  return result;
}

std::optional<VoicebankAssets> loadVoicebankAssets(const std::string& dir) {
  auto result = loadVoicebankAssetsChecked(dir);
  return std::move(result.assets);
}

std::optional<std::vector<double>> loadF64File(const std::string& path,
                                               bool hasHeader,
                                               size_t expectedCount) {
  auto text = readFileBytes(path);
  if (!text) return std::nullopt;
  const size_t hdr = hasHeader ? 8 : 0;
  if (text->size() < hdr || (text->size() - hdr) % 8 != 0) return std::nullopt;
  const size_t count = (text->size() - hdr) / 8;
  if (expectedCount > 0 && count != expectedCount) return std::nullopt;
  std::vector<double> out(count);
  if (count) std::memcpy(out.data(), text->data() + hdr, count * 8);
  return out;
}

std::vector<double> transposeRowMajorVocal(const std::vector<double>& rowMajor,
                                           size_t rowCount,
                                           size_t bandCount,
                                           size_t blockWidth) {
  std::vector<double> out(rowMajor.size());
  const size_t blocks = bandCount / blockWidth;
  for (size_t row = 0; row < rowCount; row++) {
    for (size_t bk = 0; bk < blocks; bk++) {
      const size_t srcOff = row * bandCount + bk * blockWidth;
      const size_t dstOff = (bk * rowCount + row) * blockWidth;
      for (size_t k = 0; k < blockWidth; k++)
        out[dstOff + k] = rowMajor[srcOff + k];
    }
  }
  return out;
}

}  // namespace supercharm::engine
