// Expression engine (shunting-yard). Pure C++17, no allocation beyond the stack.
#pragma once
#include <stddef.h>

namespace oslogic {

struct ExprContext {
  bool degrees = true;
  double ans = 0.0;
};

enum class ExprError { None, Syntax, Math };

struct ExprResult {
  ExprError error = ExprError::None;
  double value = 0.0;
  bool ok() const { return error == ExprError::None; }
  const char *message() const;
};

// Grammar: numbers (1.5, .5, 2E-3), + - * / ^ % (postfix percent) ! (factorial),
// parentheses, unary minus, implicit multiplication (2(3), 2pi, (1)(2), 3sqrt(4)),
// constants pi e ANS, functions sin cos tan asin acos atan sinh cosh tanh ln log
// sqrt cbrt abs.
ExprResult evaluate(const char *expr, const ExprContext &ctx);

// Up to 12 significant digits; scientific ("1.5E-12") for very large/small values.
void formatNumber(double v, char *out, size_t cap);

} // namespace oslogic
