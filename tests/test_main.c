#include "t.h"
#include <stdlib.h>

#define T_MAX 512
static struct { const char *name; t_fn fn; } tests[T_MAX];
static int ntests;
int t_failed;

void t_register(const char *name, t_fn fn) {
    if (ntests < T_MAX) { tests[ntests].name = name; tests[ntests].fn = fn; ntests++; }
}

int main(int argc, char **argv) {
    int fails = 0, ran = 0;
    for (int i = 0; i < ntests; i++) {
        if (argc > 1 && !strstr(tests[i].name, argv[1])) continue;
        t_failed = 0;
        tests[i].fn();
        ran++;
        printf("%s %s\n", t_failed ? "FAIL" : "ok  ", tests[i].name);
        fails += t_failed;
    }
    printf("\n%d/%d passed\n", ran - fails, ran);
    return fails ? 1 : 0;
}
