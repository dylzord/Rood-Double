#pragma once

#include <arm_neon.h>

#include <cstring>

// The raster loops use the same SSE2 lane numbering and rounding on ARM64.
using __m128i = int16x8_t;
using __m128d = float64x2_t;
inline __m128i _mm_setzero_si128() { return vdupq_n_s16(0); }
inline __m128i _mm_set1_epi16(int x) {
  return vdupq_n_s16(static_cast<int16_t>(x));
}
inline __m128i _mm_set1_epi32(int x) {
  return vreinterpretq_s16_s32(vdupq_n_s32(x));
}
inline __m128i _mm_set_epi32(int d, int c, int b, int a) {
  return vreinterpretq_s16_s32(int32x4_t{a, b, c, d});
}
inline __m128d _mm_set_pd(double b, double a) { return {a, b}; }
inline __m128d _mm_set1_pd(double x) { return vdupq_n_f64(x); }
inline __m128d _mm_add_pd(__m128d a, __m128d b) { return vaddq_f64(a, b); }
inline __m128d _mm_mul_pd(__m128d a, __m128d b) { return vmulq_f64(a, b); }
inline __m128i _mm_cvttpd_epi32(__m128d x) {
  return vreinterpretq_s16_s32(
      vcombine_s32(vmovn_s64(vcvtq_s64_f64(x)), vdup_n_s32(0)));
}
inline __m128i _mm_unpacklo_epi64(__m128i a, __m128i b) {
  return vcombine_s16(vget_low_s16(a), vget_low_s16(b));
}
inline __m128i _mm_loadu_si128(const __m128i* p) {
  __m128i x;
  std::memcpy(&x, p, sizeof(x));
  return x;
}
inline void _mm_storeu_si128(__m128i* p, __m128i x) {
  std::memcpy(p, &x, sizeof(x));
}
inline void _mm_store_si128(__m128i* p, __m128i x) { _mm_storeu_si128(p, x); }
inline __m128i _mm_loadl_epi64(const __m128i* p) {
  __m128i x{};
  std::memcpy(&x, p, 8);
  return x;
}
inline void _mm_storel_epi64(__m128i* p, __m128i x) { std::memcpy(p, &x, 8); }
inline __m128i _mm_and_si128(__m128i a, __m128i b) { return vandq_s16(a, b); }
inline __m128i _mm_or_si128(__m128i a, __m128i b) { return vorrq_s16(a, b); }
inline __m128i _mm_xor_si128(__m128i a, __m128i b) { return veorq_s16(a, b); }
inline __m128i _mm_andnot_si128(__m128i a, __m128i b) {
  return vbicq_s16(b, a);
}
inline __m128i _mm_min_epi16(__m128i a, __m128i b) { return vminq_s16(a, b); }
inline __m128i _mm_max_epi16(__m128i a, __m128i b) { return vmaxq_s16(a, b); }
inline __m128i _mm_add_epi16(__m128i a, __m128i b) { return vaddq_s16(a, b); }
inline __m128i _mm_sub_epi16(__m128i a, __m128i b) { return vsubq_s16(a, b); }
inline __m128i _mm_mullo_epi16(__m128i a, __m128i b) { return vmulq_s16(a, b); }
inline __m128i _mm_add_epi32(__m128i a, __m128i b) {
  return vreinterpretq_s16_s32(
      vaddq_s32(vreinterpretq_s32_s16(a), vreinterpretq_s32_s16(b)));
}
inline __m128i _mm_sub_epi32(__m128i a, __m128i b) {
  return vreinterpretq_s16_s32(
      vsubq_s32(vreinterpretq_s32_s16(a), vreinterpretq_s32_s16(b)));
}
inline __m128i _mm_cmpeq_epi32(__m128i a, __m128i b) {
  return vreinterpretq_s16_u32(
      vceqq_s32(vreinterpretq_s32_s16(a), vreinterpretq_s32_s16(b)));
}
inline __m128i _mm_packs_epi32(__m128i a, __m128i b) {
  return vcombine_s16(vqmovn_s32(vreinterpretq_s32_s16(a)),
                      vqmovn_s32(vreinterpretq_s32_s16(b)));
}
#define _mm_srli_epi16(x, n) \
  vreinterpretq_s16_u16(vshrq_n_u16(vreinterpretq_u16_s16(x), n))
#define _mm_slli_epi16(x, n) vshlq_n_s16(x, n)
#define _mm_srai_epi16(x, n) vshrq_n_s16(x, n)
#define _mm_srli_epi32(x, n) \
  vreinterpretq_s16_u32(vshrq_n_u32(vreinterpretq_u32_s16(x), n))
#define _mm_slli_epi32(x, n) \
  vreinterpretq_s16_s32(vshlq_n_s32(vreinterpretq_s32_s16(x), n))
inline __m128i _mm_castsi128_ps(__m128i x) { return x; }
inline int _mm_movemask_ps(__m128i x) {
  const auto signs = vreinterpretq_u32_s16(x);
  return ((signs[0] >> 31) | ((signs[1] >> 31) << 1) | ((signs[2] >> 31) << 2) |
          ((signs[3] >> 31) << 3));
}

