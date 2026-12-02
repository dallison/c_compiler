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

.global __builtin_return_address
.type __builtin_return_address, @function
__builtin_return_address:
	mov x0, #0
	ret

// __tls_get_addr is provided by the dynamic linker (ld-daveos): the static
// TLS layout spans the main and every DSO, so the module id must be honored.
