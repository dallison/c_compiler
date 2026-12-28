#include <uchar.h>

#include "mbstate_priv.h"

#include <errno.h>

static mbstate_t internal_c16_input_state;
static mbstate_t internal_c16_output_state;
static mbstate_t internal_c32_input_state;
static mbstate_t internal_c32_output_state;
static mbstate_t internal_c8_input_state;
static mbstate_t internal_c8_output_state;

enum {
  kPendingC16 = -1,
  kPendingC8 = -2
};

static void reset_state(mbstate_t* state) { mbstate_reset(state); }

static size_t decode_c32(char32_t* output, const char* string, size_t count,
                         mbstate_t* state) {
  size_t consumed = 0;
  unsigned int value;
  unsigned int minimum;
  int expected;
  if (count == 0) return (size_t)-2;
  if (state->__count == 0) {
    unsigned char first = (unsigned char)string[consumed++];
    if (first < 0x80) {
      if (output != NULL) *output = (char32_t)first;
      return first == 0 ? 0 : 1;
    }
    expected = mbstate_utf8_expected(first);
    if (expected == 0) {
      errno = EILSEQ;
      reset_state(state);
      return (size_t)-1;
    }
    state->__value.__wchb[0] = (char)first;
    state->__count = 1;
  }
  expected = mbstate_utf8_expected((unsigned char)state->__value.__wchb[0]);
  if (expected == 0) {
    errno = EILSEQ;
    reset_state(state);
    return (size_t)-1;
  }
  while (state->__count < expected && consumed < count) {
    unsigned char next = (unsigned char)string[consumed];
    if ((next & 0xc0) != 0x80) {
      errno = EILSEQ;
      reset_state(state);
      return (size_t)-1;
    }
    state->__value.__wchb[state->__count] = (char)next;
    state->__count++;
    consumed++;
  }
  if (state->__count < expected) return (size_t)-2;
  {
    unsigned char b0 = (unsigned char)state->__value.__wchb[0];
    unsigned char b1 = (unsigned char)state->__value.__wchb[1];
    unsigned char b2 = (unsigned char)state->__value.__wchb[2];
    unsigned char b3 = (unsigned char)state->__value.__wchb[3];
    if (expected == 2) {
      value = ((unsigned int)(b0 & 0x1f) << 6) | (b1 & 0x3f);
    } else if (expected == 3) {
      value = ((unsigned int)(b0 & 0x0f) << 12) | ((unsigned int)(b1 & 0x3f) << 6) |
              (b2 & 0x3f);
    } else {
      value = ((unsigned int)(b0 & 0x07) << 18) | ((unsigned int)(b1 & 0x3f) << 12) |
              ((unsigned int)(b2 & 0x3f) << 6) | (b3 & 0x3f);
    }
  }
  minimum = expected == 2 ? 0x80 : expected == 3 ? 0x800 : 0x10000;
  if (value < minimum || value > 0x10ffff ||
      (value >= 0xd800 && value <= 0xdfff)) {
    errno = EILSEQ;
    reset_state(state);
    return (size_t)-1;
  }
  reset_state(state);
  if (output != NULL) *output = (char32_t)value;
  return consumed;
}

size_t mbrtoc32(char32_t* restrict output, const char* restrict string,
                size_t count, mbstate_t* restrict state) {
  if (state == NULL) state = &internal_c32_input_state;
  if (string == NULL) {
    reset_state(state);
    return 0;
  }
  return decode_c32(output, string, count, state);
}

size_t c32rtomb(char* restrict output, char32_t character,
                mbstate_t* restrict state) {
  unsigned int value = (unsigned int)character;
  if (state == NULL) state = &internal_c32_output_state;
  if (output == NULL) {
    reset_state(state);
    return 1;
  }
  reset_state(state);
  if (value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) {
    errno = EILSEQ;
    return (size_t)-1;
  }
  if (value < 0x80) {
    output[0] = (char)value;
    return 1;
  }
  if (value < 0x800) {
    output[0] = (char)(0xc0 | (value >> 6));
    output[1] = (char)(0x80 | (value & 0x3f));
    return 2;
  }
  if (value < 0x10000) {
    output[0] = (char)(0xe0 | (value >> 12));
    output[1] = (char)(0x80 | ((value >> 6) & 0x3f));
    output[2] = (char)(0x80 | (value & 0x3f));
    return 3;
  }
  output[0] = (char)(0xf0 | (value >> 18));
  output[1] = (char)(0x80 | ((value >> 12) & 0x3f));
  output[2] = (char)(0x80 | ((value >> 6) & 0x3f));
  output[3] = (char)(0x80 | (value & 0x3f));
  return 4;
}

size_t mbrtoc16(char16_t* restrict output, const char* restrict string,
                size_t count, mbstate_t* restrict state) {
  char32_t value;
  size_t result;
  if (state == NULL) state = &internal_c16_input_state;
  if (state->__count == kPendingC16) {
    if (output != NULL) *output = (char16_t)state->__value.__wch;
    reset_state(state);
    return (size_t)-3;
  }
  if (string == NULL) {
    reset_state(state);
    return 0;
  }
  result = decode_c32(&value, string, count, state);
  if (result == (size_t)-1 || result == (size_t)-2 || value <= 0xffff) {
    if (output != NULL && result != (size_t)-1 && result != (size_t)-2) {
      *output = (char16_t)value;
    }
    return result;
  }
  value -= 0x10000;
  if (output != NULL) *output = (char16_t)(0xd800 + (value >> 10));
  state->__value.__wch = 0xdc00 + (value & 0x3ff);
  state->__count = kPendingC16;
  return result;
}

size_t c16rtomb(char* restrict output, char16_t character,
                mbstate_t* restrict state) {
  unsigned int value = (unsigned int)character;
  if (state == NULL) state = &internal_c16_output_state;
  if (output == NULL) {
    reset_state(state);
    return 1;
  }
  if (state->__count == kPendingC16) {
    unsigned int high = state->__value.__wch;
    reset_state(state);
    if (value < 0xdc00 || value > 0xdfff) {
      errno = EILSEQ;
      return (size_t)-1;
    }
    value = 0x10000 + ((high - 0xd800) << 10) + (value - 0xdc00);
    return c32rtomb(output, (char32_t)value, NULL);
  }
  if (value >= 0xd800 && value <= 0xdbff) {
    state->__value.__wch = value;
    state->__count = kPendingC16;
    return 0;
  }
  if (value >= 0xdc00 && value <= 0xdfff) {
    errno = EILSEQ;
    return (size_t)-1;
  }
  return c32rtomb(output, (char32_t)value, NULL);
}

static int encode_utf8(unsigned char bytes[4], unsigned int value) {
  if (value < 0x80) {
    bytes[0] = (unsigned char)value;
    return 1;
  }
  if (value < 0x800) {
    bytes[0] = (unsigned char)(0xc0 | (value >> 6));
    bytes[1] = (unsigned char)(0x80 | (value & 0x3f));
    return 2;
  }
  if (value < 0x10000) {
    bytes[0] = (unsigned char)(0xe0 | (value >> 12));
    bytes[1] = (unsigned char)(0x80 | ((value >> 6) & 0x3f));
    bytes[2] = (unsigned char)(0x80 | (value & 0x3f));
    return 3;
  }
  bytes[0] = (unsigned char)(0xf0 | (value >> 18));
  bytes[1] = (unsigned char)(0x80 | ((value >> 12) & 0x3f));
  bytes[2] = (unsigned char)(0x80 | ((value >> 6) & 0x3f));
  bytes[3] = (unsigned char)(0x80 | (value & 0x3f));
  return 4;
}

size_t mbrtoc8(char8_t* restrict output, const char* restrict string,
              size_t count, mbstate_t* restrict state) {
  char32_t value;
  size_t result;
  unsigned char bytes[4];
  int length;
  int index;
  if (state == NULL) state = &internal_c8_input_state;
  if (state->__count == kPendingC8) {
    if (output != NULL) *output = (char8_t)(unsigned char)state->__value.__wchb[0];
    state->__value.__wchb[0] = state->__value.__wchb[1];
    state->__value.__wchb[1] = state->__value.__wchb[2];
    state->__value.__wchb[2] = 0;
    if (state->__value.__wchb[0] == 0) {
      reset_state(state);
    }
    return (size_t)-3;
  }
  if (string == NULL) {
    reset_state(state);
    return 0;
  }
  result = decode_c32(&value, string, count, state);
  if (result == (size_t)-1 || result == (size_t)-2) return result;
  length = encode_utf8(bytes, (unsigned int)value);
  if (output != NULL) *output = (char8_t)bytes[0];
  if (length > 1) {
    state->__value.__wch = 0;
    for (index = 1; index < length; index++) {
      state->__value.__wchb[index - 1] = (char)bytes[index];
    }
    state->__count = kPendingC8;
  }
  return result;
}

size_t c8rtomb(char* restrict output, char8_t character,
              mbstate_t* restrict state) {
  unsigned char byte = (unsigned char)character;
  int expected;
  int index;
  if (state == NULL) state = &internal_c8_output_state;
  if (output == NULL) {
    reset_state(state);
    return 1;
  }
  if (state->__count == 0) {
    if (byte < 0x80) {
      output[0] = (char)byte;
      return 1;
    }
    expected = mbstate_utf8_expected(byte);
    if (expected == 0) {
      errno = EILSEQ;
      return (size_t)-1;
    }
    state->__value.__wchb[0] = (char)byte;
    state->__count = 1;
    return 0;
  }
  if ((byte & 0xc0) != 0x80) {
    errno = EILSEQ;
    reset_state(state);
    return (size_t)-1;
  }
  expected = mbstate_utf8_expected((unsigned char)state->__value.__wchb[0]);
  if (expected == 0 || state->__count >= 4) {
    errno = EILSEQ;
    reset_state(state);
    return (size_t)-1;
  }
  state->__value.__wchb[state->__count] = (char)byte;
  state->__count++;
  if (state->__count < expected) return 0;
  for (index = 0; index < expected; index++) {
    output[index] = state->__value.__wchb[index];
  }
  reset_state(state);
  return (size_t)expected;
}
