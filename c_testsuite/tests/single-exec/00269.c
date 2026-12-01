#include <stdio.h>

// A comparison with the constant on the left yields the same value as the
// mirrored comparison with the constant on the right, at and around the
// constant, for signed and unsigned operands of every width.

static int Check(int got, int want, int code) { return got == want ? 0 : code; }

static int SignedChar(signed char c) {
  int rc = 0;
  rc |= Check(122 < c, c > 122, 1);
  rc |= Check(122 <= c, c >= 122, 1);
  rc |= Check(122 > c, c < 122, 1);
  rc |= Check(122 >= c, c <= 122, 1);
  rc |= Check(122 == c, c == 122, 1);
  rc |= Check(122 != c, c != 122, 1);
  return rc;
}

static int Int(int i) {
  int rc = 0;
  rc |= Check(57 < i, i > 57, 2);
  rc |= Check(57 <= i, i >= 57, 2);
  rc |= Check(57 > i, i < 57, 2);
  rc |= Check(57 >= i, i <= 57, 2);
  return rc;
}

static int Unsigned(unsigned u) {
  int rc = 0;
  rc |= Check(90u < u, u > 90u, 4);
  rc |= Check(90u <= u, u >= 90u, 4);
  rc |= Check(90u > u, u < 90u, 4);
  rc |= Check(90u >= u, u <= 90u, 4);
  return rc;
}

static int LongLong(long long l) {
  int rc = 0;
  rc |= Check(1000LL < l, l > 1000LL, 8);
  rc |= Check(1000LL <= l, l >= 1000LL, 8);
  rc |= Check(1000LL > l, l < 1000LL, 8);
  rc |= Check(1000LL >= l, l <= 1000LL, 8);
  return rc;
}

static int UnsignedLongLong(unsigned long long l) {
  int rc = 0;
  rc |= Check(1000ULL < l, l > 1000ULL, 16);
  rc |= Check(1000ULL <= l, l >= 1000ULL, 16);
  rc |= Check(1000ULL > l, l < 1000ULL, 16);
  rc |= Check(1000ULL >= l, l <= 1000ULL, 16);
  return rc;
}

// The shape that rejected 'z', 'Z' and '9' in protobuf's identifier check.
static int IsIdentifier(const char* name) {
  for (; *name != '\0'; name++) {
    char character = *name;
    if ((character < 'a' || 'z' < character) &&
        (character < 'A' || 'Z' < character) &&
        (character < '0' || '9' < character) && character != '_') {
      return 0;
    }
  }
  return 1;
}

int main(void) {
  int rc = 0;
  for (int d = -1; d <= 1; d++) {
    rc |= SignedChar((signed char)(122 + d));
    rc |= Int(57 + d);
    rc |= Int(-57 + d);
    rc |= Unsigned(90u + (unsigned)d);
    rc |= LongLong(1000LL + d);
    rc |= LongLong(-1000LL + d);
    rc |= UnsignedLongLong(1000ULL + (unsigned long long)d);
  }
  rc |= Unsigned(0xffffffffu);
  rc |= UnsignedLongLong(~0ULL);
  if (rc != 0) {
    return rc;
  }
  if (!IsIdentifier("optimize_for") || !IsIdentifier("CODE_SIZE") ||
      !IsIdentifier("EDITION_99997") || IsIdentifier("a{b")) {
    return 32;
  }
  puts("ok");
  return 0;
}
