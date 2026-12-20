// engine/assets.cpp —— voicebank 资产加载（后端只加载引擎侧资产）
#include "supercharm/engine/assets.h"

#include <cstdio>
#include <cstring>

#include "supercharm/engine/inflate.h"
#include "supercharm/engine/json.h"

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
  auto foundationJv = readJsonFile(dir + "/tts-foundation-v1.json.gz", &error);
  if (!foundationJv) return fail(error);

  VoicebankAssets A;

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

}  // namespace supercharm::engine
