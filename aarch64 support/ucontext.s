//
//  ucontext.s
//  aarch64 support
//
//  Cooperative user context. Offsets match ucontext_t / mcontext_t in
//  libc/include/ucontext.h for aarch64 (checked by daveos_ucontext_layout_ok):
//    uc_sigmask at 40 (128 bytes), uc_mcontext at 176 (16-byte aligned).
//    mcontext: regs[0] at 8, sp at 256, pc at 264, pstate (NZCV) at 272.
//  Saved x0 is 0 so a restored getcontext or swapcontext returns 0.
//  x16 and x17 are scratch and are not restored.
//

.text

.global getcontext
.type getcontext, @function
.global setcontext
.type setcontext, @function
.global swapcontext
.type swapcontext, @function
.global __ucontext_start
.type __ucontext_start, @function

// int getcontext(ucontext_t* ucp);
getcontext:
	cbz x0, .Lucontext_einval
	mov x16, x0
	mov x10, x30
	add x9, x0, #176
	bl .Lsave_mcontext
	stp x10, x16, [sp, #-16]!
	mov x0, #0
	mov x1, #0
	add x2, x16, #40
	bl sigprocmask
	ldp x30, x16, [sp], #16
	mov x0, #0
	ret

// int setcontext(const ucontext_t* ucp);
setcontext:
	cbz x0, .Lucontext_einval
	mov x19, x0
	mov x0, #2
	add x1, x19, #40
	mov x2, #0
	bl sigprocmask
	add x0, x19, #176
	b .Lset_mcontext

// int swapcontext(ucontext_t* oucp, const ucontext_t* ucp);
swapcontext:
	cbz x0, .Lucontext_einval
	cbz x1, .Lucontext_einval
	mov x16, x0
	mov x17, x1
	mov x10, x30
	add x9, x0, #176
	bl .Lsave_mcontext
	mov x19, x16
	mov x20, x17
	mov x0, #0
	mov x1, #0
	add x2, x19, #40
	bl sigprocmask
	mov x0, #2
	add x1, x20, #40
	mov x2, #0
	bl sigprocmask
	add x0, x20, #176
	b .Lset_mcontext

// func returns here. x19 is uc_link, preserved by the callee.
__ucontext_start:
	cbz x19, .Lucontext_exit
	mov x0, x19
	b setcontext
.Lucontext_exit:
	mov x0, #0
	b exit

.Lucontext_einval:
	b ucontext_einval

// x9 = mcontext*, x10 = pc to record, sp = sp to record.
// Returns with ret. Does not clobber x10 or x16.
.Lsave_mcontext:
	str xzr, [x9, #0]
	str xzr, [x9, #8]
	str x1, [x9, #16]
	stp x2, x3, [x9, #24]
	stp x4, x5, [x9, #40]
	stp x6, x7, [x9, #56]
	stp x8, x9, [x9, #72]
	stp x10, x11, [x9, #88]
	stp x12, x13, [x9, #104]
	stp x14, x15, [x9, #120]
	stp x16, x17, [x9, #136]
	stp x18, x19, [x9, #152]
	stp x20, x21, [x9, #168]
	stp x22, x23, [x9, #184]
	stp x24, x25, [x9, #200]
	stp x26, x27, [x9, #216]
	stp x28, x29, [x9, #232]
	str x10, [x9, #248]
	mov x11, sp
	str x11, [x9, #256]
	str x10, [x9, #264]
	mrs x11, nzcv
	str x11, [x9, #272]
	ret

// x0 = mcontext*. Does not return.
.Lset_mcontext:
	mov x16, x0
	ldr x17, [x16, #272]
	msr nzcv, x17
	ldr x17, [x16, #264]
	ldr x15, [x16, #256]
	mov sp, x15
	ldr x0, [x16, #8]
	ldr x1, [x16, #16]
	ldp x2, x3, [x16, #24]
	ldp x4, x5, [x16, #40]
	ldp x6, x7, [x16, #56]
	ldp x8, x9, [x16, #72]
	ldp x10, x11, [x16, #88]
	ldp x12, x13, [x16, #104]
	ldp x14, x15, [x16, #120]
	ldp x18, x19, [x16, #152]
	ldp x20, x21, [x16, #168]
	ldp x22, x23, [x16, #184]
	ldp x24, x25, [x16, #200]
	ldp x26, x27, [x16, #216]
	ldp x28, x29, [x16, #232]
	ldr x30, [x16, #248]
	br x17
