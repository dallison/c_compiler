#ifndef _ARM_NEON_H
#define _ARM_NEON_H

#if !defined(__aarch64__) && !defined(__arm__)
#error "NEON intrinsics are only available on ARM targets"
#endif

#include <stdint.h>

typedef int8_t int8x8_t __attribute__((vector_size(8)));
typedef uint8_t uint8x8_t __attribute__((vector_size(8)));
typedef uint64_t uint64x1_t __attribute__((vector_size(8)));
typedef float float32x2_t __attribute__((vector_size(8)));

typedef int8_t int8x16_t __attribute__((vector_size(16)));
typedef uint8_t uint8x16_t __attribute__((vector_size(16)));
typedef int16_t int16x8_t __attribute__((vector_size(16)));
typedef uint16_t uint16x8_t __attribute__((vector_size(16)));
typedef int32_t int32x4_t __attribute__((vector_size(16)));
typedef uint32_t uint32x4_t __attribute__((vector_size(16)));
typedef int64_t int64x2_t __attribute__((vector_size(16)));
typedef uint64_t uint64x2_t __attribute__((vector_size(16)));
typedef float float32x4_t __attribute__((vector_size(16)));
typedef double float64x2_t __attribute__((vector_size(16)));

typedef uint32_t uint32x2_t __attribute__((vector_size(8)));
typedef uint64_t poly64_t;
typedef uint64_t poly64x1_t __attribute__((vector_size(8)));
typedef uint64_t poly64x2_t __attribute__((vector_size(16)));
typedef uint8_t poly128_t __attribute__((vector_size(16)));

typedef union {
  int8x8_t s8;
  uint8x8_t u8;
  uint64x1_t u64;
} __dave_neon64_alias;

typedef union {
  int8x16_t s8;
  uint8x16_t u8;
  int32x4_t s32;
  uint32x4_t u32;
  float32x4_t f32;
} __dave_neon128_alias;

#define __NEON_INLINE static __inline__ __attribute__((always_inline))

__NEON_INLINE uint8x8_t vld1_u8(const uint8_t* source) {
  uint8x8_t result;
  for (int i = 0; i < 8; ++i) result[i] = source[i];
  return result;
}

__NEON_INLINE void vst1_u8(uint8_t* destination, uint8x8_t value) {
  for (int i = 0; i < 8; ++i) destination[i] = value[i];
}

__NEON_INLINE uint8x8_t vdup_n_u8(uint8_t value) {
  uint8x8_t result;
  for (int i = 0; i < 8; ++i) result[i] = value;
  return result;
}

__NEON_INLINE int8x8_t vdup_n_s8(int8_t value) {
  int8x8_t result;
  for (int i = 0; i < 8; ++i) result[i] = value;
  return result;
}

__NEON_INLINE uint8x8_t vceq_u8(uint8x8_t left, uint8x8_t right) {
  return left == right;
}

__NEON_INLINE uint8x8_t vceq_s8(int8x8_t left, int8x8_t right) {
  __dave_neon64_alias result;
  result.s8 = left == right;
  return result.u8;
}

__NEON_INLINE uint8x8_t vcge_s8(int8x8_t left, int8x8_t right) {
  __dave_neon64_alias result;
  result.s8 = left >= right;
  return result.u8;
}

__NEON_INLINE uint8x8_t vclt_s8(int8x8_t left, int8x8_t right) {
  __dave_neon64_alias result;
  result.s8 = left < right;
  return result.u8;
}

__NEON_INLINE uint8x8_t vcgt_s8(int8x8_t left, int8x8_t right) {
  __dave_neon64_alias result;
  result.s8 = left > right;
  return result.u8;
}

__NEON_INLINE uint8x8_t vcle_s8(int8x8_t left, int8x8_t right) {
  __dave_neon64_alias result;
  result.s8 = left <= right;
  return result.u8;
}

__NEON_INLINE uint64x1_t vreinterpret_u64_u8(uint8x8_t value) {
  __dave_neon64_alias result;
  result.u8 = value;
  return result.u64;
}

__NEON_INLINE int8x8_t vreinterpret_s8_u8(uint8x8_t value) {
  return (int8x8_t)value;
}

__NEON_INLINE uint8x8_t vreinterpret_u8_s8(int8x8_t value) {
  return (uint8x8_t)value;
}

__NEON_INLINE uint64_t vget_lane_u64(uint64x1_t value, const int lane) {
  return value[lane];
}

__NEON_INLINE uint8x16_t vld1q_u8(const uint8_t* source) {
  uint8x16_t result;
  for (int i = 0; i < 16; ++i) result[i] = source[i];
  return result;
}

__NEON_INLINE int8x16_t vld1q_s8(const int8_t* source) {
  int8x16_t result;
  for (int i = 0; i < 16; ++i) result[i] = source[i];
  return result;
}

__NEON_INLINE int32x4_t vld1q_s32(const int32_t* source) {
  int32x4_t result;
  for (int i = 0; i < 4; ++i) result[i] = source[i];
  return result;
}

__NEON_INLINE int64x2_t vreinterpretq_s64_s32(int32x4_t value) {
  return (int64x2_t)value;
}

__NEON_INLINE int64x2_t vld1q_s64(const int64_t* source) {
  int64x2_t result;
  result[0] = source[0];
  result[1] = source[1];
  return result;
}

__NEON_INLINE void vst1q_s64(int64_t* destination, int64x2_t value) {
  destination[0] = value[0];
  destination[1] = value[1];
}

__NEON_INLINE void vst1q_u8(uint8_t* destination, uint8x16_t value) {
  for (int i = 0; i < 16; ++i) destination[i] = value[i];
}

__NEON_INLINE uint8x16_t vdupq_n_u8(uint8_t value) {
  uint8x16_t result;
  for (int i = 0; i < 16; ++i) result[i] = value;
  return result;
}

__NEON_INLINE int8x16_t vdupq_n_s8(int8_t value) {
  int8x16_t result;
  for (int i = 0; i < 16; ++i) result[i] = value;
  return result;
}

__NEON_INLINE uint8x16_t vceqq_u8(uint8x16_t left, uint8x16_t right) {
  return left == right;
}

__NEON_INLINE uint8x16_t vcgtq_s8(int8x16_t left, int8x16_t right) {
  __dave_neon128_alias result;
  result.s8 = left > right;
  return result.u8;
}

__NEON_INLINE int32x4_t vaddq_s32(int32x4_t left, int32x4_t right) {
  return left + right;
}

__NEON_INLINE float32x4_t vaddq_f32(float32x4_t left, float32x4_t right) {
  return left + right;
}

__NEON_INLINE float32x4_t vmulq_f32(float32x4_t left, float32x4_t right) {
  return left * right;
}

__NEON_INLINE float64x2_t vaddq_f64(float64x2_t left, float64x2_t right) {
  return left + right;
}

__NEON_INLINE uint32x4_t vld1q_u32(const uint32_t* source) {
  uint32x4_t result;
  for (int i = 0; i < 4; ++i) result[i] = source[i];
  return result;
}

__NEON_INLINE uint64x2_t vld1q_u64(const uint64_t* source) {
  uint64x2_t result;
  result[0] = source[0];
  result[1] = source[1];
  return result;
}

__NEON_INLINE void vst1q_u32(uint32_t* destination, uint32x4_t value) {
  for (int i = 0; i < 4; ++i) destination[i] = value[i];
}

__NEON_INLINE void vst1q_u64(uint64_t* destination, uint64x2_t value) {
  destination[0] = value[0];
  destination[1] = value[1];
}

__NEON_INLINE uint32x4_t vdupq_n_u32(uint32_t value) {
  uint32x4_t result;
  for (int i = 0; i < 4; ++i) result[i] = value;
  return result;
}

__NEON_INLINE uint32x2_t vdup_n_u32(uint32_t value) {
  uint32x2_t result;
  result[0] = value;
  result[1] = value;
  return result;
}

__NEON_INLINE uint32x2_t vcreate_u32(uint64_t value) {
  uint32x2_t result;
  result[0] = (uint32_t)value;
  result[1] = (uint32_t)(value >> 32);
  return result;
}

__NEON_INLINE uint32x4_t vcombine_u32(uint32x2_t low, uint32x2_t high) {
  uint32x4_t result;
  result[0] = low[0];
  result[1] = low[1];
  result[2] = high[0];
  result[3] = high[1];
  return result;
}

__NEON_INLINE uint32x4_t vaddq_u32(uint32x4_t left, uint32x4_t right) {
  return left + right;
}

__NEON_INLINE uint64x2_t vaddq_u64(uint64x2_t left, uint64x2_t right) {
  return left + right;
}

__NEON_INLINE uint8x16_t veorq_u8(uint8x16_t left, uint8x16_t right) {
  return left ^ right;
}

__NEON_INLINE uint32x4_t veorq_u32(uint32x4_t left, uint32x4_t right) {
  return left ^ right;
}

__NEON_INLINE uint32x4_t vshlq_n_u32(uint32x4_t value, const int shift) {
  uint32x4_t result;
  for (int i = 0; i < 4; ++i) result[i] = value[i] << shift;
  return result;
}

__NEON_INLINE uint64x2_t vshrq_n_u64(uint64x2_t value, const int shift) {
  uint64x2_t result;
  for (int i = 0; i < 2; ++i) result[i] = value[i] >> shift;
  return result;
}

__NEON_INLINE uint32x4_t vsriq_n_u32(uint32x4_t dest, uint32x4_t src,
                                    const int shift) {
  uint32x4_t result;
  uint32_t keep = ~((1u << (32 - shift)) - 1u);
  for (int i = 0; i < 4; ++i) {
    result[i] = (dest[i] & keep) | (src[i] >> shift);
  }
  return result;
}

__NEON_INLINE uint32x4_t vextq_u32(uint32x4_t low, uint32x4_t high,
                                  const int index) {
  uint32x4_t result;
  for (int i = 0; i < 4; ++i) {
    int lane = i + index;
    result[i] = lane < 4 ? low[lane] : high[lane - 4];
  }
  return result;
}

__NEON_INLINE uint64x2_t vextq_u64(uint64x2_t low, uint64x2_t high,
                                  const int index) {
  uint64x2_t result;
  for (int i = 0; i < 2; ++i) {
    int lane = i + index;
    result[i] = lane < 2 ? low[lane] : high[lane - 2];
  }
  return result;
}

__NEON_INLINE uint8x16_t vextq_u8(uint8x16_t low, uint8x16_t high,
                                 const int index) {
  uint8x16_t result;
  for (int i = 0; i < 16; ++i) {
    int lane = i + index;
    result[i] = lane < 16 ? low[lane] : high[lane - 16];
  }
  return result;
}

__NEON_INLINE uint16x8_t vreinterpretq_u16_u32(uint32x4_t value) {
  return (uint16x8_t)value;
}

__NEON_INLINE uint32x4_t vreinterpretq_u32_u16(uint16x8_t value) {
  return (uint32x4_t)value;
}

__NEON_INLINE uint32x4_t vreinterpretq_u32_u8(uint8x16_t value) {
  return (uint32x4_t)value;
}

__NEON_INLINE uint8x16_t vreinterpretq_u8_u32(uint32x4_t value) {
  return (uint8x16_t)value;
}

__NEON_INLINE uint8x16_t vreinterpretq_u8_u64(uint64x2_t value) {
  return (uint8x16_t)value;
}

__NEON_INLINE uint64x2_t vreinterpretq_u64_u8(uint8x16_t value) {
  return (uint64x2_t)value;
}

__NEON_INLINE uint64x2_t vreinterpretq_u64_p64(poly64x2_t value) {
  return (uint64x2_t)value;
}

__NEON_INLINE poly64x2_t vreinterpretq_p64_u8(uint8x16_t value) {
  return (poly64x2_t)value;
}

__NEON_INLINE uint8x16_t vreinterpretq_u8_p128(poly128_t value) {
  return (uint8x16_t)value;
}

__NEON_INLINE uint16x8_t vrev32q_u16(uint16x8_t value) {
  uint16x8_t result;
  for (int i = 0; i < 8; i += 2) {
    result[i] = value[i + 1];
    result[i + 1] = value[i];
  }
  return result;
}

__NEON_INLINE uint8x16_t vrev32q_u8(uint8x16_t value) {
  uint8x16_t result;
  for (int i = 0; i < 16; i += 4) {
    result[i] = value[i + 3];
    result[i + 1] = value[i + 2];
    result[i + 2] = value[i + 1];
    result[i + 3] = value[i];
  }
  return result;
}

__NEON_INLINE uint8x16_t vrev64q_u8(uint8x16_t value) {
  uint8x16_t result;
  for (int i = 0; i < 16; i += 8) {
    for (int j = 0; j < 8; ++j) result[i + j] = value[i + 7 - j];
  }
  return result;
}

__NEON_INLINE uint8x16_t vqtbl1q_u8(uint8x16_t table, uint8x16_t indices) {
  uint8x16_t result;
  for (int i = 0; i < 16; ++i) {
    uint8_t index = indices[i];
    result[i] = index < 16 ? table[index] : 0;
  }
  return result;
}

__NEON_INLINE uint8x16_t vrbitq_u8(uint8x16_t value) {
  uint8x16_t result;
  for (int i = 0; i < 16; ++i) {
    uint8_t byte = value[i];
    uint8_t reversed = 0;
    for (int bit = 0; bit < 8; ++bit) {
      reversed = (uint8_t)((reversed << 1) | (byte & 1u));
      byte = (uint8_t)(byte >> 1);
    }
    result[i] = reversed;
  }
  return result;
}

__NEON_INLINE uint32_t vgetq_lane_u32(uint32x4_t value, const int lane) {
  return value[lane];
}

__NEON_INLINE uint64x1_t vget_low_u64(uint64x2_t value) {
  uint64x1_t result;
  result[0] = value[0];
  return result;
}

__NEON_INLINE uint64x1_t vget_high_u64(uint64x2_t value) {
  uint64x1_t result;
  result[0] = value[1];
  return result;
}

__NEON_INLINE poly64x1_t vget_low_p64(poly64x2_t value) {
  poly64x1_t result;
  result[0] = value[0];
  return result;
}

typedef struct {
  uint8x16_t val[2];
} uint8x16x2_t;

typedef struct {
  uint16x8_t val[2];
} uint16x8x2_t;

typedef struct {
  uint8x16_t val[4];
} uint8x16x4_t;

typedef struct {
  uint32x4_t val[2];
} uint32x4x2_t;

__NEON_INLINE uint16x8_t vreinterpretq_u16_u8(uint8x16_t value) {
  return (uint16x8_t)value;
}

__NEON_INLINE uint8x16_t vreinterpretq_u8_u16(uint16x8_t value) {
  return (uint8x16_t)value;
}

__NEON_INLINE uint32x4_t vreinterpretq_u32_u64(uint64x2_t value) {
  return (uint32x4_t)value;
}

__NEON_INLINE uint64x2_t vreinterpretq_u64_u32(uint32x4_t value) {
  return (uint64x2_t)value;
}

__NEON_INLINE uint64x2_t veorq_u64(uint64x2_t left, uint64x2_t right) {
  return left ^ right;
}

__NEON_INLINE uint32x4_t vmulq_u32(uint32x4_t left, uint32x4_t right) {
  return left * right;
}

__NEON_INLINE uint64x2_t vdupq_n_u64(uint64_t value) {
  uint64x2_t result;
  result[0] = value;
  result[1] = value;
  return result;
}

__NEON_INLINE uint8x8_t vshrn_n_u16(uint16x8_t value, const int shift) {
  uint8x8_t result;
  for (int i = 0; i < 8; ++i) result[i] = (uint8_t)(value[i] >> shift);
  return result;
}

__NEON_INLINE uint32x2_t vshrn_n_u64(uint64x2_t value, const int shift) {
  uint32x2_t result;
  result[0] = (uint32_t)(value[0] >> shift);
  result[1] = (uint32_t)(value[1] >> shift);
  return result;
}

__NEON_INLINE uint32x2_t vmovn_u64(uint64x2_t value) {
  uint32x2_t result;
  result[0] = (uint32_t)value[0];
  result[1] = (uint32_t)value[1];
  return result;
}

__NEON_INLINE uint8x8_t vsli_n_u8(uint8x8_t dest, uint8x8_t src,
                                 const int shift) {
  uint8x8_t result;
  uint8_t keep = (uint8_t)((1u << shift) - 1u);
  for (int i = 0; i < 8; ++i) {
    result[i] = (uint8_t)((src[i] << shift) | (dest[i] & keep));
  }
  return result;
}

__NEON_INLINE uint8x16_t vsriq_n_u8(uint8x16_t dest, uint8x16_t src,
                                   const int shift) {
  uint8x16_t result;
  uint8_t keep = (uint8_t)~((1u << (8 - shift)) - 1u);
  for (int i = 0; i < 16; ++i) {
    result[i] = (uint8_t)((dest[i] & keep) | (src[i] >> shift));
  }
  return result;
}

__NEON_INLINE uint32x2_t vget_low_u32(uint32x4_t value) {
  uint32x2_t result;
  result[0] = value[0];
  result[1] = value[1];
  return result;
}

__NEON_INLINE uint32x2_t vget_high_u32(uint32x4_t value) {
  uint32x2_t result;
  result[0] = value[2];
  result[1] = value[3];
  return result;
}

__NEON_INLINE uint64x2_t vmlal_u32(uint64x2_t acc, uint32x2_t left,
                                  uint32x2_t right) {
  uint64x2_t result;
  result[0] = acc[0] + (uint64_t)left[0] * (uint64_t)right[0];
  result[1] = acc[1] + (uint64_t)left[1] * (uint64_t)right[1];
  return result;
}

__NEON_INLINE uint16x8x2_t vld2q_u16(const uint16_t* source) {
  uint16x8x2_t result;
  for (int i = 0; i < 8; ++i) {
    result.val[0][i] = source[i * 2];
    result.val[1][i] = source[i * 2 + 1];
  }
  return result;
}

__NEON_INLINE uint8x16x4_t vld4q_u8(const uint8_t* source) {
  uint8x16x4_t result;
  for (int i = 0; i < 16; ++i) {
    result.val[0][i] = source[i * 4];
    result.val[1][i] = source[i * 4 + 1];
    result.val[2][i] = source[i * 4 + 2];
    result.val[3][i] = source[i * 4 + 3];
  }
  return result;
}

__NEON_INLINE uint8x16_t vaddq_u8(uint8x16_t left, uint8x16_t right) {
  return left + right;
}

__NEON_INLINE uint8x16_t vsubq_u8(uint8x16_t left, uint8x16_t right) {
  return left - right;
}

__NEON_INLINE uint8x16_t vqsubq_u8(uint8x16_t left, uint8x16_t right) {
  uint8x16_t result;
  for (int i = 0; i < 16; ++i) {
    result[i] = left[i] > right[i] ? (uint8_t)(left[i] - right[i]) : 0;
  }
  return result;
}

__NEON_INLINE uint8x16_t vorrq_u8(uint8x16_t left, uint8x16_t right) {
  return left | right;
}

__NEON_INLINE uint8x16_t vshrq_n_u8(uint8x16_t value, const int shift) {
  uint8x16_t result;
  for (int i = 0; i < 16; ++i) result[i] = (uint8_t)(value[i] >> shift);
  return result;
}

__NEON_INLINE uint8x16_t vcltq_u8(uint8x16_t left, uint8x16_t right) {
  uint8x16_t result;
  for (int i = 0; i < 16; ++i) result[i] = left[i] < right[i] ? 0xff : 0;
  return result;
}

__NEON_INLINE uint8x16_t vcgtq_u8(uint8x16_t left, uint8x16_t right) {
  uint8x16_t result;
  for (int i = 0; i < 16; ++i) result[i] = left[i] > right[i] ? 0xff : 0;
  return result;
}

__NEON_INLINE uint32_t vmaxvq_u32(uint32x4_t value) {
  uint32_t result = value[0];
  for (int i = 1; i < 4; ++i) {
    if (value[i] > result) result = value[i];
  }
  return result;
}

__NEON_INLINE int32x4_t vreinterpretq_s32_u8(uint8x16_t value) {
  return (int32x4_t)value;
}

__NEON_INLINE int32_t vgetq_lane_s32(int32x4_t value, const int lane) {
  return value[lane];
}

__NEON_INLINE uint8x16x2_t vld2q_u8(const uint8_t* source) {
  uint8x16x2_t result;
  for (int i = 0; i < 16; ++i) {
    result.val[0][i] = source[i * 2];
    result.val[1][i] = source[i * 2 + 1];
  }
  return result;
}

__NEON_INLINE uint8x16_t vqtbl2q_u8(uint8x16x2_t table, uint8x16_t indices) {
  uint8x16_t result;
  for (int i = 0; i < 16; ++i) {
    uint8_t index = indices[i];
    if (index < 16) {
      result[i] = table.val[0][index];
    } else if (index < 32) {
      result[i] = table.val[1][index - 16];
    } else {
      result[i] = 0;
    }
  }
  return result;
}

__NEON_INLINE uint32x4x2_t vuzpq_u32(uint32x4_t left, uint32x4_t right) {
  uint32x4x2_t result;
  result.val[0][0] = left[0];
  result.val[0][1] = left[2];
  result.val[0][2] = right[0];
  result.val[0][3] = right[2];
  result.val[1][0] = left[1];
  result.val[1][1] = left[3];
  result.val[1][2] = right[1];
  result.val[1][3] = right[3];
  return result;
}

#undef __NEON_INLINE

#endif
