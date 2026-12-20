// engine/json.h —— header-only 微型 JSON（④b 对拍 harness 专用）
// 只支持对拍需要的子集：null/true/false/number/string/array/object；数字解析
// strtod。 输出数字用 %.17g（round-trip）；NaN/Inf 序列化为
// null（对拍用例不产生它们，防呆）。
#pragma once
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace supercharm::engine {

struct Jv {
  enum T { NUL, BOOL, NUM, STR, ARR, OBJ } t = NUL;
  bool b = false;
  double n = 0;
  std::string s;
  std::vector<Jv> a;
  std::vector<std::pair<std::string, Jv>> o;

  static Jv num(double v) {
    Jv x;
    x.t = NUM;
    x.n = v;
    return x;
  }
  static Jv str(const std::string& v) {
    Jv x;
    x.t = STR;
    x.s = v;
    return x;
  }
  static Jv boolean(bool v) {
    Jv x;
    x.t = BOOL;
    x.b = v;
    return x;
  }
  static Jv nil() {
    Jv x;
    x.t = NUL;
    return x;
  }

  const Jv* get(const char* key) const {
    for (auto& kv : o)
      if (kv.first == key) return &kv.second;
    return nullptr;
  }
  double numOr(const char* key, double dflt) const {
    const Jv* v = get(key);
    return (v && v->t == NUM) ? v->n : dflt;
  }
};

struct JParser {
  const char *p = nullptr, *e = nullptr;
  bool ok = true;

  void ws() {
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
  }
  bool lit(const char* s) {
    size_t n = 0;
    while (s[n]) n++;
    if (e - p < static_cast<ptrdiff_t>(n)) return false;
    for (size_t i = 0; i < n; i++)
      if (p[i] != s[i]) return false;
    p += n;
    return true;
  }
  bool parseString(std::string& out) {
    if (p >= e || *p != '"') {
      ok = false;
      return false;
    }
    p++;
    out.clear();
    while (p < e) {
      char c = *p++;
      if (c == '"') return true;
      if (c != '\\') {
        out.push_back(c);
        continue;
      }
      if (p >= e) {
        ok = false;
        return false;
      }
      char esc = *p++;
      switch (esc) {
        case '"':
          out.push_back('"');
          break;
        case '\\':
          out.push_back('\\');
          break;
        case '/':
          out.push_back('/');
          break;
        case 'b':
          out.push_back('\b');
          break;
        case 'f':
          out.push_back('\f');
          break;
        case 'n':
          out.push_back('\n');
          break;
        case 'r':
          out.push_back('\r');
          break;
        case 't':
          out.push_back('\t');
          break;
        case 'u': {
          unsigned cp = 0;
          for (int k = 0; k < 4; k++) {
            if (p >= e) {
              ok = false;
              return false;
            }
            char h = *p++;
            cp = cp * 16 + static_cast<unsigned>(
                               h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
          }
          if (cp >= 0xD800 && cp <= 0xDBFF && e - p >= 6 && p[0] == '\\' &&
              p[1] == 'u') {
            unsigned lo = 0;
            const char* q = p + 2;
            for (int k = 0; k < 4; k++) {
              char h = *q++;
              lo = lo * 16 + static_cast<unsigned>(
                                 h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
            }
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
              cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
              p += 6;
            }
          }
          // UTF-8 编码
          if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
          } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
          } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
          } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
          }
          break;
        }
        default:
          ok = false;
          return false;
      }
    }
    ok = false;
    return false;
  }
  Jv value(int depth) {
    Jv v;
    if (depth > 64 || !ok) {
      ok = false;
      return v;
    }
    ws();
    if (p >= e) {
      ok = false;
      return v;
    }
    char c = *p;
    if (c == '{') {
      p++;
      v.t = Jv::OBJ;
      ws();
      if (p < e && *p == '}') {
        p++;
        return v;
      }
      for (;;) {
        std::string k;
        ws();
        if (!parseString(k)) return v;
        ws();
        if (p >= e || *p != ':') {
          ok = false;
          return v;
        }
        p++;
        Jv val = value(depth + 1);
        if (!ok) return v;
        v.o.emplace_back(std::move(k), std::move(val));
        ws();
        if (p < e && *p == ',') {
          p++;
          continue;
        }
        if (p < e && *p == '}') {
          p++;
          return v;
        }
        ok = false;
        return v;
      }
    }
    if (c == '[') {
      p++;
      v.t = Jv::ARR;
      ws();
      if (p < e && *p == ']') {
        p++;
        return v;
      }
      for (;;) {
        Jv val = value(depth + 1);
        if (!ok) return v;
        v.a.push_back(std::move(val));
        ws();
        if (p < e && *p == ',') {
          p++;
          continue;
        }
        if (p < e && *p == ']') {
          p++;
          return v;
        }
        ok = false;
        return v;
      }
    }
    if (c == '"') {
      v.t = Jv::STR;
      parseString(v.s);
      return v;
    }
    if (c == 't') {
      v.t = Jv::BOOL;
      v.b = true;
      if (!lit("true")) ok = false;
      return v;
    }
    if (c == 'f') {
      v.t = Jv::BOOL;
      v.b = false;
      if (!lit("false")) ok = false;
      return v;
    }
    if (c == 'n') {
      if (!lit("null")) ok = false;
      return v;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
      char* end = nullptr;
      v.t = Jv::NUM;
      v.n = std::strtod(p, &end);
      if (end == p) {
        ok = false;
        return v;
      }
      p = end;
      return v;
    }
    ok = false;
    return v;
  }
  static Jv parse(const std::string& text, bool& okOut) {
    JParser ps;
    ps.p = text.data();
    ps.e = text.data() + text.size();
    ps.ok = true;
    Jv v = ps.value(0);
    ps.ws();
    if (ps.p != ps.e) ps.ok = false;
    okOut = ps.ok;
    return v;
  }
};

inline void jescape(const std::string& s, std::string& out) {
  for (char c : s) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", c);
          out += buf;
        } else {
          out.push_back(c);
        }
    }
  }
}

inline void jwrite(const Jv& v, std::string& out) {
  char buf[64];
  switch (v.t) {
    case Jv::NUL:
      out += "null";
      break;
    case Jv::BOOL:
      out += v.b ? "true" : "false";
      break;
    case Jv::NUM:
      if (std::isnan(v.n) || std::isinf(v.n)) {
        out += "null";
      } else {
        std::snprintf(buf, sizeof buf, "%.17g", v.n);
        out += buf;
      }
      break;
    case Jv::STR:
      out += '"';
      jescape(v.s, out);
      out += '"';
      break;
    case Jv::ARR:
      out += '[';
      for (size_t i = 0; i < v.a.size(); i++) {
        if (i) out += ',';
        jwrite(v.a[i], out);
      }
      out += ']';
      break;
    case Jv::OBJ:
      out += '{';
      for (size_t i = 0; i < v.o.size(); i++) {
        if (i) out += ',';
        out += '"';
        jescape(v.o[i].first, out);
        out += "\":";
        jwrite(v.o[i].second, out);
      }
      out += '}';
      break;
  }
}

}  // namespace supercharm::engine
