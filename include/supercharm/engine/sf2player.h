// sf2player.h —— SoundFont 2 采样回放器（offline-ui.js 乐器行分支的 C++ 移植）
//
// 对应 runtime/sf2-player.js（255 行）。乐器行 = 用 exe 实物 MidiTimber.sf2 的
// preset 采样回放， 不是加性谐波合成（R4171h9 notes 63.091）。
//
// 对拍域（engine-diff）：parsePresetZones / pickZone / noteFrames / antiAliasLP
// 逐值；
//   真 MidiTimber.sf2（61.8MB）驱动。
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace supercharm::engine {

struct Sf2Chunk {
  uint32_t s = 0;  // offset
  uint32_t z = 0;  // size
};

struct Sf2Shdr {
  uint32_t start = 0, end = 0, startLoop = 0, endLoop = 0, sampleRate = 0;
  int originalPitch = 0, pitchCorrection = 0;
};

struct Sf2Zone {
  int keyLo = 0, keyHi = 0, velLo = 0, velHi = 0;
  int sampleId = -1, rootKey = -1, coarse = 0, fine = 0, atten = 0, modes = 0;
  Sf2Shdr sh;
};

struct Sf2Sample {
  std::vector<double> x;
  uint32_t sr = 0, rootKey = 0;
  uint32_t loopStart = 0, loopEnd = 0;
  int modes = 0;
};

struct Sf2Layout {
  std::map<std::string, Sf2Chunk>
      C;  // pdta 子表（phdr/pbag/pgen/inst/ibag/igen/shdr）
  uint32_t smpl = 0;
  bool hasSmpl = false;
};

struct Sf2Handle {
  std::vector<uint8_t> buf;
  Sf2Layout layout;
  // 按需缓存（noteFrames/getSample 写入——handle 必须非 const）
  mutable std::map<std::string, std::optional<std::vector<Sf2Zone>>>
      presetZones;
  mutable std::map<std::string, Sf2Sample> samples;
};

// 解析 sf2 顶层 + pdta 表位置（读文件；进程级 shared 缓存，0 拷贝）
std::shared_ptr<const Sf2Handle> loadSf2(const std::string& path);

// 某preset（0-based preset number, bank 0）的全部 zone；不在 → nullopt
std::optional<std::vector<Sf2Zone>> parsePresetZones(const Sf2Handle& h,
                                                     int program,
                                                     int bank);

// 63 点 Blackman 窗 sinc FIR（R4171h10 抗混叠；sr<=targetSr 时原样返回）
std::vector<double> sf2AntiAliasLP(const std::vector<double>& x,
                                   double sr,
                                   double targetSr);

// 取 sample PCM（带缓存）；targetSr<=0 不做抗混叠
const Sf2Sample& sf2GetSample(const Sf2Handle& h,
                              const Sf2Zone& zone,
                              double targetSr);

// keyRange/velRange 匹配；退化 keyRange；再退化 zones[0]
const Sf2Zone* sf2PickZone(const std::vector<Sf2Zone>& zones, int key, int vel);

struct Sf2FrameOpts {
  const char* env = "sine";  // "sine" | "sample"
  double releaseSec = 0.035;
  int vel = 100;
  int bank = 0;
  const std::vector<double>* fMods =
      nullptr;  // 逐样本频率倍率（trill/drop 同加性口径）
  double gain = 1.0;
};

// 渲染一个音符 → f64 数组（长度 = round(durSec*sr) + release 样本）；该程序不在
// sf2 → nullopt
std::optional<std::vector<double>> sf2NoteFrames(const Sf2Handle& h,
                                                 int program,
                                                 int key,
                                                 double durSec,
                                                 double sr,
                                                 const Sf2FrameOpts& o);

}  // namespace supercharm::engine
