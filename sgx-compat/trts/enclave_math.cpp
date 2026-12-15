/*
 * Minimal math library for freestanding enclaves
 * No libc dependencies - designed for -nostdlib compilation
 */

#include <stdint.h>
#include <stddef.h>

/* IEEE 754 double manipulation */
typedef union {
    double d;
    uint64_t u;
    struct {
        uint64_t mantissa : 52;
        uint64_t exponent : 11;
        uint64_t sign : 1;
    } parts;
} double_bits;

/* Absolute value - clear sign bit */
__attribute__((visibility("hidden")))
double fabs(double x) {
    double_bits db;
    db.d = x;
    db.parts.sign = 0;
    return db.d;
}

/* Square root using Newton-Raphson iteration */
__attribute__((visibility("hidden")))
double sqrt(double x) {
    if (x < 0.0) {
        return 0.0 / 0.0; /* NaN */
    }
    if (x == 0.0) {
        return 0.0;
    }

    /* Initial guess using bit manipulation */
    double_bits db;
    db.d = x;

    /* Halve the exponent for rough sqrt estimate */
    int64_t exp = (int64_t)db.parts.exponent - 1023;
    db.parts.exponent = (uint64_t)((exp / 2) + 1023);

    double guess = db.d;

    /* Newton-Raphson: x_{n+1} = 0.5 * (x_n + x / x_n) */
    /* 6 iterations gives ~15 digits of precision */
    for (int i = 0; i < 6; i++) {
        guess = 0.5 * (guess + x / guess);
    }

    return guess;
}

/* Natural logarithm approximation for (1+x) where |x| < 1 */
static double ln_1plus(double x) {
    /* Taylor series: ln(1+x) = x - x^2/2 + x^3/3 - x^4/4 + ... */
    double sum = 0.0;
    double term = x;
    double x_pow = x;

    for (int n = 1; n <= 20; n++) {
        sum += term / (double)n;
        x_pow *= -x;
        term = x_pow;

        /* Early exit if term becomes negligible */
        if (fabs(term) < 1e-15) {
            break;
        }
    }

    return sum;
}

/* Natural logarithm using range reduction */
static double ln(double x) {
    if (x <= 0.0) {
        return 0.0 / 0.0; /* NaN */
    }
    if (x == 1.0) {
        return 0.0;
    }

    double_bits db;
    db.d = x;

    /* Extract exponent */
    int64_t exp = (int64_t)db.parts.exponent - 1023;

    /* Normalize mantissa to [1, 2) */
    db.parts.exponent = 1023;
    double m = db.d;

    /* Reduce to [0.5, 1) for better convergence */
    if (m >= 1.414213562373095) { /* sqrt(2) */
        m *= 0.5;
        exp++;
    }

    /* ln(x) = ln(m * 2^exp) = ln(m) + exp * ln(2) */
    double result = ln_1plus(m - 1.0);
    result += (double)exp * 0.693147180559945309417; /* ln(2) */

    return result;
}

/* Exponential function using Taylor series */
static double exp(double x) {
    if (x == 0.0) {
        return 1.0;
    }

    /* Handle negative exponents */
    int negative = 0;
    if (x < 0.0) {
        x = -x;
        negative = 1;
    }

    /* Range reduction: exp(x) = exp(x - k*ln(2)) * 2^k */
    const double ln2 = 0.693147180559945309417;
    int k = (int)(x / ln2 + 0.5);
    x -= (double)k * ln2;

    /* Taylor series: exp(x) = 1 + x + x^2/2! + x^3/3! + ... */
    double sum = 1.0;
    double term = 1.0;

    for (int n = 1; n <= 20; n++) {
        term *= x / (double)n;
        sum += term;

        if (fabs(term) < 1e-15) {
            break;
        }
    }

    /* Multiply by 2^k using bit manipulation */
    double_bits db;
    db.d = sum;
    db.parts.exponent += k;
    sum = db.d;

    if (negative) {
        return 1.0 / sum;
    }

    return sum;
}

/* Power function: x^y */
__attribute__((visibility("hidden")))
double pow(double x, double y) {
    /* Special cases */
    if (y == 0.0) {
        return 1.0;
    }
    if (x == 0.0) {
        return 0.0;
    }
    if (x == 1.0) {
        return 1.0;
    }

    /* Fast path for integer powers (common in k-means) */
    double y_int = (double)(int64_t)y;
    if (y == y_int && fabs(y) < 1000.0) {
        int64_t n = (int64_t)y;
        int negative = 0;

        if (n < 0) {
            n = -n;
            negative = 1;
        }

        /* Special case: x^2 (very common in distance calculations) */
        if (n == 2) {
            return x * x;
        }

        /* Binary exponentiation for integer powers */
        double result = 1.0;
        double base = x;

        while (n > 0) {
            if (n & 1) {
                result *= base;
            }
            base *= base;
            n >>= 1;
        }

        if (negative) {
            return 1.0 / result;
        }

        return result;
    }

    /* General case: x^y = exp(y * ln(x)) */
    if (x < 0.0) {
        return 0.0 / 0.0; /* NaN for negative base with non-integer exponent */
    }

    return exp(y * ln(x));
}
