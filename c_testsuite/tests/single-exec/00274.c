#include <arm_neon.h>
#include <stdio.h>
#include <stdint.h>

int main(void) {
  uint8_t bytes[16];
  for (int i = 0; i < 16; ++i) bytes[i] = (uint8_t)i;
  uint8x16_t v = vld1q_u8(bytes);
  uint16x8_t w = vreinterpretq_u16_u8(v);
  uint8x8_t n = vshrn_n_u16(w, 0);
  if (n[0] != 0 || n[1] != 2) return 1;

  uint16_t pairs[16];
  for (int i = 0; i < 16; ++i) pairs[i] = (uint16_t)(i + 1);
  uint16x8x2_t d = vld2q_u16(pairs);
  if (d.val[0][0] != 1 || d.val[1][0] != 2) return 2;

  uint32x4_t a = {1, 2, 3, 4};
  uint32x4_t b = {5, 6, 7, 8};
  uint32x4x2_t u = vuzpq_u32(a, b);
  if (u.val[0][0] != 1 || u.val[0][1] != 3 || u.val[1][0] != 2) return 3;

  puts("ok");
  return 0;
}
