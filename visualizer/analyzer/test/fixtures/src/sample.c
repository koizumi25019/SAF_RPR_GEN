#include "sample.h"
extern int ccadical_solve(void *solver);
static int local(int value) { return value + 1; }
static int (*table[2])(int);
/* Table references are addresses, never direct calls. */
static void init_table(void) { table[0] = worker; table[1] = local; }
int worker(int value) {
    const char *s = "recursive(123) // string";
    (void)s;
    /* recursive(7); */
    return local(value) + ccadical_solve(0);
}
int recursive(int n) {
    return n ? recursive(n - 1) : 0;
}
static int pair_b(int n);
static int pair_a(int n) { return n ? pair_b(n - 1) : 0; }
static int pair_b(int n) { return n ? pair_a(n - 1) : 0; }
int indirect(int n) { init_table(); return (*table[n % 2])(n); }
