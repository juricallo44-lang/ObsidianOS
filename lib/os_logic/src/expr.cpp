#include "os_logic/expr.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace oslogic {

const char *ExprResult::message() const {
  switch (error) {
  case ExprError::Syntax: return "Syntax error";
  case ExprError::Math: return "Math error";
  default: return "";
  }
}

namespace {

enum class TokKind { Num, Op, Func, LParen, RParen, Postfix, End };
enum Func { F_SIN, F_COS, F_TAN, F_ASIN, F_ACOS, F_ATAN, F_SINH, F_COSH, F_TANH, F_LN, F_LOG, F_SQRT, F_CBRT, F_ABS, F_NEG };

struct Tok {
  TokKind kind;
  double num;
  char op;  // + - * / ^ for Op, ! % for Postfix
  int func; // for Func
};

const struct {
  const char *name;
  int id;
} kFuncs[] = {{"asin", F_ASIN}, {"acos", F_ACOS}, {"atan", F_ATAN}, {"sinh", F_SINH}, {"cosh", F_COSH},
              {"tanh", F_TANH}, {"sin", F_SIN},   {"cos", F_COS},   {"tan", F_TAN},   {"sqrt", F_SQRT},
              {"cbrt", F_CBRT}, {"abs", F_ABS},   {"log", F_LOG},   {"ln", F_LN}};

constexpr int kMax = 128;

struct Lexer {
  const char *s;
  const ExprContext &ctx;
  Tok toks[kMax];
  int n = 0;
  bool err = false;

  Lexer(const char *str, const ExprContext &c) : s(str), ctx(c) {}

  bool prevIsOperand() const {
    if (n == 0) return false;
    TokKind k = toks[n - 1].kind;
    return k == TokKind::Num || k == TokKind::RParen || k == TokKind::Postfix;
  }
  void push(const Tok &t) {
    if (n >= kMax - 2) {
      err = true;
      return;
    }
    // implicit multiplication
    bool startsOperand = t.kind == TokKind::Num || t.kind == TokKind::Func || t.kind == TokKind::LParen;
    if (startsOperand && prevIsOperand()) {
      Tok m{TokKind::Op, 0, '*', 0};
      toks[n++] = m;
    }
    toks[n++] = t;
  }
  void run() {
    const char *p = s;
    while (*p && !err) {
      char c = *p;
      if (isspace((unsigned char)c)) {
        ++p;
        continue;
      }
      if (isdigit((unsigned char)c) || c == '.') {
        // digits [. digits] [E [+-] digits]; lowercase 'e' is Euler's number
        char buf[64];
        size_t len = 0;
        const char *q = p;
        bool dot = false, digits = false;
        while ((isdigit((unsigned char)*q) || (*q == '.' && !dot)) && len < sizeof(buf) - 1) {
          if (*q == '.') dot = true;
          else digits = true;
          buf[len++] = *q++;
        }
        if (!digits) {
          err = true;
          break;
        }
        if (*q == 'E') {
          const char *r = q + 1;
          if (*r == '+' || *r == '-') ++r;
          if (isdigit((unsigned char)*r)) {
            while (q < r && len < sizeof(buf) - 1) buf[len++] = *q++;
            while (isdigit((unsigned char)*q) && len < sizeof(buf) - 1) buf[len++] = *q++;
          }
        }
        buf[len] = 0;
        push(Tok{TokKind::Num, strtod(buf, nullptr), 0, 0});
        p = q;
        continue;
      }
      if (isalpha((unsigned char)c)) {
        if (!strncmp(p, "pi", 2)) {
          push(Tok{TokKind::Num, M_PI, 0, 0});
          p += 2;
          continue;
        }
        if (!strncmp(p, "ANS", 3)) {
          push(Tok{TokKind::Num, ctx.ans, 0, 0});
          p += 3;
          continue;
        }
        bool found = false;
        for (const auto &f : kFuncs) {
          size_t l = strlen(f.name);
          if (!strncmp(p, f.name, l)) {
            push(Tok{TokKind::Func, 0, 0, f.id});
            p += l;
            found = true;
            break;
          }
        }
        if (found) continue;
        if (c == 'e') {
          push(Tok{TokKind::Num, M_E, 0, 0});
          ++p;
          continue;
        }
        err = true;
        break;
      }
      switch (c) {
      case '+':
      case '-':
        if (!prevIsOperand()) {
          if (c == '-') push(Tok{TokKind::Func, 0, 0, F_NEG});
          // unary plus: ignore
        } else {
          push(Tok{TokKind::Op, 0, c, 0});
        }
        break;
      case '*':
      case '/':
      case '^':
        push(Tok{TokKind::Op, 0, c, 0});
        break;
      case '!':
      case '%':
        if (!prevIsOperand()) err = true;
        else toks[n++] = Tok{TokKind::Postfix, 0, c, 0};
        break;
      case '(':
        push(Tok{TokKind::LParen, 0, 0, 0});
        break;
      case ')':
        toks[n++] = Tok{TokKind::RParen, 0, 0, 0};
        break;
      default:
        err = true;
        break;
      }
      ++p;
    }
    toks[n++] = Tok{TokKind::End, 0, 0, 0};
  }
};

int prec(char op) {
  switch (op) {
  case '+':
  case '-': return 1;
  case '*':
  case '/': return 2;
  case '^': return 4;
  default: return 0;
  }
}

double toRad(double v, bool deg) { return deg ? v * M_PI / 180.0 : v; }
double fromRad(double v, bool deg) { return deg ? v * 180.0 / M_PI : v; }

bool applyFunc(int f, double x, bool deg, double &out) {
  switch (f) {
  case F_NEG: out = -x; return true;
  case F_SIN: out = sin(toRad(x, deg)); break;
  case F_COS: out = cos(toRad(x, deg)); break;
  case F_TAN: {
    double r = toRad(x, deg);
    if (fabs(cos(r)) < 1e-15) return false;
    out = tan(r);
    break;
  }
  case F_ASIN:
    if (x < -1 || x > 1) return false;
    out = fromRad(asin(x), deg);
    break;
  case F_ACOS:
    if (x < -1 || x > 1) return false;
    out = fromRad(acos(x), deg);
    break;
  case F_ATAN: out = fromRad(atan(x), deg); break;
  case F_SINH: out = sinh(x); break;
  case F_COSH: out = cosh(x); break;
  case F_TANH: out = tanh(x); break;
  case F_LN:
    if (x <= 0) return false;
    out = log(x);
    break;
  case F_LOG:
    if (x <= 0) return false;
    out = log10(x);
    break;
  case F_SQRT:
    if (x < 0) return false;
    out = sqrt(x);
    break;
  case F_CBRT: out = cbrt(x); break;
  case F_ABS: out = fabs(x); break;
  default: return false;
  }
  // snap tiny trig noise (sin(180) etc.) to zero
  if (fabs(out) < 1e-14) out = 0;
  return true;
}

struct Evaluator {
  double vals[kMax];
  int nv = 0;
  Tok ops[kMax];
  int no = 0;
  bool deg;
  ExprError err = ExprError::None;

  bool pushVal(double v) {
    if (nv >= kMax) return false;
    vals[nv++] = v;
    return true;
  }
  bool reduceOne() {
    Tok t = ops[--no];
    if (t.kind == TokKind::Func) {
      if (nv < 1) return fail(ExprError::Syntax);
      double r;
      if (!applyFunc(t.func, vals[nv - 1], deg, r)) return fail(ExprError::Math);
      vals[nv - 1] = r;
      return check(r);
    }
    if (t.kind != TokKind::Op || nv < 2) return fail(ExprError::Syntax);
    double b = vals[--nv];
    double a = vals[nv - 1];
    double r = 0;
    switch (t.op) {
    case '+': r = a + b; break;
    case '-': r = a - b; break;
    case '*': r = a * b; break;
    case '/':
      if (b == 0) return fail(ExprError::Math);
      r = a / b;
      break;
    case '^':
      if (a < 0 && floor(b) != b) return fail(ExprError::Math);
      if (a == 0 && b < 0) return fail(ExprError::Math);
      r = pow(a, b);
      break;
    default: return fail(ExprError::Syntax);
    }
    vals[nv - 1] = r;
    return check(r);
  }
  bool fail(ExprError e) {
    if (err == ExprError::None) err = e;
    return false;
  }
  bool check(double r) {
    if (isnan(r) || isinf(r)) return fail(ExprError::Math);
    return true;
  }
};

} // namespace

ExprResult evaluate(const char *expr, const ExprContext &ctx) {
  ExprResult res;
  Lexer lx(expr ? expr : "", ctx);
  lx.run();
  if (lx.err || lx.n <= 1) {
    res.error = ExprError::Syntax;
    return res;
  }
  Evaluator ev;
  ev.deg = ctx.degrees;
  bool expectOperand = true;
  for (int i = 0; i < lx.n; ++i) {
    const Tok &t = lx.toks[i];
    switch (t.kind) {
    case TokKind::Num:
      if (!expectOperand) ev.fail(ExprError::Syntax);
      ev.pushVal(t.num);
      expectOperand = false;
      break;
    case TokKind::Func:
    case TokKind::LParen:
      if (!expectOperand) ev.fail(ExprError::Syntax);
      ev.ops[ev.no++] = t;
      expectOperand = true;
      break;
    case TokKind::Postfix: {
      if (expectOperand || ev.nv < 1) {
        ev.fail(ExprError::Syntax);
        break;
      }
      // postfix binds tighter than everything except pending unary funcs on the same operand
      double &v = ev.vals[ev.nv - 1];
      if (t.op == '%') {
        v = v / 100.0;
      } else {
        if (v < 0 || v > 170 || floor(v) != v) {
          ev.fail(ExprError::Math);
          break;
        }
        double f = 1;
        for (int k = 2; k <= (int)v; ++k) f *= k;
        v = f;
      }
      break;
    }
    case TokKind::Op: {
      if (expectOperand) {
        ev.fail(ExprError::Syntax);
        break;
      }
      int p = prec(t.op);
      bool rightAssoc = t.op == '^';
      while (ev.no > 0 && ev.err == ExprError::None) {
        const Tok &top = ev.ops[ev.no - 1];
        if (top.kind == TokKind::LParen) break;
        // unary functions bind tighter than binary ops, except ^ on the right (-2^2 = -4)
        int tp = top.kind == TokKind::Func ? (top.func == F_NEG ? 3 : 5) : prec(top.op);
        if (tp > p || (tp == p && !rightAssoc)) {
          if (!ev.reduceOne()) break;
        } else {
          break;
        }
      }
      ev.ops[ev.no++] = t;
      expectOperand = true;
      break;
    }
    case TokKind::RParen:
      if (expectOperand) {
        ev.fail(ExprError::Syntax);
        break;
      }
      while (ev.no > 0 && ev.ops[ev.no - 1].kind != TokKind::LParen && ev.err == ExprError::None) ev.reduceOne();
      if (ev.no == 0) {
        ev.fail(ExprError::Syntax);
        break;
      }
      --ev.no; // pop '('
      if (ev.no > 0 && ev.ops[ev.no - 1].kind == TokKind::Func && ev.ops[ev.no - 1].func != F_NEG) ev.reduceOne();
      expectOperand = false;
      break;
    case TokKind::End:
      if (expectOperand) {
        ev.fail(ExprError::Syntax);
        break;
      }
      while (ev.no > 0 && ev.err == ExprError::None) {
        if (ev.ops[ev.no - 1].kind == TokKind::LParen) {
          --ev.no; // tolerate missing closing parens
          if (ev.no > 0 && ev.ops[ev.no - 1].kind == TokKind::Func && ev.ops[ev.no - 1].func != F_NEG) ev.reduceOne();
          continue;
        }
        ev.reduceOne();
      }
      break;
    }
    if (ev.err != ExprError::None) break;
  }
  if (ev.err == ExprError::None && ev.nv != 1) ev.err = ExprError::Syntax;
  res.error = ev.err;
  if (res.ok()) {
    res.value = ev.vals[0];
    if (isnan(res.value) || isinf(res.value)) res.error = ExprError::Math;
  }
  return res;
}

void formatNumber(double v, char *out, size_t cap) {
  if (isnan(v) || isinf(v)) {
    snprintf(out, cap, "Math error");
    return;
  }
  if (v == 0) {
    snprintf(out, cap, "0");
    return;
  }
  double a = fabs(v);
  if (a >= 1e12 || a < 1e-9) {
    snprintf(out, cap, "%.10E", v);
    // trim mantissa zeros: 1.5000000000E+03 -> 1.5E3
    char *e = strchr(out, 'E');
    if (e) {
      char exp[16];
      int ex = atoi(e + 1);
      snprintf(exp, sizeof(exp), "E%d", ex);
      *e = 0;
      char *d = strchr(out, '.');
      if (d) {
        char *z = out + strlen(out) - 1;
        while (z > d && *z == '0') *z-- = 0;
        if (z == d) *z = 0;
      }
      strncat(out, exp, cap - strlen(out) - 1);
    }
    return;
  }
  snprintf(out, cap, "%.12G", v);
  if (strchr(out, 'E')) {
    snprintf(out, cap, "%.12f", v);
  }
  char *d = strchr(out, '.');
  if (d) {
    char *z = out + strlen(out) - 1;
    while (z > d && *z == '0') *z-- = 0;
    if (z == d) *z = 0;
  }
  if (!strcmp(out, "-0")) snprintf(out, cap, "0");
}

} // namespace oslogic
