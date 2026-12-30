// graph.inc - the graph statement, included inside class Engine (see tikzpp.cpp).
//
//   graph layout=layered dir=down gap=2.4 sep=2 at (0, 0) nodes=rounded {
//     A -> B -> C            chains; also  <->  <-  and -- (no arrowhead)
//     A -> D : "label"       edge label; more options may follow:  B -> C color=red dashed
//     C -> C                 a self-loop
//     node A "Start" fill=green!30      names, labels and styles of nodes
//   }
//   layouts: layered (the default; long edges bend through waypoints), force, circle.
//   The statement writes ordinary node / line / bezier statements, so every node can be used afterwards (A.east ...).

  struct GEdge { int u, v; std::string arrow, label, opts; };
  static void graphPlaceLayered(int n, const std::vector<GEdge>& E, double gap, double sep, std::vector<double>& X, std::vector<double>& Y,
                                std::vector<std::vector<std::pair<double, double>>>& via) {
    // 1. break cycles with a depth-first search, 2. longest-path layers, 3. dummy nodes for long edges,
    // 4. barycentre ordering sweeps, 5. coordinates by neighbour averaging with minimum separation
    std::vector<std::vector<int>> out(n);
    std::vector<int> ei;  // edge indices used for layering (no self loops)
    for (size_t i = 0; i < E.size(); i++) if (E[i].u != E[i].v) ei.push_back((int)i);
    for (int i : ei) out[E[(size_t)i].u].push_back(i);
    std::vector<char> rev(E.size(), 0);
    std::vector<int> state(n, 0), pos(n, 0);
    for (int s0 = 0; s0 < n; s0++) {
      if (state[s0]) continue;
      std::vector<int> stack{s0};
      state[s0] = 1;
      while (!stack.empty()) {
        int u = stack.back();
        if ((size_t)pos[u] < out[u].size()) {
          int e = out[u][(size_t)pos[u]++];
          int v = E[(size_t)e].v;
          if (state[v] == 1) rev[(size_t)e] = 1;
          else if (state[v] == 0) { state[v] = 1; stack.push_back(v); }
        } else { state[u] = 2; stack.pop_back(); }
      }
    }
    auto from = [&](int e) { return rev[(size_t)e] ? E[(size_t)e].v : E[(size_t)e].u; };
    auto to = [&](int e) { return rev[(size_t)e] ? E[(size_t)e].u : E[(size_t)e].v; };
    std::vector<std::vector<int>> in(n), dout(n);
    std::vector<int> indeg(n, 0);
    for (int e : ei) { dout[(size_t)from(e)].push_back(e); in[(size_t)to(e)].push_back(e); indeg[(size_t)to(e)]++; }
    std::vector<int> layer(n, 0), order, q;
    for (int v = 0; v < n; v++) if (!indeg[v]) q.push_back(v);
    std::vector<int> deg = indeg;
    for (size_t h = 0; h < q.size(); h++) {
      int u = q[h];
      order.push_back(u);
      for (int e : dout[(size_t)u]) { int v = to(e); layer[v] = std::max(layer[v], layer[u] + 1); if (--deg[v] == 0) q.push_back(v); }
    }
    for (size_t k = order.size(); k-- > 0;) {  // pull sources down next to their successors: shorter edges
      int u = order[k];
      if (indeg[u] == 0 && !dout[(size_t)u].empty()) {
        int m = 1 << 30;
        for (int e : dout[(size_t)u]) m = std::min(m, layer[to(e)]);
        layer[u] = m - 1;
      }
    }
    int minL = 1 << 30;
    for (int v = 0; v < n; v++) minL = std::min(minL, layer[v]);
    for (int v = 0; v < n; v++) layer[v] -= (minL == (1 << 30) ? 0 : minL);
    // nodes: 0..n-1 real, then dummies
    std::vector<int> nl(layer.begin(), layer.end());
    std::vector<std::vector<int>> chain(E.size());  // dummy nodes of each edge, in layer order from -> to
    std::vector<std::pair<int, int>> seg;           // layout edges between consecutive layers
    for (int e : ei) {
      int a = from(e), b = to(e), prev = a;
      for (int l = layer[a] + 1; l < layer[b]; l++) {
        int d = (int)nl.size();
        nl.push_back(l);
        chain[(size_t)e].push_back(d);
        seg.push_back({prev, d});
        prev = d;
      }
      seg.push_back({prev, b});
    }
    int N = (int)nl.size(), L = 0;
    for (int v = 0; v < N; v++) L = std::max(L, nl[v] + 1);
    std::vector<std::vector<int>> lay((size_t)L);
    std::vector<std::vector<int>> up(N), dn(N);
    for (auto& sg : seg) { dn[sg.first].push_back(sg.second); up[sg.second].push_back(sg.first); }
    // initial order: depth-first from the sources, so related nodes start close
    std::vector<char> seen(N, 0);
    std::vector<int> ord;
    std::vector<int> roots;
    for (int v = 0; v < N; v++) if (up[v].empty()) roots.push_back(v);
    for (int r : roots) {
      std::vector<int> st{r};
      while (!st.empty()) {
        int u = st.back(); st.pop_back();
        if (seen[u]) continue;
        seen[u] = 1; ord.push_back(u);
        for (size_t k = dn[u].size(); k-- > 0;) st.push_back(dn[u][k]);
      }
    }
    for (int v = 0; v < N; v++) if (!seen[v]) ord.push_back(v);
    for (int v : ord) lay[(size_t)nl[v]].push_back(v);
    std::vector<double> idx(N, 0);
    auto reindex = [&]() { for (auto& l : lay) for (size_t i = 0; i < l.size(); i++) idx[l[i]] = (double)i; };
    reindex();
    auto crossings = [&]() {
      long long c = 0;
      for (int l = 0; l + 1 < L; l++) {
        std::vector<std::pair<double, double>> es;
        for (int u : lay[(size_t)l]) for (int w : dn[u]) es.push_back({idx[u], idx[w]});
        if (es.size() > 3000) return (long long)-1;
        for (size_t i = 0; i < es.size(); i++) for (size_t j = i + 1; j < es.size(); j++)
          if ((es[i].first - es[j].first) * (es[i].second - es[j].second) < 0) c++;
      }
      return c;
    };
    std::vector<std::vector<int>> best = lay;
    long long bestC = crossings();
    for (int sweep = 0; sweep < 24 && bestC != 0; sweep++) {
      bool downward = sweep % 2 == 0;
      for (int k = 0; k < L; k++) {
        int l = downward ? k : L - 1 - k;
        auto& row = lay[(size_t)l];
        std::vector<std::pair<double, int>> key;
        for (int v : row) {
          const std::vector<int>& nb = downward ? up[v] : dn[v];
          double b = idx[v];
          if (!nb.empty()) { b = 0; for (int w : nb) b += idx[w]; b /= (double)nb.size(); }
          key.push_back({b, v});
        }
        std::stable_sort(key.begin(), key.end(), [](const std::pair<double, int>& a, const std::pair<double, int>& b) { return a.first < b.first; });
        for (size_t i = 0; i < key.size(); i++) { row[i] = key[i].second; idx[row[i]] = (double)i; }
      }
      long long c = crossings();
      if (c >= 0 && (bestC < 0 || c < bestC)) { bestC = c; best = lay; }
    }
    lay = best;
    reindex();
    // coordinates: neighbour averaging, then enforce the minimum separation, centred per layer
    std::vector<double> px(N, 0);
    for (auto& l : lay) for (size_t i = 0; i < l.size(); i++) px[l[i]] = ((double)i - (double)(l.size() - 1) / 2) * sep;
    for (int it = 0; it < 16; it++) {
      for (int k = 0; k < L; k++) {
        int l = it % 2 == 0 ? k : L - 1 - k;
        auto& row = lay[(size_t)l];
        std::vector<double> want(row.size());
        for (size_t i = 0; i < row.size(); i++) {
          int v = row[i];
          double s = 0; int c = 0;
          for (int w : up[v]) { s += px[w]; c++; }
          for (int w : dn[v]) { s += px[w]; c++; }
          want[i] = c ? s / c : px[v];
        }
        for (size_t i = 0; i < row.size(); i++) px[row[i]] = 0.5 * px[row[i]] + 0.5 * want[i];
        for (size_t i = 1; i < row.size(); i++) if (px[row[i]] < px[row[i - 1]] + sep) px[row[i]] = px[row[i - 1]] + sep;
        for (size_t i = row.size(); i-- > 1;) if (px[row[i - 1]] > px[row[i]] - sep) px[row[i - 1]] = px[row[i]] - sep;
      }
    }
    double lo = 1e300, hi = -1e300;
    for (int v = 0; v < n; v++) { lo = std::min(lo, px[v]); hi = std::max(hi, px[v]); }
    double mid = n ? (lo + hi) / 2 : 0;
    X.assign(N, 0); Y.assign(N, 0);
    for (int v = 0; v < N; v++) { X[v] = px[v] - mid; Y[v] = (double)nl[v] * gap; }  // layer axis = Y here (rotated later)
    via.assign(E.size(), {});
    for (size_t e = 0; e < E.size(); e++) {
      for (int d : chain[e]) via[e].push_back({X[d], Y[d]});
      if (rev[e]) std::reverse(via[e].begin(), via[e].end());  // the drawn edge still runs u -> v
    }
  }
  static void graphPlaceForce(int n, const std::vector<GEdge>& E, double sep, std::vector<double>& X, std::vector<double>& Y) {
    X.assign(n, 0); Y.assign(n, 0);
    double k = sep * 0.9, R = k * std::sqrt((double)n) * 0.5 + k * 0.5;
    for (int i = 0; i < n; i++) { X[i] = R * std::cos(6.283185307 * i / std::max(1, n)); Y[i] = R * std::sin(6.283185307 * i / std::max(1, n)); }
    if (n < 2) return;
    double t = R * 0.5;
    for (int it = 0; it < 300; it++) {
      std::vector<double> dx(n, 0), dy(n, 0);
      for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) {
        double ex = X[i] - X[j], ey = Y[i] - Y[j], d2 = ex * ex + ey * ey;
        if (d2 < 1e-6) { ex = 1e-3 * (i + 1); ey = 1e-3 * (j + 1); d2 = ex * ex + ey * ey; }
        double d = std::sqrt(d2), f = k * k / d2;
        dx[i] += ex * f; dy[i] += ey * f; dx[j] -= ex * f; dy[j] -= ey * f;
      }
      for (const GEdge& e : E) {
        if (e.u == e.v) continue;
        double ex = X[e.u] - X[e.v], ey = Y[e.u] - Y[e.v], d = std::sqrt(ex * ex + ey * ey) + 1e-9, f = d / k;
        dx[e.u] -= ex * f; dy[e.u] -= ey * f; dx[e.v] += ex * f; dy[e.v] += ey * f;
      }
      for (int i = 0; i < n; i++) {
        double d = std::sqrt(dx[i] * dx[i] + dy[i] * dy[i]) + 1e-9, m = std::min(d, t);
        X[i] += dx[i] / d * m; Y[i] += dy[i] / d * m;
      }
      t *= 0.985;
    }
    double dmin = 1e300;  // never closer than sep: scale the whole picture up if needed
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) dmin = std::min(dmin, std::hypot(X[i] - X[j], Y[i] - Y[j]));
    if (dmin < sep && dmin > 1e-9) { double f = std::min(sep / dmin, 4.0); for (int i = 0; i < n; i++) { X[i] *= f; Y[i] *= f; } }
    double cx = 0, cy = 0;
    for (int i = 0; i < n; i++) { cx += X[i]; cy += Y[i]; }
    for (int i = 0; i < n; i++) { X[i] -= cx / n; Y[i] -= cy / n; }
  }

  std::string graphRaw(size_t from, size_t to) const {  // tokens re-joined as option text
    std::string r;
    for (size_t i = from; i < to; i++) {
      const Tok& t = (*T)[i];
      if (!r.empty() && t.sp) r += ' ';
      r += t.t == T_STR ? "\"" + t.s + "\"" : tokText(t);
    }
    return r;
  }
  bool graphConst(const Code& c, double& v) { if (!c.isConst) return false; v = c.cval; return true; }
  void parseGraph(std::vector<Stmt>& out, int line) {
    std::string layout = "layered", dir = "down", nodeShape = "box", nodeStyle;
    double gap = 2.4, sep = 2.0, ox = 0, oy = 0;
    while (!isP('{')) {
      if (pk().t == T_NL || pk().t == T_END) perr("expected '{' after 'graph' (graph layout=layered { A -> B })");
      if (isId("at")) {
        p++;
        need('(');
        depth++;
        Code a = expr();
        need(',');
        Code b = expr();
        depth--;
        need(')');
        if (!graphConst(a, ox) || !graphConst(b, oy)) perr("the position of a graph must be two plain numbers");
        continue;
      }
      std::string k = ident();
      need('=');
      if (pk().t == T_ID || pk().t == T_STR) {
        std::string v = pk().s;
        p++;
        if (k == "layout") layout = v;
        else if (k == "dir") dir = v;
        else if (k == "nodes") nodeShape = v;
        else if (k == "nodestyle") nodeStyle = v;
        else perr("unknown graph option '" + k + "' (layout, dir, gap, sep, nodes, nodestyle, at)");
      } else {
        Code c = expr();
        double v;
        if (!graphConst(c, v)) perr("graph option '" + k + "' must be a plain number");
        if (k == "gap") gap = v; else if (k == "sep") sep = v;
        else perr("unknown graph option '" + k + "' (layout, dir, gap, sep, nodes, nodestyle, at)");
      }
    }
    if (!(layout == "layered" || layout == "tree" || layout == "force" || layout == "circle"))
      perr("graph layout must be layered, tree, force or circle");
    if (!(dir == "down" || dir == "up" || dir == "left" || dir == "right")) perr("graph dir must be down, up, left or right");
    if (!(gap > 0 && sep > 0 && gap < 1e4 && sep < 1e4)) perr("graph gap and sep must be positive");
    p++;  // '{'
    std::vector<std::string> names;
    std::map<std::string, int> id;
    std::map<int, std::pair<std::string, std::string>> nodeDef;  // label, options
    std::vector<GEdge> E;
    auto addNode = [&](const std::string& nm) {
      auto it = id.find(nm);
      if (it != id.end()) return it->second;
      if (names.size() >= 2000) perr("a graph can have at most 2000 nodes");
      id[nm] = (int)names.size();
      names.push_back(nm);
      return (int)names.size() - 1;
    };
    for (;;) {
      while (pk().t == T_NL || isP(';')) p++;
      if (isP('}')) { p++; break; }
      if (pk().t == T_END) perr("missing '}' at the end of the graph");
      if (isId("node") && pk1().t == T_ID) {
        p++;
        std::string nm = ident();
        int v = addNode(nm);
        size_t b = p;
        std::string label = nm;
        bool custom = false;
        if (pk().t == T_STR) { label = pk().s; custom = true; b = ++p; }
        while (!(pk().t == T_NL || pk().t == T_END || isP(';') || isP('}'))) p++;
        nodeDef[v] = {custom ? "\"" + label + "\"" : "\"" + nm + "\"", graphRaw(b, p)};
        continue;
      }
      if (pk().t != T_ID) perr("a graph line is a chain like A -> B -> C, or: node A \"label\"");
      std::vector<int> chain;
      std::vector<std::string> arrows;
      chain.push_back(addNode(ident()));
      for (;;) {
        std::string ar;
        if (pk().t == T_ARROW) { ar = pk().s; p++; }
        else if (isP('-') && pk1().t == T_PUNCT && pk1().c == '-') { ar = "--"; p += 2; }
        else break;
        if (pk().t != T_ID) perr("expected a node name after '" + ar + "'");
        arrows.push_back(ar);
        chain.push_back(addNode(ident()));
      }
      if (arrows.empty()) continue;  // just a name: declares the node
      std::string label, opts;
      size_t b = p;
      if (isP(':') && pk1().t == T_STR) { label = pk1().s; p += 2; b = p; }
      while (!(pk().t == T_NL || pk().t == T_END || isP(';') || isP('}'))) p++;
      opts = graphRaw(b, p);
      for (size_t i = 0; i + 1 < chain.size(); i++) E.push_back(GEdge{chain[i], chain[i + 1], arrows[i], label, opts});
    }
    int n = (int)names.size();
    if (n == 0) return;
    if (E.size() > 20000) throw Error{"a graph can have at most 20000 edges", line};
    for (const std::string& nm : names) if (!validName(nm)) throw Error{"'" + nm + "' is not a valid node name", line};
    std::vector<double> X, Y;
    std::vector<std::vector<std::pair<double, double>>> via;
    if (layout == "layered" || layout == "tree") {
      graphPlaceLayered(n, E, gap, sep, X, Y, via);
      for (int i = 0; i < (int)X.size(); i++) {  // (along-layer, layer) -> drawing coordinates for the direction
        double a = X[i], l = Y[i];
        if (dir == "down") { X[i] = a; Y[i] = -l; }
        else if (dir == "up") { X[i] = a; Y[i] = l; }
        else if (dir == "right") { X[i] = l; Y[i] = -a; }
        else { X[i] = -l; Y[i] = -a; }
      }
      for (auto& vv : via) for (auto& pt : vv) {
        double a = pt.first, l = pt.second;
        if (dir == "down") pt = {a, -l}; else if (dir == "up") pt = {a, l}; else if (dir == "right") pt = {l, -a}; else pt = {-l, -a};
      }
    } else if (layout == "force") {
      if (n > 800) throw Error{"the force layout handles at most 800 nodes; use layout=layered", line};
      graphPlaceForce(n, E, sep, X, Y);
      via.assign(E.size(), {});
    } else {
      double R = std::max(gap, sep * n / 6.283185307);
      X.assign(n, 0); Y.assign(n, 0);
      for (int i = 0; i < n; i++) { X[i] = R * std::cos(6.283185307 * i / n + 1.5707963); Y[i] = R * std::sin(6.283185307 * i / n + 1.5707963); }
      via.assign(E.size(), {});
    }
    // write the statements
    std::string src;
    char b1[160];
    for (int i = 0; i < n; i++) {
      snprintf(b1, sizeof b1, "node %s (%.4f, %.4f) ", names[(size_t)i].c_str(), ox + X[(size_t)i], oy + Y[(size_t)i]);
      src += b1;
      auto it = nodeDef.find(i);
      src += it != nodeDef.end() ? it->second.first : "\"" + names[(size_t)i] + "\"";
      src += " " + nodeShape + " " + nodeStyle;
      if (it != nodeDef.end()) src += " " + it->second.second;
      src += "\n";
    }
    for (size_t e = 0; e < E.size(); e++) {
      const GEdge& g = E[e];
      const std::string& A = names[(size_t)g.u];
      const std::string& B = names[(size_t)g.v];
      std::string lab = g.label.empty() ? "" : " label=\"" + g.label + "\"";
      if (g.u == g.v) {  // self-loop: a small bezier above the node
        src += "bezier (" + A + ".x + " + A + ".w * 0.2, " + A + ".y + " + A + ".h / 2) (" + A + ".x + " + A + ".w * 0.2, " + A + ".y + " + A +
               ".h / 2 + 1) (" + A + ".x - " + A + ".w * 0.2, " + A + ".y + " + A + ".h / 2 + 1) (" + A + ".x - " + A + ".w * 0.2, " + A + ".y + " + A +
               ".h / 2) " + (g.arrow == "--" ? "" : "->") + " " + g.opts + "\n";
        if (!g.label.empty()) {
          snprintf(b1, sizeof b1, "text (%s.x, %s.y + %s.h / 2 + 1.35) ", A.c_str(), A.c_str(), A.c_str());
          src += b1 + std::string("\"") + g.label + "\"\n";
        }
        continue;
      }
      std::string pts = A;
      for (auto& v : via[e]) { snprintf(b1, sizeof b1, " (%.4f, %.4f)", ox + v.first, oy + v.second); pts += b1; }
      pts += " " + B;
      std::string mid;
      if (g.arrow == "--") src += "line " + pts + " " + g.opts + lab + "\n";
      else if (g.arrow == "<-") src += "line " + pts + " <- " + g.opts + lab + "\n";
      else if (g.arrow == "<->") src += "line " + pts + " <-> " + g.opts + lab + "\n";
      else src += "line " + pts + " -> " + g.opts + lab + "\n";
      (void)mid;
    }
    if (fileNames_.size() >= 2000) throw Error{"too many included files", line};
    int fid = (int)fileNames_.size();
    fileNames_.push_back("<graph at line " + std::to_string(line) + ">");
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
    try {
      for (;;) {
        skipNL();
        if (pk().t == T_END) break;
        parseStmt(out);
      }
    } catch (...) { T = sv; p = sp_; curToks_ = svc; depth = sdepth; throw; }
    T = sv; p = sp_; curToks_ = svc; depth = sdepth;
  }
