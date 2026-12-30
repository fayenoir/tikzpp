// raster.inc - heatmaps and fractals, included inside class Engine.
//
//   image (0,0) (4,3) 400 300 sin(3*x)*cos(2*y) cmap=viridis        value of x and y per pixel
//   image (0,0) (4,3) data grid 20 cmap=magma                         a row-major array with 20 columns
//   image (0,0) (4,3) 800 600 mandelbrot iter=300 cmap=turbo          escape-time fractals, computed in C++
//   image (0,0) (4,3) 800 600 julia (-0.8,0.156) xlim=-1.6..1.6 ylim=-1..1
//
// The picture is an 8-bit indexed PDF image: one byte per pixel plus a 256-colour palette.

  struct ImgData {
    int mode = 0;  // 0 formula, 1 array, 2 mandelbrot, 3 julia
    Code pw, ph, f, cols;
    int sx = -1, sy = -1;  // slots of x and y
    int arr = -1;
    PtItem julia;
  };
  void parseImage(Stmt& s) {
    s.k = SK_IMAGE;
    auto d = std::make_shared<ImgData>();
    s.pts.push_back(parsePt());
    s.pts.push_back(parsePt());
    if (isId("data")) {
      p++;
      d->mode = 1;
      if (pk().t != T_ID || !syms_.count(pk().s) || !syms_[pk().s].arr || syms_[pk().s].arity != 1) perr("'image ... data' needs the name of a list of numbers");
      d->arr = syms_[pk().s].slot;
      p++;
      d->cols = expr();
    } else {
      d->pw = expr();
      d->ph = expr();
      if (isId("mandelbrot")) { p++; d->mode = 2; }
      else if (isId("julia")) {
        p++;
        d->mode = 3;
        d->julia = parsePt();
      } else {
        Scope sa, sb;
        d->sx = pushVar("x", sa);
        d->sy = pushVar("y", sb);
        d->f = exprWhole();
        popVar(sb);
        popVar(sa);
      }
    }
    parseOpts(s.opt, bit(X_CMAP) | bit(X_VMIN) | bit(X_VMAX) | bit(X_SMOOTHIMG) | bit(X_ITER) | bit(X_XLIM) | bit(X_YLIM));
    s.ext = d;
  }
  int imgSeq_ = 0;
  void execImage(const Stmt& s) {
    tickWork(1);
    if (analysis_) return;
    const ImgData& d = *static_cast<const ImgData*>(s.ext.get());
    evalPts(s.pts, pts_);
    if (pts_.size() < 2) return;
    Pt a = pts_[0], b = pts_[1];
    std::vector<Pt> juliaC;
    if (d.mode == 3) { std::vector<PtItem> one{d.julia}; evalPts(one, juliaC); evalPts(s.pts, pts_); a = pts_[0]; b = pts_[1]; }
    long W = 0, H = 0;
    std::vector<float> v;
    const float NO = NAN;
    if (d.mode == 1) {
      const Arr& A = arrs_[(size_t)d.arr];
      double cc = eval(d.cols);
      if (!fin(cc) || cc < 1 || cc > 1e6) rerr("'image ... data' needs a column count of at least 1");
      W = (long)cc;
      H = (long)(A.d.size() / (size_t)W);
      if (H < 1) rerr("the list has fewer values than one row of " + std::to_string(W));
      if ((double)W * (double)H > 25e6) rerr("image is too large (limit: 25 million pixels)");
      v.resize((size_t)W * (size_t)H);
      for (long r = 0; r < H; r++) for (long c = 0; c < W; c++) {
        double x = A.d[(size_t)(r * W + c)];
        v[(size_t)(r * W + c)] = fin(x) ? (float)x : NO;
      }
    } else {
      double pw = eval(d.pw), ph = eval(d.ph);
      if (!fin(pw) || !fin(ph) || pw < 1 || ph < 1) rerr("image size must be at least 1 x 1 pixels");
      if (pw * ph > 25e6) rerr("image is too large (limit: 25 million pixels)");
      W = (long)pw; H = (long)ph;
      v.resize((size_t)W * (size_t)H);
      double x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
      if (d.mode == 0) {
        tickWork((long long)W * (long long)H / 8 + 1);
        std::vector<double> xsRow, rowOut;
        for (long r = 0; r < H; r++) {
          vars_[(size_t)d.sy] = y1 - (y1 - y0) * ((double)r + 0.5) / (double)H;
          if ((long)xsRow.size() != W) {
            xsRow.resize((size_t)W);
            rowOut.resize((size_t)W);
            for (long c = 0; c < W; c++) xsRow[(size_t)c] = x0 + (x1 - x0) * ((double)c + 0.5) / (double)W;
          }
          evalMany(d.f, d.sx, xsRow.data(), (size_t)W, rowOut.data());  // a whole row of pixels per pass
          for (long c = 0; c < W; c++) { double x = rowOut[(size_t)c]; v[(size_t)(r * W + c)] = fin(x) ? (float)x : NO; }
          if ((r & 63) == 0) tickWork(W / 4 + 1);
        }
      } else {
        double wx0 = d.mode == 2 ? -2.2 : -1.6, wx1 = d.mode == 2 ? 0.8 : 1.6, wy0 = d.mode == 2 ? -1.2 : -1.2, wy1 = d.mode == 2 ? 1.2 : 1.2;
        if (const Extra* e = findEx(s.opt, X_XLIM)) { wx0 = eval(e->c); wx1 = eval(e->c2); }
        if (const Extra* e = findEx(s.opt, X_YLIM)) { wy0 = eval(e->c); wy1 = eval(e->c2); }
        if (!(fin(wx0) && fin(wx1) && fin(wy0) && fin(wy1))) rerr("bad window for the fractal");
        int maxit = (int)exNum(s.opt, X_ITER, 200);
        maxit = std::max(1, std::min(maxit, 100000));
        double jr = juliaC.empty() ? 0 : juliaC[0].x, ji = juliaC.empty() ? 0 : juliaC[0].y;
        fractal(v, W, H, d.mode == 3, wx0, wx1, wy0, wy1, maxit, jr, ji);
        tickWork((long long)W * (long long)H / 4);
      }
    }
    // normalise
    double vmin = exFlag(s.opt, X_VMIN) ? exNum(s.opt, X_VMIN, 0) : NAN, vmax = exFlag(s.opt, X_VMAX) ? exNum(s.opt, X_VMAX, 1) : NAN;
    if (!fin(vmin) || !fin(vmax)) {
      double lo = 1e300, hi = -1e300;
      for (float x : v) if (x == x) { lo = std::min(lo, (double)x); hi = std::max(hi, (double)x); }
      if (!fin(vmin)) vmin = lo < 1e300 ? lo : 0;
      if (!fin(vmax)) vmax = hi > -1e300 ? hi : 1;
    }
    if (!(vmax > vmin)) vmax = vmin + 1;
    std::string cm = "viridis";
    exStr(s.opt, X_CMAP, cm);
    bool rev = false;
    int cid = cmapFind(cm, rev);
    if (cid < 0) rerr("unknown colour map '" + cm + "' (try viridis, magma, plasma, inferno, turbo; add _r to reverse)");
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
      Color c = i == 255 ? Color{0, 0, 0} : cmapAt(cid, rev, i / 254.0);
      int rgb[3] = {(int)std::lround(clamp01(c.r) * 255), (int)std::lround(clamp01(c.g) * 255), (int)std::lround(clamp01(c.b) * 255)};
      for (int k = 0; k < 3; k++) { pal += HX[rgb[k] >> 4]; pal += HX[rgb[k] & 15]; }
    }
    pal += ">";
    char hb[512];
    snprintf(hb, sizeof hb, "/Type /XObject /Subtype /Image /Width %ld /Height %ld /BitsPerComponent 8 /Interpolate %s /ColorSpace [/Indexed /DeviceRGB 255 ",
             W, H, exFlag(s.opt, X_SMOOTHIMG) ? "true" : "false");
    std::string body = std::string(hb) + pal + "]\n" + data;
    std::string name = "I" + std::to_string(++imgSeq_);
    res_.push_back(Res{'i', name, "TPi" + hash16(body), std::move(body)});
    // placement: the unit square is mapped onto the rectangle spanned by the two corners
    double ux0 = std::min(a.x, b.x), ux1 = std::max(a.x, b.x), uy0 = std::min(a.y, b.y), uy1 = std::max(a.y, b.y);
    Pt o = tp(Pt{ux0, uy0});
    double dx = ux1 - ux0, dy = uy1 - uy0;
    flushBatch();
    body_ += "q ";
    nm(body_, M_.a * dx); body_ += ' '; nm(body_, M_.b * dx); body_ += ' '; nm(body_, M_.c * dy); body_ += ' '; nm(body_, M_.d * dy); body_ += ' ';
    nm(body_, o.x); body_ += ' '; nm(body_, o.y);
    body_ += " cm /" + name + " Do Q\n";
    for (int i = 0; i < 4; i++) { Pt q = tp(Pt{i & 1 ? ux1 : ux0, i & 2 ? uy1 : uy0}); bb(q.x, q.y, 0); }
  }
  // escape-time fractals: value = smooth iteration count, NaN inside the set
  void fractal(std::vector<float>& out, long W, long H, bool julia, double x0, double x1, double y0, double y1, int maxit, double jr, double ji) {
    const double LOG2 = std::log(2.0);
    for (long r = 0; r < H; r++) {
      double ci = y1 - (y1 - y0) * ((double)r + 0.5) / (double)H;
      float* row = &out[(size_t)(r * W)];
      for (long c = 0; c < W; c++) {
        double cr = x0 + (x1 - x0) * ((double)c + 0.5) / (double)W;
        double zr, zi, kr, ki;
        if (julia) { zr = cr; zi = ci; kr = jr; ki = ji; } else { zr = 0; zi = 0; kr = cr; ki = ci; }
        if (!julia) {  // main cardioid and period-2 bulb are inside
          double q = (cr - 0.25) * (cr - 0.25) + ci * ci;
          if (q * (q + (cr - 0.25)) <= 0.25 * ci * ci || (cr + 1) * (cr + 1) + ci * ci <= 0.0625) { row[c] = NAN; continue; }
        }
        double zr2 = zr * zr, zi2 = zi * zi;
        int it = 0;
        while (zr2 + zi2 <= 256.0 && it < maxit) {
          zi = 2 * zr * zi + ki;
          zr = zr2 - zi2 + kr;
          zr2 = zr * zr; zi2 = zi * zi;
          it++;
        }
        if (it >= maxit) row[c] = NAN;
        else row[c] = (float)(it + 1 - std::log(std::log(zr2 + zi2) / 2) / LOG2);
      }
    }
  }
