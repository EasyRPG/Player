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
#include "game_event.h"
#include "game_map.h"
#include "game_player.h"
#include "game_vehicle.h"
#include "main_data.h"
#include "options.h"
#include "raycast/raycast_constants.h"
#include "raycast/raycast_math.h"
#include "raycast/raycast_pixel.h"
#include "scene_map.h"

float RaycastView::ComputeSpriteHeight(int tex_h, float fallback) const {
	if (sprite_pixel_match) {
		return static_cast<float>(tex_h) / Raycast::kTileSizeF;
	}
	return fallback * (static_cast<float>(tex_h) / Raycast::kCharSpriteHeightF);
}

void RaycastView::EmitUpperTileBillboards(Scene_Map& scene, int rx, int ry, int upper_idx, std::vector<Billboard>& out) {
	if (upper_idx <= 0) return;

	auto push_tile_bb = [&](float wx, float wy, float z, float h, float bias, int order, BitmapRef tex, bool sq) {
		if (!tex || tex->bpp() != 4) return;
		Billboard bb;
		bb.world_x = wx;
		bb.world_y = wy;
		bb.z_offset = z;
		bb.height_scale = h;
		bb.min_depth = 0.1f;
		bb.depth_bias = bias;
		bb.layer_order = order;
		bb.src_w = tex->GetWidth();
		bb.src_h = tex->GetHeight();
		bb.texture = std::move(tex);
		bb.square_tile = sq;
		bb.is_tile = true;
		out.push_back(std::move(bb));
	};

	auto uit = upper_tile_rules.find(upper_idx);
	if (uit == upper_tile_rules.end()) {
		if (default_upper_mode != UpperTileMode::Billboard && default_upper_mode != UpperTileMode::Auto) {
			return;
		}
		if (const CachedTile* ct = GetTileTexture(scene, rx, ry, 1); ct && ct->tex) {
			const float base_z = cells[ry * map_w + rx].floor_h;
			const float h = ComputeSpriteHeight(ct->tex->GetHeight(), event_height);
			push_tile_bb(rx + 0.5f, ry + 0.5f, base_z, h, 0.0f, 0, ct->tex, true);
		}
		return;
	}

	const UpperTileRule& rule = uit->second;
	if (rule.mode != UpperTileMode::Billboard && rule.mode != UpperTileMode::Auto) return;

	const float wx = static_cast<float>(rx) + 0.5f + rule.shift_x;
	const float wy = static_cast<float>(ry) + 0.5f + rule.shift_y;
	const CellData* anchor_cell = GetCell(Raycast::SafeFloor(wx), Raycast::SafeFloor(wy));
	const float base_z = (rule.z_relative && anchor_cell) ? anchor_cell->floor_h : 0.0f;

	if (const CachedTile* ct = GetTileTexture(scene, rx, ry, 1); ct && ct->tex) {
		const float h = rule.has_height ? rule.height : ComputeSpriteHeight(ct->tex->GetHeight(), event_height);
		push_tile_bb(wx, wy, base_z + rule.z, h, rule.depth_bias, 0, ct->tex, rule.square_tile);
	}

	int extra_order = 1;
	for (const auto& sb : rule.stack) {
		if (const CachedTile* sct = GetChipsetUpperTexture(sb.tile); sct && sct->tex) {
			const float sh = sb.has_height ? sb.height : ComputeSpriteHeight(sct->tex->GetHeight(), event_height);
			push_tile_bb(wx + sb.shift_x, wy + sb.shift_y, base_z + sb.z, sh, sb.depth_bias, extra_order++, sct->tex, true);
		}
	}
}

void RaycastView::RenderBillboards(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
	int floor_clip_top, float camera_z, float horizon_y, float focal,
	float dir_x, float dir_y, float plane_x, float plane_y,
	float inv_det, uint32_t frames, bool skip_col_clip) {

	const bool loop_h = IsLoopHorizontal();
	const bool loop_v = IsLoopVertical();
	const float plane_len = ComputeEffectivePlaneLen();
	const float inv_focal_val = 1.0f / focal;
	const int cam_dir = Raycast::AngleToDirection(cam_angle);

	const auto pf = Raycast::PixelFormatShifts::Current();
	const auto fog = Raycast::FogParams::Create(fog_enabled, fog_color, fog_start, fog_end);
	const float* inv_d_arr = inv_denom_table.data();
	const uint32_t shade_256 = side_shade_256;

	auto draw_trans_col = [&](const TransColDraw& td) {
		int clip_y0 = floor_clip_top;
		int clip_y1 = screen_h;
		if (!skip_col_clip) {
			QueryColumnClip(td.x, td.depth, screen_h, floor_clip_top, clip_y0, clip_y1);
		}
		const int y0 = std::max(td.y0, clip_y0);
		const int y1 = std::min(td.y1, clip_y1);
		if (y0 >= y1 || !td.tex_px) return;
		const uint32_t alpha_256 = td.opacity + (td.opacity >> 7);

		if (td.is_horiz) {
			Raycast::DrawHorizontalTexturedSpan(
				dst_pixels, dst_stride, td.x, y0, y1, td.z_ref, td.rdx, td.rdy,
				td.map_x, td.map_y, td.tex_px, td.tex_stride,
				cam_x, cam_y, camera_z, focal, inv_d_arr, max_ray_dist, false, fog, pf, alpha_256);
		} else {
			Raycast::DrawVerticalTexturedSpan(
				dst_pixels, dst_stride, td.x, y0, y1, td.depth, td.z_ref, td.wall_x, td.side,
				td.tex_px, td.tex_src_x, td.tex_src_y, td.tex_w, td.tex_h, td.tex_stride,
				td.repeat, td.world_h, camera_z, horizon_y, inv_focal_val, shade_256, fog, pf, alpha_256);
		}
	};

	auto push_sprite_bb = [&](float wx, float wy, float z, float h_scale, float sx_scale, float sy_scale,
		float min_d, float bias, float off_x, float off_y, const ResolvedSprite& rs, bool sq, bool is_tile) {
		if (rs.opacity == 0) return;
		Billboard bb;
		bb.world_x = loop_h ? Raycast::WrapCoord(wx, map_w) : wx;
		bb.world_y = loop_v ? Raycast::WrapCoord(wy, map_h) : wy;
		bb.z_offset = z;
		bb.height_scale = h_scale;
		bb.scale_x = sx_scale;
		bb.scale_y = sy_scale;
		bb.min_depth = min_d;
		bb.depth_bias = bias;
		bb.screen_off_x = off_x;
		bb.screen_off_y = off_y;
		bb.opacity = rs.opacity;
		bb.src_x = rs.src_x;
		bb.src_y = rs.src_y;
		bb.src_w = rs.src_w;
		bb.src_h = rs.src_h;
		bb.texture = rs.texture;
		bb.square_tile = sq;
		bb.is_tile = is_tile;
		billboard_entries.push_back(std::move(bb));
	};

	auto emit_override_bb = [&](const SpriteOverride& ov, float base_x, float base_y, float base_z,
		int facing, int anim_frame, float min_d, float default_bias, float fallback_h) {
		ResolvedSprite rs;
		if (!ResolveSpriteOverride(ov, facing, anim_frame, frames, rs)) return false;
		const float wx = (ov.has_world_pos ? ov.world_x : base_x) + ov.shift_x;
		const float wy = (ov.has_world_pos ? ov.world_y : base_y) + ov.shift_y;
		const float h_scale = ov.has_world_height ? ov.world_height : ComputeSpriteHeight(rs.src_h, fallback_h);
		const float bias = (ov.depth_bias != 0.0f) ? ov.depth_bias : default_bias;
		push_sprite_bb(wx, wy, (ov.z_relative ? base_z : 0.0f) + ov.z,
			h_scale, ov.scale_x, ov.scale_y, min_d, bias, ov.off_x, ov.off_y, rs, ov.square_tile, false);
		return true;
	};

	// Emit upper-layer tile billboards: all of them on fast flat pass, or shifted ones missed by DDA
	const auto& pending_upper = skip_col_clip ? all_upper_bb_cells : shifted_upper_cells;
	for (const auto& sc : pending_upper) {
		const int cidx = sc.ry * map_w + sc.rx;
		if (upper_visited[cidx] == visit_stamp) continue;
		upper_visited[cidx] = visit_stamp;
		EmitUpperTileBillboards(scene, sc.rx, sc.ry, sc.upper_idx, billboard_entries);
	}

	// Emit multi-tile composite billboards
	for (const auto& inst : composite_instances) {
		const CompositeRule& rule = composite_rules[inst.rule_idx];
		BitmapRef tex = GetCompositeTexture(inst.rule_idx);
		if (!tex || tex->bpp() != 4) continue;
		const CellData* anchor_cell = GetCell(inst.anchor_x, inst.anchor_y);
		const float base_z = (rule.z_relative && anchor_cell) ? anchor_cell->floor_h : 0.0f;
		const int tw = tex->GetWidth();
		const int th = tex->GetHeight();
		const float ch = rule.has_height ? rule.height : ComputeSpriteHeight(th, event_height);
		ResolvedSprite rs{ std::move(tex), 0, 0, tw, th, 255 };
		push_sprite_bb(inst.world_x, inst.world_y, base_z + rule.z, ch, 1.0f, 1.0f, 0.1f, rule.depth_bias,
			0.0f, 0.0f, rs, false, true);
	}

	// Emit hero billboard in third-person mode (including Manual camera mode)
	if (third_person) {
		auto& player = *Main_Data::game_player;
		float hero_z = 0.0f;
		if (const CellData* hc = GetCell(player.GetX(), player.GetY())) hero_z = hc->floor_h;

		bool handled_hero = false;
		if (has_hero_override) {
			handled_hero = !hero_override.visible ||
				emit_override_bb(hero_override, player_x, player_y, hero_z,
					player.GetFacing(), player.GetAnimFrame(),
					Raycast::kThirdPersonMinHeroDepth, Raycast::kThirdPersonHeroDepthBias, hero_height);
		}

		if (!handled_hero) {
			BitmapRef hero_tex;
			if (player.IsAboard()) {
				if (auto* vehicle = player.GetVehicle()) {
					const int vid = vehicle->GetVehicleType();
					const int char_id = (vid == Game_Vehicle::Boat) ? Game_Character::CharBoat
						: (vid == Game_Vehicle::Ship) ? Game_Character::CharShip
						: Game_Character::CharAirship;
					hero_tex = scene.GetEventSprite(char_id, cam_dir, false);
					if (vehicle->IsFlying()) hero_z += (static_cast<float>(vehicle->GetAltitude()) * Raycast::kFlightElevationMult) / Raycast::kTileSizeF;
				}
			} else {
				hero_tex = scene.GetEventSprite(Game_Character::CharPlayer, cam_dir, false);
				hero_z += (static_cast<float>(player.GetJumpHeight()) * Raycast::kJumpHeightScale) / Raycast::kTileSizeF;
			}
			if (hero_tex && hero_tex->bpp() == 4) {
				ResolvedSprite rs_hero{ hero_tex, 0, 0, hero_tex->GetWidth(), hero_tex->GetHeight(), 255 };
				const float h_scale = ComputeSpriteHeight(rs_hero.src_h, hero_height);
				push_sprite_bb(player_x, player_y, hero_z, h_scale, 1.0f, 1.0f,
					Raycast::kThirdPersonMinHeroDepth, Raycast::kThirdPersonHeroDepthBias,
					0.0f, 0.0f, rs_hero, false, false);
			}
		}
	}

	// Emit map events
	for (auto& ev : Game_Map::GetEvents()) {
		if (!ev.IsActive() || !ev.GetActivePage()) continue;
		const auto name = ev.GetName();
		if (name == "[WALL]" || name == "[WALL_S]") continue;
		if (name == "[WALL_D]" && !ev.GetThrough()) continue;

		float ex = static_cast<float>(ev.GetSpriteX()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		float ey = static_cast<float>(ev.GetSpriteY()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		if (loop_h) ex = Raycast::WrapCoord(ex, map_w);
		if (loop_v) ey = Raycast::WrapCoord(ey, map_h);
		float base_z = 0.0f;
		if (const CellData* ec = GetCell(ev.GetX(), ev.GetY())) base_z = ec->floor_h;
		const float ez = base_z + (static_cast<float>(ev.GetJumpHeight()) * Raycast::kJumpHeightScale) / Raycast::kTileSizeF;

		if (const SpriteOverride* ov = FindEventSpriteOverride(ev.GetId())) {
			if (ov->visible) {
				emit_override_bb(*ov, ex, ey, ez, ev.GetFacing(), ev.GetAnimFrame(), 0.1f, 0.0f, event_height);
			}
		} else {
			BitmapRef tex = scene.GetEventSprite(ev.GetId(), cam_dir, false);
			if (!tex || tex->bpp() != 4) continue;
			const bool is_tile = ev.HasTileSprite();
			ResolvedSprite rs{ tex, 0, 0, tex->GetWidth(), tex->GetHeight(), 255 };
			push_sprite_bb(ex, ey, ez, ComputeSpriteHeight(rs.src_h, event_height), 1.0f, 1.0f,
				0.1f, 0.0f, 0.0f, 0.0f, rs, is_tile, is_tile);
		}
	}

	// Emit unbound / free custom sprites (Mode 7 add_sprite with world coordinates)
	for (const auto& [tag, ov] : sprite_overrides) {
		if (ov.event_id >= 0 || !ov.has_world_pos || !ov.visible) continue;
		float wx = ov.world_x + ov.shift_x;
		float wy = ov.world_y + ov.shift_y;
		if (loop_h) wx = Raycast::WrapCoord(wx, map_w);
		if (loop_v) wy = Raycast::WrapCoord(wy, map_h);
		float base_z = 0.0f;
		if (ov.z_relative) {
			if (const CellData* c = GetCell(Raycast::SafeFloor(wx), Raycast::SafeFloor(wy))) base_z = c->floor_h;
		}
		emit_override_bb(ov, ov.world_x, ov.world_y, base_z, 0, 0, 0.1f, 0.0f, event_height);
	}

	// Emit parked vehicles
	for (int vid : { Game_Vehicle::Boat, Game_Vehicle::Ship, Game_Vehicle::Airship }) {
		auto* vehicle = Game_Map::GetVehicle(static_cast<Game_Vehicle::Type>(vid));
		if (!vehicle || !vehicle->IsInCurrentMap() || vehicle->IsAboard()) continue;
		const int char_id = (vid == Game_Vehicle::Boat) ? Game_Character::CharBoat
			: (vid == Game_Vehicle::Ship) ? Game_Character::CharShip
			: Game_Character::CharAirship;
		BitmapRef tex = scene.GetEventSprite(char_id, cam_dir, false);
		if (!tex || tex->bpp() != 4) continue;
		const float vx = static_cast<float>(vehicle->GetSpriteX()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		const float vy = static_cast<float>(vehicle->GetSpriteY()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		float vz = 0.0f;
		if (const CellData* vc = GetCell(vehicle->GetX(), vehicle->GetY())) vz = vc->floor_h;
		if (vehicle->IsFlying()) vz += (static_cast<float>(vehicle->GetAltitude()) * Raycast::kFlightElevationMult) / Raycast::kTileSizeF;
		ResolvedSprite rs{ tex, 0, 0, tex->GetWidth(), tex->GetHeight(), 255 };
		push_sprite_bb(vx, vy, vz, ComputeSpriteHeight(rs.src_h, event_height), 1.0f, 1.0f,
			0.1f, 0.0f, 0.0f, 0.0f, rs, false, false);
	}

	const float inv_screen_w = 1.0f / static_cast<float>(std::max(1, screen_w));
	const float max_bound = max_ray_dist * (plane_len + 0.5f);
	const float cull_dist_limit = fog_enabled ? std::min(max_ray_dist, fog_end) : max_ray_dist;

	draw_entries.clear();
	for (const auto& e : billboard_entries) {
		const float eff_x = e.world_x + global_obj_off_x;
		const float eff_y = e.world_y + global_obj_off_y;
		const float base_sx = Raycast::ShortestLinearDelta(cam_x, eff_x, loop_h, map_w);
		const float base_sy = Raycast::ShortestLinearDelta(cam_y, eff_y, loop_v, map_h);
		const float raw_aspect = static_cast<float>(e.src_w) / static_cast<float>(std::max(1, e.src_h));
		const float eff_aspect = (e.square_tile ? 1.0f : raw_aspect) * (e.is_tile ? 1.0f : sprite_scale_x * e.scale_x);
		const float eff_h = e.height_scale * (e.is_tile ? 1.0f : sprite_scale_y * e.scale_y);
		const float world_half_w = eff_h * eff_aspect * 0.5f;
		const float cull_bound = max_bound + world_half_w;
		const float tx_half_w_base = eff_h * eff_aspect * focal * inv_screen_w;
		const float off_x_ndc = std::fabs(e.screen_off_x) * (2.0f * inv_screen_w);

		const int kx_min = (loop_h && map_w > 0) ? static_cast<int>(std::ceil((-cull_bound - base_sx) / static_cast<float>(map_w))) : 0;
		const int kx_max = (loop_h && map_w > 0) ? static_cast<int>(std::floor((cull_bound - base_sx) / static_cast<float>(map_w))) : 0;
		const int ky_min = (loop_v && map_h > 0) ? static_cast<int>(std::ceil((-cull_bound - base_sy) / static_cast<float>(map_h))) : 0;
		const int ky_max = (loop_v && map_h > 0) ? static_cast<int>(std::floor((cull_bound - base_sy) / static_cast<float>(map_h))) : 0;

		for (int ky = ky_min; ky <= ky_max; ++ky) {
			const float sy = base_sy + static_cast<float>(ky * map_h);
			for (int kx = kx_min; kx <= kx_max; ++kx) {
				const float sx = base_sx + static_cast<float>(kx * map_w);
				const float depth = inv_det * (-plane_y * sx + plane_x * sy);
				if (depth <= e.min_depth || depth >= cull_dist_limit) continue;
				const float transform_x = inv_det * (dir_y * sx - dir_x * sy);
				const float tx_half_w = tx_half_w_base + off_x_ndc * depth;
				if (std::fabs(transform_x) > depth + tx_half_w) continue;
				ElevBillboard eb;
				static_cast<Billboard&>(eb) = e;
				eb.world_x = cam_x + sx;
				eb.world_y = cam_y + sy;
				eb.depth = depth;
				draw_entries.push_back(std::move(eb));
			}
		}
	}

	std::sort(draw_entries.begin(), draw_entries.end(), [](const ElevBillboard& a, const ElevBillboard& b) {
		const float da = a.depth - a.depth_bias;
		const float db = b.depth - b.depth_bias;
		if (std::fabs(da - db) > 1e-4f) return da > db;
		if (std::fabs(a.z_offset - b.z_offset) > 1e-4f) return a.z_offset < b.z_offset;
		return a.layer_order < b.layer_order;
	});

	std::sort(trans_draws.begin(), trans_draws.end(), [](const TransColDraw& a, const TransColDraw& b) {
		return a.depth > b.depth;
	});

	// Interleave deferred transparent extrude/ceiling/door columns and billboards back-to-front
	size_t td_idx = 0;
	const size_t td_count = trans_draws.size();

	for (const auto& bb : draw_entries) {
		const float test_depth = std::max(0.01f, bb.depth - bb.depth_bias);
		while (td_idx < td_count && trans_draws[td_idx].depth >= test_depth) {
			draw_trans_col(trans_draws[td_idx++]);
		}

		const float sx = bb.world_x - cam_x;
		const float sy = bb.world_y - cam_y;
		const float transform_x = inv_det * (dir_y * sx - dir_x * sy);
		const float transform_y = bb.depth;
		const int sprite_screen_x = static_cast<int>(std::lround((screen_w * 0.5f) * (1.0f + transform_x / transform_y) + bb.screen_off_x));

		const int src_w = bb.src_w;
		const int src_h = bb.src_h;
		const int tex_stride = bb.texture->pitch() / static_cast<int>(sizeof(uint32_t));
		const auto* tex_pixels = static_cast<const uint32_t*>(bb.texture->pixels());

		const float wall_h = focal / transform_y;
		const int base_y = static_cast<int>(std::lround(horizon_y + ((camera_z - bb.z_offset) * focal) / transform_y + bb.screen_off_y));
		const float raw_aspect = static_cast<float>(src_w) / static_cast<float>(std::max(1, src_h));
		const float sprite_hf = wall_h * bb.height_scale * (bb.is_tile ? 1.0f : sprite_scale_y * bb.scale_y);
		const float sprite_wf = sprite_hf * (bb.square_tile ? 1.0f : raw_aspect) * (bb.is_tile ? 1.0f : sprite_scale_x * bb.scale_x);
		const int sprite_h = std::max(1, static_cast<int>(std::lround(sprite_hf)));
		const int sprite_w = std::max(1, static_cast<int>(std::lround(sprite_wf)));

		const int raw_y0 = base_y - sprite_h;
		const int raw_x0 = sprite_screen_x - sprite_w / 2;
		const int draw_y0 = std::max(floor_clip_top, raw_y0);
		const int draw_y1 = std::min(screen_h, base_y);
		const int draw_x0 = std::max(0, raw_x0);
		const int draw_x1 = std::min(screen_w, raw_x0 + sprite_w);
		if (draw_y0 >= draw_y1 || draw_x0 >= draw_x1) continue;

		// 16.16 fixed-point stepping with 64-bit initial offsets prevents overflow on large close-up sprites
		const int64_t tex_x_step = (static_cast<int64_t>(src_w) << 16) / sprite_w;
		const int64_t tex_y_step = (static_cast<int64_t>(src_h) << 16) / sprite_h;
		int64_t tex_x_fp = static_cast<int64_t>(draw_x0 - raw_x0) * tex_x_step;
		const int64_t tex_y_start_fp = static_cast<int64_t>(draw_y0 - raw_y0) * tex_y_step;

		const uint32_t fog_t = Raycast::ComputeFogFactor(transform_y, fog);
		const uint32_t alpha_256 = bb.opacity + (bb.opacity >> 7);

		for (int stripe = draw_x0; stripe < draw_x1; ++stripe, tex_x_fp += tex_x_step) {
			int clip_y0 = floor_clip_top;
			int clip_y1 = screen_h;
			if (!skip_col_clip) {
				QueryColumnClip(stripe, test_depth, screen_h, floor_clip_top, clip_y0, clip_y1);
			}

			const int y0 = std::max(draw_y0, clip_y0);
			const int y1 = std::min(draw_y1, clip_y1);
			if (y0 >= y1) continue;

			const int tex_x = bb.src_x + std::min(src_w - 1, std::max(0, static_cast<int>(tex_x_fp >> 16)));
			const uint32_t* tex_col = tex_pixels + tex_x;
			int64_t tex_y_fp = (y0 == draw_y0) ? tex_y_start_fp : (static_cast<int64_t>(y0 - raw_y0) * tex_y_step);

			if (alpha_256 >= 256u) {
				for (int y = y0; y < y1; ++y, tex_y_fp += tex_y_step) {
					const int tex_y = bb.src_y + std::min(src_h - 1, std::max(0, static_cast<int>(tex_y_fp >> 16)));
					const uint32_t px = tex_col[tex_y * tex_stride];
					Raycast::EmitAlphaPixel(dst_pixels[y * dst_stride + stripe], px, fog_t, false, 256u, fog, pf);
				}
			} else {
				for (int y = y0; y < y1; ++y, tex_y_fp += tex_y_step) {
					const int tex_y = bb.src_y + std::min(src_h - 1, std::max(0, static_cast<int>(tex_y_fp >> 16)));
					const uint32_t px = Raycast::ScalePremulFast(tex_col[tex_y * tex_stride], alpha_256, pf);
					Raycast::EmitAlphaPixel(dst_pixels[y * dst_stride + stripe], px, fog_t, false, 256u, fog, pf);
				}
			}
		}
	}

	while (td_idx < td_count) {
		draw_trans_col(trans_draws[td_idx++]);
	}
}
