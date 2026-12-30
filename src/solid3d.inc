// solid3d.inc - a small 3D layer, included inside class Engine.
//
//   camera az=35 el=25 [persp=12] [scale=1]      view from azimuth/elevation (degrees); persp = eye distance
//   (x,y,z)                                      a 3D point works wherever a point does: line, dot, text, poly ...
//   axes3 -2 2 -2 2 -1 1                         three labelled axes
//   surface sin(x)*cos(y) x=-3..3 y=-3..3 n=36 cmap=viridis [wire]
//   solid sphere (0,0,0) 1   solid cube (0,0,0) 2   solid cylinder (0,0,0) 1 2   solid cone (0,0,0) 1 2
//   param3 (cos(t), sin(t), t/4) t=0..12 n=300
//   light (1,-1,2)
//
// Surfaces and solids are painted back to front (painter's algorithm) and
// shaded with one directional light. Each statement is sorted on its own.

  struct Cam3 {
    double az = 35, el = 25, dist = 0, scale = 1, ox = 0, oy = 0;  // ox, oy: where the 3D origin lands in the picture
    double rx = 0, ry = 0, rz = 0, ux = 0, uy = 0, uz = 0, vx = 0, vy = 0, vz = 0;  // right, up, towards the viewer
  } cam_;
  double lightX_ = 0.35, lightY_ = -0.45, lightZ_ = 0.82;
  struct Data3 {
    int what = 0;  // 1 camera 2 light 3 surface 4 solid 5 param3 6 axes3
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
    scene_.clear(); shadows_.clear(); sceneObjs_ = 0; sceneExact_ = false;
    cam_ = Cam3();
    setCam();
    lightX_ = 0.35; lightY_ = -0.45; lightZ_ = 0.82;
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
        if (idx == 5) { need('='); d->pt = parsePt(); d->what = 1; d->kind += "@"; hasAt = true; continue; }
        if (idx == 4) { *slots[2] = constCode(0); seen[2] = true; continue; }
        need('=');
        *slots[idx] = exprWhole();
        seen[idx] = true;
      }
      std::string at = d->kind;  // "@" if at= was given
      d->kind.clear();
      for (int i = 0; i < 4; i++) s.num.push_back(seen[i] ? *slots[i] : Code());
      for (int i = 0; i < 4; i++) d->kind += seen[i] ? '1' : '0';
      d->kind += hasAt || !at.empty() ? '@' : '-';
    } else if (cmd == "light") {
      s.k = SK_LIGHT;
      d->what = 2;
      if (isP('(') && parenHasComma()) {  // light (1, -1, 2)  or  light 1 -1 2
        p++; depth++;
        d->a = expr(); need(','); d->b = expr(); need(','); d->c = expr();
        depth--;
        need(')');
      } else { d->a = expr(); d->b = expr(); d->c = expr(); }
    } else if (cmd == "surface") {
      s.k = SK_SURFACE;
      d->what = 3;
      Scope sa, sb;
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
      parseOpts(s.opt, bit(X_NSAMP) | bit(X_CMAP) | bit(X_WIRE) | bit(X_ZLO) | bit(X_ZHI) | bit(X_AMB) | bit(X_HIDDEN) | bit(X_SHADOW) | bit(X_GROUND) | bit(X_SPEC) | bit(X_EXACT));
    } else if (cmd == "solid") {
      s.k = SK_SOLID;
      d->what = 4;
      d->kind = ident();
      if (d->kind != "sphere" && d->kind != "cube" && d->kind != "cylinder" && d->kind != "cone" && d->kind != "torus") perr("solids: sphere, cube, cylinder, cone, torus");
      d->pt = parsePt();
      d->a = expr();
      if (d->kind == "cylinder" || d->kind == "cone" || d->kind == "torus") d->b = expr();
      parseOpts(s.opt, bit(X_NSAMP) | bit(X_WIRE) | bit(X_AMB) | bit(X_HIDDEN) | bit(X_SHADOW) | bit(X_GROUND) | bit(X_SPEC) | bit(X_EXACT));
    } else if (cmd == "mesh") {
      s.k = SK_MESH;
      d->what = 7;
      for (int k = 0; k < 2; k++) {
        auto it = pk().t == T_ID ? syms_.find(pk().s) : syms_.end();
        if (it == syms_.end() || !it->second.arr) perr("mesh needs two lists: mesh points faces   (points like [(0,0,0),(1,0,0),(0,1,0)], faces like [[0,1,2]])");
        (k == 0 ? d->arr : d->arr2) = it->second.slot;
        p++;
      }
      parseOpts(s.opt, bit(X_WIRE) | bit(X_AMB) | bit(X_HIDDEN) | bit(X_SHADOW) | bit(X_GROUND) | bit(X_SPEC) | bit(X_EXACT));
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
      parseOpts(s.opt, bit(X_NSAMP));
    } else {  // axes3
      s.k = SK_AXES3;
      d->what = 6;
      d->a = expr(); d->b = expr(); d->c = expr(); d->d = expr(); d->e = expr(); d->f = expr();
      parseOpts(s.opt, Mask());
    }
    s.ext = d;
  }
  struct Face { Pt q[4]; int n; double depth; Color col; };
  void paintFaces(std::vector<Face>& F, bool wire, const Style& base) {
    std::sort(F.begin(), F.end(), [](const Face& a, const Face& b) { return a.depth < b.depth; });
    Style st = base;
    st.fillOn = true;
    st.strokeOn = true;
    st.lw = wire ? 0.3 : 0.25;
    st.join = 1;
    for (const Face& f : F) {
      Path P;
      Pt a = tp(f.q[0]);
      P.m(a.x, a.y);
      for (int i = 1; i < f.n; i++) { Pt b = tp(f.q[i]); P.l(b.x, b.y); }
      P.z();
      st.fill = f.col;
      st.stroke = wire ? Color{0.15, 0.15, 0.15} : f.col;
      paint(P, st);
    }
  }
  double shade(double nx, double ny, double nz, bool twoSided, double amb) const {
    double l = std::sqrt(lightX_ * lightX_ + lightY_ * lightY_ + lightZ_ * lightZ_);
    if (l < 1e-9) return 1;
    double d = (nx * lightX_ + ny * lightY_ + nz * lightZ_) / l;
    if (twoSided) d = std::fabs(d); else d = std::max(0.0, d);
    return amb + (1 - amb) * d;
  }
  void exec3d(const Stmt& s) {
    tickWork(1);
    const Data3& d = *static_cast<const Data3*>(s.ext.get());
    Style st = cur_;
    applyOpts(st, s.opt);
    if (d.what == 1 || d.what == 2) flushScene();  // faces already added keep the old camera and light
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
      case 2: lightX_ = eval(d.a); lightY_ = eval(d.b); lightZ_ = eval(d.c); if (!fin(lightX_ + lightY_ + lightZ_)) rerr("bad light direction"); break;
      case 3: execSurface3(s, d, st); break;
      case 4: execSolid3(s, d, st); break;
      case 7: execMesh3(s, d, st); break;
      case 5: {
        double a = eval(d.a), b = eval(d.b);
        if (!fin(a) || !fin(b)) rerr("param3 range must be finite");
        int n = (int)exNum(s.opt, X_NSAMP, 200);
        n = std::max(2, std::min(n, 100000));
        Path P;
        bool pen = false;
        tickWork(n);
        for (int i = 0; i <= n; i++) {
          vars_[(size_t)d.sx] = a + (b - a) * i / n;
          double x = eval(d.pt.a), y = eval(d.pt.b), z = d.pt.kind == 4 ? eval(d.pt.c) : 0;
          if (!fin(x + y + z)) { pen = false; continue; }
          Pt q = tp(project3(x, y, z));
          if (!pen) { P.m(q.x, q.y); pen = true; } else P.l(q.x, q.y);
        }
        if (!P.t.empty()) paint(P, st);
        break;
      }
      case 6: {
        double v[6] = {eval(d.a), eval(d.b), eval(d.c), eval(d.d), eval(d.e), eval(d.f)};
        for (double x : v) if (!fin(x)) rerr("axes3 needs six finite limits: axes3 xmin xmax ymin ymax zmin zmax");
        Style as = st;
        as.arrows = 2;
        const char* names[3] = {"$x$", "$y$", "$z$"};
        for (int k = 0; k < 3; k++) {
          double a[3] = {0, 0, 0}, b[3] = {0, 0, 0};
          a[k] = v[2 * k]; b[k] = v[2 * k + 1];
          if (a[k] > 0) a[k] = 0;
          Path P;
          Pt p0 = tp(project3(a[0], a[1], a[2])), p1 = tp(project3(b[0], b[1], b[2]));
          P.m(p0.x, p0.y); P.l(p1.x, p1.y);
          paint(P, as);
          Label L;
          L.x = p1.x; L.y = p1.y; L.fx = 50; L.fy = 50; L.text = names[k]; L.font = "";
          Pt dir{p1.x - p0.x, p1.y - p0.y};
          double dl = std::hypot(dir.x, dir.y);
          if (dl > 0) { L.x += dir.x / dl * 7; L.y += dir.y / dl * 7; }
          labels_.push_back(std::move(L));
          bb(L.x, L.y, 4);
        }
        break;
      }
    }
  }
