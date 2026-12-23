//
//  daveos_tls_static.s
//  aarch64 support
//
//  Single-module __tls_get_addr for fully static DaveOS executables.
//  Dynamic programs get the multi-module version from ld-daveos; this
//  object belongs only in libcdaveos.a.
//

.text

.global __tls_get_addr
.type __tls_get_addr, @function

// x0 = &tls_index { module, offset }.  TPIDR_EL0 + TCB + offset.
__tls_get_addr:
	mrs x1, tpidr_el0
	ldr x2, [x0, #8]
	add x0, x1, #16
	add x0, x0, x2
	ret
