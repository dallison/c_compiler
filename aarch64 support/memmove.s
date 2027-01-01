//
//  memmove.s
//  aarch64 support
//
//  Overlap-safe copy.  Forward copies reuse memcpy.  Backward copies use
//  the same 128-bit SIMD loads and stores, walking from the end.
//

.text

.global memmove
.type memmove, @function

// void *memmove(void *dest, const void *src, size_t n);
memmove:
	cbz x2, .Lmemmove_return
	cmp x0, x1
	b.eq .Lmemmove_return
	// Forward is safe when dest <= src or dest >= src + n.
	b.ls .Lmemmove_forward
	add x3, x1, x2
	cmp x0, x3
	b.hs .Lmemmove_forward

	mov x3, x0
	add x0, x0, x2
	add x1, x1, x2
	// Align both ends before the first backward Q access (SCTLR.A).
	cmp x2, #16
	b.lo .Lmemmove_back_bytes
	eor x4, x0, x1
	tst x4, #15
	b.ne .Lmemmove_back_bytes
.Lmemmove_align:
	tst x0, #15
	b.eq .Lmemmove_aligned
	ldrb w4, [x1, #-1]!
	strb w4, [x0, #-1]!
	sub x2, x2, #1
	b .Lmemmove_align
.Lmemmove_aligned:
	cmp x2, #64
	b.lo .Lmemmove_back16

.Lmemmove_back64:
	sub x0, x0, #64
	sub x1, x1, #64
	ldr q0, [x1]
	ldr q1, [x1, #16]
	ldr q2, [x1, #32]
	ldr q3, [x1, #48]
	str q0, [x0]
	str q1, [x0, #16]
	str q2, [x0, #32]
	str q3, [x0, #48]
	sub x2, x2, #64
	cmp x2, #64
	b.hs .Lmemmove_back64

.Lmemmove_back16:
	cmp x2, #16
	b.lo .Lmemmove_back_bytes
	sub x0, x0, #16
	sub x1, x1, #16
	ldr q0, [x1]
	str q0, [x0]
	sub x2, x2, #16
	b .Lmemmove_back16

.Lmemmove_back_bytes:
	cbz x2, .Lmemmove_back_done
.Lmemmove_back_byte:
	ldrb w4, [x1, #-1]!
	strb w4, [x0, #-1]!
	subs x2, x2, #1
	b.ne .Lmemmove_back_byte

.Lmemmove_back_done:
	mov x0, x3
	ret

.Lmemmove_forward:
	b memcpy

.Lmemmove_return:
	ret
