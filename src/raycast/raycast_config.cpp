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
#include "options.h"
#include "player.h"
#include "raycast/raycast_constants.h"
#include "raycast/raycast_math.h"
#include "utils.h"

void RaycastView::SetMoveType(int new_move_type) {
	move_type = new_move_type;
}

void RaycastView::SetSkyMode(int new_sky_mode) {
	sky_mode = (new_sky_mode == kSkyModePerspective) ? kSkyModePerspective : kSkyModeFlat;
}

void RaycastView::SetSkyHeight(float height) {
	sky_height = std::max(0.5f, height);
}

void RaycastView::SetSkyPitchScroll(bool enabled) {
	sky_pitch_scroll = enabled;
}

void RaycastView::SetUseMapParallax(bool enabled) {
	use_map_parallax = enabled;
}

void RaycastView::SetClipBillboardsAtHorscan(bool enabled) {
	clip_billboards_at_horscan = enabled;
}

void RaycastView::SetFov(int fov_deg) {
	const int clamped = Utils::Clamp(fov_deg <= 0 ? kDefaultFovDeg : fov_deg, Raycast::kMinFovDeg, Raycast::kMaxFovDeg);
	fov_rad = static_cast<float>(clamped) * Raycast::kDegToRad;
}

void RaycastView::SetPlayerVisible(bool visible) {
	player_visible = visible;
}

void RaycastView::SetPlayerHeight(float height) {
	hero_height = std::max(0.05f, height);
}

void RaycastView::SetFreeFacing(bool enabled) {
	free_facing = enabled;
}

void RaycastView::SetSpritePixelMatch(bool enabled) {
	sprite_pixel_match = enabled;
}

void RaycastView::SetTargetMode(TargetMode mode) {
	if (mode == target_mode) {
		return;
	}
	if (mode == TargetMode::None) {
		free_x = cam_x;
		free_y = cam_y;
		free_z = ComputeCameraZ();
		free_z_relative = false;
		free_yaw_rad = cam_angle;
	} else if (mode == TargetMode::Point) {
		point_x = player_x;
		point_y = player_y;
		point_z = 0.0f;
		point_z_relative = true;
		point_yaw_rad = cam_angle;
	}
	target_mode = mode;
}

void RaycastView::SetTargetPosition(float x, float y, float z, bool z_relative) {
	point_x = x;
	point_y = y;
	point_z = z;
	point_z_relative = z_relative;
}

void RaycastView::SetCameraPosition(float x, float y, float z, bool z_relative) {
	switch (target_mode) {
	case TargetMode::None:
		free_x = x;
		free_y = y;
		free_z = z;
		free_z_relative = z_relative;
		break;
	case TargetMode::Point:
		point_off_x = x;
		point_off_y = y;
		point_off_z = z;
		point_cam_z_relative = z_relative;
		break;
	case TargetMode::Player:
	default:
		follow_off_x = x;
		follow_off_y = y;
		follow_off_z = z;
		follow_z_relative = z_relative;
		break;
	}
}

void RaycastView::SetCameraAngle(float angle_deg) {
	const float rad = Raycast::NormalizeAngle(angle_deg * Raycast::kDegToRad);
	switch (target_mode) {
	case TargetMode::None:
		free_yaw_rad = rad;
		break;
	case TargetMode::Point:
		point_yaw_rad = rad;
		break;
	case TargetMode::Player:
	default:
		follow_yaw_rad = rad;
		break;
	}
}

void RaycastView::RotateCameraTo(float angle_deg) {
	SetCameraAngle(angle_deg);
	if (target_mode == TargetMode::Player) {
		cam_angle = Raycast::NormalizeAngle(heading_angle + follow_yaw_rad);
	} else {
		const float rad = (target_mode == TargetMode::Point) ? point_yaw_rad : free_yaw_rad;
		heading_angle = rad;
		cam_angle = rad;
	}
}

void RaycastView::RotateCameraBy(float delta_deg) {
	const float delta_rad = delta_deg * Raycast::kDegToRad;
	switch (target_mode) {
	case TargetMode::None:
		free_yaw_rad = Raycast::NormalizeAngle(free_yaw_rad + delta_rad);
		heading_angle = free_yaw_rad;
		cam_angle = free_yaw_rad;
		break;
	case TargetMode::Point:
		point_yaw_rad = Raycast::NormalizeAngle(point_yaw_rad + delta_rad);
		heading_angle = point_yaw_rad;
		cam_angle = point_yaw_rad;
		break;
	case TargetMode::Player:
	default:
		follow_yaw_rad = Raycast::NormalizeAngle(follow_yaw_rad + delta_rad);
		cam_angle = Raycast::NormalizeAngle(heading_angle + follow_yaw_rad);
		break;
	}
}

void RaycastView::MoveCameraForward(float dist) {
	if (target_mode == TargetMode::None) {
		free_x += dist * std::cos(free_yaw_rad);
		free_y += dist * std::sin(free_yaw_rad);
		if (IsLoopHorizontal()) free_x = Raycast::WrapCoord(free_x, map_w);
		if (IsLoopVertical()) free_y = Raycast::WrapCoord(free_y, map_h);
	} else if (target_mode == TargetMode::Point) {
		point_x += dist * std::cos(point_yaw_rad);
		point_y += dist * std::sin(point_yaw_rad);
		if (IsLoopHorizontal()) point_x = Raycast::WrapCoord(point_x, map_w);
		if (IsLoopVertical()) point_y = Raycast::WrapCoord(point_y, map_h);
	}
}

void RaycastView::MoveCamera(float dist, float angle_deg) {
	const float rad = angle_deg * Raycast::kDegToRad;
	if (target_mode == TargetMode::None) {
		free_x += dist * std::cos(rad);
		free_y += dist * std::sin(rad);
		if (IsLoopHorizontal()) free_x = Raycast::WrapCoord(free_x, map_w);
		if (IsLoopVertical()) free_y = Raycast::WrapCoord(free_y, map_h);
	} else if (target_mode == TargetMode::Point) {
		point_x += dist * std::cos(rad);
		point_y += dist * std::sin(rad);
		if (IsLoopHorizontal()) point_x = Raycast::WrapCoord(point_x, map_w);
		if (IsLoopVertical()) point_y = Raycast::WrapCoord(point_y, map_h);
	}
}

void RaycastView::SetCameraPitch(float pitch_deg) {
	pitch_rad = Utils::Clamp(pitch_deg, Raycast::kMinPitchDeg, Raycast::kMaxPitchDeg) * Raycast::kDegToRad;
}

void RaycastView::SetHorizonOffset(float offset_px) {
	horizon_offset_px = offset_px;
}

void RaycastView::SetHorizonScanline(int y) {
	horizon_scanline = y;
}

void RaycastView::SetFocalScale(float scale_x, float scale_y) {
	focal_scale_x = std::max(0.05f, scale_x);
	focal_scale_y = std::max(0.05f, scale_y);
}

void RaycastView::SetSpriteScale(float scale_x, float scale_y) {
	sprite_scale_x = std::max(0.05f, scale_x);
	sprite_scale_y = std::max(0.05f, scale_y);
}

void RaycastView::SetCameraGlobalSpriteOffset(float off_x, float off_y) {
	global_obj_off_x = off_x;
	global_obj_off_y = off_y;
}

void RaycastView::SetMaxRayDistance(float dist) {
	max_ray_dist = std::max(4.0f, dist);
}

void RaycastView::SetSideShade(float factor) {
	const float clamped = Utils::Clamp(factor, 0.0f, 1.0f);
	side_shade_256 = static_cast<uint32_t>(clamped * 256.0f + 0.5f);
}

void RaycastView::SetFogEnabled(bool enabled) {
	fog_enabled = enabled;
}

void RaycastView::SetFogColor(const Color& color) {
	fog_color = color;
}

void RaycastView::SetFogRange(float start_dist, float end_dist) {
	fog_start = std::max(0.0f, start_dist);
	fog_end = std::max(fog_start + 0.01f, end_dist);
}

void RaycastView::SetMaxStepHeight(float height) {
	max_step_height = std::max(0.05f, height);
}

void RaycastView::SetPlayerRadius(float radius) {
	player_radius = Utils::Clamp(radius, 0.05f, 0.49f);
}

void RaycastView::SetLegacyTerrainRules(bool enabled) {
	if (legacy_terrain_rules != enabled) {
		legacy_terrain_rules = enabled;
		cells_dirty = true;
	}
}

void RaycastView::SetDefaultUpperTileMode(UpperTileMode mode) {
	if (default_upper_mode != mode) {
		default_upper_mode = mode;
		cells_dirty = true;
	}
}

float RaycastView::GetCameraAngleDeg() const {
	return Raycast::NormalizeAngle(cam_angle) * Raycast::kRadToDeg;
}

void RaycastView::SetWrapMode(WrapMode mode) {
	wrap_mode = mode;
}

void RaycastView::SetBackgroundEnabled(bool enabled) {
	bg_enabled = enabled;
}

void RaycastView::SetBackgroundImage(std::string_view filename) {
	if (bg_image_name != filename) {
		bg_image_name = std::string(filename);
	}
}

void RaycastView::ClearBackgroundImage() {
	bg_image_name.clear();
}

void RaycastView::SetBackgroundColor(const Color& color) {
	bg_color = color;
}

void RaycastView::SetBoundaryTile(int lower_tile_idx) {
	if (boundary_source != BoundarySource::LowerTileIdx || boundary_tile_idx != lower_tile_idx) {
		boundary_source = BoundarySource::LowerTileIdx;
		boundary_tile_idx = lower_tile_idx;
		boundary_dirty = true;
	}
}

void RaycastView::SetBoundaryMapTile(int map_x, int map_y) {
	if (boundary_source != BoundarySource::MapTile ||
		boundary_map_x != map_x ||
		boundary_map_y != map_y) {
		boundary_source = BoundarySource::MapTile;
		boundary_map_x = map_x;
		boundary_map_y = map_y;
		boundary_dirty = true;
	}
}

void RaycastView::SetBoundaryImage(std::string_view filename, bool transparent) {
	if (boundary_source != BoundarySource::ImageFile ||
		boundary_image_name != filename ||
		boundary_image_transparent != transparent) {
		boundary_source = BoundarySource::ImageFile;
		boundary_image_name = std::string(filename);
		boundary_image_transparent = transparent;
		boundary_dirty = true;
	}
}

void RaycastView::SetBoundaryHeight(float height) {
	has_boundary_height = true;
	boundary_height = height;
}

void RaycastView::ClearBoundaryHeight() {
	has_boundary_height = false;
	boundary_height = default_height;
}

void RaycastView::ClearBoundaryTexture() {
	boundary_source = BoundarySource::None;
	boundary_tex.reset();
	boundary_px = nullptr;
	boundary_w = 0;
	boundary_h = 0;
	boundary_stride = 0;
	boundary_dirty = false;
}

void RaycastView::SwapTile(int old_lower_idx, int new_lower_idx) {
	if (old_lower_idx == new_lower_idx) {
		tile_swaps.erase(old_lower_idx);
	} else {
		tile_swaps[old_lower_idx] = new_lower_idx;
	}
	cells_dirty = true;
}

void RaycastView::ClearTileSwaps() {
	if (!tile_swaps.empty()) {
		tile_swaps.clear();
		cells_dirty = true;
	}
}

void RaycastView::SetSpriteOverride(std::string tag, SpriteOverride ov) {
	sprite_overrides[std::move(tag)] = std::move(ov);
}

bool RaycastView::HasSpriteOverride(std::string_view tag) const {
	return sprite_overrides.find(std::string(tag)) != sprite_overrides.end();
}

void RaycastView::SetSpritePosition(std::string_view tag, float x, float y) {
	if (auto it = sprite_overrides.find(std::string(tag)); it != sprite_overrides.end()) {
		it->second.world_x = x;
		it->second.world_y = y;
		it->second.has_world_pos = true;
	}
}

void RaycastView::MoveSprite(std::string_view tag, float dx, float dy) {
	if (auto it = sprite_overrides.find(std::string(tag)); it != sprite_overrides.end()) {
		it->second.world_x += dx;
		it->second.world_y += dy;
		it->second.has_world_pos = true;
	}
}

void RaycastView::SetSpriteGraphic(std::string_view tag, std::string_view filename) {
	if (auto it = sprite_overrides.find(std::string(tag)); it != sprite_overrides.end()) {
		it->second.filename = std::string(filename);
	}
}

void RaycastView::SetSpriteVisible(std::string_view tag, bool visible) {
	if (auto it = sprite_overrides.find(std::string(tag)); it != sprite_overrides.end()) {
		it->second.visible = visible;
	}
}

void RaycastView::SetSpriteZ(std::string_view tag, float z, bool z_relative) {
	if (auto it = sprite_overrides.find(std::string(tag)); it != sprite_overrides.end()) {
		it->second.z = z;
		it->second.z_relative = z_relative;
	}
}

void RaycastView::SetSpriteScale(std::string_view tag, float scale_x, float scale_y) {
	if (auto it = sprite_overrides.find(std::string(tag)); it != sprite_overrides.end()) {
		it->second.scale_x = std::max(0.05f, scale_x);
		it->second.scale_y = std::max(0.05f, scale_y);
	}
}

void RaycastView::SetSpriteOpacity(std::string_view tag, int opacity) {
	if (auto it = sprite_overrides.find(std::string(tag)); it != sprite_overrides.end()) {
		it->second.opacity = Utils::Clamp(opacity, 0, 255);
	}
}

void RaycastView::RemoveSpriteOverride(std::string_view tag) {
	sprite_overrides.erase(std::string(tag));
}

void RaycastView::ClearSpriteOverrides() {
	sprite_overrides.clear();
}

void RaycastView::SetHeroSpriteOverride(SpriteOverride ov) {
	ov.event_id = 0;
	hero_override = std::move(ov);
	has_hero_override = true;
}

void RaycastView::ClearHeroSpriteOverride() {
	has_hero_override = false;
	hero_override = {};
}

void RaycastView::SetEventSpriteOverride(int event_id, SpriteOverride ov) {
	if (event_id == 0) {
		SetHeroSpriteOverride(std::move(ov));
		return;
	}
	if (event_id < 0) {
		return;
	}
	ov.event_id = event_id;
	event_overrides[event_id] = std::move(ov);
}

void RaycastView::RemoveEventSpriteOverride(int event_id) {
	if (event_id == 0) {
		ClearHeroSpriteOverride();
		return;
	}
	event_overrides.erase(event_id);
}

void RaycastView::ResetConfig() {
	enabled = true;
	move_type = kMoveTypeGrid;
	target_mode = TargetMode::Player;
	wrap_mode = WrapMode::Auto;
	default_upper_mode = UpperTileMode::Auto;
	sky_mode = kSkyModeFlat;
	sky_height = 4.0f;
	sky_pitch_scroll = true;
	use_map_parallax = true;
	clip_billboards_at_horscan = true;
	fov_rad = static_cast<float>(kDefaultFovDeg) * Raycast::kDegToRad;
	player_visible = false;
	free_facing = false;

	follow_off_x = 0.0f;
	follow_off_y = 0.0f;
	follow_off_z = 0.5f;
	follow_z_relative = true;
	follow_yaw_rad = 0.0f;

	point_x = 0.0f;
	point_y = 0.0f;
	point_z = 0.0f;
	point_z_relative = true;
	point_yaw_rad = 0.0f;
	point_off_x = 0.0f;
	point_off_y = -3.0f;
	point_off_z = 2.0f;
	point_cam_z_relative = true;

	free_x = 0.0f;
	free_y = 0.0f;
	free_z = 0.5f;
	free_z_relative = false;
	free_yaw_rad = 0.0f;

	pitch_rad = 0.0f;
	horizon_offset_px = 0.0f;
	horizon_scanline = -1;
	focal_scale_x = 1.0f;
	focal_scale_y = 1.0f;
	sprite_scale_x = 1.0f;
	sprite_scale_y = 1.0f;
	global_obj_off_x = 0.0f;
	global_obj_off_y = 0.0f;
	max_ray_dist = 48.0f;
	side_shade_256 = 192u;
	fog_enabled = false;
	fog_color = Color{ 0, 0, 0, 255 };
	fog_start = 12.0f;
	fog_end = 48.0f;
	max_step_height = 0.45f;
	player_radius = 0.28f;
	legacy_terrain_rules = true;
	bg_enabled = true;
	bg_image_name.clear();
	bg_color = Color{ 0, 0, 0, 0 };
	ClearBoundaryTexture();
	ClearBoundaryHeight();
	ClearTileSwaps();
	ClearSpriteOverrides();
	ClearHeroSpriteOverride();
	event_overrides.clear();
	terrain_heights.clear();
	lower_tile_rules.clear();
	upper_tile_rules.clear();
	tile_overrides.clear();
	heightmap_grid.clear();
	has_heightmap_grid = false;
	default_height = 0.0f;
	hero_height = 0.9f;
	event_height = 0.9f;
	sprite_pixel_match = false;
	composite_rules.clear();
	composite_instances.clear();
	custom_bitmap_cache.clear();
	cells_dirty = true;
	textures_dirty = true;
}
