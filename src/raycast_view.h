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
#include "color.h"
#include "tone.h"

class Scene_Map;

class RaycastView {
public:
	static constexpr int kMoveTypeDisabled = -1;
	static constexpr int kMoveTypeGrid = 0;
	static constexpr int kMoveTypeFree = 1;
	static constexpr int kMoveTypeVanilla = 2;

	static constexpr int kSkyModeFlat = 0;
	static constexpr int kSkyModePerspective = 1;

	static constexpr int kDefaultFovDeg = 90;

	enum class TargetMode {
		Player,
		Point,
		None
	};

	enum class WrapMode {
		Auto,
		Wrap,
		Clamp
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

	struct TileAngleVariant {
		bool defined = false;
		bool visible = true;
		int tile = -1;
		float z = 0.0f;
		bool has_z = false;
		bool z_relative = true;
		bool has_z_relative = false;
		float height = 1.0f;
		bool has_height = false;
		float scale_x = 1.0f;
		float scale_y = 1.0f;
		float shift_x = 0.0f;
		float shift_y = 0.0f;
		bool has_shift = false;
		float depth_bias = 0.0f;
		bool has_depth_bias = false;
		bool square_tile = true;
		bool has_square_tile = false;
		bool flip_x = false;
		bool flip_y = false;
		uint8_t opacity = 255;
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
		std::vector<TileAngleVariant> angle_variants;
		float angle_offset_deg = 0.0f;
		bool angle_relative_to_cam = false;
		bool has_any_shift = false;
	};

	struct HeightOverride {
		bool has_height = false;
		float height = 0.0f;
		int side_tile = -1;
		bool skip_wall = false;
	};

	/**
	 * Custom sprite sheet override supporting all 4 DynModeSeven modes:
	 * - angles == 1, frames == 1: static
	 * - angles == 1, frames > 1:  animated, non-rotating
	 * - angles > 1,  frames == 1: multi-angle rotating, non-animated
	 * - angles > 1,  frames > 1:  multi-angle rotating and animated
	 */
	struct SpriteOverride {
		int event_id = -1;           // <0: unbound (uses world_x/world_y), 0: hero, >0: map event ID
		std::string filename;
		int frame_width = 0;         // 0 = auto (bitmap_w / angles)
		int frame_height = 0;        // 0 = auto (bitmap_h / frames)
		int angles = 1;              // horizontal directional slices
		int frames = 1;              // vertical animation frames
		int anim_speed = 0;          // 0 = follow character anim frame; >0 = auto-advance every N frames
		bool follow_facing = true;   // rotate relative to entity facing direction
		bool reverse_angles = false; // true = counter-clockwise sheet order
		float angle_offset_deg = 0.0f; // 0 = back-first (RPG Maker order), 180 = front-first
		bool has_world_pos = false;
		float world_x = 0.0f;
		float world_y = 0.0f;
		float shift_x = 0.0f;        // world-space tile offset X
		float shift_y = 0.0f;        // world-space tile offset Y
		float z = 0.0f;
		bool z_relative = true;
		bool has_world_height = false;
		float world_height = 1.0f;
		float scale_x = 1.0f;
		float scale_y = 1.0f;
		float off_x = 0.0f;          // screen-space pixel offset X
		float off_y = 0.0f;          // screen-space pixel offset Y
		float depth_bias = 0.0f;
		int opacity = 255;
		bool transparent = true;
		bool square_tile = false;
		bool visible = true;
	};

	explicit RaycastView(int move_type = kMoveTypeGrid);

	void SetEnabled(bool enabled_in) { enabled = enabled_in; }
	bool IsEnabled() const { return enabled; }

	void SetMoveType(int move_type);
	int GetMoveType() const { return move_type; }

	void SetSkyMode(int sky_mode);
	int GetSkyMode() const { return sky_mode; }
	void SetSkyHeight(float height);

	void SetFov(int fov_deg);
	void SetPlayerVisible(bool visible);
	void SetPlayerHeight(float height);
	void SetFreeFacing(bool enabled);

	// Target & camera controls
	void SetTargetMode(TargetMode mode);
	TargetMode GetTargetMode() const { return target_mode; }
	void SetTargetPosition(float x, float y, float z, bool z_relative = true);
	void SetCameraPosition(float x, float y, float z, bool z_relative = false);
	void SetCameraAngle(float angle_deg);
	void RotateCameraTo(float angle_deg);
	void RotateCameraBy(float delta_deg);
	void MoveCameraForward(float dist);
	void MoveCamera(float dist, float angle_deg);
	void SetCameraPitch(float pitch_deg);
	void SetHorizonOffset(float offset_px);
	void SetHorizonScanline(int y); // -1 = auto (at vanishing point), >= 0 = explicit horscan cutoff
	void SetFocalScale(float scale_x, float scale_y);
	void SetSpriteScale(float scale_x, float scale_y);
	void SetCameraGlobalSpriteOffset(float off_x, float off_y);
	void SetMaxRayDistance(float dist);

	// Lighting & atmosphere
	void SetSideShade(float factor); // [0..1]; 1.0 = unshaded, 0.75 = classic dungeon shade
	void SetFogEnabled(bool enabled);
	void SetFogColor(const Color& color);
	void SetFogRange(float start_dist, float end_dist);

	// World physics & rules
	void SetMaxStepHeight(float height);
	void SetPlayerRadius(float radius);
	void SetLegacyTerrainRules(bool enabled);
	void SetDefaultUpperTileMode(UpperTileMode mode);

	float GetCameraX() const { return cam_x; }
	float GetCameraY() const { return cam_y; }
	float GetCameraZ() const { return ComputeCameraZ(); }
	float GetCameraAngleDeg() const;
	bool IsFlatMap() const { return is_flat_map; }

	// Map wrapping override (Auto follows Game_Map loop settings)
	void SetWrapMode(WrapMode mode);
	WrapMode GetWrapMode() const { return wrap_mode; }

	// Background / sky controls
	void SetBackgroundEnabled(bool enabled);
	void SetBackgroundImage(std::string_view filename);
	void ClearBackgroundImage();
	void SetBackgroundColor(const Color& color);

	// Non-wrapping map boundary plane texture
	void SetBoundaryTile(int lower_tile_idx);
	void SetBoundaryMapTile(int map_x, int map_y);
	void SetBoundaryImage(std::string_view filename, bool transparent = false);
	void SetBoundaryHeight(float height);
	void ClearBoundaryHeight();
	void ClearBoundaryTexture();

	// Non-destructive lower-layer tile swap
	void SwapTile(int old_lower_idx, int new_lower_idx);
	void ClearTileSwaps();

	// Custom sprite overrides (hero, events, or free/tagged sprites)
	void SetSpriteOverride(std::string tag, SpriteOverride ov);
	bool HasSpriteOverride(std::string_view tag) const;
	void SetSpritePosition(std::string_view tag, float x, float y);
	void MoveSprite(std::string_view tag, float dx, float dy);
	void SetSpriteGraphic(std::string_view tag, std::string_view filename);
	void SetSpriteVisible(std::string_view tag, bool visible);
	void SetSpriteZ(std::string_view tag, float z, bool z_relative = true);
	void SetSpriteScale(std::string_view tag, float scale_x, float scale_y);
	void SetSpriteOpacity(std::string_view tag, int opacity);
	void RemoveSpriteOverride(std::string_view tag);
	void ClearSpriteOverrides();
	void SetHeroSpriteOverride(SpriteOverride ov);
	void ClearHeroSpriteOverride();
	void SetEventSpriteOverride(int event_id, SpriteOverride ov);
	void RemoveEventSpriteOverride(int event_id);

	// Reset all dynamic overrides/config
	void ResetConfig();

	void MarkCellsDirty() { cells_dirty = true; }
	void MarkTexturesDirty() { textures_dirty = true; }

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

	enum class BoundarySource {
		None,
		LowerTileIdx,
		MapTile,
		ImageFile
	};

	struct CachedTile {
		BitmapRef tex;
		const uint32_t* px = nullptr;
		int stride = 0;
		bool opaque = false;
	};

	struct AssetKey {
		std::string path;
		std::string folder;
		bool transparent = false;
		bool operator==(const AssetKey& o) const {
			return transparent == o.transparent && folder == o.folder && path == o.path;
		}
	};

	struct AssetKeyHash {
		size_t operator()(const AssetKey& k) const {
			const size_t h1 = std::hash<std::string>{}(k.path);
			const size_t h2 = std::hash<std::string>{}(k.folder);
			return h1 ^ (h2 * 0x9e3779b9u + (k.transparent ? 1u : 0u));
		}
	};

	struct WallEvent {
		int x = 0;
		int y = 0;
		int event_id = 0;
		WallEventKind kind = WallEventKind::SolidTile;
		bool is_solid = true;
		bool opaque = false;
		bool has_override = false;
		float world_height = 1.0f;
		uint8_t opacity = 255;
		BitmapRef texture;
		const uint32_t* px = nullptr;
		int src_x = 0;
		int src_y = 0;
		int w = 0;
		int h = 0;
		int stride = 0;
	};

	struct UpperCellRef {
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
		bool side_opaque = true;
		float wall_hang_z = 0.0f;
		bool wall_hang_z_rel = true;
		float wall_hang_h = 1.0f;
		bool wall_hang_repeat = false;
		uint8_t wall_hang_faces = 0x0F;
		float floor_flat_z = 0.0f;
		bool floor_flat_z_rel = true;

		// Cached raw pointers (refreshed only on map load / JSON / tile / tone / anim change)
		const uint32_t* lower_px = nullptr;
		int lower_stride = 0;
		bool lower_opaque = true;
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
		float scale_x = 1.0f;
		float scale_y = 1.0f;
		float min_depth = 0.1f;
		float depth_bias = 0.0f;
		float screen_off_x = 0.0f;
		float screen_off_y = 0.0f;
		int layer_order = 0;
		uint8_t opacity = 255;
		BitmapRef texture;
		int src_x = 0;
		int src_y = 0;
		int src_w = 0;
		int src_h = 0;
		bool square_tile = false;
		bool is_tile = false;
		bool flip_x = false;
		bool flip_y = false;
	};

	struct ElevBillboard : Billboard {
		float depth = 0.0f;
	};

	struct CompositeAngleVariant {
		bool defined = false;
		bool visible = true;
		int cols = 0;
		int rows = 0;
		std::vector<int> tiles;
		BitmapRef texture;
		float z = 0.0f;
		bool has_z = false;
		bool z_relative = true;
		bool has_z_relative = false;
		float height = 1.0f;
		bool has_height = false;
		float scale_x = 1.0f;
		float scale_y = 1.0f;
		float shift_x = 0.0f;
		float shift_y = 0.0f;
		bool has_shift = false;
		float depth_bias = 0.0f;
		bool has_depth_bias = false;
		bool flip_x = false;
		bool flip_y = false;
		int rotate_deg = 0;
		uint8_t opacity = 255;
	};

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
		std::vector<CompositeAngleVariant> angle_variants;
		float angle_offset_deg = 0.0f;
		bool angle_relative_to_cam = false;
		bool flip_x = false;
		bool flip_y = false;
		int rotate_deg = 0;
		float scale_x = 1.0f;
		float scale_y = 1.0f;
		uint8_t opacity = 255;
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
		uint8_t opacity = 255;
		const uint32_t* tex_px = nullptr;
		int tex_w = TILE_SIZE;
		int tex_h = TILE_SIZE;
		int tex_stride = 0;
		int tex_src_x = 0;
		int tex_src_y = 0;
	};

	struct ResolvedSprite {
		BitmapRef texture;
		int src_x = 0;
		int src_y = 0;
		int src_w = 0;
		int src_h = 0;
		uint8_t opacity = 255;
	};

	void EnsureSurface();
	void RebuildMapData();
	void RebuildCellHeights();
	void RefreshCellTextures(Scene_Map& scene, bool anim_c_changed, bool anim_ab_changed);
	void RefreshBoundaryTexture(Scene_Map& scene);
	void RefreshWallEvents(Scene_Map& scene, uint32_t frames, int cam_dir);
	void InvalidateTileCaches();
	void SyncCamera();
	void UpdateFreeMovement();

	bool IsLoopHorizontal() const;
	bool IsLoopVertical() const;
	float ComputeCameraZ() const;
	float ComputeHorizonY(int screen_h) const;
	float ComputeThirdPersonOffset(float origin_x, float origin_y, float angle, float max_dist) const;
	float ComputeEffectivePlaneLen() const;
	float ComputeFocal() const;

	bool IsValidCell(int x, int y) const;
	int WrapCellX(int x) const;
	int WrapCellY(int y) const;
	const CellData* GetCell(int x, int y) const;
	const WallEvent* GetWallEventAt(int x, int y) const;

	int ApplyTileSwap(int lower_idx) const;
	int GetLowerTileIndex(int x, int y, const std::vector<uint8_t>& lower_subs) const;
	int GetUpperTileIndex(int x, int y, const std::vector<uint8_t>& upper_subs) const;

	static CachedTile MakeCachedTile(BitmapRef tex);
	static void BindCachedTile(const CachedTile* ct, const uint32_t*& out_px, int& out_stride, bool& out_opaque, bool empty_opaque);
	const CachedTile* ExtractChipsetTile(int col, int row, std::unordered_map<int, CachedTile>& cache, int key);
	const CachedTile* GetTileTexture(Scene_Map& scene, int x, int y, int layer);
	const CachedTile* GetChipsetLowerTexture(int lower_idx);
	const CachedTile* GetChipsetUpperTexture(int upper_idx);
	BitmapRef StitchCompositeBitmap(const std::vector<int>& tiles, int cols, int rows, int rotate_deg);
	BitmapRef GetCompositeTexture(size_t rule_idx);
	BitmapRef GetCompositeAngleTexture(size_t rule_idx, int angle_idx);
	BitmapRef LoadAssetBitmap(const std::string& path, const char* default_folder, bool transparent);
	BitmapRef GetBackgroundBitmap(bool& out_is_map_parallax);
	bool ResolveSpriteOverride(const SpriteOverride& ov, int facing, int anim_frame, uint32_t frames, ResolvedSprite& out);
	const SpriteOverride* FindEventSpriteOverride(int event_id) const;
	int SelectViewAngleIndex(float world_x, float world_y, float offset_deg, bool relative_to_cam, int num_angles) const;

	void PushColumnSpan(int x, float depth, int y_top, int y_bottom);
	void QueryColumnClip(int x, float depth, int screen_h, int floor_clip_top, int& out_top, int& out_bottom) const;

	void RenderScene(Scene_Map& scene, uint32_t frames);
	void RenderBackground(float horizon_y, int sky_end_y, float camera_z, float focal,
		float dir_x, float dir_y, float plane_x, float plane_y);
	void RenderFlatFloor(uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
		int floor_clip_top, float camera_z, float horizon_y, float focal,
		float dir_x, float dir_y, float plane_x, float plane_y);
	void RenderColumns(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
		int floor_clip_top, int horizon_floor_y, float camera_z, float horizon_y, float focal,
		float dir_x, float dir_y, float plane_x, float plane_y);
	void RenderBillboards(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
		int floor_clip_top, float camera_z, float horizon_y, float focal,
		float dir_x, float dir_y, float plane_x, float plane_y,
		float inv_det, uint32_t frames, bool skip_col_clip);

	void EmitUpperTileBillboards(Scene_Map& scene, int rx, int ry, int upper_idx, std::vector<Billboard>& out);
	float ComputeSpriteHeight(int tex_h, float fallback) const;

	BitmapRef surface;

	static constexpr int kMaxColSpans = 32;
	std::vector<ColumnSpan> col_spans;
	std::vector<int> col_span_counts;
	std::vector<float> inv_denom_table;

	bool enabled = true;
	int move_type = kMoveTypeGrid;
	int sky_mode = kSkyModeFlat;
	float sky_height = 4.0f;
	float fov_rad = 0.0f;
	bool player_visible = false;
	bool free_facing = false;

	TargetMode target_mode = TargetMode::Player;
	WrapMode wrap_mode = WrapMode::Auto;
	UpperTileMode default_upper_mode = UpperTileMode::Auto;

	// target_mode == TargetMode::Player: local offset (x=right, y=forward, z=up)
	float follow_off_x = 0.0f;
	float follow_off_y = 0.0f;
	float follow_off_z = 0.5f;
	bool follow_z_relative = true;
	float follow_yaw_rad = 0.0f;

	// target_mode == TargetMode::Point: world pivot + local camera offset
	float point_x = 0.0f;
	float point_y = 0.0f;
	float point_z = 0.0f;
	bool point_z_relative = true;
	float point_yaw_rad = 0.0f;
	float point_off_x = 0.0f;
	float point_off_y = -3.0f;
	float point_off_z = 2.0f;
	bool point_cam_z_relative = true;

	// target_mode == TargetMode::None: free world camera
	float free_x = 0.0f;
	float free_y = 0.0f;
	float free_z = 0.5f;
	bool free_z_relative = false;
	float free_yaw_rad = 0.0f;

	float pitch_rad = 0.0f;
	float horizon_offset_px = 0.0f;
	int horizon_scanline = -1;
	float focal_scale_x = 1.0f;
	float focal_scale_y = 1.0f;
	float sprite_scale_x = 1.0f;
	float sprite_scale_y = 1.0f;
	float global_obj_off_x = 0.0f;
	float global_obj_off_y = 0.0f;
	float max_ray_dist = 48.0f;

	// Lighting & fog
	uint32_t side_shade_256 = 192u; // 0.75 * 256
	bool fog_enabled = false;
	Color fog_color{ 0, 0, 0, 255 };
	float fog_start = 12.0f;
	float fog_end = 48.0f;

	// World physics & compatibility
	float max_step_height = 0.45f;
	float player_radius = 0.28f;
	bool legacy_terrain_rules = true;

	float player_x = 0.0f;
	float player_y = 0.0f;
	float cam_x = 0.0f;
	float cam_y = 0.0f;
	double sky_cam_x = 0.0;
	double sky_cam_y = 0.0;
	float heading_angle = 0.0f;
	float cam_angle = 0.0f;

	bool was_pan_locked = false;
	int last_pan_x = 0;
	int last_pan_y = 0;
	float locked_cam_x = 0.0f;
	float locked_cam_y = 0.0f;

	// Background / sky state
	bool bg_enabled = true;
	std::string bg_image_name;
	Color bg_color{ 0, 0, 0, 0 };

	// Boundary texture state (used when map doesn't wrap)
	BoundarySource boundary_source = BoundarySource::None;
	int boundary_tile_idx = -1;
	int boundary_map_x = 0;
	int boundary_map_y = 0;
	std::string boundary_image_name;
	bool boundary_image_transparent = false;
	bool has_boundary_height = false;
	float boundary_height = 0.0f;
	BitmapRef boundary_tex;
	const uint32_t* boundary_px = nullptr;
	int boundary_w = 0;
	int boundary_h = 0;
	int boundary_stride = 0;
	bool boundary_dirty = true;

	int cached_map_id = -1;
	int cached_chipset_id = -1;
	int cached_anim_c = -1;
	int cached_anim_ab = -1;
	Tone cached_tone{};
	int map_w = 0;
	int map_h = 0;
	bool is_flat_map = false;
	bool has_any_skip_wall = false;

	std::vector<short> cached_lower_data;
	std::vector<short> cached_upper_data;
	std::vector<uint8_t> cached_lower_subs;
	std::vector<uint8_t> cached_upper_subs;
	std::unordered_map<int, int> tile_swaps;

	std::vector<CellData> cells;
	std::vector<UpperCellRef> all_upper_bb_cells;
	std::vector<UpperCellRef> shifted_upper_cells;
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

	float hero_height = 0.9f;
	float event_height = 0.9f;
	bool sprite_pixel_match = false;

	std::vector<CompositeRule> composite_rules;
	std::vector<CompositeInstance> composite_instances;

	// Custom sprite overrides
	std::unordered_map<std::string, SpriteOverride> sprite_overrides;
	bool has_hero_override = false;
	SpriteOverride hero_override;
	std::unordered_map<int, SpriteOverride> event_overrides;

	// Reusable per-frame scratch buffers
	std::vector<WallEvent> wall_events;
	std::vector<int> wall_event_grid;
	std::vector<Billboard> billboard_entries;
	std::vector<ElevBillboard> draw_entries;
	std::vector<TransColDraw> trans_draws;

	// Texture caches
	std::unordered_map<uint32_t, CachedTile> floor_wall_cache;
	std::unordered_map<uint32_t, CachedTile> upper_cache;
	std::unordered_map<int, CachedTile> chipset_lower_cache;
	std::unordered_map<int, CachedTile> chipset_upper_cache;
	std::unordered_map<AssetKey, BitmapRef, AssetKeyHash> custom_bitmap_cache;
};

#endif
