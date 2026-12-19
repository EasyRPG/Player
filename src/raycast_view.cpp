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
#include <array>
#include <climits>
#include <cmath>
#include "async_handler.h"
#include "cache.h"
#include "game_actor.h"
#include "game_event.h"
#include "game_map.h"
#include "game_party.h"
#include "game_player.h"
#include "game_screen.h"
#include "game_system.h"
#include "game_vehicle.h"
#include "input.h"
#include "main_data.h"
#include "map_data.h"
#include "output.h"
#include "player.h"
#include "rand.h"
#include "scene.h"
#include "scene_gameover.h"
#include "scene_map.h"
#include "utils.h"
#include <lcf/data.h>
#include <lcf/reader_util.h>

namespace {
	constexpr float kPi = 3.14159265358979323846f;
	constexpr float kTwoPi = 2.0f * kPi;
	constexpr float kDefaultFovDeg = 90.0f;
	constexpr float kMaxRayDist = 64.0f;

	constexpr float kZScaleFactor = 0.5f;
	constexpr float kFlightElevationMult = 0.6f;
	constexpr float kJumpHeightScale = 1.0f / 4.0f;

	constexpr std::array<float, 6> kFreeMoveSpeeds = {
		0.03f, 0.04f, 0.055f, 0.07f, 0.09f, 0.12f
	};
	constexpr std::array<float, 6> kFreeTurnSpeeds = {
		0.025f, 0.035f, 0.045f, 0.055f, 0.065f, 0.08f
	};

	constexpr int kCellWall = 1;
	constexpr int kCellSkipWall = 2;

	static_assert((TILE_SIZE& (TILE_SIZE - 1)) == 0, "TILE_SIZE must be a power of 2");

	struct ElevBillboard {
		float world_x = 0.0f;
		float world_y = 0.0f;
		float z_offset = 0.0f;
		float depth = 0.0f;
		BitmapRef texture;
		bool square_tile = false;
	};

	float NormalizeAngle(float angle) {
		angle = std::fmod(angle, kTwoPi);
		if (angle < 0.0f) {
			angle += kTwoPi;
		}
		return angle;
	}

	float ShortestAngleDelta(float from, float to) {
		float diff = std::fmod(to - from + kPi, kTwoPi);
		if (diff < 0.0f) {
			diff += kTwoPi;
		}
		return diff - kPi;
	}

	float WrapCoord(float v, int size) {
		if (size <= 0) {
			return v;
		}
		const float fsize = static_cast<float>(size);
		v = std::fmod(v, fsize);
		if (v < 0.0f) {
			v += fsize;
		}
		if (v >= fsize) {
			v = 0.0f;
		}
		return v;
	}

	float ShortestLinearDelta(float from, float to, bool loop, int size) {
		float d = to - from;
		if (loop && size > 0) {
			const float fsize = static_cast<float>(size);
			const float half = fsize * 0.5f;
			if (d > half) {
				d -= fsize;
			}
			else if (d < -half) {
				d += fsize;
			}
		}
		return d;
	}

	float DirectionToAngle(int dir) {
		// RM2k/2k3: 0=Up(-Y), 1=Right(+X), 2=Down(+Y), 3=Left(-X)
		return NormalizeAngle((dir - 1) * (kPi * 0.5f));
	}

	int AngleToDirection(float angle) {
		float deg = NormalizeAngle(angle) * (180.0f / kPi) + 45.0f;
		return (static_cast<int>(deg / 90.0f) + 1) % 4;
	}

	float ComputeCameraZ() {
		auto& player = *Main_Data::game_player;
		float elev_px = static_cast<float>(player.GetJumpHeight());
		if (player.InAirship()) {
			if (auto* airship = Game_Map::GetVehicle(Game_Vehicle::Airship)) {
				elev_px += static_cast<float>(airship->GetAltitude()) * kFlightElevationMult;
			}
		}
		return std::max(0.1f, 0.5f + (elev_px * kZScaleFactor) / static_cast<float>(TILE_SIZE));
	}

	bool IsUpperTileOverhead(int x, int y, int map_w, int map_h, const std::vector<uint8_t>& upper_subs) {
		if (Game_Map::LoopHorizontal()) {
			x = Game_Map::RoundX(x);
		}
		if (Game_Map::LoopVertical()) {
			y = Game_Map::RoundY(y);
		}
		if (x < 0 || x >= map_w || y < 0 || y >= map_h) {
			return false;
		}
		const auto& upper_data = Game_Map::GetMapDataUp();
		const int idx = y * map_w + x;
		if (idx < 0 || idx >= static_cast<int>(upper_data.size())) {
			return false;
		}
		const int tile_raw = upper_data[idx];
		if (tile_raw < BLOCK_F || tile_raw >= BLOCK_F_END) {
			return false;
		}
		const int sub_idx = tile_raw - BLOCK_F;
		if (sub_idx < 0 || sub_idx >= static_cast<int>(upper_subs.size())) {
			return false;
		}
		const int tile_id = upper_subs[sub_idx];
		if (tile_id == 0) {
			return false;
		}
		const auto& passages_up = Game_Map::GetPassagesUp();
		if (tile_id >= static_cast<int>(passages_up.size())) {
			return false;
		}
		return (passages_up[tile_id] & Passable::Above) != 0;
	}

	inline bool IsTransparentPixel(uint32_t px) {
		return ((px >> Bitmap::pixel_format.a.shift) & 0xFFu) == 0;
	}

	inline uint32_t DarkenPixel(uint32_t px) {
		const int rs = Bitmap::pixel_format.r.shift;
		const int gs = Bitmap::pixel_format.g.shift;
		const int bs = Bitmap::pixel_format.b.shift;
		const int as = Bitmap::pixel_format.a.shift;

		const uint32_t r = (((px >> rs) & 0xFFu) * 3u) >> 2;
		const uint32_t g = (((px >> gs) & 0xFFu) * 3u) >> 2;
		const uint32_t b = (((px >> bs) & 0xFFu) * 3u) >> 2;
		const uint32_t a = (px >> as) & 0xFFu;

		return (r << rs) | (g << gs) | (b << bs) | (a << as);
	}

	inline uint32_t BlendPremulPixel(uint32_t dst, uint32_t src) {
		const int rs = Bitmap::pixel_format.r.shift;
		const int gs = Bitmap::pixel_format.g.shift;
		const int bs = Bitmap::pixel_format.b.shift;
		const int as = Bitmap::pixel_format.a.shift;

		const uint32_t sa = (src >> as) & 0xFFu;
		if (sa == 0) {
			return dst;
		}
		if (sa == 255) {
			return src;
		}
		const uint32_t inv_sa = 255u - sa;
		const uint32_t sr = (src >> rs) & 0xFFu;
		const uint32_t sg = (src >> gs) & 0xFFu;
		const uint32_t sb = (src >> bs) & 0xFFu;
		const uint32_t dr = (dst >> rs) & 0xFFu;
		const uint32_t dg = (dst >> gs) & 0xFFu;
		const uint32_t db = (dst >> bs) & 0xFFu;
		const uint32_t da = (dst >> as) & 0xFFu;

		const uint32_t r = std::min<uint32_t>(255u, sr + (dr * inv_sa) / 255u);
		const uint32_t g = std::min<uint32_t>(255u, sg + (dg * inv_sa) / 255u);
		const uint32_t b = std::min<uint32_t>(255u, sb + (db * inv_sa) / 255u);
		const uint32_t a = std::min<uint32_t>(255u, sa + (da * inv_sa) / 255u);

		return (r << rs) | (g << gs) | (b << bs) | (a << as);
	}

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
					}
					else {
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

	void DrawElevatedBillboard(uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
		float cam_x, float cam_y, float camera_z, const ElevBillboard& bb,
		float dir_x, float dir_y, float inv_det, const std::vector<float>& z_buffer) {

		const float sx = bb.world_x - cam_x;
		const float sy = bb.world_y - cam_y;
		const float transform_x = inv_det * (dir_y * sx - dir_x * sy);
		const float transform_y = bb.depth;

		const int sprite_screen_x = static_cast<int>((screen_w * 0.5f) * (1.0f + transform_x / transform_y));

		const int tex_w = bb.texture->GetWidth();
		const int tex_h = bb.texture->GetHeight();
		const int tex_stride = bb.texture->pitch() / static_cast<int>(sizeof(uint32_t));
		const auto* tex_pixels = static_cast<const uint32_t*>(bb.texture->pixels());

		const float focal = static_cast<float>(screen_h);
		const float wall_h = focal / transform_y;
		const float half_h = static_cast<float>(screen_h) * 0.5f;
		const float floor_y = half_h + (camera_z * focal) / transform_y;
		const float elev_y = (bb.z_offset * focal) / transform_y;
		const int base_y = static_cast<int>(floor_y - elev_y);

		const int sprite_h = std::max(1, static_cast<int>(bb.square_tile ? wall_h : wall_h * 0.9f));
		const int sprite_w = std::max(1, static_cast<int>(sprite_h * (static_cast<float>(tex_w) / static_cast<float>(std::max(1, tex_h)))));

		const int raw_y0 = base_y - sprite_h;
		const int raw_x0 = sprite_screen_x - sprite_w / 2;

		const int draw_y0 = std::max(0, raw_y0);
		const int draw_y1 = std::min(screen_h, base_y);
		const int draw_x0 = std::max(0, raw_x0);
		const int draw_x1 = std::min(screen_w, raw_x0 + sprite_w);

		for (int stripe = draw_x0; stripe < draw_x1; ++stripe) {
			if (transform_y >= z_buffer[stripe]) {
				continue;
			}
			const int tex_x = Utils::Clamp((stripe - raw_x0) * tex_w / sprite_w, 0, tex_w - 1);

			for (int y = draw_y0; y < draw_y1; ++y) {
				const int tex_y = Utils::Clamp((y - raw_y0) * tex_h / sprite_h, 0, tex_h - 1);
				const uint32_t px = tex_pixels[tex_y * tex_stride + tex_x];
				if (!IsTransparentPixel(px)) {
					uint32_t& dst = dst_pixels[y * dst_stride + stripe];
					dst = BlendPremulPixel(dst, px);
				}
			}
		}
	}

	void RenderSkyFlat(Bitmap& dst, float cam_angle) {
		const std::string pan_name = Game_Map::Parallax::GetName();
		if (pan_name.empty()) {
			return;
		}
		if (!AsyncHandler::RequestFile("Panorama", pan_name)->IsReady()) {
			return;
		}
		BitmapRef pan_bmp = Cache::Panorama(pan_name);
		if (!pan_bmp || pan_bmp->GetWidth() <= 0 || pan_bmp->GetHeight() <= 0) {
			return;
		}
		const int pan_w = pan_bmp->GetWidth();
		const int angle_ox = static_cast<int>(std::floor((cam_angle / kTwoPi) * static_cast<float>(pan_w)));
		const int src_x = -Game_Map::Parallax::GetX() + angle_ox;
		const int src_y = -Game_Map::Parallax::GetY();
		dst.TiledBlit(src_x, src_y, pan_bmp->GetRect(), *pan_bmp, dst.GetRect(), Opacity::Opaque());
	}

	void RenderSkyPerspective(Bitmap& dst, double sky_cam_x, double sky_cam_y, float camera_z,
		float dir_x, float dir_y, float plane_x, float plane_y) {
		const std::string pan_name = Game_Map::Parallax::GetName();
		if (pan_name.empty()) {
			return;
		}
		if (!AsyncHandler::RequestFile("Panorama", pan_name)->IsReady()) {
			return;
		}
		BitmapRef pan_bmp = Cache::Panorama(pan_name);
		if (!pan_bmp || pan_bmp->GetWidth() <= 0 || pan_bmp->GetHeight() <= 0) {
			return;
		}
		const int pan_w = pan_bmp->GetWidth();
		const int pan_h = pan_bmp->GetHeight();
		if (pan_bmp->pitch() < pan_w * static_cast<int>(sizeof(uint32_t))) {
			return;
		}
		const uint32_t alpha_mask = Bitmap::pixel_format.rgba_to_uint32_t(0, 0, 0, 0xFF);

		const int screen_w = dst.GetWidth();
		const int screen_h = dst.GetHeight();
		const int dst_stride = dst.pitch() / static_cast<int>(sizeof(uint32_t));
		auto* dst_pixels = static_cast<uint32_t*>(dst.pixels());

		const int pan_stride = pan_bmp->pitch() / static_cast<int>(sizeof(uint32_t));
		const auto* pan_pixels = static_cast<const uint32_t*>(pan_bmp->pixels());

		const float half_h = static_cast<float>(screen_h) * 0.5f;
		const float focal = static_cast<float>(screen_h);
		const float sky_height = std::max(0.5f, 4.0f - camera_z);

		const float ray_dir_x0 = dir_x - plane_x;
		const float ray_dir_y0 = dir_y - plane_y;
		const float ray_dir_x1 = dir_x + plane_x;
		const float ray_dir_y1 = dir_y + plane_y;

		const double scroll_x = -static_cast<double>(Game_Map::Parallax::GetX());
		const double scroll_y = -static_cast<double>(Game_Map::Parallax::GetY());
		float cam_px = static_cast<float>(std::fmod(sky_cam_x * static_cast<double>(TILE_SIZE) + scroll_x, static_cast<double>(pan_w)));
		if (cam_px < 0.0f) {
			cam_px += static_cast<float>(pan_w);
		}
		float cam_py = static_cast<float>(std::fmod(sky_cam_y * static_cast<double>(TILE_SIZE) + scroll_y, static_cast<double>(pan_h)));
		if (cam_py < 0.0f) {
			cam_py += static_cast<float>(pan_h);
		}

		int last_sky_y = -1;
		const int sky_end_y = static_cast<int>(std::ceil(half_h));
		for (int y = 0; y < sky_end_y; ++y) {
			const float denom = half_h - (static_cast<float>(y) + 0.5f);
			if (denom <= 0.0f) {
				continue;
			}
			const float row_dist = (sky_height * focal) / denom;
			const float step_x = row_dist * (ray_dir_x1 - ray_dir_x0) * static_cast<float>(TILE_SIZE) / static_cast<float>(screen_w);
			const float step_y = row_dist * (ray_dir_y1 - ray_dir_y0) * static_cast<float>(TILE_SIZE) / static_cast<float>(screen_w);

			float sky_x = cam_px + row_dist * ray_dir_x0 * static_cast<float>(TILE_SIZE);
			float sky_y = cam_py + row_dist * ray_dir_y0 * static_cast<float>(TILE_SIZE);

			uint32_t* dst_row = dst_pixels + y * dst_stride;
			for (int x = 0; x < screen_w; ++x) {
				int tx = static_cast<int>(std::floor(sky_x)) % pan_w;
				if (tx < 0) {
					tx += pan_w;
				}
				int ty = static_cast<int>(std::floor(sky_y)) % pan_h;
				if (ty < 0) {
					ty += pan_h;
				}
				dst_row[x] = pan_pixels[ty * pan_stride + tx] | alpha_mask;

				sky_x += step_x;
				sky_y += step_y;
			}
			last_sky_y = y;
		}

		// Fill the narrow band between the horizon and the floor's kMaxRayDist cutoff.
		if (last_sky_y >= 0) {
			const int horizon_pad = static_cast<int>(std::ceil((camera_z * focal) / kMaxRayDist)) + 1;
			const int fill_end = std::min(screen_h, last_sky_y + 1 + horizon_pad);
			const uint32_t* src_row = dst_pixels + last_sky_y * dst_stride;
			for (int y = last_sky_y + 1; y < fill_end; ++y) {
				std::copy_n(src_row, screen_w, dst_pixels + y * dst_stride);
			}
		}
	}
} // namespace

RaycastView::RaycastView(int move_type)
	: move_type(move_type),
	fov_rad(kDefaultFovDeg* (kPi / 180.0f)) {
	EnsureSurface();
	RebuildMapData();
}

void RaycastView::SetMoveType(int new_move_type) {
	move_type = new_move_type;
}

void RaycastView::SetSkyMode(int new_sky_mode) {
	sky_mode = (new_sky_mode == kSkyModePerspective) ? kSkyModePerspective : kSkyModeFlat;
}

void RaycastView::EnsureSurface() {
	const int w = Player::screen_width;
	const int h = Player::screen_height;
	if (!surface || surface->GetWidth() != w || surface->GetHeight() != h) {
		surface = Bitmap::Create(w, h, true);
		z_buffer.assign(w, kMaxRayDist);
	}
}

void RaycastView::RebuildMapData() {
	cached_map_id = Game_Map::GetMapId();
	cached_chipset_id = Game_Map::GetChipset();
	map_w = Game_Map::GetTilesX();
	map_h = Game_Map::GetTilesY();

	floor_wall_cache.clear();
	upper_cache.clear();

	const int total = map_w * map_h;
	grid.assign(total, 0);
	upper_visited.assign(total, 0);
	visit_stamp = 1;

	for (int y = 0; y < map_h; ++y) {
		for (int x = 0; x < map_w; ++x) {
			grid[y * map_w + x] = Game_Map::GetTerrainTag(x, y) - 1;
		}
	}

	wall_events.clear();
	wall_event_grid.assign(total, -1);

	auto& player = *Main_Data::game_player;
	cam_x = player.GetX() + 0.5f;
	cam_y = player.GetY() + 0.5f;
	sky_cam_x = cam_x;
	sky_cam_y = cam_y;
	cam_angle = DirectionToAngle(player.GetDirection());
}

void RaycastView::SyncCamera() {
	auto& player = *Main_Data::game_player;
	const bool loop_h = Game_Map::LoopHorizontal();
	const bool loop_v = Game_Map::LoopVertical();
	const float prev_x = cam_x;
	const float prev_y = cam_y;

	if (move_type == kMoveTypeFree) {
		UpdateFreeMovement();
	}
	else {
		const float target_x = player.GetX() + 0.5f;
		const float target_y = player.GetY() + 0.5f;
		const float target_angle = DirectionToAngle(player.GetDirection());

		const int wait = player.raycast_wait;
		if (wait > 0) {
			const float inv = 1.0f / static_cast<float>(wait);
			cam_x += ShortestLinearDelta(cam_x, target_x, loop_h, map_w) * inv;
			cam_y += ShortestLinearDelta(cam_y, target_y, loop_v, map_h) * inv;
			if (loop_h) {
				cam_x = WrapCoord(cam_x, map_w);
			}
			if (loop_v) {
				cam_y = WrapCoord(cam_y, map_h);
			}
			cam_angle = NormalizeAngle(cam_angle + ShortestAngleDelta(cam_angle, target_angle) * inv);
		}
		else {
			cam_x = target_x;
			cam_y = target_y;
			cam_angle = target_angle;
		}
	}

	sky_cam_x += static_cast<double>(ShortestLinearDelta(prev_x, cam_x, loop_h, map_w));
	sky_cam_y += static_cast<double>(ShortestLinearDelta(prev_y, cam_y, loop_v, map_h));
}

void RaycastView::UpdateFreeMovement() {
	auto& player = *Main_Data::game_player;
	const bool loop_h = Game_Map::LoopHorizontal();
	const bool loop_v = Game_Map::LoopVertical();

	if (loop_h) {
		cam_x = WrapCoord(cam_x, map_w);
	}
	if (loop_v) {
		cam_y = WrapCoord(cam_y, map_h);
	}

	const int cam_tx = loop_h ? Game_Map::RoundX(static_cast<int>(std::floor(cam_x))) : static_cast<int>(std::floor(cam_x));
	const int cam_ty = loop_v ? Game_Map::RoundY(static_cast<int>(std::floor(cam_y))) : static_cast<int>(std::floor(cam_y));

	if (!player.raycast_can_move) {
		if (player.IsMoving()) {
			cam_x = static_cast<float>(player.GetSpriteX()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
			cam_y = static_cast<float>(player.GetSpriteY()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		}
		else if (cam_tx != player.GetX() || cam_ty != player.GetY()) {
			cam_x = player.GetX() + 0.5f;
			cam_y = player.GetY() + 0.5f;
		}
		if (loop_h) {
			cam_x = WrapCoord(cam_x, map_w);
		}
		if (loop_v) {
			cam_y = WrapCoord(cam_y, map_h);
		}
		if (AngleToDirection(cam_angle) != player.GetDirection()) {
			cam_angle = DirectionToAngle(player.GetDirection());
		}
		return;
	}

	if (cam_tx != player.GetX() || cam_ty != player.GetY()) {
		cam_x = player.GetX() + 0.5f;
		cam_y = player.GetY() + 0.5f;
	}
	if (AngleToDirection(cam_angle) != player.GetDirection()) {
		cam_angle = DirectionToAngle(player.GetDirection());
	}

	const int speed_idx = Utils::Clamp(player.GetMoveSpeed(), 1, 6) - 1;
	const float move_speed = kFreeMoveSpeeds[speed_idx];
	const float turn_speed = kFreeTurnSpeeds[speed_idx];

	const float step_x = std::cos(cam_angle) * move_speed;
	const float step_y = std::sin(cam_angle) * move_speed;

	const bool orig_through = player.GetThrough();
	player.SetThrough((Player::debug_flag && Input::IsPressed(Input::DEBUG_THROUGH)) || orig_through);

	bool abort_movement = false;
	auto try_move = [&](float dx, float dy, int bump_dir) {
		if (abort_movement) {
			return;
		}

		const int cur_tx = loop_h ? Game_Map::RoundX(static_cast<int>(std::floor(cam_x))) : static_cast<int>(std::floor(cam_x));
		const int cur_ty = loop_v ? Game_Map::RoundY(static_cast<int>(std::floor(cam_y))) : static_cast<int>(std::floor(cam_y));
		const float next_x = cam_x + dx;
		const float next_y = cam_y + dy;
		const int next_tx = static_cast<int>(std::floor(next_x));
		const int next_ty = static_cast<int>(std::floor(next_y));

		auto can_enter = [&](int tx, int ty) {
			const int rtx = loop_h ? Game_Map::RoundX(tx) : tx;
			const int rty = loop_v ? Game_Map::RoundY(ty) : ty;
			if (!Game_Map::IsValid(rtx, rty)) {
				return false;
			}
			if (rtx == cur_tx && rty == cur_ty) {
				return true;
			}
			// Pass unrounded tx/ty so MakeWay infers the true direction across looping seams.
			return player.MakeWay(cur_tx, cur_ty, tx, ty);
			};

		bool moved = false;
		if (can_enter(next_tx, next_ty)) {
			cam_x = next_x;
			cam_y = next_y;
			moved = true;
		}
		else {
			if (can_enter(next_tx, cur_ty)) {
				cam_x = next_x;
				moved = true;
			}
			if (can_enter(cur_tx, next_ty)) {
				cam_y = next_y;
				moved = true;
			}
		}

		if (loop_h) {
			cam_x = WrapCoord(cam_x, map_w);
		}
		if (loop_v) {
			cam_y = WrapCoord(cam_y, map_h);
		}

		const int new_tx = loop_h ? Game_Map::RoundX(static_cast<int>(std::floor(cam_x))) : static_cast<int>(std::floor(cam_x));
		const int new_ty = loop_v ? Game_Map::RoundY(static_cast<int>(std::floor(cam_y))) : static_cast<int>(std::floor(cam_y));
		const bool changed_tile = (new_tx != cur_tx || new_ty != cur_ty);

		player.SetX(new_tx);
		player.SetY(new_ty);

		if (changed_tile) {
			player.CheckEventTriggerHere({ lcf::rpg::EventPage::Trigger_touched, lcf::rpg::EventPage::Trigger_collision }, false);
			if (ApplyFreeStepEffects(player)) {
				abort_movement = true;
			}
		}
		else if (!moved) {
			const int front_x = Game_Map::XwithDirection(player.GetX(), bump_dir);
			const int front_y = Game_Map::YwithDirection(player.GetY(), bump_dir);
			player.CheckEventTriggerThere(
				{ lcf::rpg::EventPage::Trigger_touched, lcf::rpg::EventPage::Trigger_collision },
				front_x, front_y, false, false);
		}
		};

	const int cur_dir = player.GetDirection();
	if (Input::IsPressed(Input::UP)) {
		try_move(step_x, step_y, cur_dir);
	}
	if (Input::IsPressed(Input::DOWN)) {
		try_move(-step_x, -step_y, (cur_dir + 2) % 4);
	}

	const bool strafing = Input::IsPressed(Input::SHIFT);
	if (Input::IsPressed(Input::LEFT)) {
		if (strafing) {
			try_move(step_y, -step_x, (cur_dir + 3) % 4);
		}
		else if (!abort_movement) {
			cam_angle = NormalizeAngle(cam_angle - turn_speed);
			const int dir = AngleToDirection(cam_angle);
			if (!player.IsFacingLocked()) {
				player.SetFacing(dir);
			}
			player.SetDirection(dir);
		}
	}
	if (Input::IsPressed(Input::RIGHT)) {
		if (strafing) {
			try_move(-step_y, step_x, (cur_dir + 1) % 4);
		}
		else if (!abort_movement) {
			cam_angle = NormalizeAngle(cam_angle + turn_speed);
			const int dir = AngleToDirection(cam_angle);
			if (!player.IsFacingLocked()) {
				player.SetFacing(dir);
			}
			player.SetDirection(dir);
		}
	}

	player.SetThrough(orig_through);
}

void RaycastView::Update() {
	auto scene_base = Scene::Find(Scene::Map);
	if (!scene_base) {
		return;
	}
	auto& scene = static_cast<Scene_Map&>(*scene_base);

	EnsureSurface();
	if (surface->bpp() != 4) {
		return;
	}

	if (cached_map_id != Game_Map::GetMapId() || cached_chipset_id != Game_Map::GetChipset()) {
		RebuildMapData();
	}

	// Rebuild wall events each frame so moving, cloned, destroyed, or page-switched events stay current.
	wall_events.clear();
	wall_event_grid.assign(map_w * map_h, -1);
	const bool loop_h = Game_Map::LoopHorizontal();
	const bool loop_v = Game_Map::LoopVertical();
	for (auto& ev : Game_Map::GetEvents()) {
		if (!ev.IsActive() || !ev.GetActivePage()) {
			continue;
		}
		WallEventKind kind;
		const auto name = ev.GetName();
		if (name == "[WALL]") {
			kind = WallEventKind::SolidTile;
		}
		else if (name == "[WALL_D]") {
			kind = WallEventKind::Door;
		}
		else if (name == "[WALL_S]") {
			kind = WallEventKind::SolidSprite;
		}
		else {
			continue;
		}

		const int ex = loop_h ? Game_Map::RoundX(ev.GetX()) : ev.GetX();
		const int ey = loop_v ? Game_Map::RoundY(ev.GetY()) : ev.GetY();
		if (ex >= 0 && ex < map_w && ey >= 0 && ey < map_h) {
			const int idx = static_cast<int>(wall_events.size());
			wall_events.push_back({ ex, ey, ev.GetId(), kind });
			wall_event_grid[ey * map_w + ex] = idx;
		}
	}

	SyncCamera();

	surface->Clear();
	RenderScene(scene);
}

int RaycastView::GetCell(int x, int y) const {
	if (Game_Map::LoopHorizontal()) {
		x = Game_Map::RoundX(x);
	}
	if (Game_Map::LoopVertical()) {
		y = Game_Map::RoundY(y);
	}
	if (x < 0 || x >= map_w || y < 0 || y >= map_h) {
		return -1;
	}
	return grid[y * map_w + x];
}

const RaycastView::WallEvent* RaycastView::GetWallEventAt(int x, int y) const {
	if (Game_Map::LoopHorizontal()) {
		x = Game_Map::RoundX(x);
	}
	if (Game_Map::LoopVertical()) {
		y = Game_Map::RoundY(y);
	}
	if (x < 0 || x >= map_w || y < 0 || y >= map_h) {
		return nullptr;
	}
	const int idx = wall_event_grid[y * map_w + x];
	if (idx < 0) {
		return nullptr;
	}
	const auto& we = wall_events[idx];
	auto* ev = Game_Map::GetEvent(we.event_id);
	if (!ev || !ev->IsActive() || !ev->GetActivePage()) {
		return nullptr;
	}
	return &we;
}

BitmapRef RaycastView::GetTileTexture(Scene_Map& scene, int x, int y, int layer) {
	if (Game_Map::LoopHorizontal()) {
		x = Game_Map::RoundX(x);
	}
	if (Game_Map::LoopVertical()) {
		y = Game_Map::RoundY(y);
	}
	if (x < 0 || x >= map_w || y < 0 || y >= map_h) {
		return nullptr;
	}

	const uint32_t key = scene.GetTileCacheKey(x, y, layer);
	if (key == 0) {
		return nullptr;
	}

	auto& cache = (layer == 0) ? floor_wall_cache : upper_cache;
	auto it = cache.find(key);
	if (it != cache.end()) {
		return it->second;
	}

	BitmapRef tex = scene.RenderTile(x, y, layer);
	cache.emplace(key, tex);
	return tex;
}

void RaycastView::RenderScene(Scene_Map& scene) {
	const int screen_w = surface->GetWidth();
	const int screen_h = surface->GetHeight();
	const int dst_stride = surface->pitch() / static_cast<int>(sizeof(uint32_t));
	auto* dst_pixels = static_cast<uint32_t*>(surface->pixels());

	const float plane_len = std::tan(fov_rad * 0.5f);
	const float dir_x = std::cos(cam_angle);
	const float dir_y = std::sin(cam_angle);
	const float plane_x = -dir_y * plane_len;
	const float plane_y = dir_x * plane_len;

	if (++visit_stamp == 0) {
		std::fill(upper_visited.begin(), upper_visited.end(), 0);
		visit_stamp = 1;
	}
	billboards.clear();

	if (sky_mode == kSkyModePerspective) {
		RenderSkyPerspective(*surface, sky_cam_x, sky_cam_y, ComputeCameraZ(), dir_x, dir_y, plane_x, plane_y);
	}
	else {
		RenderSkyFlat(*surface, cam_angle);
	}
	RenderFloor(scene, dst_pixels, dst_stride, screen_w, screen_h, dir_x, dir_y, plane_x, plane_y);
	RenderWalls(scene, dst_pixels, dst_stride, screen_w, screen_h, dir_x, dir_y, plane_x, plane_y);
	RenderBillboards(scene, dst_pixels, dst_stride, screen_w, screen_h, dir_x, dir_y, plane_x, plane_y);
}

void RaycastView::RenderFloor(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
	float dir_x, float dir_y, float plane_x, float plane_y) {

	const float half_h = static_cast<float>(screen_h) * 0.5f;
	const float focal = static_cast<float>(screen_h);
	const float camera_z = ComputeCameraZ();
	const float ray_dir_x0 = dir_x - plane_x;
	const float ray_dir_y0 = dir_y - plane_y;
	const float ray_dir_x1 = dir_x + plane_x;
	const float ray_dir_y1 = dir_y + plane_y;

	// Floor pass
	{
		int last_cx = -999999;
		int last_cy = -999999;
		const uint32_t* tex_pixels = nullptr;
		int tex_stride = 0;

		for (int y = static_cast<int>(half_h); y < screen_h; ++y) {
			const float denom = (static_cast<float>(y) + 0.5f) - half_h;
			if (denom <= 0.0f) {
				continue;
			}
			const float row_dist = (camera_z * focal) / denom;
			if (row_dist > kMaxRayDist) {
				continue;
			}

			const float step_x = row_dist * (ray_dir_x1 - ray_dir_x0) / static_cast<float>(screen_w);
			const float step_y = row_dist * (ray_dir_y1 - ray_dir_y0) / static_cast<float>(screen_w);

			float floor_x = cam_x + row_dist * ray_dir_x0;
			float floor_y = cam_y + row_dist * ray_dir_y0;

			uint32_t* dst_row = dst_pixels + y * dst_stride;

			for (int x = 0; x < screen_w; ++x) {
				const int cx = static_cast<int>(std::floor(floor_x));
				const int cy = static_cast<int>(std::floor(floor_y));

				if (cx != last_cx || cy != last_cy) {
					last_cx = cx;
					last_cy = cy;
					tex_pixels = nullptr;

					if (GetCell(cx, cy) != kCellWall) {
						BitmapRef tex = GetTileTexture(scene, cx, cy, 0);
						if (tex && tex->bpp() == 4) {
							tex_pixels = static_cast<const uint32_t*>(tex->pixels());
							tex_stride = tex->pitch() / static_cast<int>(sizeof(uint32_t));
						}
					}
				}

				if (tex_pixels) {
					const int tx = static_cast<int>(std::floor(floor_x * TILE_SIZE)) & (TILE_SIZE - 1);
					const int ty = static_cast<int>(std::floor(floor_y * TILE_SIZE)) & (TILE_SIZE - 1);
					const uint32_t px = tex_pixels[ty * tex_stride + tx];
					if (!IsTransparentPixel(px)) {
						dst_row[x] = px;
					}
				}

				floor_x += step_x;
				floor_y += step_y;
			}
		}
	}

	// Ceiling pass (upper-layer tiles marked Passable::Above when camera is below ceiling height)
	if (camera_z < 1.0f) {
		const auto upper_subs = Game_Map::GetTilesLayer(1);
		int last_cx = -999999;
		int last_cy = -999999;
		const uint32_t* tex_pixels = nullptr;
		int tex_stride = 0;

		for (int y = 0; y < static_cast<int>(std::ceil(half_h)); ++y) {
			const float denom = half_h - (static_cast<float>(y) + 0.5f);
			if (denom <= 0.0f) {
				continue;
			}
			const float row_dist = ((1.0f - camera_z) * focal) / denom;
			if (row_dist > kMaxRayDist) {
				continue;
			}

			const float step_x = row_dist * (ray_dir_x1 - ray_dir_x0) / static_cast<float>(screen_w);
			const float step_y = row_dist * (ray_dir_y1 - ray_dir_y0) / static_cast<float>(screen_w);

			float ceil_x = cam_x + row_dist * ray_dir_x0;
			float ceil_y = cam_y + row_dist * ray_dir_y0;

			uint32_t* dst_row = dst_pixels + y * dst_stride;

			for (int x = 0; x < screen_w; ++x) {
				const int cx = static_cast<int>(std::floor(ceil_x));
				const int cy = static_cast<int>(std::floor(ceil_y));

				if (cx != last_cx || cy != last_cy) {
					last_cx = cx;
					last_cy = cy;
					tex_pixels = nullptr;

					if (IsUpperTileOverhead(cx, cy, map_w, map_h, upper_subs)) {
						BitmapRef tex = GetTileTexture(scene, cx, cy, 1);
						if (tex && tex->bpp() == 4) {
							tex_pixels = static_cast<const uint32_t*>(tex->pixels());
							tex_stride = tex->pitch() / static_cast<int>(sizeof(uint32_t));
						}
					}
				}

				if (tex_pixels) {
					const int tx = static_cast<int>(std::floor(ceil_x * TILE_SIZE)) & (TILE_SIZE - 1);
					const int ty = static_cast<int>(std::floor(ceil_y * TILE_SIZE)) & (TILE_SIZE - 1);
					const uint32_t px = tex_pixels[ty * tex_stride + tx];
					if (!IsTransparentPixel(px)) {
						dst_row[x] = px;
					}
				}

				ceil_x += step_x;
				ceil_y += step_y;
			}
		}
	}
}

void RaycastView::RenderWalls(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
	float dir_x, float dir_y, float plane_x, float plane_y) {

	const int start_x = static_cast<int>(std::floor(cam_x));
	const int start_y = static_cast<int>(std::floor(cam_y));
	const float half_h = static_cast<float>(screen_h) * 0.5f;
	const float focal = static_cast<float>(screen_h);
	const float camera_z = ComputeCameraZ();
	const auto upper_subs = Game_Map::GetTilesLayer(1);
	const int cam_dir = Main_Data::game_player->GetDirection();

	for (int x = 0; x < screen_w; ++x) {
		const float camera_x = 2.0f * static_cast<float>(x) / static_cast<float>(screen_w) - 1.0f;
		const float ray_dir_x = dir_x + plane_x * camera_x;
		const float ray_dir_y = dir_y + plane_y * camera_x;

		int map_x = start_x;
		int map_y = start_y;

		const float delta_dist_x = (ray_dir_x == 0.0f) ? 1e30f : std::fabs(1.0f / ray_dir_x);
		const float delta_dist_y = (ray_dir_y == 0.0f) ? 1e30f : std::fabs(1.0f / ray_dir_y);

		int step_x = 0;
		int step_y = 0;
		float side_dist_x = 0.0f;
		float side_dist_y = 0.0f;

		if (ray_dir_x < 0.0f) {
			step_x = -1;
			side_dist_x = (cam_x - map_x) * delta_dist_x;
		}
		else {
			step_x = 1;
			side_dist_x = (map_x + 1.0f - cam_x) * delta_dist_x;
		}

		if (ray_dir_y < 0.0f) {
			step_y = -1;
			side_dist_y = (cam_y - map_y) * delta_dist_y;
		}
		else {
			step_y = 1;
			side_dist_y = (map_y + 1.0f - cam_y) * delta_dist_y;
		}

		int side = 0;
		float perp_dist = kMaxRayDist;
		bool hit = false;
		const WallEvent* hit_event = nullptr;

		while (true) {
			if (side_dist_x < side_dist_y) {
				side_dist_x += delta_dist_x;
				map_x += step_x;
				side = 0;
				perp_dist = side_dist_x - delta_dist_x;
			}
			else {
				side_dist_y += delta_dist_y;
				map_y += step_y;
				side = 1;
				perp_dist = side_dist_y - delta_dist_y;
			}

			if (perp_dist > kMaxRayDist) {
				break;
			}

			const int cell = GetCell(map_x, map_y);
			if (cell < 0) {
				break;
			}

			// Collect non-overhead upper-layer tiles as billboards once per frame
			const int rx = Game_Map::LoopHorizontal() ? Game_Map::RoundX(map_x) : map_x;
			const int ry = Game_Map::LoopVertical() ? Game_Map::RoundY(map_y) : map_y;
			const int cell_idx = ry * map_w + rx;
			if (upper_visited[cell_idx] != visit_stamp) {
				upper_visited[cell_idx] = visit_stamp;
				if (!IsUpperTileOverhead(rx, ry, map_w, map_h, upper_subs)) {
					if (BitmapRef upper_tex = GetTileTexture(scene, rx, ry, 1)) {
						billboards.push_back({ rx + 0.5f, ry + 0.5f, 0.0f, std::move(upper_tex), true });
					}
				}
			}

			if (map_x == start_x && map_y == start_y) {
				continue;
			}

			if (const WallEvent* we = GetWallEventAt(map_x, map_y)) {
				if (we->kind == WallEventKind::SolidTile || we->kind == WallEventKind::SolidSprite) {
					hit = true;
					hit_event = we;
					break;
				}
			}

			if (cell == kCellWall || cell == kCellSkipWall) {
				if (cell == kCellWall) {
					hit = true;
				}
				break;
			}
		}

		z_buffer[x] = hit ? std::max(perp_dist, 0.01f) : kMaxRayDist;
		if (!hit) {
			continue;
		}

		perp_dist = z_buffer[x];
		BitmapRef tex = hit_event
			? scene.GetEventSprite(hit_event->event_id, cam_dir, false)
			: GetTileTexture(scene, map_x, map_y, 0);

		if (!tex || tex->bpp() != 4) {
			continue;
		}

		const int tex_w = tex->GetWidth();
		const int tex_h = tex->GetHeight();
		const int tex_stride = tex->pitch() / static_cast<int>(sizeof(uint32_t));
		const auto* tex_pixels = static_cast<const uint32_t*>(tex->pixels());

		float wall_x = (side == 0)
			? (cam_y + perp_dist * ray_dir_y)
			: (cam_x + perp_dist * ray_dir_x);
		wall_x -= std::floor(wall_x);

		int tex_x = Utils::Clamp(static_cast<int>(wall_x * static_cast<float>(tex_w)), 0, tex_w - 1);
		if ((side == 0 && ray_dir_x > 0.0f) || (side == 1 && ray_dir_y < 0.0f)) {
			tex_x = tex_w - tex_x - 1;
		}

		const float floor_y = half_h + (camera_z * focal) / perp_dist;
		const float ceil_y = half_h - ((1.0f - camera_z) * focal) / perp_dist;
		const int draw_start = std::max(0, static_cast<int>(std::floor(ceil_y)));
		const int draw_end = std::min(screen_h, static_cast<int>(std::ceil(floor_y)));
		if (draw_start >= draw_end) {
			continue;
		}

		const float wall_h = std::max(1.0f, floor_y - ceil_y);
		const float step = static_cast<float>(tex_h) / wall_h;
		float tex_pos = (static_cast<float>(draw_start) - ceil_y) * step;

		const bool shade = (side == 1);
		for (int y = draw_start; y < draw_end; ++y) {
			const int tex_y = Utils::Clamp(static_cast<int>(tex_pos), 0, tex_h - 1);
			tex_pos += step;

			uint32_t px = tex_pixels[tex_y * tex_stride + tex_x];
			if (IsTransparentPixel(px)) {
				continue;
			}
			if (shade) {
				px = DarkenPixel(px);
			}
			uint32_t& dst = dst_pixels[y * dst_stride + x];
			dst = BlendPremulPixel(dst, px);
		}
	}
}

void RaycastView::RenderBillboards(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
	float dir_x, float dir_y, float plane_x, float plane_y) {

	const float denom = plane_x * dir_y - dir_x * plane_y;
	if (std::fabs(denom) < 1e-6f) {
		return;
	}
	const float inv_det = 1.0f / denom;

	const bool loop_h = Game_Map::LoopHorizontal();
	const bool loop_v = Game_Map::LoopVertical();
	const float camera_z = ComputeCameraZ();
	const int cam_dir = Main_Data::game_player->GetDirection();

	std::vector<ElevBillboard> entries;
	entries.reserve(billboards.size() + Game_Map::GetEvents().size() + 3);

	for (auto& bb : billboards) {
		entries.push_back({ bb.world_x, bb.world_y, 0.0f, 0.0f, std::move(bb.texture), bb.square_tile });
	}
	billboards.clear();

	// Normal events & [WALL_D] doors
	for (auto& ev : Game_Map::GetEvents()) {
		if (!ev.IsActive() || !ev.GetActivePage()) {
			continue;
		}
		const auto name = ev.GetName();
		if (name == "[WALL]" || name == "[WALL_S]") {
			continue;
		}
		BitmapRef tex = scene.GetEventSprite(ev.GetId(), cam_dir, false);
		if (!tex || tex->bpp() != 4) {
			continue;
		}
		float ex = static_cast<float>(ev.GetSpriteX()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		float ey = static_cast<float>(ev.GetSpriteY()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		if (loop_h) {
			ex = WrapCoord(ex, map_w);
		}
		if (loop_v) {
			ey = WrapCoord(ey, map_h);
		}
		const float ez = (static_cast<float>(ev.GetJumpHeight()) * kJumpHeightScale) / static_cast<float>(TILE_SIZE);
		entries.push_back({ ex, ey, ez, 0.0f, std::move(tex), ev.HasTileSprite() });
	}

	// Vehicles (Boat, Ship, Airship)
	for (int vid : { Game_Vehicle::Boat, Game_Vehicle::Ship, Game_Vehicle::Airship }) {
		auto* vehicle = Game_Map::GetVehicle(static_cast<Game_Vehicle::Type>(vid));
		if (!vehicle || !vehicle->IsInCurrentMap() || vehicle->IsAboard()) {
			continue;
		}
		const int char_id = (vid == Game_Vehicle::Boat) ? Game_Character::CharBoat
			: (vid == Game_Vehicle::Ship) ? Game_Character::CharShip
			: Game_Character::CharAirship;
		BitmapRef tex = scene.GetEventSprite(char_id, cam_dir, false);
		if (!tex || tex->bpp() != 4) {
			continue;
		}
		float vx = static_cast<float>(vehicle->GetSpriteX()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		float vy = static_cast<float>(vehicle->GetSpriteY()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		if (loop_h) {
			vx = WrapCoord(vx, map_w);
		}
		if (loop_v) {
			vy = WrapCoord(vy, map_h);
		}
		const float vz = vehicle->IsFlying()
			? (static_cast<float>(vehicle->GetAltitude()) * kFlightElevationMult) / static_cast<float>(TILE_SIZE)
			: 0.0f;
		entries.push_back({ vx, vy, vz, 0.0f, std::move(tex), false });
	}

	// Expand looped instances across map seams within view distance and frustum
	const float plane_len = std::tan(fov_rad * 0.5f);
	const float max_bound = kMaxRayDist * (plane_len + 0.5f);
	const float max_horiz = plane_len + 0.5f;

	std::vector<ElevBillboard> draw_entries;
	draw_entries.reserve(entries.size());

	for (const auto& e : entries) {
		const float base_sx = ShortestLinearDelta(cam_x, e.world_x, loop_h, map_w);
		const float base_sy = ShortestLinearDelta(cam_y, e.world_y, loop_v, map_h);

		const int kx_min = (loop_h && map_w > 0) ? static_cast<int>(std::ceil((-max_bound - base_sx) / static_cast<float>(map_w))) : 0;
		const int kx_max = (loop_h && map_w > 0) ? static_cast<int>(std::floor((max_bound - base_sx) / static_cast<float>(map_w))) : 0;
		const int ky_min = (loop_v && map_h > 0) ? static_cast<int>(std::ceil((-max_bound - base_sy) / static_cast<float>(map_h))) : 0;
		const int ky_max = (loop_v && map_h > 0) ? static_cast<int>(std::floor((max_bound - base_sy) / static_cast<float>(map_h))) : 0;

		for (int ky = ky_min; ky <= ky_max; ++ky) {
			const float sy = base_sy + static_cast<float>(ky * map_h);
			for (int kx = kx_min; kx <= kx_max; ++kx) {
				const float sx = base_sx + static_cast<float>(kx * map_w);
				const float depth = inv_det * (-plane_y * sx + plane_x * sy);
				if (depth <= 0.1f || depth >= kMaxRayDist) {
					continue;
				}
				const float transform_x = inv_det * (dir_y * sx - dir_x * sy);
				if (std::fabs(transform_x) > depth * max_horiz) {
					continue;
				}
				draw_entries.push_back({ cam_x + sx, cam_y + sy, e.z_offset, depth, e.texture, e.square_tile });
			}
		}
	}

	// Sort far-to-near so nearer sprites draw over farther ones
	std::sort(draw_entries.begin(), draw_entries.end(), [](const ElevBillboard& a, const ElevBillboard& b) {
		return a.depth > b.depth;
		});

	for (const auto& e : draw_entries) {
		DrawElevatedBillboard(dst_pixels, dst_stride, screen_w, screen_h,
			cam_x, cam_y, camera_z, e, dir_x, dir_y, inv_det, z_buffer);
	}
}

void RaycastView::DrawBillboard(uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
	const Billboard& bb, float dir_x, float dir_y, float /*plane_x*/, float /*plane_y*/, float inv_det) {

	const float sx = ShortestLinearDelta(cam_x, bb.world_x, Game_Map::LoopHorizontal(), map_w);
	const float sy = ShortestLinearDelta(cam_y, bb.world_y, Game_Map::LoopVertical(), map_h);
	ElevBillboard e{ cam_x + sx, cam_y + sy, 0.0f, bb.depth, bb.texture, bb.square_tile };
	DrawElevatedBillboard(dst_pixels, dst_stride, screen_w, screen_h,
		cam_x, cam_y, ComputeCameraZ(), e, dir_x, dir_y, inv_det, z_buffer);
}
