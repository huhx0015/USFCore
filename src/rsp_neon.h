/* SPDX-License-Identifier: MIT */
/*
 * What the sound processor's vector code asks of ARM's NEON that the translation header it
 * brings (sse2neon, MIT, as of the submodule's commit) lacks. Included before every file of an
 * ARM build that defines USE_SSE2NEON (the compiler's -include), so that the submodule stays as
 * published. This library's own file.
 */
#ifndef USF_CORE_RSP_NEON_H
#define USF_CORE_RSP_NEON_H

#include "sse2neon/SSE2NEON.h"

static inline __m128i _mm_cmplt_epi16(__m128i a, __m128i b) {
    return (__m128i)vcltq_s16((int16x8_t)a, (int16x8_t)b);
}

#endif
