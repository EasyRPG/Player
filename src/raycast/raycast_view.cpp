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
#include "game_map.h"
#include "game_screen.h"
#include "game_system.h"
#include "main_data.h"
#include "raycast/raycast_constants.h"
#include "raycast/raycast_math.h"
#include "scene.h"
#include "scene_map.h"
#include "utils.h"

RaycastView::RaycastView(int move_type)
	: move_type(move_type),
	fov_rad(static_cast<float>(kDefaultFovDeg) * Raycast::kDegToRad) {
	EnsureSurface();
	RebuildMapData();
}

void RaycastView::Update() {
	auto scene_base = Scene::Find(Scene::Map);
	if (!scene_base) return;
	auto& scene = static_cast<Scene_Map&>(*scene_base);

	EnsureSurface();
	if (surface->bpp() != 4) return;

	if (cached_map_id != Game_Map::GetMapId() || cached_chipset_id != Game_Map::GetChipset()) {
		RebuildMapData();
	} else {
		// Detect dynamic map tile rewrites (Maniac_RewriteMap) or TileSubstitution
		if (!cells_dirty &&
			(cached_lower_data != Game_Map::GetMapDataDown() ||
				cached_upper_data != Game_Map::GetMapDataUp() ||
				cached_lower_subs != Game_Map::GetTilesLayer(0) ||
				cached_upper_subs != Game_Map::GetTilesLayer(1))) {
			cells_dirty = true;
		}
		if (cells_dirty) {
			RebuildCellHeights();
		}
	}

	// Detect screen tone changes so cached tile textures stay in sync
	const Tone cur_tone = Main_Data::game_screen ? Main_Data::game_screen->GetTone() : Tone();
	if (cur_tone != cached_tone) {
		cached_tone = cur_tone;
		InvalidateTileCaches();
	}

	const uint32_t frames = Main_Data::game_system ? static_cast<uint32_t>(Main_Data::game_system->GetFrameCounter()) : 0u;
	const int anim_c = static_cast<int>((frames / 6) % 4);
	const int anim_speed = std::max(1, Game_Map::GetAnimationSpeed());
	int anim_ab = static_cast<int>(frames / anim_speed);
	if (Game_Map::GetAnimationType()) {
		anim_ab %= 3;
	} else {
		anim_ab %= 4;
		if (anim_ab == 3) anim_ab = 1;
	}
	const bool anim_c_changed = (anim_c != cached_anim_c);
	const bool anim_ab_changed = (anim_ab != cached_anim_ab);
	if (textures_dirty || anim_c_changed || anim_ab_changed) {
		cached_anim_c = anim_c;
		cached_anim_ab = anim_ab;
		RefreshCellTextures(scene, anim_c_changed, anim_ab_changed);
	}

	if (boundary_dirty) {
		RefreshBoundaryTexture(scene);
	}

	SyncCamera();

	RefreshWallEvents(scene, frames, Raycast::AngleToDirection(cam_angle));

	RenderScene(scene, frames);
}

void RaycastView::RenderScene(Scene_Map& scene, uint32_t frames) {
	const int screen_w = surface->GetWidth();
	const int screen_h = surface->GetHeight();
	const int dst_stride = surface->pitch() / static_cast<int>(sizeof(uint32_t));
	auto* dst_pixels = static_cast<uint32_t*>(surface->pixels());

	const float plane_len = ComputeEffectivePlaneLen();
	const float focal = ComputeFocal();
	const float camera_z = ComputeCameraZ();
	const float horizon_y = static_cast<float>(screen_h) * 0.5f + std::tan(pitch_rad) * focal + horizon_offset_px;
	const float dir_x = std::cos(cam_angle);
	const float dir_y = std::sin(cam_angle);
	const float plane_x = -dir_y * plane_len;
	const float plane_y = dir_x * plane_len;

	for (int y = 0; y < screen_h; ++y) {
		const float d = (static_cast<float>(y) + 0.5f) - horizon_y;
		inv_denom_table[y] = (std::fabs(d) > 1e-4f) ? (1.0f / d) : 0.0f;
	}

	if (++visit_stamp == 0) {
		std::fill(upper_visited.begin(), upper_visited.end(), 0);
		visit_stamp = 1;
	}
	billboard_entries.clear();
	trans_draws.clear();

	const float bnd_h = has_boundary_height ? boundary_height : default_height;
	const bool bnd_flat = (!has_boundary_height || std::fabs(boundary_height - default_height) < 1e-4f);
	const bool use_fast_flat = (is_flat_map && bnd_flat && wall_events.empty() && map_w > 0 && map_h > 0);
	const bool loop_h = IsLoopHorizontal();
	const bool loop_v = IsLoopVertical();
	const bool has_boundary = (boundary_px != nullptr && boundary_w > 0 && boundary_h > 0);

	const int horizon_floor_y = Utils::Clamp(static_cast<int>(std::floor(horizon_y + 0.5f)), 0, screen_h);
	const int floor_clip_top = (horizon_scanline >= 0) ? Utils::Clamp(horizon_scanline, 0, screen_h) : 0;

	// Guarantee sky fills behind any region not provably covered by opaque floor/boundary/fog
	const bool unbounded_void = (!loop_h || !loop_v) && (!has_boundary || camera_z <= bnd_h);
	const bool sky_visible_below_horizon =
		has_any_skip_wall || unbounded_void || (!fog_enabled && !use_fast_flat);

	int auto_sky_end_y = sky_visible_below_horizon ? screen_h : horizon_floor_y;
	if (!sky_visible_below_horizon && use_fast_flat && !fog_enabled && camera_z > default_height) {
		const int flat_far_y = static_cast<int>(std::ceil(horizon_y + (camera_z - default_height) * focal / max_ray_dist));
		auto_sky_end_y = std::max(auto_sky_end_y, std::min(screen_h, flat_far_y));
	}

	const int sky_end_y = (horizon_scanline >= 0)
		? std::max(auto_sky_end_y, floor_clip_top)
		: auto_sky_end_y;

	bool is_map_parallax = false;
	const bool has_ready_bg = bg_enabled && (GetBackgroundBitmap(is_map_parallax) != nullptr || bg_color.alpha == 255);
	const bool floor_missing = (map_w <= 0 || map_h <= 0) || (use_fast_flat && camera_z <= default_height);
	if (!has_ready_bg || (floor_missing && sky_end_y < screen_h)) {
		surface->Clear();
	}

	RenderBackground(horizon_y, sky_end_y, camera_z, focal, dir_x, dir_y, plane_x, plane_y);

	if (map_w <= 0 || map_h <= 0) {
		return;
	}

	if (use_fast_flat) {
		std::fill(col_span_counts.begin(), col_span_counts.end(), 0);
		RenderFlatFloor(dst_pixels, dst_stride, screen_w, screen_h,
			floor_clip_top, camera_z, horizon_y, focal, dir_x, dir_y, plane_x, plane_y);
	} else {
		RenderColumns(scene, dst_pixels, dst_stride, screen_w, screen_h,
			floor_clip_top, horizon_floor_y, camera_z, horizon_y, focal, dir_x, dir_y, plane_x, plane_y);
	}

	const float denom = plane_x * dir_y - dir_x * plane_y;
	if (std::fabs(denom) >= 1e-6f) {
		RenderBillboards(scene, dst_pixels, dst_stride, screen_w, screen_h,
			floor_clip_top, camera_z, horizon_y, focal, dir_x, dir_y, plane_x, plane_y,
			1.0f / denom, frames, use_fast_flat);
	}
}
