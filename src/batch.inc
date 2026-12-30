// batch.inc - evaluates an expression for many values of one variable at once, included inside class Engine.
// One pass over the instructions per block of 256 values instead of one pass per value: the dispatch cost
// is paid once per block, and arithmetic loops run over plain arrays. Results are identical to eval().

  static bool batchable(const Code& c) {
    for (const Instr& in : c.ins) {
      switch (in.op) {
        case O_JZ: case O_JMP: case O_NODE: case O_AT2: case O_CALLP: case O_USER: case O_STRLEN: return false;
        case O_F1: if (in.a == F_RAND0 || in.a == F_SEED) return false; break;
        default: break;
      }
    }
    return true;
  }
  // out[i] = c with the variable in slot xslot set to xs[i]; every other variable keeps its current value
  void evalMany(const Code& c, int xslot, const double* xs, size_t n, double* out) {
    if (n < 48 || c.isConst || !batchable(c)) {
      for (size_t i = 0; i < n; i++) { vars_[(size_t)xslot] = xs[i]; out[i] = eval(c); }
      return;
    }
    const size_t CH = 256;
    std::vector<double> regs(64 * CH);
    double* R[64];
    bool sc[64];
    for (int i = 0; i < 64; i++) R[i] = &regs[(size_t)i * CH];
    for (size_t off = 0; off < n; off += CH) {
      size_t m = std::min(CH, n - off);
      int sp = 0;
      for (const Instr& in : c.ins) {
        switch (in.op) {
          case O_CONST: R[sp][0] = in.v; sc[sp++] = true; break;
          case O_VAR:
            if (in.a == xslot) { std::memcpy(R[sp], xs + off, m * sizeof(double)); sc[sp++] = false; }
            else { R[sp][0] = vars_[(size_t)in.a]; sc[sp++] = true; }
            break;
          case O_NEG: { double* r = R[sp - 1]; if (sc[sp - 1]) r[0] = -r[0]; else for (size_t i = 0; i < m; i++) r[i] = -r[i]; break; }
          case O_NOT: { double* r = R[sp - 1]; if (sc[sp - 1]) r[0] = truthy(r[0]) ? 0 : 1; else for (size_t i = 0; i < m; i++) r[i] = truthy(r[i]) ? 0 : 1; break; }
          case O_F1: {
            double* r = R[sp - 1];
            if (sc[sp - 1]) { r[0] = f1(in.a, r[0]); break; }
#define TP_LOOP1(E) for (size_t i = 0; i < m; i++) { double x = r[i]; r[i] = (E); } break
            switch (in.a) {
              case F_SIN: TP_LOOP1(std::sin(x));
              case F_COS: TP_LOOP1(std::cos(x));
              case F_EXP: TP_LOOP1(std::exp(x));
              case F_SQRT: TP_LOOP1(std::sqrt(x));
              case F_ABS: TP_LOOP1(std::fabs(x));
              case F_SQ: TP_LOOP1(x * x);
              case F_LN: TP_LOOP1(std::log(x));
              case F_TANH: TP_LOOP1(std::tanh(x));
              default: { int id = in.a; TP_LOOP1(f1(id, x)); }
            }
#undef TP_LOOP1
            break;
          }
          case O_F2: {
            sp--;
            double* a = R[sp - 1]; double* b = R[sp];
            bool sa = sc[sp - 1], sb = sc[sp];
            if (sa && sb) { a[0] = f2(in.a, a[0], b[0]); break; }
            double a0 = a[0], b0 = b[0];
            for (size_t i = 0; i < m; i++) a[i] = f2(in.a, sa ? a0 : a[i], sb ? b0 : b[i]);
            sc[sp - 1] = false;
            break;
          }
          case O_F3: {
            sp -= 2;
            double* a = R[sp - 1]; double* b = R[sp]; double* d = R[sp + 1];
            bool sa = sc[sp - 1], sb = sc[sp], sd = sc[sp + 1];
            if (sa && sb && sd) { a[0] = f3(in.a, a[0], b[0], d[0]); break; }
            double a0 = a[0], b0 = b[0], d0 = d[0];
            for (size_t i = 0; i < m; i++) a[i] = f3(in.a, sa ? a0 : a[i], sb ? b0 : b[i], sd ? d0 : d[i]);
            sc[sp - 1] = false;
            break;
          }
          case O_AT: {
            const Arr& A = arrs_[(size_t)in.a];
            double* r = R[sp - 1];
            if (sc[sp - 1]) { size_t i = arrIndex(A, r[0]); r[0] = in.b < 0 ? A.d[i] : A.d[i * (size_t)A.arity + (size_t)in.b]; break; }
            for (size_t k = 0; k < m; k++) { size_t i = arrIndex(A, r[k]); r[k] = in.b < 0 ? A.d[i] : A.d[i * (size_t)A.arity + (size_t)in.b]; }
            break;
          }
          case O_LEN: R[sp][0] = in.b == 1 ? (double)strArrs_[(size_t)in.a].size() : (double)arrLen(arrs_[(size_t)in.a]); sc[sp++] = true; break;
          case O_AGG: R[sp][0] = aggregate(in.a, arrs_[(size_t)in.b]); sc[sp++] = true; break;
          case O_AGG2: R[sp][0] = dotProduct(arrs_[(size_t)in.b], arrs_[(size_t)(int)in.v]); sc[sp++] = true; break;
          default: {  // binary operators
            sp--;
            double* a = R[sp - 1]; double* b = R[sp];
            bool sa = sc[sp - 1], sb = sc[sp];
            if (sa && sb) { a[0] = binop(in.op, a[0], b[0]); break; }
            double a0 = a[0], b0 = b[0];
            switch (in.op) {
              case O_ADD:
                if (sa) for (size_t i = 0; i < m; i++) a[i] = a0 + b[i];
                else if (sb) for (size_t i = 0; i < m; i++) a[i] += b0;
                else for (size_t i = 0; i < m; i++) a[i] += b[i];
                break;
              case O_SUB:
                if (sa) for (size_t i = 0; i < m; i++) a[i] = a0 - b[i];
                else if (sb) for (size_t i = 0; i < m; i++) a[i] -= b0;
                else for (size_t i = 0; i < m; i++) a[i] -= b[i];
                break;
              case O_MUL:
                if (sa) for (size_t i = 0; i < m; i++) a[i] = a0 * b[i];
                else if (sb) for (size_t i = 0; i < m; i++) a[i] *= b0;
                else for (size_t i = 0; i < m; i++) a[i] *= b[i];
                break;
              case O_DIV:
                if (sa) for (size_t i = 0; i < m; i++) a[i] = binop(O_DIV, a0, b[i]);
                else if (sb) for (size_t i = 0; i < m; i++) a[i] = binop(O_DIV, a[i], b0);
                else for (size_t i = 0; i < m; i++) a[i] = binop(O_DIV, a[i], b[i]);
                break;
              default:
                for (size_t i = 0; i < m; i++) a[i] = binop(in.op, sa ? a0 : a[i], sb ? b0 : b[i]);
            }
            sc[sp - 1] = false;
          }
        }
      }
      if (sc[0]) for (size_t i = 0; i < m; i++) out[off + i] = R[0][0];
      else std::memcpy(out + off, R[0], m * sizeof(double));
    }
  }
