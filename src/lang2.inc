// lang2.inc - real procedure calls (recursion, return values), element assignment, push,
// matrices and array functions. Included inside class Engine (see tikzpp.cpp).
//
//   proc fact(n) { if n <= 1 { return 1 }   return n * fact(n - 1) }       recursion + values
//   let M = [[1,2],[3,4]]     M[i][j]     M[0][1] = 5     let T = transpose(M)
//   let G = [[i*j for j in 0..3] for i in 0..3]     [f(i,j) for i in 0..n for j in 0..m]
//   push list value           list[i] = v

  // ---------------------------------------------------------- run-time calls
  size_t matIdx(double iv, size_t n, const char* what) const {
    if (!fin(iv)) rerr(std::string(what) + " index is not a number");
    long i = safeLong(std::floor(iv + 0.5), -1000000000L, 1000000000L), shown = i;
    if (i < 0) i += (long)n;
    if (i < 0 || (size_t)i >= n)
      rerr(std::string(what) + " index " + std::to_string(shown) + " is out of range (there are " + std::to_string(n) + ")");
    return (size_t)i;
  }
  double runInst(ProcInst& in, std::vector<BoundVal>& pack) {
    char probe = 0;
    if (stackBase_) {
      long long used = (long long)(stackBase_ - &probe);
      if (used < 0) used = -used;
      if ((size_t)used > g_stackBudget) rerr("recursion is nested too deeply (procedure '" + in.name + "')");
    }
    if (++procDepth_ > 20000) rerr("procedures are nested too deeply (limit: 20000 calls)");
    tickWork(8);
    // save the frame (every slot that belongs to this procedure body), then bind the parameters
    std::vector<double> sv(vars_.begin() + in.vLo, vars_.begin() + in.vHi);
    std::vector<Arr> sa;
    sa.reserve((size_t)(in.aHi - in.aLo));
    for (int i = in.aLo; i < in.aHi; i++) { sa.push_back(std::move(arrs_[(size_t)i])); arrs_[(size_t)i].arity = sa.back().arity; arrs_[(size_t)i].cols = 0; }
    std::vector<std::string> ss;
    ss.reserve((size_t)(in.sHi - in.sLo));
    for (int i = in.sLo; i < in.sHi; i++) ss.push_back(std::move(strs_[(size_t)i]));
    std::vector<std::vector<std::string>> st;
    st.reserve((size_t)(in.tHi - in.tLo));
    for (int i = in.tLo; i < in.tHi; i++) st.push_back(std::move(strArrs_[(size_t)i]));
    for (size_t i = 0; i < in.params.size(); i++) {
      const ParamDesc& pd = in.params[i];
      BoundVal& bv = pack[i];
      if (pd.kind == AG_NUM) vars_[(size_t)pd.slot] = bv.n;
      else if (pd.kind == AG_TEXT) strs_[(size_t)pd.slot] = std::move(bv.s);
      else if (pd.kind == AG_POINT || pd.kind == AG_ARRAY) { arrs_[(size_t)pd.slot].d = std::move(bv.a); arrs_[(size_t)pd.slot].cols = bv.cols; }
    }
    int savedNest = runNest_, savedCtl = ctl_;
    runNest_ = 0;
    ctl_ = 0;
    retVal_ = 0;
    for (const Stmt& c : in.body) { exec(c); if (ctl_) break; }
    double r = retVal_;
    ctl_ = savedCtl;
    runNest_ = savedNest;
    std::copy(sv.begin(), sv.end(), vars_.begin() + in.vLo);
    for (int i = in.aLo; i < in.aHi; i++) arrs_[(size_t)i] = std::move(sa[(size_t)(i - in.aLo)]);
    for (int i = in.sLo; i < in.sHi; i++) strs_[(size_t)i] = std::move(ss[(size_t)(i - in.sLo)]);
    for (int i = in.tLo; i < in.tHi; i++) strArrs_[(size_t)i] = std::move(st[(size_t)(i - in.tLo)]);
    procDepth_--;
    return r;
  }
  void execCall(const Stmt& s) {
    const CallData& cd = *static_cast<const CallData*>(s.ext.get());
    ProcInst& in = *insts_[(size_t)cd.inst];
    std::vector<BoundVal> pack(in.params.size());
    for (const Stmt& st : cd.pre) exec(st);  // the arguments land in temporary slots, so f(n-1, n) sees the old n
    for (size_t i = 0; i < in.params.size(); i++) {
      int t = cd.tmp[i];
      if (t < 0) continue;
      switch (in.params[i].kind) {
        case AG_NUM: pack[i].n = vars_[(size_t)t]; break;
        case AG_TEXT: pack[i].s = strs_[(size_t)t]; break;
        default: pack[i].a = arrs_[(size_t)t].d; pack[i].cols = arrs_[(size_t)t].cols; break;
      }
    }
    runInst(in, pack);
  }
  double callValueProc(int id, const double* nums, int n) {
    ProcInst& in = *insts_[(size_t)id];
    std::vector<BoundVal> pack(in.params.size());
    int k = 0;
    for (size_t i = 0; i < in.params.size(); i++) if (in.params[i].kind == AG_NUM && k < n) pack[i].n = nums[k++];
    return runInst(in, pack);
  }

  // ---------------------------------------------------------- element assignment, push
  void parsePointComps(Stmt& s, int arity) {
    if (!(isP('(') && parenHasComma())) perr("expected a point like (x, y)");
    p++; depth++;
    s.num.push_back(expr());
    need(',');
    s.num.push_back(expr());
    int ar = 2;
    if (isP(',')) { p++; s.num.push_back(expr()); ar = 3; }
    depth--;
    need(')');
    if (ar != arity) perr(arity == 3 ? "this list holds 3D points: use (x, y, z)" : "this list holds 2D points: use (x, y)");
  }
  void parseElemAssign(Stmt& s, const Sym& sy, const std::string& name) {
    s.k = SK_SETELEM;
    s.arr = sy.slot;
    s.slot = -1;
    need('[');
    depth++;
    s.num.push_back(expr());
    depth--;
    need(']');
    if (sy.dim == 2) {
      need('[');
      depth++;
      s.num.push_back(expr());
      depth--;
      need(']');
    } else s.num.push_back(constCode(0));
    bool whole = false;
    if (isP('.')) {
      p++;
      s.slot = fieldOf();
      if (sy.dim == 2 || sy.arity == 1) throw Error{"'" + name + "' holds numbers, not points", s.line};
      if (s.slot >= sy.arity) throw Error{"'" + name + "' holds 2D points: there is no .z", s.line};
    } else if (sy.dim == 1 && sy.arity >= 2) whole = true;
    char op = '=';
    if ((isP('+') || isP('-') || isP('*') || isP('/')) && pk1().t == T_PUNCT && pk1().c == '=') { op = pk().c; p += 2; }
    else need('=');
    if (whole) {
      if (op != '=') perr("a whole point is assigned with '=' only");
      parsePointComps(s, sy.arity);
    } else s.num.push_back(exprWhole());
    s.name = std::string(1, sy.dim == 2 ? 'm' : (whole ? 'p' : 'v')) + op;
  }
  void execSetElem(const Stmt& s) {
    char kind = s.name[0], op = s.name[1];
    double iv = eval(s.num[0]), jv = eval(s.num[1]);
    double val[3] = {0, 0, 0};
    size_t nv = s.num.size() - 2;
    for (size_t q = 0; q < nv && q < 3; q++) val[q] = eval(s.num[2 + q]);
    Arr& A = arrs_[(size_t)s.arr];
    size_t ar = (size_t)A.arity;
    auto combine = [&](double old, double v) {
      switch (op) { case '+': return old + v; case '-': return old - v; case '*': return old * v; case '/': return old / v; default: return v; }
    };
    if (kind == 'm') {
      if (A.cols <= 0) rerr("the matrix is empty");
      size_t rows = A.d.size() / (size_t)A.cols;
      size_t i = matIdx(iv, rows, "row"), j = matIdx(jv, (size_t)A.cols, "column");
      double& ref = A.d[i * (size_t)A.cols + j];
      ref = combine(ref, val[0]);
      return;
    }
    size_t n = arrLen(A);
    bool append = fin(iv) && std::floor(iv + 0.5) == (double)n && op == '=';
    if (append) {
      if (n >= 20000000) rerr("array is too large");
      A.d.resize(A.d.size() + ar, 0.0);
    }
    size_t i = append ? n : arrIndex(A, iv);
    if (kind == 'p') { for (size_t q = 0; q < ar; q++) A.d[i * ar + q] = val[q]; return; }
    double& ref = A.d[i * ar + (size_t)(s.slot >= 0 ? s.slot : 0)];
    ref = combine(ref, val[0]);
  }
  void parsePush(Stmt& s) {
    s.k = SK_PUSH;
    std::string name = ident();
    auto it = syms_.find(name);
    if (it == syms_.end() || !it->second.arr) throw Error{"'" + name + "' is not a list (push adds a value to a list)", s.line};
    if (it->second.dim == 2) throw Error{"'" + name + "' is a matrix: build a new one instead of pushing", s.line};
    s.arr = it->second.slot;
    if (it->second.arity == 1) s.num.push_back(exprWhole());
    else parsePointComps(s, it->second.arity);
  }
  void execPush(const Stmt& s) {
    double v[3] = {0, 0, 0};
    for (size_t q = 0; q < s.num.size() && q < 3; q++) v[q] = eval(s.num[q]);
    Arr& A = arrs_[(size_t)s.arr];
    if (arrLen(A) >= 20000000) rerr("array is too large");
    for (size_t q = 0; q < (size_t)A.arity; q++) A.d.push_back(v[q]);
  }
  void execLang2(const Stmt& s) {
    switch (s.k) {
      case SK_CALL: execCall(s); break;
      case SK_RETURN: retVal_ = s.num.empty() ? 0 : eval(s.num[0]); ctl_ = 3; break;
      case SK_SETELEM: execSetElem(s); break;
      case SK_PUSH: execPush(s); break;
      default: break;
    }
  }

  // ---------------------------------------------------------- nested comprehension loops
  long long compCnt_ = 0;
  template <class F> void runLoops(const ArrSpec& s, size_t k, F& f) {
    if (k == s.loops.size()) {
      if ((++compCnt_ & 1023) == 0) tickWork(128);
      f();
      return;
    }
    const Loop& L = s.loops[k];
    if (L.srcArr >= 0) {
      std::vector<double> src = arrs_[(size_t)L.srcArr].d;
      size_t ar = (size_t)L.srcArity, n = src.size() / ar;
      for (size_t i = 0; i < n; i++) {
        if (L.srcArity == 1) vars_[(size_t)L.var] = src[i];
        else {
          Arr& al = arrs_[(size_t)L.var];
          al.d.resize(ar);
          for (size_t q = 0; q < ar; q++) al.d[q] = src[ar * i + q];
        }
        runLoops(s, k + 1, f);
      }
      return;
    }
    double a = eval(L.from), b = eval(L.to), st = L.hasStep ? eval(L.step) : 1;
    if (!fin(a) || !fin(b) || !fin(st) || st == 0) rerr("bad range in the comprehension");
    double nn = std::floor((b - a) / st + 1e-9) + 1;
    if (nn < 1) return;
    if (nn > 2e7) rerr("array is too large");
    long n = (long)nn;
    for (long q = 0; q < n; q++) { vars_[(size_t)L.var] = a + (double)q * st; runLoops(s, k + 1, f); }
  }

  // ---------------------------------------------------------- matrices
  enum { AF_TRANSPOSE, AF_MATMUL, AF_INVERSE, AF_SOLVE, AF_ZEROS, AF_ONES, AF_IDENT, AF_ROW, AF_COL, AF_FLATTEN, AF_RESHAPE,
         AF_CONCAT, AF_REVERSE, AF_SORT, AF_CUMSUM, AF_DIFF };
  struct AFDef { const char* name; int id; const char* sig; int dim; };
  static const AFDef* afFind(const std::string& n) {
    static const AFDef T_[] = {
        {"transpose", AF_TRANSPOSE, "A", 2}, {"matmul", AF_MATMUL, "AA", 2}, {"inverse", AF_INVERSE, "A", 2},
        {"solve", AF_SOLVE, "AA", 1}, {"zeros", AF_ZEROS, "nn", 2}, {"ones", AF_ONES, "nn", 2}, {"identity", AF_IDENT, "n", 2},
        {"row", AF_ROW, "An", 1}, {"col", AF_COL, "An", 1}, {"flatten", AF_FLATTEN, "A", 1}, {"reshape", AF_RESHAPE, "Ann", 2},
        {"concat", AF_CONCAT, "AA", 1}, {"reverse", AF_REVERSE, "A", 1}, {"sort", AF_SORT, "A", 1}, {"cumsum", AF_CUMSUM, "A", 1},
        {"diff", AF_DIFF, "A", 1}};
    for (const AFDef& d : T_) if (n == d.name) return &d;
    return nullptr;
  }
  std::shared_ptr<ArrSpec> tryParseArrayFn() {
    const AFDef* f = afFind(pk().s);
    if (!f) return nullptr;
    std::string name = pk().s;
    int line = pk().line;
    p += 2;
    depth++;
    auto sp = std::make_shared<ArrSpec>();
    sp->kind = 7;
    sp->fn = f->id;
    sp->dim = f->dim;
    int dims[2] = {1, 1}, ai = 0;
    for (const char* c = f->sig; *c; c++) {
      if (c != f->sig) need(',');
      if (*c == 'A') {
        auto it = pk().t == T_ID ? syms_.find(pk().s) : syms_.end();
        if (it == syms_.end() || !it->second.arr || it->second.arity != 1)
          throw Error{"'" + name + "' needs the name of a list of numbers or a matrix", line};
        sp->fnArr.push_back(it->second.slot);
        if (ai < 2) dims[ai++] = it->second.dim;
        p++;
      } else sp->fnNum.push_back(expr());
    }
    depth--;
    need(')');
    if (f->id == AF_MATMUL) sp->dim = dims[1] == 2 ? 2 : 1;
    if (f->id == AF_RESHAPE || f->id == AF_ZEROS || f->id == AF_ONES || f->id == AF_IDENT) sp->dim = 2;
    return sp;
  }
  void shapeOf(const Arr& A, size_t& r, size_t& c) const {
    if (A.cols > 0) { c = (size_t)A.cols; r = A.d.size() / c; }
    else { r = A.d.size(); c = 1; }
  }
  static bool luDecompose(std::vector<double>& a, size_t n, std::vector<size_t>& perm, int& sign) {
    perm.resize(n);
    for (size_t i = 0; i < n; i++) perm[i] = i;
    sign = 1;
    for (size_t k = 0; k < n; k++) {
      size_t piv = k;
      double best = std::fabs(a[k * n + k]);
      for (size_t i = k + 1; i < n; i++) if (std::fabs(a[i * n + k]) > best) { best = std::fabs(a[i * n + k]); piv = i; }
      if (best < 1e-300) return false;
      if (piv != k) {
        for (size_t j = 0; j < n; j++) std::swap(a[k * n + j], a[piv * n + j]);
        std::swap(perm[k], perm[piv]);
        sign = -sign;
      }
      for (size_t i = k + 1; i < n; i++) {
        double f = a[i * n + k] / a[k * n + k];
        a[i * n + k] = f;
        for (size_t j = k + 1; j < n; j++) a[i * n + j] -= f * a[k * n + j];
      }
    }
    return true;
  }
  double matDet(const Arr& A) const {
    size_t r, c;
    shapeOf(A, r, c);
    if (r != c || r == 0) rerr("det needs a square matrix");
    std::vector<double> a = A.d;
    std::vector<size_t> perm;
    int sign;
    if (!luDecompose(a, r, perm, sign)) return 0;
    double d = sign;
    for (size_t i = 0; i < r; i++) d *= a[i * r + i];
    return d;
  }
  // solves A X = B for X (B has m columns); used by solve and inverse
  void luSolve(const Arr& A, const std::vector<double>& B, size_t m, std::vector<double>& X) const {
    size_t r, c;
    shapeOf(A, r, c);
    if (r != c || r == 0) rerr("this needs a square matrix");
    std::vector<double> a = A.d;
    std::vector<size_t> perm;
    int sign;
    if (!luDecompose(a, r, perm, sign)) rerr("the matrix is singular (it has no inverse)");
    X.assign(r * m, 0.0);
    for (size_t col = 0; col < m; col++) {
      std::vector<double> y(r);
      for (size_t i = 0; i < r; i++) {
        double v = B[perm[i] * m + col];
        for (size_t j = 0; j < i; j++) v -= a[i * r + j] * y[j];
        y[i] = v;
      }
      for (size_t i = r; i-- > 0;) {
        double v = y[i];
        for (size_t j = i + 1; j < r; j++) v -= a[i * r + j] * X[j * m + col];
        X[i * m + col] = v / a[i * r + i];
      }
    }
  }
  void arrayFn(const ArrSpec& s, std::vector<double>& d, int& cols) {
    auto A = [&](size_t i) -> const Arr& { return arrs_[(size_t)s.fnArr[i]]; };
    auto N = [&](size_t i) { return eval(s.fnNum[i]); };
    auto dimArg = [&](double v, const char* what) -> size_t {
      if (!fin(v) || v < 0 || v > 1e7) rerr(std::string(what) + " must be a number between 0 and 10 million");
      return (size_t)(v + 0.5);
    };
    cols = 0;
    switch (s.fn) {
      case AF_TRANSPOSE: {
        size_t r, c;
        shapeOf(A(0), r, c);
        d.resize(r * c);
        for (size_t i = 0; i < r; i++) for (size_t j = 0; j < c; j++) d[j * r + i] = A(0).d[i * c + j];
        cols = (int)r;
        break;
      }
      case AF_MATMUL: {
        size_t r1, c1, r2, c2;
        shapeOf(A(0), r1, c1);
        shapeOf(A(1), r2, c2);
        if (c1 != r2) rerr("matmul: a " + std::to_string(r1) + "x" + std::to_string(c1) + " matrix cannot multiply a " + std::to_string(r2) + "x" + std::to_string(c2) + " one");
        if ((double)r1 * (double)c2 * (double)c1 > 5e8) rerr("matmul is too large");
        tickWork((long long)((double)r1 * (double)c2 * (double)c1 / 8));
        d.assign(r1 * c2, 0.0);
        const std::vector<double>& a = A(0).d;
        const std::vector<double>& b = A(1).d;
        for (size_t i = 0; i < r1; i++) for (size_t k = 0; k < c1; k++) {
          double v = a[i * c1 + k];
          for (size_t j = 0; j < c2; j++) d[i * c2 + j] += v * b[k * c2 + j];
        }
        cols = s.dim == 2 ? (int)c2 : 0;
        break;
      }
      case AF_INVERSE: {
        size_t r, c;
        shapeOf(A(0), r, c);
        std::vector<double> I(r * r, 0.0);
        for (size_t i = 0; i < r; i++) I[i * r + i] = 1;
        luSolve(A(0), I, r, d);
        cols = (int)r;
        break;
      }
      case AF_SOLVE: {
        size_t r, c, rb, cb;
        shapeOf(A(0), r, c);
        shapeOf(A(1), rb, cb);
        if (rb != r || cb != 1) rerr("solve(A, b): b must be a list with one value per row of A");
        luSolve(A(0), A(1).d, 1, d);
        break;
      }
      case AF_ZEROS: case AF_ONES: {
        size_t r = dimArg(N(0), "rows"), c = dimArg(N(1), "columns");
        if ((double)r * (double)c > 2e7) rerr("array is too large");
        d.assign(r * c, s.fn == AF_ONES ? 1.0 : 0.0);
        cols = r && c ? (int)c : 0;
        break;
      }
      case AF_IDENT: {
        size_t n = dimArg(N(0), "size");
        if ((double)n * (double)n > 2e7) rerr("array is too large");
        d.assign(n * n, 0.0);
        for (size_t i = 0; i < n; i++) d[i * n + i] = 1;
        cols = n ? (int)n : 0;
        break;
      }
      case AF_ROW: case AF_COL: {
        size_t r, c;
        shapeOf(A(0), r, c);
        if (A(0).cols <= 0) rerr("row/col need a matrix");
        if (s.fn == AF_ROW) {
          size_t i = matIdx(N(0), r, "row");
          d.assign(A(0).d.begin() + (long)(i * c), A(0).d.begin() + (long)((i + 1) * c));
        } else {
          size_t j = matIdx(N(0), c, "column");
          for (size_t i = 0; i < r; i++) d.push_back(A(0).d[i * c + j]);
        }
        break;
      }
      case AF_FLATTEN: d = A(0).d; break;
      case AF_RESHAPE: {
        size_t r = dimArg(N(0), "rows"), c = dimArg(N(1), "columns");
        if (r * c != A(0).d.size()) rerr("reshape: " + std::to_string(A(0).d.size()) + " values do not fill " + std::to_string(r) + "x" + std::to_string(c));
        d = A(0).d;
        cols = r && c ? (int)c : 0;
        break;
      }
      case AF_CONCAT:
        d = A(0).d;
        d.insert(d.end(), A(1).d.begin(), A(1).d.end());
        if (d.size() > 20000000) rerr("array is too large");
        break;
      case AF_REVERSE: d.assign(A(0).d.rbegin(), A(0).d.rend()); break;
      case AF_SORT: d = A(0).d; std::sort(d.begin(), d.end()); break;
      case AF_CUMSUM: {
        double acc = 0;
        for (double v : A(0).d) { acc += v; d.push_back(acc); }
        break;
      }
      case AF_DIFF:
        for (size_t i = 1; i < A(0).d.size(); i++) d.push_back(A(0).d[i] - A(0).d[i - 1]);
        break;
    }
  }
