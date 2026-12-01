/* arm_prelude.h -- included first in every ARM compile */
#pragma once
#include <stdlib.h>
#include <string.h>
#ifdef __cplusplus
#include <cstdlib>
#include <cstring>
#endif
#define LUSX_AUDIO_AS_UPSTREAM 1
#include <stdint.h>
#include <time.h>
/* the Xbox build's cycle counters, on the clock (nanoseconds) */
static inline unsigned long long arm_rdtsc(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000000ull + (unsigned long long)ts.tv_nsec;
}
#define __builtin_ia32_rdtsc() arm_rdtsc()
