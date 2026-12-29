//
//  daveos_syscall.s
//  aarch64 support
//
//  DaveOS native SVC ABI (Linux aarch64 convention): number in x8.
//

.text

.global syscall
.type syscall, @function

// long syscall(long n, ...);
syscall:
	mov x8, x0
	mov x0, x1
	mov x1, x2
	mov x2, x3
	mov x3, x4
	mov x4, x5
	mov x5, x6
	svc #0
	ret

// Like syscall(), but the child resumes on a different stack. Keep the
// five clone arguments in their ABI registers; no C locals survive the SVC
// in the child. The stack contains the callback and its argument.
.global __davecc_clone_start
.type __davecc_clone_start, @function
__davecc_clone_start:
	mov x11, x0
	mov x8, #220
	svc #0
	cbnz x0, .Lclone_parent
	// A CLONE_VM helper shares the parent's libc state, even without
	// CLONE_THREAD. Never reset that state as if this were fork().
	tbnz x11, #8, .Lclone_call
	bl __davecc_cancel_fork_child
.Lclone_call:
	ldp x9, x0, [sp], #16
	blr x9
	mov x8, #93
	svc #0
	brk #0
.Lclone_parent:
	ret

.global __builtin_return_address
.type __builtin_return_address, @function
__builtin_return_address:
	mov x0, #0
	ret

// __tls_get_addr is provided by the dynamic linker (ld-daveos): the static
// TLS layout spans the main and every DSO, so the module id must be honored.
