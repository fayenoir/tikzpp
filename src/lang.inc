// lang.inc - language features, included inside class Engine (see tikzpp.cpp).
//
//   include "file.fd"        proc name(a, b=1) { ... }      default n = 5
//   print "a = #{a}"         while cond { ... } break continue
//   let s = "text"           let names = ["a", "b"]         csv("file.csv", "col")
//
// Procedures are expanded where they are called (the body is parsed again with
// the parameters bound to the arguments), so they cost nothing at run time and
// can read and write the caller's variables.

  // ------------------------------------------------------------- call stack types
  enum { AG_NUM = 1, AG_TEXT, AG_POINT, AG_ARRAY, AG_ALIAS_ARR, AG_ALIAS_STRARR, AG_ALIAS_NODE };
  struct ParamDesc { int kind = 0, slot = -1, arity = 1, dim = 1; };
  struct ProcInst {  // one expansion of a procedure body; run through a frame when it recurses or returns a value
    std::string name;
    std::vector<ParamDesc> params;
    std::vector<Stmt> body;
    int vLo = 0, vHi = 0, aLo = 0, aHi = 0, sLo = 0, sHi = 0, tLo = 0, tHi = 0;  // frame slot ranges
    bool recursive = false, hasReturn = false;
  };
  struct BoundVal { double n = 0; std::string s; std::vector<double> a; int cols = 0; };
  struct CallData { int inst = -1; std::vector<Stmt> pre; std::vector<int> tmp; };
  std::vector<std::shared_ptr<ProcInst>> insts_;
  std::vector<int> instStack_;  // instances whose body is being parsed
  double retVal_ = 0;
  int procDepth_ = 0;
  const char* stackBase_ = nullptr;

  // ------------------------------------------------------------- state
  struct ProcDef {
    std::string name;
    std::vector<std::string> params;
    std::vector<std::pair<size_t, size_t>> defaults;  // token range of a default value, (0,0) = none
    std::shared_ptr<std::vector<Tok>> toks;
    size_t bodyBegin = 0, bodyEnd = 0;
    bool active = false;
    int activeInst = -1;
  };
  std::unordered_map<std::string, ProcDef> procs_;
  std::shared_ptr<std::vector<Tok>> curToks_;
  std::vector<std::string> created_;  // names first declared by let/assignment (removed again when a proc ends)
  std::vector<std::string> includeStack_;
  int expandDepth_ = 0, loopDepth_ = 0;
  long expandedStmts_ = 0;
  int nstrs_ = 0, nstrArrs_ = 0;
  std::vector<std::string> strs_;
  std::vector<std::vector<std::string>> strArrs_;
  std::vector<std::pair<int, double>> extNum_;
  std::vector<std::pair<int, std::string>> extStr_;
  std::set<std::string> extNames_;
  std::string print_;
  int printCount_ = 0;
  bool analysis_ = false;
  int ctl_ = 0;  // 1 = break, 2 = continue

  static bool validName(const std::string& n) {
    if (n.empty() || !(isalpha((unsigned char)n[0]) || n[0] == '_')) return false;
    for (char c : n) if (!(isalnum((unsigned char)c) || c == '_')) return false;
    return true;
  }

  // Values handed over by \tikzppset / the environment options.
  void seedExternals() {
    curToks_ = pool_[0];
    if (![&]() { for (const Request::Var& v : rq_.vars) if (v.name == "slide") return true; return false; }()) {
      int slot = newVar();  // the Beamer overlay number; large when not in Beamer, so every step shows
      syms_["slide"] = Sym{false, slot, 1};
      extNum_.push_back({slot, 1e6});
    }
    for (const Request::Var& v : rq_.vars) {
      if (!validName(v.name)) continue;
      extNames_.insert(v.name);
      if (v.num) {
        int slot = newVar();
        syms_[v.name] = Sym{false, slot, 1};
        extNum_.push_back({slot, strtod(v.val.c_str(), nullptr)});
      } else {
        int slot = nstrs_++;
        syms_[v.name] = Sym{false, slot, 1, 2};
        extStr_.push_back({slot, v.val});
      }
    }
  }

  void resetState() {
    S_ = 28.3465;
    vars_.assign((size_t)nvars_, 0.0);
    arrs_.assign((size_t)narrs_, Arr());
    for (size_t i = 0; i < arrArity_.size(); i++) arrs_[i].arity = arrArity_[i];
    strs_.assign((size_t)nstrs_, std::string());
    strArrs_.assign((size_t)nstrArrs_, std::vector<std::string>());
    for (auto& e : extNum_) vars_[(size_t)e.first] = e.second;
    for (auto& e : extStr_) strs_[(size_t)e.first] = e.second;
    cur_ = Style();
    M_ = Mat{S_, 0, 0, S_, 0, 0};
    prec_ = 2;
    haveView_ = clipView_ = false;
    vx0_ = vy0_ = vx1_ = vy1_ = margin_ = 0;
    bbv_ = false;
    clipOn_ = false;
    body_.clear();
    labels_.clear();
    res_.clear();
    resNames_.clear();
    shNames_.clear();
    lastPt_ = Pt();
    rng_ = 2463534242u;
    curLine_ = 0;
    callDepth_ = runNest_ = 0;
    procDepth_ = 0;
    retVal_ = 0;
    compCnt_ = 0;
    work_ = 0;
    nextCheck_ = 65536;
    skipped_ = 0;
    path_.clear();
    pts_.clear();
    batchOn_ = false;
    ctl_ = 0;
    print_.clear();
    printCount_ = 0;
    resetNodes();
    resetForms();
    resetCharts();
    resetSolids();
    imgSeq_ = 0;
  }

  // ------------------------------------------------------------- files
  // Files come from the request; the command-line program may also read them
  // from disk. Missing files make the engine ask the caller for them.
  const std::string& getFile(const std::string& name, int line) {
    deps_.insert(name);
    auto it = rq_.files.find(name);
    if (it != rq_.files.end()) return it->second;
    if (!rq_.root.empty()) {
      std::string path = rq_.root + "/" + name;
      FILE* f = fopen(path.c_str(), "rb");
      if (f) {
        std::string d;
        char buf[65536];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) d.append(buf, n);
        fclose(f);
        return diskFiles_[name] = std::move(d);
      }
      throw Error{"cannot open '" + name + "'", line};
    }
    Error e{"cannot open '" + name + "'", line};
    e.need = name;
    throw e;
  }
  std::map<std::string, std::string> diskFiles_;

  // ------------------------------------------------------- symbols
  void noteCreated(const std::string& name) { created_.push_back(name); }
  int declareNum(const std::string& name) {
    auto it = syms_.find(name);
    if (it != syms_.end() && !it->second.arr && it->second.kind == 0) return it->second.slot;
    if (it == syms_.end()) noteCreated(name);
    int slot = newVar();
    syms_[name] = Sym{false, slot, 1};
    return slot;
  }
  int declareArr(const std::string& name, int arity) {
    auto it = syms_.find(name);
    if (it != syms_.end() && it->second.arr && it->second.arity == arity) return it->second.slot;
    if (it == syms_.end()) noteCreated(name);
    int slot = newArr(arity);
    syms_[name] = Sym{true, slot, arity};
    return slot;
  }
  // declares a list or matrix; a name keeps one shape (list or matrix) for the whole drawing
  int declareArrDim(const std::string& name, int arity, int dim, int line) {
    auto it = syms_.find(name);
    if (it != syms_.end() && it->second.arr && it->second.dim != dim)
      throw Error{"'" + name + "' is a " + std::string(it->second.dim == 2 ? "matrix" : "list") + "; use a new name for a " + std::string(dim == 2 ? "matrix" : "list"), line};
    int slot = declareArr(name, arity);
    syms_[name].dim = dim;
    return slot;
  }
  int declareStr(const std::string& name) {
    auto it = syms_.find(name);
    if (it != syms_.end() && it->second.kind == 2) return it->second.slot;
    if (it == syms_.end()) noteCreated(name);
    int slot = nstrs_++;
    syms_[name] = Sym{false, slot, 1, 2};
    return slot;
  }
  int declareStrArr(const std::string& name) {
    auto it = syms_.find(name);
    if (it != syms_.end() && it->second.kind == 3) return it->second.slot;
    if (it == syms_.end()) noteCreated(name);
    int slot = nstrArrs_++;
    syms_[name] = Sym{false, slot, 1, 3};
    return slot;
  }

  NP specialAtom(const Sym& sy, const std::string& name, int line) {
    if (sy.kind == 2 || sy.kind == 3)
      throw Error{"'" + name + "' holds text, not a number (use it inside a string as #{" + name + "})", line};
    return nodeAtom(sy, name, line);  // kind 4
  }
  // "#{name}" or "#{name[i]}" where name is a text value
  bool tryStrPart(const std::string& inner, TPart& pt, int line) {
    size_t i = 0, n = inner.size();
    while (i < n && isspace((unsigned char)inner[i])) i++;
    size_t b = i;
    while (i < n && (isalnum((unsigned char)inner[i]) || inner[i] == '_')) i++;
    if (i == b) return false;
    std::string name = inner.substr(b, i - b);
    auto it = syms_.find(name);
    if (it == syms_.end()) return false;
    while (i < n && isspace((unsigned char)inner[i])) i++;
    if (it->second.kind == 2 && i == n) { pt.strKind = 1; pt.strSlot = it->second.slot; return true; }
    if (it->second.kind == 3 && i < n && inner[i] == '[') {
      size_t e = inner.rfind(']');
      if (e == std::string::npos || e < i) return false;
      for (size_t q = e + 1; q < n; q++) if (!isspace((unsigned char)inner[q])) return false;
      pt.strKind = 2;
      pt.strSlot = it->second.slot;
      pt.code = compileSub(inner.substr(i + 1, e - i - 1), line);
      return true;
    }
    return false;
  }

  // ------------------------------------------------------- csv
  struct CsvTable {
    std::vector<std::string> head;
    std::vector<std::vector<std::string>> rows;
  };
  std::map<std::string, std::shared_ptr<CsvTable>> csvCache_;
  static std::string trimStr(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a])) a++;
    while (b > a && isspace((unsigned char)s[b - 1])) b--;
    std::string r = s.substr(a, b - a);
    if (r.size() >= 2 && r.front() == '"' && r.back() == '"') r = r.substr(1, r.size() - 2);
    return r;
  }
  static bool isNumText(const std::string& t, double* v = nullptr) {
    if (t.empty()) return false;
    char* end = nullptr;
    double d = strtod(t.c_str(), &end);
    if (end == t.c_str() || *end) return false;
    if (v) *v = d;
    return true;
  }
  std::shared_ptr<CsvTable> loadCsv(const std::string& name, int line) {
    auto c = csvCache_.find(name);
    if (c != csvCache_.end()) return c->second;
    const std::string& d = getFile(name, line);
    auto tb = std::make_shared<CsvTable>();
    std::vector<std::string> lines;
    {
      size_t i = 0;
      while (i < d.size()) {
        size_t e = d.find('\n', i);
        if (e == std::string::npos) e = d.size();
        std::string ln = d.substr(i, e - i);
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        if (i == 0 && ln.size() >= 3 && (unsigned char)ln[0] == 0xEF && (unsigned char)ln[1] == 0xBB && (unsigned char)ln[2] == 0xBF) ln = ln.substr(3);
        std::string t = trimStr(ln);
        if (!t.empty() && t[0] != '#' && t[0] != '%') lines.push_back(ln);
        i = e + 1;
      }
    }
    if (lines.empty()) throw Error{"csv file '" + name + "' is empty", line};
    char delim = ',';
    {
      size_t nc = std::count(lines[0].begin(), lines[0].end(), ','), ns = std::count(lines[0].begin(), lines[0].end(), ';'),
             nt = std::count(lines[0].begin(), lines[0].end(), '\t');
      if (nt > nc && nt >= ns) delim = '\t';
      else if (ns > nc) delim = ';';
      else if (nc == 0 && nt == 0 && ns == 0) delim = ' ';
    }
    auto split = [&](const std::string& ln) {
      std::vector<std::string> f;
      std::string cur;
      bool q = false;
      for (size_t i = 0; i < ln.size(); i++) {
        char ch = ln[i];
        if (ch == '"') q = !q;
        else if (!q && (ch == delim || (delim == ' ' && (ch == '\t')))) {
          if (delim == ' ' && cur.empty()) continue;
          f.push_back(trimStr(cur));
          cur.clear();
        } else cur += ch;
      }
      if (!(delim == ' ' && cur.empty())) f.push_back(trimStr(cur));
      return f;
    };
    std::vector<std::string> first = split(lines[0]);
    bool header = false;
    for (const std::string& f : first) if (!f.empty() && !isNumText(f)) header = true;
    size_t start = 0;
    if (header) { tb->head = first; start = 1; }
    for (size_t i = start; i < lines.size(); i++) {
      tb->rows.push_back(split(lines[i]));
      if (tb->rows.size() > 20000000) throw Error{"csv file is too large", line};
    }
    csvCache_[name] = tb;
    return tb;
  }
  size_t csvColumn(const CsvTable& tb, const Tok& spec, const std::string& file, int line, bool isIdx, double idx, const std::string& cname) {
    (void)spec;
    if (isIdx) {
      long i = (long)idx;
      size_t ncol = tb.head.empty() ? (tb.rows.empty() ? 0 : tb.rows[0].size()) : tb.head.size();
      if (i < 0 || (size_t)i >= ncol) throw Error{"csv file '" + file + "' has " + std::to_string(ncol) + " column(s); column " + std::to_string(i) + " does not exist (counting from 0)", line};
      return (size_t)i;
    }
    for (size_t i = 0; i < tb.head.size(); i++) if (tb.head[i] == cname) return i;
    std::string cols;
    for (size_t i = 0; i < tb.head.size(); i++) cols += (i ? ", " : "") + tb.head[i];
    if (tb.head.empty()) throw Error{"csv file '" + file + "' has no header line: use a column number like csv(\"" + file + "\", 0)", line};
    throw Error{"csv file '" + file + "' has no column '" + cname + "' (columns: " + cols + ")", line};
  }
  // csv("file", col [, col [, col]]) / csvs("file", col): parsed when the program is read, the data is constant
  std::shared_ptr<ArrSpec> parseCsvCall(bool text) {
    int line = pk().line;
    p += 2;  // name and '('
    depth++;
    if (pk().t != T_STR) perr("csv needs the file name in quotes, like csv(\"data.csv\", \"x\")");
    std::string file = pk().s;
    p++;
    std::shared_ptr<CsvTable> tb = loadCsv(file, line);
    auto sp = std::make_shared<ArrSpec>();
    sp->kind = 5;
    std::vector<size_t> cols;
    while (isP(',')) {
      p++;
      if (pk().t == T_STR) { cols.push_back(csvColumn(*tb, pk(), file, line, false, 0, pk().s)); p++; }
      else if (pk().t == T_NUM) { cols.push_back(csvColumn(*tb, pk(), file, line, true, pk().v, "")); p++; }
      else perr("expected a column name in quotes or a column number");
    }
    depth--;
    need(')');
    if (cols.empty()) cols.push_back(0);
    if (text) {
      if (cols.size() != 1) throw Error{"csvs reads one column", line};
      for (const auto& r : tb->rows) sp->strs.push_back(cols[0] < r.size() ? r[cols[0]] : std::string());
      sp->arity = 0;
      return sp;
    }
    if (cols.size() > 3) throw Error{"csv(...) reads at most 3 columns", line};
    sp->arity = (int)cols.size();
    for (const auto& r : tb->rows) {
      for (size_t c : cols) {
        double v = NAN;
        if (c < r.size()) isNumText(r[c], &v);
        sp->csv.push_back(v);
      }
    }
    return sp;
  }

  // ------------------------------------------------------- let / assignment
  void parseLet(Stmt& s) {
    std::string name = ident();
    need('=');
    if (pk().t == T_STR) {
      s.k = SK_LETSTR;
      s.tmpl = parseTemplate(pk().s, pk().line);
      p++;
      s.slot = declareStr(name);
      return;
    }
    if (pk().t == T_ID && pk1().t != T_PUNCT) {  // let t = s   (copy of a text value)
      auto it = syms_.find(pk().s);
      if (it != syms_.end() && it->second.kind == 2 && (pk1().t == T_NL || pk1().t == T_END)) {
        s.k = SK_LETSTR;
        TPart pt;
        pt.strKind = 1; pt.strSlot = it->second.slot;
        s.tmpl.parts.push_back(pt);
        p++;
        s.slot = declareStr(name);
        return;
      }
    }
    if (isP('[') && pk1().t == T_STR) {
      s.k = SK_LETSTRARR;
      p++;
      depth++;
      while (!isP(']')) {
        if (pk().t != T_STR) perr("a text list holds only \"strings\"");
        s.tmpls.push_back(parseTemplate(pk().s, pk().line));
        p++;
        if (isP(',')) p++;
        else if (!isP(']')) perr("expected ',' or ']' in the list");
      }
      depth--;
      need(']');
      s.arr = declareStrArr(name);
      return;
    }
    if (isId("csvs") && pk1().t == T_PUNCT && pk1().c == '(') {
      s.k = SK_LETSTRARR;
      s.spec = parseCsvCall(true);
      s.arr = declareStrArr(name);
      return;
    }
    auto spec = tryParseArray();
    if (spec) {
      s.k = SK_LETARR;
      s.spec = spec;
      s.arr = declareArrDim(name, spec->arity, spec->dim, s.line);
    } else {
      s.k = SK_LET;
      s.num.push_back(exprWhole());
      s.slot = declareNum(name);
    }
  }

  // ------------------------------------------------------- procedures
  struct ArgVal {
    int kind = 0;
    int dim = 1;
    Code num;
    Template tmpl;
    PtItem pt;
    int ptArity = 2;
    std::shared_ptr<ArrSpec> spec;
    int slot = -1, arity = 1;
  };
  bool atArgStart() const {
    const Tok& t = pk();
    if (t.t == T_STR || t.t == T_NUM) return true;
    if (t.t == T_PUNCT) return t.c == '(' || t.c == '[' || t.c == '-' || t.c == '+' || t.c == '!';
    if (t.t == T_ID) {
      const Tok& n = pk1();
      if (n.t == T_PUNCT && n.c == '=') return false;
      if (atExpr()) return true;
      auto it = syms_.find(t.s);
      return it != syms_.end();
    }
    return false;
  }
  ArgVal parseArg() {
    ArgVal a;
    int line = pk().line;
    if (pk().t == T_STR) {
      a.kind = AG_TEXT;
      a.tmpl = parseTemplate(pk().s, line);
      p++;
      return a;
    }
    if (pk().t == T_ID) {
      auto it = syms_.find(pk().s);
      if (it != syms_.end()) {
        const Tok& n = pk1();
        bool dotted = n.t == T_PUNCT && (n.c == '.' || n.c == '[');
        if (it->second.kind == 2) {
          a.kind = AG_TEXT;
          TPart pt;
          pt.strKind = 1; pt.strSlot = it->second.slot;
          a.tmpl.parts.push_back(pt);
          p++;
          return a;
        }
        if (it->second.kind == 3 && !dotted) { a.kind = AG_ALIAS_STRARR; a.slot = it->second.slot; p++; return a; }
        if (it->second.kind == 4 && !dotted) { a.kind = AG_ALIAS_NODE; a.slot = it->second.slot; p++; return a; }
        if (it->second.kind == 4 && atPt()) { a.kind = AG_POINT; a.pt = parsePt(); return a; }
        if (it->second.arr && !dotted) { a.kind = AG_ALIAS_ARR; a.slot = it->second.slot; a.arity = it->second.arity; a.dim = it->second.dim; p++; return a; }
        if (it->second.arr && it->second.arity >= 2 && dotted && n.c == '[') {
          // pts[i] is a point, pts[i].x a number
          size_t save = p;
          PtItem pi = parsePt();
          if (!(isP('.'))) { a.kind = AG_POINT; a.pt = pi; a.ptArity = pi.arity; return a; }
          p = save;
        }
      }
    }
    if (isP('[')) {
      a.kind = AG_ARRAY;
      a.spec = parseArrayLit();
      a.arity = a.spec->arity;
      return a;
    }
    if ((isP('(') && parenHasComma()) || (isP('+') && pk1().t == T_PUNCT && pk1().c == '(')) {
      a.kind = AG_POINT;
      a.pt = parsePt();
      a.ptArity = a.pt.kind == 4 ? 3 : 2;
      return a;
    }
    a.kind = AG_NUM;
    a.num = expr();
    return a;
  }
  void parseProcDef() {
    ProcDef pd;
    int line = pk().line;
    pd.name = ident();
    if (isBuiltinFn(pd.name) || isCommand(pd.name) || funcIdx_.count(pd.name)) throw Error{"cannot define procedure '" + pd.name + "'", line};
    need('(');
    while (!isP(')')) {
      if (pd.params.size() >= 16) perr("a procedure takes at most 16 parameters");
      std::string pn = ident();
      for (const std::string& q : pd.params) if (q == pn) perr("parameter '" + pn + "' is listed twice");
      pd.params.push_back(pn);
      if (isP('=')) {
        p++;
        size_t b = p;
        int d = 0;
        while (!(d == 0 && (isP(',') || isP(')')))) {
          if (pk().t == T_NL || pk().t == T_END) perr("missing ')' in the procedure header");
          if (isP('(') || isP('[')) d++;
          else if (isP(')') || isP(']')) d--;
          p++;
        }
        pd.defaults.push_back({b, p});
      } else pd.defaults.push_back({0, 0});
      if (isP(',')) p++;
      else if (!isP(')')) perr("expected ',' or ')' in the procedure header");
    }
    need(')');
    skipNL();
    if (!isP('{')) perr("expected '{' after the procedure header");
    size_t open = p, q = p + 1;
    int d = 1;
    while (q < T->size()) {
      const Tok& t = (*T)[q];
      if (t.t == T_END) break;
      if (t.t == T_PUNCT && t.c == '{') d++;
      else if (t.t == T_PUNCT && t.c == '}') { if (--d == 0) break; }
      q++;
    }
    if (d != 0) throw Error{"missing '}' at the end of procedure '" + pd.name + "'", (*T)[open].line};
    pd.toks = curToks_;
    pd.bodyBegin = open + 1;
    pd.bodyEnd = q;
    p = q + 1;
    procs_[pd.name] = std::move(pd);
  }
  // bind a parameter name to a fresh slot (or an alias) and emit the statement that fills it
  void bindArg(const std::string& pname, const ArgVal& a, std::vector<Scope>& scs, std::vector<Stmt>& pre, int line, ParamDesc& pd) {
    scs.emplace_back();
    Scope& sc = scs.back();
    Stmt st;
    st.line = line;
    pd.kind = a.kind;
    switch (a.kind) {
      case AG_NUM: {
        st.k = SK_LET;
        st.slot = pushVar(pname, sc);
        pd.slot = st.slot;
        st.num.push_back(a.num);
        pre.push_back(std::move(st));
        break;
      }
      case AG_TEXT: {
        st.k = SK_LETSTR;
        st.tmpl = a.tmpl;
        sc.name = pname;
        auto it = syms_.find(pname);
        sc.had = it != syms_.end();
        if (sc.had) sc.old = it->second;
        st.slot = nstrs_++;
        pd.slot = st.slot;
        syms_[pname] = Sym{false, st.slot, 1, 2};
        pre.push_back(std::move(st));
        break;
      }
      case AG_POINT: {
        st.k = SK_LETPT;
        st.pts.push_back(a.pt);
        pd.arity = a.pt.kind == 4 ? 3 : (a.pt.kind == 2 ? a.pt.arity : 2);
        st.arr = pushArrAlias(pname, pd.arity, sc);
        pd.slot = st.arr;
        pre.push_back(std::move(st));
        break;
      }
      case AG_ARRAY: {
        st.k = SK_LETARR;
        st.spec = a.spec;
        pd.arity = a.arity;
        pd.dim = a.spec ? a.spec->dim : 1;
        st.arr = pushArrAlias(pname, a.arity, sc);
        syms_[pname].dim = pd.dim;
        pd.slot = st.arr;
        pre.push_back(std::move(st));
        break;
      }
      default: {  // aliases share the caller's storage
        sc.name = pname;
        auto it = syms_.find(pname);
        sc.had = it != syms_.end();
        if (sc.had) sc.old = it->second;
        pd.slot = a.slot; pd.arity = a.arity; pd.dim = a.dim;
        if (a.kind == AG_ALIAS_ARR) syms_[pname] = Sym{true, a.slot, a.arity, 0, a.dim};
        else if (a.kind == AG_ALIAS_STRARR) syms_[pname] = Sym{false, a.slot, 1, 3};
        else syms_[pname] = Sym{false, a.slot, 1, 4};
        break;
      }
    }
  }
  // the arguments of a call: parenthesised "f(a, b)" or bare "f a b", missing ones filled from the defaults
  void parseCallArgs(const std::string& name, ProcDef* pd, std::vector<ArgVal>& args, int line) {
    size_t np = pd->params.size();
    bool paren = isP('(') && !pk().sp;
    if (paren) {
      p++;
      depth++;
      while (!isP(')')) {
        if (args.size() >= np) perr("'" + name + "' takes " + std::to_string(np) + " argument(s)");
        args.push_back(parseArg());
        if (isP(',')) p++;
        else if (!isP(')')) perr("expected ',' or ')' after the argument");
      }
      depth--;
      need(')');
    } else {
      while (args.size() < np && atArgStart()) {
        args.push_back(parseArg());
        if (isP(',')) p++;
      }
    }
    for (size_t i = args.size(); i < np; i++) {
      if (pd->defaults[i].first == pd->defaults[i].second)
        throw Error{"'" + name + "' needs " + std::to_string(np) + " argument(s) but got " + std::to_string(args.size()) + " (missing '" + pd->params[i] + "')", line};
      const std::vector<Tok>* sv = T;
      size_t sp_ = p;
      std::shared_ptr<std::vector<Tok>> sc_ = curToks_;
      T = pd->toks.get();
      curToks_ = pd->toks;
      p = pd->defaults[i].first;
      args.push_back(parseArg());
      T = sv; p = sp_; curToks_ = sc_;
    }
  }
  // Expands one call: binds the parameters and parses the body into `body` (macro expansion).
  // The instance remembers its frame so that it can also be run as a real call (recursion, return values).
  int expandInstance(const std::string& name, ProcDef* pd, std::vector<ArgVal>& args, int line, std::vector<Stmt>& pre, std::vector<Stmt>& body) {
    if (expandDepth_ >= 24) throw Error{"procedures are nested too deeply", line};
    size_t np = pd->params.size();
    auto inst = std::make_shared<ProcInst>();
    inst->name = name;
    int id = (int)insts_.size();
    insts_.push_back(inst);
    inst->vLo = nvars_; inst->aLo = narrs_; inst->sLo = nstrs_; inst->tLo = nstrArrs_;
    std::vector<Scope> scs;
    scs.reserve(np);
    inst->params.resize(np);
    for (size_t i = 0; i < np; i++) bindArg(pd->params[i], args[i], scs, pre, line, inst->params[i]);
    const std::vector<Tok>* sv = T;
    size_t sp_ = p;
    std::shared_ptr<std::vector<Tok>> svc = curToks_;
    int sdepth = depth, sedepth = edepth_, snest = nest_, sloop = loopDepth_;
    depth = 0;
    loopDepth_ = 0;
    T = pd->toks.get();
    curToks_ = pd->toks;
    p = pd->bodyBegin;
    size_t endIdx = pd->bodyEnd, mark = created_.size();
    pd->active = true;
    pd->activeInst = id;
    instStack_.push_back(id);
    expandDepth_++;
    auto unwind = [&]() {
      pd->active = false;
      pd->activeInst = -1;
      instStack_.pop_back();
      expandDepth_--;
    };
    try {
      for (;;) {
        skipNL();
        if (p >= endIdx) break;
        if (isP('}')) perr("unexpected '}'");
        parseStmt(body);
        if (++expandedStmts_ > 400000) throw Error{"procedures expand to too many statements", line};
      }
    } catch (...) {
      unwind();
      throw;
    }
    unwind();
    T = sv; p = sp_; curToks_ = svc; depth = sdepth; edepth_ = sedepth; nest_ = snest; loopDepth_ = sloop;
    inst->vHi = nvars_; inst->aHi = narrs_; inst->sHi = nstrs_; inst->tHi = nstrArrs_;
    for (size_t i = scs.size(); i-- > 0;) popVar(scs[i]);
    while (created_.size() > mark) { syms_.erase(created_.back()); created_.pop_back(); }
    return id;
  }
  // statements that evaluate the arguments of a call into temporary slots (the frame is saved afterwards)
  Stmt makeCallStmt(int instId, const std::vector<ArgVal>& args, int line) {
    ProcInst& in = *insts_[(size_t)instId];
    auto cd = std::make_shared<CallData>();
    cd->inst = instId;
    for (size_t i = 0; i < in.params.size(); i++) {
      const ArgVal& a = args[i];
      const ParamDesc& pd = in.params[i];
      Stmt st;
      st.line = line;
      int tmp = -1;
      auto bad = [&](const char* what) {
        throw Error{"call of '" + in.name + "': argument " + std::to_string(i + 1) + " must be " + what, line};
      };
      switch (pd.kind) {
        case AG_NUM:
          if (a.kind != AG_NUM) bad("a number");
          st.k = SK_LET; st.slot = tmp = newVar(); st.num.push_back(a.num);
          break;
        case AG_TEXT:
          if (a.kind != AG_TEXT) bad("text");
          st.k = SK_LETSTR; st.tmpl = a.tmpl; st.slot = tmp = nstrs_++;
          break;
        case AG_POINT: case AG_ARRAY:
          if (a.kind == AG_POINT) {
            int ar = a.pt.kind == 4 ? 3 : (a.pt.kind == 2 ? a.pt.arity : 2);
            if (ar != pd.arity) bad("a point of the same kind as in the first call");
            st.k = SK_LETPT; st.pts.push_back(a.pt); st.arr = tmp = newArr(ar);
          } else if (a.kind == AG_ARRAY) {
            if (a.arity != pd.arity) bad("a list of the same kind as in the first call");
            st.k = SK_LETARR; st.spec = a.spec; st.arr = tmp = newArr(a.arity);
          } else if (a.kind == AG_ALIAS_ARR) {
            if (a.arity != pd.arity) bad("a list of the same kind as in the first call");
            st.k = SK_LETARR;
            st.spec = std::make_shared<ArrSpec>();
            st.spec->kind = 4; st.spec->srcArr = a.slot; st.spec->arity = a.arity; st.spec->dim = a.dim;
            st.arr = tmp = newArr(a.arity);
          } else bad("a point or a list");
          break;
        default:  // aliases: the same storage as in the first call
          if (a.kind != pd.kind || a.slot != pd.slot)
            bad("the same list or node as in the first call (lists and nodes are shared, not copied)");
          break;
      }
      if (tmp >= 0) cd->pre.push_back(std::move(st));
      cd->tmp.push_back(tmp);
    }
    Stmt call;
    call.k = SK_CALL;
    call.line = line;
    call.ext = cd;
    return call;
  }
  void parseProcCall(const std::string& name, std::vector<Stmt>& out, int line) {
    ProcDef* pd = &procs_[name];
    std::vector<ArgVal> args;
    parseCallArgs(name, pd, args, line);
    OptSet opts;
    parseOpts(opts, ~Mask());
    auto wrap = [&](Stmt inner) {
      Stmt blk;
      blk.line = line;
      blk.k = opts.ops.empty() ? SK_BLOCK : SK_WITH;
      blk.opt = std::move(opts);
      blk.body.push_back(std::move(inner));
      out.push_back(std::move(blk));
    };
    if (pd->active) {  // a call from inside the procedure itself: recursion, run with a frame
      insts_[(size_t)pd->activeInst]->recursive = true;
      hasLoops_ = true;
      wrap(makeCallStmt(pd->activeInst, args, line));
      return;
    }
    std::vector<Stmt> pre, body;
    int id = expandInstance(name, pd, args, line, pre, body);
    ProcInst& in = *insts_[(size_t)id];
    if (in.recursive || in.hasReturn) {
      in.body = std::move(body);
      wrap(makeCallStmt(id, args, line));
      return;
    }
    Stmt blk;
    blk.line = line;
    blk.k = opts.ops.empty() ? SK_BLOCK : SK_WITH;
    blk.opt = std::move(opts);
    blk.body = std::move(pre);
    for (Stmt& b : body) blk.body.push_back(std::move(b));
    out.push_back(std::move(blk));
  }
  // f(x, y) inside an expression: numbers and lists in, one number out (the procedure uses "return")
  NP pProcCallExpr(const std::string& name, int line) {
    ProcDef* pd = &procs_[name];
    size_t np = pd->params.size();
    p++;  // '('
    depth++;
    std::vector<ArgVal> args;
    std::vector<NP> nums;
    while (!isP(')')) {
      if (args.size() >= np) perr("'" + name + "' takes " + std::to_string(np) + " argument(s)");
      ArgVal a;
      if (pk().t == T_ID) {
        auto it = syms_.find(pk().s);
        const Tok& n = pk1();
        if (it != syms_.end() && it->second.arr && !(n.t == T_PUNCT && (n.c == '[' || n.c == '.'))) {
          a.kind = AG_ALIAS_ARR; a.slot = it->second.slot; a.arity = it->second.arity; a.dim = it->second.dim;
          p++;
          args.push_back(a);
          if (isP(',')) p++;
          continue;
        }
      }
      a.kind = AG_NUM;
      nums.push_back(pTern());
      args.push_back(a);
      if (isP(',')) p++;
      else if (!isP(')')) perr("expected ',' or ')' after the argument");
    }
    depth--;
    need(')');
    for (size_t i = args.size(); i < np; i++) {
      if (pd->defaults[i].first == pd->defaults[i].second)
        throw Error{"'" + name + "' needs " + std::to_string(np) + " argument(s) but got " + std::to_string(args.size()) + " (missing '" + pd->params[i] + "')", line};
      const std::vector<Tok>* sv = T;
      size_t sp_ = p;
      int sd = depth;
      std::shared_ptr<std::vector<Tok>> sc_ = curToks_;
      T = pd->toks.get();
      curToks_ = pd->toks;
      p = pd->defaults[i].first;
      depth = 1;
      ArgVal a;
      a.kind = AG_NUM;
      nums.push_back(pTern());
      args.push_back(a);
      T = sv; p = sp_; curToks_ = sc_; depth = sd;
    }
    int id;
    if (pd->active) {
      id = pd->activeInst;
      insts_[(size_t)id]->recursive = true;
      hasLoops_ = true;
    } else {
      std::vector<Stmt> pre, body;
      id = expandInstance(name, pd, args, line, pre, body);
      insts_[(size_t)id]->body = std::move(body);
      if (!insts_[(size_t)id]->hasReturn) throw Error{"'" + name + "' does not return a value: add a 'return' statement", line};
    }
    const ProcInst& in = *insts_[(size_t)id];
    for (size_t i = 0; i < np; i++) {
      const ParamDesc& d = in.params[i];
      if (d.kind == AG_NUM) { if (args[i].kind != AG_NUM) throw Error{"argument " + std::to_string(i + 1) + " of '" + name + "' must be a number", line}; }
      else if (d.kind == AG_ALIAS_ARR) { if (args[i].kind != AG_ALIAS_ARR || args[i].slot != d.slot) throw Error{"argument " + std::to_string(i + 1) + " of '" + name + "' must be the same list as in the first call", line}; }
      else throw Error{"'" + name + "' takes a point, text or node, so call it as a statement; in an expression it takes numbers and lists", line};
    }
    int nn = (int)nums.size();  // read before the vector is moved (argument evaluation order is unspecified)
    return mkN(O_CALLP, id, nn, std::move(nums), false);
  }

  // ------------------------------------------------------- include
  void parseInclude(std::vector<Stmt>& out, int line) {
    if (pk().t != T_STR) perr("include needs a file name in quotes, like include \"style.fd\"");
    std::string name = pk().s;
    p++;
    for (const std::string& f : includeStack_) if (f == name) throw Error{"'" + name + "' includes itself", line};
    if (includeStack_.size() >= 16) throw Error{"includes are nested too deeply", line};
    const std::string& text = getFile(name, line);
    if (fileNames_.size() >= 2000) throw Error{"too many included files", line};
    int fid = (int)fileNames_.size();
    fileNames_.push_back(name);
    auto toks = std::make_shared<std::vector<Tok>>(lex(text, (fid << FILE_SHIFT) + 1));
    pool_.push_back(toks);
    const std::vector<Tok>* sv = T;
    size_t sp_ = p;
    std::shared_ptr<std::vector<Tok>> svc = curToks_;
    int sdepth = depth;
    depth = 0;
    T = toks.get();
    curToks_ = toks;
    p = 0;
    includeStack_.push_back(name);
    for (;;) {
      skipNL();
      if (pk().t == T_END) break;
      if (isP('}')) perr("unexpected '}'");
      parseStmt(out);
    }
    includeStack_.pop_back();
    T = sv; p = sp_; curToks_ = svc; depth = sdepth;
  }

  // ------------------------------------------------------- statements
  // Returns true when the command was handled here (statement fully parsed and stored).
  bool parseLangStmt(const std::string& cmd, Stmt& s, std::vector<Stmt>& out) {
    if (cmd == "include") {
      parseInclude(out, s.line);
      endStmt();
      return true;
    }
    if (cmd == "proc") {
      parseProcDef();
      endStmt();
      return true;
    }
    if (cmd == "default") {
      std::string name = pk().t == T_ID ? pk().s : "";
      if (name.empty()) perr("default needs a name, like: default n = 5");
      Stmt tmp;
      tmp.line = s.line;
      bool ext = extNames_.count(name) > 0;
      parseLet(tmp);
      if (!ext) { endStmt(); out.push_back(std::move(tmp)); return true; }
      endStmt();
      return true;
    }
    if (cmd == "print") {
      s.k = SK_PRINT;
      if (pk().t != T_STR) perr("print needs a \"string\", like: print \"a = #{a}\"");
      s.tmpl = parseTemplate(pk().s, pk().line);
      p++;
      endStmt();
      out.push_back(std::move(s));
      return true;
    }
    if (cmd == "while") {
      s.k = SK_WHILE;
      hasLoops_ = true;
      s.cond = exprWhole();
      loopDepth_++;
      parseBody(s.body);
      loopDepth_--;
      endStmt();
      out.push_back(std::move(s));
      return true;
    }
    if (cmd == "graph") {
      parseGraph(out, s.line);
      return true;
    }
    if (cmd == "return") {
      if (instStack_.empty()) throw Error{"'return' can only be used inside a proc", s.line};
      insts_[(size_t)instStack_.back()]->hasReturn = true;
      s.k = SK_RETURN;
      if (!atEnd()) s.num.push_back(exprWhole());
      endStmt();
      out.push_back(std::move(s));
      return true;
    }
    if (cmd == "seed") {
      s.k = SK_SEED;
      s.num.push_back(exprWhole());
      endStmt();
      out.push_back(std::move(s));
      return true;
    }
    if (cmd == "break" || cmd == "continue") {
      if (loopDepth_ == 0) throw Error{"'" + cmd + "' can only be used inside a loop", s.line};
      s.k = cmd == "break" ? SK_BREAK : SK_CONTINUE;
      endStmt();
      out.push_back(std::move(s));
      return true;
    }
    return false;
  }

  // ------------------------------------------------------- execution
  void execLang(const Stmt& s) {
    switch (s.k) {
      case SK_LETSTR: strs_[(size_t)s.slot] = evalTemplate(s.tmpl); break;
      case SK_LETSTRARR: {
        std::vector<std::string> v;
        if (s.spec) v = s.spec->strs;
        else for (const Template& t : s.tmpls) v.push_back(evalTemplate(t));
        strArrs_[(size_t)s.arr] = std::move(v);
        break;
      }
      case SK_LETPT: {
        const PtItem& it = s.pts[0];
        Arr& A = arrs_[(size_t)s.arr];
        if (A.arity >= 3) {
          double v3[3] = {0, 0, 0};
          if (it.kind == 4) { v3[0] = eval(it.a); v3[1] = eval(it.b); v3[2] = eval(it.c); }
          else if (it.kind == 2) {
            const Arr& B = arrs_[(size_t)it.arr];
            size_t i = it.hasIdx ? arrIndex(B, eval(it.idx)) : 0;
            if (B.d.size() >= (i + 1) * (size_t)B.arity)
              for (size_t q = 0; q < 3 && q < (size_t)B.arity; q++) v3[q] = B.d[i * (size_t)B.arity + q];
          } else { evalPts(s.pts, pts_); if (!pts_.empty()) { v3[0] = pts_[0].x; v3[1] = pts_[0].y; } }
          A.d.assign(v3, v3 + 3);
        } else {
          evalPts(s.pts, pts_);
          A.d.clear();
          if (!pts_.empty()) { A.d.push_back(pts_[0].x); A.d.push_back(pts_[0].y); }
        }
        break;
      }
      case SK_PRINT: {
        std::string m = evalTemplate(s.tmpl);
        if (analysis_) break;
        if (printCount_ < 1000) { print_ += m; print_ += '\n'; }
        else if (printCount_ == 1000) print_ += "(further print output suppressed)\n";
        printCount_++;
        break;
      }
      case SK_WHILE: {
        long long guard = 0;
        while (truthy(eval(s.cond))) {
          if (++guard > 50000000LL) rerr("while loop ran too long");
          tickWork(1);
          execBody(s.body);
          if (ctl_ == 3) break;
          if (ctl_ == 1) { ctl_ = 0; break; }
          if (ctl_ == 2) ctl_ = 0;
        }
        break;
      }
      case SK_SEED: {
        double v = eval(s.num[0]);
        rng_ = (uint32_t)(long long)std::fmod(std::fabs(fin(v) ? v : 0), 4e9) * 2654435761u + 1u;
        break;
      }
      case SK_BREAK: ctl_ = 1; break;
      case SK_CONTINUE: ctl_ = 2; break;
      case SK_BLOCK: execBody(s.body); break;
      default: break;
    }
  }
