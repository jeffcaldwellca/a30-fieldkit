#ifndef FK_T_H
#define FK_T_H
#include <stdio.h>
#include <string.h>

typedef void (*t_fn)(void);
void t_register(const char *name, t_fn fn);
extern int t_failed;

#define TEST(name) \
    static void name(void); \
    __attribute__((constructor)) static void reg_##name(void) { t_register(#name, name); } \
    static void name(void)

#define T_FAIL(...) do { t_failed = 1; fprintf(stderr, "    %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); return; } while (0)
#define T_ASSERT(c) do { if (!(c)) T_FAIL("assert failed: %s", #c); } while (0)
#define T_EQ_INT(a, b) do { long long _a = (long long)(a), _b = (long long)(b); \
    if (_a != _b) T_FAIL("%s == %lld, expected %lld", #a, _a, _b); } while (0)
#define T_EQ_STR(a, b) do { const char *_a = (a), *_b = (b); \
    if (!_a || !_b || strcmp(_a, _b) != 0) T_FAIL("%s ==\n\"%s\"\n    expected\n\"%s\"", #a, _a ? _a : "(null)", _b ? _b : "(null)"); } while (0)
#define T_CONTAINS(hay, needle) do { const char *_h = (hay), *_n = (needle); \
    if (!_h || !strstr(_h, _n)) T_FAIL("%s does not contain \"%s\"", #hay, _n); } while (0)
#endif
