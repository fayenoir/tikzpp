// stdlib.inc - helpers written in the tikzpp language itself. A drawing gets one when it first uses its name.
// Included inside class Engine (see tikzpp.cpp).

  static const char* stdlibSource(const std::string& name) {
    if (name == "pie") return R"TPP(
// pie (cx, cy) radius values names [donut]  - a pie chart; names is a text list, donut is the hole size (0..0.9)
proc pie(c, r, vals, names, donut = 0) {
  let n = len(vals)
  let tot = sum(vals)
  let a = 90
  repeat i = 0..n-1 {
    let span = 360 * vals[i] / tot
    let mid = (a - span / 2) * pi / 180
    arc c r a - span a pie fill=hsv(0.58 + 0.75 * i / n, 0.5, 0.92) color=white lw=1.2
    let lx = c.x + (r * (1 + (1 - donut) * 0.18) + 0.25) * cos(mid)
    let ly = c.y + (r * (1 + (1 - donut) * 0.18) + 0.25) * sin(mid)
    text (lx, ly) "#{names[i]} (#{100 * vals[i] / tot:.0f}%)" font="\footnotesize"
    a = a - span
  }
  if donut > 0 { circle c r * donut fill=white color=white }
}
)TPP";
    if (name == "polargrid") return R"TPP(
// polargrid (cx, cy) radius rmax [rings] [spokes]  - polar axes; draw curves with  param (cx + r(t)*cos(t)*s, ...) t=a..b
proc polargrid(c, R, rmax, rings = 4, spokes = 12) {
  repeat k = 1..rings {
    circle c R * k / rings color=gray!45 lw=0.4
    text (c.x + R * k / rings * 0.7071 + 0.1, c.y + R * k / rings * 0.7071) "#{rmax * k / rings:g}" font="\scriptsize" color=gray
  }
  repeat k = 0..spokes-1 {
    let a = 2 * pi * k / spokes
    line c (c.x + R * cos(a), c.y + R * sin(a)) color=gray!45 lw=0.4
    text (c.x + (R + 0.35) * cos(a), c.y + (R + 0.35) * sin(a)) "#{360 * k / spokes:.0f}°" font="\scriptsize"
  }
  circle c R lw=0.8
}
)TPP";
    return nullptr;
  }
  std::set<std::string> stdlibLoaded_;
  // lexes and parses the library definition of `name` (proc definitions only produce no statements)
  bool loadStdlib(const std::string& name, int line) {
    if (stdlibLoaded_.count(name)) return false;
    const char* src = stdlibSource(name);
    if (!src) return false;
    stdlibLoaded_.insert(name);
    if (fileNames_.size() >= 2000) throw Error{"too many included files", line};
    int fid = (int)fileNames_.size();
    fileNames_.push_back("<tikzpp library: " + name + ">");
    auto toks = std::make_shared<std::vector<Tok>>(lex(src, (fid << FILE_SHIFT) + 1));
    pool_.push_back(toks);
    const std::vector<Tok>* sv = T;
    size_t sp_ = p;
    std::shared_ptr<std::vector<Tok>> svc = curToks_;
    int sdepth = depth;
    depth = 0;
    T = toks.get();
    curToks_ = toks;
    p = 0;
    std::vector<Stmt> sink;
    for (;;) {
      skipNL();
      if (pk().t == T_END) break;
      parseStmt(sink);
    }
    T = sv; p = sp_; curToks_ = svc; depth = sdepth;
    return true;
  }
