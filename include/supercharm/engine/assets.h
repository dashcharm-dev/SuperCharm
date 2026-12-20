// engine/assets.h —— voicebank 资产加载（后端只加载引擎侧资产）
//
// tts-foundation-v1.json.gz  {signature,probe_points,phones:{key:{6 probe}},…}
// （gzip）
//
// 歌词→音素（G2P）与音节阶段模板由前端负责；后端请求直接携带音素规格和
// 展开后的 baked_stages，不再读取 mandarin-g2p.json / mandarin-lexicon.json.gz
// / mandarin-stage-templates.json。
#pragma once
#include <map>
#include <optional>
#include <string>

#include "supercharm/engine/foundation.h"  // FoundationProbes

namespace supercharm::engine {

struct VoicebankAssets {
  std::map<std::string, FoundationProbes> foundation;
};

struct VoicebankLoadResult {
  std::optional<VoicebankAssets> assets;
  std::string error;
};

// Loads the voicebank foundation metadata and reports which file failed when
// unsuccessful.
VoicebankLoadResult loadVoicebankAssetsChecked(const std::string& dir);

// Returns the loaded assets, or nullopt when loading/parsing fails.
std::optional<VoicebankAssets> loadVoicebankAssets(const std::string& dir);

}  // namespace supercharm::engine
