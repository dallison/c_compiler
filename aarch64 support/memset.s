//
//  memset.s
//  aarch64 support
//
//  Fill memory with a byte duplicated across a 128-bit SIMD register.
//

.text

.global memset
.type memset, @function

// void *memset(void *s, int c, size_t n);
// s in x0, c in w1, n in x2.
memset:
	mov x3, x0
	and w1, w1, #255
	// Peel at most 15 bytes before using Q stores with SCTLR.A set.
	cmp x2, #16
	b.lo .Lmemset_bytes
.Lmemset_align:
	tst x0, #15
	b.eq .Lmemset_aligned
	strb w1, [x0], #1
	sub x2, x2, #1
	b .Lmemset_align
.Lmemset_aligned:
	dup v0.16b, w1
	cmp x2, #64
	b.lo .Lmemset_tail16

.Lmemset_64:
	str q0, [x0]
	str q0, [x0, #16]
	str q0, [x0, #32]
	str q0, [x0, #48]
	add x0, x0, #64
	sub x2, x2, #64
	cmp x2, #64
	b.hs .Lmemset_64

.Lmemset_tail16:
	cmp x2, #16
	b.lo .Lmemset_bytes
	str q0, [x0], #16
	sub x2, x2, #16
	b .Lmemset_tail16

.Lmemset_bytes:
	cbz x2, .Lmemset_done
.Lmemset_byte:
	strb w1, [x0], #1
	subs x2, x2, #1
	b.ne .Lmemset_byte

.Lmemset_done:
	mov x0, x3
	ret
