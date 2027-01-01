// forms.inc - smaller PDFs, included inside class Engine.
//
// 1. Repeated shapes. Circles, dots, ellipses, rectangles, polygons, stars,
//    node boxes and chart markers that look the same up to translation become
//    one PDF form XObject; every copy costs "dx dy cm /Fm Do" (about 25 bytes).
//    The form carries no colour or line settings, it uses the ones in force,
//    so differently coloured copies share it. A first run of the engine only
//    counts the shapes; the second run decides and writes.
// 2. State tracking. Colour, width, cap, join and dash operators are written
//    only when they change from the previous shape.

  // ------------------------------------------------------------- state
  struct FormClass {
    int count = 0;
    size_t len = 0;
    int decided = 0;  // 0 not yet, 1 inline, 2 form
    std::string name;
    double bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;  // local bounding box
  };
  std::unordered_map<std::string, FormClass> formCls_;
  bool formsOn_ = true, hasEligible_ = false, usesRand_ = false;
  bool fbOn_ = false;                   // a run of form instances is open (inside its own q ... Q)
  long long fbx_ = 0, fby_ = 0;         // translation accumulated inside the run (hundredths or thousandths of bp)
  std::string fbName_;
  struct GS {
    bool sOk = false, fOk = false;
    long long s[3] = {0, 0, 0}, f[3] = {0, 0, 0};
    long long lw = -1;
    int cap = -1, join = -1;
    bool dashOk = false;
    std::string dash;
  };
  GS gs_;
  std::vector<GS> gsStack_;

  // The analysis pass runs the program once to count identical shapes. It cannot find three equal shapes unless
  // the program has at least three shape statements or something that repeats (a loop, a recursion, a chart).
  int eligibleStmts_ = 0;
  bool hasLoops_ = false;
  void markEligible() { hasEligible_ = true; eligibleStmts_++; }
  bool wantAnalysis() const { return formsOn_ && hasEligible_ && !rq_.noForms && (hasLoops_ || eligibleStmts_ >= 3); }
  void resetForms() {
    fbOn_ = false;
    formSeq_ = 0;
    gs_ = GS();
    gsStack_.clear();
    for (auto& kv : formCls_) kv.second.decided = 0;
  }
  static std::string hash16(const std::string& s) {
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    char b[24];
    snprintf(b, sizeof b, "%016llx", (unsigned long long)h);
    return b;
  }
  static void putFixed(std::string& s, long long n, long long sc) {
    if (n == 0) { s += '0'; return; }
    if (n < 0) { s += '-'; n = -n; }
    long long ip = n / sc, fp = n % sc;
    s += std::to_string(ip);
    if (fp) {
      char b[32];
      int digits = sc == 1000 ? 3 : 2;
      snprintf(b, sizeof b, "%0*lld", digits, fp);
      std::string f = b;
      while (!f.empty() && f.back() == '0') f.pop_back();
      s += '.';
      s += f;
    }
  }
  long long scaleN() const { return prec_ >= 3 ? 1000 : 100; }

  // ------------------------------------------------------------- state operators
  static long long q3(double v) { return std::llround(clamp01(v) * 1000.0); }
  void closeRun() {
    if (!fbOn_) return;
    body_ += "Q\n";
    fbOn_ = false;
    if (!gsStack_.empty()) { gs_ = gsStack_.back(); gsStack_.pop_back(); }
  }
  // Writes only the operators that differ from what is already in force.
  void deltaOps(std::string& o, const Style& st, bool stroke, bool fill) {
    if (stroke) {
      long long c[3] = {q3(st.stroke.r), q3(st.stroke.g), q3(st.stroke.b)};
      if (!gs_.sOk || gs_.s[0] != c[0] || gs_.s[1] != c[1] || gs_.s[2] != c[2]) {
        rgbOp(o, st.stroke, "RG");
        gs_.sOk = true; gs_.s[0] = c[0]; gs_.s[1] = c[1]; gs_.s[2] = c[2];
      }
      double lwbp = st.lw * 0.99626;
      long long lq = std::llround(lwbp * 1000.0);
      if (gs_.lw != lq) { putnum(o, lwbp, 3); o += " w\n"; gs_.lw = lq; }
      int cap = st.cap >= 0 ? st.cap : (st.dashKind == 2 ? 1 : 0);
      if (gs_.cap != cap) { o += (char)('0' + cap); o += " J\n"; gs_.cap = cap; }
      if (gs_.join != st.join) { o += (char)('0' + st.join); o += " j\n"; gs_.join = st.join; }
      std::string d;
      double u = std::max(1.0, lwbp);
      if (st.dashKind == 1) { d = "["; putnum(d, 3 * u, 3); d += ' '; putnum(d, 2.5 * u, 3); d += "] 0 d\n"; }
      else if (st.dashKind == 2) { d = "[0 "; putnum(d, 2.2 * u, 3); d += "] 0 d\n"; }
      else if (st.dashKind == 3) { d = "["; putnum(d, 4 * u, 3); d += ' '; putnum(d, 2 * u, 3); d += " 0 "; putnum(d, 2 * u, 3); d += "] 0 d\n"; }
      else if (st.dashKind == 4 && st.nd > 0) {
        double sum = 0;
        for (int i = 0; i < st.nd; i++) sum += st.dv[i];
        if (sum > 0) {
          d = "[";
          for (int i = 0; i < st.nd; i++) { if (i) d += ' '; putnum(d, st.dv[i] * 0.99626, 3); }
          d += "] 0 d\n";
        }
      }
      if (d.empty()) d = "[] 0 d\n";
      if (!gs_.dashOk || gs_.dash != d) { o += d; gs_.dash = d; gs_.dashOk = true; }
    }
    if (fill) {
      long long c[3] = {q3(st.fill.r), q3(st.fill.g), q3(st.fill.b)};
      if (!gs_.fOk || gs_.f[0] != c[0] || gs_.f[1] != c[1] || gs_.f[2] != c[2]) {
        rgbOp(o, st.fill, "rg");
        gs_.fOk = true; gs_.f[0] = c[0]; gs_.f[1] = c[1]; gs_.f[2] = c[2];
      }
    }
  }

  // ------------------------------------------------------------- shapes
  // Paints a closed shape that is a candidate for a form (translation invariant, no gradient, no arrows).
  void paintShape(Path& P, const Style& st) {
    if (P.t.empty()) return;
    if (drapeOn_) { drapeCapture(P, st); return; }
    bool doS = st.strokeOn, doF = st.fillOn;
    if (!formsOn_ || !(doS || doF) || st.grad >= 0 || st.arrows || P.x.size() < 4) { if (!analysis_) paint(P, st); return; }
    if (st.fa < 1 || st.sa < 1) { if (!analysis_) paint(P, st); return; }
    for (double v : P.x) if (!fin(v) || std::fabs(v) > 1e7) { if (!analysis_) { skipped_++; } return; }
    // key: the path relative to its first point, quantised to the output precision
    const double qs = (double)scaleN();
    double ox = P.x[0], oy = P.x[1];
    long long ax = std::llround(ox * qs), ay = std::llround(oy * qs);
    std::string key;
    key.reserve(P.x.size() * 7 + 8);
    key += doS ? (doF ? 'B' : 'S') : 'f';
    key += st.evenodd ? '*' : ' ';
    size_t xi = 0;
    double lx0 = 1e300, ly0 = 1e300, lx1 = -1e300, ly1 = -1e300;
    auto rel = [&](size_t i, std::string& o) {
      long long vx = std::llround((P.x[i] - ox) * qs + 1e-6), vy = std::llround((P.x[i + 1] - oy) * qs + 1e-6);
      putFixed(o, vx, (long long)qs); o += ' '; putFixed(o, vy, (long long)qs); o += ' ';
      double dx = (double)vx / qs, dy = (double)vy / qs;
      lx0 = std::min(lx0, dx); lx1 = std::max(lx1, dx); ly0 = std::min(ly0, dy); ly1 = std::max(ly1, dy);
    };
    for (uint8_t t : P.t) {
      if (t == 0) { rel(xi, key); key += "m\n"; xi += 2; }
      else if (t == 1) { rel(xi, key); key += "l\n"; xi += 2; }
      else if (t == 2) { rel(xi, key); rel(xi + 2, key); rel(xi + 4, key); key += "c\n"; xi += 6; }
      else key += "h\n";
    }
    FormClass& fc = formCls_[key];
    if (analysis_) {
      if (++anaShapes_ > 3000000) throw AnalysisStop();
      if (fc.count == 0) { fc.len = key.size(); fc.bx0 = lx0; fc.by0 = ly0; fc.bx1 = lx1; fc.by1 = ly1; }
      fc.count++;
      return;
    }
    if (fc.decided == 0) {
      size_t inl = fc.len > 2 ? fc.len - 2 : 0;
      bool use = fc.count >= 3 && (double)fc.count * (inl > 30 ? (double)(inl - 30) : 0.0) > (double)inl + 190.0;
      fc.decided = use ? 2 : 1;
      if (use) {
        std::string stream = key.substr(2);
        char pk_ = key[0];  // the paint operator is the first character of the key
        stream += pk_ == 'B' ? (st.evenodd ? "B*\n" : "B\n") : pk_ == 'S' ? "S\n" : (st.evenodd ? "f*\n" : "f\n");
        char hb[160];
        snprintf(hb, sizeof hb, "/Type /XObject /Subtype /Form /FormType 1 /BBox [%.2f %.2f %.2f %.2f]", fc.bx0 - 100, fc.by0 - 100, fc.bx1 + 100, fc.by1 + 100);
        std::string body = std::string(hb) + "\n" + stream;
        fc.name = "F" + std::to_string(++formSeq_);
        res_.push_back(Res{'f', fc.name, "TPf" + hash16(body), body});
      }
    }
    if (fc.decided != 2) { paint(P, st); return; }
    // emit an instance
    flushPaths();
    long long sc = scaleN();
    if (!fbOn_ || fbName_ != fc.name || false) {
      // runs are per style, not per class; a class change inside a run only changes the XObject name
    }
    BKey k;
    (void)k;
    if (!fbOn_) {
      gsStack_.push_back(gs_);
      body_ += "q\n";
      fbOn_ = true;
      fbx_ = fby_ = 0;
      fbKeyValid_ = false;
    }
    // the run's non-colour state must match: close and reopen when line settings change
    Style probe = st;
    bool sameLine = fbKeyValid_ && fbLw_ == std::llround(probe.lw * 1000) && fbDash_ == probe.dashKind && fbCap_ == probe.cap &&
                    fbJoin_ == probe.join && fbNd_ == probe.nd && fbDoS_ == doS;
    if (sameLine && probe.dashKind == 4) for (int i = 0; i < probe.nd; i++) if (fbDv_[i] != probe.dv[i]) sameLine = false;
    if (fbKeyValid_ && !sameLine) {
      closeRun();
      gsStack_.push_back(gs_);
      body_ += "q\n";
      fbOn_ = true;
      fbx_ = fby_ = 0;
      fbKeyValid_ = false;
    }
    if (!fbKeyValid_) {
      fbLw_ = std::llround(probe.lw * 1000); fbDash_ = probe.dashKind; fbCap_ = probe.cap; fbJoin_ = probe.join; fbNd_ = probe.nd; fbDoS_ = doS;
      for (int i = 0; i < 6; i++) fbDv_[i] = probe.dv[i];
      fbKeyValid_ = true;
    }
    deltaOps(body_, st, doS, doF);
    long long dx = ax - fbx_, dy = ay - fby_;
    body_ += "1 0 0 1 ";
    putFixed(body_, dx, sc); body_ += ' '; putFixed(body_, dy, sc);
    body_ += " cm /";
    body_ += fc.name;
    body_ += " Do\n";
    fbx_ = ax; fby_ = ay;
    double pad = doS ? st.lw * 0.99626 / 2 : 0;
    bb((double)ax / qs + fc.bx0, (double)ay / qs + fc.by0, pad);
    bb((double)ax / qs + fc.bx1, (double)ay / qs + fc.by1, pad);
    if (body_.size() > kMaxOut) rerr("drawing output is too large");
  }
  int formSeq_ = 0;
  bool fbKeyValid_ = false, fbDoS_ = false;
  long long fbLw_ = 0;
  int fbDash_ = 0, fbCap_ = 0, fbJoin_ = 0, fbNd_ = 0;
  double fbDv_[6] = {0, 0, 0, 0, 0, 0};
