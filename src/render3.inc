// render3.inc - draws the 3D scene when it is flushed (0.4.1). Included inside class Engine.
//
//   shadows   a depth map seen from the first light; every lit surface looks up whether the light reaches it
//   shading   per corner: ambient + diffuse + specular (+ rim, fog) from up to 8 lights; faces are split where the colour
//             is not linear (highlights, shadow edges) and drawn as PDF Gouraud meshes, so shading is smooth
//   order     back to front: height fields by grid order, closed convex solids by culling, the rest by a BSP tree
//   lines     lines, dots and text in space are tested against a depth buffer of the surfaces and only their visible parts are drawn

  struct LightC { bool point = false; V3 v{{0, 0, 1}}; double r = 1, g = 1, b = 1, inten = 1; };
  struct SMap { bool on = false; int w = 0, h = 0; V3 U{{1, 0, 0}}, Vv{{0, 1, 0}}, W{{0, 0, 1}}; double u0 = 0, v0 = 0, texel = 1, bias = 0; std::vector<float> z; };
  struct ZBuf { int w = 0, h = 0; double x0 = 0, y0 = 0, texel = 1, tol = 0; std::vector<float> z; };
  struct MeshRun { std::vector<float> xy; std::vector<uint8_t> rgb; size_t ntri = 0; double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300, alpha = 1; };
  struct SV { V3 p{{0, 0, 0}}, n{{0, 0, 1}}; double s = 0, x = 0, y = 0; Color c; };
  struct TessCfg { int maxDepth = 4; double tol = 0.012, minEdge = 1.2, forceDiv = 0; bool full = false; size_t budget = 5000000; };
  struct RCtx {
    std::vector<Item> items;
    std::vector<FreeItem> frees;
    std::vector<Material> mats;
    std::vector<SceneObj> objs;
    std::vector<Style> stys;
    bool persp = false;
    V3 eye{{0, 0, 0}}, vv{{0, 0, 1}}, centre{{0, 0, 0}};
    double scale = 1, eps = 1e-9;
    bool exact = false;
    std::vector<LightC> lights;
    SMap sm;
    ZBuf zb;
    MeshRun mesh;
    size_t tris = 0;
  };
  int meshSeq_ = 0;

  Pt devOf(const V3& p) { return tp(project3(p[0], p[1], p[2])); }
  double qOf(const RCtx& R, const V3& p) const {
    double d = depth3(p[0], p[1], p[2]);
    return R.persp ? 1.0 / std::max(1e-9, cam_.dist - d) : d;
  }

  // rasterise a triangle (coordinates in texels) keeping, per texel, the nearest q minus a slope-scaled tolerance
  static void rasterTri(std::vector<float>& z, int W, int H, double ax, double ay, double qa, double bx, double by, double qb, double cx, double cy, double qc, double slopeK) {
    double den = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
    if (!(std::fabs(den) > 1e-14)) return;
    double minx = std::min({ax, bx, cx}), maxx = std::max({ax, bx, cx}), miny = std::min({ay, by, cy}), maxy = std::max({ay, by, cy});
    if (maxx < 0 || maxy < 0 || minx > W || miny > H) return;
    int x0 = std::max(0, (int)std::floor(minx - 0.5)), x1 = std::min(W - 1, (int)std::ceil(maxx - 0.5));
    int y0 = std::max(0, (int)std::floor(miny - 0.5)), y1 = std::min(H - 1, (int)std::ceil(maxy - 0.5));
    double l1x = (by - cy) / den, l1y = (cx - bx) / den, l2x = (cy - ay) / den, l2y = (ax - cx) / den;
    double dqx = l1x * qa + l2x * qb - (l1x + l2x) * qc, dqy = l1y * qa + l2y * qb - (l1y + l2y) * qc;
    double tol = slopeK * (std::fabs(dqx) + std::fabs(dqy));
    for (int iy = y0; iy <= y1; iy++) {
      double py = iy + 0.5 - cy;
      double l1 = l1x * (x0 + 0.5 - cx) + l1y * py, l2 = l2x * (x0 + 0.5 - cx) + l2y * py;
      float* row = &z[(size_t)iy * (size_t)W];
      for (int ix = x0; ix <= x1; ix++, l1 += l1x, l2 += l2x) {
        double l3 = 1 - l1 - l2;
        if (l1 < -1e-7 || l2 < -1e-7 || l3 < -1e-7) continue;
        float q = (float)(l1 * qa + l2 * qb + l3 * qc - tol);
        if (q > row[ix]) row[ix] = q;
      }
    }
  }

  // ---------------------------------------------------------------- splitting items by a plane
  static int classifyItem(const Item& it, const V3& n, double d, double eps) {
    bool f = false, b = false;
    for (const Vx& v : it.v) {
      double s = v3dot(n, v.p) - d;
      if (s > eps) f = true; else if (s < -eps) b = true;
    }
    return f && b ? 3 : f ? 1 : b ? 2 : 0;
  }
  static Vx lerpVx(const Vx& a, const Vx& b, double t) {
    Vx r;
    r.p = v3lerp(a.p, b.p, t);
    V3 nn = v3lerp(a.n, b.n, t);
    r.n = v3len(nn) > 1e-9 ? v3unit(nn) : a.n;
    r.s = a.s + (b.s - a.s) * t;
    return r;
  }
  // front/back parts of an item cut by the plane n.p = d
  static void splitItem(const Item& it, const V3& n, double d, double eps, Item& fr, Item& bk) {
    fr = it; bk = it;
    fr.v.clear(); bk.v.clear();
    if (it.kind == 2) { (v3dot(n, it.v[0].p) - d >= 0 ? fr : bk).v.push_back(it.v[0]); return; }
    size_t cnt = it.v.size(), edges = it.kind == 1 ? 1 : cnt;
    for (size_t i = 0; i < edges; i++) {
      const Vx& a = it.v[i]; const Vx& b = it.v[(i + 1) % cnt];
      double sa = v3dot(n, a.p) - d, sb = v3dot(n, b.p) - d;
      int ca = sa > eps ? 1 : sa < -eps ? -1 : 0, cb = sb > eps ? 1 : sb < -eps ? -1 : 0;
      if (ca >= 0) fr.v.push_back(a);
      if (ca <= 0) bk.v.push_back(a);
      if (ca * cb < 0) {
        Vx m = lerpVx(a, b, sa / (sa - sb)), mf = m, mb = m;
        mf.skipNext = cb > 0 ? a.skipNext : false;  // the new edge along the cut is a real edge
        mb.skipNext = cb < 0 ? a.skipNext : false;
        fr.v.push_back(mf); bk.v.push_back(mb);
      }
      if (it.kind == 1) { if (cb >= 0) fr.v.push_back(b); if (cb <= 0) bk.v.push_back(b); }
    }
  }

  // ---------------------------------------------------------------- colour
  Color baseColour(const Material& m, double s) const {
    if (m.cmap < 0) return m.base;
    double span = m.shi - m.slo;
    return cmapAt(m.cmap, m.rev, clamp01(span != 0 ? (s - m.slo) / span : 0.5));
  }
  Color fogged(const Color& c, const V3& p) const {
    if (!fogOn_) return c;
    double t = clamp01((-depth3(p[0], p[1], p[2]) - fogNear_) / (fogFar_ - fogNear_));
    return Color{c.r + (fogCol_.r - c.r) * t, c.g + (fogCol_.g - c.g) * t, c.b + (fogCol_.b - c.b) * t};
  }
  // the fraction (0..1) of the light that is blocked on its way to p
  double shadowFrac(const RCtx& R, const V3& p, V3 ng) const {
    const SMap& S = R.sm;
    if (v3dot(ng, S.W) < 0) ng = v3mul(ng, -1);
    V3 q = v3add(p, v3mul(ng, S.texel * 1.6));
    double lu = (v3dot(q, S.U) - S.u0) / S.texel, lv = (v3dot(q, S.Vv) - S.v0) / S.texel, ld = v3dot(q, S.W);
    int n = shSoft_ < 0.35 ? 0 : std::max(1, (int)std::ceil(shSoft_));
    double step = n ? shSoft_ / n : 0;
    int hit = 0, tot = 0;
    for (int a = -n; a <= n; a++) for (int b = -n; b <= n; b++) {
      int ix = (int)std::floor(lu + a * step), iy = (int)std::floor(lv + b * step);
      tot++;
      if (ix < 0 || iy < 0 || ix >= S.w || iy >= S.h) continue;
      if (ld < (double)S.z[(size_t)iy * (size_t)S.w + (size_t)ix] - S.bias) hit++;
    }
    return (double)hit / tot;
  }
  Color shadeAt(const RCtx& R, const Material& m, const V3& p, V3 n, double s, const V3& ng) const {
    Color base = baseColour(m, s);
    if (!m.lit) return fogged(base, p);
    double nl = v3len(n);
    n = nl < 1e-9 ? ng : v3mul(n, 1 / nl);
    V3 V = R.persp ? v3unit(v3sub(R.eye, p)) : R.vv;
    double dr = 0, dg = 0, db = 0, sp = 0;
    for (size_t i = 0; i < R.lights.size(); i++) {
      const LightC& L = R.lights[i];
      V3 Lv = L.point ? v3unit(v3sub(L.v, p)) : L.v;
      double dn = v3dot(n, Lv);
      double dd = m.twoSided ? std::fabs(dn) : std::max(0.0, dn);
      if (!(dd > 0)) continue;
      double sh = 1;
      if (i == 0 && R.sm.on && m.recv) sh = 1 - shStrength_ * shadowFrac(R, p, ng);
      double lit = dd * L.inten * sh;
      dr += lit * L.r; dg += lit * L.g; db += lit * L.b;
      if (m.spec > 0 && (m.twoSided || dn > 0)) {
        V3 H = v3unit(v3add(Lv, V));
        double nh = v3dot(n, H);
        nh = m.twoSided ? std::fabs(nh) : std::max(0.0, nh);
        if (nh > 0) sp += std::pow(nh, m.shine) * m.spec * L.inten * sh;
      }
    }
    double k = m.amb, rim = 0;
    if (m.rim > 0) rim = std::pow(1 - std::fabs(v3dot(n, V)), 3.0) * m.rim;
    Color c;
    c.r = clamp01(base.r * (k + (1 - k) * std::min(1.0, dr)) + sp + rim);
    c.g = clamp01(base.g * (k + (1 - k) * std::min(1.0, dg)) + sp + rim);
    c.b = clamp01(base.b * (k + (1 - k) * std::min(1.0, db)) + sp + rim);
    return fogged(c, p);
  }

  // ---------------------------------------------------------------- shadow map
  void buildShadowMap(RCtx& R) {
    SMap& S = R.sm;
    S.on = false;
    if (shadowsOff_ || R.lights.empty()) return;
    bool anyCast = false, anyRecv = false;
    for (const SceneObj& o : R.objs) if (o.cast) anyCast = true;
    for (const Item& it : R.items) if (it.kind == 0 && R.mats[(size_t)it.mat].lit && R.mats[(size_t)it.mat].recv) { anyRecv = true; break; }
    if (!anyCast || !anyRecv) return;
    const LightC& L0 = R.lights[0];
    V3 W = L0.point ? v3unit(v3sub(L0.v, R.centre)) : L0.v;
    if (v3len(W) < 0.5) return;
    V3 a = std::fabs(W[2]) < 0.9 ? V3{{0, 0, 1}} : V3{{1, 0, 0}};
    S.W = W; S.U = v3unit(v3cross(a, W)); S.Vv = v3cross(W, S.U);
    double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
    for (const Item& it : R.items) {
      if (it.kind != 0) continue;
      for (const Vx& v : it.v) {
        double u = v3dot(v.p, S.U), w = v3dot(v.p, S.Vv);
        u0 = std::min(u0, u); u1 = std::max(u1, u); v0 = std::min(v0, w); v1 = std::max(v1, w);
      }
    }
    double ext = std::max(u1 - u0, v1 - v0);
    if (!(ext > 0) || !fin(ext)) return;
    S.texel = ext / std::min(4096, std::max(128, shRes_));
    S.u0 = u0 - S.texel * 2; S.v0 = v0 - S.texel * 2;
    S.w = (int)std::ceil((u1 - S.u0) / S.texel) + 3; S.h = (int)std::ceil((v1 - S.v0) / S.texel) + 3;
    S.z.assign((size_t)S.w * (size_t)S.h, -1e30f);
    S.bias = S.texel * 0.6;
    long long work = 0;
    for (const Item& it : R.items) {
      if (it.kind != 0 || !R.objs[(size_t)it.obj].cast) continue;
      size_t n = it.v.size();
      double X[16], Y[16], Q[16];
      size_t m = std::min<size_t>(n, 16);
      for (size_t k = 0; k < m; k++) {
        X[k] = (v3dot(it.v[k].p, S.U) - S.u0) / S.texel; Y[k] = (v3dot(it.v[k].p, S.Vv) - S.v0) / S.texel; Q[k] = v3dot(it.v[k].p, S.W);
      }
      for (size_t k = 1; k + 1 < m; k++) rasterTri(S.z, S.w, S.h, X[0], Y[0], Q[0], X[k], Y[k], Q[k], X[k + 1], Y[k + 1], Q[k + 1], 1.0);
      if (((++work) & 1023) == 0) tickWork(8);
    }
    S.on = true;
  }

  // ---------------------------------------------------------------- Gouraud meshes
  void flushMesh(RCtx& R) {
    MeshRun& M = R.mesh;
    if (M.ntri == 0) return;
    flushBatch();
    double x0 = M.x0, y0 = M.y0, w = std::max(M.x1 - M.x0, 1e-6), h = std::max(M.y1 - M.y0, 1e-6);
    int cb = std::max(w, h) > 1200 ? 24 : 16;
    double maxv = cb == 24 ? 16777215.0 : 65535.0;
    size_t nvx = M.xy.size() / 2;
    std::string data;
    data.reserve(nvx * (size_t)(1 + 2 * (cb / 8) + 3));
    auto put = [&](uint32_t q) { if (cb == 24) data += (char)(q >> 16); data += (char)(q >> 8); data += (char)q; };
    for (size_t i = 0; i < nvx; i++) {
      data += '\0';
      uint32_t qx = (uint32_t)std::lround(clamp01((M.xy[2 * i] - x0) / w) * maxv), qy = (uint32_t)std::lround(clamp01((M.xy[2 * i + 1] - y0) / h) * maxv);
      if (cb == 24) { put(qx); put(qy); }
      else { data += (char)(qx >> 8); data += (char)qx; data += (char)(qy >> 8); data += (char)qy; }
      data += (char)M.rgb[3 * i]; data += (char)M.rgb[3 * i + 1]; data += (char)M.rgb[3 * i + 2];
    }
    char hb[300];
    snprintf(hb, sizeof hb, "/ShadingType 4 /ColorSpace /DeviceRGB /BitsPerCoordinate %d /BitsPerComponent 8 /BitsPerFlag 8 /Decode [%.5f %.5f %.5f %.5f 0 1 0 1 0 1]", cb, x0, x0 + w, y0, y0 + h);
    std::string body = std::string(hb) + "\n" + data;
    std::string name = "M" + std::to_string(++meshSeq_);
    res_.push_back(Res{'m', name, "TPm" + hash16(body), std::move(body)});
    body_ += "q\n";
    if (M.alpha < 1) { body_ += '/'; body_ += gsName(M.alpha, M.alpha); body_ += " gs\n"; }
    body_ += '/'; body_ += name; body_ += " sh\nQ\n";
    if (body_.size() > kMaxOut) rerr("drawing output is too large");
    bb(x0, y0, 0); bb(x0 + w, y0 + h, 0);
    M = MeshRun();
  }
  static uint8_t byteOf(double v) { return (uint8_t)std::lround(clamp01(v) * 255); }
  void pushGouraud(RCtx& R, const Material& m, const SV& a, const SV& b, const SV& c) {
    MeshRun& M = R.mesh;
    if (!(fin(a.x + a.y + b.x + b.y + c.x + c.y))) return;
    if (M.ntri > 0 && (M.alpha != m.alpha || M.ntri >= 30000)) flushMesh(R);
    M.alpha = m.alpha;
    for (const SV* v : {&a, &b, &c}) {
      M.xy.push_back((float)v->x); M.xy.push_back((float)v->y);
      M.rgb.push_back(byteOf(v->c.r)); M.rgb.push_back(byteOf(v->c.g)); M.rgb.push_back(byteOf(v->c.b));
      M.x0 = std::min(M.x0, v->x); M.x1 = std::max(M.x1, v->x); M.y0 = std::min(M.y0, v->y); M.y1 = std::max(M.y1, v->y);
    }
    M.ntri++;
    R.tris++;
  }
  SV midSV(const SV& a, const SV& b) {
    SV m;
    m.p = v3lerp(a.p, b.p, 0.5);
    V3 nn = v3add(a.n, b.n);
    m.n = v3len(nn) > 1e-9 ? v3unit(nn) : a.n;
    m.s = (a.s + b.s) / 2;
    Pt d = devOf(m.p);
    m.x = d.x; m.y = d.y;
    return m;
  }
  void emitTri(RCtx& R, const Material& m, const SV& a, const SV& b, const SV& c, int depth, const V3& ng, const TessCfg& cfg) {
    double diam = std::max({std::hypot(a.x - b.x, a.y - b.y), std::hypot(b.x - c.x, b.y - c.y), std::hypot(c.x - a.x, c.y - a.y)});
    if (depth < cfg.maxDepth && R.tris < cfg.budget) {
      bool force = false;
      if (cfg.forceDiv > 0 && depth < 5) {
        double wd = std::max({v3len(v3sub(a.p, b.p)), v3len(v3sub(b.p, c.p)), v3len(v3sub(c.p, a.p))});
        force = wd > R.scale / cfg.forceDiv && diam > cfg.minEdge;
      }
      if (force || diam > cfg.minEdge) {
        SV cen;
        cen.p = v3mul(v3add(v3add(a.p, b.p), c.p), 1.0 / 3);
        V3 nn = v3add(v3add(a.n, b.n), c.n);
        cen.n = v3len(nn) > 1e-9 ? v3unit(nn) : a.n;
        cen.s = (a.s + b.s + c.s) / 3;
        cen.c = shadeAt(R, m, cen.p, cen.n, cen.s, ng);
        Color avg{(a.c.r + b.c.r + c.c.r) / 3, (a.c.g + b.c.g + c.c.g) / 3, (a.c.b + b.c.b + c.c.b) / 3};
        auto diff = [](const Color& x, const Color& y) { return std::max({std::fabs(x.r - y.r), std::fabs(x.g - y.g), std::fabs(x.b - y.b)}); };
        double err = diff(cen.c, avg);
        SV ab, bc, ca;
        bool haveMids = false;
        if (cfg.full || force || err > cfg.tol * 0.5) {  // highlights and shadow edges: look at the edge middles too
          ab = midSV(a, b); bc = midSV(b, c); ca = midSV(c, a);
          ab.c = shadeAt(R, m, ab.p, ab.n, ab.s, ng); bc.c = shadeAt(R, m, bc.p, bc.n, bc.s, ng); ca.c = shadeAt(R, m, ca.p, ca.n, ca.s, ng);
          haveMids = true;
          auto avg2 = [](const Color& x, const Color& y) { return Color{(x.r + y.r) / 2, (x.g + y.g) / 2, (x.b + y.b) / 2}; };
          err = std::max({err, diff(ab.c, avg2(a.c, b.c)), diff(bc.c, avg2(b.c, c.c)), diff(ca.c, avg2(c.c, a.c))});
        }
        if (force || err > cfg.tol) {
          if (!haveMids) {
            ab = midSV(a, b); bc = midSV(b, c); ca = midSV(c, a);
            ab.c = shadeAt(R, m, ab.p, ab.n, ab.s, ng); bc.c = shadeAt(R, m, bc.p, bc.n, bc.s, ng); ca.c = shadeAt(R, m, ca.p, ca.n, ca.s, ng);
          }
          emitTri(R, m, a, ab, ca, depth + 1, ng, cfg);
          emitTri(R, m, ab, b, bc, depth + 1, ng, cfg);
          emitTri(R, m, ca, bc, c, depth + 1, ng, cfg);
          emitTri(R, m, ab, bc, ca, depth + 1, ng, cfg);
          return;
        }
      }
    }
    pushGouraud(R, m, a, b, c);
  }
  void paintPoly(RCtx& R, const std::vector<Pt>& dv, const Color& fill, const Material& m, bool outlineOnly, const std::vector<char>* skip = nullptr) {
    flushMesh(R);
    Path P;
    for (size_t k = 0; k < dv.size(); k++) { if (!(fin(dv[k].x) && fin(dv[k].y))) return; if (k) P.l(dv[k].x, dv[k].y); else P.m(dv[k].x, dv[k].y); }
    P.z();
    bool anySkip = false;
    if (skip) for (char c : *skip) if (c) anySkip = true;
    Style st;
    st.join = 1;
    if (outlineOnly || (anySkip && m.outline)) {
      if (!outlineOnly) {  // fill first, then only the real edges
        Style fs;
        fs.fillOn = true; fs.fill = fill; fs.fa = m.alpha; fs.strokeOn = false;
        paint(P, fs);
      }
      Path E;
      size_t n = dv.size();
      for (size_t k = 0; k < n; k++) {
        if (anySkip && (*skip)[k]) continue;
        const Pt& a = dv[k]; const Pt& b = dv[(k + 1) % n];
        E.m(a.x, a.y); E.l(b.x, b.y);
      }
      st.fillOn = false; st.strokeOn = true; st.stroke = m.line; st.lw = m.lw; st.colorSet = true;
      if (!E.t.empty()) paint(E, st);
      return;
    } else {
      st.fillOn = true; st.fill = fill; st.fa = m.alpha;
      if (m.outline) { st.strokeOn = true; st.stroke = m.line; st.lw = m.lw; st.colorSet = true; }
      else if (m.alpha >= 1) { st.strokeOn = true; st.stroke = fill; st.lw = 0.25; st.colorSet = true; }  // closes hairline seams between neighbours
      else st.strokeOn = false;
    }
    paint(P, st);
  }
  void drawPoly(RCtx& R, const Item& it) {
    const Material& m = R.mats[(size_t)it.mat];
    size_t n = it.v.size();
    std::vector<SV> sv(n);
    for (size_t k = 0; k < n; k++) {
      sv[k].p = it.v[k].p; sv[k].n = it.v[k].n; sv[k].s = it.v[k].s;
      Pt d = devOf(sv[k].p);
      sv[k].x = d.x; sv[k].y = d.y;
      if (!(fin(d.x) && fin(d.y))) return;
    }
    V3 ng{{it.nx, it.ny, it.nz}};
    bool shadowed = R.sm.on && m.lit && m.recv;
    bool mesh = !m.hidden && ((m.lit && (m.smooth || shadowed)) || (!m.lit && m.cmap >= 0 && m.smooth));
    if (mesh) {
      TessCfg cfg;
      cfg.maxDepth = shadowed ? 7 : (m.spec > 0 ? 5 : 4);
      cfg.minEdge = shadowed ? 0.7 : 1.2;
      cfg.forceDiv = shadowed ? 18 : 0;
      cfg.full = m.spec > 0;
      for (size_t k = 0; k < n; k++) sv[k].c = shadeAt(R, m, sv[k].p, sv[k].n, sv[k].s, ng);
      for (size_t k = 1; k + 1 < n; k++) emitTri(R, m, sv[0], sv[k], sv[k + 1], 0, ng, cfg);
      if (m.outline) {
        std::vector<Pt> dv(n);
        std::vector<char> sk(n);
        for (size_t k = 0; k < n; k++) { dv[k] = Pt{sv[k].x, sv[k].y}; sk[k] = it.v[k].skipNext; }
        paintPoly(R, dv, Color{}, m, true, &sk);
      }
      return;
    }
    Color c;
    if (m.hidden) c = Color{1, 1, 1};
    else {
      V3 cp{{0, 0, 0}};
      double s = 0;
      for (const SV& v : sv) { cp = v3add(cp, v.p); s += v.s; }
      cp = v3mul(cp, 1.0 / (double)n); s /= (double)n;
      c = m.lit ? shadeAt(R, m, cp, ng, s, ng) : fogged(baseColour(m, s), cp);
    }
    std::vector<Pt> dv(n);
    std::vector<char> sk(n);
    for (size_t k = 0; k < n; k++) { dv[k] = Pt{sv[k].x, sv[k].y}; sk[k] = it.v[k].skipNext; }
    paintPoly(R, dv, c, m, false, &sk);
  }
  void drawDecal(RCtx& R, const Item& it) {
    flushMesh(R);
    const Style& st = R.stys[(size_t)it.sty];
    if (it.kind == 1) {
      Path P;
      Pt a = devOf(it.v[0].p), b = devOf(it.v[1].p);
      if (!(fin(a.x + a.y + b.x + b.y))) return;
      P.m(a.x, a.y); P.l(b.x, b.y);
      paint(P, st);
    } else {
      Pt a = devOf(it.v[0].p);
      if (!(fin(a.x + a.y))) return;
      path_.clear();
      circleBp(path_, a, it.v[0].s * 0.99626);
      paintShape(path_, st);
    }
  }

  // ---------------------------------------------------------------- order
  double centroidKey(const RCtx& R, const Item& it) const {
    V3 c{{0, 0, 0}};
    for (const Vx& v : it.v) c = v3add(c, v.p);
    c = v3mul(c, 1.0 / (double)it.v.size());
    return R.persp ? -v3len(v3sub(c, R.eye)) : v3dot(c, R.vv);
  }
  double hfKey(const RCtx& R, const Item& it) const {  // height fields: order by distance on the ground, which is exact
    double cx = 0, cy = 0;
    for (const Vx& v : it.v) { cx += v.p[0]; cy += v.p[1]; }
    cx /= (double)it.v.size(); cy /= (double)it.v.size();
    return R.persp ? -std::hypot(cx - R.eye[0], cy - R.eye[1]) : cx * R.vv[0] + cy * R.vv[1];
  }
  struct BNode { V3 n{{0, 0, 1}}; double d = 0; std::vector<int> same, leaf; int fr = -1, bk = -1; bool hasPlane = false; };
  void orderScene(RCtx& R, const std::vector<int>& act, std::vector<int>& order) {
    order.clear();
    if (act.empty()) return;
    // closed convex solid alone: culling is enough
    int firstObj = R.items[(size_t)act[0]].obj;
    bool single = true, allHf = R.objs[(size_t)firstObj].hf, allConvex = R.objs[(size_t)firstObj].convex;
    for (int id : act) {
      const Item& it = R.items[(size_t)id];
      if (it.obj != firstObj) single = false;
      if (!R.objs[(size_t)it.obj].hf || it.obj != firstObj) allHf = false;
      if (!R.objs[(size_t)it.obj].convex || it.obj != firstObj) allConvex = false;
    }
    bool hasDecal = false;
    for (int id : act) if (R.items[(size_t)id].kind != 0) { hasDecal = true; break; }
    if (single && allConvex && !hasDecal && !R.exact) { order = act; return; }
    if (single && allHf) {
      for (int id : act) { Item& it = R.items[(size_t)id]; it.key = hfKey(R, it.host >= 0 && it.host < (int)R.items.size() && !R.items[(size_t)it.host].v.empty() ? R.items[(size_t)it.host] : it); }
      order = act;
      std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return R.items[(size_t)a].key < R.items[(size_t)b].key; });
      return;
    }
    // BSP
    const size_t cap = 1500000;
    for (int id : act) { Item& it = R.items[(size_t)id]; it.key = R.objs[(size_t)it.obj].hf ? hfKey(R, it.host >= 0 && it.host < (int)R.items.size() && !R.items[(size_t)it.host].v.empty() ? R.items[(size_t)it.host] : it) : 0; }
    std::vector<BNode> nodes;
    struct Job { int node; std::vector<int> ids; };
    nodes.emplace_back();
    std::vector<Job> stack;
    stack.push_back(Job{0, act});
    long long work = 0, bworkTotal = 0;
    while (!stack.empty()) {
      Job job = std::move(stack.back());
      stack.pop_back();
      size_t n = job.ids.size();
      work += (long long)n;
      if (work > 1000000) { tickWork(work / 1000); work %= 1000; }
      int hfObj = -2;
      bool nonhf = false;
      for (int id : job.ids) {
        const Item& it = R.items[(size_t)id];
        bool hf = R.objs[(size_t)it.obj].hf;
        if (!hf) nonhf = true;
        int c = hf ? it.obj : -1;
        if (hfObj == -2) hfObj = c; else if (hfObj != c) hfObj = -1;
      }
      BNode& nd = nodes[(size_t)job.node];
      // a job made only of faces of one closed convex object needs no order (back faces are already gone)
      bool allConvex1 = true;
      {
        int o0 = R.items[(size_t)job.ids[0]].obj;
        if (!R.objs[(size_t)o0].convex) allConvex1 = false;
        else for (int id : job.ids) { const Item& it = R.items[(size_t)id]; if (it.obj != o0 || it.kind != 0) { allConvex1 = false; break; } }
      }
      if (allConvex1 && !R.exact) { nodes[(size_t)job.node].leaf = job.ids; continue; }
      bworkTotal += (long long)n;
      bool overBudget = bworkTotal > 150000000LL;
      if (n <= 1 || (hfObj >= 0) || R.items.size() > cap || overBudget) {
        nd.leaf = job.ids;
        if (hfObj >= 0 || R.items.size() > cap || overBudget) {
          bool useHf = hfObj >= 0;
          std::vector<std::pair<double, int>> kk;
          kk.reserve(n);
          for (size_t i = 0; i < n; i++) { const Item& it = R.items[(size_t)job.ids[i]]; kk.emplace_back(useHf ? it.key : centroidKey(R, it), (int)i); }
          std::stable_sort(kk.begin(), kk.end(), [](const std::pair<double, int>& a, const std::pair<double, int>& b) { return a.first < b.first; });
          std::vector<int> sorted(n);
          for (size_t i = 0; i < n; i++) sorted[i] = job.ids[(size_t)kk[i].second];
          nd.leaf = std::move(sorted);
        }
        continue;
      }
      // choose a splitting polygon
      int best = -1;
      double bestScore = 1e300;
      {
        size_t K = 14, stride = std::max<size_t>(1, n / K), tested = 0;
        size_t sstride = std::max<size_t>(1, n / 300);
        auto okCand = [&](int id) { const Item& it = R.items[(size_t)id]; return it.kind == 0 && !(nonhf && R.objs[(size_t)it.obj].hf); };
        for (size_t t = 0; t < n && tested < K; t += stride) {
          int c = job.ids[t];
          if (!okCand(c)) continue;
          tested++;
          const Item& ci = R.items[(size_t)c];
          V3 pn{{ci.nx, ci.ny, ci.nz}};
          double pd = v3dot(pn, ci.v[0].p);
          int fr = 0, bk = 0, sp = 0;
          for (size_t u = 0; u < n; u += sstride) {
            int cl = classifyItem(R.items[(size_t)job.ids[u]], pn, pd, R.eps);
            if (cl == 1) fr++; else if (cl == 2) bk++; else if (cl == 3) sp++;
          }
          double score = 5.0 * sp + 0.4 * std::abs(fr - bk);
          if (score < bestScore) { bestScore = score; best = c; }
        }
        if (best < 0) for (int id : job.ids) if (okCand(id)) { best = id; break; }
      }
      if (best < 0) { nd.leaf = job.ids; continue; }  // only decals left: keep their order
      V3 pn{{R.items[(size_t)best].nx, R.items[(size_t)best].ny, R.items[(size_t)best].nz}};
      double pd = v3dot(pn, R.items[(size_t)best].v[0].p);
      nd.n = pn; nd.d = pd; nd.hasPlane = true;
      std::vector<int> fr, bk;
      for (int id : job.ids) {
        int cl = classifyItem(R.items[(size_t)id], pn, pd, R.eps);
        if (cl == 0) nd.same.push_back(id);
        else if (cl == 1) fr.push_back(id);
        else if (cl == 2) bk.push_back(id);
        else {
          Item a, b;
          splitItem(R.items[(size_t)id], pn, pd, R.eps, a, b);
          bool ka = a.kind == 2 || a.v.size() >= (a.kind == 1 ? 2u : 3u), kb = b.kind == 2 || b.v.size() >= (b.kind == 1 ? 2u : 3u);
          if (ka) { R.items.push_back(std::move(a)); fr.push_back((int)R.items.size() - 1); }
          if (kb) { R.items.push_back(std::move(b)); bk.push_back((int)R.items.size() - 1); }
        }
      }
      {
        int fi = -1, bi = -1;
        if (!fr.empty()) { nodes.emplace_back(); fi = (int)nodes.size() - 1; }
        if (!bk.empty()) { nodes.emplace_back(); bi = (int)nodes.size() - 1; }
        nodes[(size_t)job.node].fr = fi; nodes[(size_t)job.node].bk = bi;
        if (fi >= 0) stack.push_back(Job{fi, std::move(fr)});
        if (bi >= 0) stack.push_back(Job{bi, std::move(bk)});
      }
    }
    // far to near
    struct Fr { int node; int stage; };
    std::vector<Fr> st;
    st.push_back(Fr{0, 0});
    order.reserve(R.items.size());
    while (!st.empty()) {
      Fr f = st.back();
      st.pop_back();
      const BNode& nd = nodes[(size_t)f.node];
      if (!nd.hasPlane) { for (int id : nd.leaf) order.push_back(id); continue; }
      double side = R.persp ? v3dot(nd.n, R.eye) - nd.d : v3dot(nd.n, R.vv);
      int farN = side > 0 ? nd.bk : nd.fr, nearN = side > 0 ? nd.fr : nd.bk;
      if (f.stage == 0) {
        st.push_back(Fr{f.node, 1});
        if (farN >= 0) st.push_back(Fr{farN, 0});
      } else {
        for (int id : nd.same) order.push_back(id);
        if (nearN >= 0) st.push_back(Fr{nearN, 0});
      }
    }
  }

  // ---------------------------------------------------------------- the legacy flat shadow on a floor plane
  void drawFloorShadows(RCtx& R) {
    if (shadowsOff_ || R.lights.empty()) return;
    const LightC& L0 = R.lights[0];
    // bounding boxes per object: a wide, flat object at or below the floor plane is a real ground, which receives the shadow itself
    std::vector<std::array<double, 6>> bx(R.objs.size(), std::array<double, 6>{{1e300, -1e300, 1e300, -1e300, 1e300, -1e300}});
    for (const Item& it : R.items) {
      if (it.kind != 0 || it.obj < 0 || (size_t)it.obj >= bx.size()) continue;
      for (const Vx& v : it.v) for (size_t c = 0; c < 3; c++) { bx[(size_t)it.obj][2 * c] = std::min(bx[(size_t)it.obj][2 * c], v.p[c]); bx[(size_t)it.obj][2 * c + 1] = std::max(bx[(size_t)it.obj][2 * c + 1], v.p[c]); }
    }
    for (size_t o = 0; o < R.objs.size(); o++) {
      if (!R.objs[o].floor) continue;
      double gz = R.objs[o].gz;
      if (!R.objs[o].gzSet) {
        bool hasGround = false;
        for (size_t g = 0; g < R.objs.size() && !hasGround; g++) {
          if (g == o || bx[g][0] > bx[g][1]) continue;
          double ex = bx[g][1] - bx[g][0], ey = bx[g][3] - bx[g][2], ez = bx[g][5] - bx[g][4];
          bool flat = ez <= 0.25 * std::max(ex, ey), below = bx[g][4] <= gz + 0.02 * R.scale && bx[g][5] <= gz + 0.25 * std::max(ex, ey);
          bool overlap = bx[g][0] <= bx[o][1] && bx[g][1] >= bx[o][0] && bx[g][2] <= bx[o][3] && bx[g][3] >= bx[o][2];
          if (flat && below && overlap) hasGround = true;
        }
        if (hasGround) continue;
      }
      Path P;
      for (const Item& it : R.items) {
        if (it.kind != 0 || it.obj != (int)o || it.v.empty()) continue;
        const Material& m = R.mats[(size_t)it.mat];
        V3 nn{{it.nx, it.ny, it.nz}};
        if (m.cull && !L0.point && (m.flipCull ? v3dot(nn, L0.v) >= 0 : v3dot(nn, L0.v) <= 0)) continue;  // closed solids: the faces turned to the light make the whole shadow
        std::vector<Pt> dv;
        bool bad = false;
        for (const Vx& v : it.v) {
          V3 q;
          if (L0.point) {
            double den = L0.v[2] - v.p[2];
            if (den <= 1e-9) { bad = true; break; }
            q = v3add(L0.v, v3mul(v3sub(v.p, L0.v), (L0.v[2] - gz) / den));
          } else {
            if (L0.v[2] <= 1e-3) { bad = true; break; }
            double t = (v.p[2] - gz) / L0.v[2];
            q = V3{{v.p[0] - L0.v[0] * t, v.p[1] - L0.v[1] * t, gz}};
          }
          dv.push_back(devOf(q));
        }
        if (bad || dv.size() < 3) continue;
        double area = 0;
        for (size_t k = 0; k < dv.size(); k++) { const Pt& a = dv[k]; const Pt& b = dv[(k + 1) % dv.size()]; area += a.x * b.y - b.x * a.y; }
        if (area < 0) std::reverse(dv.begin(), dv.end());  // one winding for all, so the union fills with the nonzero rule
        for (size_t k = 0; k < dv.size(); k++) { if (k) P.l(dv[k].x, dv[k].y); else P.m(dv[k].x, dv[k].y); }
        P.z();
      }
      if (P.t.empty()) continue;
      Style st;
      st.fillOn = true; st.fill = Color{0, 0, 0}; st.strokeOn = false; st.fa = 0.45 * shStrength_;
      flushMesh(R);
      paint(P, st);
    }
  }

  // ---------------------------------------------------------------- depth buffer for lines, dots and text
  void buildZBuf(RCtx& R, const std::vector<int>& order) {
    ZBuf& Z = R.zb;
    Z = ZBuf();
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300, qmin = 1e300, qmax = -1e300;
    size_t cnt = 0;
    for (int id : order) {
      const Item& it = R.items[(size_t)id];
      if (it.kind != 0 || R.mats[(size_t)it.mat].alpha < 0.999) continue;
      for (const Vx& v : it.v) {
        Pt d = devOf(v.p);
        if (!(fin(d.x) && fin(d.y))) continue;
        x0 = std::min(x0, d.x); x1 = std::max(x1, d.x); y0 = std::min(y0, d.y); y1 = std::max(y1, d.y);
        double q = qOf(R, v.p);
        qmin = std::min(qmin, q); qmax = std::max(qmax, q);
        cnt++;
      }
    }
    if (!cnt) return;
    double texel = std::max({0.25, std::sqrt(std::max(1.0, (x1 - x0) * (y1 - y0)) / 6e6), std::max(x1 - x0, y1 - y0) / 4096});
    Z.texel = texel; Z.x0 = x0 - texel; Z.y0 = y0 - texel;
    Z.w = (int)std::ceil((x1 - Z.x0) / texel) + 3; Z.h = (int)std::ceil((y1 - Z.y0) / texel) + 3;
    Z.z.assign((size_t)Z.w * (size_t)Z.h, -1e30f);
    Z.tol = 2.5e-3 * (qmax - qmin) + 1e-12;
    long long work = 0;
    for (int id : order) {
      const Item& it = R.items[(size_t)id];
      if (it.kind != 0 || R.mats[(size_t)it.mat].alpha < 0.999) continue;
      size_t n = std::min<size_t>(it.v.size(), 16);
      double X[16], Y[16], Q[16];
      for (size_t k = 0; k < n; k++) {
        Pt d = devOf(it.v[k].p);
        X[k] = (d.x - Z.x0) / texel; Y[k] = (d.y - Z.y0) / texel; Q[k] = qOf(R, it.v[k].p);
      }
      for (size_t k = 1; k + 1 < n; k++) rasterTri(Z.z, Z.w, Z.h, X[0], Y[0], Q[0], X[k], Y[k], Q[k], X[k + 1], Y[k + 1], Q[k + 1], 1.5);
      if (((++work) & 2047) == 0) tickWork(8);
    }
  }
  bool visibleAt(const RCtx& R, double dx, double dy, double q) const {
    const ZBuf& Z = R.zb;
    if (Z.w == 0) return true;
    double fx = (dx - Z.x0) / Z.texel - 0.5, fy = (dy - Z.y0) / Z.texel - 0.5;
    int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
    float m = -1e30f;
    for (int a = 0; a < 2; a++) for (int b = 0; b < 2; b++) {
      int xx = ix + a, yy = iy + b;
      if (xx < 0 || yy < 0 || xx >= Z.w || yy >= Z.h) continue;
      m = std::max(m, Z.z[(size_t)yy * (size_t)Z.w + (size_t)xx]);
    }
    return q >= (double)m - Z.tol;
  }

  void drawFreePolyline(RCtx& R, const FreeItem& f) {
    const Style& sty = R.stys[(size_t)f.sty];
    size_t n = f.pts.size();
    double lim = cam_.dist * 0.95;
    double texel = R.zb.w ? R.zb.texel : 0.5;
    std::vector<Pt> run, hid;
    bool runStart = false, hidStart = false, contV = false, contH = false, runMid = false, hidMid = false;
    auto flushRun = [&](std::vector<Pt>& r, bool hiddenRun, bool atStart, bool atEnd) {
      if (r.size() >= 2) {
        Path P;
        for (size_t k = 0; k < r.size(); k++) { if (k) P.l(r[k].x, r[k].y); else P.m(r[k].x, r[k].y); }
        Style s = sty;
        s.arrows = (atStart ? (s.arrows & 1) : 0) | (atEnd ? (s.arrows & 2) : 0);
        if (hiddenRun) { s.arrows = 0; s.dashKind = 1; s.sa = std::min(1.0, s.sa) * 0.35; }
        flushMesh(R);
        paint(P, s);
      }
      r.clear();
    };
    for (size_t k = 0; k + 1 < n; k++) {
      V3 A = f.pts[k], B = f.pts[k + 1];
      double ta = 0, tb = 1;
      if (R.persp) {
        double da = depth3(A[0], A[1], A[2]), db = depth3(B[0], B[1], B[2]);
        if (da > lim && db > lim) { flushRun(run, false, runStart, false); flushRun(hid, true, hidStart, false); contV = contH = false; continue; }
        if (da > lim) ta = (lim - da) / (db - da);
        if (db > lim) tb = (lim - da) / (db - da);
      }
      if (ta > 0) { flushRun(run, false, runStart, false); flushRun(hid, true, hidStart, false); contV = contH = false; }
      V3 PA = v3lerp(A, B, ta), PB = v3lerp(A, B, tb);
      Pt DA = devOf(PA), DB = devOf(PB);
      if (!(fin(DA.x + DA.y + DB.x + DB.y))) { flushRun(run, false, runStart, false); flushRun(hid, true, hidStart, false); contV = contH = false; continue; }
      int N = (int)std::max(1.0, std::min(2000.0, std::ceil(std::hypot(DB.x - DA.x, DB.y - DA.y) / texel)));
      V3 P0 = PA; Pt D0 = DA; bool vis0 = visibleAt(R, D0.x, D0.y, qOf(R, P0));
      for (int j = 1; j <= N; j++) {
        V3 P1 = j == N ? PB : v3lerp(PA, PB, (double)j / N);
        Pt D1 = j == N ? DB : devOf(P1);
        bool vis1 = visibleAt(R, D1.x, D1.y, qOf(R, P1));
        bool shown = vis0 || vis1, hidden = !vis0 || !vis1;
        if (shown) {
          if (!contV) { flushRun(run, false, runStart, false); run.push_back(D0); runStart = (k == 0 && ta == 0 && j == 1); runMid = false; }
          if (runMid) run.back() = D1; else run.push_back(D1);  // a straight stretch needs no points in between
          runMid = j < N; contV = true;
        } else { flushRun(run, false, runStart, false); contV = false; }
        if (f.ghost && hidden) {
          if (!contH) { flushRun(hid, true, hidStart, false); hid.push_back(D0); hidStart = false; hidMid = false; }
          if (hidMid) hid.back() = D1; else hid.push_back(D1);
          hidMid = j < N; contH = true;
        } else { if (f.ghost) flushRun(hid, true, hidStart, false); contH = false; }
        P0 = P1; D0 = D1; vis0 = vis1;
      }
      if (tb < 1) { flushRun(run, false, runStart, false); flushRun(hid, true, hidStart, false); contV = contH = false; }
    }
    flushRun(run, false, runStart, contV);
    flushRun(hid, true, hidStart, false);
  }
  void drawFrees(RCtx& R) {
    double lim = cam_.dist * 0.95;
    for (const FreeItem& f : R.frees) {
      tickWork(1);
      switch (f.kind) {
        case 0: drawFreePolyline(R, f); break;
        case 1: {
          if (R.persp && depth3(f.pts[0][0], f.pts[0][1], f.pts[0][2]) > lim) break;
          Pt d = devOf(f.pts[0]);
          bool vis = visibleAt(R, d.x, d.y, qOf(R, f.pts[0]));
          if (!vis && !f.ghost) break;
          Style st = R.stys[(size_t)f.sty];
          if (!vis) st.fa *= 0.3;
          flushMesh(R);
          path_.clear();
          circleBp(path_, d, f.r * 0.99626);
          paintShape(path_, st);
          break;
        }
        case 2: {
          if (R.persp && depth3(f.pts[0][0], f.pts[0][1], f.pts[0][2]) > lim) break;
          Pt d = devOf(f.pts[0]);
          if (!visibleAt(R, d.x, d.y, qOf(R, f.pts[0]))) break;
          if (!(fin(d.x) && fin(d.y))) break;
          Label L = f.L;
          L.x = d.x + f.dx; L.y = d.y + f.dy;
          labels_.push_back(std::move(L));
          bb(d.x, d.y, 0);
          break;
        }
        default: {  // a tick: a short line from the anchor in a fixed direction on the page
          if (R.persp && depth3(f.pts[0][0], f.pts[0][1], f.pts[0][2]) > lim) break;
          Pt d = devOf(f.pts[0]);
          if (!(fin(d.x) && fin(d.y)) || !visibleAt(R, d.x, d.y, qOf(R, f.pts[0]))) break;
          Path P;
          P.m(d.x, d.y); P.l(d.x + f.dx, d.y + f.dy);
          flushMesh(R);
          paint(P, R.stys[(size_t)f.sty]);
        }
      }
    }
  }

  // ---------------------------------------------------------------- outlines: silhouettes, creases and open borders
  void addEdgeLines(RCtx& R) {
    struct E { uint64_t a, b; uint32_t item; uint8_t k; };
    std::vector<E> es;
    double q = R.scale * 1e-9;
    for (size_t i = 0; i < R.items.size(); i++) {
      const Item& it = R.items[i];
      if (it.kind != 0 || it.v.empty() || !R.objs[(size_t)it.obj].edges) continue;
      size_t n = it.v.size();
      for (size_t k = 0; k < n; k++) {
        uint64_t a = posKey(it.v[k].p, q), b = posKey(it.v[(k + 1) % n].p, q);
        if (a == b) continue;
        es.push_back(E{std::min(a, b), std::max(a, b), (uint32_t)i, (uint8_t)k});
        if (es.size() > 3000000) return;
      }
    }
    if (es.empty()) return;
    std::sort(es.begin(), es.end(), [](const E& x, const E& y) { return x.a != y.a ? x.a < y.a : x.b < y.b; });
    auto front = [&](const Item& it) {
      V3 nn{{it.nx, it.ny, it.nz}};
      return (R.persp ? v3dot(nn, v3sub(R.eye, it.v[0].p)) : v3dot(nn, R.vv)) > 0;
    };
    std::vector<int> styOf(R.objs.size(), -1);
    size_t made = 0;
    for (size_t g0 = 0; g0 < es.size();) {
      size_t g1 = g0 + 1;
      while (g1 < es.size() && es[g1].a == es[g0].a && es[g1].b == es[g0].b) g1++;
      const Item& A = R.items[es[g0].item];
      bool draw = false;
      if (A.v[es[g0].k].skipNext && g1 - g0 > 1) { g0 = g1; continue; }  // a triangulation diagonal
      if (g1 - g0 == 1) draw = true;  // an open border
      else if (g1 - g0 == 2) {
        const Item& B = R.items[es[g0 + 1].item];
        draw = front(A) != front(B) || v3dot(V3{{A.nx, A.ny, A.nz}}, V3{{B.nx, B.ny, B.nz}}) < R.objs[(size_t)A.obj].edgeCos;
      } else draw = true;
      if (draw && made < 400000) {
        if (styOf[(size_t)A.obj] < 0) {
          const Material& m = R.mats[(size_t)A.mat];
          Style st;
          st.strokeOn = true; st.stroke = m.line; st.lw = m.lw; st.colorSet = true; st.join = 1; st.cap = 1;
          R.stys.push_back(st);
          styOf[(size_t)A.obj] = (int)R.stys.size() - 1;
        }
        FreeItem f;
        f.kind = 0; f.sty = styOf[(size_t)A.obj];
        f.pts.push_back(A.v[es[g0].k].p); f.pts.push_back(A.v[(es[g0].k + 1) % A.v.size()].p);
        R.frees.push_back(std::move(f));
        made++;
      }
      g0 = g1;
    }
  }

  // ---------------------------------------------------------------- put it together
  void nearClip(RCtx& R) {
    if (!R.persp) return;
    double lim = cam_.dist * 0.95;
    V3 n{{-cam_.vx, -cam_.vy, -cam_.vz}};
    size_t n0 = R.items.size();
    for (size_t i = 0; i < n0; i++) {
      Item& it = R.items[i];
      bool over = false;
      for (const Vx& v : it.v) if (depth3(v.p[0], v.p[1], v.p[2]) > lim) { over = true; break; }
      if (!over) continue;
      Item fr, bk;
      splitItem(it, n, -lim, 0, fr, bk);
      bool keep = fr.kind == 2 ? !fr.v.empty() : fr.v.size() >= (fr.kind == 1 ? 2u : 3u);
      if (keep) it = std::move(fr); else it.v.clear();
    }
  }
  void drawScene(RCtx& R) {
    R.persp = cam_.dist > 0;
    R.vv = V3{{cam_.vx, cam_.vy, cam_.vz}};
    R.eye = v3mul(R.vv, cam_.dist);
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    auto grow = [&](const V3& p) { for (size_t c = 0; c < 3; c++) { lo[c] = std::min(lo[c], p[c]); hi[c] = std::max(hi[c], p[c]); } };
    for (const Item& it : R.items) for (const Vx& v : it.v) grow(v.p);
    for (const FreeItem& f : R.frees) for (const V3& p : f.pts) grow(p);
    if (lo[0] > hi[0]) return;
    R.centre = V3{{(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2}};
    R.scale = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-9});
    R.eps = R.scale * 1e-9;
    for (const Light3& L : lights_) {
      LightC c;
      c.point = L.point;
      c.v = L.point ? V3{{L.x, L.y, L.z}} : v3unit(V3{{L.x, L.y, L.z}});
      c.r = L.col.r; c.g = L.col.g; c.b = L.col.b; c.inten = L.inten;
      R.lights.push_back(c);
    }
    buildShadowMap(R);
    nearClip(R);
    std::vector<int> act;
    act.reserve(R.items.size());
    for (size_t i = 0; i < R.items.size(); i++) {
      const Item& it = R.items[i];
      if (it.v.empty()) continue;
      if (it.kind == 0) {
        const Material& m = R.mats[(size_t)it.mat];
        if (m.cull) {
          V3 nn{{it.nx, it.ny, it.nz}};
          double dd = R.persp ? v3dot(nn, v3sub(R.eye, it.v[0].p)) : v3dot(nn, R.vv);
          if (m.flipCull ? dd >= 0 : dd <= 0) continue;
        }
      }
      act.push_back((int)i);
    }
    addEdgeLines(R);
    drawFloorShadows(R);
    std::vector<int> order;
    orderScene(R, act, order);
    if (!R.frees.empty()) buildZBuf(R, order);
    long long work = 0;
    for (int id : order) {
      const Item& it = R.items[(size_t)id];
      if (it.kind == 0) drawPoly(R, it); else drawDecal(R, it);
      if (((++work) & 255) == 0) tickWork(4);
    }
    flushMesh(R);
    drawFrees(R);
  }
  void flushScene() {
    if (!sceneBusy()) { hosts_.clear(); return; }
    RCtx R;
    R.items.swap(items_); R.frees.swap(free_);
    R.mats = mats_; R.objs = objs3_; R.stys = sty3_;
    R.exact = sceneExact_;
    clearScene();
    drawScene(R);
  }
