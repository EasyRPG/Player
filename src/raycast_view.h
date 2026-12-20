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

#ifndef EP_RAYCAST_VIEW_H
#define EP_RAYCAST_VIEW_H

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "bitmap.h"

class Scene_Map;

class RaycastView {
public:
	static constexpr int kMoveTypeDisabled = -1;
	static constexpr int kMoveTypeGrid = 0;
	static constexpr int kMoveTypeFree = 1;

	static constexpr int kSkyModeFlat = 0;
	static constexpr int kSkyModePerspective = 1;

	static constexpr int kDefaultFovDeg = 90;

	enum class CameraMode {
		FollowPlayer,
		Manual
	};

	enum class UpperTileMode {
		Auto,
		Billboard,
		Extrude,
		Ceiling,
		WallHang,
		FloorFlat,
		Skip
	};

	struct LowerTileRule {
		bool has_height = false;
		float height = 0.0f;
		int side_tile = -1;
		bool skip_wall = false;
	};

	struct StackedBillboard {
		int tile = 0;
		float z = 0.0f;
		float height = 1.0f;
		float shift_x = 0.0f;
		float shift_y = 0.0f;
		float depth_bias = 0.0f;
		bool has_height = false;
	};

	struct UpperTileRule {
		UpperTileMode mode = UpperTileMode::Auto;
		float z = 0.0f;
		bool z_relative = true;
		float height = 1.0f;
		float shift_x = 0.0f;
		float shift_y = 0.0f;
		float depth_bias = 0.0f;
		bool square_tile = true;
		std::vector<StackedBillboard> stack;
		bool repeat = false;
		uint8_t face_mask = 0x0F;
		bool has_height = false;

	};

	struct HeightOverride {
		bool has_height = false;
		float height = 0.0f;
		int side_tile = -1;
		bool skip_wall = false;
	};

	explicit RaycastView(int move_type = kMoveTypeGrid);

	void SetMoveType(int move_type);
	int GetMoveType() const { return move_type; }

	void SetSkyMode(int sky_mode);
	int GetSkyMode() const { return sky_mode; }

	void SetFov(int fov_deg);
	void SetThirdPerson(bool enabled);

	bool ApplyJsonConfig(std::string_view json_str);
#ifdef HAVE_NLOHMANN_JSON
	bool ApplyJsonConfig(const void* ordered_json_ptr);
#endif

	void Update();
	BitmapRef GetBitmap() const { return surface; }

private:
	enum class WallEventKind {
		SolidTile,
		Door,
		SolidSprite
	};

	struct WallEvent {
		int x = 0;
		int y = 0;
		int event_id = 0;
		WallEventKind kind = WallEventKind::SolidTile;
	};

	struct ShiftedUpperCell {
		int rx = 0;
		int ry = 0;
		int upper_idx = 0;
	};

	struct CellData {
		float floor_h = 0.0f;
		float solid_top = 0.0f;
		float extrude_top = 0.0f;
		float ceil_z = 1.0f;
		int lower_idx = 0;
		int upper_idx = 0;
		int side_tile_idx = -1;
		bool has_extrude = false;
		bool has_ceiling = false;
		bool has_upper_bb = false;
		bool skip_wall = false;
		bool has_wall_hang = false;
		bool has_floor_flat = false;
		bool upper_opaque = true;
		float wall_hang_z = 0.0f;
		bool wall_hang_z_rel = true;
		float wall_hang_h = 1.0f;
		bool wall_hang_repeat = false;
		uint8_t wall_hang_faces = 0x0F;
		float floor_flat_z = 0.0f;
		bool floor_flat_z_rel = true;

		// Cached raw pointers (refreshed only on map load / JSON change / anim tick)
		const uint32_t* lower_px = nullptr;
		int lower_stride = 0;
		const uint32_t* side_px = nullptr;
		int side_stride = 0;
		const uint32_t* upper_px = nullptr;
		int upper_stride = 0;
	};

	struct ColumnSpan {
		float depth = 0.0f;
		int y_top = 0;
		int y_bottom = 0;
	};

	struct Billboard {
		float world_x = 0.0f;
		float world_y = 0.0f;
		float z_offset = 0.0f;
		float height_scale = 1.0f;
		float min_depth = 0.1f;
		float depth_bias = 0.0f;
		int layer_order = 0;
		BitmapRef texture;
		bool square_tile = false;
	};

	struct ElevBillboard : Billboard {
		float depth = 0.0f;
	};

	void EnsureSurface();
	void RebuildMapData();
	void RebuildCellHeights();
	void RefreshCellTextures(Scene_Map& scene);
	void SyncCamera();
	void UpdateFreeMovement();

	float ComputeCameraZ() const;
	float ComputeHorizonY(int screen_h) const;
	float ComputeThirdPersonOffset(float origin_x, float origin_y, float angle) const;

	bool IsValidCell(int x, int y) const;
	int WrapCellX(int x) const;
	int WrapCellY(int y) const;
	const CellData* GetCell(int x, int y) const;
	const WallEvent* GetWallEventAt(int x, int y) const;

	int GetLowerTileIndex(int x, int y, const std::vector<uint8_t>& lower_subs) const;
	int GetUpperTileIndex(int x, int y, const std::vector<uint8_t>& upper_subs) const;

	BitmapRef GetTileTexture(Scene_Map& scene, int x, int y, int layer);
	BitmapRef GetChipsetLowerTexture(int lower_idx);
	BitmapRef GetChipsetUpperTexture(int upper_idx);

	void PushColumnSpan(int x, float depth, int y_top, int y_bottom);
	void QueryColumnClip(int x, float depth, int screen_h, int& out_top, int& out_bottom) const;

	void RenderScene(Scene_Map& scene);
	void RenderColumns(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
		float camera_z, float horizon_y, float focal, float dir_x, float dir_y, float plane_x, float plane_y);
	void RenderBillboards(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
		float camera_z, float horizon_y, float focal, float dir_x, float dir_y, float plane_x, float plane_y, float inv_det);

	void EmitUpperTileBillboards(Scene_Map& scene, int rx, int ry, int upper_idx);

	BitmapRef surface;

	static constexpr int kMaxColSpans = 16;
	std::vector<ColumnSpan> col_spans;
	std::vector<int> col_span_counts;
	std::vector<float> inv_denom_table;

	int move_type = kMoveTypeGrid;
	int sky_mode = kSkyModeFlat;
	float fov_rad = 0.0f;
	bool third_person = false;
	float third_person_dist = 1.75f;
	float third_person_cam_offset = 0.0f;

	CameraMode camera_mode = CameraMode::FollowPlayer;
	float manual_x = 0.0f;
	float manual_y = 0.0f;
	float manual_z = 0.5f;
	float manual_angle_rad = 0.0f;
	bool manual_z_relative = false;
	float pitch_rad = 0.0f;
	float eye_height = 0.5f;
	float max_ray_dist = 48.0f;

	float player_x = 0.0f;
	float player_y = 0.0f;
	float cam_x = 0.0f;
	float cam_y = 0.0f;
	double sky_cam_x = 0.0;
	double sky_cam_y = 0.0;
	float cam_angle = 0.0f;

	bool was_pan_locked = false;
	int last_pan_x = 0;
	int last_pan_y = 0;
	float locked_cam_x = 0.0f;
	float locked_cam_y = 0.0f;

	int cached_map_id = -1;
	int cached_chipset_id = -1;
	int cached_anim_c = -1;
	int cached_anim_ab = -1;
	int map_w = 0;
	int map_h = 0;
	std::vector<CellData> cells;
	std::vector<ShiftedUpperCell> shifted_upper_cells;
	std::vector<uint32_t> upper_visited;
	uint32_t visit_stamp = 1;

	float default_height = 0.0f;
	bool has_heightmap_grid = false;
	int heightmap_grid_ox = 0;
	int heightmap_grid_oy = 0;
	std::vector<std::vector<float>> heightmap_grid;
	std::unordered_map<int, float> terrain_heights;
	std::unordered_map<int, LowerTileRule> lower_tile_rules;
	std::unordered_map<int, UpperTileRule> upper_tile_rules;
	std::unordered_map<int64_t, HeightOverride> tile_overrides;
	bool cells_dirty = true;
	bool textures_dirty = true;

	struct CompositeRule {
		std::vector<int> tiles;
		int rows = 0;
		int cols = 0;
		float z = 0.0f;
		bool z_relative = true;
		float height = 1.0f;
		float shift_x = 0.0f;
		float shift_y = 0.0f;
		float depth_bias = 0.0f;
		bool anchor_bottom = true;
		BitmapRef texture;
		bool has_height = false;

	};

	struct CompositeInstance {
		size_t rule_idx = 0;
		float world_x = 0.0f;
		float world_y = 0.0f;
		int anchor_x = 0;
		int anchor_y = 0;
	};

	struct TransColDraw {
		bool is_horiz = false;
		int x = 0;
		int y0 = 0;
		int y1 = 0;
		float depth = 0.0f;
		float z_ref = 0.0f;
		float wall_x = 0.0f;
		float rdx = 0.0f;
		float rdy = 0.0f;
		int map_x = 0;
		int map_y = 0;
		int side = 0;
		bool repeat = true;
		float world_h = 1.0f;
		const uint32_t* tex_px = nullptr;
		int tex_stride = 0;
	};

	float hero_height = 0.9f;
	float event_height = 0.9f;
	bool sprite_pixel_match = false;

	std::vector<CompositeRule> composite_rules;
	std::vector<CompositeInstance> composite_instances;
	std::vector<TransColDraw> trans_draws;

	BitmapRef GetCompositeTexture(size_t rule_idx);

	std::vector<WallEvent> wall_events;
	std::vector<int> wall_event_grid;

	std::unordered_map<uint32_t, BitmapRef> floor_wall_cache;
	std::unordered_map<uint32_t, BitmapRef> upper_cache;
	std::unordered_map<int, BitmapRef> chipset_lower_cache;
	std::unordered_map<int, BitmapRef> chipset_upper_cache;

	std::vector<Billboard> billboards;
	float ComputeSpriteHeight(const Bitmap& tex, float fallback) const;

};

#endif
