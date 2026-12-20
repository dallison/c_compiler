//
//  ftoa.c
//  c_compiler
//
//  Created by David Allison on 11/13/21.
//  Copyright © 2021 David Allison. All rights reserved.
//

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include "_fpfuncs.h"

#define STATIC static

struct FloatPrinter {       // 6502 offset
  uint8_t sign;             // 0
  Exponent exp;             // 1
  Mantissa mantissa;        // 2
  uint8_t naninf;           // 6 Bit 0: nan, 1: inf
  uint64_t fx[FIXED_SIZE_WORDS];           // 7
};


// Convert a float to a 256 bit fixed point representation.
// The single precision fixed point representation is:
//
// 255                     127                        0
// +-----------------------+--------------------------+
// |    whole part         |    fractional part       |
// +-----------------------+--------------------------+
//
// That is, 128 bits of whole number followed by 128 bits of
// the fraction.
STATIC void FixFloat(struct FloatPrinter* printer, double f) {
  // Extract the IEEE754 single precision to sign, exponent, and mantissa.
#if defined(__6502__)
  uint32_t* bits = (uint32_t*)&f;
  // Multiple bit shifts are slow on 6502.
  __unpackIEEE754(bits, printer);
#elif DOUBLE_IS_SINGLE
  // Single Precision
  printer->sign = bits >> 31;
  printer->exp = (bits >> 23) & 0xff;
  printer->mantissa = ((bits & 0x7fffff) | 0x800000) << 8;
#else
  // Double precision.
  uint64_t* bits = (uint64_t*)&f;
  printer->sign = (*bits & (1LL << 63)) != 0;
  printer->exp = (*bits >> 52) & 0x7ff;
  printer->mantissa = ((*bits & ((1LL << 53) - 1)) | (1LL << 52)) << 11;
#endif
  printer->naninf = 0;
#if defined(__6502__)
  if (printer->exp == 0xff) {
    if (printer->mantissa == 0xffffff00) {
      printer->naninf = 1;            // NaN
    }
    if (printer->mantissa == 0) {
      printer->naninf = 2;            // Infinity
    }
    return;
  }
#else
  if (printer->exp == 0x7ff) {
    if (printer->mantissa == 0xffffffffffffff00LL) {
      printer->naninf = 1;            // NaN
    }
    if (printer->mantissa == 0) {
      printer->naninf = 2;            // Infinity
    }
    return;
  }

#endif
  if (printer->exp == 0) {
    return;
  }
  // Put mantissa in the high end of the fractional part.
#if defined(__6502__)
  printer->fx[1] = (uint64_t)printer->mantissa << 32;
#else
  printer->fx[FIXED_SIZE_HALF - 1] = printer->mantissa;
#endif
  // Shift the mantissa left or right by the exponent.
  // In IEE754 single precision, the exponent has a bias
  // of 127, so 127 == 0, 128=0, 126=-1
  // For double precision the bias is 1023
  if (printer->exp < EXP_BIAS) {
    // Negative exponent - shift right until exp is 127.
    while (printer->exp < EXP_BIAS - 1) {
      __RShift(printer->fx);
      ++printer->exp;
    }
  } else {
    // Positive exponent, shift left.
    while (printer->exp >= EXP_BIAS) {
      __LShift(printer->fx);
      --printer->exp;
    }
  }
}


// Write 0.00000 with precision number of digits after the point.
// Precision 0 writes "0" with no decimal point (C %f / %e).
STATIC char* WriteZero(int precision, char* buf, size_t size) {
  const int start_precision = precision;
  char* end = buf + size - 1;
  char* p = end;
  *p-- = '\0';
  while (precision > 0) {
     *p-- = '0';
     --precision;
   }
   if (start_precision > 0) {
     *p-- = '.';
   }
   *p-- = '0';
   return p + 1;
}

// Write nan or inf.
STATIC char* WriteNanInf(int8_t sign, int v, char* buf, size_t size) {
  char* end = buf + size - 4;
  char* p = end;
  if (sign) {
    *p++ = '-';
  }
  strcpy(p, v == 1 ? "nan" : "inf");
  return end;
}

// v is a 256 bit fixed point number with the binary point at 128 bits.
STATIC char* PrintFixedPoint(struct FloatPrinter* printer, int precision, char* buf, size_t size) {
  if (printer->naninf != 0) {
    return WriteNanInf(printer->sign, printer->naninf, buf, size);
  }
  if (__IsZero(printer->fx)) {
    return WriteZero(precision, buf, size);
  }
  char* end = buf + size - 1;
  char* p = end;
  *p-- = '\0';
  
  // Shift the number left (base 10) by the precision.  This puts the
  // value to be printed into the whole number part of the fixed point
  // number.  The first bit in the fraction is the rounding bit because
  // it represents 0.5.
  int8_t leading_zeroes = 0;
  for (int8_t i = 0; i < precision; i++) {
    __MultiplyBy10(printer->fx);
    if (printer->fx[FIXED_SIZE_WHOLE_PART] == 0) {
      leading_zeroes++;
    }
  }
  // Round the whole part up if the fraction is >- 0.5.
  __Round(printer->fx);
  
  // Write the whole number in decimal, putting a decimal point
  // in the appropriate place.  Precision 0 omits the point.
  const int start_precision = precision;
  bool point_printed = false;
  bool wrote_digit = false;
  while (!__IsZeroHalf(&printer->fx[FIXED_SIZE_WHOLE_PART])) {
    if (precision == 0 && start_precision > 0) {
      *p-- = '.';
      point_printed = true;
    }
    uint8_t r = __DivModBy10Half(&printer->fx[FIXED_SIZE_WHOLE_PART]);
    *p-- = r + '0';
    wrote_digit = true;
    --precision;
  }
  // Write any leading zeroes.
  for (uint8_t i = 0; i < leading_zeroes; i++) {
    *p-- = '0';
  }
  // A missing decimal means the integer part is still needed.  Precision 0
  // already wrote that integer, so only values smaller than 1 need a leading 0.
  if (!point_printed) {
    if (start_precision > 0) {
      *p-- = '.';
    }
    if (!wrote_digit || start_precision > 0) {
      *p-- = '0';
    }
  }
  if (printer->sign) {
    *p-- = '-';
  }
  return p + 1;
}

// Write the exponent backwards starting at buf.  Return the start of
// the result.  Always writes 3 or 4 chars:
// +/-[X]XX
STATIC char* WriteExponent(int exp, char* buf) {
  bool negative = false;
  if (exp < 0) {
    exp = -exp;
    negative = true;
  }
  int ndigits = 2;
  while (exp != 0 || ndigits > 0) {
    uint8_t d = exp % 10;
    *buf-- = d + '0';
    exp /= 10;
    --ndigits;
  }
  *buf-- = negative ? '-' : '+';
  return buf;
}

// Given a 256 bit fixed point number, calculate the base-10 exponent
// needed to normalize it to a number between 1 and 10.  Doesn't modify
// the input argument.
STATIC int CalculateExponent(uint64_t v[FIXED_SIZE_WORDS]) {
  uint64_t t[FIXED_SIZE_WORDS];
  memcpy(t, v, sizeof(t));
  int exp = 0;

  if (__IsZeroHalf(&t[FIXED_SIZE_WHOLE_PART])) {
    // Less than 1, multiply by 10 until >= 1
    while (__IsZeroHalf(&t[FIXED_SIZE_WHOLE_PART])) {
      __MultiplyBy10(t);
      --exp;
    }
  } else {
    while (!__IsLessThan10(&t[FIXED_SIZE_WHOLE_PART])) {
      __DivideBy10(t);
      ++exp;
    }
  }
  return exp;
}

// Print the 256 bit fixed point number in the printer in scientific form
// to the buffer.  Return the address of the printed text.
STATIC char* PrintFixedPointScientific(struct FloatPrinter* printer, int precision, int exp, char* buf, size_t size) {
  if (printer->naninf != 0) {
    return WriteNanInf(printer->sign, printer->naninf, buf, size);
  }
  if (__IsZero(printer->fx)) {
    char* end = buf + size - 1;
    *end-- = '\0';
    char* p = WriteExponent(0, end);
    *p-- = 'e';
    return WriteZero(precision, buf, p - buf + 1);
  }

  // We need to avoid division as much as possible to keep the accuracy
  // up.  The naive algorithm is to normalize the number to 1.xeEE
  // and then multiply it up by 10^precision, but if the number
  // is greater than 1 this will involve divsion by 10 then multiplication
  // by 10.
  //
  // We already have the power-of-10 exponent but we want the result
  // to be this multiplied by 10^precision.
  //
  // Let the fixed point number be N, exponent be 'e' and precision be P.
  //
  // The result we want is 10^-e * 10^P
  // Which is 10^(P-e)
  //
  // The number of base-10 shifts is the precision minus the exponent.
  // We shift right by division and left by multiplication.
  int shifts = precision - exp;
  if (shifts < 0) {
    for (int i = shifts; i < 0; i++) {
      __DivideBy10(printer->fx);
    }
  } else {
    for (int i = 0; i < shifts; i++) {
      __MultiplyBy10(printer->fx);
    }
  }
  __Round(printer->fx);
  
  char* end = buf + size - 1;
  *end-- = '\0';
  char* p = WriteExponent(exp, end);
  *p-- = 'e';
  const int start_precision = precision;
  while (!__IsZeroHalf(&printer->fx[FIXED_SIZE_WHOLE_PART])) {
    if (precision == 0 && start_precision > 0) {
      *p-- = '.';
    }
    uint8_t r = __DivModBy10Half(&printer->fx[FIXED_SIZE_WHOLE_PART]);
    *p-- = r + '0';
    --precision;
  }
  if (printer->sign) {
    *p-- = '-';
  }
  return p+1;
}

// According to C99:
// Let P = precision
// Let X = the exponent calculated for the %e conversion.
// If P > X and X >= -4 then use %f with precision = P - (X + 1)
// Otherwise use %e with precision P - 1
// Trailing zeroes are removed and also the dot if it's traiing.
STATIC char* PrintFixedPointGeneral(struct FloatPrinter* printer, int precision, char* buf, size_t size) {
  if (printer->naninf != 0) {
    return WriteNanInf(printer->sign, printer->naninf, buf, size);
  }
  if (__IsZero(printer->fx)) {
    char* p = buf + size - 1;
    *p-- = '\0';
    *p = '0';
    return p;
  }

  // Need to work out the base10 exponent but we can't do that if we
  // are going to use %f output.
  int exp = CalculateExponent(printer->fx);
  bool f_format = false;
  char* p;
  if (precision > exp && exp >= -4) {
    f_format = true;
    p = PrintFixedPoint(printer, precision - (exp + 1), buf, size);
  } else {
    // We've already normalized the fixed point number so we can use that.
    p = PrintFixedPointScientific(printer, precision - 1, exp, buf, size);
  }
  
  // The C99 spec says that we strip trailing zeroes and the decimal
  // point.  The string returned in p is terminated by a NUL.
  if (f_format) {
    char* s = buf + size - 2;
    while (*s == '0') {
      *s = '\0';
      --s;
    }
    if (*s == '.') {
      *s = '\0';
    }
  } else {
    // The exponent is written against the end of the buffer as e±XX.
    // Find it from the NUL rather than assuming a 4-character exponent;
    // a two-digit value is `e-16`, a three-digit one is `e+100`.
    char* e = buf + size - 2;
    while (e > p && *e != 'e') {
      --e;
    }
    char* s = e - 1;              // Last digit in fraction.

    // Remove trailing zeroes.
    while (*s == '0') {
      *s = '\0';
      --s;
    }
    // Remove trailing point.
    if (*s == '.') {
      *s = '\0';
    }
    s++;
    // Slide the exponent down over any hole left by stripped digits.
    // If nothing was stripped, s already points at 'e' and the string
    // is finished — do not write a NUL on top of the exponent.
    if (s < e) {
      while (*e != '\0') {
        *s++ = *e++;
      }
      *s = '\0';
    }
  }
  return p;
}


STATIC void FixLongDouble(struct FloatPrinter* printer, long double f) {
#if defined(__DAVECC_LDBL_FORMAT__) && __DAVECC_LDBL_FORMAT__ >= 2
  uint64_t words[2];
  memcpy(words, &f, sizeof(words));
  uint64_t lo = words[0];
  uint64_t hi = words[1];
  const int bias = 16383;
#if __DAVECC_LDBL_FORMAT__ == 2
  printer->sign = (uint8_t)((hi >> 15) & 1);
  printer->exp = (Exponent)(hi & 0x7fff);
  printer->mantissa = lo;
  if (printer->exp == 0x7fff) {
    printer->naninf = (lo & 0x7fffffffffffffffULL) ? 1 : 2;
    return;
  }
#else
  printer->sign = (uint8_t)(hi >> 63);
  printer->exp = (Exponent)((hi >> 48) & 0x7fff);
  printer->mantissa = ((hi & 0x0000ffffffffffffULL) << 15) | (lo >> 49);
  if (printer->exp != 0) {
    printer->mantissa |= 1ULL << 63;
  }
  if (printer->exp == 0x7fff) {
    printer->naninf = ((hi & 0x0000ffffffffffffULL) | lo) ? 1 : 2;
    return;
  }
#endif
  printer->naninf = 0;
  if (printer->exp == 0) {
    return;
  }
  printer->fx[FIXED_SIZE_HALF - 1] = printer->mantissa;
  if (printer->exp < bias) {
    while (printer->exp < bias - 1) {
      __RShift(printer->fx);
      ++printer->exp;
    }
  } else {
    while (printer->exp >= bias) {
      __LShift(printer->fx);
      --printer->exp;
    }
  }
#else
  FixFloat(printer, (double)f);
#endif
}

char* __PrintFloatFormat(double f, int precision, char* buf, size_t size) {
  struct FloatPrinter printer = {0};
  FixFloat(&printer, f);
  return PrintFixedPoint(&printer, precision, buf, size);
}

char* __PrintFloatFormatL(long double f, int precision, char* buf, size_t size) {
  struct FloatPrinter printer = {0};
  FixLongDouble(&printer, f);
  return PrintFixedPoint(&printer, precision, buf, size);
}

char* __PrintScientificFormat(double f, int precision, char* buf, size_t size) {
  struct FloatPrinter printer = {0};;
  FixFloat(&printer, f);
  
  // Calculate the exponent.
  int exp = CalculateExponent(printer.fx);
  return PrintFixedPointScientific(&printer, precision, exp, buf, size);
}

char* __PrintScientificFormatL(long double f, int precision, char* buf,
                               size_t size) {
  struct FloatPrinter printer = {0};
  FixLongDouble(&printer, f);
  int exp = CalculateExponent(printer.fx);
  return PrintFixedPointScientific(&printer, precision, exp, buf, size);
}

// %g format.
char* __PrintGeneralFormat(double f,  int precision, char* buf, size_t size) {
  struct FloatPrinter printer = {0};
  FixFloat(&printer, f);
  return PrintFixedPointGeneral(&printer, precision, buf, size);
}

char* __PrintGeneralFormatL(long double f, int precision, char* buf,
                            size_t size) {
  struct FloatPrinter printer = {0};
  FixLongDouble(&printer, f);
  return PrintFixedPointGeneral(&printer, precision, buf, size);
}

static char HexDigit(unsigned value, bool upper) {
  if (value < 10) {
    return (char)('0' + value);
  }
  return (char)((upper ? 'A' : 'a') + (value - 10));
}

static char* WriteHexBinaryExponent(int exponent, bool upper, char* end) {
  char* p = end;
  int value = exponent < 0 ? -exponent : exponent;
  if (value == 0) {
    *p-- = '0';
  } else {
    while (value != 0) {
      *p-- = (char)('0' + (value % 10));
      value /= 10;
    }
  }
  *p-- = exponent < 0 ? '-' : '+';
  *p-- = upper ? 'P' : 'p';
  return p;
}

static char* FinishHexFloat(int sign, int leading, const char* digits, int used,
                            int exponent, int precision, bool upper,
                            bool alternate, char* buf, size_t size) {
  char* end = buf + size - 1;
  *end = '\0';
  char* p = WriteHexBinaryExponent(exponent, upper, end - 1);
  if (used > 0 || alternate || precision == 0) {
    int i;
    for (i = used - 1; i >= 0; i--) {
      *p-- = digits[i];
    }
    if (used > 0 || alternate) {
      *p-- = '.';
    }
  }
  *p-- = HexDigit((unsigned)leading, upper);
  *p-- = upper ? 'X' : 'x';
  *p-- = '0';
  if (sign) {
    *p-- = '-';
  }
  return p + 1;
}

static char* PrintHexParts(int sign, int naninf, int leading, int exponent,
                           uint64_t frac_hi, uint64_t frac_lo, int frac_bits,
                           int precision, bool upper, bool alternate,
                           char* buf, size_t size) {
  if (naninf != 0) {
    return WriteNanInf((int8_t)sign, naninf, buf, size);
  }
  char digits[40];
  int available = (frac_bits + 3) / 4;
  if (available > 40) {
    available = 40;
  }
  int want = precision < 0 ? available : precision;
  if (want > 40) {
    want = 40;
  }
  int i;
  for (i = 0; i < want; i++) {
    digits[i] = HexDigit((unsigned)((frac_hi >> 60) & 0xf), upper);
    frac_hi = (frac_hi << 4) | (frac_lo >> 60);
    frac_lo <<= 4;
  }
  int used = want;
  if (precision < 0) {
    while (used > 0 && digits[used - 1] == '0') {
      used--;
    }
  }
  return FinishHexFloat(sign, leading, digits, used, exponent, precision, upper,
                        alternate, buf, size);
}

static void LeftJustify128(uint64_t* hi, uint64_t* lo, int bits) {
  int shift = 128 - bits;
  if (shift <= 0 || bits <= 0) {
    return;
  }
  if (shift >= 64) {
    *hi = *lo << (shift - 64);
    *lo = 0;
    return;
  }
  *hi = (*hi << shift) | (*lo >> (64 - shift));
  *lo <<= shift;
}

char* __PrintHexFormat(double f, int precision, int upper, int alternate,
                       char* buf, size_t size) {
#if defined(__6502__) || DOUBLE_IS_SINGLE
  uint32_t bits = 0;
  memcpy(&bits, &f, sizeof(bits));
  int sign = (int)(bits >> 31);
  int exp_field = (int)((bits >> 23) & 0xff);
  uint32_t frac = bits & 0x7fffffu;
  if (exp_field == 0xff) {
    return WriteNanInf((int8_t)sign, frac ? 1 : 2, buf, size);
  }
  int leading = 1;
  int exponent = exp_field - 127;
  if (exp_field == 0) {
    leading = 0;
    exponent = -126;
  }
  uint64_t hi = (uint64_t)frac << 41;
  uint64_t lo = 0;
  return PrintHexParts(sign, 0, leading, exponent, hi, lo, 23, precision,
                       upper != 0, alternate != 0, buf, size);
#else
  uint64_t bits = 0;
  memcpy(&bits, &f, sizeof(bits));
  int sign = (int)(bits >> 63);
  int exp_field = (int)((bits >> 52) & 0x7ff);
  uint64_t frac = bits & 0xfffffffffffffULL;
  if (exp_field == 0x7ff) {
    return WriteNanInf((int8_t)sign, frac ? 1 : 2, buf, size);
  }
  int leading = 1;
  int exponent = exp_field - 1023;
  if (exp_field == 0) {
    leading = 0;
    exponent = -1022;
  }
  uint64_t hi = frac << 12;
  uint64_t lo = 0;
  return PrintHexParts(sign, 0, leading, exponent, hi, lo, 52, precision,
                       upper != 0, alternate != 0, buf, size);
#endif
}

char* __PrintHexFormatL(long double f, int precision, int upper, int alternate,
                        char* buf, size_t size) {
#if defined(__DAVECC_LDBL_FORMAT__) && __DAVECC_LDBL_FORMAT__ >= 2
  uint64_t words[2];
  memcpy(words, &f, sizeof(words));
  uint64_t lo = words[0];
  uint64_t hi = words[1];
#if __DAVECC_LDBL_FORMAT__ == 2
  int sign = (int)((hi >> 15) & 1);
  int exp_field = (int)(hi & 0x7fff);
  uint64_t sig = lo;
  if (exp_field == 0x7fff) {
    return WriteNanInf((int8_t)sign, (sig & 0x7fffffffffffffffULL) ? 1 : 2, buf,
                       size);
  }
  int leading = (int)((sig >> 63) & 1);
  int exponent = exp_field == 0 ? -16382 : exp_field - 16383;
  uint64_t frac_hi = sig << 1;
  uint64_t frac_lo = 0;
  return PrintHexParts(sign, 0, leading, exponent, frac_hi, frac_lo, 63,
                       precision, upper != 0, alternate != 0, buf, size);
#else
  int sign = (int)(hi >> 63);
  int exp_field = (int)((hi >> 48) & 0x7fff);
  uint64_t frac_hi = hi & 0x0000ffffffffffffULL;
  uint64_t frac_lo = lo;
  if (exp_field == 0x7fff) {
    return WriteNanInf((int8_t)sign, (frac_hi | frac_lo) ? 1 : 2, buf, size);
  }
  int leading = exp_field == 0 ? 0 : 1;
  int exponent = exp_field == 0 ? -16382 : exp_field - 16383;
  LeftJustify128(&frac_hi, &frac_lo, 112);
  return PrintHexParts(sign, 0, leading, exponent, frac_hi, frac_lo, 112,
                       precision, upper != 0, alternate != 0, buf, size);
#endif
#else
  return __PrintHexFormat((double)f, precision, upper, alternate, buf, size);
#endif
}
