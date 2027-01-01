// solid3d.inc - the 3D layer (0.4.1): camera, lights, fog, shadows and the 3D statements. Included inside class Engine.
//
//   camera az=35 el=25 [persp=12] [scale=1] [ortho] [at=(x,y)]
//   light (x,y,z) [color=..] [intensity=1] [point] [add]       a light; without 'add' it replaces all lights (up to 8)
//   ambient 0.35        fog 6 14 [color=..]      shadows [soft=1.5] [res=2048] [strength=0.6] [off]
//   surface f(x,y) x=a..b y=c..d | surface M | surface (X(u,v), Y(u,v), Z(u,v)) u=a..b v=c..d
//   solid sphere|cube|cylinder|cone|torus ...        mesh V F
//   param3 (x(t), y(t), z(t)) t=a..b        axes3 x0 x1 y0 y1 z0 z1 [box] [grid] [ticks=5]
//   line / poly / spline / dot / text with (x,y,z) points        drape NAME { 2D statements }
//
// Everything is collected into one scene (scene3.inc) and drawn, hidden surfaces removed, when a 2D statement runs,
// when the camera, a light, the ambient level, fog or shadows change, and at the end of the drawing.

  typedef std::array<double, 3> V3;
  struct Cam3 {
    double az = 35, el = 25, dist = 0, scale = 1, ox = 0, oy = 0;  // ox, oy: where the 3D origin lands in the picture
    double rx = 0, ry = 0, rz = 0, ux = 0, uy = 0, uz = 0, vx = 0, vy = 0, vz = 0;  // right, up, towards the viewer
  } cam_;
  struct Light3 { bool point = false; double x = 0.35, y = -0.45, z = 0.82; Color col{1, 1, 1}; double inten = 1; };
  std::vector<Light3> lights_;
  double ambientG_ = -1;  // < 0: every object keeps its own ambient level
  bool fogOn_ = false;
  double fogNear_ = 0, fogFar_ = 1;
  Color fogCol_{1, 1, 1};
  bool shadowsOff_ = false;
  double shSoft_ = 1.5, shStrength_ = 0.62;
  int shRes_ = 2048;
  std::array<double, 3> lastPt3_{{0, 0, 0}};
  struct Data3 {
    int what = 0;  // 1 camera 2 light 3 surface 4 solid 5 param3 6 axes3 7 mesh 8 ambient 9 fog 10 shadows 11 drape
    Code a, b, c, d, e, f;
    int sx = -1, sy = -1, arr = -1, arr2 = -1;
    bool hasRange = false;
    std::string kind;
    PtItem pt;
  };
  void setCam() {
    double az = cam_.az * M_PI / 180, el = cam_.el * M_PI / 180;
    cam_.vx = std::cos(el) * std::cos(az); cam_.vy = std::cos(el) * std::sin(az); cam_.vz = std::sin(el);
    cam_.rx = -std::sin(az); cam_.ry = std::cos(az); cam_.rz = 0;
    cam_.ux = -std::sin(el) * std::cos(az); cam_.uy = -std::sin(el) * std::sin(az); cam_.uz = std::cos(el);
  }
  void resetSolids() {
    clearScene();
    cam_ = Cam3();
    setCam();
    lights_.assign(1, Light3());
    ambientG_ = -1; fogOn_ = false; fogCol_ = Color{1, 1, 1}; fogNear_ = 0; fogFar_ = 1;
    shadowsOff_ = false; shSoft_ = 1.5; shStrength_ = 0.62; shRes_ = 2048;
    lastPt3_ = {{0, 0, 0}};
  }
  double depth3(double x, double y, double z) const { return x * cam_.vx + y * cam_.vy + z * cam_.vz; }
  Pt project3(double x, double y, double z) {
    double sx = (x * cam_.rx + y * cam_.ry + z * cam_.rz) * cam_.scale;
    double sy = (x * cam_.ux + y * cam_.uy + z * cam_.uz) * cam_.scale;
    const double fx0 = cam_.ox, fy0 = cam_.oy;
    if (cam_.dist > 0) {
      double d = depth3(x, y, z), den = cam_.dist - d;
      double f = den > 0.05 * cam_.dist ? cam_.dist / den : 20.0;
      sx *= f; sy *= f;
    }
    return Pt{sx + fx0, sy + fy0};
  }
  // do the points of a statement live in space? (then the statement is drawn inside the 3D scene)
  bool ptsHave3(const std::vector<PtItem>& pts) const {
    for (const PtItem& it : pts) {
      if (it.kind == 4) return true;
      if (it.kind == 2 && it.arr >= 0 && (size_t)it.arr < arrs_.size() && arrs_[(size_t)it.arr].arity >= 3) return true;
    }
    return false;
  }
  static bool is3dKind(int k) { return k == SK_SURFACE || k == SK_MESH || k == SK_SOLID || k == SK_PARAM3 || k == SK_AXES3; }
  bool keepsScene(const Stmt& s) const {
    if (is3dKind(s.k) || s.k == SK_CAMERA || s.k == SK_LIGHT || s.k == SK_DRAPE || s.k == SK_AMBIENT || s.k == SK_FOG || s.k == SK_SHADOWS) return true;
    if ((s.k == SK_LINE || s.k == SK_POLY || s.k == SK_SPLINE || s.k == SK_DOT || s.k == SK_TEXT) && !s.hasNodes) return ptsHave3(s.pts);
    return false;
  }
  void evalPts3(const std::vector<PtItem>& items, std::vector<V3>& out) {
    out.clear();
    for (const PtItem& it : items) {
      V3 base = out.empty() ? lastPt3_ : out.back();
      switch (it.kind) {
        case 0: { V3 q{{eval(it.a), eval(it.b), 0}}; if (it.rel) for (int k = 0; k < 3; k++) q[(size_t)k] += base[(size_t)k]; out.push_back(q); break; }
        case 1: {
          double r = eval(it.a), a = eval(it.b) * M_PI / 180;
          V3 q{{r * std::cos(a), r * std::sin(a), 0}};
          if (it.rel) for (int k = 0; k < 3; k++) q[(size_t)k] += base[(size_t)k];
          out.push_back(q);
          break;
        }
        case 4: { V3 q{{eval(it.a), eval(it.b), eval(it.c)}}; if (it.rel) for (int k = 0; k < 3; k++) q[(size_t)k] += base[(size_t)k]; out.push_back(q); break; }
        case 3: rerr("a point in space cannot be a node; use plain (x,y,z) coordinates");
        default: {
          const Arr& A = arrs_[(size_t)it.arr];
          size_t ar = (size_t)A.arity;
          auto get = [&](size_t i) { return V3{{A.d[ar * i], A.d[ar * i + 1], ar >= 3 ? A.d[ar * i + 2] : 0.0}}; };
          if (ar < 2) rerr("a list of numbers is not a list of points");
          if (it.hasIdx) out.push_back(get(arrIndex(A, eval(it.idx))));
          else {
            size_t n = arrLen(A);
            if (out.size() + n > 20000000) rerr("too many points");
            for (size_t i = 0; i < n; i++) out.push_back(get(i));
          }
        }
      }
    }
    if (!out.empty()) lastPt3_ = out.back();
  }
  Mask objMask(bool surf) const {
    Mask m = bit(X_WIRE) | bit(X_AMB) | bit(X_HIDDEN) | bit(X_SHADOW) | bit(X_GROUND) | bit(X_SPEC) | bit(X_EXACT) | bit(X_SHINE) | bit(X_RIM) |
             bit(X_FLAT) | bit(X_SMOOTH) | bit(X_CREASE) | bit(X_NORECV) | bit(X_NOFLOOR) | bit(X_NAME) | bit(X_EDGES) | bit(X_NOCAST) | bit(X_UNLIT) | bit(X_NSAMP);
    if (surf) m |= bit(X_CMAP) | bit(X_ZLO) | bit(X_ZHI) | bit(X_BY) | bit(X_NU) | bit(X_NV);
    return m;
  }
  bool hasColorOpt(const OptSet& o) const {
    for (const StyleOp& op : o.ops) if (op.key == K_COLOR) return true;
    return false;
  }
  void parse3d(const std::string& cmd, Stmt& s) {
    auto d = std::make_shared<Data3>();
    if (cmd == "camera") {
      s.k = SK_CAMERA;
      d->what = 1;
      Code* slots[4] = {&d->a, &d->b, &d->c, &d->d};
      bool seen[4] = {false, false, false, false};
      bool hasAt = false;
      while (pk().t == T_ID) {
        std::string k = pk().s;
        int line = pk().line;
        int idx = k == "az" ? 0 : k == "el" ? 1 : (k == "persp" || k == "dist") ? 2 : k == "scale" ? 3 : k == "ortho" ? 4 : k == "at" ? 5 : -1;
        if (idx < 0) throw Error{"unknown camera setting '" + k + "' (use az, el, persp, scale, ortho, at)", line};
        p++;
        if (idx == 5) { need('='); d->pt = parsePt(); d->what = 1; hasAt = true; continue; }
        if (idx == 4) { *slots[2] = constCode(0); seen[2] = true; continue; }
        need('=');
        *slots[idx] = exprWhole();
        seen[idx] = true;
      }
      for (int i = 0; i < 4; i++) s.num.push_back(seen[i] ? *slots[i] : Code());
      for (int i = 0; i < 4; i++) d->kind += seen[i] ? '1' : '0';
      d->kind += hasAt ? '@' : '-';
    } else if (cmd == "light") {
      s.k = SK_LIGHT;
      d->what = 2;
      if (isP('(') && parenHasComma()) {  // light (1, -1, 2)  or  light 1 -1 2
        p++; depth++;
        d->a = expr(); need(','); d->b = expr(); need(','); d->c = expr();
        depth--;
        need(')');
      } else { d->a = expr(); d->b = expr(); d->c = expr(); }
      parseOpts(s.opt, bit(X_INTENSITY) | bit(X_POINT) | bit(X_ADD));
    } else if (cmd == "ambient") {
      s.k = SK_AMBIENT;
      d->what = 8;
      d->a = exprWhole();
    } else if (cmd == "fog") {
      s.k = SK_FOG;
      d->what = 9;
      if (pk().t == T_ID && pk().s == "off") { p++; d->kind = "off"; }
      else { d->a = expr(); d->b = expr(); parseOpts(s.opt, Mask()); }
    } else if (cmd == "shadows") {
      s.k = SK_SHADOWS;
      d->what = 10;
      parseOpts(s.opt, bit(X_OFF) | bit(X_SOFT) | bit(X_RES) | bit(X_STRENGTH));
    } else if (cmd == "colorbar") {  // colorbar (x,y) lo hi [len=4] [width=0.35] [cmap=viridis] [clabel=".."]: a stand-alone colour bar
      s.k = SK_COLORBAR;
      d->what = 12;
      d->pt = parsePt();
      d->a = expr(); d->b = expr();
      parseOpts(s.opt, bit(X_CMAP) | bit(X_CLABEL) | bit(X_LEN) | bit(X_WIDTH) | bit(X_FONT));
    } else if (cmd == "drape") {
      s.k = SK_DRAPE;
      d->what = 11;
      d->kind = ident();
      parseOpts(s.opt, bit(X_UNLIT) | bit(X_ZOFF));
      parseBody(s.body);
    } else if (cmd == "surface") {
      s.k = SK_SURFACE;
      d->what = 3;
      Scope sa, sb;
      if (isP('(') && parenHasComma()) {  // surface (X(u,v), Y(u,v), Z(u,v)) u=a..b v=c..d
        size_t ps = p, after = matchParen(p);
        p = after;
        std::string vn[2];
        Code lo[2], hi[2];
        for (int k = 0; k < 2; k++) {
          vn[k] = ident();
          need('=');
          lo[k] = exprWhole();
          if (pk().t != T_DOTS) perr("expected '..' like u=0..6.28");
          p++;
          hi[k] = exprWhole();
        }
        if (vn[0] == vn[1]) perr("a parametric surface needs two different variables, like u and v");
        size_t endp = p;
        p = ps;
        d->sx = pushVar(vn[0], sa);
        d->sy = pushVar(vn[1], sb);
        d->pt = parsePt();
        popVar(sb); popVar(sa);
        p = endp;
        if (d->pt.kind != 4) perr("a parametric surface needs three formulas: surface (x(u,v), y(u,v), z(u,v)) u=a..b v=c..d");
        d->kind = "param";
        d->hasRange = true;
        d->a = lo[0]; d->b = hi[0]; d->c = lo[1]; d->d = hi[1];
      } else {
        bool dataSurf = pk().t == T_ID && syms_.count(pk().s) && syms_[pk().s].arr && syms_[pk().s].dim == 2 &&
                        !(pk1().t == T_PUNCT && (pk1().c == '[' || pk1().c == '.'));
        if (dataSurf) { d->arr = syms_[pk().s].slot; p++; }
        else {
          d->sx = pushVar("x", sa);
          d->sy = pushVar("y", sb);
          d->f = exprWhole();
          popVar(sb); popVar(sa);
        }
        for (int k = 0; k < 2; k++) {
          if (dataSurf && !(pk().t == T_ID && (pk().s == "x" || pk().s == "y") && pk1().t == T_PUNCT && pk1().c == '=')) break;
          d->hasRange = true;
          std::string v = ident();
          if (v != "x" && v != "y") perr("expected x=a..b and y=c..d after the formula");
          need('=');
          Code lo = exprWhole();
          if (pk().t != T_DOTS) perr("expected '..' like x=-2..2");
          p++;
          Code hi = exprWhole();
          if (v == "x") { d->a = lo; d->b = hi; } else { d->c = lo; d->d = hi; }
        }
      }
      parseOpts(s.opt, objMask(true));
    } else if (cmd == "solid") {
      s.k = SK_SOLID;
      d->what = 4;
      d->kind = ident();
      if (d->kind != "sphere" && d->kind != "cube" && d->kind != "cylinder" && d->kind != "cone" && d->kind != "torus") perr("solids: sphere, cube, cylinder, cone, torus");
      d->pt = parsePt();
      d->a = expr();
      if (d->kind == "cylinder" || d->kind == "cone" || d->kind == "torus") d->b = expr();
      parseOpts(s.opt, objMask(false));
    } else if (cmd == "mesh") {
      s.k = SK_MESH;
      d->what = 7;
      for (int k = 0; k < 2; k++) {
        auto it = pk().t == T_ID ? syms_.find(pk().s) : syms_.end();
        if (it == syms_.end() || !it->second.arr) perr("mesh needs two lists: mesh points faces   (points like [(0,0,0),(1,0,0),(0,1,0)], faces like [[0,1,2]])");
        (k == 0 ? d->arr : d->arr2) = it->second.slot;
        p++;
      }
      parseOpts(s.opt, objMask(false));
    } else if (cmd == "param3") {
      s.k = SK_PARAM3;
      d->what = 5;
      if (!isP('(')) perr("'param3' needs (x(t), y(t), z(t)) first");
      size_t ps = p, after = matchParen(p);
      p = after;
      std::string v = ident();
      need('=');
      d->a = exprWhole();
      if (pk().t != T_DOTS) perr("expected '..' like t = 0..6.28");
      p++;
      d->b = exprWhole();
      size_t endp = p;
      p = ps;
      Scope sc;
      d->sx = pushVar(v, sc);
      d->pt = parsePt();
      popVar(sc);
      p = endp;
      parseOpts(s.opt, bit(X_NSAMP) | bit(X_GHOST));
    } else {  // axes3
      s.k = SK_AXES3;
      d->what = 6;
      d->a = expr(); d->b = expr(); d->c = expr(); d->d = expr(); d->e = expr(); d->f = expr();
      parseOpts(s.opt, bit(X_BOX) | bit(X_GRIDLINES) | bit(X_TICKS3) | bit(X_XLABEL) | bit(X_YLABEL) | bit(X_ZLABEL) | bit(X_NOLABELS) | bit(X_FONT) | bit(X_GHOST));
    }
    s.ext = d;
  }

  // ------------------------------------------------------------------ statements
  void exec3d(const Stmt& s) {
    tickWork(1);
    const Data3& d = *static_cast<const Data3*>(s.ext.get());
    Style st = cur_;
    applyOpts(st, s.opt);
    if (d.what == 1 || d.what == 2 || d.what == 8 || d.what == 9 || d.what == 10) flushScene();  // what is already in the scene keeps the old settings
    switch (d.what) {
      case 1: {
        auto get = [&](size_t i, double def) { return d.kind[i] == '1' ? eval(s.num[i]) : def; };
        double az = get(0, cam_.az), el = get(1, cam_.el), ps = get(2, cam_.dist), sc = get(3, cam_.scale);
        if (!fin(az) || !fin(el) || !fin(ps) || !fin(sc) || sc == 0) rerr("bad camera settings");
        cam_.az = az; cam_.el = std::max(-90.0, std::min(90.0, el)); cam_.dist = ps < 0 ? 0 : ps; cam_.scale = sc;
        if (d.kind.size() > 4 && d.kind[4] == '@') {
          std::vector<PtItem> one{d.pt};
          evalPts(one, pts_);
          if (!pts_.empty()) { cam_.ox = pts_[0].x; cam_.oy = pts_[0].y; }
        }
        setCam();
        break;
      }
      case 2: {
        Light3 L;
        L.x = eval(d.a); L.y = eval(d.b); L.z = eval(d.c);
        if (!fin(L.x + L.y + L.z)) rerr("bad light direction");
        L.point = exFlag(s.opt, X_POINT);
        L.inten = exNum(s.opt, X_INTENSITY, 1);
        if (!(L.inten >= 0) || L.inten > 100) rerr("light intensity must be between 0 and 100");
        if (hasColorOpt(s.opt)) L.col = st.stroke;
        if (!L.point && std::fabs(L.x) + std::fabs(L.y) + std::fabs(L.z) < 1e-12) rerr("a light needs a direction other than (0,0,0)");
        if (!exFlag(s.opt, X_ADD)) lights_.clear();
        if (lights_.size() >= 8) rerr("at most 8 lights");
        lights_.push_back(L);
        break;
      }
      case 8: {
        double a = eval(d.a);
        if (!fin(a) || a < 0 || a > 1) rerr("ambient must be between 0 and 1");
        ambientG_ = a;
        break;
      }
      case 9: {
        if (d.kind == "off") { fogOn_ = false; break; }
        double n = eval(d.a), f = eval(d.b);
        if (!fin(n) || !fin(f) || !(f > n)) rerr("fog needs two distances, near < far, measured behind the origin along the view: fog 6 14");
        fogOn_ = true; fogNear_ = n; fogFar_ = f;
        fogCol_ = hasColorOpt(s.opt) ? st.stroke : Color{1, 1, 1};
        break;
      }
      case 10: {
        shadowsOff_ = exFlag(s.opt, X_OFF);
        shSoft_ = exNum(s.opt, X_SOFT, shSoft_);
        shStrength_ = exNum(s.opt, X_STRENGTH, shStrength_);
        shRes_ = (int)exNum(s.opt, X_RES, shRes_);
        if (!(shSoft_ >= 0 && shSoft_ <= 8)) rerr("shadows: soft must be between 0 and 8 (texels)");
        if (!(shStrength_ >= 0 && shStrength_ <= 1)) rerr("shadows: strength must be between 0 and 1");
        shRes_ = std::max(128, std::min(4096, shRes_));
        break;
      }
      case 3: execSurface3(s, d, st); break;
      case 4: execSolid3(s, d, st); break;
      case 7: execMesh3(s, d, st); break;
      case 11: execDrape3(s, d); break;
      case 12: {
        std::vector<PtItem> one{d.pt};
        evalPts(one, pts_);
        if (pts_.empty()) break;
        double lo = eval(d.a), hi = eval(d.b);
        if (!fin(lo) || !fin(hi) || !(hi > lo)) rerr("colorbar needs two values lo < hi after its position");
        double len = exNum(s.opt, X_LEN, 4) * S_, bw = exNum(s.opt, X_WIDTH, 0.35) * S_;
        if (!(len > 0) || !(bw > 0)) rerr("colorbar: len and width must be positive");
        std::string cm = "viridis", font, title;
        exStr(s.opt, X_CMAP, cm); exStr(s.opt, X_FONT, font); exStr(s.opt, X_CLABEL, title);
        bool rev = false;
        int cid = cmapFind(cm, rev);
        if (cid < 0) rerr("unknown colour map '" + cm + "'");
        Pt o = tp(pts_[0]);
        colorbarBox(o.x, o.y, o.y + len, bw, cid, rev, lo, hi, font, st, title);
        break;
      }
      case 5: {
        double a = eval(d.a), b = eval(d.b);
        if (!fin(a) || !fin(b)) rerr("param3 range must be finite");
        int n = (int)exNum(s.opt, X_NSAMP, 200);
        n = std::max(2, std::min(n, 200000));
        std::vector<V3> pts;
        pts.reserve((size_t)n + 1);
        tickWork(n);
        for (int i = 0; i <= n; i++) {
          vars_[(size_t)d.sx] = a + (b - a) * i / n;
          double x = eval(d.pt.a), y = eval(d.pt.b), z = d.pt.kind == 4 ? eval(d.pt.c) : 0;
          if (!fin(x + y + z)) { if (pts.size() >= 2) addFreeLine(pts, st, exFlag(s.opt, X_GHOST)); pts.clear(); continue; }  // gaps split the curve
          pts.push_back(V3{{x, y, z}});
        }
        if (pts.size() >= 2) addFreeLine(pts, st, exFlag(s.opt, X_GHOST));
        break;
      }
      case 6: execAxes3(s, d, st); break;
    }
  }

  // catmull-rom through 3D points (tension like the 2D spline: 0.5 = standard)
  void spline3(const std::vector<V3>& P, double tn, bool closed, std::vector<V3>& out) {
    out.clear();
    size_t n = P.size();
    if (n < 3) { out = P; return; }
    size_t segs = closed ? n : n - 1;
    auto at = [&](long i) {
      if (closed) return P[(size_t)(((i % (long)n) + (long)n) % (long)n)];
      return P[(size_t)std::max(0L, std::min((long)n - 1, i))];
    };
    for (size_t i = 0; i < segs; i++) {
      V3 p0 = at((long)i - 1), p1 = at((long)i), p2 = at((long)i + 1), p3 = at((long)i + 2);
      for (int k = 0; k < 16; k++) {
        double t = k / 16.0, t2 = t * t, t3 = t2 * t;
        V3 q;
        for (int c = 0; c < 3; c++) {
          double m1 = tn * 2 * (p2[(size_t)c] - p0[(size_t)c]) / 2, m2 = tn * 2 * (p3[(size_t)c] - p1[(size_t)c]) / 2;
          q[(size_t)c] = (2 * t3 - 3 * t2 + 1) * p1[(size_t)c] + (t3 - 2 * t2 + t) * m1 + (-2 * t3 + 3 * t2) * p2[(size_t)c] + (t3 - t2) * m2;
        }
        out.push_back(q);
      }
    }
    out.push_back(closed ? P[0] : P.back());
  }
  // line, poly, spline, dot and text whose points are written (x,y,z): they join the 3D scene
  void exec3dShape(const Stmt& s) {
    tickWork(1);
    std::vector<V3> P;
    evalPts3(s.pts, P);
    Style st = cur_;
    applyOpts(st, s.opt);
    bool ghost = exFlag(s.opt, X_GHOST);
    switch (s.k) {
      case SK_LINE: {
        if (P.size() < 2) return;
        if (exFlag(s.opt, X_CLOSE)) P.push_back(P[0]);
        addFreeLine(P, st, ghost);
        break;
      }
      case SK_SPLINE: {
        if (P.size() < 2) return;
        std::vector<V3> Q;
        bool closed = exFlag(s.opt, X_CLOSED);
        spline3(P, exNum(s.opt, X_TENSION, 0.5), closed, Q);
        addFreeLine(Q, st, ghost);
        break;
      }
      case SK_POLY: {
        if (P.size() < 3) return;
        addPolygon3(P, st);
        break;
      }
      case SK_DOT: {
        double r = exNum(s.opt, X_R, 1.8);
        if (!(r > 0) || !fin(r)) return;
        Style dd;
        dd.fillOn = true;
        dd.fill = st.fillOn ? st.fill : st.stroke;
        dd.strokeOn = false;
        dd.fa = st.fa;
        for (const V3& q : P) addFreeDot(q, r, dd, ghost);
        break;
      }
      default: {  // text
        if (P.empty()) return;
        bool up = exFlag(s.opt, X_ABOVE), dn = exFlag(s.opt, X_BELOW), lf = exFlag(s.opt, X_LEFT), rt = exFlag(s.opt, X_RIGHT);
        double gap = exNum(s.opt, X_DIST, 2);
        std::string font;
        exStr(s.opt, X_FONT, font);
        double rot = exNum(s.opt, X_ROT, 0) + std::atan2(M_.b, M_.a) * 180 / M_PI;
        double w = 0;
        if (exFlag(s.opt, X_WIDTH)) { w = exNum(s.opt, X_WIDTH, 0) * S_; if (!(fin(w) && w > 0)) w = 0; }
        addFreeLabel(P[0], evalTemplate(s.tmpl), st, lf ? 100 : (rt ? 0 : 50), up ? 0 : (dn ? 100 : 50),
                     (rt ? gap : 0) - (lf ? gap : 0), (up ? gap : 0) - (dn ? gap : 0), font, rot, w);
      }
    }
  }
  void execAxes3(const Stmt& s, const Data3& d, const Style& st) {
    double v[6] = {eval(d.a), eval(d.b), eval(d.c), eval(d.d), eval(d.e), eval(d.f)};
    for (double x : v) if (!fin(x)) rerr("axes3 needs six finite limits: axes3 xmin xmax ymin ymax zmin zmax");
    for (int k = 0; k < 3; k++) if (v[2 * k] > v[2 * k + 1]) std::swap(v[2 * k], v[2 * k + 1]);
    for (int k = 0; k < 3; k++) if (!(v[2 * k + 1] > v[2 * k])) rerr("axes3: each axis needs min < max");
    bool ghost = exFlag(s.opt, X_GHOST), box = exFlag(s.opt, X_BOX), grid = exFlag(s.opt, X_GRIDLINES), nolab = exFlag(s.opt, X_NOLABELS);
    std::string names[3] = {"$x$", "$y$", "$z$"};
    exStr(s.opt, X_XLABEL, names[0]); exStr(s.opt, X_YLABEL, names[1]); exStr(s.opt, X_ZLABEL, names[2]);
    std::string font;
    exStr(s.opt, X_FONT, font);
    if (!box && !grid) {  // three axes through the origin, with arrows and names
      Style as = st;
      as.arrows = 2;
      for (int k = 0; k < 3; k++) {
        V3 a{{0, 0, 0}}, b{{0, 0, 0}};
        a[(size_t)k] = std::min(0.0, v[2 * k]); b[(size_t)k] = v[2 * k + 1];
        addFreeLine({a, b}, as, ghost);
        if (!nolab) {
          V3 e = b; double len = 7;  // the name sits a little beyond the arrow tip, along the axis direction on the screen
          Pt p0 = project3(a[0], a[1], a[2]), p1 = project3(b[0], b[1], b[2]);
          double dx = (p1.x - p0.x) * S_, dy = (p1.y - p0.y) * S_, dl = std::hypot(dx, dy);
          addFreeLabel(e, names[k], st, 50, 50, dl > 0 ? dx / dl * len : 0, dl > 0 ? dy / dl * len : 0, font, 0, 0);
        }
      }
      return;
    }
    // a full frame: box edges, grid on the three back walls, ticks and numbers on the front edges
    Style bs = st;
    bs.arrows = 0;
    bs.stroke = st.colorSet ? st.stroke : Color{0.3, 0.3, 0.3};
    bs.lw = 0.45;
    bs.fillOn = false;
    Style gs = bs;
    gs.stroke = Color{0.82, 0.82, 0.82};
    gs.lw = 0.3;
    auto lim = [&](int k, int hi) { return v[2 * k + (hi ? 1 : 0)]; };
    if (box) {
      for (int k = 0; k < 3; k++) {
        int a1 = (k + 1) % 3, a2 = (k + 2) % 3;
        for (int i = 0; i < 4; i++) {
          V3 a, b;
          a[(size_t)k] = lim(k, 0); b[(size_t)k] = lim(k, 1);
          a[(size_t)a1] = b[(size_t)a1] = lim(a1, i & 1);
          a[(size_t)a2] = b[(size_t)a2] = lim(a2, (i >> 1) & 1);
          addFreeLine({a, b}, bs, ghost);
        }
      }
    }
    double vv[3] = {cam_.vx, cam_.vy, cam_.vz};
    int back[3], front[3];  // for each axis: the box side behind the picture (walls) and the side nearest to the viewer
    for (int k = 0; k < 3; k++) { back[k] = vv[k] > 0 ? 0 : 1; front[k] = 1 - back[k]; }
    int nt = (int)exNum(s.opt, X_TICKS3, 5);
    nt = std::max(2, std::min(nt, 20));
    Axis ax[3];
    for (int k = 0; k < 3; k++) makeAxis(ax[k], false, true, v[2 * k], v[2 * k + 1], nt);
    if (grid) {
      for (int k = 0; k < 3; k++) {  // the wall perpendicular to axis k
        int a1 = (k + 1) % 3, a2 = (k + 2) % 3;
        double w = lim(k, back[k]);
        for (double t : ax[a1].major) {
          V3 a, b;
          a[(size_t)k] = b[(size_t)k] = w;
          a[(size_t)a1] = b[(size_t)a1] = t;
          a[(size_t)a2] = lim(a2, 0); b[(size_t)a2] = lim(a2, 1);
          addFreeLine({a, b}, gs, ghost);
        }
        for (double t : ax[a2].major) {
          V3 a, b;
          a[(size_t)k] = b[(size_t)k] = w;
          a[(size_t)a2] = b[(size_t)a2] = t;
          a[(size_t)a1] = lim(a1, 0); b[(size_t)a1] = lim(a1, 1);
          addFreeLine({a, b}, gs, ghost);
        }
      }
    }
    // tick edges: x and y run along the bottom edges nearest to the viewer, z along the left vertical edge on the screen
    int zbot = cam_.vz >= 0 ? 0 : 1;
    double zx = 0, zy = 0;
    {
      double best = 1e300;
      for (int i = 0; i < 4; i++) {
        double cx = lim(0, i & 1), cy = lim(1, (i >> 1) & 1);
        Pt q = project3(cx, cy, 0);
        if (q.x < best) { best = q.x; zx = cx; zy = cy; }
      }
    }
    Pt c0 = project3((lim(0, 0) + lim(0, 1)) / 2, (lim(1, 0) + lim(1, 1)) / 2, (lim(2, 0) + lim(2, 1)) / 2);
    double tl = 4.0 / S_;  // tick length in drawing units
    for (int k = 0; k < 3; k++) {
      V3 edge{{0, 0, 0}};  // a point on the tick edge for axis k (coordinate k is overwritten per tick)
      if (k == 0) { edge[1] = lim(1, front[1]); edge[2] = lim(2, zbot); }
      else if (k == 1) { edge[0] = lim(0, front[0]); edge[2] = lim(2, zbot); }
      else { edge[0] = zx; edge[1] = zy; }
      // outward direction on the screen: away from the centre of the box
      V3 mid = edge; mid[(size_t)k] = (lim(k, 0) + lim(k, 1)) / 2;
      Pt pm = project3(mid[0], mid[1], mid[2]);
      double ox = (pm.x - c0.x) * S_, oy = (pm.y - c0.y) * S_, ol = std::hypot(ox, oy);
      if (ol < 1e-9) { ox = k == 2 ? -1 : 0; oy = k == 2 ? 0 : -1; ol = 1; }
      ox /= ol; oy /= ol;
      if (k == 2) { ox = -1; oy = 0; }  // z numbers go to the left
      for (double t : ax[k].major) {
        V3 a = edge;
        a[(size_t)k] = t;
        Pt pa = project3(a[0], a[1], a[2]);
        // a short tick pointing outward (in the plane of the screen)
        Pt pb{pa.x + ox * tl, pa.y + oy * tl};
        (void)pb;
        if (!nolab) {
          Label dummy;
          (void)dummy;
          addFreeLabel(a, tickText(t, ax[k], ""), st, k == 2 ? 100 : 50, k == 2 ? 50 : (oy < 0 ? 100 : 0), ox * 4.5, oy * 4.5, font, 0, 0);
        }
        // tick mark as a free line of length tl along the outward screen direction
        {
          Style ts = bs;
          ts.arrows = 0;
          freeTick(a, ox, oy, 3.0, ts);
        }
      }
      if (!nolab) {
        V3 a = edge;
        a[(size_t)k] = (lim(k, 0) + lim(k, 1)) / 2;
        addFreeLabel(a, names[k], st, k == 2 ? 100 : 50, k == 2 ? 50 : (oy < 0 ? 100 : 0), ox * 20, oy * 20, font, 0, 0);
      }
    }
  }
