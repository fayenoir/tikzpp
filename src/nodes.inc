// nodes.inc - nodes and connectors, included inside class Engine.
//
//   node A (1,2) "text" box            node B right of A "more" circle dist=1
//   line A -> B                         (stops at the borders)
//   line A -> B bend=25 label="yes"     line A -> C hv      A.east  A.x  A.w
//
// TeX has to measure the label first. The first run of the engine only reports
// which labels exist (Result::meas); the Lua layer typesets them, measures
// them and asks again with the sizes in Request::sizes.

  // ------------------------------------------------------------- state
  enum { NS_BOX = 0, NS_ROUND, NS_CIRCLE, NS_ELLIPSE, NS_DIAMOND, NS_NONE };
  struct NodeInfo {
    double cx = 0, cy = 0, hw = 0, hh = 0, r = 0;  // device space (bp)
    int shape = NS_BOX;
  };
  struct NodeData {
    int sym = -1;
    bool hasIdx = false;
    Code idx;
    int dir = 0;  // bit 1 right, 2 left, 4 above, 8 below (0: absolute position)
    int refSym = -1;
    bool refHasIdx = false;
    Code refIdx;
    bool hasText = false;
    Template text;
    int shape = NS_BOX;
  };
  std::vector<NodeInfo> nodes_;
  std::vector<std::vector<int>> nodeIdx_;
  int nodeSymCount_ = 0;
  bool needMeasure_ = false;
  std::vector<Meas> meas_;
  int measSeq_ = 0;
  // Registers a label that TeX has to measure; returns its index. Size is 0 until the caller supplies sizes.
  int measureLabel(const std::string& text, const std::string& font, double width, double& w, double& h) {
    int seq = measSeq_++;
    if (!analysis_) { Meas m; m.font = font; m.text = text; m.width = width; meas_.push_back(std::move(m)); }
    w = h = 0;
    if (rq_.haveSizes && (size_t)seq < rq_.sizes.size()) {
      w = rq_.sizes[(size_t)seq][0];
      h = rq_.sizes[(size_t)seq][1] + rq_.sizes[(size_t)seq][2];
      if (!fin(w) || !fin(h)) w = h = 0;
      if (text.empty()) w = h = 0;
    } else if (!text.empty()) needMeasure_ = true;
    return seq;
  }
  struct PRef { int node = -1; int anchor = 0; int idx = 0; };
  std::vector<PRef> ptRefs_;
  int connArrow_ = 0;
  bool shapeWords_ = false;
  int shapeOut_ = -1;

  void resetNodes() {
    nodes_.clear();
    nodeIdx_.assign((size_t)nodeSymCount_, std::vector<int>());
    meas_.clear();
    measSeq_ = 0;
    needMeasure_ = false;
  }

  Mask lineExtraMask() const {
    return bit(X_BEND) | bit(X_ELBOW_HV) | bit(X_ELBOW_VH) | bit(X_LABEL) | bit(X_POS) | bit(X_SLOPED) | bit(X_ABOVE) |
           bit(X_BELOW) | bit(X_LEFT) | bit(X_RIGHT) | bit(X_DIST) | bit(X_FONT) | bit(X_GAP);
  }
  static int shapeWord(const std::string& n) {
    if (n == "box" || n == "rectangle") return NS_BOX;
    if (n == "rounded") return NS_ROUND;
    if (n == "circle") return NS_CIRCLE;
    if (n == "ellipse") return NS_ELLIPSE;
    if (n == "diamond") return NS_DIAMOND;
    if (n == "plain" || n == "none") return NS_NONE;
    return -1;
  }
  static int anchorCode(const std::string& a) {
    if (a == "center" || a == "centre" || a == "c") return 1;
    if (a == "north" || a == "n" || a == "top") return 2;
    if (a == "south" || a == "s" || a == "bottom") return 3;
    if (a == "east" || a == "e" || a == "right") return 4;
    if (a == "west" || a == "w" || a == "left") return 5;
    if (a == "northeast" || a == "ne") return 6;
    if (a == "northwest" || a == "nw") return 7;
    if (a == "southeast" || a == "se") return 8;
    if (a == "southwest" || a == "sw") return 9;
    return -1;
  }

  // ------------------------------------------------------------- parsing
  int declareNode(const std::string& name, int line) {
    auto it = syms_.find(name);
    if (it != syms_.end()) {
      if (it->second.kind == 4) return it->second.slot;
      throw Error{"'" + name + "' is already used for something else; choose another node name", line};
    }
    noteCreated(name);
    int slot = nodeSymCount_++;
    syms_[name] = Sym{false, slot, 1, 4};
    return slot;
  }
  PtItem parseNodeRef(const std::string& name, const Sym& sy, int line) {
    PtItem it;
    it.kind = 3;
    it.node = sy.slot;
    if (isP('[')) { p++; depth++; it.nidx = expr(); depth--; need(']'); it.hasNidx = true; }
    if (isP('.')) {
      p++;
      std::string a = ident();
      int c = anchorCode(a);
      if (c < 0) throw Error{"unknown anchor '" + a + "' (use north, south, east, west, northeast, northwest, southeast, southwest or center)", line};
      it.anchor = c;
    }
    (void)name;
    return it;
  }
  NP nodeAtom(const Sym& sy, const std::string& name, int line) {
    std::vector<NP> k;
    if (isP('[')) { p++; depth++; k.push_back(pOr()); depth--; need(']'); }
    else k.push_back(mkConst(0));
    if (!isP('.')) throw Error{"'" + name + "' is a node: use " + name + ".x, " + name + ".y, " + name + ".w or " + name + ".h, or use it as a point", line};
    p++;
    std::string f = ident();
    int fc = f == "x" ? 0 : f == "y" ? 1 : f == "w" ? 2 : f == "h" ? 3 : -1;
    if (fc < 0) throw Error{"a node has .x .y .w and .h as numbers (got ." + f + "); anchors like ." + f + " are points", line};
    return mkN(O_NODE, sy.slot, fc, std::move(k), false);
  }
  void parseNodeStmt(Stmt& s) {
    s.k = SK_NODE;
    auto d = std::make_shared<NodeData>();
    int line = pk().line;
    std::string name = ident();
    d->sym = declareNode(name, line);
    if (isP('[')) { p++; depth++; d->idx = expr(); depth--; need(']'); d->hasIdx = true; }
    if (atPt() && !(pk().t == T_ID)) {
      s.pts.push_back(parsePt());
    } else if (atPt()) {  // a named point list / node used as the position: node B A.east "x"
      s.pts.push_back(parsePt());
    } else {
      int dir = 0;
      for (;;) {
        if (isId("right")) dir |= 1;
        else if (isId("left")) dir |= 2;
        else if (isId("above")) dir |= 4;
        else if (isId("below")) dir |= 8;
        else break;
        p++;
      }
      if (!dir || !isId("of")) perr("a node needs a position: node A (1,2) \"text\", or node B right of A \"text\"");
      p++;
      int rl = pk().line;
      std::string rn = ident();
      auto rs = syms_.find(rn);
      if (rs == syms_.end() || rs->second.kind != 4) throw Error{"'" + rn + "' is not a node (define it first)", rl};
      d->dir = dir;
      d->refSym = rs->second.slot;
      if (isP('[')) { p++; depth++; d->refIdx = expr(); depth--; need(']'); d->refHasIdx = true; }
    }
    if (pk().t == T_STR || (pk().t == T_ID && syms_.count(pk().s) && syms_[pk().s].kind == 2)) {
      d->text = strTemplate(line);
      d->hasText = true;
    }
    Mask allow = bit(X_PAD) | bit(X_MINW) | bit(X_MINH) | bit(X_WIDTH) | bit(X_DIST) | bit(X_FONT) | bit(X_SHAPE_R);
    shapeWords_ = true;
    shapeOut_ = -1;
    parseOpts(s.opt, allow);
    shapeWords_ = false;
    d->shape = shapeOut_ < 0 ? NS_BOX : shapeOut_;
    s.ext = d;
    hasEligible_ = true;
  }

  // ------------------------------------------------------------- geometry
  bool invM(const Mat& m, Mat& r) const {
    double det = m.a * m.d - m.b * m.c;
    if (!fin(det) || std::fabs(det) < 1e-12) return false;
    r.a = m.d / det; r.b = -m.b / det; r.c = -m.c / det; r.d = m.a / det;
    r.e = -(r.a * m.e + r.c * m.f);
    r.f = -(r.b * m.e + r.d * m.f);
    return true;
  }
  Pt toUser(Pt dev) {
    Mat iv;
    if (!invM(M_, iv)) { skipped_++; return dev; }
    return Pt{iv.a * dev.x + iv.c * dev.y + iv.e, iv.b * dev.x + iv.d * dev.y + iv.f};
  }
  const NodeInfo& nodeAt(int sym, double idxv) {
    if (sym < 0 || (size_t)sym >= nodeIdx_.size()) rerr("internal error: bad node");
    long i = safeLong(std::floor(idxv + 0.5), -1, 1000000);
    const std::vector<int>& v = nodeIdx_[(size_t)sym];
    if (i < 0 || (size_t)i >= v.size() || v[(size_t)i] < 0)
      rerr(i == 0 ? "this node has not been created yet: define it with 'node' before using it"
                  : "node " + std::to_string(i) + " of this node array has not been created yet");
    return nodes_[(size_t)v[(size_t)i]];
  }
  double nodeField(int sym, int field, double idxv) {
    const NodeInfo& n = nodeAt(sym, idxv);
    if (field <= 1) {
      Pt u = toUser(Pt{n.cx, n.cy});
      return field == 0 ? u.x : u.y;
    }
    double sc = std::sqrt(std::fabs(M_.a * M_.d - M_.b * M_.c));
    if (sc < 1e-9) sc = 1;
    return (field == 2 ? 2 * n.hw : 2 * n.hh) / sc;
  }
  Pt anchorDev(const NodeInfo& n, int a) const {
    Pt c{n.cx, n.cy};
    const double k = std::sqrt(0.5);
    switch (a) {
      case 2: return Pt{c.x, c.y + n.hh};
      case 3: return Pt{c.x, c.y - n.hh};
      case 4: return Pt{c.x + n.hw, c.y};
      case 5: return Pt{c.x - n.hw, c.y};
      default: break;
    }
    double sx = (a == 6 || a == 8) ? 1 : -1, sy = (a == 6 || a == 7) ? 1 : -1;
    if (a < 6 || a > 9) return c;
    if (n.shape == NS_CIRCLE || n.shape == NS_ELLIPSE) return Pt{c.x + sx * n.hw * k, c.y + sy * n.hh * k};
    if (n.shape == NS_DIAMOND) return Pt{c.x + sx * n.hw / 2, c.y + sy * n.hh / 2};
    return Pt{c.x + sx * n.hw, c.y + sy * n.hh};
  }
  // where the ray from the centre towards 'to' leaves the node
  Pt boundary(const NodeInfo& n, Pt to) const {
    double dx = to.x - n.cx, dy = to.y - n.cy;
    double len = std::hypot(dx, dy);
    if (len < 1e-9 || n.hw <= 0 || n.hh <= 0) return Pt{n.cx, n.cy};
    double t;
    switch (n.shape) {
      case NS_CIRCLE: case NS_ELLIPSE: t = 1.0 / std::sqrt((dx / n.hw) * (dx / n.hw) + (dy / n.hh) * (dy / n.hh)); break;
      case NS_DIAMOND: t = 1.0 / (std::fabs(dx) / n.hw + std::fabs(dy) / n.hh); break;
      default: {
        double tx = std::fabs(dx) > 1e-12 ? n.hw / std::fabs(dx) : 1e30, ty = std::fabs(dy) > 1e-12 ? n.hh / std::fabs(dy) : 1e30;
        t = std::min(tx, ty);
        if (n.shape == NS_ROUND && n.r > 0) {
          double px = dx * t, py = dy * t, r = std::min(n.r, std::min(n.hw, n.hh));
          double ccx = n.hw - r, ccy = n.hh - r;
          if (std::fabs(px) > ccx && std::fabs(py) > ccy) {  // in a corner: intersect the corner circle
            double ox = ccx * (dx < 0 ? -1 : 1), oy = ccy * (dy < 0 ? -1 : 1);
            double a = dx * dx + dy * dy, b = -2 * (dx * ox + dy * oy), c = ox * ox + oy * oy - r * r;
            double disc = b * b - 4 * a * c;
            if (disc >= 0) t = (-b + std::sqrt(disc)) / (2 * a);
          }
        }
      }
    }
    return Pt{n.cx + dx * t, n.cy + dy * t};
  }
  Pt pathTarget(const PRef& r, Pt center, Pt toward, double gap) {
    if (r.node < 0 || r.anchor != 0) return center;
    const NodeInfo& n = nodeAt(r.node, (double)r.idx);
    Pt b = boundary(n, toward);
    double dx = b.x - n.cx, dy = b.y - n.cy, l = std::hypot(dx, dy);
    if (l > 1e-9 && gap != 0) { b.x += dx / l * gap; b.y += dy / l * gap; }
    return b;
  }

  // ------------------------------------------------------------- execution
  void execNode(const Stmt& s) {
    tickWork(1);
    const NodeData& d = *static_cast<const NodeData*>(s.ext.get());
    Style st = cur_;
    applyOpts(st, s.opt);
    std::string text = d.hasText ? evalTemplate(d.text) : std::string();
    std::string font;
    exStr(s.opt, X_FONT, font);
    double widthBp = exNum(s.opt, X_WIDTH, 0) * S_;
    if (!(widthBp > 0) || !fin(widthBp)) widthBp = 0;
    double mw = 0, mh = 0;
    int seq = measureLabel(text, font, widthBp, mw, mh);
    double pad = exNum(s.opt, X_PAD, 0) * S_;
    if (!(pad > 0) || !fin(pad)) pad = exFlag(s.opt, X_PAD) ? 0 : 4.5;
    double minw = exNum(s.opt, X_MINW, 0) * S_, minh = exNum(s.opt, X_MINH, 0) * S_;
    if (!fin(minw) || minw < 0) minw = 0;
    if (!fin(minh) || minh < 0) minh = 0;
    NodeInfo n;
    n.shape = d.shape;
    double w = mw + 2 * pad, h = mh + 2 * pad;
    switch (d.shape) {
      case NS_CIRCLE: {
        double dia = std::max(std::hypot(mw, mh) + 2 * pad * 0.8, std::max(minw, minh));
        n.hw = n.hh = dia / 2;
        break;
      }
      case NS_ELLIPSE: n.hw = std::max(w * 0.7072, minw) / 2 + (mw > 0 ? 0 : 0); n.hh = std::max(h * 0.7072, minh) / 2; n.hw = std::max(n.hw, (mw / 2 + pad) * 1.4143); n.hh = std::max(n.hh, (mh / 2 + pad) * 1.4143); break;
      case NS_DIAMOND: n.hw = std::max(w, minw) / 2 * 1.45; n.hh = std::max(h, minh) / 2 * 1.45; break;
      default: n.hw = std::max(w, minw) / 2; n.hh = std::max(h, minh) / 2;
    }
    if (d.shape != NS_CIRCLE && d.shape != NS_ELLIPSE && d.shape != NS_DIAMOND && mw == 0 && mh == 0 && minw == 0 && minh == 0) { n.hw = pad; n.hh = pad; }
    if (d.shape == NS_ROUND) {
      double r = exNum(s.opt, X_SHAPE_R, -1);
      n.r = r >= 0 && fin(r) ? r * S_ : std::min(n.hw, n.hh) * 0.35;
    }
    // position
    if (d.dir == 0) {
      evalPts(s.pts, pts_);
      if (pts_.empty()) return;
      Pt c = tp(pts_[0]);
      n.cx = c.x; n.cy = c.y;
    } else {
      double ri = d.refHasIdx ? eval(d.refIdx) : 0;
      const NodeInfo& r = nodeAt(d.refSym, ri);
      double gap = exFlag(s.opt, X_DIST) ? exNum(s.opt, X_DIST, 0.7) * S_ : 16;
      if (!fin(gap)) gap = 16;
      bool diag = ((d.dir & 3) != 0) && ((d.dir & 12) != 0);
      double g = diag ? gap * 0.8 : gap;
      n.cx = r.cx; n.cy = r.cy;
      if (d.dir & 1) n.cx = r.cx + r.hw + g + n.hw;
      if (d.dir & 2) n.cx = r.cx - r.hw - g - n.hw;
      if (d.dir & 4) n.cy = r.cy + r.hh + g + n.hh;
      if (d.dir & 8) n.cy = r.cy - r.hh - g - n.hh;
    }
    if (!fin(n.cx) || !fin(n.cy) || std::fabs(n.cx) > 1e7 || std::fabs(n.cy) > 1e7) { skipped_++; n.cx = n.cy = 0; }
    // register
    size_t sym = (size_t)d.sym;
    long ix = 0;
    if (d.hasIdx) {
      double iv = eval(d.idx);
      if (!fin(iv)) rerr("node index is not a number");
      ix = safeLong(std::floor(iv + 0.5), 0, 1000000);
    }
    std::vector<int>& v = nodeIdx_[sym];
    if (v.size() <= (size_t)ix) v.resize((size_t)ix + 1, -1);
    v[(size_t)ix] = (int)nodes_.size();
    nodes_.push_back(n);
    if (nodes_.size() > 2000000) rerr("too many nodes");
    // draw
    if (!analysis_ || true) {
      Style bs = st;
      if (d.shape == NS_NONE) { bs.strokeOn = false; bs.fillOn = st.fillOn; }
      Path P;
      nodePath(n, P);
      if (d.shape != NS_NONE || st.fillOn) paintShape(P, bs);
      if (!analysis_) {
        double lwbp = st.lw * 0.99626;
        bb(n.cx - n.hw, n.cy - n.hh, st.strokeOn ? lwbp / 2 : 0);
        bb(n.cx + n.hw, n.cy + n.hh, st.strokeOn ? lwbp / 2 : 0);
      }
    }
    if (!analysis_ && !text.empty()) {
      Label L;
      L.x = n.cx; L.y = n.cy; L.fx = 50; L.fy = 50; L.rot = 0;
      L.width = widthBp;
      L.meas = seq;
      L.text = text; L.font = font;
      if (st.tcolorSet) L.color = rgbStr(st.tcolor);
      labels_.push_back(std::move(L));
    }
  }
  void nodePath(const NodeInfo& n, Path& P) {
    P.clear();
    switch (n.shape) {
      case NS_CIRCLE: circleBp(P, Pt{n.cx, n.cy}, n.hw); break;
      case NS_ELLIPSE: {
        const double k = 0.5522847498307936;
        double cx = n.cx, cy = n.cy, rx = n.hw, ry = n.hh;
        P.m(cx + rx, cy);
        P.c(Pt{cx + rx, cy + k * ry}, Pt{cx + k * rx, cy + ry}, Pt{cx, cy + ry});
        P.c(Pt{cx - k * rx, cy + ry}, Pt{cx - rx, cy + k * ry}, Pt{cx - rx, cy});
        P.c(Pt{cx - rx, cy - k * ry}, Pt{cx - k * rx, cy - ry}, Pt{cx, cy - ry});
        P.c(Pt{cx + k * rx, cy - ry}, Pt{cx + rx, cy - k * ry}, Pt{cx + rx, cy});
        P.z();
        break;
      }
      case NS_DIAMOND:
        P.m(n.cx + n.hw, n.cy); P.l(n.cx, n.cy + n.hh); P.l(n.cx - n.hw, n.cy); P.l(n.cx, n.cy - n.hh); P.z();
        break;
      case NS_ROUND: {
        double r = std::min(n.r, std::min(n.hw, n.hh)), k = 0.5522847498307936 * r;
        double x0 = n.cx - n.hw, x1 = n.cx + n.hw, y0 = n.cy - n.hh, y1 = n.cy + n.hh;
        P.m(x0 + r, y0);
        P.l(x1 - r, y0);
        P.c(Pt{x1 - r + k, y0}, Pt{x1, y0 + r - k}, Pt{x1, y0 + r});
        P.l(x1, y1 - r);
        P.c(Pt{x1, y1 - r + k}, Pt{x1 - r + k, y1}, Pt{x1 - r, y1});
        P.l(x0 + r, y1);
        P.c(Pt{x0 + r - k, y1}, Pt{x0, y1 - r + k}, Pt{x0, y1 - r});
        P.l(x0, y0 + r);
        P.c(Pt{x0, y0 + r - k}, Pt{x0 + r - k, y0}, Pt{x0 + r, y0});
        P.z();
        break;
      }
      default:
        P.m(n.cx - n.hw, n.cy - n.hh); P.l(n.cx + n.hw, n.cy - n.hh); P.l(n.cx + n.hw, n.cy + n.hh); P.l(n.cx - n.hw, n.cy + n.hh); P.z();
    }
  }

  // -------- connectors: line A -> B
  struct Flat { std::vector<Pt> pt; std::vector<double> cum; double total = 0; };
  void flatten(const Path& P, Flat& F) const {
    F.pt.clear(); F.cum.clear(); F.total = 0;
    size_t xi = 0;
    Pt cur{0, 0};
    for (uint8_t t : P.t) {
      if (t == 0) { cur = Pt{P.x[xi], P.x[xi + 1]}; xi += 2; F.pt.push_back(cur); }
      else if (t == 1) { cur = Pt{P.x[xi], P.x[xi + 1]}; xi += 2; F.pt.push_back(cur); }
      else if (t == 2) {
        Pt p0 = cur, p1{P.x[xi], P.x[xi + 1]}, p2{P.x[xi + 2], P.x[xi + 3]}, p3{P.x[xi + 4], P.x[xi + 5]};
        for (int i = 1; i <= 16; i++) {
          double u = i / 16.0, v = 1 - u;
          F.pt.push_back(Pt{v * v * v * p0.x + 3 * v * v * u * p1.x + 3 * v * u * u * p2.x + u * u * u * p3.x,
                            v * v * v * p0.y + 3 * v * v * u * p1.y + 3 * v * u * u * p2.y + u * u * u * p3.y});
        }
        cur = p3;
        xi += 6;
      }
    }
    F.cum.assign(F.pt.size(), 0);
    for (size_t i = 1; i < F.pt.size(); i++) { F.total += dist(F.pt[i - 1], F.pt[i]); F.cum[i] = F.total; }
  }
  void pathPoint(const Flat& F, double frac, Pt& at, Pt& dir) const {
    at = F.pt.empty() ? Pt{0, 0} : F.pt[0];
    dir = Pt{1, 0};
    if (F.pt.size() < 2 || F.total <= 0) return;
    double target = std::min(std::max(frac, 0.0), 1.0) * F.total;
    size_t i = 1;
    while (i + 1 < F.pt.size() && F.cum[i] < target) i++;
    double seg = F.cum[i] - F.cum[i - 1];
    double u = seg > 0 ? (target - F.cum[i - 1]) / seg : 0;
    at = Pt{F.pt[i - 1].x + (F.pt[i].x - F.pt[i - 1].x) * u, F.pt[i - 1].y + (F.pt[i].y - F.pt[i - 1].y) * u};
    double dx = F.pt[i].x - F.pt[i - 1].x, dy = F.pt[i].y - F.pt[i - 1].y, l = std::hypot(dx, dy);
    if (l > 0) dir = Pt{dx / l, dy / l};
  }
  void edgeLabel(const Stmt& s, const Path& P, const Style& st) {
    const Extra* le = findEx(s.opt, X_LABEL);
    if (!le || analysis_) return;
    std::string text = evalTemplate(le->t);
    if (text.empty()) return;
    Flat F;
    flatten(P, F);
    double frac = exNum(s.opt, X_POS, 0.5);
    if (!fin(frac)) frac = 0.5;
    Pt at, dir;
    pathPoint(F, frac, at, dir);
    double gap = exNum(s.opt, X_DIST, 2.5);
    Pt nrm{-dir.y, dir.x};
    bool below = exFlag(s.opt, X_BELOW) || exFlag(s.opt, X_RIGHT);
    if (below) { nrm.x = -nrm.x; nrm.y = -nrm.y; }
    double rot = 0;
    if (exFlag(s.opt, X_SLOPED)) {
      rot = std::atan2(dir.y, dir.x) * 180 / M_PI;
      if (rot > 90) rot -= 180;
      if (rot <= -90) rot += 180;
      Pt d2{std::cos(rot * M_PI / 180), std::sin(rot * M_PI / 180)};
      nrm = Pt{-d2.y, d2.x};
      if (below) { nrm.x = -nrm.x; nrm.y = -nrm.y; }
      if ((-dir.y) * nrm.x + dir.x * nrm.y < 0 && !below) { nrm.x = -nrm.x; nrm.y = -nrm.y; }
    }
    std::string font;
    exStr(s.opt, X_FONT, font);
    Label L;
    L.x = at.x + nrm.x * gap; L.y = at.y + nrm.y * gap;
    if (rot == 0) {
      L.fx = (int)std::lround(50 - 50 * nrm.x);
      L.fy = (int)std::lround(50 - 50 * nrm.y);
    } else { L.fx = 50; L.fy = (int)std::lround(50 - 50 * (nrm.y >= 0 ? 1 : -1)); }
    L.rot = rot + std::atan2(M_.b, M_.a) * 180 / M_PI;
    L.text = text; L.font = font;
    if (st.tcolorSet) L.color = rgbStr(st.tcolor);
    bb(L.x, L.y, 0);
    labels_.push_back(std::move(L));
  }
  void execConnector(const Stmt& s) {
    Style st = cur_;
    applyOpts(st, s.opt);
    evalPts(s.pts, pts_);
    std::vector<PRef> refs = ptRefs_;
    size_t n = pts_.size();
    if (n < 2) return;
    std::vector<Pt> dev(n);
    for (size_t i = 0; i < n; i++) dev[i] = tp(pts_[i]);
    double gap = exFlag(s.opt, X_GAP) ? exNum(s.opt, X_GAP, 1.5) : 1.5;
    if (!fin(gap)) gap = 1.5;
    double bend = exNum(s.opt, X_BEND, 0);
    bool hv = exFlag(s.opt, X_ELBOW_HV), vh = exFlag(s.opt, X_ELBOW_VH);
    bool allNodes = true;
    for (size_t i = 0; i < n; i++) if (refs[i].node < 0 || refs[i].anchor != 0) allNodes = false;
    auto edge = [&](Pt a, const PRef& ra, Pt b, const PRef& rb, Path& P) {
      P.clear();
      if (hv || vh) {
        Pt corner = hv ? Pt{b.x, a.y} : Pt{a.x, b.y};
        Pt a2 = pathTarget(ra, a, corner, gap), b2 = pathTarget(rb, b, corner, gap);
        P.m(a2.x, a2.y); P.l(corner.x, corner.y); P.l(b2.x, b2.y);
      } else if (bend != 0 && fin(bend)) {
        double th = bend * M_PI / 180, c = std::cos(th), sn = std::sin(th);
        double dx = b.x - a.x, dy = b.y - a.y, l = std::hypot(dx, dy);
        if (l < 1e-9) return;
        Pt u{dx / l, dy / l};
        Pt va{u.x * c - u.y * sn, u.x * sn + u.y * c};      // leaves a, rotated by +bend
        Pt vb{u.x * c + u.y * sn, -u.x * sn + u.y * c};     // arrives at b, rotated by -bend
        Pt a2 = pathTarget(ra, a, Pt{a.x + va.x * l, a.y + va.y * l}, gap);
        Pt b2 = pathTarget(rb, b, Pt{b.x - vb.x * l, b.y - vb.y * l}, gap);
        double L = dist(a2, b2) * 0.33;
        P.m(a2.x, a2.y);
        P.c(Pt{a2.x + va.x * L, a2.y + va.y * L}, Pt{b2.x - vb.x * L, b2.y - vb.y * L}, b2);
      } else {
        Pt a2 = pathTarget(ra, a, b, gap), b2 = pathTarget(rb, b, a, gap);
        if (dist(a2, b2) < 0.3) return;
        P.m(a2.x, a2.y); P.l(b2.x, b2.y);
      }
    };
    if (allNodes) {
      for (size_t i = 0; i + 1 < n; i++) {
        Path P;
        edge(dev[i], refs[i], dev[i + 1], refs[i + 1], P);
        if (P.t.empty()) continue;
        Path keep = P;
        paint(P, st);
        edgeLabel(s, keep, st);
      }
      return;
    }
    Path P;
    if (n == 2 && (hv || vh || bend != 0)) edge(dev[0], refs[0], dev[1], refs[1], P);
    else {
      std::vector<Pt> q = dev;
      q[0] = pathTarget(refs[0], dev[0], dev[1], gap);
      q[n - 1] = pathTarget(refs[n - 1], dev[n - 1], dev[n - 2], gap);
      P.m(q[0].x, q[0].y);
      for (size_t i = 1; i < n; i++) P.l(q[i].x, q[i].y);
    }
    if (P.t.empty()) return;
    Path keep = P;
    paint(P, st);
    edgeLabel(s, keep, st);
  }
