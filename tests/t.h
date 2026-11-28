#pragma once
#include <stdio.h>

static int t_failures = 0;
static int t_tests = 0;

#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
    t_failures++; } } while (0)

#define RUN(fn) do { t_tests++; fn(); } while (0)

#define T_MAIN_END(name) do { \
    if (t_failures) { printf("%s: %d check(s) FAILED\n", name, t_failures); return 1; } \
    printf("%s: all passed (%d tests)\n", name, t_tests); return 0; } while (0)
