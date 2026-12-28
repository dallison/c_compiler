//
//  sincos.c
//  c_compiler
//
//  Created by David Allison on 12/26/21.
//  Copyright © 2021 David Allison. All rights reserved.
//

#include <math.h>
#include <limits.h>
#include <stddef.h>


static const double
pio2 = 1.57079632679489661923,
twoopi = 0.63661977236758134308,
p0 = 0.1357884097877375669092680e8,
p1 = -0.4942908100902844161158627e7,
p2 = 0.4401030535375266501944918e6,
p3 = -0.1384727249982452873054457e5,
p4 = 0.1459688406665768722226959e3,
q0 = 0.8644558652922534429915149e7,
q1 = 0.4081792252343299749395779e6,
q2 = 0.9463096101538208180571257e4,
q3 = 0.1326534908786136358911494e3;


static double __sin(double x, int quad) {
  if (x < 0) {
    x = -x;
    quad += 2;
  }
#if defined(__6502__)
  // Avoid the 65C02 multiplier's normalization edge when x is pi/2.
  x /= pio2;
#else
  x *= twoopi;
#endif
  double y;
  if (x > LLONG_MAX-1) {
    double e;
    double f;
    y = modf(x, &e);
    e += quad;
    modf(0.25*e, &f);
    quad = (int)e - (int)(4.0*f);
  } else {
    long long k = x;
    y = x - (double)k;
    quad = (quad + k) & 3;
  }
  if ((quad & 1) != 0) {
    y = 1 - y;
  }
  if (quad > 1) {
    y = -y;
  }
  double y2 = y * y;
  double t1 = ((((p4*y2+p3)*y2+p2)*y2+p1)*y2+p0)*y;
  double t2 = ((((y2+q3)*y2+q2)*y2+q1)*y2+q0);
  return t1/t2;
}

double sin(double x) {
  return __sin(x, 0);
}

double cos(double x) {
  if (x < 0) {
    x = -x;
  }
  return __sin(x, 1);
}

void sincos(double x, double* sin_out, double* cos_out) {
  if (sin_out != NULL) {
    *sin_out = sin(x);
  }
  if (cos_out != NULL) {
    *cos_out = cos(x);
  }
}

void sincosf(float x, float* sin_out, float* cos_out) {
  /* libm images that ship sincos.c do not also contain sinf/cosf. */
  if (sin_out != NULL) {
    *sin_out = (float)sin((double)x);
  }
  if (cos_out != NULL) {
    *cos_out = (float)cos((double)x);
  }
}
