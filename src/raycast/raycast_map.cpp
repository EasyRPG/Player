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
#include "game_player.h"
#include "game_screen.h"
#include "main_data.h"
#include "map_data.h"
#include "options.h"
#include "raycast/raycast_constants.h"
#include "raycast/raycast_math.h"
#include "utils.h"

namespace {

bool IsUpperTileOverhead(int tile_id, const std::vector<unsigned char>& passages_up) {
	if (tile_id <= 0 || tile_id >= static_cast<int>(passages_up.size())) {
		return false;
	}
	return (passages_up[tile_id] & Passable::Above) != 0;
}

} // namespace

bool RaycastView::IsValidCell(int x, int y) const {
	if (map_w <= 0 || map_h <= 0) return false;
	if (IsLoopHorizontal()) x = Utils::PositiveModulo(x, map_w);
	if (IsLoopVertical()) y = Utils::PositiveModulo(y, map_h);
	return x >= 0 && x < map_w && y >= 0 && y < map_h;
}

int RaycastView::WrapCellX(int x) const {
	return (IsLoopHorizontal() && map_w > 0) ? Utils::PositiveModulo(x, map_w) : x;
}

int RaycastView::WrapCellY(int y) const {
	return (IsLoopVertical() && map_h > 0) ? Utils::PositiveModulo(y, map_h) : y;
}

const RaycastView::CellData* RaycastView::GetCell(int x, int y) const {
	if (!IsValidCell(x, y)) return nullptr;
	return &cells[WrapCellY(y) * map_w + WrapCellX(x)];
}

const RaycastView::WallEvent* RaycastView::GetWallEventAt(int x, int y) const {
	if (!IsValidCell(x, y)) return nullptr;
	const int idx = wall_event_grid[WrapCellY(y) * map_w + WrapCellX(x)];
	if (idx < 0 || idx >= static_cast<int>(wall_events.size())) return nullptr;
	return &wall_events[idx];
}

int RaycastView::ApplyTileSwap(int lower_idx) const {
	if (tile_swaps.empty()) return lower_idx;
	auto it = tile_swaps.find(lower_idx);
	return (it != tile_swaps.end()) ? it->second : lower_idx;
}

int RaycastView::GetLowerTileIndex(int x, int y, const std::vector<uint8_t>& lower_subs) const {
	const auto& lower_data = Game_Map::GetMapDataDown();
	const int idx = y * map_w + x;
	if (idx < 0 || idx >= static_cast<int>(lower_data.size())) return 0;
	const int tile_raw = lower_data[idx];
	int result = 0;
	if (tile_raw >= BLOCK_E) {
		const int sub = tile_raw - BLOCK_E;
		result = (sub >= 0 && sub < static_cast<int>(lower_subs.size())) ? (lower_subs[sub] + 18) : 18;
	} else if (tile_raw >= BLOCK_D) {
		result = (tile_raw - BLOCK_D) / BLOCK_D_STRIDE + 6;
	} else if (tile_raw >= BLOCK_C) {
		result = (tile_raw - BLOCK_C) / BLOCK_C_STRIDE + 3;
	} else {
		result = tile_raw / BLOCK_B_STRIDE;
	}
	return ApplyTileSwap(result);
}

int RaycastView::GetUpperTileIndex(int x, int y, const std::vector<uint8_t>& upper_subs) const {
	const auto& upper_data = Game_Map::GetMapDataUp();
	const int idx = y * map_w + x;
	if (idx < 0 || idx >= static_cast<int>(upper_data.size())) return 0;
	const int tile_raw = upper_data[idx];
	if (tile_raw < BLOCK_F || tile_raw >= BLOCK_F_END) return 0;
	const int sub = tile_raw - BLOCK_F;
	return (sub >= 0 && sub < static_cast<int>(upper_subs.size())) ? upper_subs[sub] : 0;
}

void RaycastView::RebuildMapData() {
	cached_map_id = Game_Map::GetMapId();
	cached_chipset_id = Game_Map::GetChipset();
	cached_anim_c = -1;
	cached_anim_ab = -1;
	cached_tone = Main_Data::game_screen ? Main_Data::game_screen->GetTone() : Tone();
	map_w = Game_Map::GetTilesX();
	map_h = Game_Map::GetTilesY();

	InvalidateTileCaches();

	const int total = std::max(0, map_w * map_h);
	upper_visited.assign(total, 0);
	visit_stamp = 1;

	wall_events.clear();
	wall_event_grid.assign(total, -1);

	RebuildCellHeights();

	auto& player = *Main_Data::game_player;
	player_x = player.GetX() + 0.5f;
	player_y = player.GetY() + 0.5f;
	cam_x = player_x;
	cam_y = player_y;
	sky_cam_x = cam_x;
	sky_cam_y = cam_y;
	heading_angle = Raycast::DirectionToAngle(player.GetDirection());
	cam_angle = Raycast::NormalizeAngle(heading_angle + (target_mode == TargetMode::Player ? follow_yaw_rad : 0.0f));

	was_pan_locked = player.IsPanLocked();
	last_pan_x = player.GetPanX();
	last_pan_y = player.GetPanY();
	locked_cam_x = cam_x;
	locked_cam_y = cam_y;
}

void RaycastView::RebuildCellHeights() {
	cached_lower_data = Game_Map::GetMapDataDown();
	cached_upper_data = Game_Map::GetMapDataUp();
	cached_lower_subs = Game_Map::GetTilesLayer(0);
	cached_upper_subs = Game_Map::GetTilesLayer(1);
	const auto& passages_up = Game_Map::GetPassagesUp();

	const int total = std::max(0, map_w * map_h);
	cells.assign(total, {});
	all_upper_bb_cells.clear();
	shifted_upper_cells.clear();
	composite_instances.clear();
	is_flat_map = true;
	has_any_skip_wall = false;

	if (total == 0) {
		cells_dirty = false;
		textures_dirty = true;
		return;
	}

	for (int y = 0; y < map_h; ++y) {
		for (int x = 0; x < map_w; ++x) {
			CellData cell;
			const int tag_id = Game_Map::GetTerrainTag(x, y);
			const int legacy_idx = tag_id - 1;
			cell.lower_idx = GetLowerTileIndex(x, y, cached_lower_subs);
			cell.upper_idx = GetUpperTileIndex(x, y, cached_upper_subs);

			if (auto it = terrain_heights.find(tag_id); it != terrain_heights.end()) {
				cell.floor_h = it->second;
			} else if (legacy_terrain_rules && legacy_idx == Raycast::kLegacyWallTerrainIdx) {
				cell.floor_h = 1.0f;
			} else if (legacy_terrain_rules && legacy_idx == Raycast::kLegacySkipTerrainIdx) {
				cell.floor_h = default_height;
				cell.skip_wall = true;
			} else {
				cell.floor_h = default_height;
			}

			if (auto it = lower_tile_rules.find(cell.lower_idx); it != lower_tile_rules.end()) {
				const auto& rule = it->second;
				if (rule.has_height) cell.floor_h = rule.height;
				if (rule.side_tile >= 0) cell.side_tile_idx = rule.side_tile;
				if (rule.skip_wall) cell.skip_wall = true;
			}

			if (has_heightmap_grid) {
				const int gy = y - heightmap_grid_oy;
				const int gx = x - heightmap_grid_ox;
				if (gy >= 0 && gy < static_cast<int>(heightmap_grid.size())) {
					const auto& row = heightmap_grid[gy];
					if (gx >= 0 && gx < static_cast<int>(row.size())) {
						cell.floor_h = row[gx];
					}
				}
			}

			if (auto it = tile_overrides.find(Raycast::MakeCellKey(x, y)); it != tile_overrides.end()) {
				const auto& ov = it->second;
				if (ov.has_height) cell.floor_h = ov.height;
				if (ov.side_tile >= 0) cell.side_tile_idx = ov.side_tile;
				if (ov.skip_wall) cell.skip_wall = true;
			}

			cell.solid_top = cell.floor_h;

			if (cell.upper_idx > 0) {
				const bool overhead = IsUpperTileOverhead(cell.upper_idx, passages_up);
				auto uit = upper_tile_rules.find(cell.upper_idx);
				if (uit != upper_tile_rules.end()) {
					const auto& ur = uit->second;
					if (ur.mode == UpperTileMode::Extrude) {
						cell.has_extrude = true;
						cell.extrude_top = (ur.z_relative ? cell.floor_h : 0.0f) + ur.z + ur.height;
						cell.solid_top = std::max(cell.floor_h, cell.extrude_top);
					} else if (ur.mode == UpperTileMode::Ceiling) {
						cell.has_ceiling = true;
						cell.ceil_z = (ur.z_relative ? cell.floor_h : 0.0f) + ur.z;
					} else if (ur.mode == UpperTileMode::WallHang) {
						cell.has_wall_hang = true;
						cell.wall_hang_z = ur.z;
						cell.wall_hang_z_rel = ur.z_relative;
						cell.wall_hang_h = ur.height;
						cell.wall_hang_repeat = ur.repeat;
						cell.wall_hang_faces = ur.face_mask;
					} else if (ur.mode == UpperTileMode::FloorFlat) {
						cell.has_floor_flat = true;
						cell.floor_flat_z = ur.z;
						cell.floor_flat_z_rel = ur.z_relative;
					} else if (ur.mode == UpperTileMode::Auto && overhead) {
						cell.has_ceiling = true;
						cell.ceil_z = cell.floor_h + 1.0f;
					} else if (ur.mode == UpperTileMode::Billboard || ur.mode == UpperTileMode::Auto) {
						cell.has_upper_bb = true;
					}
				} else {
					const UpperTileMode mode = default_upper_mode;
					if (mode == UpperTileMode::Extrude) {
						cell.has_extrude = true;
						cell.extrude_top = cell.floor_h + 1.0f;
						cell.solid_top = cell.extrude_top;
					} else if (mode == UpperTileMode::Ceiling || (mode == UpperTileMode::Auto && overhead)) {
						cell.has_ceiling = true;
						cell.ceil_z = cell.floor_h + 1.0f;
					} else if (mode == UpperTileMode::FloorFlat) {
						cell.has_floor_flat = true;
						cell.floor_flat_z = 0.0f;
						cell.floor_flat_z_rel = true;
					} else if (mode == UpperTileMode::Billboard || mode == UpperTileMode::Auto) {
						cell.has_upper_bb = true;
					}
				}
			}

			if (std::fabs(cell.floor_h - default_height) > 1e-4f ||
				cell.has_extrude || cell.has_ceiling || cell.has_wall_hang ||
				cell.has_floor_flat || cell.skip_wall) {
				is_flat_map = false;
			}
			if (cell.skip_wall) {
				has_any_skip_wall = true;
			}

			cells[y * map_w + x] = cell;
		}
	}

	// Match multi-tile composite matrices (largest footprint first)
	if (!composite_rules.empty()) {
		const bool loop_h = IsLoopHorizontal();
		const bool loop_v = IsLoopVertical();

		std::vector<size_t> order(composite_rules.size());
		for (size_t i = 0; i < order.size(); ++i) order[i] = i;
		std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
			return composite_rules[a].rows * composite_rules[a].cols >
				composite_rules[b].rows * composite_rules[b].cols;
		});

		std::vector<uint8_t> consumed(total, 0);

		for (size_t rule_idx : order) {
			const CompositeRule& rule = composite_rules[rule_idx];
			if (rule.cols > map_w || rule.rows > map_h) continue;

			const int y_end = loop_v ? map_h : (map_h - rule.rows + 1);
			const int x_end = loop_h ? map_w : (map_w - rule.cols + 1);

			for (int y = 0; y < y_end; ++y) {
				for (int x = 0; x < x_end; ++x) {
					bool match = true;
					for (int r = 0; r < rule.rows && match; ++r) {
						const int cy = WrapCellY(y + r);
						for (int c = 0; c < rule.cols; ++c) {
							const int expected = rule.tiles[r * rule.cols + c];
							if (expected == -1) continue;
							const int cx = WrapCellX(x + c);
							const int cidx = cy * map_w + cx;
							if (consumed[cidx] || cells[cidx].upper_idx != expected) {
								match = false;
								break;
							}
						}
					}
					if (!match) continue;

					for (int r = 0; r < rule.rows; ++r) {
						const int cy = WrapCellY(y + r);
						for (int c = 0; c < rule.cols; ++c) {
							const int expected = rule.tiles[r * rule.cols + c];
							if (expected <= 0) continue;
							const int cx = WrapCellX(x + c);
							const int cidx = cy * map_w + cx;
							consumed[cidx] = 1;
							CellData& cell = cells[cidx];
							cell.has_upper_bb = false;
							cell.has_extrude = false;
							cell.has_ceiling = false;
							cell.has_wall_hang = false;
							cell.has_floor_flat = false;
							cell.solid_top = cell.floor_h;
						}
					}

					float wx = static_cast<float>(x) + static_cast<float>(rule.cols) * 0.5f + rule.shift_x;
					float wy = rule.anchor_bottom
						? (static_cast<float>(y) + static_cast<float>(rule.rows) - 0.5f + rule.shift_y)
						: (static_cast<float>(y) + static_cast<float>(rule.rows) * 0.5f + rule.shift_y);
					if (loop_h) wx = Raycast::WrapCoord(wx, map_w);
					if (loop_v) wy = Raycast::WrapCoord(wy, map_h);

					const int anchor_x = WrapCellX(Raycast::SafeFloor(wx));
					const int anchor_y = WrapCellY(Raycast::SafeFloor(wy));
					composite_instances.push_back({ rule_idx, wx, wy, anchor_x, anchor_y });
				}
			}
		}
	}

	// Build upper billboard reference lists after composites so consumed tiles aren't re-emitted
	for (int y = 0; y < map_h; ++y) {
		for (int x = 0; x < map_w; ++x) {
			const CellData& cell = cells[y * map_w + x];
			if (!cell.has_upper_bb) continue;
			all_upper_bb_cells.push_back({ x, y, cell.upper_idx });
			auto uit = upper_tile_rules.find(cell.upper_idx);
			if (uit != upper_tile_rules.end() &&
				(uit->second.shift_x != 0.0f || uit->second.shift_y != 0.0f || uit->second.has_any_shift)) {
				shifted_upper_cells.push_back({ x, y, cell.upper_idx });
			}
		}
	}

	cells_dirty = false;
	textures_dirty = true;
}
