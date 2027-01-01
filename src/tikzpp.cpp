// TikZ++ 0.3 - a fast vector-graphics engine for LuaLaTeX.
//
// One translation unit (this file plus the .inc files it includes), three uses:
//   -DFD_CLI     command-line program   tikzpp in.txt out.txt [repeat]
//   -DFD_MODULE  Lua C module           package.loadlib(..., "luaopen_tikzpp_core")
//   (neither)    plain object; call fd::render()
//
// Pipeline: lex -> parse to an AST (expressions are compiled to bytecode and
// names are resolved to slots once; procedures are expanded at the call site)
// -> execute -> PDF operators + label list + resources (forms, images, ...).

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <array>
#include <bitset>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#define FD_VERSION "0.4.1"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#endif
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace fd {

static size_t g_stackBudget = 400000;  // bytes of C++ stack the engine may use; raised when it runs on its own thread

// Source positions are encoded as (file index << FILE_SHIFT) | line so that an
// error inside an included file names that file.
static const int FILE_SHIFT = 20;
static const int LINE_MASK = (1 << FILE_SHIFT) - 1;
struct Error {
  std::string msg;
  int line = 0;
  std::string file, need;  // need: a file the engine wants from its caller
  Error() {}
  Error(std::string m, int l) : msg(std::move(m)), line(l) {}
};
struct Label {
  double x = 0, y = 0;
  int fx = 50, fy = 50;  // anchor: percent of the box that lies left of / above the point
  double rot = 0;        // degrees
  double width = 0;      // > 0: typeset in a paragraph box of this width (bp)
  int meas = -1;         // >= 0: index of the measured node box this label belongs to
  double m[4] = {1, 0, 0, 1};  // linear map applied to the text box (used by draped text)
  bool hasM = false;
  std::string color, font, text;
};
// kinds: 'g' ExtGState, 's' Shading, 'f' form XObject, 'i' image XObject.
// For 'f' and 'i' the body is "<dictionary entries on one line>\n<stream bytes>".
struct Res { char kind; std::string name, gid, body; };  // name: local alias used in the stream; gid: identity across the document
struct Meas { std::string font, text; double width = 0; };  // a node label TeX has to measure
struct Result {
  std::string ops;
  double w = 0, h = 0;
  bool autoBox = true;
  std::vector<Label> labels;
  std::vector<Res> res;
  std::vector<Meas> meas;           // node labels, in creation order
  bool needMeasure = false;         // true when the sizes in the request were missing or stale
  std::vector<std::string> deps;    // files read (include / csv)
  std::string warn, print;
};
// What the caller hands to the engine. Files are supplied by the caller (the
// Lua layer reads include/csv files itself so the cache can track them).
struct Request {
  std::string src;
  std::map<std::string, std::string> files;
  struct Var { std::string name, val; bool num = true; };
  std::vector<Var> vars;
  std::vector<std::array<double, 3>> sizes;  // measured node boxes: width, height, depth (bp)
  bool haveSizes = false;
  bool noForms = false;
  std::string root;  // command-line use: read missing files from this directory
};

// ================================================================ utilities
static void putnum(std::string& s, double v, int dg) {
  if (!(v == v)) v = 0;
  if (v > 1e8) v = 1e8;
  else if (v < -1e8) v = -1e8;
  const long long sc = dg >= 3 ? 1000 : 100;
  long long n = llround(v * (double)sc);
  if (n == 0) { s += '0'; return; }
  if (n < 0) { s += '-'; n = -n; }
  long long ip = n / sc, fp = n % sc;
  char buf[40];
  int k = 0;
  if (ip == 0) buf[k++] = '0';
  else {
    char tmp[24];
    int m = 0;
    while (ip) { tmp[m++] = (char)('0' + ip % 10); ip /= 10; }
    while (m) buf[k++] = tmp[--m];
  }
  if (fp) {
    buf[k++] = '.';
    if (sc == 1000) { buf[k++] = (char)('0' + fp / 100); buf[k++] = (char)('0' + (fp / 10) % 10); buf[k++] = (char)('0' + fp % 10); }
    else { buf[k++] = (char)('0' + fp / 10); buf[k++] = (char)('0' + fp % 10); }
    while (buf[k - 1] == '0') k--;
  }
  s.append(buf, (size_t)k);
}
static inline double clamp01(double v) { return v != v ? 0 : (v < 0 ? 0 : (v > 1 ? 1 : v)); }
static inline bool fin(double v) { return std::isfinite(v); }
static long safeLong(double v, long lo, long hi) {
  if (!(v == v)) return lo;
  if (v <= (double)lo) return lo;
  if (v >= (double)hi) return hi;
  return (long)v;
}
static std::string hash8(const std::string& s) {
  uint32_t h = 2166136261u;
  for (unsigned char c : s) { h ^= c; h *= 16777619u; }
  char b[16];
  snprintf(b, sizeof b, "%08x", h);
  return b;
}

struct Color { double r = 0, g = 0, b = 0; };
static void rgbOp(std::string& o, const Color& c, const char* op) {
  putnum(o, clamp01(c.r), 3); o += ' '; putnum(o, clamp01(c.g), 3); o += ' '; putnum(o, clamp01(c.b), 3);
  o += ' '; o += op; o += '\n';
}
static std::string rgbStr(const Color& c) {
  char b[64];
  snprintf(b, sizeof b, "%.3f,%.3f,%.3f", clamp01(c.r), clamp01(c.g), clamp01(c.b));
  return b;
}

static bool namedColor(const std::string& n, Color& c) {
  static const std::map<std::string, Color> t = {
      {"black", {0, 0, 0}},          {"white", {1, 1, 1}},          {"red", {0.86, 0.12, 0.12}},
      {"green", {0.10, 0.60, 0.25}}, {"blue", {0.12, 0.30, 0.85}},  {"cyan", {0, 0.75, 0.85}},
      {"magenta", {0.85, 0.15, 0.65}}, {"yellow", {1, 0.85, 0.1}},  {"orange", {1, 0.55, 0.05}},
      {"purple", {0.5, 0.15, 0.7}},  {"brown", {0.55, 0.35, 0.15}}, {"gray", {0.5, 0.5, 0.5}},
      {"grey", {0.5, 0.5, 0.5}},     {"lightgray", {0.8, 0.8, 0.8}}, {"darkgray", {0.25, 0.25, 0.25}},
      {"lime", {0.6, 0.85, 0.1}},    {"olive", {0.5, 0.5, 0}},      {"pink", {1, 0.6, 0.75}},
      {"teal", {0, 0.5, 0.5}},       {"violet", {0.55, 0.3, 0.85}}, {"gold", {1, 0.78, 0}},
      {"navy", {0, 0, 0.5}},         {"maroon", {0.5, 0, 0}},       {"sky", {0.4, 0.75, 1}}};
  auto it = t.find(n);
  if (it == t.end()) return false;
  c = it->second;
  return true;
}

struct CMap { std::string name; std::vector<Color> st; };
static const std::vector<CMap>& cmapTable() {
  static const std::vector<CMap> t = [] {
    std::vector<CMap> v;
    auto add = [&](const char* name, const char* list) {
      CMap m;
      m.name = name;
      std::string s = list;
      for (size_t i = 0; i + 6 <= s.size(); i += 7) {
        auto hx = [&](size_t o) { return strtol(s.substr(i + o, 2).c_str(), nullptr, 16) / 255.0; };
        m.st.push_back(Color{hx(0), hx(2), hx(4)});
      }
      v.push_back(m);
    };
    add("viridis", "440154 482878 3E4A89 31688E 26828E 1F9E89 35B779 6DCD59 B4DE2C FDE725");
    add("plasma", "0D0887 47039F 7301A8 9C179E BD3786 D8576B ED7953 FA9E3B FDC926 F0F921");
    add("magma", "000004 180F3E 451077 721F81 9F2F7F CD4071 F1605D FD9567 FEC98D FCFDBF");
    add("inferno", "000004 1B0C42 4B0C6B 781C6D A52C60 CF4446 ED6925 FB9A06 F7D03C FCFFA4");
    add("turbo", "30123B 4662D7 36AAF9 1AE4B6 72FE5E C7EF34 FABA39 F66B19 CB2A04 7A0403");
    add("coolwarm", "3B4CC0 7B9FF9 C0D4F5 DDDDDD F2CBB7 EE8468 B40426");
    add("jet", "00007F 0000FF 007FFF 00FFFF 7FFF7F FFFF00 FF7F00 FF0000 7F0000");
    add("hot", "000000 FF0000 FFFF00 FFFFFF");
    add("rainbow", "FF0000 FFFF00 00FF00 00FFFF 0000FF FF00FF");
    add("cool", "00FFFF FF00FF");
    add("gray", "000000 FFFFFF");
    return v;
  }();
  return t;
}
static int cmapFind(const std::string& name, bool& rev) {
  std::string n = name;
  rev = false;
  if (n.size() > 2 && n.compare(n.size() - 2, 2, "_r") == 0) { rev = true; n.resize(n.size() - 2); }
  const auto& t = cmapTable();
  for (size_t i = 0; i < t.size(); i++) if (t[i].name == n) return (int)i;
  return -1;
}
static Color cmapAt(int id, bool rev, double t) {
  const auto& st = cmapTable()[(size_t)id].st;
  t = clamp01(t);
  if (rev) t = 1 - t;
  double pos = t * (double)(st.size() - 1);
  size_t i = (size_t)pos;
  if (i >= st.size() - 1) return st.back();
  double f = pos - (double)i;
  const Color &a = st[i], &b = st[i + 1];
  return Color{a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f};
}
static Color hsv2rgb(double h, double s, double v) {
  h = h - std::floor(h);
  s = clamp01(s); v = clamp01(v);
  double r = v, g = v, b = v;
  if (s > 0) {
    double hh = h * 6;
    int i = (int)hh;
    double f = hh - i, p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (i % 6) {
      case 0: r = v; g = t; b = p; break;
      case 1: r = q; g = v; b = p; break;
      case 2: r = p; g = v; b = t; break;
      case 3: r = p; g = q; b = v; break;
      case 4: r = t; g = p; b = v; break;
      default: r = v; g = p; b = q; break;
    }
  }
  return Color{r, g, b};
}
static std::string shadingBody(const std::vector<Color>& st) {
  auto c3 = [](const Color& c) {
    std::string s;
    putnum(s, clamp01(c.r), 3); s += ' '; putnum(s, clamp01(c.g), 3); s += ' '; putnum(s, clamp01(c.b), 3);
    return s;
  };
  std::string f;
  size_t n = st.size();
  if (n == 2) {
    f = "<< /FunctionType 2 /Domain [0 1] /C0 [" + c3(st[0]) + "] /C1 [" + c3(st[1]) + "] /N 1 >>";
  } else {
    f = "<< /FunctionType 3 /Domain [0 1] /Functions [";
    for (size_t i = 0; i + 1 < n; i++)
      f += "<< /FunctionType 2 /Domain [0 1] /C0 [" + c3(st[i]) + "] /C1 [" + c3(st[i + 1]) + "] /N 1 >> ";
    f += "] /Bounds [";
    for (size_t i = 1; i + 1 < n; i++) { char b[24]; snprintf(b, sizeof b, "%.4f ", (double)i / (double)(n - 1)); f += b; }
    f += "] /Encode [";
    for (size_t i = 0; i + 1 < n; i++) f += "0 1 ";
    f += "] >>";
  }
  return "<< /ShadingType 2 /ColorSpace /DeviceRGB /Coords [0 0 1 0] /Function " + f + " /Extend [true true] >>";
}

// ==================================================================== lexer
enum TT { T_END, T_NL, T_NUM, T_ID, T_STR, T_HEX, T_PUNCT, T_DOTS, T_ARROW };
// T_PUNCT codes: ( ) , = { } : + - * / ^ ! [ ] < > . %   and  L(<=) G(>=) E(==) N(!=) &(&&) |(||)
struct Tok { TT t; std::string s; double v; char c; int line; bool sp; };

static std::vector<Tok> lex(const std::string& src, int line0 = 1) {
  std::vector<Tok> out;
  out.reserve(src.size() / 3 + 8);
  int line = line0;
  size_t i = 0, n = src.size();
  bool sp = true;
  auto push = [&](TT t, const std::string& s = std::string(), double v = 0, char c = 0) {
    out.push_back(Tok{t, s, v, c, line, sp});
    sp = false;
  };
  auto bol = [&]() { return out.empty() || out.back().t == T_NL; };
  while (i < n) {
    char ch = src[i];
    if (ch == '\n') { push(T_NL); line++; i++; sp = true; continue; }
    if (ch == ';') { push(T_NL); i++; sp = true; continue; }
    if (ch == ' ' || ch == '\t' || ch == '\r') { i++; sp = true; continue; }
    if (ch == '/' && i + 1 < n && src[i + 1] == '/') { while (i < n && src[i] != '\n') i++; continue; }
    if (ch == '/' && i + 1 < n && src[i + 1] == '*') {  // block comment
      size_t j = i + 2;
      while (j + 1 < n && !(src[j] == '*' && src[j + 1] == '/')) { if (src[j] == '\n') line++; j++; }
      if (j + 1 >= n) throw Error{"unterminated /* comment", line};
      i = j + 2;
      continue;
    }
    if (ch == '%' && bol()) { while (i < n && src[i] != '\n') i++; continue; }
    if (ch == '"') {
      size_t j = i + 1;
      std::string s;
      while (j < n && src[j] != '"' && src[j] != '\n') s += src[j++];
      if (j >= n || src[j] != '"') throw Error{"unterminated string", line};
      push(T_STR, s);
      i = j + 1;
      continue;
    }
    if (isdigit((unsigned char)ch) || (ch == '.' && i + 1 < n && isdigit((unsigned char)src[i + 1]))) {
      size_t j = i;
      while (j < n && isdigit((unsigned char)src[j])) j++;
      if (j < n && src[j] == '.' && j + 1 < n && isdigit((unsigned char)src[j + 1])) {
        j++;
        while (j < n && isdigit((unsigned char)src[j])) j++;
      }
      if (j < n && (src[j] == 'e' || src[j] == 'E')) {  // exponent: 1e9, 2.5E-3
        size_t k = j + 1;
        if (k < n && (src[k] == '+' || src[k] == '-')) k++;
        if (k < n && isdigit((unsigned char)src[k])) { while (k < n && isdigit((unsigned char)src[k])) k++; j = k; }
      }
      push(T_NUM, "", strtod(src.substr(i, j - i).c_str(), nullptr));
      i = j;
      continue;
    }
    if (isalpha((unsigned char)ch) || ch == '_') {
      size_t j = i;
      while (j < n && (isalnum((unsigned char)src[j]) || src[j] == '_')) j++;
      push(T_ID, src.substr(i, j - i));
      i = j;
      continue;
    }
    if (ch == '#') {
      size_t j = i + 1;
      while (j < n && isxdigit((unsigned char)src[j])) j++;
      size_t len = j - i - 1;
      if (len != 3 && len != 6) throw Error{"bad hex colour (use #rgb or #rrggbb)", line};
      push(T_HEX, src.substr(i + 1, len));
      i = j;
      continue;
    }
    if (ch == '.' && i + 1 < n && src[i + 1] == '.') { push(T_DOTS); i += 2; continue; }
    if (ch == '<' && sp && i + 2 < n && src[i + 1] == '-' && src[i + 2] == '>') { push(T_ARROW, "<->"); i += 3; continue; }
    if (ch == '<' && sp && i + 1 < n && src[i + 1] == '-') { push(T_ARROW, "<-"); i += 2; continue; }
    if (ch == '-' && i + 1 < n && src[i + 1] == '>') { push(T_ARROW, "->"); i += 2; continue; }
    if (i + 1 < n) {
      char d = src[i + 1];
      char code = 0;
      if (ch == '<' && d == '=') code = 'L';
      else if (ch == '>' && d == '=') code = 'G';
      else if (ch == '=' && d == '=') code = 'E';
      else if (ch == '!' && d == '=') code = 'N';
      else if (ch == '&' && d == '&') code = '&';
      else if (ch == '|' && d == '|') code = '|';
      if (code) { push(T_PUNCT, "", 0, code); i += 2; continue; }
    }
    if (ch && strchr("(),={}:+-*/^![]<>.%?", ch)) { push(T_PUNCT, "", 0, ch); i++; continue; }
    throw Error{std::string("unexpected character '") + ch + "'", line};
  }
  push(T_NL);
  push(T_END);
  return out;
}

// ============================================================ expression VM
enum Op : uint8_t {
  O_CONST, O_VAR, O_ADD, O_SUB, O_MUL, O_DIV, O_MOD, O_POW, O_NEG, O_NOT,
  O_LT, O_LE, O_GT, O_GE, O_EQ, O_NE, O_AND, O_OR, O_F1, O_F2, O_F3,
  O_AT, O_LEN, O_AGG, O_USER, O_NODE, O_STRLEN, O_TERN, O_JZ, O_JMP, O_CALLP, O_AT2, O_AGG2
};
struct Instr { uint8_t op; int a; int b; double v; };
struct Code { std::vector<Instr> ins; bool isConst = false; double cval = 0; bool hasJump = false; };

enum { F_SIN, F_COS, F_TAN, F_ASIN, F_ACOS, F_ATAN, F_SINH, F_COSH, F_TANH, F_EXP, F_LN, F_LOG, F_SQRT,
       F_ABS, F_FLOOR, F_CEIL, F_ROUND, F_SIGN, F_SIND, F_COSD, F_TAND, F_RAD, F_DEG, F_FRACT, F_SQ, F_CBRT,
       F_TRUNC, F_SEED, F_RAND0 };
static const struct { const char* n; int id; } F1T[] = {
    {"sin", F_SIN}, {"cos", F_COS}, {"tan", F_TAN}, {"asin", F_ASIN}, {"acos", F_ACOS}, {"atan", F_ATAN},
    {"sinh", F_SINH}, {"cosh", F_COSH}, {"tanh", F_TANH}, {"exp", F_EXP}, {"ln", F_LN}, {"log", F_LOG},
    {"sqrt", F_SQRT}, {"abs", F_ABS}, {"floor", F_FLOOR}, {"ceil", F_CEIL}, {"round", F_ROUND},
    {"sign", F_SIGN}, {"sind", F_SIND}, {"cosd", F_COSD}, {"tand", F_TAND}, {"rad", F_RAD}, {"deg", F_DEG},
    {"fract", F_FRACT}, {"sq", F_SQ}, {"cbrt", F_CBRT}, {"trunc", F_TRUNC}, {"seed", F_SEED}};
enum { G_ATAN2, G_MIN, G_MAX, G_POW, G_MOD, G_HYPOT };
static const struct { const char* n; int id; } F2T[] = {
    {"atan2", G_ATAN2}, {"min", G_MIN}, {"max", G_MAX}, {"pow", G_POW}, {"mod", G_MOD}, {"hypot", G_HYPOT}};
enum { H_CLAMP, H_LERP, H_SELECT, H_SMOOTH };
static const struct { const char* n; int id; } F3T[] = {
    {"clamp", H_CLAMP}, {"lerp", H_LERP}, {"select", H_SELECT}, {"smoothstep", H_SMOOTH}};
enum { A_LEN, A_SUM, A_MEAN, A_MIN, A_MAX, A_PROD, A_VAR, A_STD, A_MEDIAN, A_NORM, A_ROWS, A_COLS, A_DET, A_TRACE, A_DOT };
static const struct { const char* n; int id; } AGT[] = {
    {"len", A_LEN}, {"sum", A_SUM}, {"mean", A_MEAN}, {"amin", A_MIN}, {"amax", A_MAX}, {"prod", A_PROD},
    {"variance", A_VAR}, {"stddev", A_STD}, {"median", A_MEDIAN}, {"norm", A_NORM}, {"rows", A_ROWS}, {"cols", A_COLS},
    {"det", A_DET}, {"trace", A_TRACE}, {"dot", A_DOT}};

static inline bool truthy(double x) { return x == x && x != 0; }
static inline bool approxEq(double a, double b) {
  return std::fabs(a - b) <= 1e-9 * std::max(1.0, std::max(std::fabs(a), std::fabs(b)));
}
static inline double floorMod(double a, double b) {
  if (b == 0) return NAN;
  double r = std::fmod(a, b);
  if (r != 0 && ((r < 0) != (b < 0))) r += b;
  return r;
}
static double f1(int id, double x) {
  switch (id) {
    case F_SIN: return std::sin(x);
    case F_COS: return std::cos(x);
    case F_TAN: return std::tan(x);
    case F_ASIN: return std::asin(x);
    case F_ACOS: return std::acos(x);
    case F_ATAN: return std::atan(x);
    case F_SINH: return std::sinh(x);
    case F_COSH: return std::cosh(x);
    case F_TANH: return std::tanh(x);
    case F_EXP: return std::exp(x);
    case F_LN: return std::log(x);
    case F_LOG: return std::log10(x);
    case F_SQRT: return std::sqrt(x);
    case F_ABS: return std::fabs(x);
    case F_FLOOR: return std::floor(x);
    case F_CEIL: return std::ceil(x);
    case F_ROUND: return std::round(x);
    case F_SIGN: return (double)((x > 0) - (x < 0));
    case F_SIND: return std::sin(x * M_PI / 180);
    case F_COSD: return std::cos(x * M_PI / 180);
    case F_TAND: return std::tan(x * M_PI / 180);
    case F_RAD: return x * M_PI / 180;
    case F_DEG: return x * 180 / M_PI;
    case F_FRACT: return x - std::floor(x);
    case F_SQ: return x * x;
    case F_CBRT: return std::cbrt(x);
    case F_TRUNC: return std::trunc(x);
  }
  return NAN;
}
static double f2(int id, double a, double b) {
  switch (id) {
    case G_ATAN2: return std::atan2(a, b);
    case G_MIN: return (a < b) ? a : b;
    case G_MAX: return (a > b) ? a : b;
    case G_POW: return std::pow(a, b);
    case G_MOD: return floorMod(a, b);
    case G_HYPOT: return std::hypot(a, b);
  }
  return NAN;
}
static double f3(int id, double a, double b, double c) {
  switch (id) {
    case H_CLAMP: return a < b ? b : (a > c ? c : a);
    case H_LERP: return a + (b - a) * c;
    case H_SELECT: return truthy(a) ? b : c;
    case H_SMOOTH: {
      double t = (c - a) == 0 ? 0 : (b - a) / (c - a);  // smoothstep(edge0, x, edge1)
      t = clamp01(t);
      return t * t * (3 - 2 * t);
    }
  }
  return NAN;
}
static double binop(int op, double a, double b) {
  switch (op) {
    case O_ADD: return a + b;
    case O_SUB: return a - b;
    case O_MUL: return a * b;
    case O_DIV: return a / b;
    case O_MOD: return floorMod(a, b);
    case O_POW: return std::pow(a, b);
    case O_LT: return (a < b && !approxEq(a, b)) ? 1 : 0;
    case O_LE: return (a < b || approxEq(a, b)) ? 1 : 0;
    case O_GT: return (a > b && !approxEq(a, b)) ? 1 : 0;
    case O_GE: return (a > b || approxEq(a, b)) ? 1 : 0;
    case O_EQ: return approxEq(a, b) ? 1 : 0;
    case O_NE: return approxEq(a, b) ? 0 : 1;
    case O_AND: return (truthy(a) && truthy(b)) ? 1 : 0;
    case O_OR: return (truthy(a) || truthy(b)) ? 1 : 0;
  }
  return NAN;
}

struct ENode;
typedef std::unique_ptr<ENode> NP;
struct ENode {
  uint8_t op = O_CONST;
  int a = 0, b = 0;
  double v = 0;
  bool cst = false;
  std::vector<NP> k;
};
static NP mkConst(double v) {
  NP n(new ENode);
  n->op = O_CONST; n->v = v; n->cst = true;
  return n;
}
static NP mkN(uint8_t op, int a, int b, std::vector<NP> k, bool pure) {
  NP n(new ENode);
  n->op = op; n->a = a; n->b = b; n->k = std::move(k);
  bool c = pure;
  if (c) for (auto& x : n->k) if (!x->cst) { c = false; break; }
  n->cst = c;
  return n;
}
static double constEval(const ENode* n) {
  switch (n->op) {
    case O_CONST: return n->v;
    case O_NEG: return -constEval(n->k[0].get());
    case O_NOT: return truthy(constEval(n->k[0].get())) ? 0 : 1;
    case O_TERN: return truthy(constEval(n->k[0].get())) ? constEval(n->k[1].get()) : constEval(n->k[2].get());
    case O_F1: return f1(n->a, constEval(n->k[0].get()));
    case O_F2: return f2(n->a, constEval(n->k[0].get()), constEval(n->k[1].get()));
    case O_F3: return f3(n->a, constEval(n->k[0].get()), constEval(n->k[1].get()), constEval(n->k[2].get()));
    default: return binop(n->op, constEval(n->k[0].get()), constEval(n->k[1].get()));
  }
}

// ================================================================ AST types
struct Arr { int arity = 1; int cols = 0; std::vector<double> d; };  // cols > 0: a matrix (row-major, cols per row)  // arity 1 numbers, 2 points, 3 points in space
struct UFunc { std::vector<int> params; Code body; };

struct ArrSpec;
struct Loop { int var = -1, srcArr = -1, srcArity = 1; Code from, to, step; bool hasStep = false; };
struct ArrSpec {
  int kind = 0;  // 0 list, 1 comprehension, 2 range, 3 linspace, 4 copy, 5 csv, 6 matrix (rows), 7 array function
  int dim = 1;             // 2 for matrices
  std::vector<Loop> loops; // comprehension clauses: for i in a..b for j in c..d (nested loops)
  std::vector<std::shared_ptr<ArrSpec>> rows;  // kind 6: one spec per row, or (with loops) the row template
  int fn = -1;             // kind 7
  std::vector<int> fnArr;
  std::vector<Code> fnNum;
  int arity = 1;
  std::vector<Code> e;     // list: flattened elements; comprehension: one expr per component
  int var = -1;            // comprehension variable (number slot, or point-alias array slot)
  int srcArr = -1;         // comprehension over an array
  int srcArity = 1;
  Code from, to, step, n;
  bool hasStep = false;
  Code filter;
  bool hasFilter = false;
  std::vector<double> csv;          // kind 5: data read from a csv file while parsing
  std::vector<std::string> strs;    // text lists read from a csv file
};

struct PtItem {
  uint8_t kind = 0;  // 0 (x,y)   1 (r:angle)   2 array   3 node anchor   4 (x,y,z)
  bool rel = false;
  Code a, b, c;
  int arr = -1;
  Code idx;
  bool hasIdx = false;
  int arity = 2;      // kind 2: components per point of the array (2 or 3)
  int node = -1;      // kind 3: node symbol slot
  int anchor = 0;     // kind 3: 0 = the node itself (centre, clipped by connectors), else an anchor code
  Code nidx;          // kind 3: node array index
  bool hasNidx = false;
};

struct ColorAtom {
  uint8_t kind = 0;  // 0 const, 1 rgb(a,b,c), 2 cmap(a), 3 hsv(a,b,c), 4 whole cmap (gradient)
  Color c;
  int cmap = -1;
  bool rev = false;
  Code a, b, d;
};
struct ColorMix { Code pct; bool hasOther = false; ColorAtom other; };
struct ColorSpec {
  bool none = false, isGrad = false;
  ColorAtom base;
  std::vector<ColorMix> mixes;
  std::vector<ColorAtom> stops;
};

enum { K_COLOR, K_FILL, K_FILLFLAG, K_LW, K_TIP, K_OPACITY, K_FILLOP, K_STROKEOP, K_CAP, K_JOIN, K_DASH,
       K_DASHKIND, K_ARROWS, K_EVENODD, K_ANGLE, K_TCOLOR, K_HEAD };
struct StyleOp { uint8_t key = 0; ColorSpec col; Code c; int iv = 0; std::vector<Code> list; };

enum { X_R, X_RX, X_RY, X_STEP, X_STEPX, X_STEPY, X_SAMPLES, X_DIST, X_FONT, X_CLOSE, X_PIE, X_AREA, X_ABOVE,
       X_BELOW, X_LEFT, X_RIGHT, X_NOLABELS, X_YMIN, X_YMAX, X_ROT, X_CLOSED, X_TENSION,
       // nodes, connectors, labels
       X_PAD, X_MINW, X_MINH, X_WIDTH, X_GAP, X_BEND, X_ELBOW_HV, X_ELBOW_VH, X_LABEL, X_POS, X_SLOPED, X_SHAPE_R,
       X_SEP, X_OUT,
       // charts and series
       X_XLABEL, X_YLABEL, X_TITLE, X_XLOG, X_YLOG, X_GRIDLINES, X_LEGEND, X_XMIN, X_XMAX, X_BINS, X_MARK, X_MARKSIZE,
       X_BARW, X_XTICKS, X_YTICKS, X_XTICKLABELS, X_NOLEGEND, X_STACK, X_NORM, X_CATS, X_SMOOTH, X_NOAXES, X_LEGENDPOS,
       X_FONTSIZE, X_ERR, X_XFMT, X_YFMT, X_MINORTICKS, X_BOX,
       // images and 3D
       X_CMAP, X_VMIN, X_VMAX, X_PIXW, X_PIXH, X_SMOOTHIMG, X_WIRE, X_SHADE, X_NSAMP, X_NU, X_NV, X_AMB, X_ZLO, X_ZHI,
       X_XLIM, X_YLIM, X_ZLIM, X_FROM, X_TO, X_ITER,
       // plots and media (0.4)
       X_LEVELS, X_Y0, X_STEPS, X_COLORBAR, X_LEN, X_ALT,
       X_HIDDEN, X_SHADOW, X_GROUND, X_SPEC, X_EXACT,
       // 3D scene (0.4.1)
       X_SHINE, X_RIM, X_FLAT, X_CREASE, X_NORECV, X_NOFLOOR, X_BY, X_NAME, X_INTENSITY, X_POINT, X_ADD, X_SOFT, X_RES,
       X_STRENGTH, X_GHOST, X_EDGES, X_UNLIT, X_CLABEL, X_OFF, X_ZOFF, X_NOCAST, X_TICKS3, X_ZLABEL, X_Y2, X_Y2LABEL, X_Y2LIM, X_Y2LOG, X_GAPX, X_GAPY,
       X_COUNT };
struct ExDef { int id; char type; const char* name; };
// type: n number, f flag, s string (literal or text variable)
static const ExDef EXD[] = {
    {X_R, 'n', "r"}, {X_RX, 'n', "rx"}, {X_RY, 'n', "ry"}, {X_STEP, 'n', "step"}, {X_STEPX, 'n', "stepx"},
    {X_STEPY, 'n', "stepy"}, {X_SAMPLES, 'n', "samples"}, {X_DIST, 'n', "dist"}, {X_FONT, 's', "font"},
    {X_CLOSE, 'f', "close"}, {X_PIE, 'f', "pie"}, {X_AREA, 'f', "area"}, {X_ABOVE, 'f', "above"},
    {X_BELOW, 'f', "below"}, {X_LEFT, 'f', "left"}, {X_RIGHT, 'f', "right"}, {X_NOLABELS, 'f', "nolabels"},
    {X_YMIN, 'n', "ymin"}, {X_YMAX, 'n', "ymax"}, {X_ROT, 'n', "rot"}, {X_CLOSED, 'f', "closed"},
    {X_TENSION, 'n', "tension"},
    {X_PAD, 'n', "pad"}, {X_MINW, 'n', "minw"}, {X_MINH, 'n', "minh"}, {X_WIDTH, 'n', "width"}, {X_GAP, 'n', "gap"},
    {X_BEND, 'n', "bend"}, {X_ELBOW_HV, 'f', "hv"}, {X_ELBOW_VH, 'f', "vh"}, {X_LABEL, 's', "label"},
    {X_POS, 'n', "pos"}, {X_SLOPED, 'f', "sloped"}, {X_SHAPE_R, 'n', "corner"}, {X_SEP, 'n', "sep"}, {X_OUT, 'n', "out"},
    {X_XLABEL, 's', "xlabel"}, {X_YLABEL, 's', "ylabel"}, {X_TITLE, 's', "title"}, {X_XLOG, 'f', "xlog"},
    {X_YLOG, 'f', "ylog"}, {X_GRIDLINES, 'f', "grid"}, {X_LEGEND, 's', "legend"}, {X_XMIN, 'n', "xmin"},
    {X_XMAX, 'n', "xmax"}, {X_BINS, 'n', "bins"}, {X_MARK, 's', "mark"}, {X_MARKSIZE, 'n', "marksize"},
    {X_BARW, 'n', "barwidth"}, {X_XTICKS, 'n', "xticks"}, {X_YTICKS, 'n', "yticks"}, {X_XTICKLABELS, 's', "xticklabels"},
    {X_NOLEGEND, 'f', "nolegend"}, {X_STACK, 'f', "stacked"}, {X_NORM, 'f', "density"}, {X_CATS, 's', "cats"},
    {X_SMOOTH, 'f', "smooth"}, {X_NOAXES, 'f', "noaxes"}, {X_LEGENDPOS, 's', "legendpos"}, {X_FONTSIZE, 's', "labelfont"},
    {X_ERR, 'n', "yerr"}, {X_XFMT, 's', "xfmt"}, {X_YFMT, 's', "yfmt"}, {X_MINORTICKS, 'f', "minorticks"}, {X_BOX, 'f', "box"},
    {X_CMAP, 's', "cmap"}, {X_VMIN, 'n', "vmin"}, {X_VMAX, 'n', "vmax"}, {X_PIXW, 'n', "pixw"}, {X_PIXH, 'n', "pixh"},
    {X_SMOOTHIMG, 'f', "interpolate"}, {X_WIRE, 'f', "wire"}, {X_SHADE, 'f', "shade"}, {X_NSAMP, 'n', "n"},
    {X_NU, 'n', "nu"}, {X_NV, 'n', "nv"}, {X_AMB, 'n', "ambient"}, {X_ZLO, 'n', "zmin"}, {X_ZHI, 'n', "zmax"},
    {X_XLIM, 'r', "xlim"}, {X_YLIM, 'r', "ylim"}, {X_ZLIM, 'r', "zlim"}, {X_ITER, 'n', "iter"},
    {X_LEVELS, 'n', "levels"}, {X_Y0, 'n', "y0"}, {X_STEPS, 'n', "steps"}, {X_COLORBAR, 'f', "colorbar"},
    {X_LEN, 'n', "len"}, {X_ALT, 's', "alt"},
    {X_HIDDEN, 'f', "hidden"}, {X_SHADOW, 'f', "shadow"}, {X_GROUND, 'n', "ground"}, {X_SPEC, 'n', "spec"}, {X_EXACT, 'f', "exact"},
    {X_SHINE, 'n', "shine"}, {X_RIM, 'n', "rim"}, {X_FLAT, 'f', "flat"}, {X_CREASE, 'n', "crease"}, {X_NORECV, 'f', "noreceive"},
    {X_NOFLOOR, 'f', "nofloor"}, {X_BY, 's', "by"}, {X_NAME, 's', "name"}, {X_INTENSITY, 'n', "intensity"}, {X_POINT, 'f', "point"},
    {X_ADD, 'f', "add"}, {X_SOFT, 'n', "soft"}, {X_RES, 'n', "res"}, {X_STRENGTH, 'n', "strength"}, {X_GHOST, 'f', "ghost"},
    {X_EDGES, 'f', "edges"}, {X_UNLIT, 'f', "unlit"}, {X_CLABEL, 's', "clabel"}, {X_OFF, 'f', "off"}, {X_ZOFF, 'n', "lift"},
    {X_NOCAST, 'f', "nocast"}, {X_TICKS3, 'n', "ticks"}, {X_ZLABEL, 's', "zlabel"},
    {X_Y2, 'f', "y2"}, {X_Y2LABEL, 's', "y2label"}, {X_Y2LIM, 'r', "y2lim"}, {X_Y2LOG, 'f', "y2log"}, {X_GAPX, 'n', "gapx"}, {X_GAPY, 'n', "gapy"}};
struct TPart {
  std::string lit;
  bool isExpr = false;
  Code code;
  std::string fmt;
  int strKind = 0;  // 0 none, 1 text variable, 2 element of a text list
  int strSlot = -1;
};
struct Template { std::vector<TPart> parts; };
struct Extra { int id = 0; char type = 'f'; Code c, c2; Template t; int list = -1; };  // 'r' ranges use c..c2; list: a text list variable
struct OptSet { std::vector<StyleOp> ops; std::vector<Extra> ex; };


enum SK : uint8_t {
  SK_NOP, SK_LINE, SK_POLY, SK_SPLINE, SK_RECT, SK_CIRCLE, SK_ELLIPSE, SK_ARC, SK_BEZIER, SK_NGON, SK_STAR,
  SK_DOT, SK_TEXT, SK_GRID, SK_AXES, SK_PLOT, SK_PARAM, SK_LET, SK_LETARR, SK_SET, SK_WITH, SK_UNIT, SK_SIZE,
  SK_VIEW, SK_MARGIN, SK_PREC, SK_REPEAT, SK_FOREACH, SK_IF, SK_MOVE, SK_TURN, SK_ZOOM, SK_CLIP,
  // language
  SK_LETSTR, SK_LETSTRARR, SK_LETPT, SK_PRINT, SK_WHILE, SK_BREAK, SK_CONTINUE, SK_BLOCK, SK_CSV, SK_SEED,
  // diagrams, charts, images, 3D
  SK_NODE, SK_CHART, SK_SERIES, SK_IMAGE, SK_CAMERA, SK_LIGHT, SK_SURFACE, SK_SOLID, SK_PARAM3, SK_AXES3,
  // procedures with a call stack, element assignment
  SK_CALL, SK_RETURN, SK_SETELEM, SK_PUSH,
  SK_PICTURE, SK_ALT, SK_MESH,
  // 0.4.1 3D
  SK_DRAPE, SK_AMBIENT, SK_FOG, SK_SHADOWS, SK_COLORBAR, SK_LAYOUT
};
struct Stmt {
  uint8_t k = SK_NOP;
  int line = 0;
  std::vector<PtItem> pts;
  std::vector<Code> num;
  OptSet opt;
  std::vector<Stmt> body, body2, sub;
  Template tmpl;
  std::vector<Template> tmpls;
  int slot = -1, arr = -1;
  std::shared_ptr<ArrSpec> spec;
  Code cond;
  PtItem pp;  // parametric point
  bool hasNodes = false;           // a point list that mentions nodes (connectors)
  std::string name;                // command variants, file names
  std::shared_ptr<void> ext;       // feature-specific data (nodes, charts, ...)
};

// ================================================================ geometry
struct Pt { double x = 0, y = 0; };
struct Mat { double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0; };
static Mat mmul(const Mat& m, const Mat& t) {  // apply t first, then m
  return Mat{m.a * t.a + m.c * t.b, m.b * t.a + m.d * t.b, m.a * t.c + m.c * t.d,
             m.b * t.c + m.d * t.d, m.a * t.e + m.c * t.f + m.e, m.b * t.e + m.d * t.f + m.f};
}
// Paths are stored as two flat arrays (op codes, coordinates): no per-segment
// allocation, 17 bytes per point.
struct Path {
  std::vector<uint8_t> t;  // 0 move, 1 line, 2 curve, 3 close
  std::vector<double> x;
  void clear() { t.clear(); x.clear(); }
  void m(double a, double b) { t.push_back(0); x.push_back(a); x.push_back(b); }
  void l(double a, double b) { t.push_back(1); x.push_back(a); x.push_back(b); }
  void c(Pt a, Pt b, Pt e) {
    t.push_back(2);
    x.push_back(a.x); x.push_back(a.y); x.push_back(b.x); x.push_back(b.y); x.push_back(e.x); x.push_back(e.y);
  }
  void z() { t.push_back(3); }
};
struct Style {
  Color stroke;
  bool strokeOn = true, colorSet = false;
  Color fill;
  bool fillOn = false;
  int grad = -1;
  double gradAngle = 0;
  bool evenodd = false;
  double lw = 0.4;  // pt
  int dashKind = 0;  // 0 solid, 1 dashed, 2 dotted, 3 dash-dot, 4 custom
  double dv[6] = {0, 0, 0, 0, 0, 0};
  int nd = 0;
  int cap = -1, join = 1;  // cap -1 = automatic (round for dotted lines)
  int arrows = 0;          // bit 0 start, bit 1 end
  int headKind = 0;        // 0 notched, 1 latex, 2 stealth, 3 open, 4 diamond, 5 dot, 6 bar
  double tip = 0;
  double fa = 1, sa = 1;   // fill / stroke opacity
  Color tcolor;            // text colour (nodes, chart labels)
  bool tcolorSet = false;
};

// ================================================================== engine
class Engine {
 public:
  explicit Engine(const Request& rq) : rq_(rq) {
    fileNames_.push_back("");
    pool_.push_back(std::make_shared<std::vector<Tok>>(lex(rq.src, 1)));
    T = pool_[0].get();
  }
  std::string fileName(int idx) const { return idx >= 0 && (size_t)idx < fileNames_.size() ? fileNames_[(size_t)idx] : std::string(); }
  Result run() {
    char stackMarker = 0;
    stackBase_ = &stackMarker;
    seedExternals();
    parseProgram();
    deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    if (wantAnalysis()) {  // pass 1: count identical shapes so repeated ones can become reusable forms
      analysis_ = true;
      anaDeadline_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(2500);
      anaShapes_ = 0;
      try {
        resetState();
        for (const Stmt& s : prog_) { exec(s); if (ctl_) ctl_ = 0; }
      } catch (const AnalysisStop&) {  // too big to be worth analysing: draw everything inline
        formCls_.clear();
        formsOn_ = false;
      }
      analysis_ = false;
    }
    resetState();
    for (const Stmt& s : prog_) { exec(s); if (ctl_) ctl_ = 0; }
    flushScene();
    return finish();
  }

 private:
  // ---------------------------------------------------------- parse state
  const Request& rq_;
  std::vector<std::shared_ptr<std::vector<Tok>>> pool_;  // token streams: the drawing and every included file
  std::vector<std::string> fileNames_;
  std::set<std::string> deps_;
  const std::vector<Tok>* T = nullptr;
  size_t p = 0;
  int depth = 0, nest_ = 0, edepth_ = 0;
  struct Sym { bool arr; int slot; int arity; int kind = 0; int dim = 1; };  // kind: 0 number/array, 2 text, 3 text list, 4 node
  std::unordered_map<std::string, Sym> syms_;
  int nvars_ = 0, narrs_ = 0;
  std::vector<int> arrArity_;
  std::unordered_map<std::string, OptSet> styleDefs_;
  std::unordered_map<std::string, int> funcIdx_;
  std::vector<UFunc> funcs_;
  std::vector<Stmt> prog_;

  struct DG {
    int& d;
    DG(int& x, int line) : d(x) {
      if (++d > 150) { d--; throw Error{"expression or block nested too deeply", line}; }
    }
    ~DG() { d--; }
  };

  const Tok& pk() const { return (*T)[p]; }
  const Tok& pk1() const { return (*T)[std::min(p + 1, T->size() - 1)]; }
  bool isP(char c) const { return pk().t == T_PUNCT && pk().c == c; }
  bool isId(const char* s) const { return pk().t == T_ID && pk().s == s; }
  bool atEnd() const { return pk().t == T_NL || pk().t == T_END || isP('}'); }
  static std::string tokText(const Tok& t) {
    switch (t.t) {
      case T_ID: case T_STR: case T_ARROW: return t.s;
      case T_NUM: { char b[32]; snprintf(b, sizeof b, "%g", t.v); return b; }
      case T_PUNCT: {
        switch (t.c) {
          case 'L': return "<="; case 'G': return ">="; case 'E': return "=="; case 'N': return "!=";
          case '&': return "&&"; case '|': return "||"; default: return std::string(1, t.c);
        }
      }
      case T_DOTS: return "..";
      case T_HEX: return "#" + t.s;
      default: return "end of line";
    }
  }
  [[noreturn]] void perr(const std::string& m) const { throw Error{m, pk().line}; }
  void need(char c) {
    if (!isP(c)) perr(std::string("expected '") + c + "' but found '" + tokText(pk()) + "'");
    p++;
  }
  void skipNL() { while (pk().t == T_NL) p++; }
  void endStmt() { if (!atEnd()) perr("unexpected '" + tokText(pk()) + "'"); }
  std::string ident() {
    if (pk().t != T_ID) perr("expected a name but found '" + tokText(pk()) + "'");
    return (*T)[p++].s;
  }

  // ------------------------------------------------------------- symbols
  int newVar() { return nvars_++; }
  int newArr(int arity) { arrArity_.push_back(arity); return narrs_++; }
  struct Scope { std::string name; bool had = false; Sym old{false, 0, 1}; };
  int pushVar(const std::string& name, Scope& sc) {
    sc.name = name;
    auto it = syms_.find(name);
    sc.had = it != syms_.end();
    if (sc.had) sc.old = it->second;
    int slot = newVar();
    syms_[name] = Sym{false, slot, 1};
    return slot;
  }
  int pushArrAlias(const std::string& name, int arity, Scope& sc) {
    sc.name = name;
    auto it = syms_.find(name);
    sc.had = it != syms_.end();
    if (sc.had) sc.old = it->second;
    int slot = newArr(arity);
    syms_[name] = Sym{true, slot, arity};
    return slot;
  }
  void popVar(Scope& sc) {
    if (sc.had) syms_[sc.name] = sc.old; else syms_.erase(sc.name);
  }
  static bool isBuiltinFn(const std::string& n) {
    for (auto& f : F1T) if (n == f.n) return true;
    for (auto& f : F2T) if (n == f.n) return true;
    for (auto& f : F3T) if (n == f.n) return true;
    for (auto& f : AGT) if (n == f.n) return true;
    return n == "rand" || n == "linspace" || n == "range";
  }
  static bool isCommand(const std::string& n) {
    static const std::set<std::string> c = {
        "line", "path", "poly", "spline", "rect", "circle", "ellipse", "arc", "bezier", "ngon", "star", "dot",
        "text", "grid", "axes", "plot", "param", "let", "def", "style", "set", "with", "unit", "size", "view",
        "margin", "precision", "repeat", "for", "if", "else", "move", "turn", "zoom", "clip", "include", "default",
        "print", "proc", "while", "break", "continue", "node", "chart", "image", "camera", "light", "surface", "mesh",
        "solid", "param3", "axes3", "seed", "tikzpp", "end", "return", "push", "picture", "alt", "step", "graph", "ambient", "fog", "shadows", "drape", "colorbar", "layout"};
    return c.count(n) > 0;
  }
  bool atExpr() const {
    const Tok& t = pk();
    if (t.t == T_NUM) return true;
    if (t.t == T_PUNCT && (t.c == '(' || t.c == '-' || t.c == '+' || t.c == '!')) return true;
    if (t.t == T_ID) {
      const Tok& n = pk1();
      if (n.t == T_PUNCT && n.c == '=') return false;
      if (n.t == T_PUNCT && n.c == '(') return isBuiltinFn(t.s) || funcIdx_.count(t.s) > 0 || procs_.count(t.s) > 0;
      auto sy = syms_.find(t.s);
      if (sy != syms_.end()) {
        if (sy->second.kind == 2 || sy->second.kind == 3) return false;
        if (sy->second.kind == 4) return n.t == T_PUNCT && (n.c == '.' || n.c == '[');
        return true;
      }
      if (t.s == "pi" || t.s == "tau" || t.s == "e") return true;
    }
    return false;
  }

  // ------------------------------------------------------- expression parse
  bool binaryOp() const {
    if (!(isP('+') || isP('-'))) return false;
    if (depth > 0) return true;
    // "grid -1 -1 5 4": a sign with a space before and none after starts a new argument
    return !(pk().sp && !pk1().sp && pk1().t != T_NL && pk1().t != T_END);
  }
  NP bin(uint8_t op, NP a, NP b) {
    std::vector<NP> k;
    k.push_back(std::move(a));
    k.push_back(std::move(b));
    return mkN(op, 0, 0, std::move(k), true);
  }
  NP un(uint8_t op, NP a) {
    std::vector<NP> k;
    k.push_back(std::move(a));
    return mkN(op, 0, 0, std::move(k), true);
  }
  NP pTern() {
    NP c = pOr();
    if (!isP('?')) return c;
    p++;
    NP a = pTern();
    need(':');
    NP b = pTern();
    std::vector<NP> k;
    k.push_back(std::move(c)); k.push_back(std::move(a)); k.push_back(std::move(b));
    return mkN(O_TERN, 0, 0, std::move(k), true);
  }
  NP pOr() {
    DG g(edepth_, pk().line);
    NP l = pAnd();
    while (isP('|')) { p++; NP r = pAnd(); l = bin(O_OR, std::move(l), std::move(r)); }
    return l;
  }
  NP pAnd() {
    NP l = pEq();
    while (isP('&')) { p++; NP r = pEq(); l = bin(O_AND, std::move(l), std::move(r)); }
    return l;
  }
  NP pEq() {
    NP l = pCmp();
    while (isP('E') || isP('N')) {
      uint8_t op = isP('E') ? O_EQ : O_NE;
      p++;
      NP r = pCmp();
      l = bin(op, std::move(l), std::move(r));
    }
    return l;
  }
  NP pCmp() {
    NP l = pAdd();
    while (isP('<') || isP('>') || isP('L') || isP('G')) {
      char c = pk().c;
      uint8_t op = c == '<' ? O_LT : c == '>' ? O_GT : c == 'L' ? O_LE : O_GE;
      p++;
      NP r = pAdd();
      l = bin(op, std::move(l), std::move(r));
    }
    return l;
  }
  NP pAdd() {
    NP l = pMul();
    while (binaryOp()) {
      uint8_t op = isP('+') ? O_ADD : O_SUB;
      p++;
      NP r = pMul();
      l = bin(op, std::move(l), std::move(r));
    }
    return l;
  }
  NP pMul() {
    NP l = pUn();
    while (isP('*') || isP('/') || isP('%')) {
      char c = pk().c;
      uint8_t op = c == '*' ? O_MUL : c == '/' ? O_DIV : O_MOD;
      p++;
      NP r = pUn();
      l = bin(op, std::move(l), std::move(r));
    }
    return l;
  }
  NP pUn() {
    DG g(edepth_, pk().line);
    if (isP('-')) { p++; return un(O_NEG, pUn()); }
    if (isP('+')) { p++; return pUn(); }
    if (isP('!')) { p++; return un(O_NOT, pUn()); }
    return pPow();
  }
  NP pPow() {
    NP b = pAtom();
    if (isP('^')) { p++; NP e = pUn(); return bin(O_POW, std::move(b), std::move(e)); }
    return b;
  }
  int fieldOf() {  // after '.'
    if (pk().t == T_ID && pk().s == "x") { p++; return 0; }
    if (pk().t == T_ID && pk().s == "y") { p++; return 1; }
    if (pk().t == T_ID && pk().s == "z") { p++; return 2; }
    perr("expected .x, .y or .z");
  }
  NP arrayRef(const Sym& s, const std::string& name, int line) {
    std::vector<NP> k;
    int field = -1;
    if (isP('[')) {
      p++; depth++;
      k.push_back(pTern());
      depth--;
      need(']');
      if (s.dim == 2 && isP('[')) {  // matrix element M[i][j]
        p++; depth++;
        k.push_back(pTern());
        depth--;
        need(']');
        return mkN(O_AT2, s.slot, 0, std::move(k), false);
      }
      if (s.dim == 2) throw Error{"'" + name + "' is a matrix: use " + name + "[i][j]", line};
      if (isP('.')) { p++; field = fieldOf(); }
      if (s.arity == 1 && field >= 0) throw Error{"'" + name + "' holds numbers, not points", line};
      if (s.arity >= 2 && field < 0) throw Error{"'" + name + "[i]' is a point: use " + name + "[i].x or .y", line};
      if (field >= s.arity) throw Error{"'" + name + "' holds 2D points: there is no .z", line};
    } else if (isP('.') && s.arity >= 2) {
      p++;
      field = fieldOf();
      if (field >= s.arity) throw Error{"'" + name + "' holds 2D points: there is no .z", line};
      k.push_back(mkConst(0));
    } else {
      throw Error{"array '" + name + "' needs an index like " + name + "[0]", line};
    }
    return mkN(O_AT, s.slot, field, std::move(k), false);
  }
  NP pAtom() {
    const Tok& t = pk();
    int line = t.line;
    if (t.t == T_NUM) { p++; return mkConst(t.v); }
    if (t.t == T_PUNCT && t.c == '(') {
      p++; depth++;
      NP e = pTern();
      depth--;
      need(')');
      return e;
    }
    if (t.t == T_ID) {
      std::string name = t.s;
      p++;
      if (isP('(')) { if (procs_.count(name)) return pProcCallExpr(name, line); return pCall(name, line); }
      auto it = syms_.find(name);
      if (it != syms_.end()) {
        if (it->second.kind >= 2) return specialAtom(it->second, name, line);
        if (!it->second.arr) return mkN(O_VAR, it->second.slot, 0, std::vector<NP>(), false);
        return arrayRef(it->second, name, line);
      }
      if (name == "pi") return mkConst(M_PI);
      if (name == "tau") return mkConst(2 * M_PI);
      if (name == "e") return mkConst(std::exp(1.0));
      throw Error{"unknown name '" + name + "'", line};
    }
    perr("expected a number but found '" + tokText(t) + "'");
  }
  NP pCall(const std::string& name, int line) {
    p++;  // '('
    depth++;
    for (auto& a : AGT) {
      if (name != a.n) continue;
      if (pk().t != T_ID) throw Error{"'" + name + "' needs an array name", line};
      auto it = syms_.find(pk().s);
      if (a.id == A_LEN && it != syms_.end() && it->second.kind == 3) {
        int slot = it->second.slot;
        p++;
        depth--;
        need(')');
        return mkN(O_LEN, slot, 1, std::vector<NP>(), false);
      }
      if (it == syms_.end() || !it->second.arr) throw Error{"'" + pk().s + "' is not an array", line};
      if (a.id != A_LEN && it->second.arity != 1) throw Error{"'" + name + "' works on number arrays", line};
      int slot = it->second.slot;
      p++;
      if (a.id == A_DOT) {
        need(',');
        auto it2 = pk().t == T_ID ? syms_.find(pk().s) : syms_.end();
        if (it2 == syms_.end() || !it2->second.arr || it2->second.arity != 1) throw Error{"dot(a, b) needs two lists of numbers", line};
        int slot2 = it2->second.slot;
        p++;
        depth--;
        need(')');
        NP nd = mkN(O_AGG2, A_DOT, slot, std::vector<NP>(), false);
        nd->v = (double)slot2;
        return nd;
      }
      if ((a.id == A_DET || a.id == A_TRACE) && it->second.dim != 2) throw Error{"'" + name + "' needs a matrix", line};
      depth--;
      need(')');
      if (a.id == A_LEN) return mkN(O_LEN, slot, 0, std::vector<NP>(), false);
      return mkN(O_AGG, a.id, slot, std::vector<NP>(), false);
    }
    std::vector<NP> a;
    if (!isP(')')) {
      a.push_back(pTern());
      while (isP(',')) { p++; a.push_back(pTern()); }
    }
    depth--;
    need(')');
    auto uf = funcIdx_.find(name);
    if (uf != funcIdx_.end()) {
      size_t n = funcs_[(size_t)uf->second].params.size();
      if (a.size() != n) throw Error{"'" + name + "' takes " + std::to_string(n) + " argument(s)", line};
      return mkN(O_USER, uf->second, (int)n, std::move(a), false);
    }
    if (name == "rand") {
      usesRand_ = true;
      if (!a.empty()) throw Error{"'rand' takes no arguments", line};
      std::vector<NP> k;
      k.push_back(mkConst(0));
      return mkN(O_F1, F_RAND0, 0, std::move(k), false);
    }
    for (auto& f : F1T) if (name == f.n) {
      if (a.size() != 1) throw Error{"'" + name + "' takes 1 argument", line};
      return mkN(O_F1, f.id, 0, std::move(a), f.id != F_SEED);
    }
    for (auto& f : F2T) if (name == f.n) {
      if (a.size() != 2) throw Error{"'" + name + "' takes 2 arguments", line};
      return mkN(O_F2, f.id, 0, std::move(a), true);
    }
    for (auto& f : F3T) if (name == f.n) {
      if (a.size() != 3) throw Error{"'" + name + "' takes 3 arguments", line};
      return mkN(O_F3, f.id, 0, std::move(a), true);
    }
    throw Error{"unknown function '" + name + "'", line};
  }
  void emit(const ENode* n, Code& c, int& cur, int& mx) {
    if (n->cst) {
      c.ins.push_back(Instr{O_CONST, 0, 0, constEval(n)});
      cur++;
      mx = std::max(mx, cur);
      return;
    }
    if (n->op == O_TERN) {
      emit(n->k[0].get(), c, cur, mx);
      size_t jz = c.ins.size();
      c.ins.push_back(Instr{O_JZ, 0, 0, 0});
      cur--;
      emit(n->k[1].get(), c, cur, mx);
      size_t jm = c.ins.size();
      c.ins.push_back(Instr{O_JMP, 0, 0, 0});
      cur--;
      c.ins[jz].a = (int)c.ins.size();
      emit(n->k[2].get(), c, cur, mx);
      c.ins[jm].a = (int)c.ins.size();
      c.hasJump = true;
      return;
    }
    for (auto& ch : n->k) emit(ch.get(), c, cur, mx);
    c.ins.push_back(Instr{n->op, n->a, n->b, n->op == O_AGG2 ? n->v : 0});
    cur = cur - (int)n->k.size() + 1;
    mx = std::max(mx, cur);
  }
  Code compile(const NP& n, int line) {
    Code c;
    int cur = 0, mx = 0;
    emit(n.get(), c, cur, mx);
    if (mx > 60) throw Error{"expression too complex", line};
    if (c.ins.size() == 1 && c.ins[0].op == O_CONST) { c.isConst = true; c.cval = c.ins[0].v; }
    return c;
  }
  Code expr() {
    int ln = pk().line;
    NP n = pTern();
    return compile(n, ln);
  }
  Code exprWhole() {
    depth++;
    Code c = expr();
    depth--;
    return c;
  }
  Code compileSub(const std::string& s, int line) {
    std::vector<Tok> sub;
    try { sub = lex(s, line); } catch (const Error& e) { throw Error{e.msg, line}; }
    const std::vector<Tok>* sv = T;
    size_t sp = p;
    int sd = depth;
    T = &sub;
    p = 0;
    depth = 1;
    Code c = expr();
    if (pk().t != T_NL && pk().t != T_END) perr("unexpected '" + tokText(pk()) + "' in #{...}");
    T = sv;
    p = sp;
    depth = sd;
    return c;
  }

  // ---------------------------------------------------------------- arrays
  size_t matchParen(size_t q) const {  // q at '(' -> index after the matching ')'
    int d = 0;
    do {
      const Tok& t = (*T)[q];
      if (t.t == T_END || t.t == T_NL) throw Error{"missing ')'", t.line};
      if (t.t == T_PUNCT && t.c == '(') d++;
      else if (t.t == T_PUNCT && t.c == ')') d--;
      q++;
    } while (d > 0);
    return q;
  }
  bool parenHasComma() const {  // at '(': is it a point (x,y)?
    int d = 0;
    for (size_t q = p; q < T->size(); q++) {
      const Tok& t = (*T)[q];
      if (t.t == T_END || t.t == T_NL) return false;
      if (t.t == T_PUNCT) {
        if (t.c == '(' || t.c == '[') d++;
        else if (t.c == ')' || t.c == ']') { d--; if (d == 0) return false; }
        else if ((t.c == ',' || t.c == ':') && d == 1) return true;
      }
    }
    return false;
  }
  size_t findFor() const {
    int d = 0;
    for (size_t q = p; q < T->size(); q++) {
      const Tok& t = (*T)[q];
      if (t.t == T_END) throw Error{"missing ']'", t.line};
      if (t.t == T_PUNCT) {
        if (t.c == '(' || t.c == '[' || t.c == '{') d++;
        else if (t.c == ')' || t.c == '}') d--;
        else if (t.c == ']') { if (d == 0) return (size_t)-1; d--; }
      } else if (t.t == T_ID && t.s == "for" && d == 0) return q;
    }
    return (size_t)-1;
  }
  void parseElem(ArrSpec& sp, bool first) {
    int ar;
    if (isP('(') && parenHasComma()) {
      p++; depth++;
      sp.e.push_back(expr());
      need(',');
      sp.e.push_back(expr());
      ar = 2;
      if (isP(',')) { p++; sp.e.push_back(expr()); ar = 3; }
      depth--;
      need(')');
    } else {
      sp.e.push_back(expr());
      ar = 1;
    }
    if (first) sp.arity = ar;
    else if (ar != sp.arity) perr("an array cannot mix numbers and points");
  }
  std::shared_ptr<ArrSpec> parseArrayLit() {
    int line = pk().line;
    p++;  // '['
    depth++;
    auto sp = std::make_shared<ArrSpec>();
    if (isP(']')) { p++; depth--; return sp; }
    size_t f = findFor();
    if (f != (size_t)-1) {
      size_t p0 = p;
      p = f;
      sp->kind = 1;
      std::vector<Scope> scs;
      scs.reserve(8);
      while (isId("for")) {
        p++;
        if (scs.size() >= 8) perr("at most 8 'for' clauses in one comprehension");
        std::string v = ident();
        if (!isId("in")) perr("expected 'in' in the comprehension");
        p++;
        Loop L;
        bool srcIsArr = false;
        if (pk().t == T_ID) {
          auto it = syms_.find(pk().s);
          if (it != syms_.end() && it->second.arr && !(pk1().t == T_PUNCT && (pk1().c == '[' || pk1().c == '.'))) {
            if (it->second.dim == 2) perr("a matrix is walked with two ranges: [M[i][j] for i in 0..rows(M)-1 for j in 0..cols(M)-1]");
            srcIsArr = true;
            L.srcArr = it->second.slot;
            L.srcArity = it->second.arity;
            p++;
          }
        }
        if (!srcIsArr) {
          L.from = expr();
          if (pk().t != T_DOTS) perr("expected '..' like [f(i) for i in 0..9]");
          p++;
          L.to = expr();
          if (isId("step")) { p++; L.step = expr(); L.hasStep = true; }
        }
        scs.emplace_back();
        L.var = (srcIsArr && L.srcArity >= 2) ? pushArrAlias(v, L.srcArity, scs.back()) : pushVar(v, scs.back());
        sp->loops.push_back(L);
      }
      if (isId("if")) { p++; sp->filter = expr(); sp->hasFilter = true; }
      size_t endp = p;
      p = p0;
      if (isP('[')) {  // [[g(i,j) for j in ...] for i in ...]: a matrix, one row per outer step
        sp->kind = 6;
        sp->dim = 2;
        sp->rows.push_back(parseArrayLit());
      } else parseElem(*sp, true);
      if (p != f) perr("unexpected '" + tokText(pk()) + "' before 'for'");
      p = endp;
      for (size_t i = scs.size(); i-- > 0;) popVar(scs[i]);
      need(']');
      depth--;
      return sp;
    }
    if (isP('[')) {  // matrix literal: [[1,2],[3,4]]
      sp->kind = 6;
      sp->dim = 2;
      for (;;) {
        if (!isP('[')) perr("a matrix is a list of rows like [[1,2],[3,4]]");
        sp->rows.push_back(parseArrayLit());
        if (isP(',')) { p++; if (isP(']')) break; continue; }
        break;
      }
      need(']');
      depth--;
      return sp;
    }
    if (!(isP('(') && parenHasComma())) {
      // numbers: maybe a range [a..b]
      size_t save = p;
      Code a = expr();
      if (pk().t == T_DOTS) {
        p++;
        sp->kind = 2;
        sp->from = a;
        sp->to = expr();
        if (isId("step")) { p++; sp->step = expr(); sp->hasStep = true; }
        need(']');
        depth--;
        return sp;
      }
      p = save;
    }
    parseElem(*sp, true);
    while (isP(',')) {
      p++;
      if (isP(']')) break;
      parseElem(*sp, false);
    }
    need(']');
    depth--;
    (void)line;
    return sp;
  }
  std::shared_ptr<ArrSpec> tryParseArray() {
    if (isP('[')) return parseArrayLit();
    if (isP('(') && parenHasComma()) {
      auto sp = std::make_shared<ArrSpec>();
      parseElem(*sp, true);
      return sp;
    }
    if (isId("csv") && pk1().t == T_PUNCT && pk1().c == '(') return parseCsvCall(false);
    if (pk().t == T_ID && pk1().t == T_PUNCT && pk1().c == '(') { if (auto af = tryParseArrayFn()) return af; }
    if (pk().t == T_ID && pk1().t == T_PUNCT && pk1().c == '(' && (pk().s == "linspace" || pk().s == "range")) {
      std::string nm = pk().s;
      p += 2;
      depth++;
      auto sp = std::make_shared<ArrSpec>();
      sp->from = expr();
      need(',');
      sp->to = expr();
      if (nm == "linspace") { sp->kind = 3; need(','); sp->n = expr(); }
      else { sp->kind = 2; if (isP(',')) { p++; sp->step = expr(); sp->hasStep = true; } }
      depth--;
      need(')');
      return sp;
    }
    if (pk().t == T_ID) {
      auto it = syms_.find(pk().s);
      const Tok& n = pk1();
      if (it != syms_.end() && it->second.arr && (n.t == T_NL || n.t == T_END)) {
        auto sp = std::make_shared<ArrSpec>();
        sp->kind = 4;
        sp->srcArr = it->second.slot;
        sp->arity = it->second.arity;
        p++;
        return sp;
      }
    }
    return nullptr;
  }

  // ------------------------------------------------------ points / colours
  bool atPt() const {
    if (isP('(')) return true;
    if (isP('+') && pk1().t == T_PUNCT && pk1().c == '(') return true;
    if (pk().t == T_ID) {
      auto it = syms_.find(pk().s);
      if (it != syms_.end() && it->second.arr && it->second.arity >= 2) {
        const Tok& n = pk1();
        if (n.t == T_PUNCT && (n.c == '=' || n.c == '.')) return false;
        return true;
      }
      if (it != syms_.end() && it->second.kind == 4) {  // a node, or one of its anchors; A.x / A.y / A.w / A.h are numbers
        const Tok& n = pk1();
        if (n.t == T_PUNCT && n.c == '=') return false;
        if (n.t == T_PUNCT && n.c == '.') {
          const Tok& f = (*T)[std::min(p + 2, T->size() - 1)];
          if (f.t == T_ID && (f.s == "x" || f.s == "y" || f.s == "w" || f.s == "h")) return false;
        }
        return true;
      }
    }
    return false;
  }
  PtItem parsePt() {
    PtItem it;
    if (isP('+')) { p++; it.rel = true; }
    if (isP('(')) {
      p++; depth++;
      it.a = expr();
      if (isP(',')) {
        p++; it.b = expr(); it.kind = 0;
        if (isP(',')) { p++; it.c = expr(); it.kind = 4; }
      }
      else if (isP(':')) { p++; it.b = expr(); it.kind = 1; }
      else perr("expected ',' in a point like (x,y)");
      depth--;
      need(')');
      return it;
    }
    int line = pk().line;
    std::string name = ident();
    auto sit = syms_.find(name);
    if (sit != syms_.end() && sit->second.kind == 4) return parseNodeRef(name, sit->second, line);
    if (sit == syms_.end() || !sit->second.arr || sit->second.arity < 2) throw Error{"'" + name + "' is not a point list", line};
    it.kind = 2;
    it.arr = sit->second.slot;
    it.arity = sit->second.arity;
    if (isP('[')) { p++; depth++; it.idx = expr(); depth--; need(']'); it.hasIdx = true; }
    return it;
  }
  // points, optionally joined by arrows:  line A -> B -> C
  void parsePts(std::vector<PtItem>& v) {
    while (atPt()) {
      v.push_back(parsePt());
      while (pk().t == T_ARROW) {
        size_t save = p;
        int code = pk().s == "->" ? 2 : pk().s == "<-" ? 1 : 3;
        p++;
        if (atPt()) connArrow_ |= code;
        else { p = save; break; }
        v.push_back(parsePt());
      }
    }
  }

  ColorAtom parseColorAtom(bool allowWholeCmap) {
    ColorAtom a;
    const Tok& t = pk();
    int line = t.line;
    if (t.t == T_HEX) {
      std::string h = t.s;
      if (h.size() == 3) h = std::string() + h[0] + h[0] + h[1] + h[1] + h[2] + h[2];
      auto hx = [&](size_t i) { return strtol(h.substr(i, 2).c_str(), nullptr, 16) / 255.0; };
      a.c = Color{hx(0), hx(2), hx(4)};
      p++;
      return a;
    }
    if (t.t == T_ID) {
      std::string n = t.s;
      bool callish = pk1().t == T_PUNCT && pk1().c == '(';
      if ((n == "rgb" || n == "hsv") && callish) {
        p += 2; depth++;
        a.kind = n == "rgb" ? 1 : 3;
        a.a = expr(); need(','); a.b = expr(); need(','); a.d = expr();
        depth--;
        need(')');
        return a;
      }
      bool rev = false;
      int cm = cmapFind(n, rev);
      if (cm >= 0 && callish) {
        a.cmap = cm; a.rev = rev;
        p += 2; depth++;
        a.kind = 2;
        a.a = expr();
        depth--;
        need(')');
        return a;
      }
      if (namedColor(n, a.c)) { p++; return a; }
      if (cm >= 0) {
        a.cmap = cm; a.rev = rev;
        if (allowWholeCmap) { p++; a.kind = 4; return a; }
        throw Error{"colour map '" + n + "' needs a value, like " + n + "(0.5)", line};
      }
      throw Error{"unknown colour '" + n + "'", line};
    }
    perr("expected a colour (name, #hex, rgb(r,g,b) or a colour map like viridis(0.5))");
  }
  ColorSpec parseColorSpec(bool allowGrad) {
    ColorSpec cs;
    if (isId("none")) { p++; cs.none = true; return cs; }
    if ((isId("grad") || isId("gradient")) && pk1().t == T_PUNCT && pk1().c == '(') {
      if (!allowGrad) perr("gradients work for fill only");
      p += 2; depth++;
      cs.isGrad = true;
      cs.stops.push_back(parseColorAtom(true));
      while (isP(',')) { p++; cs.stops.push_back(parseColorAtom(false)); }
      depth--;
      need(')');
      if (cs.stops.size() == 1 && cs.stops[0].kind != 4) perr("a gradient needs two or more colours, or one colour map");
      return cs;
    }
    cs.base = parseColorAtom(false);
    while (isP('!')) {
      p++;
      ColorMix m;
      if (pk().t == T_NUM) { Code c; c.isConst = true; c.cval = pk().v; c.ins.push_back(Instr{O_CONST, 0, 0, pk().v}); m.pct = c; p++; }
      else if (isP('(')) { p++; depth++; m.pct = expr(); depth--; need(')'); }
      else perr("expected a percentage after '!'");
      if (isP('!')) { p++; m.hasOther = true; m.other = parseColorAtom(false); }
      cs.mixes.push_back(m);
    }
    return cs;
  }

  // ------------------------------------------------------------- options
  typedef std::bitset<192> Mask;
  static_assert(X_COUNT <= 128, "too many options for the option mask");
  static Mask bit(int id) { Mask m; m.set((size_t)id); return m; }
  Template strTemplate(int line) {  // a "string" or the name of a text variable
    if (pk().t == T_STR) { Template t = parseTemplate(pk().s, line); p++; return t; }
    if (pk().t == T_ID) {
      auto it = syms_.find(pk().s);
      if (it != syms_.end() && it->second.kind == 2) {
        Template t;
        TPart pt;
        pt.strKind = 1; pt.strSlot = it->second.slot;
        t.parts.push_back(pt);
        p++;
        return t;
      }
    }
    perr("expected a \"string\" or the name of a text variable");
  }
  static Code constCode(double v) {
    Code c;
    c.isConst = true; c.cval = v; c.ins.push_back(Instr{O_CONST, 0, 0, v});
    return c;
  }
  void parseOpts(OptSet& o, const Mask& allow) {
    for (;;) {
      const Tok& t = pk();
      if (t.t == T_ARROW) {
        StyleOp op;
        op.key = K_ARROWS;
        op.iv = (t.s == "->") ? 2 : (t.s == "<-") ? 1 : 3;
        o.ops.push_back(std::move(op));
        p++;
        continue;
      }
      if (t.t != T_ID) break;
      std::string k = t.s;
      int kl = t.line;
      p++;
      if (isP('=')) {
        p++;
        StyleOp op;
        if (k == "color" || k == "stroke" || k == "draw") { op.key = K_COLOR; op.col = parseColorSpec(false); }
        else if (k == "fill") { op.key = K_FILL; op.col = parseColorSpec(true); }
        else if (k == "textcolor") { op.key = K_TCOLOR; op.col = parseColorSpec(false); }
        else if (k == "lw") { op.key = K_LW; op.c = exprWhole(); }
        else if (k == "tip") { op.key = K_TIP; op.c = exprWhole(); }
        else if (k == "opacity") { op.key = K_OPACITY; op.c = exprWhole(); }
        else if (k == "fillopacity") { op.key = K_FILLOP; op.c = exprWhole(); }
        else if (k == "strokeopacity") { op.key = K_STROKEOP; op.c = exprWhole(); }
        else if (k == "angle") { op.key = K_ANGLE; op.c = exprWhole(); }
        else if (shapeWords_ && k == "shape") { std::string v = ident(); int sw = shapeWord(v); if (sw < 0) throw Error{"unknown node shape '" + v + "'", kl}; shapeOut_ = sw; continue; }
        else if (k == "cap" || k == "join") {
          std::string v = ident();
          op.key = k == "cap" ? K_CAP : K_JOIN;
          if (k == "cap") op.iv = v == "butt" ? 0 : v == "round" ? 1 : v == "square" ? 2 : -9;
          else op.iv = v == "miter" ? 0 : v == "round" ? 1 : v == "bevel" ? 2 : -9;
          if (op.iv == -9) throw Error{"bad value '" + v + "' for " + k, kl};
        } else if (k == "dash") {
          op.key = K_DASH;
          need('[');
          depth++;
          while (!isP(']')) {
            op.list.push_back(expr());
            if (isP(',')) p++;
            else if (!isP(']') && !atExpr()) perr("expected ',' or ']' in dash=[...]");
            if (op.list.size() > 6) perr("dash=[...] takes at most 6 numbers");
          }
          depth--;
          need(']');
          if (op.list.empty()) perr("dash=[...] needs numbers");
        } else {
          Extra ex;
          bool found = false;
          for (const ExDef& d : EXD) if (k == d.name) {
            if ((allow & bit(d.id)).none() || d.type == 'f') break;
            ex.id = d.id; ex.type = d.type; found = true;
            break;
          }
          if (!found) throw Error{"unknown option '" + k + "'", kl};
          if (ex.type == 's' && pk().t == T_ID && syms_.count(pk().s) && syms_[pk().s].kind == 3) { ex.list = syms_[pk().s].slot; p++; }
          else if (ex.type == 's' && pk().t == T_ID && !syms_.count(pk().s)) {  // a bare word is a literal: cmap=viridis, legendpos=topleft
            TPart lp;
            lp.lit = pk().s;
            ex.t.parts.push_back(lp);
            p++;
          }
          else if (ex.type == 's') ex.t = strTemplate(kl);
          else if (ex.type == 'r') {
            ex.c = exprWhole();
            if (pk().t != T_DOTS) perr("'" + k + "' needs a range like " + k + "=0..10");
            p++;
            ex.c2 = exprWhole();
          } else ex.c = exprWhole();
          o.ex.push_back(std::move(ex));
          continue;
        }
        o.ops.push_back(std::move(op));
        continue;
      }
      // flags
      if (shapeWords_) {
        int sw = shapeWord(k);
        if (sw >= 0) { shapeOut_ = sw; continue; }
      }
      StyleOp op;
      bool isStyleFlag = true;
      if (k == "fill") op.key = K_FILLFLAG;
      else if (k == "evenodd") op.key = K_EVENODD;
      else if (k == "thin") { op.key = K_LW; op.c = constCode(0.2); }
      else if (k == "thick") { op.key = K_LW; op.c = constCode(0.8); }
      else if (k == "heavy") { op.key = K_LW; op.c = constCode(1.6); }
      else if (k == "solid") { op.key = K_DASHKIND; op.iv = 0; }
      else if (k == "dashed") { op.key = K_DASHKIND; op.iv = 1; }
      else if (k == "dotted") { op.key = K_DASHKIND; op.iv = 2; }
      else if (k == "dashdot") { op.key = K_DASHKIND; op.iv = 3; }
      else if (k == "arrow") { op.key = K_ARROWS; op.iv = 2; }
      else if (k == "latex") { op.key = K_HEAD; op.iv = 1; }
      else if (k == "stealth") { op.key = K_HEAD; op.iv = 2; }
      else if (k == "openhead") { op.key = K_HEAD; op.iv = 3; }
      else if (k == "diamondhead") { op.key = K_HEAD; op.iv = 4; }
      else if (k == "dothead") { op.key = K_HEAD; op.iv = 5; }
      else if (k == "barhead") { op.key = K_HEAD; op.iv = 6; }
      else isStyleFlag = false;
      if (isStyleFlag) { o.ops.push_back(std::move(op)); continue; }
      auto sd = styleDefs_.find(k);
      if (sd != styleDefs_.end()) {
        for (const StyleOp& so : sd->second.ops) o.ops.push_back(so);
        for (const Extra& e : sd->second.ex) {
          if ((allow & bit(e.id)).none()) throw Error{"option from style '" + k + "' is not valid here", kl};
          o.ex.push_back(e);
        }
        continue;
      }
      bool found = false;
      for (const ExDef& d : EXD) if (k == d.name && d.type == 'f' && (allow & bit(d.id)).any()) {
        Extra ex;
        ex.id = d.id; ex.type = 'f';
        o.ex.push_back(std::move(ex));
        found = true;
        break;
      }
      if (!found) throw Error{"unknown option or name '" + k + "'", kl};
    }
  }
  static bool hasEx(const OptSet& o, int id) {
    for (const Extra& e : o.ex) if (e.id == id) return true;
    return false;
  }

  Template parseTemplate(const std::string& s, int line) {
    Template tp;
    std::string lit;
    size_t i = 0;
    auto flushLit = [&]() {
      if (lit.empty()) return;
      TPart pt;
      pt.lit = lit;
      tp.parts.push_back(std::move(pt));
      lit.clear();
    };
    while (i < s.size()) {
      if (s[i] == '#' && i + 1 < s.size() && s[i + 1] == '{') {
        size_t j = i + 2;
        int d = 1;
        while (j < s.size()) {
          if (s[j] == '{') d++;
          else if (s[j] == '}') { d--; if (d == 0) break; }
          j++;
        }
        if (d != 0) throw Error{"missing '}' after #{", line};
        std::string inner = s.substr(i + 2, j - i - 2), fmt;
        size_t cp = inner.rfind(':');
        if (cp != std::string::npos) {
          std::string f = inner.substr(cp + 1);
          size_t q = 0;
          while (q < f.size() && (f[q] == '0' || f[q] == '+' || f[q] == '-' || f[q] == ' ') && q + 1 < f.size()) q++;
          while (q < f.size() && isdigit((unsigned char)f[q])) q++;
          if (q < f.size() && f[q] == '.') { q++; while (q < f.size() && isdigit((unsigned char)f[q])) q++; }
          if (q + 1 == f.size() && strchr("fgdeE", f[q])) { fmt = f; inner = inner.substr(0, cp); }
        }
        flushLit();
        TPart pt;
        if (!fmt.empty() || !tryStrPart(inner, pt, line)) {
          pt.isExpr = true;
          pt.code = compileSub(inner, line);
          pt.fmt = fmt;
        }
        tp.parts.push_back(std::move(pt));
        i = j + 1;
      } else lit += s[i++];
    }
    flushLit();
    return tp;
  }

  // ------------------------------------------------------------ statements
  bool parseShape(const std::string& cmd, Stmt& s) {
    if (cmd == "line" || cmd == "path" || cmd == "poly" || cmd == "spline") {
      s.k = cmd == "poly" ? SK_POLY : cmd == "spline" ? SK_SPLINE : SK_LINE;
      connArrow_ = 0;
      parsePts(s.pts);
      if (s.pts.empty()) perr("'" + cmd + "' needs points like (0,0) (1,1)");
      if (connArrow_) { StyleOp op; op.key = K_ARROWS; op.iv = connArrow_; s.opt.ops.push_back(std::move(op)); connArrow_ = 0; }
      for (const PtItem& pi : s.pts) if (pi.kind == 3) s.hasNodes = true;
      Mask al = cmd == "line" || cmd == "path" ? (bit(X_CLOSE) | bit(X_GHOST) | lineExtraMask()) : cmd == "spline" ? (bit(X_CLOSED) | bit(X_TENSION)) : Mask();
      parseOpts(s.opt, al);
    } else if (cmd == "rect") {
      markEligible();
      s.k = SK_RECT;
      parsePts(s.pts);
      if (s.pts.empty()) perr("'rect' needs 2 corner points");
      parseOpts(s.opt, bit(X_R));
    } else if (cmd == "circle") {
      markEligible();
      s.k = SK_CIRCLE;
      parsePts(s.pts);
      if (s.pts.empty()) perr("'circle' needs a centre point");
      if (atExpr()) s.num.push_back(expr());
      parseOpts(s.opt, bit(X_R));
      if (s.num.empty() && !hasEx(s.opt, X_R)) perr("'circle' needs a radius: circle (0,0) 1");
    } else if (cmd == "ellipse") {
      markEligible();
      s.k = SK_ELLIPSE;
      parsePts(s.pts);
      if (s.pts.empty()) perr("'ellipse' needs a centre point");
      while (s.num.size() < 2 && atExpr()) s.num.push_back(expr());
      parseOpts(s.opt, bit(X_RX) | bit(X_RY));
      if (s.num.size() < 2 && !(hasEx(s.opt, X_RX) && hasEx(s.opt, X_RY))) perr("'ellipse' needs two radii: ellipse (0,0) 2 1");
    } else if (cmd == "arc") {
      s.k = SK_ARC;
      parsePts(s.pts);
      if (s.pts.empty()) perr("'arc' needs a centre point");
      for (int i = 0; i < 3; i++) {
        if (!atExpr()) perr("'arc' needs: (centre) radius start-angle end-angle");
        s.num.push_back(expr());
      }
      parseOpts(s.opt, bit(X_PIE));
    } else if (cmd == "bezier") {
      s.k = SK_BEZIER;
      parsePts(s.pts);
      parseOpts(s.opt, Mask());
    } else if (cmd == "ngon" || cmd == "star") {
      markEligible();
      s.k = cmd == "ngon" ? SK_NGON : SK_STAR;
      parsePts(s.pts);
      if (s.pts.empty()) perr("'" + cmd + "' needs a centre point");
      int need_ = cmd == "ngon" ? 2 : 3;
      for (int i = 0; i < need_; i++) {
        if (!atExpr()) perr(cmd == "ngon" ? "'ngon' needs: (centre) radius sides" : "'star' needs: (centre) outer inner points");
        s.num.push_back(expr());
      }
      parseOpts(s.opt, bit(X_ROT));
    } else return false;
    return true;
  }

  void parseBody(std::vector<Stmt>& out) {
    skipNL();
    if (!isP('{')) perr("expected '{'");
    p++;
    DG g(nest_, pk().line);
    for (;;) {
      skipNL();
      if (isP('}')) { p++; break; }
      if (pk().t == T_END) perr("missing '}'");
      parseStmt(out);
    }
  }
  // parseLet lives in lang.inc
  void parseIf(Stmt& s) {
    s.k = SK_IF;
    s.cond = exprWhole();
    parseBody(s.body);
    size_t save = p;
    skipNL();
    if (isId("else")) {
      p++;
      if (isId("if")) {
        Stmt e;
        e.line = pk().line;
        p++;
        parseIf(e);
        s.body2.push_back(std::move(e));
      } else parseBody(s.body2);
    } else p = save;
  }
  void parseStmt(std::vector<Stmt>& out) {
    if (pk().t != T_ID) perr("expected a command but found '" + tokText(pk()) + "'");
    std::string cmd = pk().s;
    Stmt s;
    s.line = pk().line;
    if (pk1().t == T_PUNCT && pk1().c == '=' && !isCommand(cmd)) {
      parseLet(s);
      endStmt();
      out.push_back(std::move(s));
      return;
    }
    if (pk1().t == T_PUNCT && pk1().c == '[' && !isCommand(cmd)) {
      auto sit = syms_.find(cmd);
      if (sit != syms_.end() && sit->second.arr) {
        p++;
        parseElemAssign(s, sit->second, cmd);
        endStmt();
        out.push_back(std::move(s));
        return;
      }
    }
    if (!procs_.count(cmd) && !syms_.count(cmd)) loadStdlib(cmd, s.line);
    auto pcall = procs_.find(cmd);
    if (pcall != procs_.end()) {
      p++;
      parseProcCall(cmd, out, s.line);
      endStmt();
      return;
    }
    if (chartDepth_ > 0 && isSeriesCmd(cmd)) {
      p++;
      parseSeries(cmd, s);
      endStmt();
      out.push_back(std::move(s));
      return;
    }
    p++;
    if (parseLangStmt(cmd, s, out)) {
      return;  // handled (include, proc, print, while, ...)
    } else if (parseShape(cmd, s)) {
      // done
    } else if (cmd == "dot") {
      markEligible();
      s.k = SK_DOT;
      parsePts(s.pts);
      if (s.pts.empty()) perr("'dot' needs a point");
      parseOpts(s.opt, bit(X_R) | bit(X_GHOST));
    } else if (cmd == "text") {
      s.k = SK_TEXT;
      parsePts(s.pts);
      if (s.pts.size() != 1) perr("'text' needs one point");
      s.tmpl = strTemplate(pk().line);
      parseOpts(s.opt, bit(X_ABOVE) | bit(X_BELOW) | bit(X_LEFT) | bit(X_RIGHT) | bit(X_DIST) | bit(X_FONT) | bit(X_ROT) | bit(X_WIDTH));
    } else if (cmd == "picture") {
      // picture "photo.png" (x, y) width [height]: a PNG/JPG/PDF placed by LuaTeX (colour, transparency kept)
      s.k = SK_PICTURE;
      s.tmpl = strTemplate(pk().line);
      parsePts(s.pts);
      if (s.pts.size() != 1) perr("'picture' needs one point: picture \"file.png\" (x, y) width");
      if (!atExpr()) perr("'picture' needs a width after the point, e.g. picture \"file.png\" (3, 2) 4");
      s.num.push_back(expr());
      if (atExpr() && !isP('(')) s.num.push_back(expr());
      parseOpts(s.opt, bit(X_ABOVE) | bit(X_BELOW) | bit(X_LEFT) | bit(X_RIGHT) | bit(X_DIST) | bit(X_ROT) | bit(X_ALT));
    } else if (cmd == "alt") {
      // alt "description": alternative text for the whole drawing (PDF accessibility)
      s.k = SK_ALT;
      s.tmpl = strTemplate(pk().line);
    } else if (cmd == "grid" || cmd == "axes") {
      s.k = cmd == "grid" ? SK_GRID : SK_AXES;
      for (int i = 0; i < 4; i++) {
        if (!atExpr()) perr("'" + cmd + "' needs: x0 y0 x1 y1");
        s.num.push_back(expr());
      }
      parseOpts(s.opt, cmd == "grid" ? (bit(X_STEP) | bit(X_STEPX) | bit(X_STEPY)) : (bit(X_STEP) | bit(X_NOLABELS)));
    } else if (cmd == "plot") {
      s.k = SK_PLOT;
      Scope sc;
      s.slot = pushVar("x", sc);
      Code f = exprWhole();
      popVar(sc);
      if (!isId("from")) perr("expected 'from' after the formula, e.g. plot sin(x) from 0 to 6");
      p++;
      Code a = exprWhole();
      if (!isId("to")) perr("expected 'to'");
      p++;
      Code b = exprWhole();
      s.num.push_back(a); s.num.push_back(b); s.num.push_back(f);
      parseOpts(s.opt, bit(X_SAMPLES) | bit(X_AREA) | bit(X_YMIN) | bit(X_YMAX));
    } else if (cmd == "param") {
      s.k = SK_PARAM;
      if (!isP('(')) perr("'param' needs (x(t), y(t)) first");
      size_t ps = p, after = matchParen(p);
      p = after;
      std::string v = ident();
      need('=');
      Code a = exprWhole();
      if (pk().t != T_DOTS) perr("expected '..' like t = 0..6.28");
      p++;
      Code b = exprWhole();
      size_t endp = p;
      p = ps;
      Scope sc;
      s.slot = pushVar(v, sc);
      s.pp = parsePt();
      popVar(sc);
      p = endp;
      s.num.push_back(a); s.num.push_back(b);
      parseOpts(s.opt, bit(X_SAMPLES) | bit(X_YMIN) | bit(X_YMAX));
    } else if (cmd == "push") {
      parsePush(s);
    } else if (cmd == "let") {
      parseLet(s);
    } else if (cmd == "def") {
      std::string name = ident();
      if (isBuiltinFn(name) || isCommand(name) || funcIdx_.count(name)) perr("cannot define function '" + name + "'");
      need('(');
      std::vector<Scope> scs;
      UFunc f;
      scs.reserve(8);
      while (!isP(')')) {
        if (scs.size() >= 8) perr("a function takes at most 8 parameters");
        std::string pn = ident();
        scs.emplace_back();
        f.params.push_back(pushVar(pn, scs.back()));
        if (isP(',')) p++;
        else if (!isP(')')) perr("expected ',' or ')'");
      }
      need(')');
      need('=');
      f.body = exprWhole();
      for (size_t i = scs.size(); i-- > 0;) popVar(scs[i]);
      funcs_.push_back(std::move(f));
      funcIdx_[name] = (int)funcs_.size() - 1;
      endStmt();
      return;
    } else if (cmd == "node") {
      parseNodeStmt(s);
    } else if (cmd == "chart") {
      parseChart(s);
    } else if (cmd == "layout") {  // layout rows cols (x,y) W H [gapx= gapy=]: a grid of cells for "chart cell r c"
      s.k = SK_LAYOUT;
      s.num.push_back(expr()); s.num.push_back(expr());
      s.pts.push_back(parsePt());
      s.num.push_back(expr()); s.num.push_back(expr());
      parseOpts(s.opt, bit(X_GAPX) | bit(X_GAPY));
    } else if (cmd == "image") {
      parseImage(s);
    } else if (cmd == "camera" || cmd == "light" || cmd == "surface" || cmd == "mesh" || cmd == "solid" || cmd == "param3" || cmd == "axes3" || cmd == "ambient" || cmd == "fog" || cmd == "shadows" || cmd == "drape" || cmd == "colorbar") {
      parse3d(cmd, s);
    } else if (cmd == "style") {
      std::string name = ident();
      need('=');
      OptSet os;
      parseOpts(os, ~Mask());
      styleDefs_[name] = std::move(os);
      endStmt();
      return;
    } else if (cmd == "set") {
      s.k = SK_SET;
      parseOpts(s.opt, Mask());
    } else if (cmd == "with") {
      s.k = SK_WITH;
      parseOpts(s.opt, Mask());
      parseBody(s.body);
    } else if (cmd == "unit") {
      s.k = SK_UNIT;
      s.num.push_back(exprWhole());
      std::string u = pk().t == T_ID ? pk().s : "";
      if (u.empty()) perr("unit needs a unit, e.g. unit 1cm");
      double f = u == "cm" ? 28.3465 : u == "mm" ? 2.83465 : u == "pt" ? 0.99626 : u == "in" ? 72.0 : u == "bp" ? 1.0 : 0;
      if (f == 0) perr("unknown unit '" + u + "' (use cm, mm, pt, in or bp)");
      p++;
      Code c;
      c.isConst = true; c.cval = f; c.ins.push_back(Instr{O_CONST, 0, 0, f});
      s.num.push_back(c);
    } else if (cmd == "size" || cmd == "view") {
      s.k = cmd == "size" ? SK_SIZE : SK_VIEW;
      int n = cmd == "size" ? 2 : 4;
      for (int i = 0; i < n; i++) {
        if (!atExpr()) perr("'" + cmd + "' needs " + std::to_string(n) + " numbers");
        s.num.push_back(expr());
      }
    } else if (cmd == "margin") {
      s.k = SK_MARGIN;
      s.num.push_back(exprWhole());
    } else if (cmd == "precision") {
      s.k = SK_PREC;
      s.num.push_back(exprWhole());
    } else if (cmd == "repeat" || cmd == "for") {
      std::string v = ident();
      if (isId("in")) {
        p++;
        int line = pk().line;
        std::string an = ident();
        auto it = syms_.find(an);
        if (it == syms_.end() || !it->second.arr) throw Error{"'" + an + "' is not an array", line};
        s.k = SK_FOREACH;
        hasLoops_ = true;
        s.arr = it->second.slot;
        Scope sc;
        s.slot = it->second.arity >= 2 ? pushArrAlias(v, it->second.arity, sc) : pushVar(v, sc);
        parseBody(s.body);
        popVar(sc);
      } else {
        need('=');
        s.num.push_back(exprWhole());
        if (pk().t != T_DOTS) perr("expected '..' like repeat i = 0..9");
        p++;
        s.num.push_back(exprWhole());
        if (isId("step")) { p++; s.num.push_back(exprWhole()); }
        s.k = SK_REPEAT;
        hasLoops_ = true;
        Scope sc;
        s.slot = pushVar(v, sc);
        parseBody(s.body);
        popVar(sc);
      }
    } else if (cmd == "step") {
      // step 2 { ... } shows the block from Beamer overlay 2 on; step 2..3 { ... } only on overlays 2 and 3
      s.k = SK_IF;
      if (!atExpr()) perr("'step' needs an overlay number, e.g. step 2 { ... } or step 2..3 { ... }");
      NP lo = pTern();
      NP slideVar = mkN(O_VAR, syms_.at("slide").slot, 0, std::vector<NP>(), false);
      NP cnd = bin(O_GE, std::move(slideVar), std::move(lo));
      if (pk().t == T_DOTS) {
        p++;
        NP hi = pTern();
        NP slideVar2 = mkN(O_VAR, syms_.at("slide").slot, 0, std::vector<NP>(), false);
        cnd = bin(O_AND, std::move(cnd), bin(O_LE, std::move(slideVar2), std::move(hi)));
      }
      s.cond = compile(cnd, s.line);
      parseBody(s.body);
    } else if (cmd == "if") {
      parseIf(s);
    } else if (cmd == "else") {
      perr("'else' without a matching 'if'");
    } else if (cmd == "move") {
      s.k = SK_MOVE;
      if (!isP('(')) perr("'move' needs (dx,dy)");
      s.pts.push_back(parsePt());
      parseBody(s.body);
    } else if (cmd == "turn" || cmd == "zoom") {
      s.k = cmd == "turn" ? SK_TURN : SK_ZOOM;
      if (!atExpr()) perr("'" + cmd + "' needs a number");
      s.num.push_back(expr());
      if (cmd == "zoom" && atExpr() && !isP('(')) s.num.push_back(expr());
      if (isP('(')) s.pts.push_back(parsePt());
      parseBody(s.body);
    } else if (cmd == "clip") {
      s.k = SK_CLIP;
      std::string sh = ident();
      Stmt shape;
      shape.line = s.line;
      if (!(sh == "rect" || sh == "circle" || sh == "ellipse" || sh == "poly" || sh == "ngon" || sh == "star") || !parseShape(sh, shape))
        perr("clip needs a shape: rect, circle, ellipse, poly, ngon or star");
      s.sub.push_back(std::move(shape));
      parseBody(s.body);
    } else {
      throw Error{"unknown command '" + cmd + "'", s.line};
    }
    endStmt();
    out.push_back(std::move(s));
  }
  void parseProgram() {
    for (;;) {
      skipNL();
      if (pk().t == T_END) break;
      if (isP('}')) perr("unexpected '}'");
      parseStmt(prog_);
    }
  }

  // ============================================================== run state
  struct BKey {
    bool stroke = true;
    Color col;
    double lw = 0;
    int dk = 0, nd = 0, cap = 0, join = 0;
    double dv[6] = {0, 0, 0, 0, 0, 0};
    bool eo = false;
  };
  static bool sameKey(const BKey& a, const BKey& b) {
    if (a.stroke != b.stroke || a.col.r != b.col.r || a.col.g != b.col.g || a.col.b != b.col.b || a.lw != b.lw ||
        a.dk != b.dk || a.nd != b.nd || a.cap != b.cap || a.join != b.join || a.eo != b.eo) return false;
    for (int i = 0; i < 6; i++) if (a.dv[i] != b.dv[i]) return false;
    return true;
  }
  std::vector<double> vars_;
  std::vector<Arr> arrs_;
  Style cur_;
  Mat M_;
  double S_ = 28.3465;  // bp per unit (1 cm)
  int prec_ = 2;
  bool haveView_ = false, clipView_ = false;
  double vx0_ = 0, vy0_ = 0, vx1_ = 0, vy1_ = 0, margin_ = 0;
  bool bbv_ = false;
  double bx0_ = 0, by0_ = 0, bx1_ = 0, by1_ = 0;
  bool clipOn_ = false;
  double cx0_ = 0, cy0_ = 0, cx1_ = 0, cy1_ = 0;
  std::string body_;
  std::vector<Label> labels_;
  std::vector<Res> res_;
  std::set<std::string> resNames_;
  std::vector<std::string> shNames_;
  Pt lastPt_;
  uint32_t rng_ = 2463534242u;
  int curLine_ = 0, callDepth_ = 0, runNest_ = 0;
  long long work_ = 0;
  long skipped_ = 0;
  Path path_;
  std::vector<Pt> pts_;
  bool batchOn_ = false;
  BKey bkey_;
  static constexpr long long kMaxWork = 200000000LL;
  static constexpr size_t kMaxOut = (size_t)64 << 20;

  [[noreturn]] void rerr(const std::string& m) const { throw Error{m, curLine_}; }
  void nm(std::string& s, double v) const { putnum(s, v, prec_); }
  std::chrono::steady_clock::time_point deadline_;
  long long nextCheck_ = 65536;
  struct AnalysisStop {};
  std::chrono::steady_clock::time_point anaDeadline_;
  long long anaShapes_ = 0;
  void tickWork(long long n) {
    work_ += n;
    if (work_ > kMaxWork) { if (analysis_) throw AnalysisStop(); rerr("drawing is too complex (work limit reached)"); }
    if (work_ >= nextCheck_) {
      nextCheck_ = work_ + 65536;
      auto now = std::chrono::steady_clock::now();
      if (analysis_) { if (now > anaDeadline_) throw AnalysisStop(); }
      else if (now > deadline_) rerr("drawing took too long (limit: 20 seconds)");
    }
  }

  // ------------------------------------------------------------------- VM
  double nextRand() {
    rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
    return rng_ / 4294967296.0;
  }
  size_t arrLen(const Arr& A) const { return A.d.size() / (size_t)A.arity; }
  size_t arrIndex(const Arr& A, double iv) const {
    long n = (long)arrLen(A);
    if (!fin(iv)) rerr("array index is not a number");
    long i = safeLong(std::floor(iv + 0.5), -1000000000L, 1000000000L);
    long shown = i;
    if (i < 0) i += n;
    if (i < 0 || i >= n)
      rerr("index " + std::to_string(shown) + " is out of range (array has " + std::to_string(n) + " elements)");
    return (size_t)i;
  }
  double dotProduct(const Arr& A, const Arr& B) const {
    if (A.d.size() != B.d.size()) rerr("dot needs two lists of the same length");
    double s = 0;
    for (size_t i = 0; i < A.d.size(); i++) s += A.d[i] * B.d[i];
    return s;
  }
  double aggregate(int op, const Arr& A) const {
    const std::vector<double>& d = A.d;
    if (op == A_ROWS) return A.cols > 0 ? (double)(d.size() / (size_t)A.cols) : (double)d.size();
    if (op == A_COLS) return A.cols > 0 ? (double)A.cols : (d.empty() ? 0.0 : 1.0);
    if (op == A_DET) return matDet(A);
    if (op == A_TRACE) {
      size_t r = A.cols > 0 ? d.size() / (size_t)A.cols : d.size(), c = A.cols > 0 ? (size_t)A.cols : 1;
      if (r != c) rerr("trace needs a square matrix");
      double t = 0;
      for (size_t i = 0; i < r; i++) t += d[i * c + i];
      return t;
    }
    if (d.empty()) return (op == A_SUM || op == A_NORM) ? 0 : (op == A_PROD ? 1 : NAN);
    double r = d[0], s = 0, pr = 1, sq = 0;
    for (double v : d) { s += v; pr *= v; sq += v * v; if (op == A_MIN && v < r) r = v; if (op == A_MAX && v > r) r = v; }
    if (op == A_SUM) return s;
    if (op == A_PROD) return pr;
    if (op == A_NORM) return std::sqrt(sq);
    if (op == A_MEAN) return s / (double)d.size();
    if (op == A_VAR || op == A_STD) {
      double m = s / (double)d.size(), v2 = 0;
      for (double v : d) v2 += (v - m) * (v - m);
      v2 /= (double)d.size();
      return op == A_VAR ? v2 : std::sqrt(v2);
    }
    if (op == A_MEDIAN) {
      std::vector<double> t = d;
      std::sort(t.begin(), t.end());
      size_t n = t.size();
      return n % 2 ? t[n / 2] : 0.5 * (t[n / 2 - 1] + t[n / 2]);
    }
    return r;
  }
  double eval(const Code& c) {
    if (c.isConst) return c.cval;
    double st[64];
    int sp = 0;
    const size_t nins = c.ins.size();
    for (size_t ip = 0; ip < nins;) {
      const Instr& in = c.ins[ip++];
      switch (in.op) {
        case O_JZ: if (!truthy(st[--sp])) ip = (size_t)in.a; break;
        case O_JMP: ip = (size_t)in.a; break;
        case O_CONST: st[sp++] = in.v; break;
        case O_VAR: st[sp++] = vars_[(size_t)in.a]; break;
        case O_NEG: st[sp - 1] = -st[sp - 1]; break;
        case O_NOT: st[sp - 1] = truthy(st[sp - 1]) ? 0 : 1; break;
        case O_F1:
          if (in.a == F_RAND0) st[sp - 1] = nextRand();
          else if (in.a == F_SEED) { rng_ = (uint32_t)(long long)std::fmod(std::fabs(fin(st[sp - 1]) ? st[sp - 1] : 0), 4e9) * 2654435761u + 1u; st[sp - 1] = 0; }
          else st[sp - 1] = f1(in.a, st[sp - 1]);
          break;
        case O_F2: sp--; st[sp - 1] = f2(in.a, st[sp - 1], st[sp]); break;
        case O_F3: sp -= 2; st[sp - 1] = f3(in.a, st[sp - 1], st[sp], st[sp + 1]); break;
        case O_AT: {
          const Arr& A = arrs_[(size_t)in.a];
          size_t i = arrIndex(A, st[sp - 1]);
          st[sp - 1] = in.b < 0 ? A.d[i] : A.d[i * (size_t)A.arity + (size_t)in.b];
          break;
        }
        case O_LEN: st[sp++] = in.b == 1 ? (double)strArrs_[(size_t)in.a].size() : (double)arrLen(arrs_[(size_t)in.a]); break;
        case O_NODE: st[sp - 1] = nodeField(in.a, in.b, st[sp - 1]); break;
        case O_AGG: st[sp++] = aggregate(in.a, arrs_[(size_t)in.b]); break;
        case O_AGG2: st[sp++] = dotProduct(arrs_[(size_t)in.b], arrs_[(size_t)(int)in.v]); break;
        case O_AT2: {
          const Arr& A = arrs_[(size_t)in.a];
          if (A.cols <= 0) rerr("the matrix is empty");
          size_t rows = A.d.size() / (size_t)A.cols;
          size_t i = matIdx(st[sp - 2], rows, "row"), j = matIdx(st[sp - 1], (size_t)A.cols, "column");
          sp--;
          st[sp - 1] = A.d[i * (size_t)A.cols + j];
          break;
        }
        case O_CALLP: {
          int n = in.b;
          double r = callValueProc(in.a, st + sp - n, n);
          sp -= n;
          st[sp++] = r;
          break;
        }
        case O_USER: {
          const UFunc& f = funcs_[(size_t)in.a];
          int n = in.b;
          double saved[8];
          for (int i = 0; i < n; i++) saved[i] = vars_[(size_t)f.params[(size_t)i]];
          for (int i = 0; i < n; i++) vars_[(size_t)f.params[(size_t)i]] = st[sp - n + i];
          sp -= n;
          if (++callDepth_ > 200) rerr("functions are nested too deeply");
          double r = eval(f.body);
          callDepth_--;
          for (int i = 0; i < n; i++) vars_[(size_t)f.params[(size_t)i]] = saved[i];
          st[sp++] = r;
          break;
        }
        default: sp--; st[sp - 1] = binop(in.op, st[sp - 1], st[sp]); break;
      }
    }
    return st[0];
  }

  void buildArr(const ArrSpec& s, Arr& out) {
    std::vector<double> d;
    out.cols = 0;
    const size_t kMaxN = 20000000;
    switch (s.kind) {
      case 0:
        for (const Code& c : s.e) d.push_back(eval(c));
        break;
      case 1: {
        if (s.loops.size() == 1 && s.loops[0].srcArr < 0 && !s.hasFilter && s.e.size() == 1 && s.arity == 1) {
          const Loop& L = s.loops[0];
          double a = eval(L.from), b = eval(L.to), st = L.hasStep ? eval(L.step) : 1;
          if (!fin(a) || !fin(b) || !fin(st) || st == 0) rerr("bad range in the comprehension");
          double nn = std::floor((b - a) / st + 1e-9) + 1;
          if (nn < 1) break;
          if (nn > 2e7) rerr("array is too large");
          size_t n = (size_t)nn;
          tickWork((long long)n / 16 + 1);
          std::vector<double> xs(n);
          for (size_t q = 0; q < n; q++) xs[q] = a + (double)q * st;  // same arithmetic as the loop form
          d.resize(n);
          evalMany(s.e[0], L.var, xs.data(), n, d.data());
          break;
        }
        auto one = [&]() {
          if (s.hasFilter && !truthy(eval(s.filter))) return;
          for (const Code& c : s.e) d.push_back(eval(c));
          if (d.size() > kMaxN) rerr("array is too large");
        };
        runLoops(s, 0, one);
        break;
      }
      case 6: {
        size_t cols = 0, nrows = 0;
        bool first = true;
        auto addRow = [&](Arr& r) {
          size_t w = r.d.size();
          if (first) { cols = w; first = false; }
          else if (w != cols) rerr("matrix rows must all have the same length (got " + std::to_string(w) + " and " + std::to_string(cols) + ")");
          d.insert(d.end(), r.d.begin(), r.d.end());
          nrows++;
          if (d.size() > kMaxN) rerr("array is too large");
        };
        if (!s.loops.empty()) {
          auto one = [&]() {
            if (s.hasFilter && !truthy(eval(s.filter))) return;
            Arr r;
            r.arity = 1;
            buildArr(*s.rows[0], r);
            addRow(r);
          };
          runLoops(s, 0, one);
        } else {
          for (const auto& rs : s.rows) { Arr r; r.arity = 1; buildArr(*rs, r); addRow(r); }
        }
        out.cols = (nrows > 0 && cols > 0) ? (int)cols : 0;
        break;
      }
      case 7: {
        int cc = 0;
        arrayFn(s, d, cc);
        out.cols = cc;
        break;
      }
      case 2: {
        double a = eval(s.from), b = eval(s.to), st = s.hasStep ? eval(s.step) : 1;
        if (!fin(a) || !fin(b) || !fin(st) || st == 0) rerr("bad range");
        double nn = std::floor((b - a) / st + 1e-9) + 1;
        if (nn < 1) break;
        if (nn > (double)kMaxN) rerr("array is too large");
        long n = (long)nn;
        d.reserve((size_t)n);
        for (long k = 0; k < n; k++) d.push_back(a + (double)k * st);
        break;
      }
      case 3: {
        double a = eval(s.from), b = eval(s.to), nn = eval(s.n);
        if (!fin(a) || !fin(b) || !fin(nn) || nn < 2 || nn > (double)kMaxN) rerr("linspace(a, b, n) needs n >= 2");
        long n = (long)nn;
        d.reserve((size_t)n);
        for (long k = 0; k < n; k++) d.push_back(a + (b - a) * (double)k / (double)(n - 1));
        break;
      }
      case 4:
        d = arrs_[(size_t)s.srcArr].d;
        break;
      case 5:
        d = s.csv;
        break;
    }
    out.d = std::move(d);
  }

  // --------------------------------------------------------- colours/styles
  Color evalAtom(const ColorAtom& a) {
    switch (a.kind) {
      case 0: return a.c;
      case 1: return Color{clamp01(eval(a.a)), clamp01(eval(a.b)), clamp01(eval(a.d))};
      case 2: return cmapAt(a.cmap, a.rev, eval(a.a));
      case 3: return hsv2rgb(eval(a.a), eval(a.b), eval(a.d));
      default: return cmapAt(a.cmap, a.rev, 0.5);
    }
  }
  Color evalColor(const ColorSpec& cs) {
    Color c = evalAtom(cs.base);
    for (const ColorMix& m : cs.mixes) {
      double k = clamp01(eval(m.pct) / 100);
      Color o = m.hasOther ? evalAtom(m.other) : Color{1, 1, 1};
      c = Color{c.r * k + o.r * (1 - k), c.g * k + o.g * (1 - k), c.b * k + o.b * (1 - k)};
    }
    return c;
  }
  void addRes(char kind, const std::string& name, const std::string& body) {
    if (resNames_.insert(name).second) res_.push_back(Res{kind, name, name, body});
  }
  std::string gsName(double fa, double sa) {
    std::string b = "<< /Type /ExtGState /ca ";
    putnum(b, clamp01(fa), 3);
    b += " /CA ";
    putnum(b, clamp01(sa), 3);
    b += " >>";
    std::string n = "FDg" + hash8(b);
    addRes('g', n, b);
    return n;
  }
  int makeGrad(const ColorSpec& cs) {
    std::vector<Color> stops;
    if (cs.stops.size() == 1 && cs.stops[0].kind == 4) {
      for (int i = 0; i <= 16; i++) stops.push_back(cmapAt(cs.stops[0].cmap, cs.stops[0].rev, i / 16.0));
    } else for (const ColorAtom& a : cs.stops) stops.push_back(evalAtom(a));
    if (stops.size() < 2) rerr("a gradient needs two or more colours");
    std::string body = shadingBody(stops), name = "FDs" + hash8(body);
    addRes('s', name, body);
    for (size_t i = 0; i < shNames_.size(); i++) if (shNames_[i] == name) return (int)i;
    shNames_.push_back(name);
    return (int)shNames_.size() - 1;
  }
  void applyOpts(Style& st, const OptSet& o) {
    bool fillFlag = false, fillExplicit = false;
    for (const StyleOp& op : o.ops) {
      switch (op.key) {
        case K_COLOR:
          if (op.col.none) st.strokeOn = false;
          else { st.stroke = evalColor(op.col); st.strokeOn = true; st.colorSet = true; }
          break;
        case K_FILL:
          fillExplicit = true;
          if (op.col.none) { st.fillOn = false; st.grad = -1; }
          else if (op.col.isGrad) { st.grad = makeGrad(op.col); st.fillOn = false; }
          else { st.fill = evalColor(op.col); st.fillOn = true; st.grad = -1; }
          break;
        case K_TCOLOR:
          if (!op.col.none) { st.tcolor = evalColor(op.col); st.tcolorSet = true; }
          break;
        case K_FILLFLAG: fillFlag = true; break;
        case K_EVENODD: st.evenodd = true; break;
        case K_LW: { double v = eval(op.c); st.lw = fin(v) ? std::min(std::max(v, 0.0), 1000.0) : st.lw; break; }
        case K_TIP: { double v = eval(op.c); st.tip = fin(v) ? std::min(std::max(v, 0.0), 1000.0) : 0; break; }
        case K_OPACITY: { double v = clamp01(eval(op.c)); st.fa = v; st.sa = v; break; }
        case K_FILLOP: st.fa = clamp01(eval(op.c)); break;
        case K_STROKEOP: st.sa = clamp01(eval(op.c)); break;
        case K_ANGLE: { double v = eval(op.c); st.gradAngle = fin(v) ? v : 0; break; }
        case K_CAP: st.cap = op.iv; break;
        case K_JOIN: st.join = op.iv; break;
        case K_DASHKIND: st.dashKind = op.iv; break;
        case K_DASH: {
          st.dashKind = 4;
          st.nd = 0;
          for (const Code& c : op.list) { double v = eval(c); st.dv[st.nd++] = fin(v) && v >= 0 ? v : 0; }
          break;
        }
        case K_ARROWS: st.arrows = op.iv; break;
        case K_HEAD: st.headKind = op.iv; break;
      }
    }
    if (fillFlag && !fillExplicit) { st.fill = st.stroke; st.fillOn = true; st.grad = -1; }
  }
  bool exStr(const OptSet& o, int id, std::string& out) {
    const Extra* e = findEx(o, id);
    if (!e) return false;
    out = evalTemplate(e->t);
    return true;
  }
  const Extra* findEx(const OptSet& o, int id) const {
    for (const Extra& e : o.ex) if (e.id == id) return &e;
    return nullptr;
  }
  double exNum(const OptSet& o, int id, double def) {
    const Extra* e = findEx(o, id);
    if (!e) return def;
    double v = eval(e->c);
    return fin(v) ? v : def;
  }
  bool exFlag(const OptSet& o, int id) const { return findEx(o, id) != nullptr; }

  std::string evalTemplate(const Template& t) {
    std::string out;
    for (const TPart& p_ : t.parts) {
      if (p_.strKind == 1) { out += strs_[(size_t)p_.strSlot]; continue; }
      if (p_.strKind == 2) {
        const std::vector<std::string>& L = strArrs_[(size_t)p_.strSlot];
        double iv = eval(p_.code);
        if (!fin(iv)) rerr("text list index is not a number");
        long i = safeLong(std::floor(iv + 0.5), -1000000000L, 1000000000L), shown = i;
        if (i < 0) i += (long)L.size();
        if (i < 0 || i >= (long)L.size()) rerr("index " + std::to_string(shown) + " is out of range (the text list has " + std::to_string(L.size()) + " entries)");
        out += L[(size_t)i];
        continue;
      }
      if (!p_.isExpr) { out += p_.lit; continue; }
      double v = eval(p_.code);
      char buf[64];
      if (!fin(v)) { out += v != v ? "nan" : (v > 0 ? "inf" : "-inf"); continue; }
      if (p_.fmt.empty()) snprintf(buf, sizeof buf, "%.6g", v);
      else {
        char conv = p_.fmt.back();
        std::string f = "%" + p_.fmt;
        if (conv == 'd') {
          std::string fd_ = f;
          fd_.back() = 'f';
          size_t dot = fd_.find('.');
          if (dot != std::string::npos) fd_.erase(dot, fd_.size() - 1 - dot);
          fd_.insert(fd_.size() - 1, ".0");
          snprintf(buf, sizeof buf, fd_.c_str(), std::round(v));
        }
        else snprintf(buf, sizeof buf, f.c_str(), v);
      }
      std::string r = buf;
      if (r == "-0") r = "0";
      out += r;
    }
    return out;
  }

  // --------------------------------------------------------------- geometry
  Pt tp(Pt u) const { return Pt{M_.a * u.x + M_.c * u.y + M_.e, M_.b * u.x + M_.d * u.y + M_.f}; }
  void bb(double x, double y, double pad) {
    if (clipOn_) { x = std::min(std::max(x, cx0_), cx1_); y = std::min(std::max(y, cy0_), cy1_); }
    if (!bbv_) { bx0_ = x - pad; bx1_ = x + pad; by0_ = y - pad; by1_ = y + pad; bbv_ = true; return; }
    bx0_ = std::min(bx0_, x - pad); bx1_ = std::max(bx1_, x + pad);
    by0_ = std::min(by0_, y - pad); by1_ = std::max(by1_, y + pad);
  }
  static double dist(Pt a, Pt b) { return std::hypot(a.x - b.x, a.y - b.y); }
  static double tickCount(double a, double b, double st) {  // number of multiples of st in [a,b]
    double n = std::floor(b / st + 1e-9) - std::ceil(a / st - 1e-9) + 1;
    return n < 0 ? 0 : n;
  }

  void evalPts(const std::vector<PtItem>& items, std::vector<Pt>& out) {
    out.clear();
    ptRefs_.clear();
    for (const PtItem& it : items) {
      Pt base = out.empty() ? lastPt_ : out.back();
      switch (it.kind) {
        case 0: case 1: case 4: {
          Pt q;
          if (it.kind == 0) q = Pt{eval(it.a), eval(it.b)};
          else if (it.kind == 4) q = project3(eval(it.a), eval(it.b), eval(it.c));
          else { double r = eval(it.a), a = eval(it.b) * M_PI / 180; q = Pt{r * std::cos(a), r * std::sin(a)}; }
          if (it.rel) { q.x += base.x; q.y += base.y; }
          out.push_back(q);
          ptRefs_.push_back(PRef());
          break;
        }
        case 3: {
          PRef r;
          r.node = it.node;
          r.anchor = it.anchor;
          r.idx = 0;
          if (it.hasNidx) {
            double iv = eval(it.nidx);
            if (!fin(iv)) rerr("node index is not a number");
            r.idx = (int)safeLong(std::floor(iv + 0.5), -1, 1000000);
          }
          const NodeInfo& n = nodeAt(it.node, (double)r.idx);
          Pt dv = it.anchor == 0 ? Pt{n.cx, n.cy} : anchorDev(n, it.anchor);
          out.push_back(toUser(dv));
          ptRefs_.push_back(r);
          break;
        }
        default: {
          const Arr& A = arrs_[(size_t)it.arr];
          size_t ar = (size_t)A.arity;
          auto get = [&](size_t i) {
            if (ar >= 3) return project3(A.d[ar * i], A.d[ar * i + 1], A.d[ar * i + 2]);
            return Pt{A.d[ar * i], A.d[ar * i + 1]};
          };
          if (it.hasIdx) {
            size_t i = arrIndex(A, eval(it.idx));
            out.push_back(get(i));
            ptRefs_.push_back(PRef());
          } else {
            size_t n = arrLen(A);
            if (out.size() + n > 20000000) rerr("too many points");
            for (size_t i = 0; i < n; i++) { out.push_back(get(i)); ptRefs_.push_back(PRef()); }
          }
        }
      }
    }
    if (!out.empty()) lastPt_ = out.back();
  }

  void arcSegs(Path& P, double cx, double cy, double rx, double ry, double a0, double a1) {
    double d = a1 - a0;
    if (!fin(d) || !fin(a0)) return;
    if (d > 3600) d = 3600;
    if (d < -3600) d = -3600;
    int n = (int)std::ceil(std::fabs(d) / 90.0 - 1e-9);
    if (n < 1) return;
    double step = d / n * M_PI / 180.0, a = a0 * M_PI / 180.0;
    double k = 4.0 / 3.0 * std::tan(step / 4.0);
    for (int i = 0; i < n; i++) {
      double b = a + step;
      double c1 = std::cos(a), s1 = std::sin(a), c2 = std::cos(b), s2 = std::sin(b);
      P.c(tp(Pt{cx + rx * (c1 - k * s1), cy + ry * (s1 + k * c1)}),
          tp(Pt{cx + rx * (c2 + k * s2), cy + ry * (s2 - k * c2)}), tp(Pt{cx + rx * c2, cy + ry * s2}));
      a = b;
    }
  }
  void ellipsePath(Path& P, double cx, double cy, double rx, double ry) {
    const double k = 0.5522847498307936;
    auto T_ = [&](double x, double y) { return tp(Pt{cx + x, cy + y}); };
    Pt a = T_(rx, 0);
    P.m(a.x, a.y);
    P.c(T_(rx, k * ry), T_(k * rx, ry), T_(0, ry));
    P.c(T_(-k * rx, ry), T_(-rx, k * ry), T_(-rx, 0));
    P.c(T_(-rx, -k * ry), T_(-k * rx, -ry), T_(0, -ry));
    P.c(T_(k * rx, -ry), T_(rx, -k * ry), T_(rx, 0));
    P.z();
  }
  void circleBp(Path& P, Pt c, double r) {
    const double k = 0.5522847498307936 * r;
    P.m(c.x + r, c.y);
    P.c(Pt{c.x + r, c.y + k}, Pt{c.x + k, c.y + r}, Pt{c.x, c.y + r});
    P.c(Pt{c.x - k, c.y + r}, Pt{c.x - r, c.y + k}, Pt{c.x - r, c.y});
    P.c(Pt{c.x - r, c.y - k}, Pt{c.x - k, c.y - r}, Pt{c.x, c.y - r});
    P.c(Pt{c.x + k, c.y - r}, Pt{c.x + r, c.y - k}, Pt{c.x + r, c.y});
    P.z();
  }

  // ------------------------------------------------------------- painting
  void emitPath(const Path& P, std::string& o) const {
    size_t xi = 0;
    for (uint8_t t : P.t) {
      switch (t) {
        case 0: nm(o, P.x[xi]); o += ' '; nm(o, P.x[xi + 1]); o += " m\n"; xi += 2; break;
        case 1: nm(o, P.x[xi]); o += ' '; nm(o, P.x[xi + 1]); o += " l\n"; xi += 2; break;
        case 2:
          for (int k = 0; k < 6; k++) { nm(o, P.x[xi + (size_t)k]); o += ' '; }
          o += "c\n";
          xi += 6;
          break;
        default: o += "h\n";
      }
    }
  }
  void styleOps(std::string& o, const Style& st, bool stroke, bool fill) {
    if (st.fa < 1 || st.sa < 1) { o += '/'; o += gsName(st.fa, st.sa); o += " gs\n"; }
    if (stroke) {
      double lwbp = st.lw * 0.99626;
      rgbOp(o, st.stroke, "RG");
      putnum(o, lwbp, 3);
      o += " w\n";
      int cap = st.cap >= 0 ? st.cap : (st.dashKind == 2 ? 1 : 0);
      o += (char)('0' + cap); o += " J "; o += (char)('0' + st.join); o += " j\n";
      double u = std::max(1.0, lwbp);
      if (st.dashKind == 1) { o += "["; putnum(o, 3 * u, 3); o += ' '; putnum(o, 2.5 * u, 3); o += "] 0 d\n"; }
      else if (st.dashKind == 2) { o += "[0 "; putnum(o, 2.2 * u, 3); o += "] 0 d\n"; }
      else if (st.dashKind == 3) { o += "["; putnum(o, 4 * u, 3); o += ' '; putnum(o, 2 * u, 3); o += " 0 "; putnum(o, 2 * u, 3); o += "] 0 d\n"; }
      else if (st.dashKind == 4 && st.nd > 0) {
        double sum = 0;
        for (int i = 0; i < st.nd; i++) sum += st.dv[i];
        if (sum > 0) {
          o += "[";
          for (int i = 0; i < st.nd; i++) { if (i) o += ' '; putnum(o, st.dv[i] * 0.99626, 3); }
          o += "] 0 d\n";
        }
      }
    }
    if (fill) rgbOp(o, st.fill, "rg");
  }
  void flushPaths() {
    if (!batchOn_) return;
    body_ += bkey_.stroke ? "S\n" : (bkey_.eo ? "f*\n" : "f\n");
    batchOn_ = false;
    if (body_.size() > kMaxOut) rerr("drawing output is too large");
  }
  void flushBatch() {
    flushPaths();
    closeRun();
  }
  void head(std::string& out, const Style& st, Pt tip, Pt d, double L) {
    double hw = 0.38 * L;
    Pt n{-d.y, d.x};
    if (st.headKind >= 3) {  // open barbs, diamond, dot, bar
      auto P2 = [&](double back, double side) { return Pt{tip.x - back * d.x + side * n.x, tip.y - back * d.y + side * n.y}; };
      out += "q\n";
      if (st.sa < 1) { out += '/'; out += gsName(st.sa, st.sa); out += " gs\n"; }
      rgbOp(out, st.stroke, "rg");
      rgbOp(out, st.stroke, "RG");
      out += "1 J 1 j ";
      nm(out, std::max(0.3, st.lw * 0.99626)); out += " w\n";
      auto mv = [&](Pt q, const char* op) { nm(out, q.x); out += ' '; nm(out, q.y); out += ' '; out += op; out += ' '; bb(q.x, q.y, 0); };
      if (st.headKind == 3) {
        mv(P2(L, hw * 1.15), "m"); mv(tip, "l"); mv(P2(L, -hw * 1.15), "l"); out += "S\n";
      } else if (st.headKind == 4) {
        mv(tip, "m"); mv(P2(L * 0.5, hw), "l"); mv(P2(L, 0), "l"); mv(P2(L * 0.5, -hw), "l"); out += "h f\n";
      } else if (st.headKind == 5) {
        double r = 0.34 * L, k = 0.5523 * r;
        Pt c0 = P2(r, 0);
        auto C = [&](double ax, double ay) { return Pt{c0.x + ax * d.x + ay * n.x, c0.y + ax * d.y + ay * n.y}; };
        mv(C(r, 0), "m");
        mv(C(r, k), ""); mv(C(k, r), ""); mv(C(0, r), "c");
        mv(C(-k, r), ""); mv(C(-r, k), ""); mv(C(-r, 0), "c");
        mv(C(-r, -k), ""); mv(C(-k, -r), ""); mv(C(0, -r), "c");
        mv(C(k, -r), ""); mv(C(r, -k), ""); mv(C(r, 0), "c");
        out += "f\n";
      } else {
        mv(P2(0.1 * L, hw * 1.2), "m"); mv(P2(0.1 * L, -hw * 1.2), "l"); out += "S\n";
      }
      out += "Q\n";
      return;
    }
    if (st.headKind == 1 || st.headKind == 2) {  // latex: flat base; stealth: deep notch
      double nb = st.headKind == 1 ? 1.0 : 0.5;
      Pt b1{tip.x - L * d.x + hw * n.x, tip.y - L * d.y + hw * n.y}, b2{tip.x - L * d.x - hw * n.x, tip.y - L * d.y - hw * n.y};
      Pt nt{tip.x - nb * L * d.x, tip.y - nb * L * d.y};
      out += "q\n";
      if (st.sa < 1) { out += '/'; out += gsName(st.sa, st.sa); out += " gs\n"; }
      rgbOp(out, st.stroke, "rg");
      nm(out, tip.x); out += ' '; nm(out, tip.y); out += " m ";
      nm(out, b1.x); out += ' '; nm(out, b1.y); out += " l ";
      if (st.headKind == 2) { nm(out, nt.x); out += ' '; nm(out, nt.y); out += " l "; }
      nm(out, b2.x); out += ' '; nm(out, b2.y); out += " l f\nQ\n";
      bb(tip.x, tip.y, 0); bb(b1.x, b1.y, 0); bb(b2.x, b2.y, 0);
      return;
    }
    Pt b1{tip.x - L * d.x + hw * n.x, tip.y - L * d.y + hw * n.y};
    Pt nt{tip.x - 0.72 * L * d.x, tip.y - 0.72 * L * d.y};
    Pt b2{tip.x - L * d.x - hw * n.x, tip.y - L * d.y - hw * n.y};
    out += "q\n";
    if (st.sa < 1) { out += '/'; out += gsName(st.sa, st.sa); out += " gs\n"; }
    rgbOp(out, st.stroke, "rg");
    nm(out, tip.x); out += ' '; nm(out, tip.y); out += " m ";
    nm(out, b1.x); out += ' '; nm(out, b1.y); out += " l ";
    nm(out, nt.x); out += ' '; nm(out, nt.y); out += " l ";
    nm(out, b2.x); out += ' '; nm(out, b2.y); out += " l f\nQ\n";
    bb(tip.x, tip.y, 0); bb(b1.x, b1.y, 0); bb(b2.x, b2.y, 0);
  }
  void arrowHeads(Path& P, const Style& st, std::string& out) {
    size_t ns = P.t.size();
    if (ns < 2 || P.t.back() == 3 || P.t[0] != 0) return;
    double lwbp = st.lw * 0.99626;
    double L = st.tip > 0 ? st.tip * 0.99626 : std::max(4.0, 3.0 + 2.5 * lwbp);
    static const double cutK[7] = {0.65, 0.95, 0.5, 0.0, 0.5, 0.34, 0.0};
    double cut = cutK[st.headKind < 0 || st.headKind > 6 ? 0 : st.headKind] * L;
    if ((st.arrows & 2) && P.t[ns - 2] != 3) {
      uint8_t lt = P.t.back();
      size_t xs = P.x.size(), lo = xs - (lt == 2 ? 6 : 2);
      if (lo >= 2) {
        Pt e{P.x[xs - 2], P.x[xs - 1]}, pr;
        if (lt == 2) {
          pr = Pt{P.x[lo + 2], P.x[lo + 3]};
          if (dist(pr, e) < 1e-6) pr = Pt{P.x[lo], P.x[lo + 1]};
          if (dist(pr, e) < 1e-6) pr = Pt{P.x[lo - 2], P.x[lo - 1]};
        } else pr = Pt{P.x[lo - 2], P.x[lo - 1]};
        double len = dist(e, pr);
        if (len > 1e-9) {
          Pt d{(e.x - pr.x) / len, (e.y - pr.y) / len};
          double s = std::min(cut, 0.9 * len);
          head(out, st, e, d, L);
          if (lt == 2) { P.x[lo + 2] -= d.x * s; P.x[lo + 3] -= d.y * s; }
          P.x[xs - 2] -= d.x * s; P.x[xs - 1] -= d.y * s;
        }
      }
    }
    if ((st.arrows & 1) && P.t[1] != 3) {
      Pt s0{P.x[0], P.x[1]}, q{P.x[2], P.x[3]};
      if (P.t[1] == 2) {
        if (dist(q, s0) < 1e-6) q = Pt{P.x[4], P.x[5]};
        if (dist(q, s0) < 1e-6) q = Pt{P.x[6], P.x[7]};
      }
      double len = dist(s0, q);
      if (len > 1e-9) {
        Pt d{(s0.x - q.x) / len, (s0.y - q.y) / len};
        double s = std::min(cut, 0.9 * len);
        head(out, st, s0, d, L);
        P.x[0] -= d.x * s; P.x[1] -= d.y * s;
        if (P.t[1] == 2) { P.x[2] -= d.x * s; P.x[3] -= d.y * s; }
      }
    }
  }
  void pathBox(const Path& P, double& x0, double& y0, double& x1, double& y1) const {
    x0 = y0 = 1e300; x1 = y1 = -1e300;
    for (size_t i = 0; i + 1 < P.x.size(); i += 2) {
      x0 = std::min(x0, P.x[i]); x1 = std::max(x1, P.x[i]);
      y0 = std::min(y0, P.x[i + 1]); y1 = std::max(y1, P.x[i + 1]);
    }
  }
  void paint(Path& P, const Style& st) {
    if (P.t.empty()) return;
    if (drapeOn_) { drapeCapture(P, st); return; }
    bool doS = st.strokeOn, doF = st.fillOn, doG = st.grad >= 0;
    if (!doS && !doF && !doG) return;
    for (double v : P.x) if (!fin(v) || std::fabs(v) > 1e7) { skipped_++; return; }
    std::string heads;
    if (st.arrows && doS) arrowHeads(P, st, heads);
    double lwbp = st.lw * 0.99626, pad = doS ? lwbp / 2 : 0;
    {
      for (size_t i = 0; i + 1 < P.x.size(); i += 2) bb(P.x[i], P.x[i + 1], pad);
    }
    bool batchable = heads.empty() && !doG && st.fa >= 1 && st.sa >= 1 && (doS != doF);
    if (batchable) {
      BKey k;
      k.stroke = doS;
      k.col = doS ? st.stroke : st.fill;
      k.eo = st.evenodd;
      if (doS) {
        k.lw = st.lw; k.dk = st.dashKind; k.nd = st.nd; k.cap = st.cap; k.join = st.join;
        for (int i = 0; i < 6; i++) k.dv[i] = st.dv[i];
      }
      if (!(batchOn_ && sameKey(k, bkey_))) {
        flushBatch();
        deltaOps(body_, st, doS, doF);
        batchOn_ = true;
        bkey_ = k;
      }
      emitPath(P, body_);
      if (body_.size() > kMaxOut) rerr("drawing output is too large");
      return;
    }
    flushBatch();
    if (doG) {
      double x0, y0, x1, y1;
      pathBox(P, x0, y0, x1, y1);
      double w = x1 - x0, h = y1 - y0, cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
      double th = st.gradAngle * M_PI / 180, dx = std::cos(th), dy = std::sin(th);
      double L = std::fabs(w * dx) + std::fabs(h * dy);
      if (L < 1e-6) L = 1e-6;
      body_ += "q\n";
      if (st.fa < 1) { body_ += '/'; body_ += gsName(st.fa, st.fa); body_ += " gs\n"; }
      emitPath(P, body_);
      body_ += st.evenodd ? "W* n\n" : "W n\n";
      nm(body_, L * dx); body_ += ' '; nm(body_, L * dy); body_ += ' ';
      nm(body_, -L * dy); body_ += ' '; nm(body_, L * dx); body_ += ' ';
      nm(body_, cx - L * dx / 2); body_ += ' '; nm(body_, cy - L * dy / 2); body_ += " cm\n/";
      body_ += shNames_[(size_t)st.grad];
      body_ += " sh\nQ\n";
      if (doS) {
        body_ += "q\n";
        styleOps(body_, st, true, false);
        emitPath(P, body_);
        body_ += "S\nQ\n";
      }
    } else {
      body_ += "q\n";
      styleOps(body_, st, doS, doF);
      emitPath(P, body_);
      if (doF && doS) body_ += st.evenodd ? "B*\nQ\n" : "B\nQ\n";
      else if (doF) body_ += st.evenodd ? "f*\nQ\n" : "f\nQ\n";
      else body_ += "S\nQ\n";
    }
    body_ += heads;
    if (body_.size() > kMaxOut) rerr("drawing output is too large");
  }

  // ----------------------------------------------------------- shape paths
  bool buildPath(const Stmt& s, Path& P, Style& st) {
    P.clear();
    switch (s.k) {
      case SK_LINE: case SK_POLY: case SK_SPLINE: {
        evalPts(s.pts, pts_);
        size_t n = pts_.size();
        if (n < 2) return false;
        if (s.k == SK_SPLINE) {
          double tn = exNum(s.opt, X_TENSION, 0.5);
          if (tn < 0) tn = 0;
          if (tn > 2) tn = 2;
          bool closed = exFlag(s.opt, X_CLOSED);
          double kf = tn / 3.0;
          std::vector<Pt> q(n);
          for (size_t i = 0; i < n; i++) q[i] = tp(pts_[i]);
          auto at = [&](long i) -> Pt {
            if (closed) { long m = (long)n; i = ((i % m) + m) % m; return q[(size_t)i]; }
            if (i < 0) i = 0;
            if (i >= (long)n) i = (long)n - 1;
            return q[(size_t)i];
          };
          P.m(q[0].x, q[0].y);
          long segs = closed ? (long)n : (long)n - 1;
          for (long i = 0; i < segs; i++) {
            Pt p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
            P.c(Pt{p1.x + (p2.x - p0.x) * kf, p1.y + (p2.y - p0.y) * kf},
                Pt{p2.x - (p3.x - p1.x) * kf, p2.y - (p3.y - p1.y) * kf}, p2);
          }
          if (closed) P.z();
        } else {
          for (size_t i = 0; i < n; i++) {
            Pt q = tp(pts_[i]);
            if (i) P.l(q.x, q.y); else P.m(q.x, q.y);
          }
          if (s.k == SK_POLY || exFlag(s.opt, X_CLOSE)) P.z();
        }
        return true;
      }
      case SK_RECT: {
        evalPts(s.pts, pts_);
        if (pts_.size() < 2) return false;
        double x1 = std::min(pts_[0].x, pts_[1].x), x2 = std::max(pts_[0].x, pts_[1].x);
        double y1 = std::min(pts_[0].y, pts_[1].y), y2 = std::max(pts_[0].y, pts_[1].y);
        double r = exNum(s.opt, X_R, 0);
        r = std::max(0.0, std::min(r, std::min(x2 - x1, y2 - y1) / 2));
        if (r <= 0) {
          Pt a = tp(Pt{x1, y1}), b = tp(Pt{x2, y1}), c = tp(Pt{x2, y2}), d = tp(Pt{x1, y2});
          P.m(a.x, a.y); P.l(b.x, b.y); P.l(c.x, c.y); P.l(d.x, d.y);
        } else {
          Pt a = tp(Pt{x1 + r, y1}), b = tp(Pt{x2 - r, y1}), c = tp(Pt{x2, y2 - r}), d = tp(Pt{x1 + r, y2}), e = tp(Pt{x1, y1 + r});
          P.m(a.x, a.y);
          P.l(b.x, b.y);
          arcSegs(P, x2 - r, y1 + r, r, r, -90, 0);
          P.l(c.x, c.y);
          arcSegs(P, x2 - r, y2 - r, r, r, 0, 90);
          P.l(d.x, d.y);
          arcSegs(P, x1 + r, y2 - r, r, r, 90, 180);
          P.l(e.x, e.y);
          arcSegs(P, x1 + r, y1 + r, r, r, 180, 270);
        }
        P.z();
        return true;
      }
      case SK_CIRCLE: case SK_ELLIPSE: {
        evalPts(s.pts, pts_);
        if (pts_.empty()) return false;
        double rx, ry;
        if (s.k == SK_CIRCLE) {
          rx = s.num.empty() ? exNum(s.opt, X_R, 0) : eval(s.num[0]);
          if (const Extra* e = findEx(s.opt, X_R)) { double v = eval(e->c); if (fin(v)) rx = v; }
          ry = rx;
        } else {
          rx = s.num.size() > 0 ? eval(s.num[0]) : exNum(s.opt, X_RX, 0);
          ry = s.num.size() > 1 ? eval(s.num[1]) : exNum(s.opt, X_RY, 0);
          if (const Extra* e = findEx(s.opt, X_RX)) { double v = eval(e->c); if (fin(v)) rx = v; }
          if (const Extra* e = findEx(s.opt, X_RY)) { double v = eval(e->c); if (fin(v)) ry = v; }
        }
        if (!fin(rx) || !fin(ry)) return false;
        rx = std::fabs(rx); ry = std::fabs(ry);
        if (rx == 0 && ry == 0) return false;
        ellipsePath(P, pts_[0].x, pts_[0].y, rx, ry);
        return true;
      }
      case SK_ARC: {
        evalPts(s.pts, pts_);
        if (pts_.empty()) return false;
        double r = eval(s.num[0]), a0 = eval(s.num[1]), a1 = eval(s.num[2]);
        if (!fin(r) || !fin(a0) || !fin(a1)) return false;
        r = std::fabs(r);
        bool pie = exFlag(s.opt, X_PIE);
        Pt c = pts_[0];
        Pt s0 = tp(Pt{c.x + r * std::cos(a0 * M_PI / 180), c.y + r * std::sin(a0 * M_PI / 180)});
        if (pie) { Pt cc = tp(c); P.m(cc.x, cc.y); P.l(s0.x, s0.y); } else P.m(s0.x, s0.y);
        arcSegs(P, c.x, c.y, r, r, a0, a1);
        if (pie) P.z();
        return true;
      }
      case SK_BEZIER: {
        evalPts(s.pts, pts_);
        if (pts_.size() < 4) return false;
        Pt a = tp(pts_[0]);
        P.m(a.x, a.y);
        P.c(tp(pts_[1]), tp(pts_[2]), tp(pts_[3]));
        return true;
      }
      case SK_NGON: case SK_STAR: {
        evalPts(s.pts, pts_);
        if (pts_.empty()) return false;
        double r1 = eval(s.num[0]), r2 = r1, nn;
        if (s.k == SK_STAR) { r2 = eval(s.num[1]); nn = eval(s.num[2]); } else nn = eval(s.num[1]);
        if (!fin(r1) || !fin(r2) || !fin(nn) || nn < 3 || nn > 10000) return false;
        double rot = exNum(s.opt, X_ROT, 90);
        long n = (long)nn;
        long cnt = s.k == SK_STAR ? 2 * n : n;
        for (long i = 0; i < cnt; i++) {
          double a = (rot + 360.0 * (double)i / (double)cnt) * M_PI / 180;
          double r = (s.k == SK_STAR && (i & 1)) ? r2 : r1;
          Pt q = tp(Pt{pts_[0].x + r * std::cos(a), pts_[0].y + r * std::sin(a)});
          if (i) P.l(q.x, q.y); else P.m(q.x, q.y);
        }
        P.z();
        return true;
      }
      case SK_PLOT: case SK_PARAM: {
        double a = eval(s.num[0]), b = eval(s.num[1]);
        if (!fin(a) || !fin(b)) rerr("plot range is not a number");
        double ns = exNum(s.opt, X_SAMPLES, 200);
        int N = (int)std::max(2.0, std::min(ns, 2e6));
        tickWork(N / 8);
        double ymin = exNum(s.opt, X_YMIN, -1e4), ymax = exNum(s.opt, X_YMAX, 1e4);
        bool pen = false, pend = false;
        double lx = 0, ly = 0, px = 0, py = 0;
        for (int i = 0; i <= N; i++) {
          if ((i & 16383) == 16383) tickWork(2048);
          double t = a + (b - a) * (double)i / (double)N;
          vars_[(size_t)s.slot] = t;
          double ux, uy;
          if (s.k == SK_PLOT) { ux = t; uy = eval(s.num[2]); }
          else {
            PtItem it = s.pp;  // evaluate the parametric point
            if (it.kind == 0) { ux = eval(it.a); uy = eval(it.b); }
            else { double r = eval(it.a), an = eval(it.b) * M_PI / 180; ux = r * std::cos(an); uy = r * std::sin(an); }
          }
          if (!fin(ux) || !fin(uy) || uy < ymin || uy > ymax || std::fabs(ux) > 1e5) { pen = false; continue; }
          Pt q = tp(Pt{ux, uy});
          if (!fin(q.x) || !fin(q.y)) { pen = false; continue; }
          // points closer than 0.05bp (0.02mm) to the last one written cannot be seen: drop them
          if (pen && std::fabs(q.x - lx) < 0.05 && std::fabs(q.y - ly) < 0.05) { px = q.x; py = q.y; pend = true; continue; }
          if (pen) P.l(q.x, q.y); else P.m(q.x, q.y);
          pen = true;
          pend = false;
          lx = q.x; ly = q.y;
        }
        if (pen && pend) P.l(px, py);  // keep the true end of the curve
        if (P.t.empty()) return false;
        if (s.k == SK_PLOT && exFlag(s.opt, X_AREA)) {
          Pt e1 = tp(Pt{b, 0}), e2 = tp(Pt{a, 0});
          P.l(e1.x, e1.y); P.l(e2.x, e2.y); P.z();
        }
        (void)st;
        return true;
      }
      default: return false;
    }
  }

  // ------------------------------------------------------------- execution
  void execBody(const std::vector<Stmt>& b) {
    if (++runNest_ > 100) rerr("blocks nested too deeply");
    for (const Stmt& c : b) { exec(c); if (ctl_) break; }
    runNest_--;
  }
  void addLabel(Pt bp, const std::string& text, const Style& st, int fx, int fy, double dx, double dy,
                const std::string& font, double rot) {
    if (!fin(bp.x) || !fin(bp.y)) { skipped_++; return; }
    if (drapeOn_) { drapeLabel(bp, text, st, fx, fy, dx, dy, font, rot); return; }
    Label L;
    L.x = bp.x + dx; L.y = bp.y + dy; L.fx = fx; L.fy = fy; L.text = text; L.font = font; L.rot = rot;
    if (st.colorSet) L.color = rgbStr(st.stroke);
    labels_.push_back(std::move(L));
    bb(bp.x, bp.y, 0);
  }
  static bool analysisSkippable(int k) {
    switch (k) {
      case SK_LINE: case SK_POLY: case SK_SPLINE: case SK_ARC: case SK_BEZIER: case SK_PLOT: case SK_PARAM: case SK_GRID:
      case SK_AXES: case SK_TEXT: case SK_PICTURE: case SK_ALT: case SK_IMAGE: case SK_SURFACE: case SK_MESH: case SK_SOLID: case SK_PARAM3: case SK_AXES3: case SK_DRAPE: case SK_COLORBAR: return true;
      default: return false;
    }
  }
  void exec(const Stmt& s) {
    tickWork(1);
    curLine_ = s.line;
    if (!drapeOn_ && sceneBusy() && !keepsScene(s)) flushScene();  // 3D objects keep their place among 2D statements
    if (analysis_ && !usesRand_ && analysisSkippable(s.k)) return;
    if ((s.k == SK_LINE || s.k == SK_POLY || s.k == SK_SPLINE || s.k == SK_DOT || s.k == SK_TEXT) && !s.hasNodes && ptsHave3(s.pts)) { exec3dShape(s); return; }
    switch (s.k) {
      case SK_NOP: break;
      case SK_LINE: case SK_POLY: case SK_SPLINE: case SK_RECT: case SK_CIRCLE: case SK_ELLIPSE: case SK_ARC:
      case SK_BEZIER: case SK_NGON: case SK_STAR: case SK_PLOT: case SK_PARAM: {
        if (s.k == SK_LINE && s.hasNodes) { execConnector(s); break; }
        Style st = cur_;
        applyOpts(st, s.opt);
        if (buildPath(s, path_, st)) {
          if (s.k == SK_RECT || s.k == SK_CIRCLE || s.k == SK_ELLIPSE || s.k == SK_NGON || s.k == SK_STAR) paintShape(path_, st);
          else paint(path_, st);
        }
        break;
      }
      case SK_DOT: {
        evalPts(s.pts, pts_);
        Style st = cur_;
        applyOpts(st, s.opt);
        double r = exNum(s.opt, X_R, 1.8);
        if (!(r > 0) || !fin(r)) break;
        Style d;
        d.fillOn = true;
        d.fill = st.fillOn ? st.fill : st.stroke;
        d.strokeOn = false;
        d.fa = st.fa;
        std::vector<Pt> dots = pts_;
        for (const Pt& q : dots) {
          path_.clear();
          circleBp(path_, tp(q), r * 0.99626);
          paintShape(path_, d);
        }
        break;
      }
      case SK_LETSTR: case SK_LETSTRARR: case SK_LETPT: case SK_PRINT: case SK_WHILE: case SK_BREAK: case SK_CONTINUE:
      case SK_BLOCK: case SK_SEED: execLang(s); break;
      case SK_CALL: case SK_RETURN: case SK_SETELEM: case SK_PUSH: execLang2(s); break;
      case SK_NODE: execNode(s); break;
      case SK_CHART: execChart(s); break;
      case SK_LAYOUT: execLayout(s); break;
      case SK_SERIES: execSeries(s); break;
      case SK_IMAGE: execImage(s); break;
      case SK_CAMERA: case SK_LIGHT: case SK_SURFACE: case SK_MESH: case SK_SOLID: case SK_PARAM3: case SK_AXES3:
      case SK_DRAPE: case SK_AMBIENT: case SK_FOG: case SK_SHADOWS: case SK_COLORBAR: exec3d(s); break;
      case SK_TEXT: {
        evalPts(s.pts, pts_);
        if (pts_.empty()) break;
        Style st = cur_;
        applyOpts(st, s.opt);
        bool up = exFlag(s.opt, X_ABOVE), dn = exFlag(s.opt, X_BELOW), lf = exFlag(s.opt, X_LEFT), rt = exFlag(s.opt, X_RIGHT);
        double gap = exNum(s.opt, X_DIST, 2);
        std::string font;
        exStr(s.opt, X_FONT, font);
        double rot = exNum(s.opt, X_ROT, 0) + std::atan2(M_.b, M_.a) * 180 / M_PI;
        addLabel(tp(pts_[0]), evalTemplate(s.tmpl), st, lf ? 100 : (rt ? 0 : 50), up ? 0 : (dn ? 100 : 50),
                 (rt ? gap : 0) - (lf ? gap : 0), (up ? gap : 0) - (dn ? gap : 0), font, rot);
        if (exFlag(s.opt, X_WIDTH)) { double w = exNum(s.opt, X_WIDTH, 0) * S_; if (fin(w) && w > 0) labels_.back().width = w; }
        break;
      }
      case SK_PICTURE: {
        evalPts(s.pts, pts_);
        if (pts_.empty()) break;
        double w = eval(s.num[0]) * S_, h = s.num.size() > 1 ? eval(s.num[1]) * S_ : 0;
        if (!(w > 0) || !fin(w) || w > 16000 || !fin(h) || h < 0 || h > 16000) rerr("picture: the width and height must be positive and below 16000bp");
        std::string file = evalTemplate(s.tmpl), alt;
        exStr(s.opt, X_ALT, alt);
        for (char& c : alt) if (c == '|' || (unsigned char)c < 32) c = ' ';
        for (char c : file) if ((unsigned char)c < 32) rerr("picture: bad file name");
        bool up = exFlag(s.opt, X_ABOVE), dn = exFlag(s.opt, X_BELOW), lf = exFlag(s.opt, X_LEFT), rt = exFlag(s.opt, X_RIGHT);
        double gap = exNum(s.opt, X_DIST, 0);
        double rot = exNum(s.opt, X_ROT, 0) + std::atan2(M_.b, M_.a) * 180 / M_PI;
        char head[96];
        snprintf(head, sizeof head, "\x01P%.4f|%.4f|", w, h);
        addLabel(tp(pts_[0]), std::string(head) + alt + "|" + file, cur_, lf ? 100 : (rt ? 0 : 50), up ? 0 : (dn ? 100 : 50),
                 (rt ? gap : 0) - (lf ? gap : 0), (up ? gap : 0) - (dn ? gap : 0), "", rot);
        labels_.back().color.clear();
        bb(tp(pts_[0]).x - w / 2, tp(pts_[0]).y - (h > 0 ? h : w) / 2, 0);
        bb(tp(pts_[0]).x + w / 2, tp(pts_[0]).y + (h > 0 ? h : w) / 2, 0);
        break;
      }
      case SK_ALT: {
        Label L;
        L.text = std::string("\x01") + "A" + evalTemplate(s.tmpl);
        labels_.push_back(std::move(L));
        break;
      }
      case SK_GRID: {
        double x0 = eval(s.num[0]), y0 = eval(s.num[1]), x1 = eval(s.num[2]), y1 = eval(s.num[3]);
        Style g;
        g.stroke = Color{0.8, 0.8, 0.8};
        g.lw = 0.3;
        applyOpts(g, s.opt);
        double st = exNum(s.opt, X_STEP, 1), sx = exNum(s.opt, X_STEPX, st), sy = exNum(s.opt, X_STEPY, st);
        if (!fin(x0) || !fin(y0) || !fin(x1) || !fin(y1)) break;
        if (!(sx > 0) || !(sy > 0)) rerr("grid step must be positive");
        if (!(tickCount(x0, x1, sx) + tickCount(y0, y1, sy) <= 1e6)) rerr("grid has too many lines");
        path_.clear();
        long i0 = safeLong(std::ceil(x0 / sx - 1e-9), -2000000000L, 2000000000L), i1 = safeLong(std::floor(x1 / sx + 1e-9), -2000000000L, 2000000000L);
        for (long i = i0; i <= i1; i++) { Pt a = tp(Pt{(double)i * sx, y0}), b = tp(Pt{(double)i * sx, y1}); path_.m(a.x, a.y); path_.l(b.x, b.y); }
        long j0 = safeLong(std::ceil(y0 / sy - 1e-9), -2000000000L, 2000000000L), j1 = safeLong(std::floor(y1 / sy + 1e-9), -2000000000L, 2000000000L);
        for (long j = j0; j <= j1; j++) { Pt a = tp(Pt{x0, (double)j * sy}), b = tp(Pt{x1, (double)j * sy}); path_.m(a.x, a.y); path_.l(b.x, b.y); }
        paint(path_, g);
        break;
      }
      case SK_AXES: {
        double x0 = eval(s.num[0]), y0 = eval(s.num[1]), x1 = eval(s.num[2]), y1 = eval(s.num[3]);
        Style st = cur_;
        applyOpts(st, s.opt);
        double step = exNum(s.opt, X_STEP, 1);
        bool nolab = exFlag(s.opt, X_NOLABELS);
        if (!fin(x0) || !fin(y0) || !fin(x1) || !fin(y1)) break;
        if (!(step > 0)) rerr("axes step must be positive");
        if (!(tickCount(x0, x1, step) + tickCount(y0, y1, step) <= 1e5)) rerr("axes have too many ticks");
        double ox = (x0 <= 0 && 0 <= x1) ? 0 : x0, oy = (y0 <= 0 && 0 <= y1) ? 0 : y0;
        Style ax = st;
        ax.arrows = 2;
        path_.clear();
        { Pt a = tp(Pt{x0, oy}), b = tp(Pt{x1, oy}); path_.m(a.x, a.y); path_.l(b.x, b.y); }
        paint(path_, ax);
        path_.clear();
        { Pt a = tp(Pt{ox, y0}), b = tp(Pt{ox, y1}); path_.m(a.x, a.y); path_.l(b.x, b.y); }
        paint(path_, ax);
        Style tk = st;
        tk.arrows = 0;
        path_.clear();
        char buf[48];
        long i0 = safeLong(std::ceil(x0 / step - 1e-9), -2000000000L, 2000000000L), i1 = safeLong(std::floor(x1 / step + 1e-9), -2000000000L, 2000000000L);
        for (long i = i0; i <= i1; i++) {
          double v = (double)i * step;
          if (std::fabs(v - ox) < 1e-9) continue;
          Pt b = tp(Pt{v, oy});
          path_.m(b.x, b.y - 2.5); path_.l(b.x, b.y + 2.5);
          if (!nolab) { snprintf(buf, sizeof buf, "$%g$", v == 0 ? 0.0 : v); addLabel(b, buf, st, 50, 100, 0, -3, "", 0); }
        }
        long j0 = safeLong(std::ceil(y0 / step - 1e-9), -2000000000L, 2000000000L), j1 = safeLong(std::floor(y1 / step + 1e-9), -2000000000L, 2000000000L);
        for (long j = j0; j <= j1; j++) {
          double v = (double)j * step;
          if (std::fabs(v - oy) < 1e-9) continue;
          Pt b = tp(Pt{ox, v});
          path_.m(b.x - 2.5, b.y); path_.l(b.x + 2.5, b.y);
          if (!nolab) { snprintf(buf, sizeof buf, "$%g$", v == 0 ? 0.0 : v); addLabel(b, buf, st, 100, 50, -3, 0, "", 0); }
        }
        paint(path_, tk);
        break;
      }
      case SK_LET: vars_[(size_t)s.slot] = eval(s.num[0]); break;
      case SK_LETARR: {
        Arr tmp;
        tmp.arity = arrs_[(size_t)s.arr].arity;
        buildArr(*s.spec, tmp);
        arrs_[(size_t)s.arr].d = std::move(tmp.d);
        arrs_[(size_t)s.arr].cols = tmp.cols;
        break;
      }
      case SK_SET: applyOpts(cur_, s.opt); break;
      case SK_WITH: {
        Style saved = cur_;
        applyOpts(cur_, s.opt);
        execBody(s.body);
        cur_ = saved;
        break;
      }
      case SK_UNIT: {
        double v = eval(s.num[0]) * s.num[1].cval;
        if (!fin(v) || v <= 0 || v > 1e5) rerr("bad unit size");
        S_ = v;
        M_ = Mat{S_, 0, 0, S_, 0, 0};
        break;
      }
      case SK_SIZE: case SK_VIEW: {
        double x0 = 0, y0 = 0, x1, y1;
        if (s.k == SK_SIZE) { x1 = eval(s.num[0]); y1 = eval(s.num[1]); }
        else { x0 = eval(s.num[0]); y0 = eval(s.num[1]); x1 = eval(s.num[2]); y1 = eval(s.num[3]); }
        if (!fin(x0) || !fin(y0) || !fin(x1) || !fin(y1)) rerr("size/view needs finite numbers");
        haveView_ = true;
        clipView_ = s.k == SK_VIEW;
        vx0_ = x0 * S_; vy0_ = y0 * S_; vx1_ = x1 * S_; vy1_ = y1 * S_;
        break;
      }
      case SK_MARGIN: { double v = eval(s.num[0]); margin_ = fin(v) ? std::max(0.0, v) * S_ : 0; break; }
      case SK_PREC: prec_ = eval(s.num[0]) >= 3 ? 3 : 2; break;
      case SK_REPEAT: {
        double a = eval(s.num[0]), b = eval(s.num[1]), st = s.num.size() > 2 ? eval(s.num[2]) : 1;
        if (!fin(a) || !fin(b) || !fin(st)) rerr("repeat range is not a number");
        if (st == 0) rerr("step must not be 0");
        double nn = std::floor((b - a) / st + 1e-9) + 1;
        if (nn < 1) break;
        if (nn > 5e7) rerr("too many iterations");
        long n = (long)nn;
        for (long k = 0; k < n; k++) {
          vars_[(size_t)s.slot] = a + (double)k * st;
          execBody(s.body);
          if (ctl_ == 3) break;
          if (ctl_ == 1) { ctl_ = 0; break; }
          if (ctl_ == 2) ctl_ = 0;
        }
        break;
      }
      case SK_FOREACH: {
        size_t n = arrLen(arrs_[(size_t)s.arr]);
        for (size_t i = 0; i < n && i < arrLen(arrs_[(size_t)s.arr]); i++) {
          const Arr& A = arrs_[(size_t)s.arr];
          if (A.arity == 1) vars_[(size_t)s.slot] = A.d[i];
          else {
            Arr& al = arrs_[(size_t)s.slot];
            size_t ar = (size_t)A.arity;
            double v3[3] = {0, 0, 0};
            for (size_t q = 0; q < ar && q < 3; q++) v3[q] = A.d[ar * i + q];
            al.d.resize(ar);
            for (size_t q = 0; q < ar && q < 3; q++) al.d[q] = v3[q];
          }
          execBody(s.body);
          if (ctl_ == 3) break;
          if (ctl_ == 1) { ctl_ = 0; break; }
          if (ctl_ == 2) ctl_ = 0;
        }
        break;
      }
      case SK_IF:
        if (truthy(eval(s.cond))) execBody(s.body); else if (!s.body2.empty()) execBody(s.body2);
        break;
      case SK_MOVE: case SK_TURN: case SK_ZOOM: {
        Mat saved = M_, Tm;
        if (s.k == SK_MOVE) {
          evalPts(s.pts, pts_);
          if (pts_.empty()) break;
          Tm = Mat{1, 0, 0, 1, pts_[0].x, pts_[0].y};
        } else if (s.k == SK_TURN) {
          double a = eval(s.num[0]) * M_PI / 180;
          Pt c{0, 0};
          if (!s.pts.empty()) { evalPts(s.pts, pts_); if (!pts_.empty()) c = pts_[0]; }
          Mat rot{std::cos(a), std::sin(a), -std::sin(a), std::cos(a), 0, 0};
          Tm = mmul(mmul(Mat{1, 0, 0, 1, c.x, c.y}, rot), Mat{1, 0, 0, 1, -c.x, -c.y});
        } else {
          double sx = eval(s.num[0]), sy = s.num.size() > 1 ? eval(s.num[1]) : sx;
          Pt c{0, 0};
          if (!s.pts.empty()) { evalPts(s.pts, pts_); if (!pts_.empty()) c = pts_[0]; }
          Mat sc{sx, 0, 0, sy, 0, 0};
          Tm = mmul(mmul(Mat{1, 0, 0, 1, c.x, c.y}, sc), Mat{1, 0, 0, 1, -c.x, -c.y});
        }
        for (double v : {Tm.a, Tm.b, Tm.c, Tm.d, Tm.e, Tm.f}) if (!fin(v)) rerr("transform is not a finite number");
        M_ = mmul(saved, Tm);
        execBody(s.body);
        M_ = saved;
        break;
      }
      case SK_CLIP: {
        Style st;
        Path P;
        if (!buildPath(s.sub[0], P, st)) break;
        for (double v : P.x) if (!fin(v) || std::fabs(v) > 1e7) { skipped_++; return; }
        flushBatch();
        body_ += "q\n";
        gsStack_.push_back(gs_);
        emitPath(P, body_);
        body_ += "W n\n";
        bool sOn = clipOn_;
        double s0 = cx0_, s1 = cy0_, s2 = cx1_, s3 = cy1_;
        double x0, y0, x1, y1;
        pathBox(P, x0, y0, x1, y1);
        if (clipOn_) { x0 = std::max(x0, cx0_); y0 = std::max(y0, cy0_); x1 = std::min(x1, cx1_); y1 = std::min(y1, cy1_); }
        clipOn_ = true;
        cx0_ = x0; cy0_ = y0; cx1_ = std::max(x0, x1); cy1_ = std::max(y0, y1);
        execBody(s.body);
        flushBatch();
        body_ += "Q\n";
        if (!gsStack_.empty()) { gs_ = gsStack_.back(); gsStack_.pop_back(); }
        clipOn_ = sOn; cx0_ = s0; cy0_ = s1; cx1_ = s2; cy1_ = s3;
        break;
      }
    }
  }

#include "lang.inc"
#include "lang2.inc"
#include "batch.inc"
#include "nodes.inc"
#include "forms.inc"
#include "charts.inc"
#include "raster.inc"
#include "plots2.inc"
#include "stdlib.inc"
#include "graph.inc"
#include "solid3d.inc"
#include "scene3.inc"
#include "render3.inc"
#include "drape.inc"

  Result finish() {
    flushBatch();
    Result r;
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (haveView_) { x0 = vx0_; y0 = vy0_; x1 = vx1_; y1 = vy1_; }
    else if (bbv_) { x0 = bx0_ - margin_; y0 = by0_ - margin_; x1 = bx1_ + margin_; y1 = by1_ + margin_; }
    if (x1 < x0) std::swap(x0, x1);
    if (y1 < y0) std::swap(y0, y1);
    r.w = x1 - x0;
    r.h = y1 - y0;
    r.autoBox = !haveView_;
    std::string o;
    o.reserve(body_.size() + 160);
    o += "q 1 0 0 1 ";
    nm(o, -x0); o += ' '; nm(o, -y0); o += " cm\n";
    if (clipView_) {
      nm(o, x0); o += ' '; nm(o, y0); o += ' '; nm(o, r.w); o += ' '; nm(o, r.h); o += " re W n\n";
    }
    o += body_;
    o += "Q\n";
    r.ops = std::move(o);
    for (Label& l : labels_) { l.x -= x0; l.y -= y0; }
    r.labels = std::move(labels_);
    r.res = std::move(res_);
    r.meas = std::move(meas_);
    r.needMeasure = needMeasure_;
    r.print = std::move(print_);
    for (const std::string& d : deps_) r.deps.push_back(d);
    if (skipped_ > 0) r.warn += std::to_string(skipped_) + " shape(s) skipped: invalid (NaN/infinite) coordinates. ";
    if (r.w > 16000 || r.h > 16000) r.warn += "picture is larger than 16000bp; use size/view. ";
    return r;
  }
};

// The engine runs on a thread with a large stack: LuaTeX gives libraries a small one, and recursive
// procedures need room. If the thread cannot be created the work runs in place with the small budget.
struct BigStackJob { std::function<void()> fn; };
#ifdef _WIN32
static DWORD WINAPI bigStackMain(LPVOID q) { static_cast<BigStackJob*>(q)->fn(); return 0; }
static bool runOnBigStack(const std::function<void()>& fn) {
  BigStackJob job{fn};
  HANDLE h = CreateThread(nullptr, (SIZE_T)256 << 20, bigStackMain, &job, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
  if (!h) return false;
  WaitForSingleObject(h, INFINITE);
  CloseHandle(h);
  return true;
}
#else
static void* bigStackMain(void* q) { static_cast<BigStackJob*>(q)->fn(); return nullptr; }
static bool runOnBigStack(const std::function<void()>& fn) {
  BigStackJob job{fn};
  pthread_attr_t at;
  if (pthread_attr_init(&at) != 0) return false;
  bool ok = false;
  pthread_t th;
  if (pthread_attr_setstacksize(&at, (size_t)256 << 20) == 0 && pthread_create(&th, &at, bigStackMain, &job) == 0) {
    pthread_join(th, nullptr);
    ok = true;
  }
  pthread_attr_destroy(&at);
  return ok;
}
#endif

static bool renderImpl(const Request& rq, Result& out, Error& err);
bool render(const Request& rq, Result& out, Error& err) {
  bool ok = false, ran = false;
  size_t saved = g_stackBudget;
  ran = runOnBigStack([&]() {
    g_stackBudget = (size_t)200 << 20;
    ok = renderImpl(rq, out, err);
  });
  g_stackBudget = saved;
  if (!ran) ok = renderImpl(rq, out, err);
  return ok;
}
static bool renderImpl(const Request& rq, Result& out, Error& err) {
  std::unique_ptr<Engine> eng;
  try {
    eng.reset(new Engine(rq));
    out = eng->run();
    return true;
  } catch (const Error& e) {
    err = e;
    err.file = eng ? eng->fileName(e.line >> FILE_SHIFT) : std::string();
    err.line = e.line & LINE_MASK;
  } catch (const std::bad_alloc&) {
    err = Error{"out of memory", 0};
  } catch (const std::exception& e) {
    err = Error{e.what(), 0};
  } catch (...) {
    err = Error{"internal error", 0};
  }
  return false;
}

// Request wire format (Lua -> engine; also used by the command-line program):
//   TPQ1 nvars nfiles nsizes flags srclen \n
//   per variable:  kind namelen vallen \n name val \n          (kind n = number, s = text)
//   per file:      namelen datalen \n name data \n
//   per size:      w h d \n
//   source bytes
static bool parseRequest(const std::string& in, Request& rq, std::string& why) {
  size_t pos = 0;
  auto line = [&](std::string& l) {
    size_t e = in.find('\n', pos);
    if (e == std::string::npos) return false;
    l = in.substr(pos, e - pos);
    pos = e + 1;
    return true;
  };
  std::string l;
  if (!line(l) || l.compare(0, 4, "TPQ1") != 0) { why = "bad request"; return false; }
  unsigned long long nv = 0, nf = 0, ns = 0, fl = 0, sl = 0;
  if (sscanf(l.c_str() + 4, "%llu %llu %llu %llu %llu", &nv, &nf, &ns, &fl, &sl) != 5) { why = "bad request header"; return false; }
  rq.noForms = (fl & 1) != 0;
  rq.haveSizes = (fl & 2) != 0;
  for (unsigned long long i = 0; i < nv; i++) {
    if (!line(l)) { why = "bad request (variables)"; return false; }
    char kind = 0;
    unsigned long long a = 0, b = 0;
    if (sscanf(l.c_str(), "%c %llu %llu", &kind, &a, &b) != 3 || pos + a + b + 1 > in.size()) { why = "bad request (variable)"; return false; }
    Request::Var v;
    v.name = in.substr(pos, a);
    v.val = in.substr(pos + a, b);
    v.num = kind == 'n';
    pos += a + b + 1;
    rq.vars.push_back(std::move(v));
  }
  for (unsigned long long i = 0; i < nf; i++) {
    if (!line(l)) { why = "bad request (files)"; return false; }
    unsigned long long a = 0, b = 0;
    if (sscanf(l.c_str(), "%llu %llu", &a, &b) != 2 || pos + a + b + 1 > in.size()) { why = "bad request (file)"; return false; }
    rq.files[in.substr(pos, a)] = in.substr(pos + a, b);
    pos += a + b + 1;
  }
  for (unsigned long long i = 0; i < ns; i++) {
    if (!line(l)) { why = "bad request (sizes)"; return false; }
    std::array<double, 3> z{0, 0, 0};
    if (sscanf(l.c_str(), "%lf %lf %lf", &z[0], &z[1], &z[2]) != 3) { why = "bad request (size)"; return false; }
    rq.sizes.push_back(z);
  }
  if (pos + sl > in.size()) { why = "bad request (source)"; return false; }
  rq.src = in.substr(pos, sl);
  return true;
}

// Answer wire format:
//   TP3 w h auto nlabels oplen nres warnlen nmeas ndeps printlen needmeasure \n
//   ops \n  warn \n  print \n
//   per label:    x y fx fy rot width meas lc lf lt \n  colour font text \n
//   per resource: kind namelen gidlen bodylen \n name gid body \n
//   per measured: fontlen textlen width \n font text \n
//   per file:     namelen \n name \n
// An error is  "ERR line message"  or  "ERR line file: message"; a missing file is "NEED name".
static std::string serialize(const Result& r) {
  std::string o;
  o.reserve(r.ops.size() + 256);
  char b[320];
  snprintf(b, sizeof b, "TP3 %.3f %.3f %d %llu %llu %llu %llu %llu %llu %llu %d\n", r.w, r.h, r.autoBox ? 1 : 0,
           (unsigned long long)r.labels.size(), (unsigned long long)r.ops.size(), (unsigned long long)r.res.size(),
           (unsigned long long)r.warn.size(), (unsigned long long)r.meas.size(), (unsigned long long)r.deps.size(),
           (unsigned long long)r.print.size(), r.needMeasure ? 1 : 0);
  o += b;
  o += r.ops;
  o += '\n';
  o += r.warn;
  o += '\n';
  o += r.print;
  o += '\n';
  for (const Label& l : r.labels) {
    snprintf(b, sizeof b, "%.3f %.3f %d %d %.3f %.3f %d %llu %llu %llu %d %.6f %.6f %.6f %.6f\n", l.x, l.y, l.fx, l.fy, l.rot, l.width, l.meas,
             (unsigned long long)l.color.size(), (unsigned long long)l.font.size(), (unsigned long long)l.text.size(),
             l.hasM ? 1 : 0, l.m[0], l.m[1], l.m[2], l.m[3]);
    o += b;
    o += l.color;
    o += l.font;
    o += l.text;
    o += '\n';
  }
  for (const Res& s : r.res) {
    snprintf(b, sizeof b, "%c %llu %llu %llu\n", s.kind, (unsigned long long)s.name.size(), (unsigned long long)s.gid.size(),
             (unsigned long long)s.body.size());
    o += b;
    o += s.name;
    o += s.gid;
    o += s.body;
    o += '\n';
  }
  for (const Meas& m : r.meas) {
    snprintf(b, sizeof b, "%llu %llu %.3f\n", (unsigned long long)m.font.size(), (unsigned long long)m.text.size(), m.width);
    o += b;
    o += m.font;
    o += m.text;
    o += '\n';
  }
  for (const std::string& d : r.deps) {
    o += std::to_string(d.size());
    o += '\n';
    o += d;
    o += '\n';
  }
  return o;
}
static std::string serializeError(const Error& e) {
  if (!e.need.empty()) return "NEED " + e.need + "\n";
  std::string m = e.msg;
  for (char& c : m) if (c == '\n') c = ' ';
  return "ERR " + std::to_string(e.line) + " " + (e.file.empty() ? std::string() : e.file + ": ") + m + "\n";
}
// request bytes -> answer bytes (used by the program and by the Lua module)
static std::string renderRequest(const std::string& in) {
  Request rq;
  std::string why;
  if (!parseRequest(in, rq, why)) return "ERR 0 " + why + "\n";
  Result r;
  Error e{"", 0};
  if (!render(rq, r, e)) return serializeError(e);
  return serialize(r);
}

}  // namespace fd

// ======================================================================= CLI
//   tikzpp in.txt out.txt [repeat]       in.txt is a request (TPQ1 ...) or, if it does not start with TPQ1,
//                                        plain drawing source; include/csv files are read from the same folder
#ifdef FD_CLI
#include <chrono>
int main(int argc, char** argv) {
  if (argc == 2 && !strcmp(argv[1], "--version")) { printf("tikzpp %s\n", FD_VERSION); return 0; }
  if (argc < 3) { fprintf(stderr, "usage: tikzpp in.txt out.txt [repeat]\n"); return 2; }
  FILE* f = fopen(argv[1], "rb");
  if (!f) { fprintf(stderr, "tikzpp: cannot open %s\n", argv[1]); return 2; }
  std::string in;
  char buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) in.append(buf, n);
  fclose(f);
  int rep = argc > 3 ? std::max(1, atoi(argv[3])) : 1;
  std::string out;
  auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < rep; i++) {
    if (in.compare(0, 4, "TPQ1") == 0) out = fd::renderRequest(in);
    else {
      fd::Request rq;
      rq.src = in;
      std::string a = argv[1];
      size_t sl = a.find_last_of("/\\");
      rq.root = sl == std::string::npos ? "." : a.substr(0, sl);
      fd::Result r;
      fd::Error e{"", 0};
      out = fd::render(rq, r, e) ? fd::serialize(r) : fd::serializeError(e);
    }
  }
  double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  FILE* g = fopen(argv[2], "wb");
  if (!g) { fprintf(stderr, "tikzpp: cannot write %s\n", argv[2]); return 2; }
  fwrite(out.data(), 1, out.size(), g);
  fclose(g);
  if (rep > 1) fprintf(stderr, "%d runs, %.3f ms per run\n", rep, ms / rep);
  return 0;
}
#endif

// ================================================================ Lua module
// The Lua C API is looked up at load time instead of linked, so one DLL works
// with any LuaTeX build that exports the API. If it does not, luaopen_ returns
// nothing and tikzpp.lua falls back to the program.
#ifdef FD_MODULE
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#define FD_EXPORT extern "C" __declspec(dllexport)
#else
#include <dlfcn.h>
#define FD_EXPORT extern "C" __attribute__((visibility("default")))
#endif

struct lua_State;
typedef int (*lua_CFunction)(lua_State*);
static struct {
  void (*createtable)(lua_State*, int, int);
  const char* (*pushlstring)(lua_State*, const char*, size_t);
  void (*pushnil)(lua_State*);
  void (*pushcclosure)(lua_State*, lua_CFunction, int);
  void (*setfield)(lua_State*, int, const char*);
  const char* (*checklstring)(lua_State*, int, size_t*);
} A;

static void* findSym(const char* name) {
#ifdef _WIN32
  HMODULE mods[1024];
  DWORD need = 0;
  if (EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &need)) {
    size_t n = std::min<size_t>(need / sizeof(HMODULE), 1024);
    for (size_t i = 0; i < n; i++) {
      void* f = (void*)GetProcAddress(mods[i], name);
      if (f) return f;
    }
  }
  return nullptr;
#else
  return dlsym(RTLD_DEFAULT, name);
#endif
}
#define FD_BIND(field, sym) \
  if (!(*(void**)&A.field = findSym(sym))) return false;
static bool bindLua() {
  FD_BIND(createtable, "lua_createtable")
  FD_BIND(pushlstring, "lua_pushlstring")
  FD_BIND(pushnil, "lua_pushnil")
  FD_BIND(pushcclosure, "lua_pushcclosure")
  FD_BIND(setfield, "lua_setfield")
  FD_BIND(checklstring, "luaL_checklstring")
  return true;
}
// render(request) -> answer string
static int l_render(lua_State* L) {
  size_t len = 0;
  const char* s = A.checklstring(L, 1, &len);
  std::string out = fd::renderRequest(std::string(s, len));
  A.pushlstring(L, out.data(), out.size());
  return 1;
}
FD_EXPORT int luaopen_tikzpp_core(lua_State* L) {
  if (!bindLua()) return 0;
  A.createtable(L, 0, 2);
  A.pushcclosure(L, l_render, 0);
  A.setfield(L, -2, "render");
  A.pushlstring(L, FD_VERSION, strlen(FD_VERSION));
  A.setfield(L, -2, "version");
  return 1;
}
#endif
