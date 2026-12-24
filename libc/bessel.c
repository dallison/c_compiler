//
//  bessel.c
//  c_compiler
//
//  Bessel functions of the first and second kind. Compiled into DaveOS libm
//  so Linux binaries that import j0/y0 from libm.so.6 can resolve them.
//

#include <math.h>

#include <errno.h>

static int bessel_nan_or_inf(double x, double* out) {
  if (isnan(x)) {
    *out = x;
    return 1;
  }
  if (isinf(x)) {
    *out = 0.0;
    return 1;
  }
  return 0;
}

static double j0_series(double x) {
  double x2 = x * x;
  double term = 1.0;
  double sum = 1.0;
  for (int k = 1; k < 80; k++) {
    term *= -x2 / (4.0 * (double)k * (double)k);
    sum += term;
    if (fabs(term) <= 1e-18 * (fabs(sum) + 1e-30)) break;
  }
  return sum;
}

static double j1_series(double x) {
  double x2 = x * x;
  double term = 0.5 * x;
  double sum = term;
  for (int k = 1; k < 80; k++) {
    term *= -x2 / (4.0 * (double)k * (double)(k + 1));
    sum += term;
    if (fabs(term) <= 1e-18 * (fabs(sum) + 1e-30)) break;
  }
  return sum;
}

static double y0_series(double x) {
  double x2 = x * x;
  double term = 1.0;
  double harmonic = 0.0;
  double extra = 0.0;
  for (int k = 1; k < 80; k++) {
    term *= -x2 / (4.0 * (double)k * (double)k);
    harmonic += 1.0 / (double)k;
    extra += harmonic * term;
    if (fabs(term) <= 1e-18) break;
  }
  return (2.0 / M_PI) *
         ((log(x / 2.0) + 0.5772156649015329) * j0_series(x) - extra);
}

static double y1_series(double x) {
  double half = x / 2.0;
  double term = 1.0;
  double hk = 0.0;
  double hk1 = 1.0;
  double extra = hk + hk1;
  for (int k = 1; k < 80; k++) {
    term *= -half * half / ((double)k * (double)(k + 1));
    hk += 1.0 / (double)k;
    hk1 += 1.0 / (double)(k + 1);
    extra += (hk + hk1) * term;
    if (fabs(term) <= 1e-18) break;
  }
  return (2.0 / M_PI) * (log(half) + 0.5772156649015329) * j1_series(x) -
         (2.0 / (M_PI * x)) - (x / (2.0 * M_PI)) * extra;
}

/* Hankel expansion in powers of 1/(8x). */
static void hankel(int order, double x, double* p, double* q) {
  double mu = 4.0 * (double)order * (double)order;
  double t = 1.0 / (8.0 * x);
  double term = 1.0;
  double sum_p = 1.0;
  for (int k = 1; k <= 6; k++) {
    double a = mu - (double)(4 * k - 3) * (double)(4 * k - 3);
    double b = mu - (double)(4 * k - 1) * (double)(4 * k - 1);
    term *= -a * b * t * t / ((double)(2 * k - 1) * (double)(2 * k));
    sum_p += term;
  }
  term = (mu - 1.0) * t;
  double sum_q = term;
  for (int k = 1; k <= 6; k++) {
    double a = mu - (double)(4 * k - 1) * (double)(4 * k - 1);
    double b = mu - (double)(4 * k + 1) * (double)(4 * k + 1);
    term *= -a * b * t * t / ((double)(2 * k) * (double)(2 * k + 1));
    sum_q += term;
  }
  *p = sum_p;
  *q = sum_q;
}

static double amplitude(double x) { return sqrt(2.0 / (M_PI * x)); }

static double j0_asymp(double x) {
  double p, q;
  hankel(0, x, &p, &q);
  double chi = x - M_PI_4;
  return amplitude(x) * (p * cos(chi) - q * sin(chi));
}

static double y0_asymp(double x) {
  double p, q;
  hankel(0, x, &p, &q);
  double chi = x - M_PI_4;
  return amplitude(x) * (p * sin(chi) + q * cos(chi));
}

static double j1_asymp(double x) {
  double p, q;
  hankel(1, x, &p, &q);
  double chi = x - 3.0 * M_PI_4;
  return amplitude(x) * (p * cos(chi) - q * sin(chi));
}

static double y1_asymp(double x) {
  double p, q;
  hankel(1, x, &p, &q);
  double chi = x - 3.0 * M_PI_4;
  return amplitude(x) * (p * sin(chi) + q * cos(chi));
}

double j0(double x) {
  double special;
  if (bessel_nan_or_inf(x, &special)) return special;
  x = fabs(x);
  if (x < 12.0) return j0_series(x);
  return j0_asymp(x);
}

double y0(double x) {
  if (isnan(x)) return x;
  if (x == 0.0) return -HUGE_VAL;
  if (x < 0.0) {
    errno = EDOM;
    return NAN;
  }
  if (isinf(x)) return 0.0;
  if (x < 12.0) return y0_series(x);
  return y0_asymp(x);
}

double j1(double x) {
  double special;
  if (bessel_nan_or_inf(x, &special)) return special;
  double ax = fabs(x);
  double value = ax < 12.0 ? j1_series(ax) : j1_asymp(ax);
  return x < 0.0 ? -value : value;
}

double y1(double x) {
  if (isnan(x)) return x;
  if (x == 0.0) return -HUGE_VAL;
  if (x < 0.0) {
    errno = EDOM;
    return NAN;
  }
  if (isinf(x)) return 0.0;
  if (x < 12.0) return y1_series(x);
  return y1_asymp(x);
}

static double jn_positive(int n, double x) {
  if (n == 0) return j0(x);
  if (n == 1) return j1(x);
  double ax = fabs(x);
  if (ax == 0.0) return 0.0;
  if ((double)n < ax) {
    double a = j0(ax);
    double b = j1(ax);
    for (int k = 1; k < n; k++) {
      double next = (2.0 * (double)k / ax) * b - a;
      a = b;
      b = next;
    }
    return x < 0.0 && (n & 1) ? -b : b;
  }
  int m = n + (int)sqrt(40.0 * (double)n);
  if (m < n + 10) m = n + 10;
  double jp = 0.0;
  double jc = 1e-30;
  double jn_value = 0.0;
  for (int k = m; k > 0; k--) {
    double jm = (2.0 * (double)k / ax) * jc - jp;
    jp = jc;
    jc = jm;
    if (k - 1 == n) jn_value = jc;
    if (fabs(jc) > 1e100) {
      jc *= 1e-100;
      jp *= 1e-100;
      jn_value *= 1e-100;
    }
  }
  double scale = j0(ax) / jc;
  double value = jn_value * scale;
  return x < 0.0 && (n & 1) ? -value : value;
}

double jn(int n, double x) {
  if (n < 0) {
    double value = jn_positive(-n, x);
    return ((-n) & 1) ? -value : value;
  }
  return jn_positive(n, x);
}

static double yn_positive(int n, double x) {
  if (n == 0) return y0(x);
  if (n == 1) return y1(x);
  if (x <= 0.0) return y0(x);
  double a = y0(x);
  double b = y1(x);
  for (int k = 1; k < n; k++) {
    double next = (2.0 * (double)k / x) * b - a;
    a = b;
    b = next;
  }
  return b;
}

double yn(int n, double x) {
  if (n < 0) {
    double value = yn_positive(-n, x);
    return ((-n) & 1) ? -value : value;
  }
  return yn_positive(n, x);
}
