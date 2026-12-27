//
//  cxx_tls_stubs.c
//  libc
//
//  Compatibility hooks for binaries linked against the old TLS ABI.
//  Those programs call __davecc_tls_thread_init, which then calls these
//  *_impl functions. New translation units register constructors through
//  __davecc_tls_register instead, so the stubs stay empty unless an older
//  object still supplies a strong definition.
//

void __davecc_tls_thread_init_impl(void) __attribute__((weak));
void __davecc_tls_thread_fini_impl(void) __attribute__((weak));

void __davecc_tls_thread_init_impl(void) {}

void __davecc_tls_thread_fini_impl(void) {}
