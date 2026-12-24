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

#include "raycast_view.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include "game_map.h"
#include "options.h"
#include "raycast/raycast_constants.h"
#include "raycast/raycast_math.h"
#include "raycast/raycast_pixel.h"
#include "utils.h"

namespace {

void RenderSkyFlat(Bitmap& dst, const Bitmap& pan_bmp, float cam_angle, float horizon_y,
	int sky_end_y, bool use_parallax_scroll) {
	const int pan_w = pan_bmp.GetWidth();
	const int pan_h = pan_bmp.GetHeight();
	if (pan_w <= 0 || pan_h <= 0 || sky_end_y <= 0) {
		return;
	}
	const int angle_ox = static_cast<int>(std::floor((cam_angle / Raycast::kTwoPi) * static_cast<float>(pan_w)));
	const int pitch_oy = static_cast<int>(std::floor(horizon_y - static_cast<float>(dst.GetHeight()) * 0.5f));
	const int src_x = (use_parallax_scroll ? -Game_Map::Parallax::GetX() : 0) + angle_ox;
	const int src_y = (use_parallax_scroll ? -Game_Map::Parallax::GetY() : 0) - pitch_oy;
	const Rect dst_rect(0, 0, dst.GetWidth(), std::min(sky_end_y, dst.GetHeight()));
	dst.TiledBlit(src_x, src_y, pan_bmp.GetRect(), pan_bmp, dst_rect, Opacity::Opaque());
}

void RenderSkyPerspective(Bitmap& dst, const Bitmap& pan_bmp, double sky_cam_x, double sky_cam_y,
	float sky_height_base, float camera_z, float horizon_y, float focal, float dir_x, float dir_y,
	float plane_x, float plane_y, int sky_end_y, bool use_parallax_scroll,
	const Raycast::FogParams& fog) {
	const int pan_w = pan_bmp.GetWidth();
	const int pan_h = pan_bmp.GetHeight();
	if (pan_w <= 0 || pan_h <= 0 || sky_end_y <= 0) {
		return;
	}
	if (pan_bmp.pitch() < pan_w * static_cast<int>(sizeof(uint32_t))) {
		return;
	}

	const auto pf = Raycast::PixelFormatShifts::Current();
	const bool pow2_w = Raycast::IsPow2(pan_w);
	const bool pow2_h = Raycast::IsPow2(pan_h);
	const int mask_w = pan_w - 1;
	const int mask_h = pan_h - 1;

	const int screen_w = dst.GetWidth();
	const int screen_h = dst.GetHeight();
	const int dst_stride = dst.pitch() / static_cast<int>(sizeof(uint32_t));
	auto* dst_pixels = static_cast<uint32_t*>(dst.pixels());

	const int pan_stride = pan_bmp.pitch() / static_cast<int>(sizeof(uint32_t));
	const auto* pan_pixels = static_cast<const uint32_t*>(pan_bmp.pixels());

	const float sky_height = std::max(0.5f, sky_height_base - camera_z);
	const float ray_dir_x0 = dir_x - plane_x;
	const float ray_dir_y0 = dir_y - plane_y;
	const float ray_dir_x1 = dir_x + plane_x;
	const float ray_dir_y1 = dir_y + plane_y;

	const double scroll_x = use_parallax_scroll ? -static_cast<double>(Game_Map::Parallax::GetX()) : 0.0;
	const double scroll_y = use_parallax_scroll ? -static_cast<double>(Game_Map::Parallax::GetY()) : 0.0;
	double cam_px = std::fmod(sky_cam_x * static_cast<double>(TILE_SIZE) + scroll_x, static_cast<double>(pan_w));
	if (cam_px < 0.0) cam_px += static_cast<double>(pan_w);
	double cam_py = std::fmod(sky_cam_y * static_cast<double>(TILE_SIZE) + scroll_y, static_cast<double>(pan_h));
	if (cam_py < 0.0) cam_py += static_cast<double>(pan_h);

	const float inv_w_tile = Raycast::kTileSizeF / static_cast<float>(screen_w);
	const float d_ray_x = (ray_dir_x1 - ray_dir_x0) * inv_w_tile;
	const float d_ray_y = (ray_dir_y1 - ray_dir_y0) * inv_w_tile;
	const float sky_h_focal = sky_height * focal;

	int last_sky_y = -1;
	const int end_y = Utils::Clamp(sky_end_y, 0, screen_h);
	for (int y = 0; y < end_y; ++y) {
		const float denom = horizon_y - (static_cast<float>(y) + 0.5f);
		if (denom <= 0.0f) {
			break;
		}
		const float row_dist = sky_h_focal / denom;
		const uint32_t fog_t = Raycast::ComputeFogFactor(row_dist, fog);
		uint32_t* dst_row = dst_pixels + y * dst_stride;

		if (fog_t >= 256u) {
			std::fill_n(dst_row, screen_w, fog.px);
			last_sky_y = y;
			continue;
		}

		const double step_x = static_cast<double>(row_dist) * static_cast<double>(d_ray_x);
		const double step_y = static_cast<double>(row_dist) * static_cast<double>(d_ray_y);
		const double sky_x0 = cam_px + static_cast<double>(row_dist) * static_cast<double>(ray_dir_x0) * static_cast<double>(TILE_SIZE);
		const double sky_y0 = cam_py + static_cast<double>(row_dist) * static_cast<double>(ray_dir_y0) * static_cast<double>(TILE_SIZE);
		const int64_t fx_step = static_cast<int64_t>(step_x * 65536.0);
		const int64_t fy_step = static_cast<int64_t>(step_y * 65536.0);
		int64_t fx = static_cast<int64_t>(sky_x0 * 65536.0);
		int64_t fy = static_cast<int64_t>(sky_y0 * 65536.0);

		if (fog_t == 0u) {
			for (int x = 0; x < screen_w; ++x, fx += fx_step, fy += fy_step) {
				const int tx = Raycast::WrapInt(Raycast::FloorFP16(fx), pan_w, pow2_w, mask_w);
				const int ty = Raycast::WrapInt(Raycast::FloorFP16(fy), pan_h, pow2_h, mask_h);
				dst_row[x] = pan_pixels[ty * pan_stride + tx] | pf.alpha_mask;
			}
		} else {
			for (int x = 0; x < screen_w; ++x, fx += fx_step, fy += fy_step) {
				const int tx = Raycast::WrapInt(Raycast::FloorFP16(fx), pan_w, pow2_w, mask_w);
				const int ty = Raycast::WrapInt(Raycast::FloorFP16(fy), pan_h, pow2_h, mask_h);
				const uint32_t px = pan_pixels[ty * pan_stride + tx] | pf.alpha_mask;
				dst_row[x] = Raycast::BlendFogOpaqueFast(px, fog_t, fog, pf);
			}
		}
		last_sky_y = y;
	}

	// Fill any remaining sky rows below last_sky_y strictly within end_y (no smeared streaks past horizon)
	if (last_sky_y >= 0 && last_sky_y + 1 < end_y) {
		if (fog.enabled) {
			for (int y = last_sky_y + 1; y < end_y; ++y) {
				std::fill_n(dst_pixels + y * dst_stride, screen_w, fog.px);
			}
		} else {
			const uint32_t* src_row = dst_pixels + last_sky_y * dst_stride;
			for (int y = last_sky_y + 1; y < end_y; ++y) {
				std::copy_n(src_row, screen_w, dst_pixels + y * dst_stride);
			}
		}
	}
}

} // namespace

void RaycastView::RenderBackground(float horizon_y, int sky_end_y, float camera_z, float focal,
	float dir_x, float dir_y, float plane_x, float plane_y) {
	if (!bg_enabled || sky_end_y <= 0) return;

	bool is_map_parallax = false;
	BitmapRef bg_bmp = GetBackgroundBitmap(is_map_parallax);
	if (bg_bmp && bg_bmp->GetWidth() > 0 && bg_bmp->GetHeight() > 0) {
		if (sky_mode == kSkyModePerspective) {
			const auto fog = Raycast::FogParams::Create(fog_enabled, fog_color, fog_start, fog_end);
			RenderSkyPerspective(*surface, *bg_bmp, sky_cam_x, sky_cam_y, sky_height, camera_z, horizon_y,
				focal, dir_x, dir_y, plane_x, plane_y, sky_end_y, is_map_parallax, fog);
		} else {
			RenderSkyFlat(*surface, *bg_bmp, cam_angle, horizon_y, sky_end_y, is_map_parallax);
		}
	} else if (bg_color.alpha > 0) {
		surface->FillRect(Rect(0, 0, surface->GetWidth(), std::min(sky_end_y, surface->GetHeight())), bg_color);
	}
}
