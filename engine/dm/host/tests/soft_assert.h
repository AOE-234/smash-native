// Included first in every host test (Makefile CLANG): a check that fails prints itself and ends the test with exit code 1. C's own assert ends it with an abort, for which macOS writes a crash report.
// assert.h is read again at every #include, so its handler is replaced, not the macro. An abort of the host's own code (die) stays one
#ifndef __ASSEMBLER__
#pragma once
#include <stdio.h>
#include <unistd.h>
#ifdef __cplusplus
extern "C"
#endif
__attribute__((weak, noreturn)) void soft_assert_failed(const char *func, const char *file, int line, const char *what) {
    fflush(stdout); fprintf(stderr, "%s:%d: %s: the check failed: %s\n", file, line, func, what); _exit(1);
}
#define __assert_rtn soft_assert_failed
#endif
