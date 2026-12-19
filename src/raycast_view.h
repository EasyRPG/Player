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

	explicit RaycastView(int move_type = kMoveTypeGrid);

	void SetMoveType(int move_type);
	int GetMoveType() const { return move_type; }
	void SetSkyMode(int new_sky_mode);

	void Update();
	BitmapRef GetBitmap() const { return surface; }

private:
	enum class WallEventKind : uint8_t {
		SolidTile,   // [WALL]   - blocks ray, full wall height
		Door,        // [WALL_D] - pass-through centered billboard
		SolidSprite, // [WALL_S] - blocks ray, event sprite mapped across wall face
	};

	struct WallEvent {
		int x = 0;
		int y = 0;
		int event_id = 0;
		WallEventKind kind = WallEventKind::SolidTile;
	};

	struct Billboard {
		float world_x = 0.0f;
		float world_y = 0.0f;
		float depth = 0.0f;
		BitmapRef texture;
		bool square_tile = false;
	};

	void EnsureSurface();
	void RebuildMapData();
	void SyncCamera();
	void UpdateFreeMovement();

	void RenderScene(Scene_Map& scene);

	void RenderFloor(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
		float dir_x, float dir_y, float plane_x, float plane_y);
	void RenderWalls(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
		float dir_x, float dir_y, float plane_x, float plane_y);
	void RenderBillboards(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
		float dir_x, float dir_y, float plane_x, float plane_y);

	void DrawBillboard(uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
		const Billboard& bb, float dir_x, float dir_y, float plane_x, float plane_y, float inv_det);

	int GetCell(int x, int y) const;
	const WallEvent* GetWallEventAt(int x, int y) const;
	BitmapRef GetTileTexture(Scene_Map& scene, int x, int y, int layer);

	int move_type = kMoveTypeGrid;
	int sky_mode = kSkyModeFlat;
	int cached_map_id = -1;
	int cached_chipset_id = -1;
	int map_w = 0;
	int map_h = 0;

	// Camera state in tile units (e.g. 5.5 = center of tile 5)
	float cam_x = 0.0f;
	float cam_y = 0.0f;
	double sky_cam_x = 0.0;
	double sky_cam_y = 0.0;
	float cam_angle = 0.0f;
	float fov_rad = 0.0f;

	std::vector<int> grid;
	std::vector<WallEvent> wall_events;
	std::vector<int> wall_event_grid; // index into wall_events, or -1

	std::vector<float> z_buffer;
	std::vector<uint32_t> upper_visited;
	uint32_t visit_stamp = 1;
	std::vector<Billboard> billboards;

	std::unordered_map<uint32_t, BitmapRef> floor_wall_cache;
	std::unordered_map<uint32_t, BitmapRef> upper_cache;

	BitmapRef surface;
};

#endif
