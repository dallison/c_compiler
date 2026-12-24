//
//  cxx_tls_stubs.c
//  libc
//
//  Kept for runtime source lists that build this object separately. TLS
//  callbacks are registered from .init_array; there are no process-wide
//  weak symbols to supply when a program has no dynamic thread_local objects.
//
