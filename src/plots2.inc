// plots2.inc - more plot types, included inside class Engine (see tikzpp.cpp).
//
//   implicit x^2 + y^2 = 1 xlim=-2..2 ylim=-2..2        zero set of f(x,y) (marching squares)
//   contour sin(x)*cos(y) xlim=-3..3 ylim=-3..3 levels=8 cmap=viridis      (or:  at [0, 0.5, 1])
//   slope x - y xlim=-3..3 ylim=-3..3 n=15              slope field of dy/dx = f(x,y)
//   quiver (-y, x) xlim=-2..2 ylim=-2..2 n=12           vector field
//   ode y*(1-y) from 0 to 10 y0=0.1                     dy/dt = f(t,y), classical Runge-Kutta
//   ode2 (y, -x) from 0 to 20 at (1, 0)                 a system: plots y(t) against x(t)
//   between xs low high      (or: between sin(x) cos(x) from 0 to 6)       fill between two curves
//   box a b c cats=names     box plots: quartiles, whiskers at 1.5 IQR, outliers
//   heatmap M  |  heatmap f(x,y) xlim=.. ylim=..        colour grid (chart option colorbar adds the bar)
//   pie (0,0) 2 values labels=names     polar (0,0) 3 { curve 1+cos(t) from 0 to 6.3 }

  // ------------------------------------------------------------- shared numerics
  static double quantileOf(std::vector<double>& v, double q) {  // v sorted; linear interpolation
    if (v.empty()) return NAN;
    double pos = clamp01(q) * (double)(v.size() - 1);
    size_t i = (size_t)pos;
    double fr = pos - (double)i;
    return i + 1 < v.size() ? v[i] * (1 - fr) + v[i + 1] * fr : v[i];
  }
  // zero set of v - level on an nx x ny grid, as polylines separated by NaN (crossings are shared between cells,
  // so neighbouring segments join exactly)
  void marchLevel(const std::vector<double>& v, int nx, int ny, double lev, double x0, double x1, double y0, double y1,
                  std::vector<double>& ox, std::vector<double>& oy) {
    if (nx < 2 || ny < 2) return;
    auto val = [&](int i, int j) { return v[(size_t)j * (size_t)nx + (size_t)i] - lev; };
    size_t nh = (size_t)(nx - 1) * (size_t)ny, ne = nh + (size_t)nx * (size_t)(ny - 1);
    auto hid = [&](int i, int j) { return (size_t)j * (size_t)(nx - 1) + (size_t)i; };
    auto vid = [&](int i, int j) { return nh + (size_t)j * (size_t)nx + (size_t)i; };
    std::vector<std::pair<size_t, size_t>> segs;
    for (int j = 0; j + 1 < ny; j++) for (int i = 0; i + 1 < nx; i++) {
      double a = val(i, j), b = val(i + 1, j), c = val(i + 1, j + 1), d = val(i, j + 1);
      if (a != a || b != b || c != c || d != d) continue;
      int code = (a > 0) | ((b > 0) << 1) | ((c > 0) << 2) | ((d > 0) << 3);
      if (code == 0 || code == 15) continue;
      size_t eB = hid(i, j), eR = vid(i + 1, j), eT = hid(i, j + 1), eL = vid(i, j);
      auto seg = [&](size_t p, size_t q) { segs.push_back({p, q}); };
      switch (code) {
        case 1: case 14: seg(eL, eB); break;
        case 2: case 13: seg(eB, eR); break;
        case 3: case 12: seg(eL, eR); break;
        case 4: case 11: seg(eR, eT); break;
        case 6: case 9: seg(eB, eT); break;
        case 7: case 8: seg(eL, eT); break;
        default: {  // 5 and 10: a saddle; the cell centre decides how the corners connect
          double centre = (a + b + c + d) / 4;
          if ((centre > 0) == (code == 5)) { seg(eL, eT); seg(eB, eR); } else { seg(eL, eB); seg(eR, eT); }
        }
      }
    }
    if (segs.empty()) return;
    auto gx = [&](int i) { return x0 + (x1 - x0) * (double)i / (double)(nx - 1); };
    auto gy = [&](int j) { return y0 + (y1 - y0) * (double)j / (double)(ny - 1); };
    auto crossing = [&](size_t e, double& px, double& py) {
      if (e < nh) {
        int j = (int)(e / (size_t)(nx - 1)), i = (int)(e % (size_t)(nx - 1));
        double a = val(i, j), b = val(i + 1, j), t = a / (a - b);
        px = gx(i) + t * (gx(i + 1) - gx(i)); py = gy(j);
      } else {
        size_t k = e - nh;
        int j = (int)(k / (size_t)nx), i = (int)(k % (size_t)nx);
        double a = val(i, j), b = val(i, j + 1), t = a / (a - b);
        px = gx(i); py = gy(j) + t * (gy(j + 1) - gy(j));
      }
    };
    std::vector<int> adj(ne * 2, -1);
    for (size_t s = 0; s < segs.size(); s++) {
      for (size_t e : {segs[s].first, segs[s].second}) {
        if (adj[e * 2] < 0) adj[e * 2] = (int)s; else adj[e * 2 + 1] = (int)s;
      }
    }
    std::vector<char> used(segs.size(), 0);
    auto otherEnd = [&](int s, size_t e) { return segs[(size_t)s].first == e ? segs[(size_t)s].second : segs[(size_t)s].first; };
    auto nextSeg = [&](size_t e, int cur) {
      for (int k = 0; k < 2; k++) { int t = adj[e * 2 + (size_t)k]; if (t >= 0 && t != cur && !used[(size_t)t]) return t; }
      return -1;
    };
    for (size_t s0 = 0; s0 < segs.size(); s0++) {
      if (used[s0]) continue;
      used[s0] = 1;
      std::vector<size_t> fwd{segs[s0].second}, back{segs[s0].first};
      size_t e = segs[s0].second;
      int cur = (int)s0;
      for (;;) { int t = nextSeg(e, cur); if (t < 0) break; used[(size_t)t] = 1; e = otherEnd(t, e); fwd.push_back(e); cur = t; }
      e = segs[s0].first; cur = (int)s0;
      for (;;) { int t = nextSeg(e, cur); if (t < 0) break; used[(size_t)t] = 1; e = otherEnd(t, e); back.push_back(e); cur = t; }
      for (size_t k = back.size(); k-- > 0;) { double px, py; crossing(back[k], px, py); ox.push_back(px); oy.push_back(py); }
      for (size_t k = 0; k < fwd.size(); k++) { double px, py; crossing(fwd[k], px, py); ox.push_back(px); oy.push_back(py); }
      ox.push_back(NAN); oy.push_back(NAN);
    }
  }
  bool limitsOf(const OptSet& o, int id, double& a, double& b) {
    const Extra* e = findEx(o, id);
    if (!e) return false;
    a = eval(e->c); b = eval(e->c2);
    if (!(fin(a) && fin(b) && a < b)) rerr("a range option like xlim=0..1 needs two finite numbers, the smaller first");
    return true;
  }
  // Runge-Kutta 4 for y' = f(t, y) (kind 0) and for the plane system (x', y') = (f, g) (kind 1)
  void odeSolve(const SerData& d, int kind, double t0, double t1, double y0, double x0, int steps, std::vector<double>& X, std::vector<double>& Y) {
    double h = (t1 - t0) / steps, t = t0, x = x0, y = y0;
    auto F = [&](double tt, double xx, double yy, double& fx, double& fy) {
      vars_[(size_t)d.slot] = tt;
      if (kind == 0) { vars_[(size_t)d.slot2] = yy; vars_[(size_t)d.slot3] = tt; fx = 1; fy = eval(d.f); }
      else { vars_[(size_t)d.slot2] = xx; vars_[(size_t)d.slot3] = yy; fx = eval(d.f); fy = eval(d.f2); }
    };
    X.push_back(kind == 0 ? t : x); Y.push_back(y);
    for (int i = 0; i < steps; i++) {
      double a1, b1, a2, b2, a3, b3, a4, b4;
      F(t, x, y, a1, b1);
      F(t + h / 2, x + h / 2 * a1, y + h / 2 * b1, a2, b2);
      F(t + h / 2, x + h / 2 * a2, y + h / 2 * b2, a3, b3);
      F(t + h, x + h * a3, y + h * b3, a4, b4);
      x += h / 6 * (a1 + 2 * a2 + 2 * a3 + a4);
      y += h / 6 * (b1 + 2 * b2 + 2 * b3 + b4);
      t = t0 + h * (i + 1);
      if (!fin(x) || !fin(y) || std::fabs(y) > 1e12 || std::fabs(x) > 1e12) break;  // the solution blew up
      X.push_back(kind == 0 ? t : x); Y.push_back(y);
    }
    tickWork(steps * 4LL);
  }

  // ------------------------------------------------------------- parsing
  static bool isExtSeries(const std::string& c) {
    return c == "implicit" || c == "contour" || c == "slope" || c == "quiver" || c == "ode" || c == "ode2" || c == "between" ||
           c == "box" || c == "heatmap";
  }
  Mask extSeriesMask(const std::string& cmd) const {
    Mask m = bit(X_LABEL) | bit(X_FONT);
    if (cmd == "implicit" || cmd == "contour" || cmd == "slope" || cmd == "quiver" || cmd == "heatmap") m |= bit(X_XLIM) | bit(X_YLIM) | bit(X_NSAMP);
    if (cmd == "contour") m |= bit(X_LEVELS) | bit(X_CMAP) | bit(X_VMIN) | bit(X_VMAX);
    if (cmd == "slope" || cmd == "quiver") m |= bit(X_LEN);
    if (cmd == "heatmap") m |= bit(X_CMAP) | bit(X_VMIN) | bit(X_VMAX) | bit(X_SMOOTHIMG);
    if (cmd == "ode") m |= bit(X_Y0) | bit(X_STEPS);
    if (cmd == "ode2") m |= bit(X_STEPS);
    if (cmd == "between" || cmd == "ode" || cmd == "ode2" || cmd == "implicit") m |= bit(X_SAMPLES);
    if (cmd == "box") m |= bit(X_BARW);
    return m;
  }
  void parseSeriesExt(const std::string& cmd, Stmt& s) {
    s.k = SK_SERIES;
    s.name = cmd;
    auto d = std::make_shared<SerData>();
    Scope s1, s2, s3;
    if (cmd == "implicit" || cmd == "contour" || cmd == "slope") {
      d->slot = pushVar("x", s1);
      d->slot2 = pushVar("y", s2);
      d->f = expr();
      if (cmd == "implicit" && isP('=')) { p++; d->g = expr(); d->hasRhs = true; }
      popVar(s2); popVar(s1);
      if (cmd == "contour" && isId("at")) {
        p++;
        d->lev = parseDataArg();
      }
    } else if (cmd == "quiver") {
      d->slot = pushVar("x", s1);
      d->slot2 = pushVar("y", s2);
      need('(');
      depth++;
      d->f = expr();
      need(',');
      d->f2 = expr();
      depth--;
      need(')');
      popVar(s2); popVar(s1);
    } else if (cmd == "ode") {
      d->slot = pushVar("t", s1);
      d->slot2 = pushVar("y", s2);
      d->slot3 = pushVar("x", s3);  // x is accepted as another name for the independent variable
      d->f = exprWhole();
      popVar(s3); popVar(s2); popVar(s1);
      if (!isId("from")) perr("expected 'from' after the formula, e.g. ode y*(1-y) from 0 to 10 y0=0.1");
      p++;
      d->a = exprWhole();
      if (!isId("to")) perr("expected 'to'");
      p++;
      d->b = exprWhole();
    } else if (cmd == "ode2") {
      d->slot = pushVar("t", s1);
      d->slot2 = pushVar("x", s2);
      d->slot3 = pushVar("y", s3);
      need('(');
      depth++;
      d->f = expr();
      need(',');
      d->f2 = expr();
      depth--;
      need(')');
      popVar(s3); popVar(s2); popVar(s1);
      if (!isId("from")) perr("expected 'from', e.g. ode2 (y, -x) from 0 to 20 at (1, 0)");
      p++;
      d->a = exprWhole();
      if (!isId("to")) perr("expected 'to'");
      p++;
      d->b = exprWhole();
      if (!isId("at")) perr("expected 'at (x0, y0)' for the starting point");
      p++;
      d->pt = parsePt();
    } else if (cmd == "between") {
      if (atDataArg()) {
        while (atDataArg() && d->data.size() < 3) d->data.push_back(parseDataArg());
        if (d->data.size() != 3) perr("'between' needs xs low high (three lists), or two formulas: between sin(x) cos(x) from 0 to 6");
      } else {
        d->slot = pushVar("x", s1);
        d->f = expr();
        d->f2 = expr();
        popVar(s1);
        if (!isId("from")) perr("expected 'from' after the two formulas");
        p++;
        d->a = exprWhole();
        if (!isId("to")) perr("expected 'to'");
        p++;
        d->b = exprWhole();
      }
    } else if (cmd == "box") {
      while (atDataArg() && d->data.size() < 40) d->data.push_back(parseDataArg());
      if (d->data.empty()) perr("'box' needs one or more lists of values: box a b c");
    } else if (cmd == "heatmap") {
      if (pk().t == T_ID && syms_.count(pk().s) && syms_[pk().s].arr && syms_[pk().s].dim == 2 && !(pk1().t == T_PUNCT && (pk1().c == '[' || pk1().c == '.'))) {
        d->heatArr = syms_[pk().s].slot;
        p++;
      } else {
        d->slot = pushVar("x", s1);
        d->slot2 = pushVar("y", s2);
        d->f = expr();
        popVar(s2); popVar(s1);
      }
    }
    parseOpts(s.opt, extSeriesMask(cmd));
    s.ext = d;
  }

  // ------------------------------------------------------------- collection
  void execSeriesExt(const Stmt& s, const SerData& d, Series& S) {
    const OptSet& o = s.opt;
    double xa = -5, xb = 5, ya = -5, yb = 5;
    bool hx = limitsOf(o, X_XLIM, xa, xb), hy = limitsOf(o, X_YLIM, ya, yb);
    if (!hx && chartCur_->hasXlim) { xa = chartCur_->xlim0; xb = chartCur_->xlim1; hx = true; }
    if (!hy && chartCur_->hasYlim) { ya = chartCur_->ylim0; yb = chartCur_->ylim1; hy = true; }
    int n = (int)exNum(o, X_NSAMP, S.type == "slope" || S.type == "quiver" ? 15 : 160);
    if (S.type == "implicit" || S.type == "contour" || S.type == "heatmap") n = std::max(2, std::min(n, 2000));
    else n = std::max(2, std::min(n, 200));
    std::string name = S.type;
    auto needLimits = [&]() { if (!hx || !hy) rerr("'" + name + "' needs the region: add xlim=a..b ylim=c..d to it (or to the chart)"); };
    if (S.type == "implicit" || S.type == "contour") {
      needLimits();
      tickWork((long long)n * n / 4);
      std::vector<double> g((size_t)n * (size_t)n);
      std::vector<double> xsr((size_t)n), r1((size_t)n), r2((size_t)n);
      for (int i = 0; i < n; i++) xsr[(size_t)i] = xa + (xb - xa) * (double)i / (double)(n - 1);
      for (int j = 0; j < n; j++) {
        vars_[(size_t)d.slot2] = ya + (yb - ya) * (double)j / (double)(n - 1);
        evalMany(d.f, d.slot, xsr.data(), (size_t)n, r1.data());
        if (d.hasRhs) evalMany(d.g, d.slot, xsr.data(), (size_t)n, r2.data());
        for (int i = 0; i < n; i++) {
          double v = r1[(size_t)i];
          if (d.hasRhs) v -= r2[(size_t)i];
          g[(size_t)j * (size_t)n + (size_t)i] = fin(v) ? v : NAN;
        }
      }
      if (S.type == "implicit") {
        marchLevel(g, n, n, 0.0, xa, xb, ya, yb, S.x, S.y);
        S.type = "series";
        S.mark.clear();
        return;
      }
      double lo = 1e300, hi = -1e300;
      for (double v : g) if (v == v) { lo = std::min(lo, v); hi = std::max(hi, v); }
      if (!(hi > lo)) rerr("contour: the formula is constant over the region");
      std::vector<double> levels;
      if (d.lev) {
        Arr A;
        A.arity = d.lev->arity;
        buildArr(*d.lev, A);
        levels = A.d;
      } else {
        int k = std::max(1, std::min((int)exNum(o, X_LEVELS, 8), 60));
        for (int i = 1; i <= k; i++) levels.push_back(lo + (hi - lo) * (double)i / (double)(k + 1));
      }
      std::string cm = "viridis";
      exStr(o, X_CMAP, cm);
      bool rev = false;
      int cid = cmapFind(cm, rev);
      if (cid < 0) rerr("unknown colour map '" + cm + "'");
      double vmin = exFlag(o, X_VMIN) ? exNum(o, X_VMIN, lo) : lo, vmax = exFlag(o, X_VMAX) ? exNum(o, X_VMAX, hi) : hi;
      if (!(vmax > vmin)) vmax = vmin + 1;
      bool first = true;
      for (double lv : levels) {
        if (!fin(lv)) continue;
        Series T = S;
        T.type = "series";
        T.x.clear(); T.y.clear();
        marchLevel(g, n, n, lv, xa, xb, ya, yb, T.x, T.y);
        if (T.x.empty()) continue;
        if (!S.colorSet) { T.st.stroke = cmapAt(cid, rev, clamp01((lv - vmin) / (vmax - vmin))); T.colorSet = true; }
        if (!first) T.label.clear();
        first = false;
        T.cmap = cid; T.cmapRev = rev; T.cbLo = vmin; T.cbHi = vmax;
        T.cidx = chartCur_->colorCount;
        chartCur_->series.push_back(std::move(T));
      }
      chartCur_->colorCount++;
      chartCur_->consumed = true;
      return;
    }
    if (S.type == "slope" || S.type == "quiver") {
      needLimits();
      int ny = n;
      double sx = (xb - xa) / (double)n, sy = (yb - ya) / (double)ny;
      for (int j = 0; j < ny; j++) for (int i = 0; i < n; i++) {
        double x = xa + (i + 0.5) * sx, y = ya + (j + 0.5) * sy;
        vars_[(size_t)d.slot] = x; vars_[(size_t)d.slot2] = y;
        double a = eval(d.f), b = S.type == "quiver" ? eval(d.f2) : 0;
        if (S.type == "slope") { b = a; a = 1; }
        if (!fin(a) || !fin(b)) continue;
        S.x.push_back(x); S.y.push_back(y); S.dx.push_back(a); S.dy.push_back(b);
      }
      S.nx = sx; S.ny = sy;
      S.val = exFlag(o, X_LEN) ? exNum(o, X_LEN, 0) : 0;
      S.x.push_back(xa); S.y.push_back(ya); S.dx.push_back(0); S.dy.push_back(0);  // extent for the axes
      S.x.push_back(xb); S.y.push_back(yb); S.dx.push_back(0); S.dy.push_back(0);
      tickWork((long long)n * ny / 4);
      return;
    }
    if (S.type == "ode" || S.type == "ode2") {
      double t0 = eval(d.a), t1 = eval(d.b);
      if (!fin(t0) || !fin(t1) || t0 == t1) rerr("'" + name + "' needs a finite range: from a to b");
      int steps = std::max(1, std::min((int)exNum(o, X_STEPS, 400), 200000));
      double y0 = 0, x0 = 0;
      if (S.type == "ode") y0 = exNum(o, X_Y0, 0);
      else { std::vector<PtItem> one{d.pt}; evalPts(one, pts_); if (pts_.empty()) return; x0 = pts_[0].x; y0 = pts_[0].y; }
      odeSolve(d, S.type == "ode" ? 0 : 1, t0, t1, y0, x0, steps, S.x, S.y);
      S.type = "series";
      return;
    }
    if (S.type == "between") {
      if (!d.data.empty()) {
        Arr A0, A1, A2;
        A0.arity = A1.arity = A2.arity = 1;
        buildArr(*d.data[0], A0); buildArr(*d.data[1], A1); buildArr(*d.data[2], A2);
        size_t m = std::min(A0.d.size(), std::min(A1.d.size(), A2.d.size()));
        S.x.assign(A0.d.begin(), A0.d.begin() + (long)m);
        S.y.assign(A1.d.begin(), A1.d.begin() + (long)m);
        S.z.assign(A2.d.begin(), A2.d.begin() + (long)m);
      } else {
        double a = eval(d.a), b = eval(d.b);
        if (!fin(a) || !fin(b) || a == b) rerr("'between' needs a finite range: from a to b");
        int ns = std::max(2, std::min((int)exNum(o, X_SAMPLES, 200), 100000));
        for (int i = 0; i < ns; i++) {
          double x = a + (b - a) * i / (ns - 1);
          vars_[(size_t)d.slot] = x;
          S.x.push_back(x); S.y.push_back(eval(d.f)); S.z.push_back(eval(d.f2));
        }
        tickWork(ns);
      }
      S.hasZ = true;
      return;
    }
    if (S.type == "box") {
      for (size_t gi = 0; gi < d.data.size(); gi++) {
        Arr A;
        A.arity = d.data[gi]->arity;
        buildArr(*d.data[gi], A);
        std::vector<double> v;
        for (double x : A.d) if (fin(x)) v.push_back(x);
        if (v.empty()) { S.dx.insert(S.dx.end(), 5, NAN); continue; }
        std::sort(v.begin(), v.end());
        double q1 = quantileOf(v, 0.25), md = quantileOf(v, 0.5), q3 = quantileOf(v, 0.75), iqr = q3 - q1;
        double lo = v.front(), hi = v.back();
        double wlo = q1, whi = q3;
        for (double x : v) if (x >= q1 - 1.5 * iqr) { wlo = x; break; }
        for (size_t k = v.size(); k-- > 0;) if (v[k] <= q3 + 1.5 * iqr) { whi = v[k]; break; }
        (void)lo; (void)hi;
        S.dx.push_back(wlo); S.dx.push_back(q1); S.dx.push_back(md); S.dx.push_back(q3); S.dx.push_back(whi);
        for (double x : v) if (x < wlo || x > whi) { S.dy.push_back((double)gi + 1); S.dy.push_back(x); }
        S.x.push_back((double)gi + 1);
        S.y.push_back(md);
      }
      S.barw = exNum(o, X_BARW, 0.5);
      tickWork((long long)d.data.size() * 64);
      return;
    }
    if (S.type == "heatmap") {
      long W, H;
      std::vector<float> v;
      if (d.heatArr >= 0) {
        const Arr& A = arrs_[(size_t)d.heatArr];
        if (A.cols <= 0) rerr("heatmap: the matrix is empty");
        W = A.cols; H = (long)(A.d.size() / (size_t)A.cols);
        if (!hx) { xa = 0; xb = (double)W; hx = true; }
        if (!hy) { ya = 0; yb = (double)H; hy = true; }
        v.resize(A.d.size());
        // row 0 is drawn at the bottom, so the row number is the y coordinate (like the formula form)
        for (long r = 0; r < H; r++) for (long c = 0; c < W; c++) {
          double q = A.d[(size_t)(r * W + c)];
          v[(size_t)((H - 1 - r) * W + c)] = fin(q) ? (float)q : NAN;
        }
      } else {
        needLimits();
        W = H = n;
        if (exFlag(o, X_NSAMP) == false) W = H = 120;
        v.resize((size_t)W * (size_t)H);
        tickWork((long long)W * H / 8);
        std::vector<double> xsr((size_t)W), rowv((size_t)W);
        for (long c = 0; c < W; c++) xsr[(size_t)c] = xa + (xb - xa) * ((double)c + 0.5) / (double)W;
        for (long r = 0; r < H; r++) {
          vars_[(size_t)d.slot2] = yb - (yb - ya) * ((double)r + 0.5) / (double)H;
          evalMany(d.f, d.slot, xsr.data(), (size_t)W, rowv.data());
          for (long c = 0; c < W; c++) { double q = rowv[(size_t)c]; v[(size_t)(r * W + c)] = fin(q) ? (float)q : NAN; }
        }
      }
      if ((double)W * (double)H > 25e6) rerr("heatmap is too large (limit: 25 million cells)");
      double lo = 1e300, hi = -1e300;
      for (float q : v) if (q == q) { lo = std::min(lo, (double)q); hi = std::max(hi, (double)q); }
      double vmin = exFlag(o, X_VMIN) ? exNum(o, X_VMIN, lo) : (lo < 1e300 ? lo : 0), vmax = exFlag(o, X_VMAX) ? exNum(o, X_VMAX, hi) : (hi > -1e300 ? hi : 1);
      if (!(vmax > vmin)) vmax = vmin + 1;
      std::string cm = "viridis";
      exStr(o, X_CMAP, cm);
      bool rev = false;
      int cid = cmapFind(cm, rev);
      if (cid < 0) rerr("unknown colour map '" + cm + "' (try viridis, magma, plasma, inferno, turbo; add _r to reverse)");
      S.imgName = emitIndexedImage(v, W, H, vmin, vmax, cid, rev, exFlag(o, X_SMOOTHIMG));
      S.cmap = cid; S.cmapRev = rev; S.cbLo = vmin; S.cbHi = vmax;
      S.x.push_back(xa); S.x.push_back(xb); S.y.push_back(ya); S.y.push_back(yb);
      return;
    }
  }

  // ------------------------------------------------------------- images and colour bars
  // an 8-bit indexed PDF image (rows top to bottom); returns the resource name
  std::string emitIndexedImage(const std::vector<float>& v, long W, long H, double vmin, double vmax, int cid, bool rev, bool interp) {
    std::string data;
    data.resize(v.size());
    double inv = 254.0 / (vmax - vmin);
    for (size_t i = 0; i < v.size(); i++) {
      float x = v[i];
      if (x != x) { data[i] = (char)255; continue; }
      double t = ((double)x - vmin) * inv;
      data[i] = (char)(unsigned char)(t < 0 ? 0 : t > 254 ? 254 : (int)(t + 0.5));
    }
    static const char* HX = "0123456789abcdef";
    std::string pal = "<";
    for (int i = 0; i < 256; i++) {
      Color c = i == 255 ? Color{1, 1, 1} : cmapAt(cid, rev, i / 254.0);
      int rgb[3] = {(int)std::lround(clamp01(c.r) * 255), (int)std::lround(clamp01(c.g) * 255), (int)std::lround(clamp01(c.b) * 255)};
      for (int k = 0; k < 3; k++) { pal += HX[rgb[k] >> 4]; pal += HX[rgb[k] & 15]; }
    }
    pal += ">";
    char hb[512];
    snprintf(hb, sizeof hb, "/Type /XObject /Subtype /Image /Width %ld /Height %ld /BitsPerComponent 8 /Interpolate %s /ColorSpace [/Indexed /DeviceRGB 255 ",
             W, H, interp ? "true" : "false");
    std::string body = std::string(hb) + pal + "]\n" + data;
    std::string name = "I" + std::to_string(++imgSeq_);
    res_.push_back(Res{'i', name, "TPi" + hash16(body), std::move(body)});
    return name;
  }
  // the unit square of the image is mapped onto the parallelogram o, o + ux, o + uy (device units)
  void placeImageAffine(const std::string& name, Pt o, Pt ux, Pt uy) {
    flushBatch();
    body_ += "q ";
    nm(body_, ux.x - o.x); body_ += ' '; nm(body_, ux.y - o.y); body_ += ' ';
    nm(body_, uy.x - o.x); body_ += ' '; nm(body_, uy.y - o.y); body_ += ' ';
    nm(body_, o.x); body_ += ' '; nm(body_, o.y);
    body_ += " cm /" + name + " Do Q\n";
    for (int i = 0; i < 4; i++) { Pt q{o.x + (i & 1 ? ux.x - o.x : 0) + (i & 2 ? uy.x - o.x : 0), o.y + (i & 1 ? ux.y - o.y : 0) + (i & 2 ? uy.y - o.y : 0)}; bb(q.x, q.y, 0); }
  }
  // the value range a series colours with: heat maps and contours keep theirs; scatter markers coloured by a third list use that list
  bool seriesColourRange(const Series& S, double& lo, double& hi) const {
    if (S.cmap < 0) return false;
    if (S.type == "scatter" && S.hasZ) {
      lo = 1e300; hi = -1e300;
      for (double z : S.z) if (fin(z)) { lo = std::min(lo, z); hi = std::max(hi, z); }
      if (fin(S.vmin)) lo = S.vmin;
      if (fin(S.vmax)) hi = S.vmax;
      if (!(lo <= hi)) return false;
      if (!(hi > lo)) hi = lo + 1;
      return true;
    }
    lo = S.cbLo; hi = S.cbHi;
    return hi > lo;
  }
  // a vertical colour bar with ticks: left edge xl, from y0 to y1, width bw (all in points)
  void colorbarBox(double xl, double Y0, double Y1, double bw, int cmap, bool rev, double lo, double hi, const std::string& font, const Style& cst, const std::string& title) {
    std::vector<float> v(256);
    for (int i = 0; i < 256; i++) v[(size_t)i] = (float)(255 - i);
    std::string nameI = emitIndexedImage(v, 1, 256, 0, 255, cmap, rev, true);
    placeImageAffine(nameI, Pt{xl, Y0}, Pt{xl + bw, Y0}, Pt{xl, Y1});
    Path F;
    F.m(xl, Y0); F.l(xl + bw, Y0); F.l(xl + bw, Y1); F.l(xl, Y1); F.z();
    Style fs;
    fs.stroke = cst.colorSet ? cst.stroke : Color{0, 0, 0};
    fs.lw = 0.5;
    paint(F, fs);
    Axis a;
    makeAxis(a, false, true, lo, hi, 5);
    Path T;
    for (double tv : a.major) {
      double f = (tv - lo) / (hi - lo);
      if (!(f >= -1e-9 && f <= 1 + 1e-9)) continue;
      double y = Y0 + (Y1 - Y0) * f;
      T.m(xl + bw, y); T.l(xl + bw + 2.5, y);
      Label L;
      L.x = xl + bw + 4; L.y = y; L.fx = 0; L.fy = 50; L.text = tickText(tv, a, ""); L.font = font;
      double ly = L.y;
      labels_.push_back(std::move(L));
      bb(xl + bw + 4, ly, 0);
    }
    if (!T.t.empty()) paint(T, fs);
    if (!title.empty()) {
      Label L;
      L.x = xl + bw / 2; L.y = Y1 + 5; L.fx = 50; L.fy = 0; L.text = title; L.font = font;
      double lx = L.x, ly = L.y;
      labels_.push_back(std::move(L));
      bb(lx, ly, 0);
    }
  }
  void drawColorbar(const ChartCtx& C, const OptSet& o, double X1, double Y0, double Y1, const std::string& font, const Style& cst) {
    const Series* src = nullptr;
    double cbLo = 0, cbHi = 1;
    for (const Series& S : C.series) if (seriesColourRange(S, cbLo, cbHi)) { src = &S; break; }
    if (!src) return;
    std::string cl;
    exStr(o, X_CLABEL, cl);
    colorbarBox(X1 + 10, Y0, Y1, 9, src->cmap, src->cmapRev, cbLo, cbHi, font, cst, cl);
  }

  // ------------------------------------------------------------- drawing
  template <class MX, class MY, class DD>
  bool drawSeriesExt(const Series& S, MX mapx, MY mapy, DD D, bool markersOnly) {
    Color col = S.colorSet ? S.st.stroke : palette(S.cidx);
    double lw = S.st.lw == cur_.lw ? 1.0 : S.st.lw;
    Style ls = S.st;
    ls.stroke = col; ls.lw = lw; ls.fillOn = false; ls.cap = 1; ls.join = 1;
    if (S.type == "quiver" || S.type == "slope") {
      if (markersOnly) return true;
      size_t n = S.x.size() >= 2 ? S.x.size() - 2 : 0;  // the last two entries only give the extent
      if (n == 0) return true;
      auto dev = [&](double x, double y) { return D(mapx(x), mapy(y)); };
      // arrow length in device units: the longest one fills 85% of the grid cell, or the user's len=
      Pt c0 = dev(S.x[0], S.y[0]), cx = dev(S.x[0] + S.nx, S.y[0]), cy = dev(S.x[0], S.y[0] + S.ny);
      double cell = std::min(std::hypot(cx.x - c0.x, cx.y - c0.y), std::hypot(cy.x - c0.x, cy.y - c0.y));
      if (!(cell > 0) || !fin(cell)) return true;
      double L = S.val > 0 ? S.val : cell * 0.8;
      double hx = (S.nx) * 1e-3, hy = (S.ny) * 1e-3;
      double maxMag = 0;
      std::vector<Pt> dir(n);
      std::vector<double> mag(n, 0);
      for (size_t i = 0; i < n; i++) {
        Pt a = dev(S.x[i], S.y[i]);
        double ux, uy;
        if (S.type == "slope") { ux = S.dx[i] * hx; uy = S.dy[i] * hx; (void)hy; }
        else { double m = std::hypot(S.dx[i], S.dy[i]); if (m == 0) { dir[i] = Pt{0, 0}; continue; } ux = S.dx[i] / m * hx; uy = S.dy[i] / m * hx; }
        Pt b = dev(S.x[i] + ux, S.y[i] + uy);
        double dd = std::hypot(b.x - a.x, b.y - a.y);
        if (!(dd > 0) || !fin(dd)) continue;
        dir[i] = Pt{(b.x - a.x) / dd, (b.y - a.y) / dd};
        mag[i] = S.type == "quiver" ? std::hypot(S.dx[i], S.dy[i]) : 1;
        maxMag = std::max(maxMag, mag[i]);
      }
      if (!(maxMag > 0)) return true;
      Path P;
      for (size_t i = 0; i < n; i++) {
        if (mag[i] <= 0) continue;
        Pt a = dev(S.x[i], S.y[i]);
        double len = L * (S.type == "quiver" ? mag[i] / maxMag : 1.0);
        Pt t0{a.x - dir[i].x * len / 2, a.y - dir[i].y * len / 2}, t1{a.x + dir[i].x * len / 2, a.y + dir[i].y * len / 2};
        P.m(t0.x, t0.y); P.l(t1.x, t1.y);
        if (S.type == "quiver") {
          double hl = std::min(4.0, len * 0.35), ang = 0.45;
          for (int sgn = -1; sgn <= 1; sgn += 2) {
            double ca = std::cos(ang * sgn), sa = std::sin(ang * sgn);
            Pt bd{-(dir[i].x * ca - dir[i].y * sa), -(dir[i].x * sa + dir[i].y * ca)};
            P.m(t1.x, t1.y); P.l(t1.x + bd.x * hl, t1.y + bd.y * hl);
          }
        }
      }
      ls.lw = std::min(lw, 0.8);
      if (!P.t.empty()) paint(P, ls);
      return true;
    }
    if (S.type == "between") {
      if (markersOnly) return true;
      size_t n = std::min(S.x.size(), std::min(S.y.size(), S.z.size()));
      Path A;
      std::vector<Pt> up;
      bool open = false;
      auto close = [&]() {
        for (size_t k = up.size(); k-- > 0;) A.l(up[k].x, up[k].y);
        if (open) A.z();
        up.clear();
        open = false;
      };
      for (size_t i = 0; i < n; i++) {
        double fx = mapx(S.x[i]), f0 = mapy(S.y[i]), f1 = mapy(S.z[i]);
        if (!fin(fx) || !fin(f0) || !fin(f1)) { close(); continue; }
        Pt lo = D(fx, f0), hi = D(fx, f1);
        if (!open) { A.m(lo.x, lo.y); open = true; } else A.l(lo.x, lo.y);
        up.push_back(hi);
      }
      close();
      Style as = S.st;
      as.strokeOn = false;
      if (!S.st.fillOn) { as.fillOn = true; as.fill = col; as.fa = 0.3; }
      if (!A.t.empty()) paint(A, as);
      return true;
    }
    if (S.type == "box") {
      if (markersOnly) return true;
      size_t g = S.dx.size() / 5;
      double w = S.barw > 0 ? S.barw : 0.5;
      Color fillc = S.st.fillOn ? S.st.fill : col;
      Style bs;
      bs.fillOn = true; bs.fill = mixTo(fillc, 0.7, Color{1, 1, 1});
      bs.strokeOn = true; bs.stroke = mixTo(fillc, 0.3, Color{0, 0, 0}); bs.lw = 0.7; bs.join = 0;
      Path L;
      for (size_t i = 0; i < g; i++) {
        const double* q = &S.dx[i * 5];
        if (!fin(q[0]) || !fin(q[4])) continue;
        double c = (double)i + 1, xa = mapx(c - w / 2), xb = mapx(c + w / 2), xm = mapx(c);
        double f0 = mapy(q[0]), f1 = mapy(q[1]), f2 = mapy(q[2]), f3 = mapy(q[3]), f4 = mapy(q[4]);
        if (!fin(xa) || !fin(xb) || !fin(f0) || !fin(f1) || !fin(f2) || !fin(f3) || !fin(f4)) continue;
        Pt a = D(xa, f1), b = D(xb, f3);
        Path R;
        R.m(a.x, a.y); R.l(b.x, a.y); R.l(b.x, b.y); R.l(a.x, b.y); R.z();
        paint(R, bs);
        Pt m0 = D(xa, f2), m1 = D(xb, f2);
        L.m(m0.x, m0.y); L.l(m1.x, m1.y);
        Pt lo0 = D(xm, f1), lo1 = D(xm, f0), hi0 = D(xm, f3), hi1 = D(xm, f4);
        L.m(lo0.x, lo0.y); L.l(lo1.x, lo1.y); L.m(hi0.x, hi0.y); L.l(hi1.x, hi1.y);
        Pt c0 = D(mapx(c - w / 4), f0), c1 = D(mapx(c + w / 4), f0), d0 = D(mapx(c - w / 4), f4), d1 = D(mapx(c + w / 4), f4);
        L.m(c0.x, c0.y); L.l(c1.x, c1.y); L.m(d0.x, d0.y); L.l(d1.x, d1.y);
      }
      Style ms = bs;
      ms.fillOn = false;
      ms.lw = 0.9;
      if (!L.t.empty()) paint(L, ms);
      for (size_t k = 0; k + 1 < S.dy.size(); k += 2) {
        double fx = mapx(S.dy[k]), fy = mapy(S.dy[k + 1]);
        if (!fin(fx) || !fin(fy)) continue;
        drawMarker("O", D(fx, fy), 2.0, bs.stroke, true, 0.6);
      }
      return true;
    }
    if (S.type == "heatmap") {
      if (markersOnly || S.imgName.empty() || S.x.size() < 2 || S.y.size() < 2) return true;
      double fx0 = mapx(S.x[0]), fx1 = mapx(S.x[1]), fy0 = mapy(S.y[0]), fy1 = mapy(S.y[1]);
      if (!fin(fx0) || !fin(fx1) || !fin(fy0) || !fin(fy1)) return true;
      placeImageAffine(S.imgName, D(fx0, fy0), D(fx1, fy0), D(fx0, fy1));
      return true;
    }
    return false;
  }
