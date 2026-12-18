// engine/assets.h —— ④b 第 8a 批：发行资产加载（voicebank 四文件 + f64 矩阵）
//
// 文件（E:\code\AllSing\runtime\voicebank\）：
//   mandarin-stage-templates.json  {templates:{pinyin:{stages:[…]},…}} （明文
//   JSON） mandarin-g2p.json {syllables,symbolNatural,symbolStretch}    （明文
//   JSON） mandarin-lexicon.json.gz       {lyric:[pinyin,…]} （gzip）
//   tts-foundation-v1.json.gz      {signature,probe_points,phones:{key:{6
//   probe}},…}（gzip） female1-…_1000.bin             8B 头 +
//   rowCount×bandCount f64（行主序） clear-fricative-…_1000.bin     无头
//   rowCount×bandCount f64
// 判据：gzip 解压与 Node zlib 逐字节一致（inflate 已由 gzipInflateFile
// 对拍）；解析结果再经
//   createAutomaticSpecs/expandSyllableStages/foundationStageSlots 与 Node
//   同资产求值对拍。
#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "supercharm/engine/expand.h"  // StageTemplates / ExpandStage / ExpandLexicon
#include "supercharm/engine/foundation.h"  // FoundationProbes
#include "supercharm/engine/json.h"        // Jv（模板 raw 回显）
#include "supercharm/engine/scoreplan.h"   // G2p / G2pSyllable

namespace supercharm::engine {

struct VoicebankAssets {
  StageTemplates templates;  // pinyin → 模板
  std::map<std::string, Jv>
      rawTemplates;  // pinyin → 模板对象 Jv（adapter 回显用）
  G2p g2p;
  ExpandLexicon lexicon;
  std::map<std::string, FoundationProbes> foundation;
};

struct VoicebankLoadResult {
  std::optional<VoicebankAssets> assets;
  std::string error;
};

// Loads the four voicebank metadata files and reports which file failed when
// unsuccessful.
VoicebankLoadResult loadVoicebankAssetsChecked(const std::string& dir);

// 四文件全成功才返回；任一读/解压/解析失败 → nullopt
std::optional<VoicebankAssets> loadVoicebankAssets(const std::string& dir);

// f64 矩阵文件：hasHeader=true 跳过前 8 字节；expectedCount>0
// 时校验元素数，否则 nullopt
std::optional<std::vector<double>> loadF64File(const std::string& path,
                                               bool hasHeader,
                                               size_t expectedCount);

// R4108：行主序（row×band，已去 8B 头）→
// 块主序（(bk*rowCount+row)*blockWidth+k），引擎消费形态
//   JS transposeRowMajorVocal 的去头等价版（src/dst 均不含头元素）
std::vector<double> transposeRowMajorVocal(const std::vector<double>& rowMajor,
                                           size_t rowCount,
                                           size_t bandCount,
                                           size_t blockWidth);

}  // namespace supercharm::engine
