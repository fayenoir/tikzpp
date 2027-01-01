// charts.inc - data plots, included inside class Engine.
//
//   chart (0,0) 8 5 xlabel="t" ylabel="v" title="Signal" grid {
//     series xs ys label="data" mark="o"
//     fn sin(x) from 0 to 6.28 label="sin"        scatter xs ys zs cmap=viridis
//     bars vals cats=names                        hist samples bins=20
//     area xs ys   errbars xs ys es   hline 0   vline 3   note (2,1) "peak"
//   }
//
// (0,0) is the lower-left corner of the plot area, 8 x 5 its size in drawing units.
// Limits, ticks, number formats and the legend are automatic; xlog / ylog give
// logarithmic axes. Data can come from arrays or csv("file.csv", "column").

  struct Series {
    std::string type;  // series scatter area bars hist fn errbars hline vline note
    std::vector<double> x, y, z, e;
    Style st;
    std::string label, mark, text, font;
    double msize = 2.2, val = 0, nx = 0, ny = 0, barw = 0.8;
    int cmap = -1;
    bool smooth = false, colorSet = false, hasZ = false, above = false, below = false, left = false, right = false;
    bool cmapRev = false, y2 = false;  // y2: plotted against the right-hand axis
    double vmin = NAN, vmax = NAN;
    int group = 0;              // bar group
    int cidx = 0;               // index into the colour palette
    std::vector<double> edges;  // hist bin edges
    std::vector<double> dx, dy; // vector components / box statistics
    std::string imgName;        // heatmap image resource
    double cbLo = 0, cbHi = 0;  // colour range (colour bar)
  };
  struct SerData {
    std::vector<std::shared_ptr<ArrSpec>> data;
    Code a, b, f;
    int slot = -1;
    PtItem pt;
    Template txt;
    Code f2, g;                 // second formulas (vector fields, between), right-hand side of implicit
    int slot2 = -1, slot3 = -1; // more variable slots (y, x/y of ode2)
    bool hasRhs = false;
    std::shared_ptr<ArrSpec> lev;  // contour levels
    int heatArr = -1;
  };
  struct ChartCtx {
    std::vector<Series> series;
    int nBars = 0;
    int colorCount = 0, lastCidx = 0;
    bool hasXlim = false, hasYlim = false, consumed = false;
    double xlim0 = 0, xlim1 = 1, ylim0 = 0, ylim1 = 1;
  };
  ChartCtx* chartCur_ = nullptr;
  int chartDepth_ = 0;

  struct LayoutSt { bool set = false; int rows = 1, cols = 1; Pt o{0, 0}; double W = 1, H = 1, gx = 1.6, gy = 1.4; } layout_;
  void resetCharts() { chartCur_ = nullptr; layout_ = LayoutSt(); }
  void execLayout(const Stmt& s) {
    double r = eval(s.num[0]), c = eval(s.num[1]), W = eval(s.num[2]), H = eval(s.num[3]);
    if (!fin(r) || !fin(c) || r < 1 || c < 1 || r > 50 || c > 50 || r != std::floor(r) || c != std::floor(c)) rerr("layout needs whole numbers of rows and columns (1 to 50): layout 2 3 (0,0) 14 8");
    if (!fin(W) || !fin(H) || W <= 0 || H <= 0) rerr("layout needs a positive width and height");
    evalPts(s.pts, pts_);
    if (pts_.empty()) return;
    LayoutSt L;
    L.set = true; L.rows = (int)r; L.cols = (int)c; L.o = pts_[0]; L.W = W; L.H = H;
    L.gx = exNum(s.opt, X_GAPX, 1.6); L.gy = exNum(s.opt, X_GAPY, 1.4);
    if (!(L.gx >= 0 && L.gy >= 0) || L.gx * (L.cols - 1) >= W || L.gy * (L.rows - 1) >= H) rerr("layout: the gaps leave no room for the cells");
    layout_ = L;
  }
  static bool isSeriesCmd(const std::string& c) {
    return c == "series" || c == "scatter" || c == "bars" || c == "hist" || c == "area" || c == "fn" || c == "errbars" ||
           c == "hline" || c == "vline" || c == "note" || isExtSeries(c);
  }

  // ------------------------------------------------------------- parsing
  bool atDataArg() const {
    const Tok& t = pk();
    if (t.t == T_PUNCT) return t.c == '[';
    if (t.t != T_ID) return false;
    if (pk1().t == T_PUNCT && pk1().c == '=') return false;
    if ((t.s == "csv" || t.s == "linspace" || t.s == "range") && pk1().t == T_PUNCT && pk1().c == '(') return true;
    auto it = syms_.find(t.s);
    return it != syms_.end() && it->second.arr && !(pk1().t == T_PUNCT && ((pk1().c == '[' && !pk1().sp) || pk1().c == '.'));
  }
  std::shared_ptr<ArrSpec> parseDataArg() {
    if (pk().t == T_ID) {
      auto it = syms_.find(pk().s);
      if (it != syms_.end() && it->second.arr) {
        auto sp = std::make_shared<ArrSpec>();
        sp->kind = 4;
        sp->srcArr = it->second.slot;
        sp->arity = it->second.arity;
        p++;
        return sp;
      }
    }
    auto sp = tryParseArray();
    if (!sp) perr("expected a list of numbers: an array name, [1,2,3] or csv(\"file.csv\", \"column\")");
    return sp;
  }
  void parseChart(Stmt& s) {
    if (chartDepth_ > 0) perr("charts cannot be nested");
    s.k = SK_CHART;
    markEligible();
    hasLoops_ = true;
    if (pk().t == T_ID && pk().s == "cell") {  // chart cell 2 3 {...}: row 2, column 3 of the current layout
      p++;
      s.name = "cell";
      s.num.push_back(expr());
      s.num.push_back(expr());
    } else {
      s.pts.push_back(parsePt());
      s.num.push_back(expr());
      s.num.push_back(expr());
    }
    Mask allow = bit(X_XLABEL) | bit(X_YLABEL) | bit(X_TITLE) | bit(X_XLOG) | bit(X_YLOG) | bit(X_GRIDLINES) | bit(X_LEGENDPOS) |
                 bit(X_NOLEGEND) | bit(X_XLIM) | bit(X_YLIM) | bit(X_XTICKS) | bit(X_YTICKS) | bit(X_STACK) | bit(X_CATS) |
                 bit(X_NOAXES) | bit(X_FONTSIZE) | bit(X_XFMT) | bit(X_YFMT) | bit(X_MINORTICKS) | bit(X_BARW) | bit(X_BOX) | bit(X_COLORBAR) | bit(X_CLABEL) | bit(X_Y2LABEL) | bit(X_Y2LIM) | bit(X_Y2LOG);
    parseOpts(s.opt, allow);
    chartDepth_++;
    try { parseBody(s.body); } catch (...) { chartDepth_--; throw; }
    chartDepth_--;
  }
  void parseSeries(const std::string& cmd, Stmt& s) {
    if (isExtSeries(cmd)) { parseSeriesExt(cmd, s); return; }
    s.k = SK_SERIES;
    s.name = cmd;
    auto d = std::make_shared<SerData>();
    Mask allow = bit(X_LABEL) | bit(X_FONT) | bit(X_Y2);
    if (cmd == "series") allow |= bit(X_MARK) | bit(X_MARKSIZE) | bit(X_SMOOTH);
    else if (cmd == "scatter") allow |= bit(X_MARK) | bit(X_MARKSIZE) | bit(X_CMAP) | bit(X_VMIN) | bit(X_VMAX);
    else if (cmd == "bars") allow |= bit(X_BARW);
    else if (cmd == "hist") allow |= bit(X_BINS) | bit(X_NORM) | bit(X_XLIM);
    else if (cmd == "fn") allow |= bit(X_SAMPLES) | bit(X_MARK) | bit(X_MARKSIZE);
    else if (cmd == "note") allow |= bit(X_ABOVE) | bit(X_BELOW) | bit(X_LEFT) | bit(X_RIGHT);
    if (cmd == "series" || cmd == "scatter" || cmd == "area" || cmd == "bars" || cmd == "hist" || cmd == "errbars") {
      while (atDataArg() && d->data.size() < 3) d->data.push_back(parseDataArg());
      size_t lo = cmd == "errbars" ? 3 : 1;
      if (d->data.size() < lo) perr("'" + cmd + "' needs data: " + cmd + (cmd == "errbars" ? " xs ys errors" : " xs ys") + " (arrays, [1,2,3] or csv(...))");
      if (cmd == "hist" && d->data.size() != 1) perr("'hist' takes one list of values");
      if (cmd == "errbars" && d->data.size() != 3) perr("'errbars' needs xs ys errors");
    } else if (cmd == "fn") {
      Scope sc;
      d->slot = pushVar("x", sc);
      d->f = exprWhole();
      popVar(sc);
      if (!isId("from")) perr("expected 'from' after the formula, e.g. fn sin(x) from 0 to 6");
      p++;
      d->a = exprWhole();
      if (!isId("to")) perr("expected 'to'");
      p++;
      d->b = exprWhole();
    } else if (cmd == "hline" || cmd == "vline") {
      d->a = expr();
    } else if (cmd == "note") {
      d->pt = parsePt();
      d->txt = strTemplate(pk().line);
    }
    parseOpts(s.opt, allow);
    s.ext = d;
  }

  // ------------------------------------------------------------- series collection
  static Color palette(int i) {
    static const unsigned P[] = {0x1f77b4, 0xd95f02, 0x2ca02c, 0xd62728, 0x7b4fa8, 0x8c564b, 0xe377c2, 0x666666, 0xa3a31a, 0x17a2b8};
    unsigned c = P[(size_t)i % 10];
    return Color{((c >> 16) & 255) / 255.0, ((c >> 8) & 255) / 255.0, (c & 255) / 255.0};
  }
  int cmapId(const std::string& name) const {
    bool rev = false;
    return cmapFind(name, rev);
  }
  void execSeries(const Stmt& s) {
    if (!chartCur_) rerr("'" + s.name + "' can only be used inside a chart");
    tickWork(1);
    const SerData& d = *static_cast<const SerData*>(s.ext.get());
    Series S;
    S.type = s.name;
    S.st = cur_;
    applyOpts(S.st, s.opt);
    S.colorSet = S.st.colorSet;
    S.y2 = exFlag(s.opt, X_Y2);
    exStr(s.opt, X_LABEL, S.label);
    exStr(s.opt, X_MARK, S.mark);
    exStr(s.opt, X_FONT, S.font);
    S.msize = exNum(s.opt, X_MARKSIZE, 2.2);
    if (!(S.msize > 0) || !fin(S.msize)) S.msize = 2.2;
    S.smooth = exFlag(s.opt, X_SMOOTH);
    S.barw = exNum(s.opt, X_BARW, -1);
    S.above = exFlag(s.opt, X_ABOVE); S.below = exFlag(s.opt, X_BELOW); S.left = exFlag(s.opt, X_LEFT); S.right = exFlag(s.opt, X_RIGHT);
    {
      std::string cm;
      if (exStr(s.opt, X_CMAP, cm)) {
        bool rev = false;
        S.cmap = cmapFind(cm, rev);
        if (S.cmap < 0) rerr("unknown colour map '" + cm + "' (try viridis, magma, plasma, inferno, turbo; add _r to reverse)");
        S.cmapRev = rev;
      }
    }
    S.vmin = exFlag(s.opt, X_VMIN) ? exNum(s.opt, X_VMIN, 0) : NAN;
    S.vmax = exFlag(s.opt, X_VMAX) ? exNum(s.opt, X_VMAX, 1) : NAN;
    auto arr = [&](size_t i, std::vector<double>& out, int& arity) {
      Arr A;
      A.arity = d.data[i]->arity;
      buildArr(*d.data[i], A);
      arity = A.arity;
      out = std::move(A.d);
    };
    if (S.type == "series" || S.type == "scatter" || S.type == "area" || S.type == "errbars") {
      std::vector<double> a0, a1, a2;
      int ar0 = 1, ar1 = 1, ar2 = 1;
      arr(0, a0, ar0);
      if (ar0 >= 2) {  // one list of points
        for (size_t i = 0; (i + 1) * (size_t)ar0 <= a0.size(); i++) {
          S.x.push_back(a0[i * (size_t)ar0]);
          S.y.push_back(a0[i * (size_t)ar0 + 1]);
        }
        if (d.data.size() > 1) { arr(1, a1, ar1); S.z = a1; S.hasZ = true; }
      } else if (d.data.size() == 1) {
        S.y = a0;
        for (size_t i = 0; i < S.y.size(); i++) S.x.push_back((double)i + 1);
      } else {
        arr(1, a1, ar1);
        S.x = a0; S.y = a1;
        if (d.data.size() > 2) { arr(2, a2, ar2); if (S.type == "errbars") S.e = a2; else { S.z = a2; S.hasZ = true; } }
      }
      size_t n = std::min(S.x.size(), S.y.size());
      S.x.resize(n); S.y.resize(n);
      if (S.type == "errbars") S.e.resize(n, 0);
      if (S.hasZ) S.z.resize(n, 0);
      if (S.hasZ && S.type == "scatter" && S.cmap < 0) { bool rv = false; S.cmap = cmapFind("viridis", rv); S.cmapRev = rv; }  // a third list colours the markers
      tickWork((long long)n);
    } else if (S.type == "bars") {
      std::vector<double> a0, a1;
      int ar0 = 1, ar1 = 1;
      arr(0, a0, ar0);
      if (d.data.size() >= 2) { arr(1, a1, ar1); S.x = a0; S.y = a1; S.hasZ = true; }
      else { S.y = a0; for (size_t i = 0; i < S.y.size(); i++) S.x.push_back((double)i + 1); }
      size_t n = std::min(S.x.size(), S.y.size());
      S.x.resize(n); S.y.resize(n);
      S.group = chartCur_->nBars++;
    } else if (S.type == "hist") {
      std::vector<double> a0;
      int ar0 = 1;
      arr(0, a0, ar0);
      std::vector<double> v;
      for (double x : a0) if (fin(x)) v.push_back(x);
      int bins = (int)exNum(s.opt, X_BINS, 0);
      double lo = 1e300, hi = -1e300;
      for (double x : v) { lo = std::min(lo, x); hi = std::max(hi, x); }
      if (const Extra* xl = findEx(s.opt, X_XLIM)) { lo = eval(xl->c); hi = eval(xl->c2); }
      if (v.empty() || !(hi >= lo)) { lo = 0; hi = 1; }
      if (bins <= 0) bins = std::max(5, std::min(60, (int)std::ceil(std::log2((double)v.size() + 1) + 1)));
      if (bins > 100000) bins = 100000;
      if (hi == lo) { lo -= 0.5; hi += 0.5; }
      double w = (hi - lo) / bins;
      std::vector<double> cnt((size_t)bins, 0);
      for (double x : v) {
        if (x < lo || x > hi) continue;
        long b = (long)((x - lo) / w);
        if (b >= bins) b = bins - 1;
        cnt[(size_t)b] += 1;
      }
      if (exFlag(s.opt, X_NORM) && !v.empty()) for (double& c : cnt) c /= ((double)v.size() * w);
      for (int i = 0; i < bins; i++) { S.edges.push_back(lo + i * w); S.x.push_back(lo + (i + 0.5) * w); S.y.push_back(cnt[(size_t)i]); }
      S.edges.push_back(hi);
      tickWork((long long)v.size());
    } else if (S.type == "fn") {
      double a = eval(d.a), b = eval(d.b);
      if (!fin(a) || !fin(b) || a == b) rerr("'fn' needs a finite range: from a to b");
      int ns = (int)exNum(s.opt, X_SAMPLES, 200);
      ns = std::max(2, std::min(ns, 200000));
      for (int i = 0; i < ns; i++) {
        double x = a + (b - a) * i / (ns - 1);
        vars_[(size_t)d.slot] = x;
        S.x.push_back(x);
        S.y.push_back(eval(d.f));
      }
      tickWork(ns);
    } else if (isExtSeries(S.type)) {
      chartCur_->consumed = false;
      execSeriesExt(s, d, S);
      if (chartCur_->consumed) { chartCur_->consumed = false; return; }
    } else if (S.type == "hline" || S.type == "vline") {
      S.val = eval(d.a);
      if (!fin(S.val)) return;
    } else if (S.type == "note") {
      std::vector<PtItem> one{d.pt};
      evalPts(one, pts_);
      if (pts_.empty()) return;
      S.nx = pts_[0].x; S.ny = pts_[0].y;
      S.text = evalTemplate(d.txt);
    }
    if (chartCur_->series.size() > 4000) rerr("too many series in one chart");
    if (S.type == "series" || S.type == "scatter" || S.type == "area" || S.type == "bars" || S.type == "hist" || S.type == "fn" ||
        S.type == "between" || S.type == "box" || S.type == "quiver" || S.type == "slope") {
      S.cidx = chartCur_->colorCount++;
      chartCur_->lastCidx = S.cidx;
    } else S.cidx = chartCur_->lastCidx;  // error bars and reference lines follow the series before them
    chartCur_->series.push_back(std::move(S));
  }

  // ------------------------------------------------------------- axes
  struct Axis {
    bool log = false;
    double lo = 0, hi = 1, step = 1;
    std::vector<double> major, minor;
  };
  static double niceNum(double range, bool round) {
    double e = std::floor(std::log10(range)), f = range / std::pow(10.0, e), n;
    if (round) n = f < 1.5 ? 1 : f < 3 ? 2 : f < 7 ? 5 : 10;
    else n = f <= 1 ? 1 : f <= 2 ? 2 : f <= 5 ? 5 : 10;
    return n * std::pow(10.0, e);
  }
  void makeAxis(Axis& a, bool log, bool fixed, double lo, double hi, int target) {
    a.log = log;
    a.major.clear(); a.minor.clear();
    if (!(fin(lo) && fin(hi)) || lo > hi) { lo = log ? 1 : 0; hi = log ? 10 : 1; }
    if (log) {
      if (lo <= 0) lo = hi > 0 ? hi / 1000 : 1;
      if (hi <= lo) hi = lo * 10;
      if (!fixed) { lo = std::pow(10.0, std::floor(std::log10(lo))); hi = std::pow(10.0, std::ceil(std::log10(hi))); if (hi <= lo) hi = lo * 10; }
      a.lo = lo; a.hi = hi;
      int d0 = (int)std::ceil(std::log10(lo) - 1e-9), d1 = (int)std::floor(std::log10(hi) + 1e-9);
      int stepd = std::max(1, (int)std::ceil((d1 - d0 + 1) / (double)std::max(2, target)));
      for (int k = d0; k <= d1; k += stepd) a.major.push_back(std::pow(10.0, k));
      if (stepd == 1) for (int k = d0 - 1; k <= d1; k++) for (int m = 2; m <= 9; m++) {
        double v = m * std::pow(10.0, k);
        if (v > lo && v < hi) a.minor.push_back(v);
      }
      return;
    }
    if (hi == lo) { double pad = lo == 0 ? 1 : std::fabs(lo) * 0.1; lo -= pad; hi += pad; }
    double range = niceNum(hi - lo, false);
    double step = niceNum(range / std::max(2, target - 1), true);
    if (!(step > 0) || !fin(step)) step = (hi - lo) / 4;
    if (!fixed) { lo = std::floor(lo / step + 1e-9) * step; hi = std::ceil(hi / step - 1e-9) * step; if (hi <= lo) hi = lo + step; }
    a.lo = lo; a.hi = hi; a.step = step;
    double first = std::ceil(lo / step - 1e-9) * step;
    for (int k = 0; k < 400; k++) {
      double v = first + k * step;
      if (v > hi + step * 1e-9) break;
      a.major.push_back(std::fabs(v) < step * 1e-9 ? 0.0 : v);
    }
  }
  double axisFrac(const Axis& a, double v) const {
    if (a.log) {
      if (!(v > 0)) return NAN;
      return (std::log10(v) - std::log10(a.lo)) / (std::log10(a.hi) - std::log10(a.lo));
    }
    return (v - a.lo) / (a.hi - a.lo);
  }
  // user number format: printf-like, one conversion per %
  std::string userFmt(const std::string& fmt, double v) {
    std::string out;
    for (size_t i = 0; i < fmt.size(); i++) {
      if (fmt[i] != '%') { out += fmt[i]; continue; }
      if (i + 1 < fmt.size() && fmt[i + 1] == '%') { out += "\\%"; i++; continue; }
      size_t j = i + 1;
      while (j < fmt.size() && strchr("+- #0123456789.", fmt[j])) j++;
      if (j >= fmt.size() || !strchr("fgeEdG", fmt[j]) || j - i > 12) rerr("bad number format '" + fmt + "' (use e.g. %.1f, %g, %d or %.2e)");
      std::string spec = fmt.substr(i, j - i + 1);
      char buf[64];
      if (fmt[j] == 'd') {
        spec.back() = 'f';
        size_t dot = spec.find('.');
        if (dot != std::string::npos) spec.erase(dot, spec.size() - 1 - dot);
        spec.insert(spec.size() - 1, ".0");
      }
      snprintf(buf, sizeof buf, spec.c_str(), v);
      out += buf;
      i = j;
    }
    return out;
  }
  std::string tickText(double v, const Axis& a, const std::string& fmt) {
    if (!fmt.empty()) return "$" + userFmt(fmt, v) + "$";
    char buf[64];
    if (v == 0) return "$0$";
    double av = std::fabs(v);
    if (a.log) {
      double e = std::round(std::log10(av));
      if (std::fabs(std::log10(av) - e) < 1e-9) {
        if (e == 0) return "$1$";
        if (e == 1) return "$10$";
        snprintf(buf, sizeof buf, "$%s10^{%d}$", v < 0 ? "-" : "", (int)e);
        return buf;
      }
    }
    if (av >= 1e6 || av < 1e-3) {
      int e = (int)std::floor(std::log10(av));
      double m = v / std::pow(10.0, e);
      snprintf(buf, sizeof buf, "%.3g", m);
      std::string ms = buf;
      if (ms == "1") snprintf(buf, sizeof buf, "$10^{%d}$", e);
      else if (ms == "-1") snprintf(buf, sizeof buf, "$-10^{%d}$", e);
      else snprintf(buf, sizeof buf, "$%s\\times10^{%d}$", ms.c_str(), e);
      return buf;
    }
    int dec = 0;
    if (!a.log && a.step > 0) dec = std::max(0, std::min(8, (int)std::ceil(-std::log10(a.step) - 1e-9)));
    else if (a.log) dec = av < 1 ? (int)std::ceil(-std::log10(av)) : 0;
    snprintf(buf, sizeof buf, "%.*f", dec, v);
    std::string r = buf;
    if (r == "-0") r = "0";
    return "$" + r + "$";
  }

  // ------------------------------------------------------------- drawing
  static Color mixTo(const Color& c, double t, const Color& to) { return Color{c.r + (to.r - c.r) * t, c.g + (to.g - c.g) * t, c.b + (to.b - c.b) * t}; }
  void markerPath(Path& P, const std::string& m, Pt c, double r, bool& filled) {
    P.clear();
    filled = true;
    char k = m.empty() ? 'o' : m[0];
    switch (k) {
      case 'O': filled = false; circleBp(P, c, r); break;
      case 's': case 'S': filled = k == 's'; P.m(c.x - r, c.y - r); P.l(c.x + r, c.y - r); P.l(c.x + r, c.y + r); P.l(c.x - r, c.y + r); P.z(); break;
      case '^': P.m(c.x - r, c.y - r * 0.8); P.l(c.x + r, c.y - r * 0.8); P.l(c.x, c.y + r * 1.1); P.z(); break;
      case 'v': P.m(c.x - r, c.y + r * 0.8); P.l(c.x + r, c.y + r * 0.8); P.l(c.x, c.y - r * 1.1); P.z(); break;
      case 'd': case 'D': filled = k == 'd'; P.m(c.x + r * 1.2, c.y); P.l(c.x, c.y + r * 1.2); P.l(c.x - r * 1.2, c.y); P.l(c.x, c.y - r * 1.2); P.z(); break;
      case 'x': filled = false; P.m(c.x - r, c.y - r); P.l(c.x + r, c.y + r); P.m(c.x - r, c.y + r); P.l(c.x + r, c.y - r); break;
      case '+': filled = false; P.m(c.x - r * 1.2, c.y); P.l(c.x + r * 1.2, c.y); P.m(c.x, c.y - r * 1.2); P.l(c.x, c.y + r * 1.2); break;
      case '*':
        for (int i = 0; i < 10; i++) {
          double a = M_PI / 2 + i * M_PI / 5, rr = i % 2 ? r * 0.5 : r * 1.25;
          if (i == 0) P.m(c.x + rr * std::cos(a), c.y + rr * std::sin(a)); else P.l(c.x + rr * std::cos(a), c.y + rr * std::sin(a));
        }
        P.z();
        break;
      default: circleBp(P, c, r);
    }
  }
  void drawMarker(const std::string& m, Pt c, double r, const Color& col, bool openStyle, double lw) {
    Path P;
    bool filled;
    markerPath(P, m, c, r, filled);
    Style ms;
    ms.fa = ms.sa = 1;
    if (filled && !openStyle) { ms.fillOn = true; ms.fill = col; ms.strokeOn = false; }
    else { ms.fillOn = false; ms.strokeOn = true; ms.stroke = col; ms.lw = lw; ms.join = 1; ms.cap = 1; }
    paintShape(P, ms);
  }
  void clipBegin(double x0, double y0, double x1, double y1) {
    if (analysis_) return;
    flushBatch();
    body_ += "q\n";
    gsStack_.push_back(gs_);
    nm(body_, std::min(x0, x1)); body_ += ' '; nm(body_, std::min(y0, y1)); body_ += ' ';
    nm(body_, std::fabs(x1 - x0)); body_ += ' '; nm(body_, std::fabs(y1 - y0));
    body_ += " re W n\n";
  }
  void clipEnd() {
    if (analysis_) return;
    flushBatch();
    body_ += "Q\n";
    if (!gsStack_.empty()) { gs_ = gsStack_.back(); gsStack_.pop_back(); }
  }
  void execChart(const Stmt& s) {
    tickWork(1);
    Style cst = cur_;
    applyOpts(cst, s.opt);
    Pt org{0, 0};
    double W, H;
    if (s.name == "cell") {
      if (!layout_.set) rerr("chart cell needs a layout first, like: layout 2 2 (0,0) 14 9");
      double rr = eval(s.num[0]), cc = eval(s.num[1]);
      if (!fin(rr) || !fin(cc) || rr < 1 || cc < 1 || rr > layout_.rows || cc > layout_.cols || rr != std::floor(rr) || cc != std::floor(cc))
        rerr("chart cell " + std::to_string((long)rr) + " " + std::to_string((long)cc) + " is outside the " + std::to_string(layout_.rows) + " x " + std::to_string(layout_.cols) + " layout");
      double cw = (layout_.W - (layout_.cols - 1) * layout_.gx) / layout_.cols, ch = (layout_.H - (layout_.rows - 1) * layout_.gy) / layout_.rows;
      W = cw; H = ch;
      org = Pt{layout_.o.x + (cc - 1) * (cw + layout_.gx), layout_.o.y + layout_.H - rr * ch - (rr - 1) * layout_.gy};
    } else {
      evalPts(s.pts, pts_);
      if (pts_.empty()) return;
      org = pts_[0];
      W = eval(s.num[0]); H = eval(s.num[1]);
    }
    if (!fin(W) || !fin(H) || W <= 0 || H <= 0) rerr("a chart needs a positive width and height, like: chart (0,0) 8 5");
    ChartCtx C;
    if (const Extra* e = findEx(s.opt, X_XLIM)) { C.xlim0 = eval(e->c); C.xlim1 = eval(e->c2); C.hasXlim = fin(C.xlim0) && fin(C.xlim1) && C.xlim0 < C.xlim1; }
    if (const Extra* e = findEx(s.opt, X_YLIM)) { C.ylim0 = eval(e->c); C.ylim1 = eval(e->c2); C.hasYlim = fin(C.ylim0) && fin(C.ylim1) && C.ylim0 < C.ylim1; }
    ChartCtx* saved = chartCur_;
    chartCur_ = &C;
    try { execBody(s.body); } catch (...) { chartCur_ = saved; throw; }
    chartCur_ = saved;
    drawChart(s, C, org, W, H, cst);
  }
  struct Tk { double v; std::string text; double w, h; };
  void drawChart(const Stmt& s, ChartCtx& C, Pt org, double W, double H, const Style& cst) {
    const OptSet& o = s.opt;
    bool xlog = exFlag(o, X_XLOG), ylog = exFlag(o, X_YLOG);
    bool stacked = exFlag(o, X_STACK);
    // ---- data ranges
    double xlo = 1e300, xhi = -1e300, ylo = 1e300, yhi = -1e300, ylo2 = 1e300, yhi2 = -1e300;
    bool y2log = exFlag(o, X_Y2LOG), hasY2 = false;
    size_t ncat = 0;
    bool catBars = false, valueBars = false;
    std::vector<double> stackTop;
    for (const Series& S : C.series) {
      auto addx = [&](double v) { if (fin(v) && (!xlog || v > 0)) { xlo = std::min(xlo, v); xhi = std::max(xhi, v); } };
      if (S.y2) hasY2 = true;
      auto addy = [&](double v) {
        bool lg = S.y2 ? y2log : ylog;
        if (fin(v) && (!lg || v > 0)) { double& lo = S.y2 ? ylo2 : ylo; double& hi = S.y2 ? yhi2 : yhi; lo = std::min(lo, v); hi = std::max(hi, v); }
      };
      if (S.type == "bars") {
        if (!S.hasZ) {
          catBars = true;
          ncat = std::max(ncat, S.y.size());
          if (stacked) {
            if (stackTop.size() < S.y.size()) stackTop.resize(S.y.size(), 0);
            for (size_t i = 0; i < S.y.size(); i++) { stackTop[i] += fin(S.y[i]) ? S.y[i] : 0; addy(stackTop[i]); }
          } else for (double v : S.y) addy(v);
        } else {
          valueBars = true;
          for (size_t i = 0; i < S.x.size(); i++) { addx(S.x[i]); addy(S.y[i]); }
        }
        if (!ylog) addy(0);
      } else if (S.type == "hist") {
        for (double v : S.edges) addx(v);
        for (double v : S.y) addy(v);
        if (!ylog) addy(0);
      } else if (S.type == "hline") addy(S.val);
      else if (S.type == "vline") addx(S.val);
      else if (S.type == "note") { addx(S.nx); addy(S.ny); }
      else if (S.type == "box") {
        catBars = true;
        ncat = std::max(ncat, S.dx.size() / 5);
        for (size_t i = 0; i < S.dx.size() / 5; i++) { addy(S.dx[i * 5]); addy(S.dx[i * 5 + 4]); }
        for (size_t k = 0; k + 1 < S.dy.size(); k += 2) addy(S.dy[k + 1]);
      } else if (S.type == "between") {
        for (size_t i = 0; i < S.x.size(); i++) { addx(S.x[i]); addy(S.y[i]); if (i < S.z.size()) addy(S.z[i]); }
      } else {
        for (size_t i = 0; i < S.x.size(); i++) {
          addx(S.x[i]); addy(S.y[i]);
          if (S.type == "errbars" && i < S.e.size() && fin(S.e[i])) { addy(S.y[i] - S.e[i]); addy(S.y[i] + S.e[i]); }
        }
        if (S.type == "area" && !ylog) addy(0);
      }
    }
    if (catBars && !valueBars && ncat > 0) { xlo = 0.5; xhi = (double)ncat + 0.5; }
    bool xfix = false, yfix = false;
    bool boxOut = false;
    for (const Series& S : C.series) {
      if (S.type == "heatmap") xfix = yfix = true;  // an image fills the plot area exactly
      if (S.type == "box" && !S.dy.empty()) boxOut = true;
    }
    if (boxOut && yhi > ylo && !ylog) { double pad = 0.04 * (yhi - ylo); yhi += pad; ylo -= ylo < 0 ? pad : 0; }
    if (const Extra* e = findEx(o, X_XLIM)) { xlo = eval(e->c); xhi = eval(e->c2); xfix = true; }
    if (const Extra* e = findEx(o, X_YLIM)) { ylo = eval(e->c); yhi = eval(e->c2); yfix = true; }
    if (xfix && !(fin(xlo) && fin(xhi) && xlo < xhi)) rerr("xlim needs two finite numbers with the smaller first");
    if (yfix && !(fin(ylo) && fin(yhi) && ylo < yhi)) rerr("ylim needs two finite numbers with the smaller first");
    if (xlo > xhi) { xlo = 0; xhi = 1; }
    if (ylo > yhi) { ylo = 0; yhi = 1; }
    Axis ax, ay;
    int xt = (int)exNum(o, X_XTICKS, 6), yt = (int)exNum(o, X_YTICKS, 6);
    makeAxis(ax, xlog, xfix || (catBars && !valueBars), xlo, xhi, std::max(2, xt));
    if (catBars && !valueBars && !xlog && ncat > 0) {  // one tick per category
      ax.major.clear();
      size_t stepc = ncat > 30 ? (ncat + 14) / 15 : 1;
      for (size_t k = 1; k <= ncat; k += stepc) ax.major.push_back((double)k);
    }
    if (!yfix && !ylog && !exFlag(o, X_NOLEGEND) && yhi > ylo) {  // headroom so the legend does not sit on the data
      int rows = 0;
      for (const Series& S : C.series) if (!S.label.empty() && S.type != "errbars" && S.type != "note") rows++;
      std::string lp0 = "topright";
      exStr(o, X_LEGENDPOS, lp0);
      Pt q0 = tp(Pt{org.x, org.y}), q1 = tp(Pt{org.x, org.y + H});
      double Hbp = std::hypot(q1.x - q0.x, q1.y - q0.y);
      if (rows > 0 && lp0.find("bottom") == std::string::npos && lp0 != "outer" && Hbp > 20) {
        double f = ((double)rows * 11.0 + 18.0) / Hbp;
        if (f > 0.55) f = 0.55;
        yhi = ylo + (yhi - ylo) / (1 - f);
      }
    }
    makeAxis(ay, ylog, yfix, ylo, yhi, std::max(2, yt));
    Axis ay2;
    if (hasY2) {
      bool y2fix = false;
      if (ylo2 > yhi2) { ylo2 = 0; yhi2 = 1; }
      if (const Extra* e = findEx(o, X_Y2LIM)) { ylo2 = eval(e->c); yhi2 = eval(e->c2); y2fix = true; if (!(fin(ylo2) && fin(yhi2) && ylo2 < yhi2)) rerr("y2lim needs two finite numbers with the smaller first"); }
      makeAxis(ay2, y2log, y2fix, ylo2, yhi2, std::max(2, yt));
    }
    // ---- geometry (drawing units -> device)
    auto D = [&](double fx, double fy) { return tp(Pt{org.x + fx * W, org.y + fy * H}); };
    Pt c0 = D(0, 0), c1 = D(1, 1);
    double X0 = c0.x, Y0 = c0.y, X1 = c1.x, Y1 = c1.y;
    auto mapx = [&](double v) { return axisFrac(ax, v); };
    auto mapy = [&](double v) { return axisFrac(ay, v); };
    auto mapy2 = [&](double v) { return axisFrac(ay2, v); };
    std::string xfmt, yfmt, lblFont = "\\small", tickFont = "\\footnotesize";
    exStr(o, X_XFMT, xfmt); exStr(o, X_YFMT, yfmt);
    { std::string f; if (exStr(o, X_FONTSIZE, f) && !f.empty()) { lblFont = f; tickFont = f; } }
    bool axesOn = !exFlag(o, X_NOAXES);
    std::vector<std::string> catNames;
    if (const Extra* e = findEx(o, X_CATS)) if (e->list >= 0) catNames = strArrs_[(size_t)e->list];
    bool gridOn = exFlag(o, X_GRIDLINES);
    Style axs;
    axs.stroke = cst.colorSet ? cst.stroke : Color{0, 0, 0};
    axs.lw = 0.5; axs.cap = 0; axs.join = 0;
    Style gst;
    gst.stroke = Color{0.86, 0.86, 0.86};
    gst.lw = 0.3;
    // ---- tick labels (measured so the axis labels clear them)
    std::vector<Tk> xtk, ytk;
    double ymaxw = 0, xmaxh = 0;
    auto labelTicks = [&](const Axis& a, const std::string& fmt, std::vector<Tk>& out, bool isX) {
      bool cat = isX && catBars && !catNames.empty() && !xlog;
      for (double v : a.major) {
        Tk t;
        t.v = v;
        if (cat) {
          long k = std::lround(v);
          if (std::fabs(v - (double)k) > 1e-9 || k < 1 || (size_t)k > catNames.size()) continue;
          t.text = catNames[(size_t)k - 1];
        } else t.text = tickText(v, a, fmt);
        measureLabel(t.text, tickFont, 0, t.w, t.h);
        out.push_back(t);
      }
    };
    if (axesOn) {
      labelTicks(ax, xfmt, xtk, true);
      labelTicks(ay, yfmt, ytk, false);
      for (const Tk& t : ytk) ymaxw = std::max(ymaxw, t.w > 0 ? t.w : 3.0 * (double)t.text.size());
      for (const Tk& t : xtk) xmaxh = std::max(xmaxh, t.h > 0 ? t.h : 9.0);
    }
    // the first run only counts markers (for reusable forms)
    if (analysis_) {
      drawSeries(C, mapx, mapy, D, ay, stacked, true, 0);
      if (hasY2) drawSeries(C, mapx, mapy2, D, ay2, stacked, true, 1);
      return;
    }
    if (axesOn && gridOn) {
      Path G;
      for (const Tk& t : xtk) { double f = mapx(t.v); if (!fin(f)) continue; Pt a = D(f, 0), b = D(f, 1); G.m(a.x, a.y); G.l(b.x, b.y); }
      for (const Tk& t : ytk) { double f = mapy(t.v); if (!fin(f)) continue; Pt a = D(0, f), b = D(1, f); G.m(a.x, a.y); G.l(b.x, b.y); }
      if (!G.t.empty()) paint(G, gst);
    }
    clipBegin(X0, Y0, X1, Y1);
    drawSeries(C, mapx, mapy, D, ay, stacked, false, 0);
    if (hasY2) drawSeries(C, mapx, mapy2, D, ay2, stacked, false, 1);
    clipEnd();
    bb(X0, Y0, 0.5); bb(X1, Y1, 0.5);
    if (axesOn) {
      Path F;
      F.m(X0, Y0); F.l(X1, Y0); F.l(X1, Y1); F.l(X0, Y1); F.z();
      paint(F, axs);
      Path T;
      const double tl = 3, ml = 1.7;
      auto inside = [](double f) { return fin(f) && f > -1e-9 && f < 1 + 1e-9; };
      for (const Tk& t : xtk) { double f = mapx(t.v); if (!inside(f)) continue; Pt a = D(f, 0); T.m(a.x, a.y); T.l(a.x, a.y - tl); }
      for (const Tk& t : ytk) { double f = mapy(t.v); if (!inside(f)) continue; Pt a = D(0, f); T.m(a.x, a.y); T.l(a.x - tl, a.y); }
      for (double v : ax.minor) { double f = mapx(v); if (!inside(f)) continue; Pt a = D(f, 0); T.m(a.x, a.y); T.l(a.x, a.y - ml); }
      for (double v : ay.minor) { double f = mapy(v); if (!inside(f)) continue; Pt a = D(0, f); T.m(a.x, a.y); T.l(a.x - ml, a.y); }
      if (!T.t.empty()) paint(T, axs);
      auto lab = [&](double x, double y, const std::string& text, int fx, int fy, const std::string& font, double rot) {
        Label L;
        L.x = x; L.y = y; L.fx = fx; L.fy = fy; L.rot = rot; L.text = text; L.font = font;
        if (cst.tcolorSet) L.color = rgbStr(cst.tcolor);
        labels_.push_back(std::move(L));
        bb(x, y, 0);
      };
      for (const Tk& t : xtk) { double f = mapx(t.v); if (!inside(f)) continue; Pt a = D(f, 0); lab(a.x, a.y - tl - 2, t.text, 50, 100, tickFont, 0); }
      for (const Tk& t : ytk) { double f = mapy(t.v); if (!inside(f)) continue; Pt a = D(0, f); lab(a.x - tl - 2.5, a.y, t.text, 100, 50, tickFont, 0); }
      double y2maxw = 0;
      if (hasY2) {
        std::vector<Tk> y2tk;
        labelTicks(ay2, yfmt, y2tk, false);
        for (const Tk& t : y2tk) y2maxw = std::max(y2maxw, t.w > 0 ? t.w : 3.0 * (double)t.text.size());
        Path T2;
        for (const Tk& t : y2tk) {
          double f = mapy2(t.v);
          if (!inside(f)) continue;
          Pt a = D(1, f);
          T2.m(a.x, a.y); T2.l(a.x + tl, a.y);
          lab(a.x + tl + 2.5, a.y, t.text, 0, 50, tickFont, 0);
        }
        for (double v : ay2.minor) { double f = mapy2(v); if (!inside(f)) continue; Pt a = D(1, f); T2.m(a.x, a.y); T2.l(a.x + ml, a.y); }
        if (!T2.t.empty()) paint(T2, axs);
        std::string y2l;
        if (exStr(o, X_Y2LABEL, y2l) && !y2l.empty()) { Pt a = D(1, 0.5); lab(a.x + tl + 6 + y2maxw, a.y, y2l, 50, 100, lblFont, 90); }
      }
      std::string xl, yl, title;
      if (exStr(o, X_XLABEL, xl) && !xl.empty()) { Pt a = D(0.5, 0); lab(a.x, a.y - tl - 5 - xmaxh, xl, 50, 100, lblFont, 0); }
      if (exStr(o, X_YLABEL, yl) && !yl.empty()) { Pt a = D(0, 0.5); lab(a.x - tl - 6 - ymaxw, a.y, yl, 50, 0, lblFont, 90); }
      if (exStr(o, X_TITLE, title) && !title.empty()) { Pt a = D(0.5, 1); lab(a.x, a.y + 5, title, 50, 0, "\\bfseries " + lblFont, 0); }
    }
    drawLegend(C, o, X0, Y0, X1, Y1, tickFont);
    if (exFlag(o, X_COLORBAR)) drawColorbar(C, o, X1, Y0, Y1, tickFont, cst);
  }
  template <class MX, class MY, class DD>
  void drawSeries(ChartCtx& C, MX mapx, MY mapy, DD D, const Axis& ay, bool stacked, bool markersOnly, int pass) {
    std::vector<double> stackBase;
    int nb = C.nBars;
    double baseY = ay.log ? ay.lo : std::max(ay.lo, std::min(0.0, ay.hi));
    for (const Series& S : C.series) {
      if (S.y2 != (pass == 1)) continue;
      Color col = S.colorSet ? S.st.stroke : palette(S.cidx);
      double lw = S.st.lw == cur_.lw ? 1.0 : S.st.lw;
      Style ls = S.st;
      ls.stroke = col; ls.lw = lw; ls.fillOn = false; ls.cap = 1; ls.join = 1;
      if (drawSeriesExt(S, mapx, mapy, D, markersOnly)) continue;
      if (S.type == "series" || S.type == "fn" || S.type == "area" || S.type == "scatter") {
        std::string mark = S.mark;
        if (S.type == "scatter" && mark.empty()) mark = "o";
        size_t n = S.x.size();
        if ((S.type == "series" || S.type == "fn") && !markersOnly && ls.strokeOn) {
          Path Pth;
          std::vector<Pt> run;
          auto flushRun = [&]() {
            if (run.size() >= 2) {
              Pth.m(run[0].x, run[0].y);
              if (S.smooth && run.size() >= 3) {
                for (size_t i = 0; i + 1 < run.size(); i++) {
                  Pt p0 = run[i ? i - 1 : 0], p1 = run[i], p2 = run[i + 1], p3 = run[i + 2 < run.size() ? i + 2 : i + 1];
                  Pth.c(Pt{p1.x + (p2.x - p0.x) / 6, p1.y + (p2.y - p0.y) / 6}, Pt{p2.x - (p3.x - p1.x) / 6, p2.y - (p3.y - p1.y) / 6}, p2);
                }
              } else for (size_t i = 1; i < run.size(); i++) Pth.l(run[i].x, run[i].y);
            }
            run.clear();
          };
          Pt pend{0, 0};
          bool havePend = false;
          for (size_t i = 0; i < n; i++) {
            double fx = mapx(S.x[i]), fy = mapy(S.y[i]);
            if (!fin(fx) || !fin(fy) || std::fabs(fx) > 1e4 || std::fabs(fy) > 1e4) { if (havePend) run.push_back(pend); havePend = false; flushRun(); continue; }
            Pt q = D(fx, fy);
            // points closer than 0.05bp to the previous one cannot be seen: drop them
            if (!run.empty() && std::fabs(q.x - run.back().x) < 0.05 && std::fabs(q.y - run.back().y) < 0.05) { pend = q; havePend = true; continue; }
            havePend = false;
            run.push_back(q);
          }
          if (havePend) run.push_back(pend);
          flushRun();
          if (!Pth.t.empty()) paint(Pth, ls);
        }
        if (S.type == "area" && !markersOnly) {
          Path A;
          bool open = false;
          double by = mapy(baseY);
          if (!fin(by)) by = 0;
          for (size_t i = 0; i <= n; i++) {
            bool ok = i < n && fin(mapx(S.x[i])) && fin(mapy(S.y[i]));
            if (ok) {
              Pt q = D(mapx(S.x[i]), mapy(S.y[i]));
              if (!open) { Pt b = D(mapx(S.x[i]), by); A.m(b.x, b.y); open = true; }
              A.l(q.x, q.y);
            } else if (open) {
              Pt b = D(mapx(S.x[i - 1]), by);
              A.l(b.x, b.y); A.z();
              open = false;
            }
          }
          Style as = S.st;
          as.strokeOn = false;
          if (!S.st.fillOn) { as.fillOn = true; as.fill = col; as.fa = 0.3; }
          paint(A, as);
          if (S.st.strokeOn) {
            Path L;
            bool pen = false;
            for (size_t i = 0; i < n; i++) {
              double fx = mapx(S.x[i]), fy = mapy(S.y[i]);
              if (!fin(fx) || !fin(fy)) { pen = false; continue; }
              Pt q = D(fx, fy);
              if (!pen) { L.m(q.x, q.y); pen = true; } else L.l(q.x, q.y);
            }
            if (!L.t.empty()) paint(L, ls);
          }
        }
        if (!mark.empty()) {
          bool open = mark[0] == 'O' || mark[0] == 'S' || mark[0] == 'D';
          double zlo = 1e300, zhi = -1e300;
          bool byZ = S.type == "scatter" && S.hasZ && S.cmap >= 0;
          if (byZ) {
            for (double z : S.z) if (fin(z)) { zlo = std::min(zlo, z); zhi = std::max(zhi, z); }
            if (fin(S.vmin)) zlo = S.vmin;
            if (fin(S.vmax)) zhi = S.vmax;
            if (!(zhi > zlo)) zhi = zlo + 1;
          }
          Color mcol = S.st.fillOn ? S.st.fill : col;
          double mr = S.msize * 0.99626 * (mark[0] == 'o' || mark[0] == 'O' ? 1.0 : 0.9);
          for (size_t i = 0; i < n; i++) {
            double fx = mapx(S.x[i]), fy = mapy(S.y[i]);
            if (!fin(fx) || !fin(fy) || fx < -0.05 || fx > 1.05 || fy < -0.05 || fy > 1.05) continue;
            Color c = mcol;
            if (byZ && i < S.z.size() && fin(S.z[i])) c = cmapAt(S.cmap, S.cmapRev, (S.z[i] - zlo) / (zhi - zlo));
            drawMarker(mark, D(fx, fy), mr, c, open, std::max(0.5, lw * 0.8));
          }
        }
      } else if (S.type == "errbars") {
        if (markersOnly) continue;
        Path E;
        for (size_t i = 0; i < S.x.size() && i < S.e.size(); i++) {
          double fx = mapx(S.x[i]);
          double f0 = mapy(S.y[i] - S.e[i]), f1 = mapy(S.y[i] + S.e[i]);
          if (!fin(fx) || !fin(f0) || !fin(f1)) continue;
          Pt a = D(fx, f0), b = D(fx, f1);
          E.m(a.x, a.y); E.l(b.x, b.y);
          E.m(a.x - 2.5, a.y); E.l(a.x + 2.5, a.y);
          E.m(b.x - 2.5, b.y); E.l(b.x + 2.5, b.y);
        }
        if (!E.t.empty()) { ls.lw = std::min(lw, 0.8); paint(E, ls); }
      } else if (S.type == "hline" || S.type == "vline") {
        if (markersOnly) continue;
        Path L;
        if (S.type == "hline") { double f = mapy(S.val); if (!fin(f)) continue; Pt a = D(0, f), b = D(1, f); L.m(a.x, a.y); L.l(b.x, b.y); }
        else { double f = mapx(S.val); if (!fin(f)) continue; Pt a = D(f, 0), b = D(f, 1); L.m(a.x, a.y); L.l(b.x, b.y); }
        Style hs = ls;
        if (!S.colorSet) hs.stroke = Color{0.4, 0.4, 0.4};
        if (S.st.dashKind == 0) hs.dashKind = 1;
        hs.lw = S.st.lw == cur_.lw ? 0.6 : S.st.lw;
        paint(L, hs);
      } else if (S.type == "note") {
        if (markersOnly) continue;
        double fx = mapx(S.nx), fy = mapy(S.ny);
        if (!fin(fx) || !fin(fy)) continue;
        Pt q = D(fx, fy);
        Label L;
        L.x = q.x + (S.right ? 3 : 0) - (S.left ? 3 : 0); L.y = q.y + (S.above ? 3 : 0) - (S.below ? 3 : 0);
        L.fx = S.left ? 100 : (S.right ? 0 : 50); L.fy = S.above ? 0 : (S.below ? 100 : 50);
        L.text = S.text; L.font = S.font;
        if (S.colorSet) L.color = rgbStr(S.st.stroke);
        labels_.push_back(std::move(L));
        bb(q.x, q.y, 0);
      } else if (S.type == "bars" || S.type == "hist") {
        size_t n = S.y.size();
        Style bs = S.st;
        Color fillc = S.st.fillOn ? S.st.fill : col;
        bs.fillOn = true; bs.fill = fillc;
        bs.strokeOn = true;
        bs.stroke = S.colorSet && S.st.fillOn ? S.st.stroke : mixTo(fillc, 0.35, Color{0, 0, 0});
        bs.lw = 0.4;
        bs.join = 0;
        double gw = S.barw > 0 ? S.barw : 0.8, spacing = 1;
        if (S.type == "bars" && S.hasZ && n > 1) {
          std::vector<double> xs = S.x;
          std::sort(xs.begin(), xs.end());
          spacing = 1e300;
          for (size_t i = 1; i < xs.size(); i++) if (xs[i] > xs[i - 1]) spacing = std::min(spacing, xs[i] - xs[i - 1]);
          if (!(spacing < 1e300)) spacing = 1;
        }
        for (size_t i = 0; i < n; i++) {
          if (!fin(S.y[i]) || !fin(S.x[i])) continue;
          double x0, x1, y0 = baseY, y1 = S.y[i];
          if (S.type == "hist") { x0 = S.edges[i]; x1 = S.edges[i + 1]; }
          else {
            double wdt = gw * spacing, c = S.x[i];
            if (stacked) {
              x0 = c - wdt / 2; x1 = c + wdt / 2;
              if (stackBase.size() <= i) stackBase.resize(i + 1, 0);
              y0 = stackBase[i]; y1 = y0 + S.y[i]; stackBase[i] = y1;
              if (!ay.log && y0 == 0) y0 = baseY;
            } else {
              double bw = wdt / std::max(1, nb);
              x0 = c - wdt / 2 + S.group * bw; x1 = x0 + bw;
            }
          }
          double fa = mapx(x0), fb = mapx(x1), fc = mapy(y0), fd = mapy(y1);
          if (!fin(fa) || !fin(fb) || !fin(fc) || !fin(fd)) continue;
          Pt a = D(fa, fc), b = D(fb, fd);
          Path R;
          R.m(a.x, a.y); R.l(b.x, a.y); R.l(b.x, b.y); R.l(a.x, b.y); R.z();
          paintShape(R, bs);
        }
      }
    }
  }
  void drawLegend(ChartCtx& C, const OptSet& o, double X0, double Y0, double X1, double Y1, const std::string& font) {
    if (exFlag(o, X_NOLEGEND)) return;
    struct En { const Series* S; double w, h; int idx; };
    std::vector<En> en;
    for (const Series& S : C.series) {
      if (S.label.empty() || S.type == "errbars" || S.type == "note" || S.type == "heatmap") continue;
      En e;
      e.S = &S; e.idx = S.cidx;
      measureLabel(S.label, font, 0, e.w, e.h);
      if (e.w <= 0) e.w = 4.6 * (double)S.label.size();
      if (e.h <= 0) e.h = 9;
      en.push_back(e);
    }
    if (en.empty() || analysis_) return;
    double tw = 0, rowh = 0;
    for (const En& e : en) { tw = std::max(tw, e.w); rowh = std::max(rowh, e.h); }
    rowh = std::max(rowh + 2, 10.0);
    const double pad = 4, glyph = 16, gapx = 5, margin = 6;
    double bw = pad * 2 + glyph + gapx + tw, bh = pad * 2 + rowh * (double)en.size() - 2;
    std::string lp = "topright";
    exStr(o, X_LEGENDPOS, lp);
    double bx = X1 - margin - bw, by = Y1 - margin - bh;
    if (lp.find("left") != std::string::npos) bx = X0 + margin;
    if (lp.find("bottom") != std::string::npos) by = Y0 + margin;
    if (lp == "outer") { bx = X1 + 8; by = Y1 - bh; }
    Path B;
    B.m(bx, by); B.l(bx + bw, by); B.l(bx + bw, by + bh); B.l(bx, by + bh); B.z();
    Style bs;
    bs.fillOn = true; bs.fill = Color{1, 1, 1};
    bs.strokeOn = true; bs.stroke = Color{0.6, 0.6, 0.6}; bs.lw = 0.3;
    paint(B, bs);
    bb(bx, by, 0.5); bb(bx + bw, by + bh, 0.5);
    for (size_t i = 0; i < en.size(); i++) {
      const Series& S = *en[i].S;
      double cy = by + bh - pad - rowh * (double)i - (rowh - 2) / 2;
      Color col = S.colorSet ? S.st.stroke : palette(en[i].idx);
      double gx0 = bx + pad, gx1 = gx0 + glyph, gm = (gx0 + gx1) / 2;
      if (S.type == "bars" || S.type == "hist" || S.type == "area" || S.type == "between" || S.type == "box") {
        Path R;
        R.m(gx0 + 2, cy - 3); R.l(gx1 - 2, cy - 3); R.l(gx1 - 2, cy + 3); R.l(gx0 + 2, cy + 3); R.z();
        Style fs;
        fs.fillOn = true; fs.fill = S.st.fillOn ? S.st.fill : col;
        fs.fa = (S.type == "area" || S.type == "between") && !S.st.fillOn ? 0.3 : 1;
        fs.strokeOn = S.type != "area" && S.type != "between";
        fs.stroke = mixTo(fs.fill, 0.35, Color{0, 0, 0}); fs.lw = 0.4;
        paint(R, fs);
      } else {
        bool lineGlyph = S.type == "series" || S.type == "fn" || S.type == "hline" || S.type == "vline" || S.type == "quiver" || S.type == "slope";
        if (lineGlyph && S.st.strokeOn) {
          Path L;
          L.m(gx0, cy); L.l(gx1, cy);
          Style ls = S.st;
          bool ref = S.type == "hline" || S.type == "vline";
          ls.stroke = ref && !S.colorSet ? Color{0.4, 0.4, 0.4} : col;
          ls.fillOn = false; ls.lw = S.st.lw == cur_.lw ? 1.0 : S.st.lw; ls.cap = 0;
          if (ref && ls.dashKind == 0) ls.dashKind = 1;
          paint(L, ls);
        }
        if (!S.mark.empty() || S.type == "scatter") {
          std::string m = S.mark.empty() ? "o" : S.mark;
          bool open = m[0] == 'O' || m[0] == 'S' || m[0] == 'D';
          drawMarker(m, Pt{gm, cy}, S.msize * 0.99626, S.st.fillOn ? S.st.fill : col, open, 0.8);
        }
      }
      Label L;
      L.x = gx1 + gapx; L.y = cy; L.fx = 0; L.fy = 50; L.text = S.label; L.font = font;
      labels_.push_back(std::move(L));
    }
  }
