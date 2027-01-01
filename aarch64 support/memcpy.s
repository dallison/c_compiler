//
//  memcpy.s
//  aarch64 support
//
//  Q accesses must be naturally aligned when SCTLR.A is set. Peel a
//  shared prefix, or copy bytes if the two alignments cannot coincide.
//

.text

.global memcpy
.type memcpy, @function

// void *memcpy(void *dest, const void *src, size_t n);
// dest in x0, src in x1, n in x2.
memcpy:
	mov x3, x0
	cmp x2, #16
	b.lo .Lmemcpy_bytes
	eor x4, x0, x1
	tst x4, #15
	b.ne .Lmemcpy_bytes
.Lmemcpy_align:
	tst x0, #15
	b.eq .Lmemcpy_aligned
	ldrb w4, [x1], #1
	strb w4, [x0], #1
	sub x2, x2, #1
	b .Lmemcpy_align
.Lmemcpy_aligned:
	cmp x2, #64
	b.lo .Lmemcpy_tail16

.Lmemcpy_64:
	ldr q0, [x1]
	ldr q1, [x1, #16]
	ldr q2, [x1, #32]
	ldr q3, [x1, #48]
	str q0, [x0]
	str q1, [x0, #16]
	str q2, [x0, #32]
	str q3, [x0, #48]
	add x0, x0, #64
	add x1, x1, #64
	sub x2, x2, #64
	cmp x2, #64
	b.hs .Lmemcpy_64

.Lmemcpy_tail16:
	cmp x2, #16
	b.lo .Lmemcpy_bytes
	ldr q0, [x1], #16
	str q0, [x0], #16
	sub x2, x2, #16
	b .Lmemcpy_tail16

.Lmemcpy_bytes:
	cbz x2, .Lmemcpy_done
.Lmemcpy_byte:
	ldrb w4, [x1], #1
	strb w4, [x0], #1
	subs x2, x2, #1
	b.ne .Lmemcpy_byte

.Lmemcpy_done:
	mov x0, x3
	ret
