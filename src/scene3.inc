// scene3.inc - scene-wide 3D polygons, included inside class Engine (see tikzpp.cpp).
//
// Surfaces, solids and meshes add polygons to one scene. The scene is drawn when a non-3D statement runs, when the
// camera or light changes, and at the end of the drawing. Several objects are ordered with a BSP tree, which splits
// faces that cross each other, so intersecting solids and surfaces are drawn correctly; a single object is
// depth-sorted. Options:  wire (outlines on the faces)  hidden (white faces + outlines: a hidden-line drawing)
// shadow ground=z0 (a shadow on the plane z = z0, cast along the light)  spec=0.4 (specular highlight)  exact (force BSP)

  typedef std::array<double, 3> V3;
  struct Poly3 {
    std::vector<V3> v;
    double nx = 0, ny = 0, nz = 1;
    Color col;
    bool twoSided = true, cull = false, wire = false, hidden = false;
    int obj = 0;
  };
  struct ShadowReq { std::vector<std::vector<V3>> polys; double ground = 0; double alpha = 0.28; };
  std::vector<Poly3> scene_;
  std::vector<ShadowReq> shadows_;
  int sceneObjs_ = 0;
  bool sceneExact_ = false;
  struct BspNode { double a, b, c, d; std::vector<int> same; int front = -1, back = -1; };

  static bool is3dKind(int k) { return k == SK_SURFACE || k == SK_SOLID || k == SK_MESH; }
  void addPoly(const std::vector<V3>& v, Color base, double amb, bool twoSided, bool cull, bool wire, bool hidden, int obj, double spec) {
    if (v.size() < 3) return;
    double nx = 0, ny = 0, nz = 0;  // Newell normal (works for non-planar quads too)
    for (size_t i = 0; i < v.size(); i++) {
      const V3& a = v[i]; const V3& b = v[(i + 1) % v.size()];
      nx += (a[1] - b[1]) * (a[2] + b[2]); ny += (a[2] - b[2]) * (a[0] + b[0]); nz += (a[0] - b[0]) * (a[1] + b[1]);
    }
    double nl = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (!(nl > 1e-14)) return;
    nx /= nl; ny /= nl; nz /= nl;
    Poly3 P;
    P.v = v; P.nx = nx; P.ny = ny; P.nz = nz;
    P.twoSided = twoSided; P.cull = cull; P.wire = wire; P.hidden = hidden; P.obj = obj;
    double sh = shade(nx, ny, nz, twoSided, amb);
    double r = base.r * sh, g = base.g * sh, b = base.b * sh;
    if (spec > 0) {  // Blinn-Phong highlight toward the viewer
      double ll = std::sqrt(lightX_ * lightX_ + lightY_ * lightY_ + lightZ_ * lightZ_);
      if (ll > 1e-9) {
        double hx = lightX_ / ll + cam_.vx, hy = lightY_ / ll + cam_.vy, hz = lightZ_ / ll + cam_.vz, hl = std::sqrt(hx * hx + hy * hy + hz * hz);
        if (hl > 1e-9) {
          double nd = (nx * hx + ny * hy + nz * hz) / hl;
          if (twoSided) nd = std::fabs(nd);
          double hi = nd > 0 ? std::pow(nd, 28.0) * spec : 0;
          r += hi; g += hi; b += hi;
        }
      }
    }
    P.col = Color{clamp01(r), clamp01(g), clamp01(b)};
    if (scene_.size() >= 3000000) rerr("the 3D scene is too large (limit: 3 million faces)");
    scene_.push_back(std::move(P));
  }
  void addShadow(const std::vector<std::vector<V3>>& polys, double ground) {
    ShadowReq R;
    R.polys = polys;
    R.ground = ground;
    shadows_.push_back(std::move(R));
  }
  // splits polygon P by the plane a x + b y + c z = d into the parts in front and behind
  static void splitPoly(const Poly3& P, double a, double b, double c, double d, double eps, Poly3& F, Poly3& B) {
    F = P; B = P;
    F.v.clear(); B.v.clear();
    size_t n = P.v.size();
    std::vector<double> dist(n);
    for (size_t i = 0; i < n; i++) dist[i] = a * P.v[i][0] + b * P.v[i][1] + c * P.v[i][2] - d;
    for (size_t i = 0; i < n; i++) {
      size_t j = (i + 1) % n;
      const V3& p = P.v[i]; const V3& q = P.v[j];
      double di = dist[i], dj = dist[j];
      if (di >= -eps) F.v.push_back(p);
      if (di <= eps) B.v.push_back(p);
      if ((di > eps && dj < -eps) || (di < -eps && dj > eps)) {
        double t = di / (di - dj);
        V3 m{p[0] + t * (q[0] - p[0]), p[1] + t * (q[1] - p[1]), p[2] + t * (q[2] - p[2])};
        F.v.push_back(m); B.v.push_back(m);
      }
    }
  }
  void drawPoly(const Poly3& P, Style& st, Path& path) {
    path.clear();
    for (size_t i = 0; i < P.v.size(); i++) {
      Pt q = tp(project3(P.v[i][0], P.v[i][1], P.v[i][2]));
      if (i == 0) path.m(q.x, q.y); else path.l(q.x, q.y);
    }
    path.z();
    if (P.hidden) { st.fill = Color{1, 1, 1}; st.stroke = Color{0.1, 0.1, 0.1}; st.lw = 0.45; }
    else { st.fill = P.col; st.stroke = P.wire ? Color{0.15, 0.15, 0.15} : P.col; st.lw = P.wire ? 0.3 : 0.25; }
    paint(path, st);
  }
  void flushScene() {
    if (scene_.empty() && shadows_.empty()) return;
    std::vector<Poly3> polys;
    polys.swap(scene_);
    std::vector<ShadowReq> shs;
    shs.swap(shadows_);
    int objs = sceneObjs_;
    bool exact = sceneExact_;
    sceneObjs_ = 0;
    sceneExact_ = false;
    tickWork((long long)polys.size() / 4 + 1);
    // shadows first: one path per ground height, all outlines oriented the same way so overlaps do not double up
    std::map<double, Path> shp;
    for (const ShadowReq& R : shs) {
      double lz = lightZ_;
      if (!(lz > 1e-6)) continue;  // light must come from above the ground
      Path& SP = shp[R.ground];
      for (const auto& poly : R.polys) {
        std::vector<Pt> q;
        for (const V3& v : poly) {
          double t = (v[2] - R.ground) / lz;
          q.push_back(tp(project3(v[0] - lightX_ * t, v[1] - lightY_ * t, R.ground)));
        }
        double area = 0;
        for (size_t i = 0; i < q.size(); i++) area += q[i].x * q[(i + 1) % q.size()].y - q[(i + 1) % q.size()].x * q[i].y;
        if (std::fabs(area) < 1e-9) continue;
        if (area < 0) std::reverse(q.begin(), q.end());
        SP.m(q[0].x, q[0].y);
        for (size_t i = 1; i < q.size(); i++) SP.l(q[i].x, q[i].y);
        SP.z();
      }
    }
    for (auto& kv : shp) {
      if (kv.second.t.empty()) continue;
      Style ss;
      ss.fillOn = true; ss.fill = Color{0, 0, 0}; ss.fa = 0.28; ss.strokeOn = false;
      paint(kv.second, ss);
    }
    Style st = cur_;
    st.fillOn = true;
    st.strokeOn = true;
    st.join = 1;
    st.fa = 1;
    Path path;
    // eye position (perspective) or direction (parallel projection)
    double ex = cam_.vx * cam_.dist, ey = cam_.vy * cam_.dist, ez = cam_.vz * cam_.dist;
    bool persp = cam_.dist > 0;
    auto facing = [&](const Poly3& P) {
      if (!P.cull) return true;
      if (!persp) return P.nx * cam_.vx + P.ny * cam_.vy + P.nz * cam_.vz > 0;
      const V3& p0 = P.v[0];
      return P.nx * (ex - p0[0]) + P.ny * (ey - p0[1]) + P.nz * (ez - p0[2]) > 0;
    };
    if (!(objs >= 2 || exact) || polys.size() < 2) {
      std::vector<std::pair<double, size_t>> order;
      order.reserve(polys.size());
      for (size_t i = 0; i < polys.size(); i++) {
        if (!facing(polys[i])) continue;
        double cx = 0, cy = 0, cz = 0;
        for (const V3& v : polys[i].v) { cx += v[0]; cy += v[1]; cz += v[2]; }
        double k = (double)polys[i].v.size();
        order.push_back({depth3(cx / k, cy / k, cz / k), i});
      }
      std::sort(order.begin(), order.end());
      for (auto& o : order) drawPoly(polys[o.second], st, path);
      return;
    }
    // BSP tree over all faces (faces that straddle a plane are split)
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    for (const Poly3& P : polys) for (const V3& v : P.v) for (int k = 0; k < 3; k++) { lo[k] = std::min(lo[k], v[k]); hi[k] = std::max(hi[k], v[k]); }
    double scale = std::max(hi[0] - lo[0], std::max(hi[1] - lo[1], hi[2] - lo[2]));
    double eps = std::max(1e-9, scale * 1e-9);
    const size_t cap = 600000;
    std::vector<BspNode> nodes;
    std::vector<int> all(polys.size());
    for (size_t i = 0; i < polys.size(); i++) all[i] = (int)i;
    struct Job { std::vector<int> ids; int parent; bool isFront; };
    std::vector<Job> jobs;
    jobs.push_back({std::move(all), -1, true});
    int root = -1;
    long long work = 0;
    while (!jobs.empty()) {
      Job job = std::move(jobs.back());
      jobs.pop_back();
      if (job.ids.empty()) continue;
      // choose the splitter among a sample of the faces: few splits, balanced sides
      size_t nsamp = std::min<size_t>(job.ids.size(), 10);
      int bestId = job.ids[0];
      double bestScore = 1e300;
      for (size_t s = 0; s < nsamp; s++) {
        int cand = job.ids[(s * job.ids.size()) / nsamp];
        const Poly3& C = polys[(size_t)cand];
        double d0 = C.nx * C.v[0][0] + C.ny * C.v[0][1] + C.nz * C.v[0][2];
        long long fr = 0, bk = 0, sp = 0;
        for (int id : job.ids) {
          if (id == cand) continue;
          bool pos = false, neg = false;
          for (const V3& v : polys[(size_t)id].v) { double dd = C.nx * v[0] + C.ny * v[1] + C.nz * v[2] - d0; if (dd > eps) pos = true; else if (dd < -eps) neg = true; }
          if (pos && neg) sp++; else if (pos) fr++; else if (neg) bk++;
        }
        double score = 6.0 * (double)sp + std::fabs((double)(fr - bk)) * 0.5;
        if (score < bestScore) { bestScore = score; bestId = cand; }
        if (job.ids.size() > 4000) break;  // on big lists the first candidate is good enough
      }
      Poly3 sp0 = polys[(size_t)bestId];
      double a = sp0.nx, b = sp0.ny, c = sp0.nz, d = a * sp0.v[0][0] + b * sp0.v[0][1] + c * sp0.v[0][2];
      BspNode node{a, b, c, d, {}, -1, -1};
      std::vector<int> fr, bk;
      work += (long long)job.ids.size();
      for (int id : job.ids) {
        if (id == bestId) { node.same.push_back(id); continue; }
        bool pos = false, neg = false;
        for (const V3& v : polys[(size_t)id].v) { double dd = a * v[0] + b * v[1] + c * v[2] - d; if (dd > eps) pos = true; else if (dd < -eps) neg = true; }
        if (pos && neg) {
          if (polys.size() > cap) { fr.push_back(id); continue; }  // too many fragments: stop splitting
          Poly3 F, B;
          splitPoly(polys[(size_t)id], a, b, c, d, eps, F, B);
          Poly3 keep = polys[(size_t)id];
          if (F.v.size() >= 3) { polys[(size_t)id] = F; fr.push_back(id); }
          if (B.v.size() >= 3) { polys.push_back(B); bk.push_back((int)polys.size() - 1); }
        } else if (pos) fr.push_back(id);
        else if (neg) bk.push_back(id);
        else node.same.push_back(id);
      }
      int idx = (int)nodes.size();
      nodes.push_back(std::move(node));
      if (job.parent < 0) root = idx;
      else if (job.isFront) nodes[(size_t)job.parent].front = idx;
      else nodes[(size_t)job.parent].back = idx;
      jobs.push_back({std::move(fr), idx, true});
      jobs.push_back({std::move(bk), idx, false});
      if ((work & 0xffff) == 0) tickWork(64);
    }
    tickWork(work / 64);
    // back-to-front traversal from the eye
    struct Visit { int node; int phase; };
    std::vector<Visit> stack;
    if (root >= 0) stack.push_back({root, 0});
    while (!stack.empty()) {
      Visit v = stack.back();
      stack.pop_back();
      if (v.node < 0) continue;
      const BspNode& N = nodes[(size_t)v.node];
      if (v.phase == 1) {  // draw this node's faces
        for (int id : N.same) if (facing(polys[(size_t)id])) drawPoly(polys[(size_t)id], st, path);
        continue;
      }
      double side = persp ? N.a * ex + N.b * ey + N.c * ez - N.d : N.a * cam_.vx + N.b * cam_.vy + N.c * cam_.vz;
      int nearSide = side >= 0 ? N.front : N.back, farSide = side >= 0 ? N.back : N.front;
      // stack order: far subtree first, then this node, then the near subtree
      stack.push_back({nearSide, 0});
      stack.push_back({v.node, 1});
      stack.push_back({farSide, 0});
    }
  }

  // ------------------------------------------------------------- objects
  void sceneOpts(const OptSet& o, bool& wire, bool& hidden, double& spec) {
    hidden = exFlag(o, X_HIDDEN);
    wire = exFlag(o, X_WIRE) || hidden;
    spec = exNum(o, X_SPEC, 0);
    if (exFlag(o, X_EXACT)) sceneExact_ = true;
  }
  void execSurface3(const Stmt& s, const Data3& d, const Style& st) {
    double x0 = eval(d.a), x1 = eval(d.b), y0 = eval(d.c), y1 = eval(d.d);
    int nx, ny;
    std::vector<double> Z;
    if (d.arr >= 0) {  // a matrix of heights: row = y, column = x (row 0 at y0, like a heat map)
      const Arr& A = arrs_[(size_t)d.arr];
      if (A.cols < 2 || A.d.size() / (size_t)A.cols < 2) rerr("surface: the matrix needs at least 2 rows and 2 columns");
      nx = A.cols - 1;
      ny = (int)(A.d.size() / (size_t)A.cols) - 1;
      if (!d.hasRange) { x0 = 0; x1 = nx; y0 = 0; y1 = ny; }
      Z.resize((size_t)(nx + 1) * (size_t)(ny + 1));
      for (int i = 0; i <= nx; i++) for (int j = 0; j <= ny; j++) Z[(size_t)i * (size_t)(ny + 1) + (size_t)j] = A.d[(size_t)j * (size_t)A.cols + (size_t)i];
    } else {
      int n = std::max(2, std::min((int)exNum(s.opt, X_NSAMP, 32), 400));
      nx = ny = n;
      Z.resize((size_t)(n + 1) * (size_t)(n + 1));
      tickWork((long long)(n + 1) * (n + 1) / 2);
      std::vector<double> ys((size_t)n + 1);
      for (int j = 0; j <= n; j++) ys[(size_t)j] = y0 + (y1 - y0) * j / n;
      for (int i = 0; i <= n; i++) {
        vars_[(size_t)d.sx] = x0 + (x1 - x0) * i / n;
        evalMany(d.f, d.sy, ys.data(), (size_t)n + 1, &Z[(size_t)i * (size_t)(n + 1)]);  // one column of the grid per pass
      }
    }
    if (!(fin(x0) && fin(x1) && fin(y0) && fin(y1))) rerr("surface ranges must be finite");
    double zlo = 1e300, zhi = -1e300;
    for (double z : Z) if (fin(z)) { zlo = std::min(zlo, z); zhi = std::max(zhi, z); }
    if (exFlag(s.opt, X_ZLO)) zlo = exNum(s.opt, X_ZLO, zlo);
    if (exFlag(s.opt, X_ZHI)) zhi = exNum(s.opt, X_ZHI, zhi);
    if (!(zhi > zlo)) { zlo -= 0.5; zhi = zlo + 1; }
    std::string cm = "viridis";
    exStr(s.opt, X_CMAP, cm);
    bool rev = false;
    int cid = cmapFind(cm, rev);
    if (cid < 0) rerr("unknown colour map '" + cm + "'");
    double amb = exNum(s.opt, X_AMB, 0.45), spec;
    bool wire, hidden;
    sceneOpts(s.opt, wire, hidden, spec);
    int obj = sceneObjs_++;
    auto Zat = [&](int i, int j) { return Z[(size_t)i * (size_t)(ny + 1) + (size_t)j]; };
    auto X = [&](int i) { return x0 + (x1 - x0) * i / nx; };
    auto Y = [&](int j) { return y0 + (y1 - y0) * j / ny; };
    std::vector<std::vector<V3>> shadowPolys;
    bool shadow = exFlag(s.opt, X_SHADOW);
    for (int i = 0; i < nx; i++) for (int j = 0; j < ny; j++) {
      double zz[4] = {Zat(i, j), Zat(i + 1, j), Zat(i + 1, j + 1), Zat(i, j + 1)};
      if (!(fin(zz[0]) && fin(zz[1]) && fin(zz[2]) && fin(zz[3]))) continue;
      std::vector<V3> q{V3{X(i), Y(j), zz[0]}, V3{X(i + 1), Y(j), zz[1]}, V3{X(i + 1), Y(j + 1), zz[2]}, V3{X(i), Y(j + 1), zz[3]}};
      double cz = (zz[0] + zz[1] + zz[2] + zz[3]) / 4;
      Color base = st.fillOn && !exFlag(s.opt, X_CMAP) ? st.fill : cmapAt(cid, rev, (cz - zlo) / (zhi - zlo));
      addPoly(q, base, amb, true, false, wire, hidden, obj, spec);
      if (shadow) shadowPolys.push_back(q);
    }
    if (shadow) addShadow(shadowPolys, exNum(s.opt, X_GROUND, zlo));
  }
  void solidPolys(const std::string& kind, double cx, double cy, double cz, double r, double h, int n, std::vector<std::vector<V3>>& out) {
    if (kind == "cube") {
      double a = r / 2;
      V3 p[8] = {V3{cx - a, cy - a, cz - a}, V3{cx + a, cy - a, cz - a}, V3{cx + a, cy + a, cz - a}, V3{cx - a, cy + a, cz - a},
                 V3{cx - a, cy - a, cz + a}, V3{cx + a, cy - a, cz + a}, V3{cx + a, cy + a, cz + a}, V3{cx - a, cy + a, cz + a}};
      out.push_back({p[0], p[3], p[2], p[1]}); out.push_back({p[4], p[5], p[6], p[7]}); out.push_back({p[0], p[1], p[5], p[4]});
      out.push_back({p[1], p[2], p[6], p[5]}); out.push_back({p[2], p[3], p[7], p[6]}); out.push_back({p[3], p[0], p[4], p[7]});
    } else if (kind == "sphere") {
      int nu = n, nv = std::max(4, n / 2);
      for (int i = 0; i < nu; i++) for (int j = 0; j < nv; j++) {
        double a0 = 2 * M_PI * i / nu, a1 = 2 * M_PI * (i + 1) / nu, b0 = -M_PI / 2 + M_PI * j / nv, b1 = -M_PI / 2 + M_PI * (j + 1) / nv;
        auto pt = [&](double a, double b) { return V3{cx + r * std::cos(b) * std::cos(a), cy + r * std::cos(b) * std::sin(a), cz + r * std::sin(b)}; };
        if (j == 0) out.push_back({pt(a0, b0), pt(a1, b1), pt(a0, b1)});  // the poles are triangles
        else if (j == nv - 1) out.push_back({pt(a0, b0), pt(a1, b0), pt(a0, b1)});
        else out.push_back({pt(a0, b0), pt(a1, b0), pt(a1, b1), pt(a0, b1)});
      }
    } else if (kind == "torus") {  // r = major radius, h = tube radius
      int nu = n, nv = std::max(6, n / 2);
      for (int i = 0; i < nu; i++) for (int j = 0; j < nv; j++) {
        double a0 = 2 * M_PI * i / nu, a1 = 2 * M_PI * (i + 1) / nu, b0 = 2 * M_PI * j / nv, b1 = 2 * M_PI * (j + 1) / nv;
        auto pt = [&](double a, double b) { return V3{cx + (r + h * std::cos(b)) * std::cos(a), cy + (r + h * std::cos(b)) * std::sin(a), cz + h * std::sin(b)}; };
        out.push_back({pt(a0, b0), pt(a1, b0), pt(a1, b1), pt(a0, b1)});
      }
    } else {  // cylinder, cone: axis along z from cz to cz + h
      bool cone = kind == "cone";
      for (int i = 0; i < n; i++) {
        double a0 = 2 * M_PI * i / n, a1 = 2 * M_PI * (i + 1) / n;
        V3 b0{cx + r * std::cos(a0), cy + r * std::sin(a0), cz}, b1{cx + r * std::cos(a1), cy + r * std::sin(a1), cz};
        V3 t0{cx + (cone ? 0 : r * std::cos(a0)), cy + (cone ? 0 : r * std::sin(a0)), cz + h}, t1{cx + (cone ? 0 : r * std::cos(a1)), cy + (cone ? 0 : r * std::sin(a1)), cz + h};
        if (cone) out.push_back({b0, b1, t0}); else out.push_back({b0, b1, t1, t0});
        out.push_back({V3{cx, cy, cz}, b1, b0});
        if (!cone) out.push_back({V3{cx, cy, cz + h}, t0, t1});
      }
    }
  }
  void execSolid3(const Stmt& s, const Data3& d, const Style& st) {
    double cx = 0, cy = 0, cz = 0;
    if (d.pt.kind == 4) { cx = eval(d.pt.a); cy = eval(d.pt.b); cz = eval(d.pt.c); }
    else if (d.pt.kind == 0) { cx = eval(d.pt.a); cy = eval(d.pt.b); }
    else rerr("a solid's centre must be written like (x,y,z)");
    bool two = d.kind == "cylinder" || d.kind == "cone" || d.kind == "torus";
    double r = eval(d.a), h = two ? eval(d.b) : 0;
    if (!fin(cx + cy + cz + r + h) || r <= 0 || (two && h <= 0)) rerr("a solid needs a positive size");
    int n = std::max(6, std::min((int)exNum(s.opt, X_NSAMP, 24), 200));
    double amb = exNum(s.opt, X_AMB, 0.4), spec;
    bool wire, hidden;
    sceneOpts(s.opt, wire, hidden, spec);
    Color base = st.fillOn ? st.fill : Color{0.55, 0.68, 0.85};
    std::vector<std::vector<V3>> polys;
    solidPolys(d.kind, cx, cy, cz, r, h, n, polys);
    int obj = sceneObjs_++;
    for (const auto& q : polys) addPoly(q, base, amb, false, true, wire, hidden, obj, spec);
    if (exFlag(s.opt, X_SHADOW)) {
      double zlo = d.kind == "sphere" ? cz - r : (d.kind == "cube" ? cz - r / 2 : (d.kind == "torus" ? cz - h : cz));
      addShadow(polys, exNum(s.opt, X_GROUND, zlo));
    }
  }
  // mesh V F: V is a list of 3D points, F a matrix whose rows are vertex numbers (3 or 4 per face, counter-clockwise from outside)
  void execMesh3(const Stmt& s, const Data3& d, const Style& st) {
    const Arr& Vv = arrs_[(size_t)d.arr];
    const Arr& Ff = arrs_[(size_t)d.arr2];
    if (Vv.arity != 3) rerr("mesh: the first list must hold 3D points like (x, y, z)");
    if (Ff.cols < 3 || Ff.cols > 4) rerr("mesh: the faces are a matrix with 3 or 4 vertex numbers per row, like [[0,1,2],[0,2,3]]");
    size_t nv = Vv.d.size() / 3, nf = Ff.d.size() / (size_t)Ff.cols;
    double amb = exNum(s.opt, X_AMB, 0.4), spec;
    bool wire, hidden;
    sceneOpts(s.opt, wire, hidden, spec);
    Color base = st.fillOn ? st.fill : Color{0.75, 0.62, 0.45};
    int obj = sceneObjs_++;
    std::vector<std::vector<V3>> polys;
    for (size_t f = 0; f < nf; f++) {
      std::vector<V3> q;
      for (int k = 0; k < Ff.cols; k++) {
        double iv = Ff.d[f * (size_t)Ff.cols + (size_t)k];
        if (!fin(iv) || iv < 0 || (size_t)(iv + 0.5) >= nv) rerr("mesh: face " + std::to_string(f) + " uses vertex " + std::to_string((long)iv) + ", but there are only " + std::to_string(nv) + " points");
        size_t vi = (size_t)(iv + 0.5);
        q.push_back(V3{Vv.d[vi * 3], Vv.d[vi * 3 + 1], Vv.d[vi * 3 + 2]});
      }
      addPoly(q, base, amb, true, false, wire, hidden, obj, spec);
      polys.push_back(q);
    }
    if (exFlag(s.opt, X_SHADOW)) {
      double zlo = 1e300;
      for (size_t i = 0; i < nv; i++) zlo = std::min(zlo, Vv.d[i * 3 + 2]);
      addShadow(polys, exNum(s.opt, X_GROUND, zlo));
    }
  }
