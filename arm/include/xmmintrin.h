/* xmmintrin.h -- the few SSE operations libultraship's interpreter uses, on NEON */
#pragma once
#include <arm_neon.h>
#include <math.h>
typedef float32x4_t __m128;
static inline __m128 _mm_loadu_ps(const float* p) { return vld1q_f32(p); }
static inline void _mm_storeu_ps(float* p, __m128 v) { vst1q_f32(p, v); }
static inline __m128 _mm_set1_ps(float f) { return vdupq_n_f32(f); }
static inline __m128 _mm_set_ss(float f) { return vsetq_lane_f32(f, vdupq_n_f32(0.0f), 0); }
static inline __m128 _mm_add_ps(__m128 a, __m128 b) { return vaddq_f32(a, b); }
static inline __m128 _mm_mul_ps(__m128 a, __m128 b) { return vmulq_f32(a, b); }
static inline int _mm_cvt_ss2si(__m128 a) { return (int)lrintf(vgetq_lane_f32(a, 0)); }
