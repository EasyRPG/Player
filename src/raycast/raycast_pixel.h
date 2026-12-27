/*
 * This file is part of EasyRPG Player.
 *
 * EasyRPG Player is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * EasyRPG Player is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with EasyRPG Player. If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef EP_RAYCAST_PIXEL_H
#define EP_RAYCAST_PIXEL_H

#include <algorithm>
#include <cstdint>
#include "bitmap.h"
#include "color.h"
#include "compiler.h"
#include "options.h"
#include "raycast/raycast_constants.h"
#include "raycast/raycast_math.h"
#include "utils.h"

namespace Raycast {

struct PixelFormatShifts {
	int rs = 0;
	int gs = 0;
	int bs = 0;
	int as = 0;
	uint32_t alpha_mask = 0;

	static PixelFormatShifts Current() {
		PixelFormatShifts pf;
		pf.rs = Bitmap::pixel_format.r.shift;
		pf.gs = Bitmap::pixel_format.g.shift;
		pf.bs = Bitmap::pixel_format.b.shift;
		pf.as = Bitmap::pixel_format.a.shift;
		pf.alpha_mask = 0xFFu << pf.as;
		return pf;
	}
};

struct FogParams {
	bool enabled = false;
	uint32_t r = 0;
	uint32_t g = 0;
	uint32_t b = 0;
	float start = 0.0f;
	float inv_range = 1e6f;
	uint32_t px = 0;

	static FogParams Create(bool enabled, const Color& color, float start, float end) {
		FogParams f;
		f.enabled = enabled;
		f.r = color.red;
		f.g = color.green;
		f.b = color.blue;
		f.start = start;
		f.inv_range = (end > start) ? (1.0f / (end - start)) : 1e6f;
		f.px = Bitmap::pixel_format.rgba_to_uint32_t(
			static_cast<uint8_t>(f.r), static_cast<uint8_t>(f.g), static_cast<uint8_t>(f.b), 255u);
		return f;
	}
};

EP_ALWAYS_INLINE uint32_t ShadePixelFast(uint32_t px, uint32_t shade_256, const PixelFormatShifts& pf) {
	if (shade_256 >= 256u) return px;
	const uint32_t r = (((px >> pf.rs) & 0xFFu) * shade_256) >> 8;
	const uint32_t g = (((px >> pf.gs) & 0xFFu) * shade_256) >> 8;
	const uint32_t b = (((px >> pf.bs) & 0xFFu) * shade_256) >> 8;
	const uint32_t a = (px >> pf.as) & 0xFFu;
	return (r << pf.rs) | (g << pf.gs) | (b << pf.bs) | (a << pf.as);
}

EP_ALWAYS_INLINE uint32_t ScalePremulFast(uint32_t px, uint32_t alpha_256, const PixelFormatShifts& pf) {
	if (alpha_256 >= 256u) return px;
	const uint32_t r = (((px >> pf.rs) & 0xFFu) * alpha_256) >> 8;
	const uint32_t g = (((px >> pf.gs) & 0xFFu) * alpha_256) >> 8;
	const uint32_t b = (((px >> pf.bs) & 0xFFu) * alpha_256) >> 8;
	const uint32_t a = (((px >> pf.as) & 0xFFu) * alpha_256) >> 8;
	return (r << pf.rs) | (g << pf.gs) | (b << pf.bs) | (a << pf.as);
}

EP_ALWAYS_INLINE uint32_t ComputeFogFactor(float dist, const FogParams& fog) {
	if (!fog.enabled || dist <= fog.start) return 0u;
	const float t = (dist - fog.start) * fog.inv_range;
	if (t >= 1.0f) return 256u;
	return static_cast<uint32_t>(t * 256.0f + 0.5f);
}

EP_ALWAYS_INLINE uint32_t BlendFogOpaqueFast(uint32_t px, uint32_t fog_t,
	const FogParams& fog, const PixelFormatShifts& pf) {
	const uint32_t inv_t = 256u - fog_t;
	const uint32_t r = (((px >> pf.rs) & 0xFFu) * inv_t + fog.r * fog_t) >> 8;
	const uint32_t g = (((px >> pf.gs) & 0xFFu) * inv_t + fog.g * fog_t) >> 8;
	const uint32_t b = (((px >> pf.bs) & 0xFFu) * inv_t + fog.b * fog_t) >> 8;
	const uint32_t a = (px >> pf.as) & 0xFFu;
	return (r << pf.rs) | (g << pf.gs) | (b << pf.bs) | (a << pf.as);
}

EP_ALWAYS_INLINE uint32_t BlendFogPremulFast(uint32_t px, uint32_t fog_t,
	const FogParams& fog, const PixelFormatShifts& pf) {
	const uint32_t a = (px >> pf.as) & 0xFFu;
	if (a == 255u) {
		return BlendFogOpaqueFast(px, fog_t, fog, pf);
	}
	const uint32_t inv_t = 256u - fog_t;
	const uint32_t a256 = a + (a >> 7);
	const uint32_t fr = (fog.r * a256) >> 8;
	const uint32_t fg = (fog.g * a256) >> 8;
	const uint32_t fb = (fog.b * a256) >> 8;
	const uint32_t r = (((px >> pf.rs) & 0xFFu) * inv_t + fr * fog_t) >> 8;
	const uint32_t g = (((px >> pf.gs) & 0xFFu) * inv_t + fg * fog_t) >> 8;
	const uint32_t b = (((px >> pf.bs) & 0xFFu) * inv_t + fb * fog_t) >> 8;
	return (r << pf.rs) | (g << pf.gs) | (b << pf.bs) | (a << pf.as);
}

EP_ALWAYS_INLINE uint32_t BlendPremulFast(uint32_t dst, uint32_t src, const PixelFormatShifts& pf) {
	const uint32_t sa = (src >> pf.as) & 0xFFu;
	const uint32_t inv_sa256 = 256u - (sa + (sa >> 7));
	const uint32_t r = std::min<uint32_t>(255u, ((src >> pf.rs) & 0xFFu) + ((((dst >> pf.rs) & 0xFFu) * inv_sa256) >> 8));
	const uint32_t g = std::min<uint32_t>(255u, ((src >> pf.gs) & 0xFFu) + ((((dst >> pf.gs) & 0xFFu) * inv_sa256) >> 8));
	const uint32_t b = std::min<uint32_t>(255u, ((src >> pf.bs) & 0xFFu) + ((((dst >> pf.bs) & 0xFFu) * inv_sa256) >> 8));
	const uint32_t a = std::min<uint32_t>(255u, sa + ((((dst >> pf.as) & 0xFFu) * inv_sa256) >> 8));
	return (r << pf.rs) | (g << pf.gs) | (b << pf.bs) | (a << pf.as);
}

EP_ALWAYS_INLINE void EmitAlphaPixel(
	uint32_t& dst,
	uint32_t px,
	uint32_t fog_t,
	bool apply_shade,
	uint32_t shade_256,
	const FogParams& fog,
	const PixelFormatShifts& pf) {
	const uint32_t a = px & pf.alpha_mask;
	if (a == 0u) return;

	if (fog_t >= 256u) {
		if (a == pf.alpha_mask) {
			dst = fog.px;
		} else {
			const uint32_t fpx = BlendFogPremulFast(px, 256u, fog, pf);
			dst = BlendPremulFast(dst, fpx, pf);
		}
		return;
	}

	if (apply_shade) {
		px = ShadePixelFast(px, shade_256, pf);
	}
	if (fog_t != 0u) {
		px = (a == pf.alpha_mask)
			? BlendFogOpaqueFast(px, fog_t, fog, pf)
			: BlendFogPremulFast(px, fog_t, fog, pf);
	}
	dst = (a == pf.alpha_mask) ? px : BlendPremulFast(dst, px, pf);
}

inline void DrawVerticalTexturedSpan(
	uint32_t* dst_pixels, int dst_stride,
	int x, int y0, int y1,
	float dist, float z_top, float wall_x, int side,
	const uint32_t* tex_pixels, int tex_src_x, int tex_src_y,
	int tex_w, int tex_h, int tex_stride,
	bool repeat, float world_h,
	float camera_z, float horizon_y, float inv_focal_val,
	uint32_t shade_256, const FogParams& fog, const PixelFormatShifts& pf,
	uint32_t alpha_256 = 256u) {
	if (y0 >= y1 || !tex_pixels || tex_w <= 0 || tex_h <= 0 || alpha_256 == 0u) return;

	const int tex_x = tex_src_x + Utils::Clamp(static_cast<int>(wall_x * static_cast<float>(tex_w)), 0, tex_w - 1);
	const float inv_focal = dist * inv_focal_val;
	const float v_start = z_top - (camera_z - (static_cast<float>(y0) + 0.5f - horizon_y) * inv_focal);
	const bool shade = (side == 1 && shade_256 < 256u);
	const uint32_t fog_t = ComputeFogFactor(dist, fog);
	const uint32_t* tex_col = tex_pixels + tex_x;

	if (!repeat) {
		const float inv_wh = (world_h > 1e-4f) ? (static_cast<float>(tex_h) / world_h) : static_cast<float>(tex_h);
		const int64_t v_step_fp = static_cast<int64_t>(static_cast<double>(inv_focal) * static_cast<double>(inv_wh) * 65536.0);
		int64_t v_fp = static_cast<int64_t>(static_cast<double>(v_start) * static_cast<double>(inv_wh) * 65536.0);
		for (int y = y0; y < y1; ++y, v_fp += v_step_fp) {
			const int tex_y = FloorFP16(v_fp);
			if (tex_y < 0 || tex_y >= tex_h) continue;
			uint32_t px = tex_col[(tex_src_y + tex_y) * tex_stride];
			if (alpha_256 < 256u) px = ScalePremulFast(px, alpha_256, pf);
			EmitAlphaPixel(dst_pixels[y * dst_stride + x], px, fog_t, shade, shade_256, fog, pf);
		}
	} else {
		const bool th_pow2 = IsPow2(tex_h);
		const int th_mask = tex_h - 1;
		const int64_t v_step_fp = static_cast<int64_t>(static_cast<double>(inv_focal) * static_cast<double>(tex_h) * 65536.0);
		int64_t v_fp = static_cast<int64_t>(static_cast<double>(v_start) * static_cast<double>(tex_h) * 65536.0);
		for (int y = y0; y < y1; ++y, v_fp += v_step_fp) {
			const int tex_y = WrapInt(FloorFP16(v_fp), tex_h, th_pow2, th_mask);
			uint32_t px = tex_col[(tex_src_y + tex_y) * tex_stride];
			if (alpha_256 < 256u) px = ScalePremulFast(px, alpha_256, pf);
			EmitAlphaPixel(dst_pixels[y * dst_stride + x], px, fog_t, shade, shade_256, fog, pf);
		}
	}
}

inline void DrawHorizontalTexturedSpan(
	uint32_t* dst_pixels, int dst_stride,
	int x, int y0, int y1,
	float plane_z, float ray_dir_x, float ray_dir_y,
	int map_x, int map_y,
	const uint32_t* tex_pixels, int tex_stride,
	float cam_x, float cam_y, float camera_z, float focal,
	const float* inv_d_arr, float max_dist, bool fill_fog_past_max_dist,
	const FogParams& fog, const PixelFormatShifts& pf,
	uint32_t alpha_256 = 256u) {
	if (y0 >= y1 || !tex_pixels || alpha_256 == 0u) return;

	const float dz_focal = (camera_z - plane_z) * focal;
	const float rdx_t = ray_dir_x * kTileSizeF;
	const float rdy_t = ray_dir_y * kTileSizeF;
	const float base_x = (cam_x - static_cast<float>(map_x)) * kTileSizeF;
	const float base_y = (cam_y - static_cast<float>(map_y)) * kTileSizeF;

	for (int y = y0; y < y1; ++y) {
		const float id = inv_d_arr[y];
		if (id == 0.0f) continue;
		const float row_dist = dz_focal * id;
		if (row_dist <= 0.0f) continue;
		if (row_dist > max_dist) {
			if (fill_fog_past_max_dist && fog.enabled) {
				dst_pixels[y * dst_stride + x] = fog.px;
			}
			continue;
		}
		const int tx = Utils::Clamp(static_cast<int>(base_x + row_dist * rdx_t), 0, TILE_SIZE - 1);
		const int ty = Utils::Clamp(static_cast<int>(base_y + row_dist * rdy_t), 0, TILE_SIZE - 1);
		uint32_t px = tex_pixels[ty * tex_stride + tx];
		if (alpha_256 < 256u) px = ScalePremulFast(px, alpha_256, pf);
		const uint32_t fog_t = ComputeFogFactor(row_dist, fog);
		EmitAlphaPixel(dst_pixels[y * dst_stride + x], px, fog_t, false, 256u, fog, pf);
	}
}

} // namespace Raycast

#endif
