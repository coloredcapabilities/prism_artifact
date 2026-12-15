/* Provide __thread_locale as a TLS symbol (single-threaded — value unused) */
    .section .tbss,"awT",@nobits
    .globl __thread_locale
    .type __thread_locale, @tls_object
    .p2align 4
__thread_locale:
    .zero 16
    .size __thread_locale, 16
