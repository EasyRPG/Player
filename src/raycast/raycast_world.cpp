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
#include "options.h"
#include "raycast/raycast_constants.h"
#include "raycast/raycast_math.h"
#include "raycast/raycast_pixel.h"
#include "utils.h"

void RaycastView::PushColumnSpan(int x, float depth, int y_top, int y_bottom) {
	int& count = col_span_counts[x];
	ColumnSpan* base = &col_spans[x * kMaxColSpans];
	if (count > 0) {
		ColumnSpan& prev = base[count - 1];
		if (std::fabs(prev.depth - depth) < 1e-4f) {
			if (y_top > prev.y_top) prev.y_top = y_top;
			if (y_bottom < prev.y_bottom) prev.y_bottom = y_bottom;
			return;
		}
		// Skip spans that do not tighten occlusion
		if (y_top <= prev.y_top && y_bottom >= prev.y_bottom) {
			return;
		}
	}
	if (count < kMaxColSpans) {
		base[count++] = { depth, y_top, y_bottom };
	}
}

void RaycastView::QueryColumnClip(int x, float depth, int screen_h, int floor_clip_top,
	int& out_top, int& out_bottom) const {
	out_top = floor_clip_top;
	out_bottom = screen_h;
	const int count = col_span_counts[x];
	const ColumnSpan* base = &col_spans[x * kMaxColSpans];
	for (int i = 0; i < count; ++i) {
		if (base[i].depth >= depth) break;
		if (base[i].y_top > out_top) out_top = base[i].y_top;
		if (base[i].y_bottom < out_bottom) out_bottom = base[i].y_bottom;
	}
}

void RaycastView::RenderFlatFloor(uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
	int floor_clip_top, float camera_z, float horizon_y, float focal,
	float dir_x, float dir_y, float plane_x, float plane_y) {
	if (camera_z <= default_height) {
		return;
	}

	const bool loop_h = IsLoopHorizontal();
	const bool loop_v = IsLoopVertical();
	const bool has_boundary = (boundary_px != nullptr && boundary_w > 0 && boundary_h > 0);
	const bool bnd_pow2_w = Raycast::IsPow2(boundary_w);
	const bool bnd_pow2_h = Raycast::IsPow2(boundary_h);
	const int bnd_mask_w = boundary_w - 1;
	const int bnd_mask_h = boundary_h - 1;

	const int mw = map_w;
	const int mh = map_h;
	const float max_dist = max_ray_dist;
	const CellData* cell_arr = cells.data();
	const float* inv_d_arr = inv_denom_table.data();

	const auto pf = Raycast::PixelFormatShifts::Current();
	const auto fog = Raycast::FogParams::Create(fog_enabled, fog_color, fog_start, fog_end);

	const float dz_focal = (camera_z - default_height) * focal;
	const float inv_w = 1.0f / static_cast<float>(screen_w);
	const float ray_dir_x0 = dir_x - plane_x;
	const float ray_dir_y0 = dir_y - plane_y;
	const float d_ray_x = (2.0f * plane_x) * inv_w;
	const float d_ray_y = (2.0f * plane_y) * inv_w;

	// Start immediately below the vanishing point (or explicit horscan) — zero horizon gap
	const int start_y = std::max(floor_clip_top, static_cast<int>(std::floor(horizon_y + 0.5f)));

	for (int y = start_y; y < screen_h; ++y) {
		const float id = inv_d_arr[y];
		if (id <= 0.0f) continue;
		const float row_dist = dz_focal * id;
		if (row_dist <= 0.0f) continue;

		uint32_t* dst_row = dst_pixels + y * dst_stride;
		if (row_dist > max_dist) {
			if (fog.enabled) {
				std::fill_n(dst_row, screen_w, fog.px);
			}
			continue;
		}

		const uint32_t fog_t = Raycast::ComputeFogFactor(row_dist, fog);
		if (fog_t >= 256u) {
			std::fill_n(dst_row, screen_w, fog.px);
			continue;
		}

		const double step_x = static_cast<double>(row_dist) * static_cast<double>(d_ray_x);
		const double step_y = static_cast<double>(row_dist) * static_cast<double>(d_ray_y);
		const double wx0 = static_cast<double>(cam_x) + static_cast<double>(row_dist) * static_cast<double>(ray_dir_x0);
		const double wy0 = static_cast<double>(cam_y) + static_cast<double>(row_dist) * static_cast<double>(ray_dir_y0);
		const int64_t fx_step = static_cast<int64_t>(step_x * 65536.0);
		const int64_t fy_step = static_cast<int64_t>(step_y * 65536.0);
		int64_t fx = static_cast<int64_t>(wx0 * 65536.0);
		int64_t fy = static_cast<int64_t>(wy0 * 65536.0);

		for (int x = 0; x < screen_w; ++x, fx += fx_step, fy += fy_step) {
			int mx = Raycast::FloorFP16(fx);
			int my = Raycast::FloorFP16(fy);
			if (loop_h && (mx < 0 || mx >= mw)) {
				mx %= mw;
				if (mx < 0) mx += mw;
			}
			if (loop_v && (my < 0 || my >= mh)) {
				my %= mh;
				if (my < 0) my += mh;
			}

			if (mx >= 0 && mx < mw && my >= 0 && my < mh) {
				const CellData& c = cell_arr[my * mw + mx];
				if (c.lower_px) {
					const int tx = static_cast<int>((fx >> (16 - Raycast::kTileShift)) & Raycast::kTileMask);
					const int ty = static_cast<int>((fy >> (16 - Raycast::kTileShift)) & Raycast::kTileMask);
					const uint32_t px = c.lower_px[ty * c.lower_stride + tx];
					if (c.lower_opaque || (px & pf.alpha_mask) == pf.alpha_mask) {
						dst_row[x] = (fog_t == 0u) ? px : Raycast::BlendFogOpaqueFast(px, fog_t, fog, pf);
					} else {
						Raycast::EmitAlphaPixel(dst_row[x], px, fog_t, false, 256u, fog, pf);
					}
				}
			} else if (has_boundary) {
				const int tx = Raycast::WrapInt(static_cast<int>(fx >> (16 - Raycast::kTileShift)), boundary_w, bnd_pow2_w, bnd_mask_w);
				const int ty = Raycast::WrapInt(static_cast<int>(fy >> (16 - Raycast::kTileShift)), boundary_h, bnd_pow2_h, bnd_mask_h);
				const uint32_t px = boundary_px[ty * boundary_stride + tx];
				Raycast::EmitAlphaPixel(dst_row[x], px, fog_t, false, 256u, fog, pf);
			}
		}
	}
}

void RaycastView::RenderColumns(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
	int floor_clip_top, int horizon_floor_y, float camera_z, float horizon_y, float focal,
	float dir_x, float dir_y, float plane_x, float plane_y) {

	const int start_x = Raycast::SafeFloor(cam_x);
	const int start_y = Raycast::SafeFloor(cam_y);
	const bool loop_h = IsLoopHorizontal();
	const bool loop_v = IsLoopVertical();
	const int mw = map_w;
	const int mh = map_h;
	const float max_dist = max_ray_dist;
	const float inv_focal_val = 1.0f / focal;

	const bool has_boundary = (boundary_px != nullptr && boundary_w > 0 && boundary_h > 0);
	const bool bnd_pow2_w = Raycast::IsPow2(boundary_w);
	const bool bnd_pow2_h = Raycast::IsPow2(boundary_h);
	const int bnd_mask_w = boundary_w - 1;
	const int bnd_mask_h = boundary_h - 1;
	const float bnd_h = has_boundary_height ? boundary_height : default_height;

	const auto pf = Raycast::PixelFormatShifts::Current();
	const auto fog = Raycast::FogParams::Create(fog_enabled, fog_color, fog_start, fog_end);
	const uint32_t shade_256 = side_shade_256;

	const CellData* cell_arr = cells.data();
	uint32_t* visited_arr = upper_visited.data();
	const uint32_t vstamp = visit_stamp;
	const int* wall_ev_arr = wall_event_grid.data();
	const float* inv_d_arr = inv_denom_table.data();

	auto draw_vertical_raw = [&](int x, int draw_y0, int draw_y1, float dist, float z_top, float wall_x, int side,
		const uint32_t* tex_pixels, int tex_src_x, int tex_src_y, int tex_w, int tex_h, int tex_stride,
		bool repeat, float world_h, uint32_t alpha_256 = 256u) {
		Raycast::DrawVerticalTexturedSpan(
			dst_pixels, dst_stride, x, draw_y0, draw_y1, dist, z_top, wall_x, side,
			tex_pixels, tex_src_x, tex_src_y, tex_w, tex_h, tex_stride, repeat, world_h,
			camera_z, horizon_y, inv_focal_val, shade_256, fog, pf, alpha_256);
	};

	auto draw_horizontal_raw = [&](int x, int draw_y0, int draw_y1, float plane_z, float ray_dir_x, float ray_dir_y,
		int map_x, int map_y, const uint32_t* tex_pixels, int tex_stride) {
		Raycast::DrawHorizontalTexturedSpan(
			dst_pixels, dst_stride, x, draw_y0, draw_y1, plane_z, ray_dir_x, ray_dir_y,
			map_x, map_y, tex_pixels, tex_stride,
			cam_x, cam_y, camera_z, focal, inv_d_arr, max_dist, true, fog, pf);
	};

	auto draw_boundary_column = [&](int x, int y_top, int y_bottom, float entry_dist, float ray_dir_x, float ray_dir_y, bool first_step) {
		if (!has_boundary || camera_z <= bnd_h || y_top >= y_bottom) return;
		const float dz_focal = (camera_z - bnd_h) * focal;
		const int sy0 = std::max(y_top, horizon_floor_y);
		int sy1 = y_bottom;
		if (!first_step && entry_dist > 0.001f) {
			sy1 = std::min(y_bottom, Raycast::ProjectEdgeY(horizon_y, camera_z, bnd_h, focal / entry_dist));
		}
		if (sy0 >= sy1) return;

		const float rdx_t = ray_dir_x * Raycast::kTileSizeF;
		const float rdy_t = ray_dir_y * Raycast::kTileSizeF;
		const float base_x = cam_x * Raycast::kTileSizeF;
		const float base_y = cam_y * Raycast::kTileSizeF;

		for (int y = sy0; y < sy1; ++y) {
			const float id = inv_d_arr[y];
			if (id <= 0.0f) continue;
			const float row_dist = dz_focal * id;
			if (row_dist <= 0.0f) continue;
			const uint32_t fog_t = Raycast::ComputeFogFactor(row_dist, fog);
			if (fog_t >= 256u) {
				dst_pixels[y * dst_stride + x] = fog.px;
				continue;
			}
			const int tx = Raycast::WrapInt(Raycast::SafeFloor(base_x + row_dist * rdx_t), boundary_w, bnd_pow2_w, bnd_mask_w);
			const int ty = Raycast::WrapInt(Raycast::SafeFloor(base_y + row_dist * rdy_t), boundary_h, bnd_pow2_h, bnd_mask_h);
			const uint32_t px = boundary_px[ty * boundary_stride + tx];
			Raycast::EmitAlphaPixel(dst_pixels[y * dst_stride + x], px, fog_t, false, 256u, fog, pf);
		}
	};

	auto queue_trans_vert = [&](int x, int y0, int y1, float dist, float z_top, float wall_x, int side,
		const uint32_t* tex_px, int tex_src_x, int tex_src_y, int tex_w, int tex_h, int tex_stride,
		bool repeat, float world_h, uint8_t opacity = 255) {
		if (y0 >= y1 || !tex_px || tex_w <= 0 || tex_h <= 0 || opacity == 0) return;
		TransColDraw td;
		td.is_horiz = false;
		td.x = x; td.y0 = y0; td.y1 = y1;
		td.depth = dist; td.z_ref = z_top;
		td.wall_x = wall_x; td.side = side;
		td.repeat = repeat; td.world_h = world_h;
		td.opacity = opacity;
		td.tex_px = tex_px; td.tex_stride = tex_stride;
		td.tex_src_x = tex_src_x; td.tex_src_y = tex_src_y;
		td.tex_w = tex_w; td.tex_h = tex_h;
		trans_draws.push_back(td);
	};

	auto queue_trans_horiz = [&](int x, int y0, int y1, float depth, float plane_z, float rdx, float rdy,
		int map_x, int map_y, const uint32_t* tex_px, int tex_stride) {
		if (y0 >= y1 || !tex_px) return;
		TransColDraw td;
		td.is_horiz = true;
		td.x = x; td.y0 = y0; td.y1 = y1;
		td.depth = depth; td.z_ref = plane_z;
		td.rdx = rdx; td.rdy = rdy;
		td.map_x = map_x; td.map_y = map_y;
		td.tex_px = tex_px; td.tex_stride = tex_stride;
		td.tex_src_x = 0; td.tex_src_y = 0;
		td.tex_w = TILE_SIZE; td.tex_h = TILE_SIZE;
		trans_draws.push_back(td);
	};

	for (int x = 0; x < screen_w; ++x) {
		col_span_counts[x] = 0;
		int y_top = floor_clip_top;
		int y_bottom = screen_h;

		const float camera_x = 2.0f * static_cast<float>(x) / static_cast<float>(screen_w) - 1.0f;
		const float ray_dir_x = dir_x + plane_x * camera_x;
		const float ray_dir_y = dir_y + plane_y * camera_x;

		int map_x = start_x;
		int map_y = start_y;

		const float delta_dist_x = (ray_dir_x == 0.0f) ? 1e30f : std::fabs(1.0f / ray_dir_x);
		const float delta_dist_y = (ray_dir_y == 0.0f) ? 1e30f : std::fabs(1.0f / ray_dir_y);

		int step_x, step_y;
		float side_dist_x, side_dist_y;
		if (ray_dir_x < 0.0f) {
			step_x = -1;
			side_dist_x = (cam_x - map_x) * delta_dist_x;
		} else {
			step_x = 1;
			side_dist_x = (map_x + 1.0f - cam_x) * delta_dist_x;
		}
		if (ray_dir_y < 0.0f) {
			step_y = -1;
			side_dist_y = (cam_y - map_y) * delta_dist_y;
		} else {
			step_y = 1;
			side_dist_y = (map_y + 1.0f - cam_y) * delta_dist_y;
		}

		float entry_dist = 0.0f;
		int entry_side = 0;
		float prev_top_h = default_height;
		if (const CellData* sc = GetCell(start_x, start_y)) {
			prev_top_h = sc->floor_h;
		}
		bool first_step = true;

		while (y_top < y_bottom) {
			float exit_dist;
			int next_map_x = map_x;
			int next_map_y = map_y;
			int next_side;
			if (side_dist_x < side_dist_y) {
				exit_dist = side_dist_x;
				side_dist_x += delta_dist_x;
				next_map_x += step_x;
				next_side = 0;
			} else {
				exit_dist = side_dist_y;
				side_dist_y += delta_dist_y;
				next_map_y += step_y;
				next_side = 1;
			}

			int rx = map_x;
			int ry = map_y;
			if (loop_h) { rx %= mw; if (rx < 0) rx += mw; }
			if (loop_v) { ry %= mh; if (ry < 0) ry += mh; }
			if (rx < 0 || rx >= mw || ry < 0 || ry >= mh) {
				if (has_boundary && !first_step && entry_dist > 0.001f) {
					if (bnd_h > prev_top_h) {
						const float bwall_x = Raycast::ComputeWallU(cam_x, cam_y, entry_dist, ray_dir_x, ray_dir_y, entry_side);
						const float inv_e = focal / entry_dist;
						const int by0 = std::max(y_top, Raycast::ProjectEdgeY(horizon_y, camera_z, bnd_h, inv_e));
						const int by1 = std::min(y_bottom, Raycast::ProjectEdgeY(horizon_y, camera_z, prev_top_h, inv_e));
						if (by0 < by1) {
							draw_vertical_raw(x, by0, by1, entry_dist, bnd_h, bwall_x, entry_side,
								boundary_px, 0, 0, boundary_w, boundary_h, boundary_stride, true, 1.0f);
							y_bottom = std::min(y_bottom, by0);
						}
					} else if (bnd_h < prev_top_h) {
						PushColumnSpan(x, entry_dist, y_top, y_bottom);
					}
				}
				draw_boundary_column(x, y_top, y_bottom, entry_dist, ray_dir_x, ray_dir_y, first_step);
				break;
			}

			const int cell_idx = ry * mw + rx;
			const CellData& cell = cell_arr[cell_idx];

			if (cell.has_upper_bb && visited_arr[cell_idx] != vstamp) {
				visited_arr[cell_idx] = vstamp;
				EmitUpperTileBillboards(scene, rx, ry, cell.upper_idx, billboard_entries);
			}

			if (cell.skip_wall) {
				break;
			}

			const float cell_h = cell.floor_h;
			const float solid_top = cell.solid_top;
			const bool has_trans_extrude = (cell.has_extrude && !cell.upper_opaque);
			float cell_end_top_h = solid_top;

			const int we_idx = (!first_step) ? wall_ev_arr[cell_idx] : -1;
			const WallEvent* solid_block_ev = nullptr;
			float solid_block_top = solid_top;

			if (!first_step && entry_dist > 0.001f) {
				if (solid_top < prev_top_h) {
					PushColumnSpan(x, entry_dist, y_top, y_bottom);
				}

				const float wall_x = Raycast::ComputeWallU(cam_x, cam_y, entry_dist, ray_dir_x, ray_dir_y, entry_side);
				const float inv_e = focal / entry_dist;
				const int y_bot_before_wall = y_bottom;
				bool handled_wall_event = false;

				auto emit_tile_wall = [&](int wy0, int wy1, float top_z, const uint32_t* px, int stride, bool opaque) {
					if (wy0 >= wy1) return;
					if (opaque) {
						draw_vertical_raw(x, wy0, wy1, entry_dist, top_z, wall_x, entry_side,
							px, 0, 0, TILE_SIZE, TILE_SIZE, stride, true, 1.0f);
						y_bottom = std::min(y_bottom, wy0);
						PushColumnSpan(x, entry_dist, y_top, y_bottom);
					} else {
						queue_trans_vert(x, wy0, wy1, entry_dist, top_z, wall_x, entry_side,
							px, 0, 0, TILE_SIZE, TILE_SIZE, stride, true, 1.0f);
					}
				};

				if (we_idx >= 0) {
					const WallEvent& we = wall_events[we_idx];
					if (we.is_solid) {
						handled_wall_event = true;
						const float ev_top = cell_h + we.world_height;
						const int dy0 = std::max(y_top, Raycast::ProjectEdgeY(horizon_y, camera_z, ev_top, inv_e));
						const int dy1 = std::min(y_bottom, Raycast::ProjectEdgeY(horizon_y, camera_z, cell_h, inv_e));
						if (dy0 < dy1 && we.px) {
							if (we.opaque) {
								const bool we_repeat = (we.kind == WallEventKind::SolidTile && !we.has_override);
								draw_vertical_raw(x, dy0, dy1, entry_dist, ev_top, wall_x, entry_side,
									we.px, we.src_x, we.src_y, we.w, we.h, we.stride, we_repeat, we.world_height);
								if (dy0 < y_bottom) {
									y_bottom = dy0;
									PushColumnSpan(x, entry_dist, y_top, y_bottom);
								}
								if (we.kind == WallEventKind::SolidTile && we.w == TILE_SIZE && we.h == TILE_SIZE) {
									solid_block_ev = &we;
									solid_block_top = ev_top;
									cell_end_top_h = std::max(solid_top, ev_top);
								}
							} else {
								queue_trans_vert(x, dy0, dy1, entry_dist, ev_top, wall_x, entry_side,
									we.px, we.src_x, we.src_y, we.w, we.h, we.stride, false, we.world_height, we.opacity);
							}
						}

						if (cell_h > prev_top_h) {
							const int s0 = std::max(y_top, Raycast::ProjectEdgeY(horizon_y, camera_z, cell_h, inv_e));
							const int s1 = std::min(y_bottom, Raycast::ProjectEdgeY(horizon_y, camera_z, prev_top_h, inv_e));
							emit_tile_wall(s0, s1, cell_h, cell.side_px, cell.side_stride, cell.side_opaque);
						}
					}
				}

				if (!handled_wall_event && solid_top > prev_top_h) {
					const int dy0 = std::max(y_top, Raycast::ProjectEdgeY(horizon_y, camera_z, solid_top, inv_e));
					const int dy1 = std::min(y_bottom, Raycast::ProjectEdgeY(horizon_y, camera_z, prev_top_h, inv_e));

					if (dy0 < dy1) {
						if (cell.has_extrude && cell.upper_opaque && cell.extrude_top >= cell_h && cell_h > prev_top_h) {
							const int m0 = std::max(dy0, Raycast::ProjectEdgeY(horizon_y, camera_z, cell_h, inv_e));
							if (m0 < dy1) {
								if (cell.side_opaque) {
									draw_vertical_raw(x, m0, dy1, entry_dist, cell_h, wall_x, entry_side,
										cell.side_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.side_stride, true, 1.0f);
								} else {
									queue_trans_vert(x, m0, dy1, entry_dist, cell_h, wall_x, entry_side,
										cell.side_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.side_stride, true, 1.0f);
								}
							}
							if (dy0 < m0) {
								draw_vertical_raw(x, dy0, m0, entry_dist, cell.extrude_top, wall_x, entry_side,
									cell.upper_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.upper_stride, true, 1.0f);
							}
							y_bottom = std::min(y_bottom, cell.side_opaque ? dy0 : m0);
							PushColumnSpan(x, entry_dist, y_top, y_bottom);
						} else if (cell.has_extrude && cell.upper_opaque) {
							emit_tile_wall(dy0, dy1, solid_top, cell.upper_px, cell.upper_stride, true);
						} else {
							emit_tile_wall(dy0, dy1, cell_h, cell.side_px, cell.side_stride, cell.side_opaque);
						}
					}
				}

				// Hanging wall overlay (ladders, stairs, windows, paintings, torches, signs)
				if (cell.has_wall_hang && cell.upper_px && solid_top > prev_top_h) {
					const uint8_t hit_face = Raycast::GetHitFaceMask(entry_side, ray_dir_x, ray_dir_y);
					if (cell.wall_hang_faces & hit_face) {
						const float hang_bot = (cell.wall_hang_z_rel ? prev_top_h : 0.0f) + cell.wall_hang_z;
						const float hang_top = hang_bot + cell.wall_hang_h;
						const int hy0 = std::max(y_top, Raycast::ProjectEdgeY(horizon_y, camera_z, hang_top, inv_e));
						const int hy1 = std::min(y_bot_before_wall, Raycast::ProjectEdgeY(horizon_y, camera_z, hang_bot, inv_e));
						if (hy0 < hy1) {
							draw_vertical_raw(x, hy0, hy1, entry_dist, hang_top, wall_x, entry_side,
								cell.upper_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.upper_stride,
								cell.wall_hang_repeat, cell.wall_hang_h);
						}
					}
				}

				// Transparent / cutout extruded side face (does NOT block y_bottom)
				if (has_trans_extrude && cell.upper_px && cell.extrude_top > cell_h) {
					const int ey0 = std::max(y_top, Raycast::ProjectEdgeY(horizon_y, camera_z, cell.extrude_top, inv_e));
					const int ey1 = std::min(y_bottom, Raycast::ProjectEdgeY(horizon_y, camera_z, cell_h, inv_e));
					queue_trans_vert(x, ey0, ey1, entry_dist, cell.extrude_top, wall_x, entry_side,
						cell.upper_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.upper_stride, true, 1.0f);
				}
			}

			if (y_top >= y_bottom) {
				break;
			}

			const bool height_changed = (!first_step && std::fabs(cell_end_top_h - prev_top_h) > 1e-4f);

			auto project_floor_span = [&](float plane_z, int& out_y0, int& out_y1) {
				out_y0 = std::max(y_top, Raycast::ProjectEdgeY(horizon_y, camera_z, plane_z, focal / exit_dist));
				out_y1 = y_bottom;
				if (!first_step && entry_dist > 0.001f) {
					out_y1 = std::min(y_bottom, Raycast::ProjectEdgeY(horizon_y, camera_z, plane_z, focal / entry_dist));
				}
				return out_y0 < out_y1;
			};

			// Horizontal top / floor surface (exact pixel-center rounding)
			if (solid_block_ev != nullptr) {
				if (camera_z > solid_block_top && exit_dist > 0.001f) {
					int sy0 = 0, sy1 = 0;
					if (project_floor_span(solid_block_top, sy0, sy1)) {
						draw_horizontal_raw(x, sy0, sy1, solid_block_top, ray_dir_x, ray_dir_y, map_x, map_y,
							solid_block_ev->px + solid_block_ev->src_y * solid_block_ev->stride + solid_block_ev->src_x,
							solid_block_ev->stride);
						if (sy0 < y_bottom) {
							y_bottom = sy0;
							if (height_changed) {
								PushColumnSpan(x, exit_dist, y_top, y_bottom);
							}
						}
					}
				}
			} else if (camera_z > solid_top && exit_dist > 0.001f && y_top < y_bottom) {
				int sy0 = 0, sy1 = 0;
				if (project_floor_span(solid_top, sy0, sy1)) {
					if (cell.has_extrude && cell.upper_opaque) {
						draw_horizontal_raw(x, sy0, sy1, solid_top, ray_dir_x, ray_dir_y, map_x, map_y, cell.upper_px, cell.upper_stride);
					} else {
						draw_horizontal_raw(x, sy0, sy1, solid_top, ray_dir_x, ray_dir_y, map_x, map_y, cell.lower_px, cell.lower_stride);
					}

					// Flat upper-layer decal on the floor (rugs, grates, cracks, bones)
					if (cell.has_floor_flat && cell.upper_px) {
						const float fz = (cell.floor_flat_z_rel ? cell_h : 0.0f) + cell.floor_flat_z;
						if (std::fabs(fz - solid_top) < 1e-4f) {
							draw_horizontal_raw(x, sy0, sy1, fz, ray_dir_x, ray_dir_y, map_x, map_y, cell.upper_px, cell.upper_stride);
						} else if (camera_z > fz) {
							int fy0 = 0, fy1 = 0;
							if (project_floor_span(fz, fy0, fy1)) {
								const float fdepth = (entry_dist + exit_dist) * 0.5f;
								queue_trans_horiz(x, fy0, fy1, fdepth, fz, ray_dir_x, ray_dir_y, map_x, map_y, cell.upper_px, cell.upper_stride);
							}
						}
					}

					if (sy0 < y_bottom) {
						y_bottom = sy0;
						if (height_changed) {
							PushColumnSpan(x, exit_dist, y_top, y_bottom);
						}
					}
				}
			}

			// Transparent / cutout extruded top cap
			if (has_trans_extrude && cell.upper_px && camera_z > cell.extrude_top && exit_dist > 0.001f && y_top < y_bottom) {
				int ty0 = 0, ty1 = 0;
				if (project_floor_span(cell.extrude_top, ty0, ty1)) {
					const float tdepth = (entry_dist + exit_dist) * 0.5f;
					queue_trans_horiz(x, ty0, ty1, tdepth, cell.extrude_top, ray_dir_x, ray_dir_y, map_x, map_y, cell.upper_px, cell.upper_stride);
				}
			}

			// Overhead ceiling plane
			if (cell.has_ceiling && exit_dist > 0.001f && y_top < y_bottom && camera_z < cell.ceil_z) {
				int cy0 = y_top;
				if (!first_step && entry_dist > 0.001f) {
					cy0 = std::max(y_top, Raycast::ProjectEdgeY(horizon_y, camera_z, cell.ceil_z, focal / entry_dist));
				}
				const int cy1 = std::min(y_bottom, Raycast::ProjectEdgeY(horizon_y, camera_z, cell.ceil_z, focal / exit_dist));
				if (cy0 < cy1) {
					if (cell.upper_opaque) {
						draw_horizontal_raw(x, cy0, cy1, cell.ceil_z, ray_dir_x, ray_dir_y, map_x, map_y, cell.upper_px, cell.upper_stride);
						if (cy1 > y_top) {
							y_top = cy1;
							PushColumnSpan(x, exit_dist, y_top, y_bottom);
						}
					} else {
						const float cdepth = (entry_dist + exit_dist) * 0.5f;
						queue_trans_horiz(x, cy0, cy1, cdepth, cell.ceil_z, ray_dir_x, ray_dir_y, map_x, map_y, cell.upper_px, cell.upper_stride);
					}
				}
			}

			if (exit_dist >= max_dist) {
				if (fog.enabled && y_top < y_bottom) {
					const int fy0 = std::max(y_top, horizon_floor_y);
					for (int y = fy0; y < y_bottom; ++y) {
						dst_pixels[y * dst_stride + x] = fog.px;
					}
				}
				break;
			}

			prev_top_h = cell_end_top_h;
			entry_dist = exit_dist;
			entry_side = next_side;
			map_x = next_map_x;
			map_y = next_map_y;
			first_step = false;
		}
	}
}
