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
#include <climits>
#include <cmath>
#include "game_actor.h"
#include "game_map.h"
#include "game_party.h"
#include "game_player.h"
#include "game_screen.h"
#include "game_system.h"
#include "game_vehicle.h"
#include "input.h"
#include "main_data.h"
#include "output.h"
#include "player.h"
#include "rand.h"
#include "raycast/raycast_constants.h"
#include "raycast/raycast_math.h"
#include "scene.h"
#include "scene_gameover.h"
#include "utils.h"
#include <lcf/data.h>
#include <lcf/reader_util.h>

namespace {

bool ApplyFreeStepEffects(Game_Player& player) {
	Main_Data::game_party->IncSteps();
	if (Main_Data::game_party->ApplyStateDamage()) {
		Main_Data::game_screen->FlashMapStepDamage();
	}

	if (player.InAirship()) {
		return false;
	}

	const int tx = player.GetX();
	const int ty = player.GetY();
	const int terrain_id = Game_Map::GetTerrainTag(tx, ty);
	const auto* terrain = lcf::ReaderUtil::GetElement(lcf::Data::terrains, terrain_id);
	if (!terrain) {
		Output::Warning("RaycastView: Invalid terrain ID {} at ({}, {})", terrain_id, tx, ty);
		return false;
	}

	bool red_flash = false;
	if (terrain->damage != 0) {
		for (auto* hero : Main_Data::game_party->GetActors()) {
			if (terrain->damage < 0 || !hero->PreventsTerrainDamage()) {
				if (terrain->damage > 0) {
					red_flash = true;
				}
				if (terrain->easyrpg_damage_in_percent) {
					int value = std::max<int>(1, std::abs(hero->GetMaxHp() * terrain->damage / 100));
					hero->ChangeHp((terrain->damage > 0 ? -value : value), terrain->easyrpg_damage_can_kill);
				} else {
					hero->ChangeHp(-terrain->damage, terrain->easyrpg_damage_can_kill);
				}
			}
		}
		if (terrain->damage > 0 && terrain->easyrpg_damage_can_kill) {
			if (!Main_Data::game_party->IsAnyActive() && Main_Data::game_party->GetBattlerCount() > 0) {
				Scene::instance->SetRequestedScene(std::make_shared<Scene_Gameover>());
				return true;
			}
		}
	}

	if ((!terrain->on_damage_se || red_flash) && Player::IsRPG2k3()) {
		Main_Data::game_system->SePlay(terrain->footstep);
	}

	if (red_flash) {
		Main_Data::game_screen->FlashMapStepDamage();
	}

	if ((Player::debug_flag && Input::IsPressed(Input::DEBUG_THROUGH)) || player.IsFlying()) {
		return false;
	}

	const int encounter_steps = Game_Map::GetEncounterSteps();
	if (encounter_steps <= 0) {
		player.SetTotalEncounterRate(0);
		return false;
	}

	const int new_rate = player.GetTotalEncounterRate() + terrain->encounter_rate;
	player.SetTotalEncounterRate(new_rate);

	struct Row {
		int ratio;
		float pmod;
	};
	static constexpr Row enc_table[] = {
		{ 0, 0.0625f },
		{ 20, 0.125f },
		{ 40, 0.25f },
		{ 60, 0.5f },
		{ 100, 2.0f },
		{ 140, 4.0f },
		{ 160, 8.0f },
		{ 180, 16.0f },
		{ INT_MAX, 16.0f }
	};
	const int ratio = new_rate / encounter_steps;
	int idx = 0;
	while (ratio >= enc_table[idx + 1].ratio) {
		++idx;
	}
	const float p = (1.0f / static_cast<float>(encounter_steps)) * enc_table[idx].pmod * (static_cast<float>(terrain->encounter_rate) / 100.0f);
	if (Rand::PercentChance(p)) {
		player.SetTotalEncounterRate(0);
		player.SetEncounterCalling(true);
	}

	return false;
}

} // namespace

bool RaycastView::IsLoopHorizontal() const {
	switch (wrap_mode) {
	case WrapMode::Wrap: return true;
	case WrapMode::Clamp: return false;
	case WrapMode::Auto:
	default: return Game_Map::LoopHorizontal();
	}
}

bool RaycastView::IsLoopVertical() const {
	switch (wrap_mode) {
	case WrapMode::Wrap: return true;
	case WrapMode::Clamp: return false;
	case WrapMode::Auto:
	default: return Game_Map::LoopVertical();
	}
}

float RaycastView::ComputeEffectivePlaneLen() const {
	return std::tan(fov_rad * 0.5f) / focal_scale_x;
}

float RaycastView::ComputeFocal() const {
	const float base_plane = std::tan(fov_rad * 0.5f);
	const int sw = surface ? surface->GetWidth() : Player::screen_width;
	return ((static_cast<float>(sw) * 0.5f) / base_plane) * focal_scale_y;
}

float RaycastView::ComputeCameraZ() const {
	switch (target_mode) {
	case TargetMode::None: {
		float base = 0.0f;
		if (free_z_relative) {
			if (const CellData* c = GetCell(Raycast::SafeFloor(cam_x), Raycast::SafeFloor(cam_y))) {
				base = c->floor_h;
			}
		}
		return base + free_z;
	}
	case TargetMode::Point: {
		float base = 0.0f;
		if (point_cam_z_relative) {
			float target_base = 0.0f;
			if (point_z_relative) {
				if (const CellData* c = GetCell(Raycast::SafeFloor(point_x), Raycast::SafeFloor(point_y))) {
					target_base = c->floor_h;
				}
			}
			base = target_base + point_z;
		}
		return base + point_off_z;
	}
	case TargetMode::Player:
	default: {
		float base = 0.0f;
		if (follow_z_relative) {
			auto& player = *Main_Data::game_player;
			if (const CellData* c = GetCell(player.GetX(), player.GetY())) {
				base = c->floor_h;
			}
			float elev_px = static_cast<float>(player.GetJumpHeight());
			if (player.InAirship()) {
				if (auto* airship = Game_Map::GetVehicle(Game_Vehicle::Airship)) {
					elev_px += static_cast<float>(airship->GetAltitude()) * Raycast::kFlightElevationMult;
				}
			}
			base += (elev_px * Raycast::kZScaleFactor) / Raycast::kTileSizeF;
		}
		return base + follow_off_z;
	}
	}
}

float RaycastView::ComputeHorizonY(int screen_h) const {
	const float focal = ComputeFocal();
	return static_cast<float>(screen_h) * 0.5f + std::tan(pitch_rad) * focal + horizon_offset_px;
}

float RaycastView::ComputeThirdPersonOffset(float origin_x, float origin_y, float angle, float max_dist) const {
	if (max_dist <= 0.0f) return 0.0f;
	const bool loop_h = IsLoopHorizontal();
	const bool loop_v = IsLoopVertical();
	if (!loop_h && (origin_x < 0.0f || origin_x >= static_cast<float>(map_w))) return 0.0f;
	if (!loop_v && (origin_y < 0.0f || origin_y >= static_cast<float>(map_h))) return 0.0f;

	const float base_eye = ComputeCameraZ();
	const float ray_dir_x = -std::cos(angle);
	const float ray_dir_y = -std::sin(angle);
	const float delta_dist_x = (ray_dir_x == 0.0f) ? 1e30f : std::fabs(1.0f / ray_dir_x);
	const float delta_dist_y = (ray_dir_y == 0.0f) ? 1e30f : std::fabs(1.0f / ray_dir_y);

	auto is_solid = [&](int mx, int my) {
		const CellData* c = GetCell(mx, my);
		if (!c || c->solid_top >= base_eye - 0.1f) return true;
		if (const WallEvent* we = GetWallEventAt(mx, my)) {
			if (we->is_solid && we->opaque) return true;
		}
		return false;
	};

	auto cast_back_ray = [&](float sx, float sy) {
		int map_x = Raycast::SafeFloor(sx);
		int map_y = Raycast::SafeFloor(sy);
		int step_x = (ray_dir_x < 0.0f) ? -1 : 1;
		int step_y = (ray_dir_y < 0.0f) ? -1 : 1;
		float side_dist_x = (ray_dir_x < 0.0f) ? (sx - map_x) * delta_dist_x : (map_x + 1.0f - sx) * delta_dist_x;
		float side_dist_y = (ray_dir_y < 0.0f) ? (sy - map_y) * delta_dist_y : (map_y + 1.0f - sy) * delta_dist_y;

		while (true) {
			float hit_dist;
			if (side_dist_x < side_dist_y) {
				hit_dist = side_dist_x;
				side_dist_x += delta_dist_x;
				map_x += step_x;
			} else {
				hit_dist = side_dist_y;
				side_dist_y += delta_dist_y;
				map_y += step_y;
			}
			if (hit_dist >= max_dist) return max_dist;
			if (is_solid(map_x, map_y)) return std::max(0.0f, hit_dist - Raycast::kThirdPersonWallMargin);
		}
	};

	float dist = cast_back_ray(origin_x, origin_y);
	const float perp_x = -ray_dir_y;
	const float perp_y = ray_dir_x;
	for (float side_sign : { -1.0f, 1.0f }) {
		float sx = origin_x + perp_x * (Raycast::kThirdPersonSideRayOffset * side_sign);
		float sy = origin_y + perp_y * (Raycast::kThirdPersonSideRayOffset * side_sign);
		if (loop_h) sx = Raycast::WrapCoord(sx, map_w);
		if (loop_v) sy = Raycast::WrapCoord(sy, map_h);
		if (!is_solid(Raycast::SafeFloor(sx), Raycast::SafeFloor(sy))) {
			dist = std::min(dist, cast_back_ray(sx, sy));
		}
	}
	return dist;
}

void RaycastView::SyncCamera() {
	const bool loop_h = IsLoopHorizontal();
	const bool loop_v = IsLoopVertical();
	const float prev_x = cam_x;
	const float prev_y = cam_y;
	auto& player = *Main_Data::game_player;

	if (target_mode == TargetMode::Player) {
		if (move_type == kMoveTypeFree) {
			UpdateFreeMovement();
		} else {
			const float target_x = player.GetX() + 0.5f;
			const float target_y = player.GetY() + 0.5f;
			const float target_angle = Raycast::DirectionToAngle(player.GetDirection());
			const int wait = player.raycast_wait;
			if (wait > 0) {
				const float inv = 1.0f / static_cast<float>(wait);
				player_x += Raycast::ShortestLinearDelta(player_x, target_x, Game_Map::LoopHorizontal(), map_w) * inv;
				player_y += Raycast::ShortestLinearDelta(player_y, target_y, Game_Map::LoopVertical(), map_h) * inv;
				if (Game_Map::LoopHorizontal()) player_x = Raycast::WrapCoord(player_x, map_w);
				if (Game_Map::LoopVertical()) player_y = Raycast::WrapCoord(player_y, map_h);
				heading_angle = Raycast::NormalizeAngle(heading_angle + Raycast::ShortestAngleDelta(heading_angle, target_angle) * inv);
			} else {
				player_x = target_x;
				player_y = target_y;
				heading_angle = target_angle;
			}
		}

		cam_angle = Raycast::NormalizeAngle(heading_angle + follow_yaw_rad);

		const int cur_pan_x = player.GetPanX();
		const int cur_pan_y = player.GetPanY();
		const bool pan_locked = player.IsPanLocked();

		if (pan_locked) {
			if (!was_pan_locked) {
				locked_cam_x = cam_x;
				locked_cam_y = cam_y;
			} else {
				locked_cam_x += static_cast<float>(last_pan_x - cur_pan_x) / static_cast<float>(SCREEN_TILE_SIZE);
				locked_cam_y += static_cast<float>(last_pan_y - cur_pan_y) / static_cast<float>(SCREEN_TILE_SIZE);
			}
			cam_x = locked_cam_x;
			cam_y = locked_cam_y;
		} else {
			const float pan_off_x = static_cast<float>(Game_Player::GetDefaultPanX() - cur_pan_x) / static_cast<float>(SCREEN_TILE_SIZE);
			const float pan_off_y = static_cast<float>(Game_Player::GetDefaultPanY() - cur_pan_y) / static_cast<float>(SCREEN_TILE_SIZE);
			const float tx = player_x + pan_off_x;
			const float ty = player_y + pan_off_y;

			const float fwd_x = std::cos(cam_angle);
			const float fwd_y = std::sin(cam_angle);
			const float right_x = -fwd_y;
			const float right_y = fwd_x;
			const float dx = fwd_x * follow_off_y + right_x * follow_off_x;
			const float dy = fwd_y * follow_off_y + right_y * follow_off_x;
			const float off_len = std::hypot(dx, dy);

			if (off_len > 0.001f) {
				const float pull_angle = std::atan2(-dy, -dx);
				const float clamped = ComputeThirdPersonOffset(tx, ty, pull_angle, off_len);
				const float s = clamped / off_len;
				cam_x = tx + dx * s;
				cam_y = ty + dy * s;
			} else {
				cam_x = tx;
				cam_y = ty;
			}
		}

		was_pan_locked = pan_locked;
		last_pan_x = cur_pan_x;
		last_pan_y = cur_pan_y;
	} else {
		if (target_mode == TargetMode::Point) {
			cam_angle = Raycast::NormalizeAngle(point_yaw_rad);
			const float fwd_x = std::cos(cam_angle);
			const float fwd_y = std::sin(cam_angle);
			const float right_x = -fwd_y;
			const float right_y = fwd_x;
			cam_x = point_x + fwd_x * point_off_y + right_x * point_off_x;
			cam_y = point_y + fwd_y * point_off_y + right_y * point_off_x;
		} else {
			cam_x = free_x;
			cam_y = free_y;
			cam_angle = Raycast::NormalizeAngle(free_yaw_rad);
		}

		if (move_type == kMoveTypeFree) {
			UpdateFreeMovement();
		} else {
			player_x = static_cast<float>(player.GetSpriteX()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
			player_y = static_cast<float>(player.GetSpriteY()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
			if (Game_Map::LoopHorizontal()) player_x = Raycast::WrapCoord(player_x, map_w);
			if (Game_Map::LoopVertical()) player_y = Raycast::WrapCoord(player_y, map_h);
			heading_angle = cam_angle;
		}

		was_pan_locked = false;
		locked_cam_x = cam_x;
		locked_cam_y = cam_y;
	}

	if (loop_h) cam_x = Raycast::WrapCoord(cam_x, map_w);
	else if (map_w > 0) cam_x = Utils::Clamp(cam_x, 0.05f, static_cast<float>(map_w) - 0.05f);
	if (loop_v) cam_y = Raycast::WrapCoord(cam_y, map_h);
	else if (map_h > 0) cam_y = Utils::Clamp(cam_y, 0.05f, static_cast<float>(map_h) - 0.05f);

	sky_cam_x += static_cast<double>(Raycast::ShortestLinearDelta(prev_x, cam_x, loop_h, map_w));
	sky_cam_y += static_cast<double>(Raycast::ShortestLinearDelta(prev_y, cam_y, loop_v, map_h));
}

void RaycastView::UpdateFreeMovement() {
	auto& player = *Main_Data::game_player;
	const bool detached_cam = (target_mode != TargetMode::Player);
	// Physical movement always uses Game_Map loop settings (independent of visual wrap_mode)
	const bool loop_h = Game_Map::LoopHorizontal();
	const bool loop_v = Game_Map::LoopVertical();

	if (loop_h) player_x = Raycast::WrapCoord(player_x, map_w);
	if (loop_v) player_y = Raycast::WrapCoord(player_y, map_h);

	const int cam_tx = loop_h ? Game_Map::RoundX(Raycast::SafeFloor(player_x)) : Raycast::SafeFloor(player_x);
	const int cam_ty = loop_v ? Game_Map::RoundY(Raycast::SafeFloor(player_y)) : Raycast::SafeFloor(player_y);

	if (!player.raycast_can_move) {
		if (player.IsMoving() || player.IsJumping()) {
			player_x = static_cast<float>(player.GetSpriteX()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
			player_y = static_cast<float>(player.GetSpriteY()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		} else if (cam_tx != player.GetX() || cam_ty != player.GetY()) {
			player_x = player.GetX() + 0.5f;
			player_y = player.GetY() + 0.5f;
		}
		if (loop_h) player_x = Raycast::WrapCoord(player_x, map_w);
		if (loop_v) player_y = Raycast::WrapCoord(player_y, map_h);
		if (!detached_cam && !free_facing && Raycast::AngleToDirection(heading_angle) != player.GetDirection()) {
			heading_angle = Raycast::DirectionToAngle(player.GetDirection());
		}
		return;
	}

	if (cam_tx != player.GetX() || cam_ty != player.GetY()) {
		player_x = player.GetX() + 0.5f;
		player_y = player.GetY() + 0.5f;
	}
	if (!detached_cam && !free_facing && Raycast::AngleToDirection(heading_angle) != player.GetDirection()) {
		heading_angle = Raycast::DirectionToAngle(player.GetDirection());
	}

	const int speed_idx = Utils::Clamp(player.GetMoveSpeed(), 1, 6) - 1;
	const float move_speed = Raycast::kFreeMoveSpeeds[speed_idx];
	const float turn_speed = Raycast::kFreeTurnSpeeds[speed_idx];
	const float move_angle = detached_cam ? cam_angle : heading_angle;
	const float step_x = std::cos(move_angle) * move_speed;
	const float step_y = std::sin(move_angle) * move_speed;

	const bool orig_through = player.GetThrough();
	player.SetThrough((Player::debug_flag && Input::IsPressed(Input::DEBUG_THROUGH)) || orig_through);

	const CellData* cur_cell = GetCell(player.GetX(), player.GetY());
	const float cur_h = cur_cell ? cur_cell->floor_h : 0.0f;

	auto is_wall_tile = [&](int rx, int ry) {
		const CellData* c = GetCell(rx, ry);
		if (!c) return true;
		const float step_top = c->has_extrude ? std::max(c->floor_h, c->extrude_top) : c->floor_h;
		if (step_top - cur_h > max_step_height) return true;
		if (c->has_ceiling && c->ceil_z <= cur_h + hero_height) return true;
		if (const WallEvent* we = GetWallEventAt(rx, ry)) {
			if (we->is_solid) return true;
		}
		return false;
	};

	bool abort_movement = false;
	bool any_moved = false;
	auto try_move = [&](float dx, float dy, int bump_dir) {
		if (abort_movement) return;

		if (detached_cam || free_facing) {
			if (!player.IsFacingLocked()) player.SetFacing(bump_dir);
			player.SetDirection(bump_dir);
		}

		const int cur_tx = loop_h ? Game_Map::RoundX(Raycast::SafeFloor(player_x)) : Raycast::SafeFloor(player_x);
		const int cur_ty = loop_v ? Game_Map::RoundY(Raycast::SafeFloor(player_y)) : Raycast::SafeFloor(player_y);
		const float next_x = player_x + dx;
		const float next_y = player_y + dy;

		auto can_enter = [&](float cand_x, float cand_y) {
			const int tx = Raycast::SafeFloor(cand_x);
			const int ty = Raycast::SafeFloor(cand_y);
			const int rtx = loop_h ? Game_Map::RoundX(tx) : tx;
			const int rty = loop_v ? Game_Map::RoundY(ty) : ty;
			if (!Game_Map::IsValid(rtx, rty)) return false;

			if (!player.GetThrough() && !player.IsFlying()) {
				for (float sx : { -1.0f, 1.0f }) {
					for (float sy : { -1.0f, 1.0f }) {
						const int old_cx = Raycast::SafeFloor(player_x + sx * player_radius);
						const int old_cy = Raycast::SafeFloor(player_y + sy * player_radius);
						const int new_cx = Raycast::SafeFloor(cand_x + sx * player_radius);
						const int new_cy = Raycast::SafeFloor(cand_y + sy * player_radius);
						if (new_cx != old_cx || new_cy != old_cy) {
							const int rx = loop_h ? Game_Map::RoundX(new_cx) : new_cx;
							const int ry = loop_v ? Game_Map::RoundY(new_cy) : new_cy;
							if ((rx != cur_tx || ry != cur_ty) && is_wall_tile(rx, ry)) return false;
						}
					}
				}
			}

			if (rtx == cur_tx && rty == cur_ty) return true;
			return player.MakeWay(cur_tx, cur_ty, tx, ty);
		};

		bool moved = false;
		if (can_enter(next_x, next_y)) {
			player_x = next_x;
			player_y = next_y;
			moved = true;
		} else {
			if (can_enter(next_x, player_y)) {
				player_x = next_x;
				moved = true;
			}
			if (can_enter(player_x, next_y)) {
				player_y = next_y;
				moved = true;
			}
		}

		if (moved) any_moved = true;
		if (loop_h) player_x = Raycast::WrapCoord(player_x, map_w);
		if (loop_v) player_y = Raycast::WrapCoord(player_y, map_h);

		const int new_tx = loop_h ? Game_Map::RoundX(Raycast::SafeFloor(player_x)) : Raycast::SafeFloor(player_x);
		const int new_ty = loop_v ? Game_Map::RoundY(Raycast::SafeFloor(player_y)) : Raycast::SafeFloor(player_y);
		const bool changed_tile = (new_tx != cur_tx || new_ty != cur_ty);

		player.SetX(new_tx);
		player.SetY(new_ty);

		if (changed_tile) {
			player.CheckEventTriggerHere({ lcf::rpg::EventPage::Trigger_touched, lcf::rpg::EventPage::Trigger_collision }, false);
			if (ApplyFreeStepEffects(player)) abort_movement = true;
		} else if (!moved) {
			const int front_x = Game_Map::XwithDirection(player.GetX(), bump_dir);
			const int front_y = Game_Map::YwithDirection(player.GetY(), bump_dir);
			player.CheckEventTriggerThere(
				{ lcf::rpg::EventPage::Trigger_touched, lcf::rpg::EventPage::Trigger_collision },
				front_x, front_y, false, false);
		}
	};

	const int cur_dir = (detached_cam || free_facing) ? Raycast::AngleToDirection(move_angle) : player.GetDirection();
	if (Input::IsPressed(Input::UP)) try_move(step_x, step_y, cur_dir);
	if (Input::IsPressed(Input::DOWN)) try_move(-step_x, -step_y, (cur_dir + 2) % 4);

	auto turn_by = [&](float delta) {
		heading_angle = Raycast::NormalizeAngle(heading_angle + delta);
		if (!free_facing) {
			const int dir = Raycast::AngleToDirection(heading_angle);
			if (!player.IsFacingLocked()) player.SetFacing(dir);
			player.SetDirection(dir);
		}
	};

	const bool strafing = detached_cam || Input::IsPressed(Input::SHIFT);
	if (Input::IsPressed(Input::LEFT)) {
		if (strafing) {
			try_move(step_y, -step_x, (cur_dir + 3) % 4);
		} else if (!abort_movement) {
			turn_by(-turn_speed);
		}
	}
	if (Input::IsPressed(Input::RIGHT)) {
		if (strafing) {
			try_move(-step_y, step_x, (cur_dir + 1) % 4);
		} else if (!abort_movement) {
			turn_by(turn_speed);
		}
	}

	if (any_moved) player.SetStopCount(-1);
	player.SetThrough(orig_through);
}
