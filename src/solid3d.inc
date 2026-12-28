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
    int sx = -1, sy = -1;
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
      d->a = expr(); d->b = expr(); d->c = expr();
    } else if (cmd == "surface") {
      s.k = SK_SURFACE;
      d->what = 3;
      Scope sa, sb;
      d->sx = pushVar("x", sa);
      d->sy = pushVar("y", sb);
      d->f = exprWhole();
      popVar(sb); popVar(sa);
      for (int k = 0; k < 2; k++) {
        std::string v = ident();
        if (v != "x" && v != "y") perr("expected x=a..b and y=c..d after the formula");
        need('=');
        Code lo = exprWhole();
        if (pk().t != T_DOTS) perr("expected '..' like x=-2..2");
        p++;
        Code hi = exprWhole();
        if (v == "x") { d->a = lo; d->b = hi; } else { d->c = lo; d->d = hi; }
      }
      parseOpts(s.opt, bit(X_NSAMP) | bit(X_CMAP) | bit(X_WIRE) | bit(X_ZLO) | bit(X_ZHI) | bit(X_AMB));
    } else if (cmd == "solid") {
      s.k = SK_SOLID;
      d->what = 4;
      d->kind = ident();
      if (d->kind != "sphere" && d->kind != "cube" && d->kind != "cylinder" && d->kind != "cone") perr("solids: sphere, cube, cylinder, cone");
      d->pt = parsePt();
      d->a = expr();
      if (d->kind == "cylinder" || d->kind == "cone") d->b = expr();
      parseOpts(s.opt, bit(X_NSAMP) | bit(X_WIRE) | bit(X_AMB));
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
      case 3: {
        double x0 = eval(d.a), x1 = eval(d.b), y0 = eval(d.c), y1 = eval(d.d);
        if (!(fin(x0) && fin(x1) && fin(y0) && fin(y1))) rerr("surface ranges must be finite");
        int n = (int)exNum(s.opt, X_NSAMP, 32);
        n = std::max(2, std::min(n, 400));
        std::vector<double> Z((size_t)(n + 1) * (size_t)(n + 1));
        double zlo = 1e300, zhi = -1e300;
        tickWork((long long)(n + 1) * (n + 1));
        for (int i = 0; i <= n; i++) for (int j = 0; j <= n; j++) {
          vars_[(size_t)d.sx] = x0 + (x1 - x0) * i / n;
          vars_[(size_t)d.sy] = y0 + (y1 - y0) * j / n;
          double z = eval(d.f);
          Z[(size_t)i * (size_t)(n + 1) + (size_t)j] = z;
          if (fin(z)) { zlo = std::min(zlo, z); zhi = std::max(zhi, z); }
        }
        if (exFlag(s.opt, X_ZLO)) zlo = exNum(s.opt, X_ZLO, zlo);
        if (exFlag(s.opt, X_ZHI)) zhi = exNum(s.opt, X_ZHI, zhi);
        if (!(zhi > zlo)) { zlo -= 0.5; zhi = zlo + 1; }
        std::string cm = "viridis";
        exStr(s.opt, X_CMAP, cm);
        bool rev = false;
        int cid = cmapFind(cm, rev);
        if (cid < 0) rerr("unknown colour map '" + cm + "'");
        double amb = exNum(s.opt, X_AMB, 0.45);
        std::vector<Face> F;
        F.reserve((size_t)n * (size_t)n);
        auto Zat = [&](int i, int j) { return Z[(size_t)i * (size_t)(n + 1) + (size_t)j]; };
        for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) {
          double zz[4] = {Zat(i, j), Zat(i + 1, j), Zat(i + 1, j + 1), Zat(i, j + 1)};
          if (!(fin(zz[0]) && fin(zz[1]) && fin(zz[2]) && fin(zz[3]))) continue;
          double xs[4] = {x0 + (x1 - x0) * i / n, x0 + (x1 - x0) * (i + 1) / n, x0 + (x1 - x0) * (i + 1) / n, x0 + (x1 - x0) * i / n};
          double ys[4] = {y0 + (y1 - y0) * j / n, y0 + (y1 - y0) * j / n, y0 + (y1 - y0) * (j + 1) / n, y0 + (y1 - y0) * (j + 1) / n};
          Face f;
          f.n = 4;
          double cx = 0, cy = 0, cz = 0;
          for (int k = 0; k < 4; k++) { f.q[k] = project3(xs[k], ys[k], zz[k]); cx += xs[k] / 4; cy += ys[k] / 4; cz += zz[k] / 4; }
          f.depth = depth3(cx, cy, cz);
          // normal from the diagonals
          double ax = xs[2] - xs[0], ay = ys[2] - ys[0], az = zz[2] - zz[0], bx = xs[3] - xs[1], by = ys[3] - ys[1], bz = zz[3] - zz[1];
          double nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx, nl = std::sqrt(nx * nx + ny * ny + nz * nz);
          if (nl > 0) { nx /= nl; ny /= nl; nz /= nl; }
          Color base = st.fillOn && !exFlag(s.opt, X_CMAP) ? st.fill : cmapAt(cid, rev, (cz - zlo) / (zhi - zlo));
          double sh = shade(nx, ny, nz, true, amb);
          f.col = Color{clamp01(base.r * sh), clamp01(base.g * sh), clamp01(base.b * sh)};
          F.push_back(f);
        }
        paintFaces(F, exFlag(s.opt, X_WIRE), st);
        break;
      }
      case 4: {
        std::vector<PtItem> one{d.pt};
        // centre in space: evaluate the raw coordinates when written as (x,y,z)
        double cx = 0, cy = 0, cz = 0;
        if (d.pt.kind == 4) { cx = eval(d.pt.a); cy = eval(d.pt.b); cz = eval(d.pt.c); }
        else if (d.pt.kind == 0) { cx = eval(d.pt.a); cy = eval(d.pt.b); }
        else rerr("a solid's centre must be written like (x,y,z)");
        double r = eval(d.a), h = d.kind == "cylinder" || d.kind == "cone" ? eval(d.b) : 0;
        if (!fin(cx + cy + cz + r + h) || r <= 0) rerr("a solid needs a positive size");
        int n = (int)exNum(s.opt, X_NSAMP, 24);
        n = std::max(6, std::min(n, 200));
        double amb = exNum(s.opt, X_AMB, 0.4);
        Color base = st.fillOn ? st.fill : Color{0.55, 0.68, 0.85};
        std::vector<Face> F;
        auto add = [&](std::vector<std::array<double, 3>> v) {
          // flat polygon with outward normal from vertex order (counter-clockwise seen from outside)
          double nx = 0, ny = 0, nz = 0;
          for (size_t i = 0; i < v.size(); i++) {
            auto& a = v[i]; auto& b = v[(i + 1) % v.size()];
            nx += (a[1] - b[1]) * (a[2] + b[2]); ny += (a[2] - b[2]) * (a[0] + b[0]); nz += (a[0] - b[0]) * (a[1] + b[1]);
          }
          double nl = std::sqrt(nx * nx + ny * ny + nz * nz);
          if (nl < 1e-12) return;
          nx /= nl; ny /= nl; nz /= nl;
          if (nx * cam_.vx + ny * cam_.vy + nz * cam_.vz <= 0) return;  // back face of a closed solid
          Face f;
          f.n = (int)std::min<size_t>(4, v.size());
          double mx = 0, my = 0, mz = 0;
          for (int k = 0; k < f.n; k++) { f.q[k] = project3(v[(size_t)k][0], v[(size_t)k][1], v[(size_t)k][2]); mx += v[(size_t)k][0] / f.n; my += v[(size_t)k][1] / f.n; mz += v[(size_t)k][2] / f.n; }
          f.depth = depth3(mx, my, mz);
          double sh = shade(nx, ny, nz, false, amb);
          f.col = Color{clamp01(base.r * sh), clamp01(base.g * sh), clamp01(base.b * sh)};
          F.push_back(f);
        };
        typedef std::array<double, 3> V;
        if (d.kind == "cube") {
          double a = r / 2;
          V p[8] = {V{cx - a, cy - a, cz - a}, V{cx + a, cy - a, cz - a}, V{cx + a, cy + a, cz - a}, V{cx - a, cy + a, cz - a},
                    V{cx - a, cy - a, cz + a}, V{cx + a, cy - a, cz + a}, V{cx + a, cy + a, cz + a}, V{cx - a, cy + a, cz + a}};
          add({p[0], p[3], p[2], p[1]}); add({p[4], p[5], p[6], p[7]}); add({p[0], p[1], p[5], p[4]});
          add({p[1], p[2], p[6], p[5]}); add({p[2], p[3], p[7], p[6]}); add({p[3], p[0], p[4], p[7]});
        } else if (d.kind == "sphere") {
          int nu = n, nv = std::max(4, n / 2);
          for (int i = 0; i < nu; i++) for (int j = 0; j < nv; j++) {
            double a0 = 2 * M_PI * i / nu, a1 = 2 * M_PI * (i + 1) / nu, b0 = -M_PI / 2 + M_PI * j / nv, b1 = -M_PI / 2 + M_PI * (j + 1) / nv;
            auto pt = [&](double a, double b) { return V{cx + r * std::cos(b) * std::cos(a), cy + r * std::cos(b) * std::sin(a), cz + r * std::sin(b)}; };
            add({pt(a0, b0), pt(a1, b0), pt(a1, b1), pt(a0, b1)});
          }
        } else {  // cylinder, cone: axis along z from cz to cz+h
          bool cone = d.kind == "cone";
          for (int i = 0; i < n; i++) {
            double a0 = 2 * M_PI * i / n, a1 = 2 * M_PI * (i + 1) / n;
            V b0{cx + r * std::cos(a0), cy + r * std::sin(a0), cz}, b1{cx + r * std::cos(a1), cy + r * std::sin(a1), cz};
            V t0{cx + (cone ? 0 : r * std::cos(a0)), cy + (cone ? 0 : r * std::sin(a0)), cz + h}, t1{cx + (cone ? 0 : r * std::cos(a1)), cy + (cone ? 0 : r * std::sin(a1)), cz + h};
            if (cone) add({b0, b1, t0}); else add({b0, b1, t1, t0});
            add({V{cx, cy, cz}, b1, b0});
            if (!cone) add({V{cx, cy, cz + h}, t0, t1});
          }
        }
        paintFaces(F, exFlag(s.opt, X_WIRE), st);
        break;
      }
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
