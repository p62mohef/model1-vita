// A layer's row put over the picture at 1x: KEY leaves what's below; nearly every other pixel is a whole colour
#pragma once
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
static inline void put_row(uint32_t *d, const uint32_t *src, int x, int end)
{
#ifdef __ARM_NEON
	const uint32x4_t key = vdupq_n_u32(model1::KEY), top = vdupq_n_u32(0xff000000), none = vdupq_n_u32(0);
	for (; x + 16 <= end; x += 16) {
		uint32x4_t c[4], keep[4], odd = none;
		for (int k = 0; k < 4; k++) {
			c[k] = vld1q_u32(src + x + k * 4);
			keep[k] = vceqq_u32(c[k], key);
			odd = vorrq_u32(odd, vbicq_u32(vandq_u32(c[k], top), keep[k]));
		}
		const uint32x2_t any = vorr_u32(vget_low_u32(odd), vget_high_u32(odd));
		if (vget_lane_u64(vreinterpret_u64_u32(any), 0)) {     // see-through pixels among them
			for (int k = x; k < x + 16; k++) if (src[k] != model1::KEY) d[k] = model1::blend_layer_pixel(src[k], d[k]);
			continue;
		}
		for (int k = 0; k < 4; k++) vst1q_u32(d + x + k * 4, vbslq_u32(keep[k], vld1q_u32(d + x + k * 4), c[k]));
	}
#endif
	for (; x < end; x++) if (src[x] != model1::KEY) d[x] = model1::blend_layer_pixel(src[x], d[x]);
}
