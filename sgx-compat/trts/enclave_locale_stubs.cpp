#include <stddef.h>

extern "C" {

/* Opaque locale type — enclave always uses the global locale */
struct _xlocale { int unused; };
static struct _xlocale __global_locale_storage = { 0 };
static struct _xlocale __C_locale_storage      = { 0 };

/* All xlocale global category pointers — point to global locale stub */
void *__xlocale_global_locale = &__global_locale_storage;
void *__xlocale_C_locale        = &__C_locale_storage;
void *__xlocale_global_ctype    = &__global_locale_storage;
void *__xlocale_global_messages = &__global_locale_storage;
void *__xlocale_global_monetary = &__global_locale_storage;
void *__xlocale_global_numeric  = &__global_locale_storage;
void *__xlocale_global_time     = &__global_locale_storage;

/* uselocale — always return global locale, ignore argument */
void *uselocale(void *loc)
{
    (void)loc;
    return &__global_locale_storage;
}

/* freelocale — no-op inside enclave */
void freelocale(void *loc)
{
    (void)loc;
}

/* newlocale — return global locale, ignore arguments */
void *newlocale(int mask, const char *locale, void *base)
{
    (void)mask;
    (void)locale;
    (void)base;
    return &__global_locale_storage;
}

/* __thread_locale is provided as a TLS symbol in tls_stub.S */

/* __runes_for_locale — return null, no rune support in enclave */
void *__runes_for_locale(void *loc, int *narcs)
{
    (void)loc;
    if (narcs) *narcs = 0;
    return nullptr;
}

// localeconv_l — return basic C locale numeric formatting 
static struct {
    char *decimal_point;
    char *thousands_sep;
    char *grouping;
    char *int_curr_symbol;
    char *currency_symbol;
    char *mon_decimal_point;
    char *mon_thousands_sep;
    char *mon_grouping;
    char *positive_sign;
    char *negative_sign;
    char int_frac_digits;
    char frac_digits;
    char p_cs_precedes;
    char p_sep_by_space;
    char n_cs_precedes;
    char n_sep_by_space;
    char p_sign_posn;
    char n_sign_posn;
} __c_lconv = {
    (char *)".", (char *)"",  (char *)"",
    (char *)"",  (char *)"",  (char *)".",
    (char *)"",  (char *)"",  (char *)"",
    (char *)"-",
    127, 127, 127, 127, 127, 127, 127, 127
};
void *localeconv_l(void *loc)
{
    (void)loc;
    return &__c_lconv;
}
/**/

}
