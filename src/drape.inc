// drape.inc - 2D drawings laid over 3D surfaces (0.4.1). Included inside class Engine.
//
//   surface sin(x)*cos(y) x=-3..3 y=-3..3 name=hill
//   drape hill { fill red!40 circle (0,0) 1  line (-3,-3) (3,3) lw=1.2  text (0,2) "hello" }
//
// The block is ordinary 2D drawing in the surface's own coordinates (x and y of a z=f(x,y) surface, u and v of a parametric one,
// longitude and latitude in degrees on a sphere). Every shape is cut along the triangles of the surface and laid on them exactly,
// so it follows every bend, is lit like the surface (shadows and highlights included), and is hidden where the surface is.

  struct DShape { Path P; Style st; };
  struct DLabel { double u = 0, v = 0, dx = 0, dy = 0, rot = 0; int fx = 50, fy = 50; std::string text, font; Style st; };
  bool drapeOn_ = false;
  std::vector<DShape> dsh_;
  std::vector<DLabel> dlab_;
  void drapeCapture(Path& P, const Style& st) {
    for (double v : P.x) if (!fin(v) || std::fabs(v) > 1e7) { skipped_++; return; }
    DShape d;
    d.P = P; d.st = st;
    double inv = 1.0 / S_;
    for (double& x : d.P.x) x *= inv;  // back to the coordinates the block was written in
    dsh_.push_back(std::move(d));
    if (dsh_.size() > 2000000) rerr("drape: too many shapes");
  }
  void drapeLabel(Pt bp, const std::string& text, const Style& st, int fx, int fy, double dx, double dy, const std::string& font, double rot) {
    DLabel l;
    l.u = bp.x / S_; l.v = bp.y / S_; l.dx = dx; l.dy = dy; l.rot = rot; l.fx = fx; l.fy = fy; l.text = text; l.font = font; l.st = st;
    dlab_.push_back(std::move(l));
  }

  typedef std::array<double, 2> P2;
  struct Ring { std::vector<P2> p; bool closed = false; };
  void flattenPath(const Path& P, std::vector<Ring>& out) {
    size_t xi = 0;
    P2 cur{{0, 0}}, start{{0, 0}};
    Ring* r = nullptr;
    for (uint8_t t : P.t) {
      switch (t) {
        case 0: out.emplace_back(); r = &out.back(); cur = start = P2{{P.x[xi], P.x[xi + 1]}}; xi += 2; r->p.push_back(cur); break;
        case 1: { if (!r) { out.emplace_back(); r = &out.back(); r->p.push_back(cur); } cur = P2{{P.x[xi], P.x[xi + 1]}}; xi += 2; r->p.push_back(cur); break; }
        case 2: {
          if (!r) { out.emplace_back(); r = &out.back(); r->p.push_back(cur); }
          P2 c1{{P.x[xi], P.x[xi + 1]}}, c2{{P.x[xi + 2], P.x[xi + 3]}}, e{{P.x[xi + 4], P.x[xi + 5]}};
          xi += 6;
          for (int k = 1; k <= 14; k++) {
            double u = k / 14.0, w = 1 - u;
            r->p.push_back(P2{{w * w * w * cur[0] + 3 * w * w * u * c1[0] + 3 * w * u * u * c2[0] + u * u * u * e[0],
                               w * w * w * cur[1] + 3 * w * w * u * c1[1] + 3 * w * u * u * c2[1] + u * u * u * e[1]}});
          }
          cur = e;
          break;
        }
        default: if (r) { r->closed = true; cur = start; r = nullptr; } break;
      }
    }
  }
  struct TriMap {
    int item = -1;
    double ax = 0, ay = 0, m00 = 0, m01 = 0, m10 = 0, m11 = 0, sgn = 1;
    double uv[3][2];
    Vx c[3];
  };
  bool hostTri(const Host& H, int i, int j, int t, TriMap& T) {
    static const int TT[2][2][3] = {{{0, 1, 2}, {0, 2, 3}}, {{0, 1, 3}, {1, 2, 3}}};
    size_t cell = (size_t)i * (size_t)H.nv + (size_t)j;
    int k = H.cellTri[cell * 2 + (size_t)t];
    if (k < 0 || k >= (int)items_.size()) return false;
    const int* c = TT[H.diag[cell]][t];
    static const int di[4] = {0, 1, 1, 0}, dj[4] = {0, 0, 1, 1};
    for (int q = 0; q < 3; q++) {
      T.uv[q][0] = H.u0 + (H.u1 - H.u0) * (i + di[c[q]]) / H.nu;
      T.uv[q][1] = H.v0 + (H.v1 - H.v0) * (j + dj[c[q]]) / H.nv;
      T.c[q] = items_[(size_t)k].v[(size_t)q];
    }
    T.item = k;
    double e1x = T.uv[1][0] - T.uv[0][0], e1y = T.uv[1][1] - T.uv[0][1], e2x = T.uv[2][0] - T.uv[0][0], e2y = T.uv[2][1] - T.uv[0][1];
    double det = e1x * e2y - e1y * e2x;
    if (!(std::fabs(det) > 1e-300)) return false;
    T.ax = T.uv[0][0]; T.ay = T.uv[0][1];
    T.m00 = e2y / det; T.m01 = -e2x / det; T.m10 = -e1y / det; T.m11 = e1x / det;
    T.sgn = det > 0 ? 1 : -1;
    return true;
  }
  Vx mapPt(const TriMap& T, double u, double v) const {
    double du = u - T.ax, dv = v - T.ay;
    double l1 = T.m00 * du + T.m01 * dv, l2 = T.m10 * du + T.m11 * dv, l0 = 1 - l1 - l2;
    Vx r;
    for (size_t k = 0; k < 3; k++) r.p[k] = l0 * T.c[0].p[k] + l1 * T.c[1].p[k] + l2 * T.c[2].p[k];
    V3 nn;
    for (size_t k = 0; k < 3; k++) nn[k] = l0 * T.c[0].n[k] + l1 * T.c[1].n[k] + l2 * T.c[2].n[k];
    r.n = v3len(nn) > 1e-9 ? v3unit(nn) : T.c[0].n;
    r.s = l0 * T.c[0].s + l1 * T.c[1].s + l2 * T.c[2].s;
    return r;
  }
  // polygon clipped to a triangle (both in the plane of the drawing)
  static void clipToTri(const std::vector<P2>& in, const TriMap& T, std::vector<P2>& out) {
    std::vector<P2> a = in, b;
    for (int e = 0; e < 3 && !a.empty(); e++) {
      const double* p0 = T.uv[e]; const double* p1 = T.uv[(e + 1) % 3];
      auto side = [&](const P2& q) { return T.sgn * ((p1[0] - p0[0]) * (q[1] - p0[1]) - (p1[1] - p0[1]) * (q[0] - p0[0])); };
      b.clear();
      for (size_t i = 0; i < a.size(); i++) {
        const P2& s0 = a[i]; const P2& s1 = a[(i + 1) % a.size()];
        double d0 = side(s0), d1 = side(s1);
        if (d0 >= 0) b.push_back(s0);
        if ((d0 >= 0) != (d1 >= 0)) { double t = d0 / (d0 - d1); b.push_back(P2{{s0[0] + (s1[0] - s0[0]) * t, s0[1] + (s1[1] - s0[1]) * t}}); }
      }
      a.swap(b);
    }
    out = a;
  }
  // segment clipped to a triangle: parameter interval or false
  static bool clipSegTri(const P2& a, const P2& b, const TriMap& T, double& t0, double& t1) {
    t0 = 0; t1 = 1;
    for (int e = 0; e < 3; e++) {
      const double* p0 = T.uv[e]; const double* p1 = T.uv[(e + 1) % 3];
      double f0 = T.sgn * ((p1[0] - p0[0]) * (a[1] - p0[1]) - (p1[1] - p0[1]) * (a[0] - p0[0]));
      double f1 = T.sgn * ((p1[0] - p0[0]) * (b[1] - p0[1]) - (p1[1] - p0[1]) * (b[0] - p0[0]));
      if (f0 < 0 && f1 < 0) return false;
      if (f0 < 0) t0 = std::max(t0, f0 / (f0 - f1));
      else if (f1 < 0) t1 = std::min(t1, f0 / (f0 - f1));
    }
    return t1 > t0 + 1e-12;
  }
  void cellRange(const Host& H, double umin, double umax, double vmin, double vmax, int& i0, int& i1, int& j0, int& j1) const {
    auto idx = [](double x, double a, double b, int n) { return (b == a) ? 0.0 : (x - a) / (b - a) * n; };
    double fi0 = idx(umin, H.u0, H.u1, H.nu), fi1 = idx(umax, H.u0, H.u1, H.nu), fj0 = idx(vmin, H.v0, H.v1, H.nv), fj1 = idx(vmax, H.v0, H.v1, H.nv);
    if (fi0 > fi1) std::swap(fi0, fi1);
    if (fj0 > fj1) std::swap(fj0, fj1);
    i0 = std::max(0, (int)std::floor(fi0)); i1 = std::min(H.nu - 1, (int)std::floor(fi1));
    j0 = std::max(0, (int)std::floor(fj0)); j1 = std::min(H.nv - 1, (int)std::floor(fj1));
  }
  static double ringArea(const std::vector<P2>& p) {
    double a = 0;
    for (size_t i = 0; i < p.size(); i++) { const P2& s = p[i]; const P2& e = p[(i + 1) % p.size()]; a += s[0] * e[1] - e[0] * s[1]; }
    return a / 2;
  }

  void drapeFill(const Host& H, const std::vector<P2>& ring, const Material& dm) {
    if (ring.size() < 3) return;
    double umin = 1e300, umax = -1e300, vmin = 1e300, vmax = -1e300;
    for (const P2& q : ring) { umin = std::min(umin, q[0]); umax = std::max(umax, q[0]); vmin = std::min(vmin, q[1]); vmax = std::max(vmax, q[1]); }
    int i0, i1, j0, j1;
    cellRange(H, umin, umax, vmin, vmax, i0, i1, j0, j1);
    int mat = -1;
    std::vector<P2> cl;
    for (int i = i0; i <= i1; i++) for (int j = j0; j <= j1; j++) for (int t = 0; t < 2; t++) {
      TriMap T;
      if (!hostTri(H, i, j, t, T)) continue;
      clipToTri(ring, T, cl);
      if (cl.size() < 3 || std::fabs(ringArea(cl)) < 1e-18 * std::max(1.0, std::fabs(H.u1 - H.u0) * std::fabs(H.v1 - H.v0))) continue;
      if (mat < 0) mat = addMat(dm);
      std::vector<Vx> v;
      v.reserve(cl.size());
      for (const P2& q : cl) v.push_back(mapPt(T, q[0], q[1]));
      if ((ringArea(cl) > 0) != (T.sgn > 0)) std::reverse(v.begin(), v.end());
      int k = addItem(std::move(v), mat, H.obj, false);
      if (k >= 0) items_[(size_t)k].host = T.item;
    }
  }
  // a polyline in drawing coordinates becomes one 3D polyline lying exactly on the surface (so it strokes, dashes and ends as one line)
  void drapeStroke(const Host& H, const std::vector<P2>& pl, const Style& st) {
    struct Piece { double t0, t1; Vx a, b; };
    std::vector<V3> out;
    auto flush = [&]() { if (out.size() >= 2) addFreeLine(out, st, false); out.clear(); };
    for (size_t s = 0; s + 1 < pl.size(); s++) {
      const P2& a = pl[s]; const P2& b = pl[s + 1];
      if (a[0] == b[0] && a[1] == b[1]) continue;
      int i0, i1, j0, j1;
      cellRange(H, std::min(a[0], b[0]), std::max(a[0], b[0]), std::min(a[1], b[1]), std::max(a[1], b[1]), i0, i1, j0, j1);
      std::vector<Piece> pcs;
      for (int i = i0; i <= i1; i++) for (int j = j0; j <= j1; j++) for (int t = 0; t < 2; t++) {
        TriMap T;
        if (!hostTri(H, i, j, t, T)) continue;
        double t0, t1;
        if (!clipSegTri(a, b, T, t0, t1)) continue;
        pcs.push_back(Piece{t0, t1, mapPt(T, a[0] + (b[0] - a[0]) * t0, a[1] + (b[1] - a[1]) * t0), mapPt(T, a[0] + (b[0] - a[0]) * t1, a[1] + (b[1] - a[1]) * t1)});
      }
      std::sort(pcs.begin(), pcs.end(), [](const Piece& x, const Piece& y) { return x.t0 < y.t0; });
      double end = -1;
      for (const Piece& pc : pcs) {
        if (pc.t1 <= end + 1e-12) continue;  // along a shared edge both triangles report the same stretch
        if (out.empty() || pc.t0 > end + 1e-9) { flush(); out.push_back(pc.a.p); }
        out.push_back(pc.b.p);
        end = pc.t1;
      }
      if (!pcs.empty() && end < 1 - 1e-9) flush();  // the line leaves the surface
      if (pcs.empty()) flush();
    }
    flush();
  }

  void execDrape3(const Stmt& s, const Data3& d) {
    auto hit = hosts_.find(d.kind);
    if (hit == hosts_.end())
      rerr("drape: there is no surface named '" + d.kind + "' in the current 3D scene. Give the surface name=" + d.kind + " and drape it before a 2D statement, a camera, light, fog or shadows change");
    Host H = hit->second;  // a copy: items are added while we work
    bool unlit = exFlag(s.opt, X_UNLIT);
    Style savedCur = cur_;
    Mat savedM = M_;
    drapeOn_ = true;
    dsh_.clear(); dlab_.clear();
    M_ = Mat{S_, 0, 0, S_, 0, 0};
    try { execBody(s.body); } catch (...) { drapeOn_ = false; M_ = savedM; cur_ = savedCur; throw; }
    drapeOn_ = false;
    M_ = savedM; cur_ = savedCur;
    std::vector<DShape> shapes;
    std::vector<DLabel> labels;
    shapes.swap(dsh_); labels.swap(dlab_);
    const Material hm = mats_[(size_t)H.mat];
    tickWork((long long)shapes.size() + 1);
    for (const DShape& sh : shapes) {
      std::vector<Ring> rings;
      flattenPath(sh.P, rings);
      const Style& st = sh.st;
      if (st.fillOn) {
        Material dm = hm;
        dm.base = st.fill; dm.cmap = -1; dm.alpha = st.fa < 1 ? std::max(0.0, st.fa) : 1;
        dm.lit = !unlit; dm.cull = false; dm.wire = dm.hidden = dm.outline = false;
        dm.twoSided = true;
        for (const Ring& r : rings) if (r.p.size() >= 3) drapeFill(H, r.p, dm);
      }
      if (st.strokeOn) {
        Style ss = st;
        ss.fillOn = false;
        for (const Ring& r : rings) {
          std::vector<P2> pl = r.p;
          if (r.closed && pl.size() > 1) pl.push_back(pl[0]);
          drapeStroke(H, pl, ss);
        }
      }
    }
    for (const DLabel& l : labels) drapeLabelOn(H, l);
  }
  void drapeLabelOn(const Host& H, const DLabel& l) {
    int i0, i1, j0, j1;
    cellRange(H, l.u, l.u, l.v, l.v, i0, i1, j0, j1);
    TriMap T;
    bool found = false;
    for (int t = 0; t < 2 && !found; t++) {
      if (!hostTri(H, i0, j0, t, T)) continue;
      double du = l.u - T.ax, dv = l.v - T.ay;
      double l1 = T.m00 * du + T.m01 * dv, l2 = T.m10 * du + T.m11 * dv;
      if (l1 >= -1e-9 && l2 >= -1e-9 && l1 + l2 <= 1 + 1e-9) found = true;
    }
    if (!found) return;  // outside the surface
    double r = l.rot * M_PI / 180, bx = std::cos(r), by = std::sin(r);
    double e = 1.0 / S_;  // one point on the page, in drawing units
    Vx c = mapPt(T, l.u, l.v), x = mapPt(T, l.u + bx * e, l.v + by * e), y = mapPt(T, l.u - by * e, l.v + bx * e);
    Pt pc = devOf(c.p), px = devOf(x.p), py = devOf(y.p);
    double a = px.x - pc.x, b = px.y - pc.y, cc = py.x - pc.x, dd = py.y - pc.y;
    if (!(fin(a + b + cc + dd))) return;
    FreeItem f;
    f.kind = 2; f.pts.push_back(c.p);
    f.dx = a * l.dx + cc * l.dy; f.dy = b * l.dx + dd * l.dy;
    f.L.text = l.text; f.L.font = l.font; f.L.fx = l.fx; f.L.fy = l.fy;
    f.L.hasM = true; f.L.m[0] = a; f.L.m[1] = b; f.L.m[2] = cc; f.L.m[3] = dd;
    if (l.st.colorSet) f.L.color = rgbStr(l.st.stroke);
    free_.push_back(std::move(f));
  }
