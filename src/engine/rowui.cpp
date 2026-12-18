// engine/rowui.cpp —— ④b 第 8c 批（逐行对齐 offline-ui.js
// notesFromRow/composeReady；默认路径无 env 开关）
#include "supercharm/engine/rowui.h"

#include <cmath>
#include <cstring>

namespace supercharm::engine {
namespace {

// UTF-8 → UTF-16 code units（JS charCodeAt；含代理对）
void utf8ToUtf16(const std::string& s, std::vector<unsigned>& out) {
  size_t i = 0;
  while (i < s.size()) {
    unsigned cp = (unsigned char)s[i++];
    if (cp < 0x80) {
      out.push_back(cp);
    } else if ((cp & 0xE0) == 0xC0) {
      if (i < s.size())
        cp = ((cp & 0x1F) << 6) | ((unsigned char)s[i++] & 0x3F);
      out.push_back(cp);
    } else if ((cp & 0xF0) == 0xE0) {
      cp = (cp & 0x0F) << 12;
      if (i < s.size()) cp |= (((unsigned char)s[i++] & 0x3F) << 6);
      if (i < s.size()) cp |= ((unsigned char)s[i++] & 0x3F);
      out.push_back(cp);
    } else if ((cp & 0xF8) == 0xF0) {
      cp = (cp & 0x07) << 18;
      if (i < s.size()) cp |= (((unsigned char)s[i++] & 0x3F) << 12);
      if (i < s.size()) cp |= (((unsigned char)s[i++] & 0x3F) << 6);
      if (i < s.size()) cp |= ((unsigned char)s[i++] & 0x3F);
      cp -= 0x10000;
      out.push_back(0xD800 + (cp >> 10));
      out.push_back(0xDC00 + (cp & 0x3FF));
    } else {
      out.push_back(cp);
    }
  }
}

}  // namespace

std::optional<RowNotesResult> notesFromRow(const Jv& row) {
  RowNotesResult out;
  const Jv* arr = row.get("_1164");
  const bool putClear = [&] {
    const Jv* p = row.get("_1159");
    return p && p->t == Jv::BOOL && p->b;
  }();
  double t = 0;
  long long openTieNote = -1;
  if (arr && arr->t == Jv::ARR) {
    for (size_t i = 0; i < arr->a.size(); i++) {
      const Jv& n = arr->a[i];
      const Jv* syl = n.get("_1621");
      const double dur = [&] {
        const Jv* d = n.get("_1635");
        return (d && d->t == Jv::NUM && d->n > 0) ? d->n : 0.0;
      }();
      const bool isRest = [&] {
        const Jv* r = syl ? syl->get("_1622") : nullptr;
        return r && r->t == Jv::BOOL && r->b;
      }();
      const bool isTied = [&] {
        const Jv* v = n.get("_1637");
        return v && v->t == Jv::BOOL && v->b;
      }();
      std::string lyric;
      if (!isRest) {
        const Jv* l = syl ? syl->get("_1640") : nullptr;
        if (l && l->t == Jv::STR)
          lyric = l->s;  // String(syl._1640 || '')（域收敛：字符串）
      }
      RowScoreNote sn;
      sn.id = "n" + std::to_string(i);
      sn.lyric = lyric;
      const Jv* m = n.get("_1634");
      sn.midi = (m && m->t == Jv::NUM) ? m->n : 60;
      sn.startSeconds = t;
      sn.endSeconds = t + dur;
      const Jv* lt = n.get("_2426");
      sn.oatLeft = (lt && lt->t == Jv::NUM) ? lt->n : 0;
      const Jv* rt = n.get("_2427");
      sn.oatRight = (rt && rt->t == Jv::NUM) ? rt->n : 0;
      sn.putClearInPreviousNote = putClear;
      const Jv* cd = n.get("_coda");
      sn.codaStage = cd && cd->t == Jv::BOOL && cd->b;

      if (isRest) {
        openTieNote = -1;
      } else {
        if (isTied) {
          if (openTieNote >= 0)
            out.notes[(size_t)openTieNote].endSeconds = t + dur;
        } else if (!lyric.empty()) {
          out.notes.push_back(sn);
          openTieNote = (long long)out.notes.size() - 1;
        } else {
          openTieNote = -1;
        }
        out.pitchNotes.push_back(std::move(sn));
      }
      t += dur;
    }
  }
  out.totalSeconds = t;
  return out;
}

std::optional<std::vector<uint8_t>> composeReady(const ReadyChannels& ch) {
  static const char* READY_CMD = "VocalMusicFromSpeechReady";
  std::vector<unsigned> cmdU16, hashU16;
  utf8ToUtf16(READY_CMD, cmdU16);
  utf8ToUtf16(ch.hash, hashU16);
  auto wStrSize = [](const std::vector<unsigned>& u) {
    return (size_t)(4 + 4 * u.size());
  };
  auto wF64Size = [](const std::vector<double>& a) {
    return (size_t)(4 + 8 * a.size());
  };
  auto chSize = [](const std::vector<double>& a) {
    return a.empty() ? (size_t)4 : (size_t)(4 + 8 * a.size());
  };

  size_t size = wStrSize(cmdU16) + wF64Size(ch.mainVocal) + 4;
  for (const auto& t : ch.timbres) size += wF64Size(t);
  size += wStrSize(hashU16) + 4 + chSize(ch.mod) + chSize(ch.beatMelody) +
          chSize(ch.beatDrum);

  std::vector<uint8_t> buf(size);
  size_t o = 0;
  auto w32 = [&](int32_t v) {
    buf[o] = (uint8_t)((uint32_t)v >> 24);
    buf[o + 1] = (uint8_t)((uint32_t)v >> 16);
    buf[o + 2] = (uint8_t)((uint32_t)v >> 8);
    buf[o + 3] = (uint8_t)v;
    o += 4;
  };
  auto wStr = [&](const std::vector<unsigned>& u) {
    w32((int32_t)u.size());
    for (unsigned c : u) w32((int32_t)c);
  };
  auto wF64s = [&](const std::vector<double>& a) {
    w32((int32_t)a.size());
    for (double x : a) {
      uint64_t bits;
      std::memcpy(&bits, &x, 8);
      for (int k = 0; k < 8; k++)
        buf[o + (size_t)k] = (uint8_t)(bits >> (8 * k));  // little-endian
      o += 8;
    }
  };
  auto wCh = [&](const std::vector<double>& a) {
    if (a.empty())
      w32(0);
    else
      wF64s(a);
  };

  wStr(cmdU16);
  wF64s(ch.mainVocal);
  w32((int32_t)ch.timbres.size());
  for (const auto& t : ch.timbres) wF64s(t);
  wStr(hashU16);
  w32(ch.hasIndex ? (int32_t)ch.index : 0);
  wCh(ch.mod);
  wCh(ch.beatMelody);
  wCh(ch.beatDrum);
  if (o != size) return std::nullopt;  // JS throw（尺寸不符）
  return buf;
}

// ---- 批8e：Ready 重排（engine-bridge.cjs reLayoutReadyForUi 逐行对齐）----
static std::optional<std::vector<uint8_t>> reLayoutReadyCore(
    const std::vector<uint8_t>& payload,
    int baseSlot,
    const std::vector<const std::vector<double>*>& slotOverride) {
  // ① 解析原 payload（wStr=4B BE len + 每 code unit 4B BE；wF64s=4B BE count +
  // f64 LE）
  size_t o = 0;
  const size_t N = payload.size();
  auto need = [&](size_t k) { return o + k <= N; };
  auto i32 = [&](int32_t& out) {
    if (!need(4)) return false;
    out = (int32_t)(((uint32_t)payload[o] << 24) |
                    ((uint32_t)payload[o + 1] << 16) |
                    ((uint32_t)payload[o + 2] << 8) | (uint32_t)payload[o + 3]);
    o += 4;
    return true;
  };
  auto readStr = [&](std::vector<unsigned>& u) {
    int32_t n = 0;
    if (!i32(n) || n < 0) return false;
    for (int32_t k = 0; k < n; k++) {
      int32_t c = 0;
      if (!i32(c)) return false;
      u.push_back((unsigned)c);
    }
    return true;
  };
  auto readF64s = [&](std::vector<double>& a) {
    int32_t n = 0;
    if (!i32(n) || n < 0) return false;
    a.resize((size_t)n);
    for (int32_t k = 0; k < n; k++) {
      if (!need(8)) return false;
      uint64_t bits = 0;
      for (int j = 0; j < 8; j++)
        bits |= (uint64_t)payload[o + (size_t)j] << (8 * j);  // little-endian
      o += 8;
      std::memcpy(&a[(size_t)k], &bits, 8);
    }
    return true;
  };

  std::vector<unsigned> cmdU, hashU;
  std::vector<double> main, mod, bml, bdr;
  std::vector<std::vector<double>> tims;
  if (!readStr(cmdU)) return std::nullopt;
  if (!readF64s(main)) return std::nullopt;
  int32_t tc = 0;
  if (!i32(tc) || tc < 0) return std::nullopt;
  for (int32_t c = 0; c < tc; c++) {
    std::vector<double> a;
    if (!readF64s(a)) return std::nullopt;
    tims.push_back(std::move(a));
  }
  if (!readStr(hashU)) return std::nullopt;
  int32_t idx = 0;
  if (!i32(idx)) return std::nullopt;
  if (!readF64s(mod) || !readF64s(bml) || !readF64s(bdr)) return std::nullopt;

  // ② 发声音源选择
  const std::vector<double>* slot0 =
      (!tims.empty() && !tims[0].empty()) ? &tims[0] : nullptr;
  auto pkOf = [](const std::vector<double>* a) {
    double m = 0;
    if (a)
      for (double x : *a) {
        const double v = std::fabs(x);
        if (v > m) m = v;
      }
    return m;
  };
  const double mainPk = pkOf(&main), slot0Pk = pkOf(slot0);
  const std::vector<double>* audio =
      (mainPk > 0 && !(slot0Pk > 0)) ? &main : slot0;
  auto slotPtr = [&](int32_t c) -> const std::vector<double>* {
    if (c == baseSlot) return audio;
    if (c >= 0 && (size_t)c < slotOverride.size())
      return slotOverride[(size_t)c];
    return nullptr;
  };
  const size_t n = audio ? audio->size() : main.size();

  // ③ 尺寸（wF64s 恒写 count；mod/bml/bdr 也是 wF64s 而非 wCh）
  size_t size = 4 + 4 * cmdU.size();
  size += 4 + 8 * n;
  size += 4;
  for (int32_t c = 0; c < tc; c++) {
    const std::vector<double>* e = slotPtr(c);
    if (e && !e->empty())
      size += 4 + 8 * e->size();
    else
      size += 4 + 8 * n;
  }
  size += 4 + 4 * hashU.size();
  size += 4;
  size += (4 + 8 * mod.size()) + (4 + 8 * bml.size()) + (4 + 8 * bdr.size());

  // ④ 写出
  std::vector<uint8_t> buf(size);
  size_t w = 0;
  auto w32 = [&](int32_t v) {
    buf[w] = (uint8_t)((uint32_t)v >> 24);
    buf[w + 1] = (uint8_t)((uint32_t)v >> 16);
    buf[w + 2] = (uint8_t)((uint32_t)v >> 8);
    buf[w + 3] = (uint8_t)v;
    w += 4;
  };
  auto wStr = [&](const std::vector<unsigned>& u) {
    w32((int32_t)u.size());
    for (unsigned c : u) w32((int32_t)c);
  };
  auto wF64s = [&](const std::vector<double>& a, bool zero) {
    w32((int32_t)a.size());
    for (size_t k = 0; k < a.size(); k++) {
      double x = zero ? 0.0 : a[k];
      uint64_t bits;
      std::memcpy(&bits, &x, 8);
      for (int j = 0; j < 8; j++)
        buf[w + (size_t)j] = (uint8_t)(bits >> (8 * j));  // little-endian
      w += 8;
    }
  };

  wStr(cmdU);
  w32((int32_t)n);
  for (size_t k = 0; k < n; k++) {  // main 全零
    for (int j = 0; j < 8; j++) buf[w + (size_t)j] = 0;
    w += 8;
  }
  w32(tc);
  for (int32_t c = 0; c < tc; c++) {
    const std::vector<double>* e = slotPtr(c);
    if (e && !e->empty())
      wF64s(*e, false);
    else {
      w32((int32_t)n);
      for (size_t k = 0; k < n; k++) {
        for (int j = 0; j < 8; j++) buf[w + (size_t)j] = 0;
        w += 8;
      }
    }
  }
  wStr(hashU);
  w32(idx);
  wF64s(mod, true);
  wF64s(bml, true);
  wF64s(bdr, true);
  if (w != size) return std::nullopt;  // JS throw（尺寸不符）
  return buf;
}

std::optional<std::vector<uint8_t>> reLayoutReadyForUi(
    const std::vector<uint8_t>& payload,
    const std::vector<std::vector<double>>& extraSlots) {
  std::vector<const std::vector<double>*> so(5, nullptr);
  for (size_t i = 0; i < extraSlots.size() && i + 1 < 5; i++)
    if (!extraSlots[i].empty()) so[i + 1] = &extraSlots[i];
  return reLayoutReadyCore(payload, 0, so);
}

std::optional<std::vector<uint8_t>> reLayoutReadyForUiSlots(
    const std::vector<uint8_t>& payload,
    int baseSlot,
    const std::vector<std::vector<double>>& slotAudios) {
  std::vector<const std::vector<double>*> so(5, nullptr);
  for (size_t i = 0; i < slotAudios.size() && i < 5; i++)
    if (!slotAudios[i].empty()) so[i] = &slotAudios[i];
  return reLayoutReadyCore(payload, baseSlot, so);
}

}  // namespace supercharm::engine
