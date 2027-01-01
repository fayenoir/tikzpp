// scene3.inc - the 3D scene: storage and the object builders (0.4.1). Included inside class Engine.
// Objects are built from triangles (and a few flat polygons) with a normal at every corner. Nothing is painted
// here: render3.inc shades, orders and draws everything when the scene is flushed.

  static double v3dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
  static V3 v3sub(const V3& a, const V3& b) { return V3{{a[0] - b[0], a[1] - b[1], a[2] - b[2]}}; }
  static V3 v3add(const V3& a, const V3& b) { return V3{{a[0] + b[0], a[1] + b[1], a[2] + b[2]}}; }
  static V3 v3mul(const V3& a, double k) { return V3{{a[0] * k, a[1] * k, a[2] * k}}; }
  static V3 v3cross(const V3& a, const V3& b) { return V3{{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}}; }
  static double v3len(const V3& a) { return std::sqrt(v3dot(a, a)); }
  static V3 v3unit(const V3& a) { double l = v3len(a); return l > 1e-300 ? V3{{a[0] / l, a[1] / l, a[2] / l}} : V3{{0, 0, 0}}; }
  static V3 v3lerp(const V3& a, const V3& b, double t) { return V3{{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t}}; }

  struct Vx { V3 p{{0, 0, 0}}; V3 n{{0, 0, 1}}; double s = 0; bool skipNext = false; };  // corner: position, shading normal, colour-map value; skipNext: the edge to the next corner is a triangulation diagonal (not outlined)
  struct Material {
    Color base{0.55, 0.68, 0.85};
    int cmap = -1; bool rev = false; double slo = 0, shi = 1;
    double amb = 0.4, spec = 0, shine = 28, rim = 0, alpha = 1;
    bool lit = true, smooth = true, twoSided = true, cull = false, flipCull = false, recv = true, wire = false, hidden = false, outline = false;
    Color line{0.1, 0.1, 0.1};
    double lw = 0.4;
  };
  struct SceneObj { bool cast = false, floor = false, hf = false, convex = false, gzSet = false, edges = false; double gz = 0, edgeCos = 0.77; };
  struct Item {  // 0 polygon (convex, 3 or more corners), 1 segment, 2 dot: the last two only come from draped drawings
    std::vector<Vx> v;
    uint8_t kind = 0;
    int mat = 0, obj = 0, sty = -1, host = -1;  // host: the surface triangle a draped piece lies on (it is drawn right after it)
    double nx = 0, ny = 0, nz = 1, key = 0;
  };
  struct FreeItem {  // lines, dots, text and ticks that live in space and are hidden by surfaces
    uint8_t kind = 0;  // 0 polyline, 1 dot, 2 text, 3 tick
    std::vector<V3> pts;
    int sty = -1;
    double r = 0, dx = 0, dy = 0;
    bool ghost = false;
    Label L;
  };
  struct Host {  // a named surface that 2D drawings can be draped over
    int obj = -1, mat = -1, nu = 0, nv = 0;
    double u0 = 0, u1 = 1, v0 = 0, v1 = 1;
    std::vector<int> cellTri;    // 2 item numbers per cell (-1: none)
    std::vector<uint8_t> diag;   // per cell: which diagonal splits it
    double scale = 1;
  };
  std::vector<Item> items_;
  std::vector<FreeItem> free_;
  std::vector<Material> mats_;
  std::vector<SceneObj> objs3_;
  std::vector<Style> sty3_;
  std::map<std::string, Host> hosts_;
  bool sceneExact_ = false;

  bool sceneBusy() const { return !items_.empty() || !free_.empty(); }
  void clearScene() {
    items_.clear(); free_.clear(); mats_.clear(); objs3_.clear(); sty3_.clear(); hosts_.clear();
    sceneExact_ = false;
  }
  int styIdx(const Style& st) { sty3_.push_back(st); return (int)sty3_.size() - 1; }
  int addMat(const Material& m) { mats_.push_back(m); return (int)mats_.size() - 1; }
  int addObj(const SceneObj& o) { objs3_.push_back(o); return (int)objs3_.size() - 1; }

  // ---- free items
  void addFreeLine(const std::vector<V3>& pts, const Style& st, bool ghost) {
    if (pts.size() < 2) return;
    FreeItem f;
    f.kind = 0; f.pts = pts; f.sty = styIdx(st); f.ghost = ghost;
    free_.push_back(std::move(f));
  }
  void addFreeDot(const V3& p, double r, const Style& st, bool ghost) {
    FreeItem f;
    f.kind = 1; f.pts.push_back(p); f.sty = styIdx(st); f.r = r; f.ghost = ghost;
    free_.push_back(std::move(f));
  }
  void addFreeLabel(const V3& p, const std::string& text, const Style& st, int fx, int fy, double dx, double dy, const std::string& font, double rot, double width) {
    FreeItem f;
    f.kind = 2; f.pts.push_back(p); f.dx = dx; f.dy = dy;
    f.L.text = text; f.L.font = font; f.L.rot = rot; f.L.fx = fx; f.L.fy = fy; f.L.width = width;
    if (st.colorSet) f.L.color = rgbStr(st.stroke);
    free_.push_back(std::move(f));
  }
  void freeTick(const V3& p, double ox, double oy, double len, const Style& st) {
    FreeItem f;
    f.kind = 3; f.pts.push_back(p); f.dx = ox * len; f.dy = oy * len; f.sty = styIdx(st);
    free_.push_back(std::move(f));
  }

  // ---- geometry
  int addItem(std::vector<Vx>&& v, int mat, int obj, bool faceNormals) {
    size_t n = v.size();
    if (n < 3) return -1;
    double nx = 0, ny = 0, nz = 0, e2 = 0;
    for (size_t k = 0; k < n; k++) {
      const V3& a = v[k].p; const V3& b = v[(k + 1) % n].p;
      nx += (a[1] - b[1]) * (a[2] + b[2]); ny += (a[2] - b[2]) * (a[0] + b[0]); nz += (a[0] - b[0]) * (a[1] + b[1]);
      V3 e = v3sub(a, b);
      e2 = std::max(e2, v3dot(e, e));
    }
    double len = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (!fin(len) || !(len > 1e-11 * e2)) return -1;  // degenerate or a sliver
    if (items_.size() > 4000000) rerr("the 3D scene is too large (more than 4 million faces)");
    Item it;
    it.nx = nx / len; it.ny = ny / len; it.nz = nz / len;
    it.mat = mat; it.obj = obj;
    if (faceNormals) for (Vx& x : v) x.n = V3{{it.nx, it.ny, it.nz}};
    it.v = std::move(v);
    items_.push_back(std::move(it));
    return (int)items_.size() - 1;
  }
  static uint64_t posKey(const V3& c, double q) {
    uint64_t h = (uint64_t)(int64_t)std::llround(c[0] / q) * 0x9E3779B97F4A7C15ull;
    h ^= ((uint64_t)(int64_t)std::llround(c[1] / q) + 0x7F4A7C15ull + (h << 6) + (h >> 2)) * 0xC2B2AE3D27D4EB4Full;
    h ^= ((uint64_t)(int64_t)std::llround(c[2] / q) + 0x1B873593ull + (h << 6) + (h >> 2)) * 0x165667B19E3779F9ull;
    return h;
  }
  // is the surface made of items [i0,i1) closed (every edge shared by exactly two faces)? which way does it face? is it convex?
  // Closed surfaces can drop their back faces; closed convex ones need no depth sorting at all.
  void analyseClosed(size_t i0, size_t i1, double scale, int mat, int obj) {
    struct E { uint64_t a, b; uint32_t item; uint8_t k; float len; };
    std::vector<E> es;
    double q = scale * 1e-9;
    if (!(q > 0)) return;
    double vol = 0;
    for (size_t i = i0; i < i1; i++) {
      const Item& it = items_[i];
      if (it.kind != 0) continue;
      size_t n = it.v.size();
      for (size_t k = 0; k < n; k++) {
        uint64_t a = posKey(it.v[k].p, q), b = posKey(it.v[(k + 1) % n].p, q);
        if (a == b) continue;
        es.push_back(E{std::min(a, b), std::max(a, b), (uint32_t)i, (uint8_t)k, (float)v3len(v3sub(it.v[k].p, it.v[(k + 1) % n].p))});
      }
      for (size_t k = 1; k + 1 < n; k++) vol += v3dot(it.v[0].p, v3cross(it.v[k].p, it.v[k + 1].p)) / 6;
    }
    if (es.empty()) return;
    std::sort(es.begin(), es.end(), [](const E& x, const E& y) { return x.a != y.a ? x.a < y.a : x.b < y.b; });
    bool closed = true, convex = true;
    double sgn = vol >= 0 ? 1 : -1, tol = scale * 1e-5;
    std::vector<size_t> bnd;  // edges used once: openings, or seams that do not close exactly (u = 0..6.2832)
    auto convexPair = [&](const E& ea, const E& eb) {
      const Item& A = items_[ea.item]; const Item& B = items_[eb.item];
      V3 nA = v3mul(V3{{A.nx, A.ny, A.nz}}, sgn);
      const V3& pa = A.v[ea.k].p; const V3& pb = A.v[(ea.k + 1) % A.v.size()].p;
      for (size_t k = 0; k < B.v.size(); k++) {
        const V3& c = B.v[k].p;
        if (v3len(v3sub(c, pa)) < 1e-4 * scale || v3len(v3sub(c, pb)) < 1e-4 * scale) continue;
        if (v3dot(nA, v3sub(c, A.v[0].p)) > tol) convex = false;
      }
    };
    for (size_t g0 = 0; g0 < es.size() && closed;) {
      size_t g1 = g0 + 1;
      while (g1 < es.size() && es[g1].a == es[g0].a && es[g1].b == es[g0].b) g1++;
      if (g1 - g0 == 2) convexPair(es[g0], es[g0 + 1]);
      else if (g1 - g0 == 1) { if (es[g0].len >= 3e-5 * scale) bnd.push_back(g0); }  // tiny ones are the gap a parametric pole leaves
      else closed = false;
      g0 = g1;
    }
    if (closed && !bnd.empty()) {
      if (bnd.size() > 6000) closed = false;
      std::vector<char> used(bnd.size(), 0);
      double tp = 6e-5 * scale;
      for (size_t i = 0; i < bnd.size() && closed; i++) {
        if (used[i]) continue;
        const E& ei = es[bnd[i]];
        const Item& Ii = items_[ei.item];
        const V3& ia = Ii.v[ei.k].p; const V3& ib = Ii.v[(ei.k + 1) % Ii.v.size()].p;
        bool found = false;
        for (size_t j = i + 1; j < bnd.size() && !found; j++) {
          if (used[j]) continue;
          const E& ej = es[bnd[j]];
          const Item& Ij = items_[ej.item];
          const V3& ja = Ij.v[ej.k].p; const V3& jb = Ij.v[(ej.k + 1) % Ij.v.size()].p;
          bool same = v3len(v3sub(ia, ja)) < tp && v3len(v3sub(ib, jb)) < tp, rev = v3len(v3sub(ia, jb)) < tp && v3len(v3sub(ib, ja)) < tp;
          if (same || rev) { used[i] = used[j] = 1; found = true; convexPair(ei, ej); }
        }
        if (!found) closed = false;
      }
    }
    if (!closed) return;
    mats_[(size_t)mat].cull = true;
    mats_[(size_t)mat].flipCull = vol < 0;
    objs3_[(size_t)obj].convex = convex;
  }
  // smooth corner normals for items [i0,i1): faces that meet at a point share their normals when the angle between them is below the crease angle
  void weldNormals(size_t i0, size_t i1, double creaseCos, double scale) {
    struct Ce { uint64_t key; uint32_t item; uint8_t corner; V3 w; };
    std::vector<Ce> ce;
    ce.reserve((i1 - i0) * 3);
    double q = scale * 1e-9;
    if (!(q > 0)) q = 1e-12;
    for (size_t i = i0; i < i1; i++) {
      const Item& it = items_[i];
      if (it.kind != 0) continue;
      size_t n = it.v.size();
      V3 fn{{it.nx, it.ny, it.nz}};
      for (size_t k = 0; k < n; k++) {
        const V3& c = it.v[k].p;
        V3 e1 = v3sub(it.v[(k + 1) % n].p, c), e2 = v3sub(it.v[(k + n - 1) % n].p, c);
        double ang = std::atan2(v3len(v3cross(e1, e2)), v3dot(e1, e2));
        uint64_t h = posKey(c, q);
        ce.push_back(Ce{h, (uint32_t)i, (uint8_t)k, v3mul(fn, ang)});
      }
    }
    std::sort(ce.begin(), ce.end(), [](const Ce& a, const Ce& b) { return a.key < b.key; });
    double tol = scale * 1e-6;
    for (size_t g0 = 0; g0 < ce.size();) {
      size_t g1 = g0 + 1;
      while (g1 < ce.size() && ce[g1].key == ce[g0].key) g1++;
      if (g1 - g0 > 1) {
        for (size_t a = g0; a < g1; a++) {
          Item& ia = items_[ce[a].item];
          const V3& pa = ia.v[ce[a].corner].p;
          V3 fa{{ia.nx, ia.ny, ia.nz}}, sum{{0, 0, 0}};
          for (size_t b = g0; b < g1; b++) {
            const Item& ib = items_[ce[b].item];
            const V3& pb = ib.v[ce[b].corner].p;
            if (std::fabs(pa[0] - pb[0]) > tol || std::fabs(pa[1] - pb[1]) > tol || std::fabs(pa[2] - pb[2]) > tol) continue;
            if (v3dot(fa, V3{{ib.nx, ib.ny, ib.nz}}) < creaseCos) continue;
            sum = v3add(sum, ce[b].w);
          }
          V3 u = v3unit(sum);
          ia.v[ce[a].corner].n = v3len(u) > 0.5 ? u : fa;
        }
      } else {
        const Item& it = items_[ce[g0].item];
        items_[ce[g0].item].v[ce[g0].corner].n = V3{{it.nx, it.ny, it.nz}};
      }
      g0 = g1;
    }
  }

  // ---- materials and objects
  Material makeMat(const Stmt& s, const Style& st, double defAmb) {
    Material m;
    m.amb = exNum(s.opt, X_AMB, ambientG_ >= 0 ? ambientG_ : defAmb);
    m.spec = exNum(s.opt, X_SPEC, 0);
    m.shine = exNum(s.opt, X_SHINE, 28);
    m.rim = exNum(s.opt, X_RIM, 0);
    m.alpha = st.fa < 1 ? std::max(0.0, st.fa) : 1;
    if (!(m.amb >= 0 && m.amb <= 1)) rerr("ambient must be between 0 and 1");
    if (!(m.spec >= 0 && m.spec <= 4)) rerr("spec must be between 0 and 4");
    if (!(m.shine >= 1 && m.shine <= 5000)) rerr("shine must be between 1 and 5000");
    if (!(m.rim >= 0 && m.rim <= 2)) rerr("rim must be between 0 and 2");
    m.wire = exFlag(s.opt, X_WIRE);
    m.hidden = exFlag(s.opt, X_HIDDEN);
    m.smooth = !exFlag(s.opt, X_FLAT);
    m.recv = !exFlag(s.opt, X_NORECV);
    m.lit = !exFlag(s.opt, X_UNLIT) && !m.hidden;
    m.outline = m.wire || m.hidden;
    if (st.colorSet) m.line = st.stroke;
    if (st.lw > 0) m.lw = st.lw;
    if (exFlag(s.opt, X_EXACT)) sceneExact_ = true;
    return m;
  }
  double creaseCosOf(const Stmt& s, double defDeg) {
    double a = exNum(s.opt, X_CREASE, defDeg);
    if (!(a >= 0 && a <= 180)) rerr("crease must be an angle between 0 and 180 degrees");
    return std::cos(a * M_PI / 180);
  }
  int makeObj(const Stmt& s, bool hf, bool convex, double zlo) {
    SceneObj o;
    o.hf = hf; o.convex = convex;
    o.cast = exFlag(s.opt, X_SHADOW) && !exFlag(s.opt, X_NOCAST);
    o.floor = o.cast && !exFlag(s.opt, X_NOFLOOR);
    o.edges = exFlag(s.opt, X_EDGES);
    o.edgeCos = creaseCosOf(s, 40);
    o.gzSet = exFlag(s.opt, X_GROUND);
    o.gz = exNum(s.opt, X_GROUND, zlo);
    if (!fin(o.gz)) rerr("ground must be a number");
    return addObj(o);
  }

  // a grid of vertices -> two triangles per cell. P, S, ok have (nu+1)*(nv+1) entries, index i*(nv+1)+j
  void buildGrid(int nu, int nv, const std::vector<V3>& P, const std::vector<V3>* N, const std::vector<double>& S, const std::vector<uint8_t>& ok,
                 int mat, int obj, bool smooth, double creaseCos, Host* host) {
    size_t i0 = items_.size();
    auto id = [&](int i, int j) { return (size_t)i * (size_t)(nv + 1) + (size_t)j; };
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    for (size_t k = 0; k < P.size(); k++) if (ok[k]) for (int c = 0; c < 3; c++) { lo[c] = std::min(lo[c], P[k][(size_t)c]); hi[c] = std::max(hi[c], P[k][(size_t)c]); }
    double scale = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-12});
    if (host) { host->nu = nu; host->nv = nv; host->cellTri.assign((size_t)nu * (size_t)nv * 2, -1); host->diag.assign((size_t)nu * (size_t)nv, 0); host->scale = scale; }
    auto vx = [&](size_t k) {
      Vx v; v.p = P[k]; v.s = S[k];
      if (N) v.n = (*N)[k];
      return v;
    };
    items_.reserve(items_.size() + (size_t)nu * (size_t)nv * 2);
    for (int i = 0; i < nu; i++) for (int j = 0; j < nv; j++) {
      size_t c[4] = {id(i, j), id(i + 1, j), id(i + 1, j + 1), id(i, j + 1)};
      bool o[4] = {ok[c[0]] != 0, ok[c[1]] != 0, ok[c[2]] != 0, ok[c[3]] != 0};
      int nbad = !o[0] + !o[1] + !o[2] + !o[3];
      if (nbad > 1) continue;
      int diag;
      if (nbad == 1) diag = (!o[0] || !o[2]) ? 1 : 0;
      else {
        V3 d0 = v3sub(P[c[0]], P[c[2]]), d1 = v3sub(P[c[1]], P[c[3]]);
        diag = v3dot(d0, d0) <= v3dot(d1, d1) ? 0 : 1;
      }
      static const int T[2][2][3] = {{{0, 1, 2}, {0, 2, 3}}, {{0, 1, 3}, {1, 2, 3}}};
      size_t cell = (size_t)i * (size_t)nv + (size_t)j;
      if (host) host->diag[cell] = (uint8_t)diag;
      for (int t = 0; t < 2; t++) {
        if (!(o[T[diag][t][0]] && o[T[diag][t][1]] && o[T[diag][t][2]])) continue;
        std::vector<Vx> v{vx(c[(size_t)T[diag][t][0]]), vx(c[(size_t)T[diag][t][1]]), vx(c[(size_t)T[diag][t][2]])};
        if (nbad == 0) v[(size_t)(diag == 0 ? (t == 0 ? 2 : 0) : (t == 0 ? 1 : 2))].skipNext = true;  // the diagonal shared by both triangles
        int k = addItem(std::move(v), mat, obj, !smooth);
        if (host) host->cellTri[cell * 2 + (size_t)t] = k;
      }
    }
    if (smooth && !N) weldNormals(i0, items_.size(), creaseCos, scale);
  }

  // colour-map choice shared by surfaces: fill colour, or a map (viridis unless cmap= says otherwise)
  void pickColour(Material& m, const Stmt& s, const Style& st) {
    if (st.fillOn && !exFlag(s.opt, X_CMAP)) { m.base = st.fill; m.cmap = -1; return; }
    std::string cm = "viridis";
    exStr(s.opt, X_CMAP, cm);
    bool rev = false;
    int cid = cmapFind(cm, rev);
    if (cid < 0) rerr("unknown colour map '" + cm + "'");
    m.cmap = cid; m.rev = rev;
  }

  void execSurface3(const Stmt& s, const Data3& d, const Style& st) {
    bool param = d.kind == "param";
    double x0 = 0, x1 = 1, y0 = 0, y1 = 1;
    if (d.hasRange || d.arr < 0) { x0 = eval(d.a); x1 = eval(d.b); y0 = eval(d.c); y1 = eval(d.d); }
    if (!(fin(x0) && fin(x1) && fin(y0) && fin(y1))) rerr("surface ranges must be finite");
    int nx, ny;
    std::vector<double> Z;
    std::vector<V3> P;
    std::vector<double> U, W;  // the two parameters of every vertex, for by=u / by=v
    std::vector<uint8_t> ok;
    int nsamp = (int)exNum(s.opt, X_NSAMP, param ? 48 : 40);
    if (d.arr >= 0) {  // a matrix of heights: row = y, column = x (row 0 at y0, like a heat map)
      const Arr& A = arrs_[(size_t)d.arr];
      if (A.cols < 2 || A.d.size() / (size_t)A.cols < 2) rerr("surface: the matrix needs at least 2 rows and 2 columns");
      nx = A.cols - 1;
      ny = (int)(A.d.size() / (size_t)A.cols) - 1;
      if (!d.hasRange) { x0 = 0; x1 = nx; y0 = 0; y1 = ny; }
      Z.resize((size_t)(nx + 1) * (size_t)(ny + 1));
      for (int i = 0; i <= nx; i++) for (int j = 0; j <= ny; j++) Z[(size_t)i * (size_t)(ny + 1) + (size_t)j] = A.d[(size_t)j * (size_t)A.cols + (size_t)i];
    } else if (param) {
      nx = (int)exNum(s.opt, X_NU, nsamp);
      ny = (int)exNum(s.opt, X_NV, nsamp);
      nx = std::max(2, std::min(nx, 600)); ny = std::max(2, std::min(ny, 600));
    } else {
      nx = ny = std::max(2, std::min(nsamp, 600));
      Z.resize((size_t)(nx + 1) * (size_t)(ny + 1));
      tickWork((long long)(nx + 1) * (ny + 1) / 2);
      std::vector<double> ys((size_t)ny + 1);
      for (int j = 0; j <= ny; j++) ys[(size_t)j] = y0 + (y1 - y0) * j / ny;
      for (int i = 0; i <= nx; i++) {
        vars_[(size_t)d.sx] = x0 + (x1 - x0) * i / nx;
        evalMany(d.f, d.sy, ys.data(), (size_t)ny + 1, &Z[(size_t)i * (size_t)(ny + 1)]);  // one column of the grid per pass
      }
    }
    size_t cnt = (size_t)(nx + 1) * (size_t)(ny + 1);
    P.resize(cnt); ok.assign(cnt, 1); U.resize(cnt); W.resize(cnt);
    if (param) tickWork((long long)cnt);
    for (int i = 0; i <= nx; i++) for (int j = 0; j <= ny; j++) {
      size_t k = (size_t)i * (size_t)(ny + 1) + (size_t)j;
      double u = x0 + (x1 - x0) * i / nx, v = y0 + (y1 - y0) * j / ny;
      U[k] = u; W[k] = v;
      if (param) {
        vars_[(size_t)d.sx] = u; vars_[(size_t)d.sy] = v;
        P[k] = V3{{eval(d.pt.a), eval(d.pt.b), eval(d.pt.c)}};
      } else P[k] = V3{{u, v, Z[k]}};
      if (!(fin(P[k][0]) && fin(P[k][1]) && fin(P[k][2]))) ok[k] = 0;
    }
    std::string by = "z";
    exStr(s.opt, X_BY, by);
    if (by != "z" && by != "x" && by != "y" && by != "u" && by != "v") rerr("by= must be z, x, y, u or v");
    std::vector<double> S(cnt, 0.0);
    double slo = 1e300, shi = -1e300, zlo = 1e300;
    for (size_t k = 0; k < cnt; k++) {
      if (!ok[k]) continue;
      S[k] = by == "z" ? P[k][2] : by == "x" ? P[k][0] : by == "y" ? P[k][1] : by == "u" ? U[k] : W[k];
      slo = std::min(slo, S[k]); shi = std::max(shi, S[k]);
      zlo = std::min(zlo, P[k][2]);
    }
    if (slo > shi) rerr("surface: no finite points to draw");
    if (exFlag(s.opt, X_ZLO)) slo = exNum(s.opt, X_ZLO, slo);
    if (exFlag(s.opt, X_ZHI)) shi = exNum(s.opt, X_ZHI, shi);
    if (!(shi > slo)) { slo -= 0.5; shi = slo + 1; }
    Material m = makeMat(s, st, 0.45);
    pickColour(m, s, st);
    m.slo = slo; m.shi = shi;
    int mat = addMat(m);
    int obj = makeObj(s, !param, false, zlo);
    Host h;
    h.obj = obj; h.mat = mat; h.u0 = x0; h.u1 = x1; h.v0 = y0; h.v1 = y1;
    std::string nm;
    bool named = exStr(s.opt, X_NAME, nm);
    size_t i0 = items_.size();
    buildGrid(nx, ny, P, nullptr, S, ok, mat, obj, m.smooth, creaseCosOf(s, 75), named ? &h : nullptr);
    if (param) {
      double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
      for (size_t k = 0; k < cnt; k++) if (ok[k]) for (size_t c = 0; c < 3; c++) { lo[c] = std::min(lo[c], P[k][c]); hi[c] = std::max(hi[c], P[k][c]); }
      analyseClosed(i0, items_.size(), std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-12}), mat, obj);
    }
    if (named) hosts_[nm] = h;
  }

  void execSolid3(const Stmt& s, const Data3& d, const Style& st) {
    double cx = 0, cy = 0, cz = 0;
    if (d.pt.kind == 4) { cx = eval(d.pt.a); cy = eval(d.pt.b); cz = eval(d.pt.c); }
    else if (d.pt.kind == 0) { cx = eval(d.pt.a); cy = eval(d.pt.b); }
    else rerr("a solid's centre must be written like (x,y,z)");
    bool two = d.kind == "cylinder" || d.kind == "cone" || d.kind == "torus";
    double r = eval(d.a), h = two ? eval(d.b) : 0;
    if (!fin(cx + cy + cz + r + h) || r <= 0 || (two && h <= 0)) rerr("a solid needs a positive size");
    int n = std::max(6, std::min((int)exNum(s.opt, X_NSAMP, 48), 400));
    Material m = makeMat(s, st, 0.4);
    m.base = st.fillOn ? st.fill : Color{0.55, 0.68, 0.85};
    m.twoSided = false; m.cull = true;
    if (d.kind == "cube") m.smooth = false;  // a cube has edges
    int mat = addMat(m);
    double zlo = d.kind == "sphere" ? cz - r : (d.kind == "cube" ? cz - r / 2 : (d.kind == "torus" ? cz - h : cz));
    bool convex = d.kind != "torus";
    int obj = makeObj(s, false, convex, zlo);
    std::string nm;
    bool named = exStr(s.opt, X_NAME, nm);
    double cc = creaseCosOf(s, 80);
    (void)cc;
    auto gridSolid = [&](int nu, int nv, double u0, double u1, double v0, double v1, auto&& at) {
      size_t cnt = (size_t)(nu + 1) * (size_t)(nv + 1);
      std::vector<V3> P(cnt), N(cnt);
      std::vector<double> S(cnt);
      std::vector<uint8_t> ok(cnt, 1);
      for (int i = 0; i <= nu; i++) for (int j = 0; j <= nv; j++) {
        size_t k = (size_t)i * (size_t)(nv + 1) + (size_t)j;
        at(i, j, P[k], N[k]);
        S[k] = P[k][2];
      }
      Material mm = mats_[(size_t)mat];
      mats_[(size_t)mat].slo = cz - r - h; mats_[(size_t)mat].shi = cz + r + h;
      Host hh;
      hh.obj = obj; hh.mat = mat; hh.u0 = u0; hh.u1 = u1; hh.v0 = v0; hh.v1 = v1;
      buildGrid(nu, nv, P, mm.smooth ? &N : nullptr, S, ok, mat, obj, mm.smooth, 1, named ? &hh : nullptr);
      if (named) hosts_[nm] = hh;
    };
    auto tri = [&](V3 a, V3 b, V3 c, V3 na, V3 nb, V3 nc, bool spokes = false) {
      std::vector<Vx> v(3);
      v[0].p = a; v[1].p = b; v[2].p = c; v[0].n = na; v[1].n = nb; v[2].n = nc;
      if (spokes) { v[0].skipNext = true; v[2].skipNext = true; }  // a cap fan: only the rim is an edge
      addItem(std::move(v), mat, obj, !m.smooth);
    };
    if (d.kind == "cube") {
      double a = r / 2;
      V3 p[8] = {V3{{cx - a, cy - a, cz - a}}, V3{{cx + a, cy - a, cz - a}}, V3{{cx + a, cy + a, cz - a}}, V3{{cx - a, cy + a, cz - a}},
                 V3{{cx - a, cy - a, cz + a}}, V3{{cx + a, cy - a, cz + a}}, V3{{cx + a, cy + a, cz + a}}, V3{{cx - a, cy + a, cz + a}}};
      static const int F[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
      for (const auto& f : F) {
        std::vector<Vx> v(4);
        for (int k = 0; k < 4; k++) v[(size_t)k].p = p[f[k]];
        addItem(std::move(v), mat, obj, true);
      }
    } else if (d.kind == "sphere") {
      int nu = n, nv = std::max(8, n / 2);
      gridSolid(nu, nv, 0, 360, -90, 90, [&](int i, int j, V3& P, V3& N) {
        double a = 2 * M_PI * i / nu, b = -M_PI / 2 + M_PI * j / nv;
        N = V3{{std::cos(b) * std::cos(a), std::cos(b) * std::sin(a), std::sin(b)}};
        P = V3{{cx + r * N[0], cy + r * N[1], cz + r * N[2]}};
      });
    } else if (d.kind == "torus") {  // r = major radius, h = tube radius
      int nu = n, nv = std::max(12, n / 2);
      gridSolid(nu, nv, 0, 360, 0, 360, [&](int i, int j, V3& P, V3& N) {
        double a = 2 * M_PI * i / nu, b = 2 * M_PI * j / nv;
        N = V3{{std::cos(b) * std::cos(a), std::cos(b) * std::sin(a), std::sin(b)}};
        P = V3{{cx + (r + h * std::cos(b)) * std::cos(a), cy + (r + h * std::cos(b)) * std::sin(a), cz + h * std::sin(b)}};
      });
    } else if (d.kind == "cylinder") {  // axis along z from cz to cz + h
      gridSolid(n, 1, 0, 360, 0, h, [&](int i, int j, V3& P, V3& N) {
        double a = 2 * M_PI * i / n;
        N = V3{{std::cos(a), std::sin(a), 0}};
        P = V3{{cx + r * N[0], cy + r * N[1], cz + (j ? h : 0)}};
      });
      V3 dn{{0, 0, -1}}, up{{0, 0, 1}};
      for (int i = 0; i < n; i++) {
        double a0 = 2 * M_PI * i / n, a1 = 2 * M_PI * (i + 1) / n;
        V3 b0{{cx + r * std::cos(a0), cy + r * std::sin(a0), cz}}, b1{{cx + r * std::cos(a1), cy + r * std::sin(a1), cz}};
        V3 t0{{b0[0], b0[1], cz + h}}, t1{{b1[0], b1[1], cz + h}};
        tri(V3{{cx, cy, cz}}, b1, b0, dn, dn, dn, true);
        tri(V3{{cx, cy, cz + h}}, t0, t1, up, up, up, true);
      }
    } else {  // cone
      V3 dn{{0, 0, -1}};
      double sl = std::sqrt(r * r + h * h);
      auto side = [&](double a) { return V3{{h * std::cos(a) / sl, h * std::sin(a) / sl, r / sl}}; };
      for (int i = 0; i < n; i++) {
        double a0 = 2 * M_PI * i / n, a1 = 2 * M_PI * (i + 1) / n;
        V3 b0{{cx + r * std::cos(a0), cy + r * std::sin(a0), cz}}, b1{{cx + r * std::cos(a1), cy + r * std::sin(a1), cz}};
        tri(b0, b1, V3{{cx, cy, cz + h}}, side(a0), side(a1), side((a0 + a1) / 2));
        tri(V3{{cx, cy, cz}}, b1, b0, dn, dn, dn, true);
      }
    }
  }

  // mesh V F: V is a list of 3D points, F a matrix whose rows are vertex numbers (3 or 4 per face, counter-clockwise from outside)
  void execMesh3(const Stmt& s, const Data3& d, const Style& st) {
    const Arr& Vv = arrs_[(size_t)d.arr];
    const Arr& Ff = arrs_[(size_t)d.arr2];
    if (Vv.arity != 3) rerr("mesh: the first list must hold 3D points like (x, y, z)");
    if (Ff.cols < 3 || Ff.cols > 4) rerr("mesh: the faces are a matrix with 3 or 4 vertex numbers per row, like [[0,1,2],[0,2,3]]");
    size_t nv = Vv.d.size() / 3, nf = Ff.d.size() / (size_t)Ff.cols;
    Material m = makeMat(s, st, 0.4);
    m.base = st.fillOn ? st.fill : Color{0.75, 0.62, 0.45};
    int mat = addMat(m);
    double zlo = 1e300, lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    for (size_t i = 0; i < nv; i++) {
      zlo = std::min(zlo, Vv.d[i * 3 + 2]);
      for (int c = 0; c < 3; c++) { lo[c] = std::min(lo[c], Vv.d[i * 3 + (size_t)c]); hi[c] = std::max(hi[c], Vv.d[i * 3 + (size_t)c]); }
    }
    int obj = makeObj(s, false, false, zlo);
    size_t i0 = items_.size();
    for (size_t f = 0; f < nf; f++) {
      V3 q[4];
      for (int k = 0; k < Ff.cols; k++) {
        double iv = Ff.d[f * (size_t)Ff.cols + (size_t)k];
        if (!fin(iv) || iv < 0 || (size_t)(iv + 0.5) >= nv) rerr("mesh: face " + std::to_string(f) + " uses vertex " + std::to_string((long)iv) + ", but there are only " + std::to_string(nv) + " points");
        size_t vi = (size_t)(iv + 0.5);
        q[k] = V3{{Vv.d[vi * 3], Vv.d[vi * 3 + 1], Vv.d[vi * 3 + 2]}};
      }
      auto face = [&](int a, int b, int c, int e, int hide = -1) {  // a polygon, or two triangles when a quad is not flat
        std::vector<Vx> v;
        v.resize(e < 0 ? 3 : 4);
        v[0].p = q[a]; v[1].p = q[b]; v[2].p = q[c];
        if (e >= 0) v[3].p = q[e];
        if (hide >= 0) v[(size_t)hide].skipNext = true;
        addItem(std::move(v), mat, obj, !m.smooth);
      };
      if (Ff.cols == 3) face(0, 1, 2, -1);
      else {
        V3 nn = v3unit(v3cross(v3sub(q[1], q[0]), v3sub(q[2], q[0])));
        double dist = std::fabs(v3dot(nn, v3sub(q[3], q[0]))), sz = std::max(v3len(v3sub(q[2], q[0])), 1e-300);
        if (dist <= 1e-6 * sz) face(0, 1, 2, 3);
        else { face(0, 1, 2, -1, 2); face(0, 2, 3, -1, 0); }
      }
    }
    double scale = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-12});
    if (m.smooth) weldNormals(i0, items_.size(), creaseCosOf(s, 40), scale);
    analyseClosed(i0, items_.size(), scale, mat, obj);
  }

  // a filled 3D polygon: poly (0,0,0) (1,0,0) (1,1,1) ... with fill colour; the outline is a free line
  void addPolygon3(const std::vector<V3>& P, const Style& st) {
    if (st.fillOn) {
      Material m;
      m.base = st.fill;
      m.amb = ambientG_ >= 0 ? ambientG_ : 0.4;
      m.alpha = st.fa < 1 ? std::max(0.0, st.fa) : 1;
      m.smooth = false; m.twoSided = true;
      int mat = addMat(m);
      SceneObj o;
      int obj = addObj(o);
      std::vector<Vx> v(P.size());
      for (size_t i = 0; i < P.size(); i++) v[i].p = P[i];
      // a planar polygon stays one face; otherwise fan triangles
      V3 nn{{0, 0, 0}};
      for (size_t k = 1; k + 1 < P.size(); k++) nn = v3add(nn, v3cross(v3sub(P[k], P[0]), v3sub(P[k + 1], P[0])));
      nn = v3unit(nn);
      bool planar = true;
      double sz = 0;
      for (const V3& q : P) sz = std::max(sz, v3len(v3sub(q, P[0])));
      for (const V3& q : P) if (std::fabs(v3dot(nn, v3sub(q, P[0]))) > 1e-6 * std::max(sz, 1e-300)) planar = false;
      if (planar) addItem(std::move(v), mat, obj, true);
      else for (size_t k = 1; k + 1 < P.size(); k++) addItem(std::vector<Vx>{v[0], v[k], v[k + 1]}, mat, obj, true);
    }
    if (st.strokeOn) {
      Style os = st;
      os.arrows = 0;
      std::vector<V3> L = P;
      L.push_back(P[0]);
      addFreeLine(L, os, false);
    }
  }
