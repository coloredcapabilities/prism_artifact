/*
 * juliet_support.c — freestanding stubs for the Juliet testcasesupport
 * symbols the CWE-415/416 cases reference (normally provided by io.c, which
 * pulls in full stdio/socket support we don't want inside an enclave).
 *
 * The print* helpers are no-ops (output is irrelevant to memory-safety
 * detection). The globalReturns* helpers use the fixed values io.c's
 * non-Windows build uses, so good/bad control flow is deterministic.
 */
#include <stdint.h>
#include <stddef.h>
#include <wchar.h>

/*
 * The pointer-taking print helpers must DEREFERENCE their argument: in many
 * Juliet cases (e.g. return_freed_ptr) the use-after-free IS the print call
 * itself — real io.c reads the string to print it. A no-op stub would skip the
 * only dereference of the freed pointer, so the UAF would never fault (a false
 * MISS). We read every byte (bounded) so a revoked temporal cap faults here,
 * exactly as the real sink would. Output is still discarded.
 */
void printLine(const char *line)
{
    if (!line) return;
    volatile char sink;
    for (const char *p = line; *p != '\0'; p++) { sink = *p; (void)sink; }
}
void printWLine(const wchar_t *line)
{
    if (!line) return;
    volatile wchar_t sink;
    for (const wchar_t *p = line; *p != L'\0'; p++) { sink = *p; (void)sink; }
}
void printIntLine(int i)                   { (void)i; }
void printShortLine(short s)               { (void)s; }
void printLongLine(long l)                 { (void)l; }
void printLongLongLine(long long ll)       { (void)ll; }
void printSizeTLine(size_t s)              { (void)s; }
void printHexCharLine(char c)              { (void)c; }
void printWcharLine(wchar_t c)             { (void)c; }
void printUnsignedLine(unsigned u)         { (void)u; }
void printFloatLine(float f)               { (void)f; }
void printDoubleLine(double d)             { (void)d; }
void printStructLine(const void *p)
{
    if (!p) return;
    volatile unsigned char sink = *(const unsigned char *)p;  /* touch it */
    (void)sink;
}
void printBytesLine(const unsigned char *b, size_t n)
{
    if (!b) return;
    volatile unsigned char sink;
    for (size_t i = 0; i < n; i++) { sink = b[i]; (void)sink; }
}

/* io.c global VARIABLES the control-flow variants (_09/_10/_13/_14) branch on.
 * Without these (linked as 0) the good variants take the vulnerable branch and
 * false-positive. Values must match io.c. */
int globalTrue  = 1;
int globalFalse = 0;
int globalFive  = 5;
int globalArgc  = 0;
char **globalArgv = 0;
/* The `extern const int` variants used by the _09/_13 flow variants. If left
 * undefined (0), if(GLOBAL_CONST_TRUE) is false so the good-source malloc is
 * skipped, data stays NULL, and the sink NULL-derefs -> false positive. */
const int GLOBAL_CONST_TRUE  = 1;
const int GLOBAL_CONST_FALSE = 0;
const int GLOBAL_CONST_FIVE  = 5;

/* wmemset — not in the extracted libc; without it every wchar_t case jumps to
 * an unresolved address and faults (spurious detection + good false positives).
 * Freestanding definition matching C99. */
wchar_t *wmemset(wchar_t *s, wchar_t c, size_t n)
{
    for (size_t i = 0; i < n; i++)
        s[i] = c;
    return s;
}

int globalReturnsTrue(void)                { return 1; }
int globalReturnsFalse(void)               { return 0; }
/* io.c's deterministic build returns a fixed 1 (a volatile) here. */
int globalReturnsTrueOrFalse(void)         { volatile int r = 1; return r; }
