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
#include <cstdint>
#include <cstdlib>
#include "async_handler.h"
#include "cache.h"
#include "filefinder.h"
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

#ifdef HAVE_NLOHMANN_JSON
#include "json_helper.h"
#include <nlohmann/json.hpp>
#endif

namespace {
	constexpr float kPi = 3.14159265358979323846f;
	constexpr float kTwoPi = 2.0f * kPi;
	constexpr float kDegToRad = kPi / 180.0f;
	constexpr float kRadToDeg = 180.0f / kPi;
	constexpr int kMinFovDeg = 15;
	constexpr int kMaxFovDeg = 150;
	constexpr float kMinPitchDeg = -70.0f;
	constexpr float kMaxPitchDeg = 70.0f;

	constexpr float kZScaleFactor = 0.5f;
	constexpr float kFlightElevationMult = 0.6f;
	constexpr float kJumpHeightScale = 1.0f / 4.0f;

	constexpr float kThirdPersonCamZBoost = 0.15f;
	constexpr float kThirdPersonWallMargin = 0.25f;
	constexpr float kThirdPersonSideRayOffset = 0.25f;
	constexpr float kThirdPersonMinHeroDepth = 0.50f;
	constexpr float kThirdPersonHeroDepthBias = 0.25f;

	constexpr std::array<float, 6> kFreeMoveSpeeds = {
		0.03f, 0.04f, 0.055f, 0.07f, 0.09f, 0.12f
	};
	constexpr std::array<float, 6> kFreeTurnSpeeds = {
		0.025f, 0.035f, 0.045f, 0.055f, 0.065f, 0.08f
	};

	constexpr int kLegacyWallTerrainIdx = 1;
	constexpr int kLegacySkipTerrainIdx = 2;

	constexpr int kTileMask = TILE_SIZE - 1;
	constexpr float kTileSizeF = static_cast<float>(TILE_SIZE);
	constexpr float kCharSpriteHeightF = static_cast<float>(TILE_SIZE * 2);
	constexpr float kTileWrapBias = 16384.0f;
	constexpr int kTileWrapBiasI = 16384;

	constexpr uint8_t kFaceNorth = 1 << 0;
	constexpr uint8_t kFaceSouth = 1 << 1;
	constexpr uint8_t kFaceEast = 1 << 2;
	constexpr uint8_t kFaceWest = 1 << 3;
	constexpr uint8_t kFaceAll = 0x0F;

	static_assert((TILE_SIZE& (TILE_SIZE - 1)) == 0, "TILE_SIZE must be a power of 2");

	inline int64_t MakeCellKey(int x, int y) {
		return (static_cast<int64_t>(y) << 32) | static_cast<uint32_t>(x);
	}

	inline bool IsPow2(int v) {
		return v > 0 && (v & (v - 1)) == 0;
	}

	inline int FastFloor(float v) {
		return static_cast<int>(v + kTileWrapBias) - kTileWrapBiasI;
	}

	inline int SafeFloor(float v) {
		if (v > -kTileWrapBias && v < kTileWrapBias) {
			return FastFloor(v);
		}
		return static_cast<int>(std::floor(v));
	}

	inline int WrapInt(int v, int size, bool pow2, int mask) {
		if (pow2) return v & mask;
		v %= size;
		return v < 0 ? v + size : v;
	}

	std::string StripImageExt(std::string_view file_name) {
		std::string result(file_name);
		const std::string lower = Utils::LowerCase(result);
		for (std::string_view ext : FileFinder::IMG_TYPES) {
			if (lower.size() > ext.size() && lower.compare(lower.size() - ext.size(), ext.size(), ext) == 0) {
				result.erase(result.size() - ext.size());
				break;
			}
		}
		return result;
	}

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
		return NormalizeAngle((dir - 1) * (kPi * 0.5f));
	}

	int AngleToDirection(float angle) {
		float deg = NormalizeAngle(angle) * kRadToDeg + 45.0f;
		return (static_cast<int>(deg / 90.0f) + 1) % 4;
	}

	inline uint32_t ShadePixelFast(uint32_t px, uint32_t shade_256, int rs, int gs, int bs, int as) {
		if (shade_256 >= 256u) return px;
		const uint32_t r = (((px >> rs) & 0xFFu) * shade_256) >> 8;
		const uint32_t g = (((px >> gs) & 0xFFu) * shade_256) >> 8;
		const uint32_t b = (((px >> bs) & 0xFFu) * shade_256) >> 8;
		const uint32_t a = (px >> as) & 0xFFu;
		return (r << rs) | (g << gs) | (b << bs) | (a << as);
	}

	inline uint32_t ComputeFogFactor(float dist, bool enabled, float start, float inv_range) {
		if (!enabled || dist <= start) return 0u;
		const float t = (dist - start) * inv_range;
		if (t >= 1.0f) return 256u;
		return static_cast<uint32_t>(t * 256.0f + 0.5f);
	}

	inline uint32_t BlendFogOpaqueFast(uint32_t px, uint32_t fog_r, uint32_t fog_g, uint32_t fog_b,
		uint32_t fog_t, int rs, int gs, int bs, int as) {
		const uint32_t inv_t = 256u - fog_t;
		const uint32_t r = (((px >> rs) & 0xFFu) * inv_t + fog_r * fog_t) >> 8;
		const uint32_t g = (((px >> gs) & 0xFFu) * inv_t + fog_g * fog_t) >> 8;
		const uint32_t b = (((px >> bs) & 0xFFu) * inv_t + fog_b * fog_t) >> 8;
		const uint32_t a = (px >> as) & 0xFFu;
		return (r << rs) | (g << gs) | (b << bs) | (a << as);
	}

	inline uint32_t BlendFogPremulFast(uint32_t px, uint32_t fog_r, uint32_t fog_g, uint32_t fog_b,
		uint32_t fog_t, int rs, int gs, int bs, int as) {
		const uint32_t a = (px >> as) & 0xFFu;
		if (a == 255u) {
			return BlendFogOpaqueFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
		}
		const uint32_t inv_t = 256u - fog_t;
		const uint32_t a256 = a + (a >> 7); // maps 0..255 -> 0..256
		const uint32_t fr = (fog_r * a256) >> 8;
		const uint32_t fg = (fog_g * a256) >> 8;
		const uint32_t fb = (fog_b * a256) >> 8;
		const uint32_t r = (((px >> rs) & 0xFFu) * inv_t + fr * fog_t) >> 8;
		const uint32_t g = (((px >> gs) & 0xFFu) * inv_t + fg * fog_t) >> 8;
		const uint32_t b = (((px >> bs) & 0xFFu) * inv_t + fb * fog_t) >> 8;
		return (r << rs) | (g << gs) | (b << bs) | (a << as);
	}

	inline uint32_t BlendPremulFast(uint32_t dst, uint32_t src, int rs, int gs, int bs, int as) {
		const uint32_t sa = (src >> as) & 0xFFu;
		const uint32_t inv_sa = 255u - sa;
		const uint32_t r = std::min<uint32_t>(255u, ((src >> rs) & 0xFFu) + (((dst >> rs) & 0xFFu) * inv_sa) / 255u);
		const uint32_t g = std::min<uint32_t>(255u, ((src >> gs) & 0xFFu) + (((dst >> gs) & 0xFFu) * inv_sa) / 255u);
		const uint32_t b = std::min<uint32_t>(255u, ((src >> bs) & 0xFFu) + (((dst >> bs) & 0xFFu) * inv_sa) / 255u);
		const uint32_t a = std::min<uint32_t>(255u, sa + (((dst >> as) & 0xFFu) * inv_sa) / 255u);
		return (r << rs) | (g << gs) | (b << bs) | (a << as);
	}

	bool IsBitmapFullyOpaque(const Bitmap& bmp) {
		if (bmp.bpp() != 4) return false;
		const int w = bmp.GetWidth();
		const int h = bmp.GetHeight();
		const int stride = bmp.pitch() / static_cast<int>(sizeof(uint32_t));
		const auto* px = static_cast<const uint32_t*>(bmp.pixels());
		const uint32_t alpha_mask = 0xFFu << Bitmap::pixel_format.a.shift;
		for (int y = 0; y < h; ++y) {
			const uint32_t* row = px + y * stride;
			for (int x = 0; x < w; ++x) {
				if ((row[x] & alpha_mask) != alpha_mask) {
					return false;
				}
			}
		}
		return true;
	}

	uint8_t GetHitFaceMask(int entry_side, float ray_dir_x, float ray_dir_y) {
		if (entry_side == 0) {
			return (ray_dir_x > 0.0f) ? kFaceWest : kFaceEast;
		}
		return (ray_dir_y > 0.0f) ? kFaceNorth : kFaceSouth;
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

	void RenderSkyFlat(Bitmap& dst, const Bitmap& pan_bmp, float cam_angle, float horizon_y,
		int sky_end_y, bool use_parallax_scroll) {
		const int pan_w = pan_bmp.GetWidth();
		const int pan_h = pan_bmp.GetHeight();
		if (pan_w <= 0 || pan_h <= 0 || sky_end_y <= 0) {
			return;
		}
		const int angle_ox = static_cast<int>(std::floor((cam_angle / kTwoPi) * static_cast<float>(pan_w)));
		const int pitch_oy = static_cast<int>(std::floor(horizon_y - static_cast<float>(dst.GetHeight()) * 0.5f));
		const int src_x = (use_parallax_scroll ? -Game_Map::Parallax::GetX() : 0) + angle_ox;
		const int src_y = (use_parallax_scroll ? -Game_Map::Parallax::GetY() : 0) - pitch_oy;
		const Rect dst_rect(0, 0, dst.GetWidth(), std::min(sky_end_y, dst.GetHeight()));
		dst.TiledBlit(src_x, src_y, pan_bmp.GetRect(), pan_bmp, dst_rect, Opacity::Opaque());
	}

	void RenderSkyPerspective(Bitmap& dst, const Bitmap& pan_bmp, double sky_cam_x, double sky_cam_y,
		float sky_height_base, float camera_z, float horizon_y, float focal, float dir_x, float dir_y,
		float plane_x, float plane_y, int sky_end_y, bool use_parallax_scroll,
		bool fog_enabled, uint32_t fog_r, uint32_t fog_g, uint32_t fog_b, float fog_start, float fog_inv_range) {
		const int pan_w = pan_bmp.GetWidth();
		const int pan_h = pan_bmp.GetHeight();
		if (pan_w <= 0 || pan_h <= 0 || sky_end_y <= 0) {
			return;
		}
		if (pan_bmp.pitch() < pan_w * static_cast<int>(sizeof(uint32_t))) {
			return;
		}
		const int rs = Bitmap::pixel_format.r.shift;
		const int gs = Bitmap::pixel_format.g.shift;
		const int bs = Bitmap::pixel_format.b.shift;
		const int as = Bitmap::pixel_format.a.shift;
		const uint32_t alpha_mask = 0xFFu << as;
		const uint32_t fog_px = Bitmap::pixel_format.rgba_to_uint32_t(
			static_cast<uint8_t>(fog_r), static_cast<uint8_t>(fog_g), static_cast<uint8_t>(fog_b), 255u);

		const bool pow2_w = IsPow2(pan_w);
		const bool pow2_h = IsPow2(pan_h);
		const int mask_w = pan_w - 1;
		const int mask_h = pan_h - 1;

		const int screen_w = dst.GetWidth();
		const int screen_h = dst.GetHeight();
		const int dst_stride = dst.pitch() / static_cast<int>(sizeof(uint32_t));
		auto* dst_pixels = static_cast<uint32_t*>(dst.pixels());

		const int pan_stride = pan_bmp.pitch() / static_cast<int>(sizeof(uint32_t));
		const auto* pan_pixels = static_cast<const uint32_t*>(pan_bmp.pixels());

		const float sky_height = std::max(0.5f, sky_height_base - camera_z);
		const float ray_dir_x0 = dir_x - plane_x;
		const float ray_dir_y0 = dir_y - plane_y;
		const float ray_dir_x1 = dir_x + plane_x;
		const float ray_dir_y1 = dir_y + plane_y;

		const double scroll_x = use_parallax_scroll ? -static_cast<double>(Game_Map::Parallax::GetX()) : 0.0;
		const double scroll_y = use_parallax_scroll ? -static_cast<double>(Game_Map::Parallax::GetY()) : 0.0;
		double cam_px = std::fmod(sky_cam_x * static_cast<double>(TILE_SIZE) + scroll_x, static_cast<double>(pan_w));
		if (cam_px < 0.0) cam_px += static_cast<double>(pan_w);
		double cam_py = std::fmod(sky_cam_y * static_cast<double>(TILE_SIZE) + scroll_y, static_cast<double>(pan_h));
		if (cam_py < 0.0) cam_py += static_cast<double>(pan_h);

		const float inv_w_tile = kTileSizeF / static_cast<float>(screen_w);
		const float d_ray_x = (ray_dir_x1 - ray_dir_x0) * inv_w_tile;
		const float d_ray_y = (ray_dir_y1 - ray_dir_y0) * inv_w_tile;
		const float sky_h_focal = sky_height * focal;

		int last_sky_y = -1;
		const int end_y = Utils::Clamp(sky_end_y, 0, screen_h);
		for (int y = 0; y < end_y; ++y) {
			const float denom = horizon_y - (static_cast<float>(y) + 0.5f);
			if (denom <= 0.0f) {
				break;
			}
			const float row_dist = sky_h_focal / denom;
			const uint32_t fog_t = ComputeFogFactor(row_dist, fog_enabled, fog_start, fog_inv_range);
			uint32_t* dst_row = dst_pixels + y * dst_stride;

			if (fog_t >= 256u) {
				std::fill_n(dst_row, screen_w, fog_px);
				last_sky_y = y;
				continue;
			}

			const float step_x = row_dist * d_ray_x;
			const float step_y = row_dist * d_ray_y;
			float sky_x = static_cast<float>(cam_px) + row_dist * ray_dir_x0 * kTileSizeF;
			float sky_y = static_cast<float>(cam_py) + row_dist * ray_dir_y0 * kTileSizeF;

			if (fog_t == 0u) {
				for (int x = 0; x < screen_w; ++x) {
					const int tx = WrapInt(SafeFloor(sky_x), pan_w, pow2_w, mask_w);
					const int ty = WrapInt(SafeFloor(sky_y), pan_h, pow2_h, mask_h);
					dst_row[x] = pan_pixels[ty * pan_stride + tx] | alpha_mask;
					sky_x += step_x;
					sky_y += step_y;
				}
			}
			else {
				for (int x = 0; x < screen_w; ++x) {
					const int tx = WrapInt(SafeFloor(sky_x), pan_w, pow2_w, mask_w);
					const int ty = WrapInt(SafeFloor(sky_y), pan_h, pow2_h, mask_h);
					const uint32_t px = pan_pixels[ty * pan_stride + tx] | alpha_mask;
					dst_row[x] = BlendFogOpaqueFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
					sky_x += step_x;
					sky_y += step_y;
				}
			}
			last_sky_y = y;
		}

		// Fill any remaining sky rows below last_sky_y strictly within end_y (no smeared streaks past horizon)
		if (last_sky_y >= 0 && last_sky_y + 1 < end_y) {
			if (fog_enabled) {
				for (int y = last_sky_y + 1; y < end_y; ++y) {
					std::fill_n(dst_pixels + y * dst_stride, screen_w, fog_px);
				}
			}
			else {
				const uint32_t* src_row = dst_pixels + last_sky_y * dst_stride;
				for (int y = last_sky_y + 1; y < end_y; ++y) {
					std::copy_n(src_row, screen_w, dst_pixels + y * dst_stride);
				}
			}
		}
	}

#ifdef HAVE_NLOHMANN_JSON
	bool ParseJsonFloat(const nlohmann::ordered_json& obj, const char* key, float& out) {
		auto it = obj.find(key);
		if (it != obj.end() && it->is_number()) {
			out = static_cast<float>(it->get<double>());
			return true;
		}
		return false;
	}

	bool ParseJsonInt(const nlohmann::ordered_json& obj, const char* key, int& out) {
		auto it = obj.find(key);
		if (it != obj.end() && it->is_number()) {
			out = it->get<int>();
			return true;
		}
		return false;
	}

	bool ParseJsonBool(const nlohmann::ordered_json& obj, const char* key, bool& out) {
		auto it = obj.find(key);
		if (it != obj.end() && it->is_boolean()) {
			out = it->get<bool>();
			return true;
		}
		return false;
	}

	bool ParseJsonString(const nlohmann::ordered_json& obj, const char* key, std::string& out) {
		auto it = obj.find(key);
		if (it != obj.end() && it->is_string()) {
			out = it->get<std::string>();
			return true;
		}
		return false;
	}

	uint8_t ParseFaceMask(const nlohmann::ordered_json& val) {
		if (val.is_string()) {
			const std::string s = Utils::LowerCase(val.get<std::string>());
			if (s == "north" || s == "n") return kFaceNorth;
			if (s == "south" || s == "s") return kFaceSouth;
			if (s == "east" || s == "e") return kFaceEast;
			if (s == "west" || s == "w") return kFaceWest;
			return kFaceAll;
		}
		if (val.is_array()) {
			uint8_t mask = 0;
			for (const auto& item : val) {
				if (item.is_string()) {
					mask |= ParseFaceMask(item);
				}
			}
			return mask ? mask : kFaceAll;
		}
		return kFaceAll;
	}
#endif
} // namespace

RaycastView::RaycastView(int move_type)
	: move_type(move_type),
	fov_rad(static_cast<float>(kDefaultFovDeg)* kDegToRad) {
	EnsureSurface();
	RebuildMapData();
}

void RaycastView::SetMoveType(int new_move_type) {
	move_type = new_move_type;
}

void RaycastView::SetSkyMode(int new_sky_mode) {
	sky_mode = (new_sky_mode == kSkyModePerspective) ? kSkyModePerspective : kSkyModeFlat;
}

void RaycastView::SetSkyHeight(float height) {
	sky_height = std::max(0.5f, height);
}

void RaycastView::SetFov(int fov_deg) {
	const int clamped = Utils::Clamp(fov_deg <= 0 ? kDefaultFovDeg : fov_deg, kMinFovDeg, kMaxFovDeg);
	fov_rad = static_cast<float>(clamped) * kDegToRad;
}

void RaycastView::SetThirdPerson(bool enabled) {
	third_person = enabled;
}

void RaycastView::SetCameraMode(CameraMode mode) {
	camera_mode = mode;
}

void RaycastView::SetCameraFlying(bool flying) {
	if (flying) {
		if (camera_mode != CameraMode::Manual) {
			manual_x = cam_x;
			manual_y = cam_y;
			manual_z = ComputeCameraZ();
			manual_z_relative = false;
			manual_angle_rad = cam_angle;
		}
		camera_mode = CameraMode::Manual;
	}
	else {
		camera_mode = CameraMode::FollowPlayer;
	}
}

void RaycastView::SetCameraPosition(float x, float y, float z, bool z_relative) {
	manual_x = x;
	manual_y = y;
	manual_z = z;
	manual_z_relative = z_relative;
}

void RaycastView::SetCameraAngle(float angle_deg) {
	manual_angle_rad = NormalizeAngle(angle_deg * kDegToRad);
}

void RaycastView::RotateCameraTo(float angle_deg) {
	manual_angle_rad = NormalizeAngle(angle_deg * kDegToRad);
	cam_angle = manual_angle_rad;
}

void RaycastView::RotateCameraBy(float delta_deg) {
	manual_angle_rad = NormalizeAngle(manual_angle_rad + delta_deg * kDegToRad);
	cam_angle = manual_angle_rad;
}

void RaycastView::MoveCameraForward(float dist) {
	manual_x += dist * std::cos(manual_angle_rad);
	manual_y += dist * std::sin(manual_angle_rad);
	if (IsLoopHorizontal()) manual_x = WrapCoord(manual_x, map_w);
	if (IsLoopVertical()) manual_y = WrapCoord(manual_y, map_h);
}

void RaycastView::SetCameraPitch(float pitch_deg) {
	pitch_rad = Utils::Clamp(pitch_deg, kMinPitchDeg, kMaxPitchDeg) * kDegToRad;
}

void RaycastView::SetCameraDistance(float dist) {
	third_person_dist = std::max(0.0f, dist);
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

float RaycastView::GetCameraAngleDeg() const {
	return NormalizeAngle(cam_angle) * kRadToDeg;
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
	boundary_source = BoundarySource::LowerTileIdx;
	boundary_tile_idx = lower_tile_idx;
	boundary_dirty = true;
}

void RaycastView::SetBoundaryMapTile(int map_x, int map_y) {
	boundary_source = BoundarySource::MapTile;
	boundary_map_x = map_x;
	boundary_map_y = map_y;
	boundary_dirty = true;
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
	}
	else {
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
	camera_mode = CameraMode::FollowPlayer;
	wrap_mode = WrapMode::Auto;
	sky_mode = kSkyModeFlat;
	sky_height = 4.0f;
	fov_rad = static_cast<float>(kDefaultFovDeg) * kDegToRad;
	pitch_rad = 0.0f;
	horizon_offset_px = 0.0f;
	horizon_scanline = -1;
	focal_scale_x = 1.0f;
	focal_scale_y = 1.0f;
	sprite_scale_x = 1.0f;
	sprite_scale_y = 1.0f;
	global_obj_off_x = 0.0f;
	global_obj_off_y = 0.0f;
	eye_height = 0.5f;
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

bool RaycastView::ApplyJsonConfig(std::string_view json_str) {
#ifdef HAVE_NLOHMANN_JSON
	auto parsed = Json_Helper::Parse(json_str);
	if (!parsed || !parsed->is_object()) {
		Output::Warning("RaycastView: Invalid JSON config");
		return false;
	}
	return ApplyJsonConfig(&(*parsed));
#else
	(void)json_str;
	Output::Warning("RaycastView: JSON support is not compiled in");
	return false;
#endif
}

#ifdef HAVE_NLOHMANN_JSON
bool RaycastView::ApplyJsonConfig(const void* ordered_json_ptr) {
	if (!ordered_json_ptr) {
		return false;
	}
	const auto& root = *static_cast<const nlohmann::ordered_json*>(ordered_json_ptr);
	if (!root.is_object()) {
		return false;
	}

	if (auto it = root.find("sky_mode"); it != root.end()) {
		if (it->is_string()) {
			const std::string s = Utils::LowerCase(it->get<std::string>());
			if (s == "perspective") sky_mode = kSkyModePerspective;
			else if (s == "flat") sky_mode = kSkyModeFlat;
		}
		else if (it->is_number()) {
			SetSkyMode(it->get<int>());
		}
	}

	if (ParseJsonFloat(root, "sky_height", sky_height)) {
		sky_height = std::max(0.5f, sky_height);
	}

	float step_h = max_step_height;
	if (ParseJsonFloat(root, "max_step_height", step_h)) SetMaxStepHeight(step_h);
	float pr = player_radius;
	if (ParseJsonFloat(root, "player_radius", pr)) SetPlayerRadius(pr);
	bool leg = legacy_terrain_rules;
	if (ParseJsonBool(root, "legacy_terrain_rules", leg)) SetLegacyTerrainRules(leg);

	if (auto sh = root.find("shading"); sh != root.end() && sh->is_object()) {
		float side = static_cast<float>(side_shade_256) / 256.0f;
		if (ParseJsonFloat(*sh, "side", side)) SetSideShade(side);
	}

	if (auto fit = root.find("fog"); fit != root.end() && fit->is_object()) {
		ParseJsonBool(*fit, "enabled", fog_enabled);
		if (auto col = fit->find("color"); col != fit->end() && col->is_array() && col->size() >= 3) {
			uint8_t r = static_cast<uint8_t>(Utils::Clamp((*col)[0].get<int>(), 0, 255));
			uint8_t g = static_cast<uint8_t>(Utils::Clamp((*col)[1].get<int>(), 0, 255));
			uint8_t b = static_cast<uint8_t>(Utils::Clamp((*col)[2].get<int>(), 0, 255));
			fog_color = Color(r, g, b, 255);
		}
		float fs = fog_start, fe = fog_end;
		const bool got_s = ParseJsonFloat(*fit, "start", fs);
		const bool got_e = ParseJsonFloat(*fit, "end", fe);
		if (got_s || got_e) SetFogRange(fs, fe);
	}

	if (auto it = root.find("wrapping"); it != root.end()) {
		if (it->is_boolean()) {
			wrap_mode = it->get<bool>() ? WrapMode::Wrap : WrapMode::Clamp;
		}
		else if (it->is_string()) {
			const std::string s = Utils::LowerCase(it->get<std::string>());
			if (s == "wrap" || s == "true") wrap_mode = WrapMode::Wrap;
			else if (s == "clamp" || s == "false") wrap_mode = WrapMode::Clamp;
			else wrap_mode = WrapMode::Auto;
		}
	}

	ParseJsonBool(root, "bg_enabled", bg_enabled);

	if (auto bit = root.find("background"); bit != root.end() && bit->is_object()) {
		ParseJsonBool(*bit, "enabled", bg_enabled);
		std::string img;
		if (ParseJsonString(*bit, "image", img)) {
			if (img.empty()) ClearBackgroundImage();
			else SetBackgroundImage(img);
		}
		if (auto col = bit->find("color"); col != bit->end() && col->is_array() && col->size() >= 3) {
			uint8_t r = static_cast<uint8_t>(Utils::Clamp((*col)[0].get<int>(), 0, 255));
			uint8_t g = static_cast<uint8_t>(Utils::Clamp((*col)[1].get<int>(), 0, 255));
			uint8_t b = static_cast<uint8_t>(Utils::Clamp((*col)[2].get<int>(), 0, 255));
			uint8_t a = col->size() >= 4 ? static_cast<uint8_t>(Utils::Clamp((*col)[3].get<int>(), 0, 255)) : 255;
			bg_color = Color(r, g, b, a);
		}
	}

	if (auto bdit = root.find("boundary"); bdit != root.end() && bdit->is_object()) {
		int btile = -1;
		int bx = 0, by = 0;
		std::string bimg;
		bool btrans = false;
		ParseJsonBool(*bdit, "transparent", btrans);
		if (ParseJsonString(*bdit, "image", bimg)) {
			if (bimg.empty()) ClearBoundaryTexture();
			else SetBoundaryImage(bimg, btrans);
		}
		else if (ParseJsonInt(*bdit, "tile", btile) && btile >= 0) {
			SetBoundaryTile(btile);
		}
		else if (ParseJsonInt(*bdit, "x", bx) && ParseJsonInt(*bdit, "y", by)) {
			SetBoundaryMapTile(bx, by);
		}
		float bh = 0.0f;
		if (ParseJsonFloat(*bdit, "height", bh)) {
			SetBoundaryHeight(bh);
		}
	}

	float max_d = 0.0f;
	if (ParseJsonFloat(root, "max_dist", max_d)) {
		SetMaxRayDistance(max_d);
	}

	if (auto sit = root.find("sprites"); sit != root.end() && sit->is_object()) {
		ParseJsonBool(*sit, "pixel_match", sprite_pixel_match);
		if (ParseJsonFloat(*sit, "hero_height", hero_height)) {
			hero_height = std::max(0.05f, hero_height);
		}
		if (ParseJsonFloat(*sit, "event_height", event_height)) {
			event_height = std::max(0.05f, event_height);
		}
		float sx = sprite_scale_x, sy = sprite_scale_y;
		if (ParseJsonFloat(*sit, "scale_x", sx) || ParseJsonFloat(*sit, "scale_y", sy)) {
			SetSpriteScale(sx, sy);
		}
		if (auto oit = sit->find("overrides"); oit != sit->end() && oit->is_array()) {
			for (const auto& entry : *oit) {
				if (!entry.is_object()) continue;
				SpriteOverride ov;
				ParseJsonInt(entry, "event_id", ov.event_id);
				ParseJsonString(entry, "file", ov.filename);
				ParseJsonInt(entry, "width", ov.frame_width);
				ParseJsonInt(entry, "height", ov.frame_height);
				ParseJsonInt(entry, "angles", ov.angles);
				ParseJsonInt(entry, "frames", ov.frames);
				ParseJsonInt(entry, "anim_speed", ov.anim_speed);
				ParseJsonBool(entry, "follow_facing", ov.follow_facing);
				ParseJsonBool(entry, "reverse_angles", ov.reverse_angles);
				ParseJsonFloat(entry, "angle_offset", ov.angle_offset_deg);
				if (ParseJsonFloat(entry, "x", ov.world_x) && ParseJsonFloat(entry, "y", ov.world_y)) {
					ov.has_world_pos = true;
				}
				ParseJsonFloat(entry, "shift_x", ov.shift_x);
				ParseJsonFloat(entry, "shift_y", ov.shift_y);
				ParseJsonFloat(entry, "z", ov.z);
				ParseJsonBool(entry, "z_relative", ov.z_relative);
				if (ParseJsonFloat(entry, "world_height", ov.world_height)) {
					ov.has_world_height = true;
					ov.world_height = std::max(0.05f, ov.world_height);
				}
				ParseJsonFloat(entry, "off_x", ov.off_x);
				ParseJsonFloat(entry, "off_y", ov.off_y);
				ParseJsonFloat(entry, "depth_bias", ov.depth_bias);
				ParseJsonBool(entry, "transparent", ov.transparent);
				ParseJsonBool(entry, "square_tile", ov.square_tile);
				ParseJsonBool(entry, "visible", ov.visible);

				ov.angles = std::max(1, ov.angles);
				ov.frames = std::max(1, ov.frames);

				std::string tag;
				if (ParseJsonString(entry, "tag", tag) && !tag.empty()) {
					SetSpriteOverride(std::move(tag), std::move(ov));
				}
				else if (ov.event_id == 0) {
					SetHeroSpriteOverride(std::move(ov));
				}
				else if (ov.event_id > 0) {
					SetEventSpriteOverride(ov.event_id, std::move(ov));
				}
			}
		}
	}

	if (auto cit = root.find("camera"); cit != root.end() && cit->is_object()) {
		const auto& cam = *cit;
		if (auto mit = cam.find("mode"); mit != cam.end() && mit->is_string()) {
			const std::string m = Utils::LowerCase(mit->get<std::string>());
			camera_mode = (m == "manual" || m == "free") ? CameraMode::Manual : CameraMode::FollowPlayer;
		}
		bool cam_flying = false;
		if (ParseJsonBool(cam, "flying", cam_flying)) {
			SetCameraFlying(cam_flying);
		}
		ParseJsonFloat(cam, "x", manual_x);
		ParseJsonFloat(cam, "y", manual_y);
		ParseJsonFloat(cam, "z", manual_z);
		ParseJsonBool(cam, "z_relative", manual_z_relative);
		ParseJsonFloat(cam, "eye_height", eye_height);
		eye_height = std::max(0.05f, eye_height);

		float angle_deg = 0.0f;
		if (ParseJsonFloat(cam, "angle", angle_deg)) {
			SetCameraAngle(angle_deg);
		}
		float pitch_deg = 0.0f;
		if (ParseJsonFloat(cam, "pitch", pitch_deg)) {
			SetCameraPitch(pitch_deg);
		}
		int fov_deg = 0;
		if (ParseJsonInt(cam, "fov", fov_deg)) {
			SetFov(fov_deg);
		}
		ParseJsonFloat(cam, "horizon_offset", horizon_offset_px);
		ParseJsonInt(cam, "horscan", horizon_scanline);
		float fx = focal_scale_x, fy = focal_scale_y;
		if (ParseJsonFloat(cam, "scale_x", fx) || ParseJsonFloat(cam, "scale_y", fy)) {
			SetFocalScale(fx, fy);
		}
		ParseJsonFloat(cam, "obj_off_x", global_obj_off_x);
		ParseJsonFloat(cam, "obj_off_y", global_obj_off_y);

		ParseJsonBool(cam, "third_person", third_person);
		float dist = third_person_dist;
		if (ParseJsonFloat(cam, "dist", dist) || ParseJsonFloat(cam, "rot_offset", dist)) {
			SetCameraDistance(dist);
		}
	}

	if (auto tit = root.find("terrain_heights"); tit != root.end() && tit->is_object()) {
		for (auto& [k, v] : tit->items()) {
			if (v.is_number()) {
				const int tag_id = std::atoi(k.c_str());
				if (tag_id > 0) {
					terrain_heights[tag_id] = static_cast<float>(v.get<double>());
				}
			}
		}
		cells_dirty = true;
	}

	if (auto lit = root.find("lower_tiles"); lit != root.end() && lit->is_object()) {
		for (auto& [k, v] : lit->items()) {
			const int tile_idx = std::atoi(k.c_str());
			if (tile_idx < 0) continue;
			LowerTileRule rule;
			if (v.is_number()) {
				rule.has_height = true;
				rule.height = static_cast<float>(v.get<double>());
			}
			else if (v.is_object()) {
				if (ParseJsonFloat(v, "height", rule.height)) {
					rule.has_height = true;
				}
				ParseJsonInt(v, "side_tile", rule.side_tile);
				ParseJsonBool(v, "skip", rule.skip_wall);
			}
			else {
				continue;
			}
			lower_tile_rules[tile_idx] = rule;
		}
		cells_dirty = true;
	}

	if (auto uit = root.find("upper_tiles"); uit != root.end() && uit->is_object()) {
		auto parse_mode = [](std::string_view s) {
			const std::string lower = Utils::LowerCase(s);
			if (lower == "billboard") return UpperTileMode::Billboard;
			if (lower == "extrude" || lower == "wall") return UpperTileMode::Extrude;
			if (lower == "ceiling" || lower == "roof") return UpperTileMode::Ceiling;
			if (lower == "wall_hang" || lower == "hang" || lower == "decal" || lower == "wall_overlay") return UpperTileMode::WallHang;
			if (lower == "floor_flat" || lower == "flat" || lower == "floor" || lower == "carpet") return UpperTileMode::FloorFlat;
			if (lower == "skip" || lower == "none") return UpperTileMode::Skip;
			return UpperTileMode::Auto;
			};

		for (auto& [k, v] : uit->items()) {
			const int tile_idx = std::atoi(k.c_str());
			if (tile_idx <= 0) continue;
			UpperTileRule rule;
			if (v.is_string()) {
				rule.mode = parse_mode(v.get<std::string>());
			}
			else if (v.is_object()) {
				if (auto mit = v.find("mode"); mit != v.end() && mit->is_string()) {
					rule.mode = parse_mode(mit->get<std::string>());
				}
				ParseJsonFloat(v, "z", rule.z);
				ParseJsonBool(v, "z_relative", rule.z_relative);
				if (ParseJsonFloat(v, "height", rule.height)) {
					rule.has_height = true;
					rule.height = std::max(0.05f, rule.height);
				}
				ParseJsonFloat(v, "shift_x", rule.shift_x);
				ParseJsonFloat(v, "shift_y", rule.shift_y);
				ParseJsonFloat(v, "depth_bias", rule.depth_bias);
				ParseJsonBool(v, "square_tile", rule.square_tile);
				ParseJsonBool(v, "repeat", rule.repeat);
				if (auto fit = v.find("face"); fit != v.end()) {
					rule.face_mask = ParseFaceMask(*fit);
				}

				if (auto sit = v.find("stack"); sit != v.end() && sit->is_array()) {
					for (const auto& entry : *sit) {
						if (!entry.is_object()) continue;
						StackedBillboard sb;
						if (!ParseJsonInt(entry, "tile", sb.tile) || sb.tile <= 0) continue;
						ParseJsonFloat(entry, "z", sb.z);
						if (ParseJsonFloat(entry, "height", sb.height)) {
							sb.has_height = true;
							sb.height = std::max(0.05f, sb.height);
						}
						ParseJsonFloat(entry, "shift_x", sb.shift_x);
						ParseJsonFloat(entry, "shift_y", sb.shift_y);
						ParseJsonFloat(entry, "depth_bias", sb.depth_bias);
						rule.stack.push_back(sb);
					}
				}
			}
			else {
				continue;
			}
			upper_tile_rules[tile_idx] = rule;
		}
		cells_dirty = true;
	}

	if (auto cmpit = root.find("composites"); cmpit != root.end() && cmpit->is_array()) {
		composite_rules.clear();
		for (const auto& entry : *cmpit) {
			if (!entry.is_object()) continue;
			auto tit = entry.find("tiles");
			if (tit == entry.end() || !tit->is_array() || tit->empty()) continue;

			CompositeRule rule;
			std::vector<std::vector<int>> grid;
			int max_cols = 0;
			bool has_visible_tile = false;

			for (const auto& row : *tit) {
				if (!row.is_array()) continue;
				std::vector<int> rvals;
				rvals.reserve(row.size());
				for (const auto& cell : row) {
					int tid = cell.is_number() ? cell.get<int>() : -1;
					if (tid > 0) has_visible_tile = true;
					rvals.push_back(tid);
				}
				max_cols = std::max(max_cols, static_cast<int>(rvals.size()));
				grid.push_back(std::move(rvals));
			}

			if (grid.empty() || max_cols <= 0 || !has_visible_tile) continue;

			rule.rows = static_cast<int>(grid.size());
			rule.cols = max_cols;
			rule.tiles.assign(rule.rows * rule.cols, -1);
			for (int r = 0; r < rule.rows; ++r) {
				for (int c = 0; c < static_cast<int>(grid[r].size()); ++c) {
					rule.tiles[r * rule.cols + c] = grid[r][c];
				}
			}

			rule.height = static_cast<float>(rule.rows);
			ParseJsonFloat(entry, "z", rule.z);
			ParseJsonBool(entry, "z_relative", rule.z_relative);
			if (ParseJsonFloat(entry, "height", rule.height)) {
				rule.has_height = true;
				rule.height = std::max(0.05f, rule.height);
			}
			ParseJsonFloat(entry, "shift_x", rule.shift_x);
			ParseJsonFloat(entry, "shift_y", rule.shift_y);
			ParseJsonFloat(entry, "depth_bias", rule.depth_bias);

			if (auto ait = entry.find("anchor"); ait != entry.end() && ait->is_string()) {
				const std::string a = Utils::LowerCase(ait->get<std::string>());
				rule.anchor_bottom = (a != "center");
			}

			composite_rules.push_back(std::move(rule));
		}
		cells_dirty = true;
	}

	if (auto hit = root.find("heightmap"); hit != root.end() && hit->is_object()) {
		const auto& hm = *hit;
		if (auto clr = hm.find("clear"); clr != hm.end() && clr->is_boolean() && clr->get<bool>()) {
			tile_overrides.clear();
			heightmap_grid.clear();
			has_heightmap_grid = false;
		}
		ParseJsonFloat(hm, "default", default_height);

		if (auto git = hm.find("grid"); git != hm.end() && git->is_array()) {
			heightmap_grid.clear();
			ParseJsonInt(hm, "x", heightmap_grid_ox);
			ParseJsonInt(hm, "y", heightmap_grid_oy);
			for (const auto& row : *git) {
				if (!row.is_array()) continue;
				std::vector<float> rvals;
				rvals.reserve(row.size());
				for (const auto& cell : row) {
					rvals.push_back(cell.is_number() ? static_cast<float>(cell.get<double>()) : default_height);
				}
				heightmap_grid.push_back(std::move(rvals));
			}
			has_heightmap_grid = !heightmap_grid.empty();
		}

		if (auto tlist = hm.find("tiles"); tlist != hm.end() && tlist->is_array()) {
			for (const auto& t : *tlist) {
				if (!t.is_object()) continue;
				int tx = 0, ty = 0, tw = 1, td = 1;
				if (!ParseJsonInt(t, "x", tx) || !ParseJsonInt(t, "y", ty)) continue;
				ParseJsonInt(t, "w", tw);
				ParseJsonInt(t, "d", td);
				tw = std::max(1, tw);
				td = std::max(1, td);

				HeightOverride ov;
				if (ParseJsonFloat(t, "h", ov.height) || ParseJsonFloat(t, "height", ov.height)) {
					ov.has_height = true;
				}
				ParseJsonInt(t, "side_tile", ov.side_tile);
				ParseJsonBool(t, "skip", ov.skip_wall);

				for (int dy = 0; dy < td; ++dy) {
					for (int dx = 0; dx < tw; ++dx) {
						tile_overrides[MakeCellKey(tx + dx, ty + dy)] = ov;
					}
				}
			}
		}
		cells_dirty = true;
	}

	return true;
}
#endif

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
	return ((static_cast<float>(Player::screen_width) * 0.5f) / base_plane) * focal_scale_y;
}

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
	}
	else if (tile_raw >= BLOCK_D) {
		result = (tile_raw - BLOCK_D) / BLOCK_D_STRIDE + 6;
	}
	else if (tile_raw >= BLOCK_C) {
		result = (tile_raw - BLOCK_C) / BLOCK_C_STRIDE + 3;
	}
	else {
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

float RaycastView::ComputeCameraZ() const {
	if (camera_mode == CameraMode::Manual) {
		float base = 0.0f;
		if (manual_z_relative) {
			if (const CellData* c = GetCell(SafeFloor(cam_x), SafeFloor(cam_y))) {
				base = c->floor_h;
			}
		}
		return base + manual_z;
	}

	auto& player = *Main_Data::game_player;
	float base_h = 0.0f;
	if (const CellData* c = GetCell(player.GetX(), player.GetY())) {
		base_h = c->floor_h;
	}
	float elev_px = static_cast<float>(player.GetJumpHeight());
	if (player.InAirship()) {
		if (auto* airship = Game_Map::GetVehicle(Game_Vehicle::Airship)) {
			elev_px += static_cast<float>(airship->GetAltitude()) * kFlightElevationMult;
		}
	}
	float z = base_h + eye_height + (elev_px * kZScaleFactor) / kTileSizeF;
	if (third_person && third_person_cam_offset > 0.0f && third_person_dist > 0.0f) {
		z += kThirdPersonCamZBoost * (third_person_cam_offset / third_person_dist);
	}
	return z;
}

float RaycastView::ComputeHorizonY(int screen_h) const {
	const float focal = ComputeFocal();
	return static_cast<float>(screen_h) * 0.5f + std::tan(pitch_rad) * focal + horizon_offset_px;
}

float RaycastView::ComputeThirdPersonOffset(float origin_x, float origin_y, float angle) const {
	if (third_person_dist <= 0.0f) return 0.0f;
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
		int map_x = SafeFloor(sx);
		int map_y = SafeFloor(sy);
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
			}
			else {
				hit_dist = side_dist_y;
				side_dist_y += delta_dist_y;
				map_y += step_y;
			}
			if (hit_dist >= third_person_dist) return third_person_dist;
			if (is_solid(map_x, map_y)) return std::max(0.0f, hit_dist - kThirdPersonWallMargin);
		}
		};

	float dist = cast_back_ray(origin_x, origin_y);
	const float perp_x = -ray_dir_y;
	const float perp_y = ray_dir_x;
	for (float side_sign : { -1.0f, 1.0f }) {
		float sx = origin_x + perp_x * (kThirdPersonSideRayOffset * side_sign);
		float sy = origin_y + perp_y * (kThirdPersonSideRayOffset * side_sign);
		if (loop_h) sx = WrapCoord(sx, map_w);
		if (loop_v) sy = WrapCoord(sy, map_h);
		if (!is_solid(SafeFloor(sx), SafeFloor(sy))) {
			dist = std::min(dist, cast_back_ray(sx, sy));
		}
	}
	return dist;
}

void RaycastView::EnsureSurface() {
	const int w = Player::screen_width;
	const int h = Player::screen_height;
	if (!surface || surface->GetWidth() != w || surface->GetHeight() != h) {
		surface = Bitmap::Create(w, h, true);
		col_spans.assign(w * kMaxColSpans, {});
		col_span_counts.assign(w, 0);
		inv_denom_table.assign(h, 0.0f);
	}
}

void RaycastView::InvalidateTileCaches() {
	floor_wall_cache.clear();
	upper_cache.clear();
	chipset_lower_cache.clear();
	chipset_upper_cache.clear();
	for (auto& rule : composite_rules) {
		rule.texture.reset();
	}
	if (boundary_source == BoundarySource::LowerTileIdx || boundary_source == BoundarySource::MapTile) {
		boundary_dirty = true;
	}
	textures_dirty = true;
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
	cam_angle = DirectionToAngle(player.GetDirection());
	third_person_cam_offset = 0.0f;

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
			}
			else if (legacy_terrain_rules && legacy_idx == kLegacyWallTerrainIdx) {
				cell.floor_h = 1.0f;
			}
			else if (legacy_terrain_rules && legacy_idx == kLegacySkipTerrainIdx) {
				cell.floor_h = default_height;
				cell.skip_wall = true;
			}
			else {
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

			if (auto it = tile_overrides.find(MakeCellKey(x, y)); it != tile_overrides.end()) {
				const auto& ov = it->second;
				if (ov.has_height) cell.floor_h = ov.height;
				if (ov.side_tile >= 0) cell.side_tile_idx = ov.side_tile;
				if (ov.skip_wall) cell.skip_wall = true;
			}

			cell.solid_top = cell.floor_h;

			if (cell.upper_idx > 0) {
				const bool overhead = IsUpperTileOverhead(x, y, map_w, map_h, cached_upper_subs);
				auto uit = upper_tile_rules.find(cell.upper_idx);
				if (uit != upper_tile_rules.end()) {
					const auto& ur = uit->second;
					if (ur.mode == UpperTileMode::Extrude) {
						cell.has_extrude = true;
						cell.extrude_top = (ur.z_relative ? cell.floor_h : 0.0f) + ur.z + ur.height;
						cell.solid_top = std::max(cell.floor_h, cell.extrude_top);
					}
					else if (ur.mode == UpperTileMode::Ceiling) {
						cell.has_ceiling = true;
						cell.ceil_z = (ur.z_relative ? cell.floor_h : 0.0f) + ur.z;
					}
					else if (ur.mode == UpperTileMode::WallHang) {
						cell.has_wall_hang = true;
						cell.wall_hang_z = ur.z;
						cell.wall_hang_z_rel = ur.z_relative;
						cell.wall_hang_h = ur.height;
						cell.wall_hang_repeat = ur.repeat;
						cell.wall_hang_faces = ur.face_mask;
					}
					else if (ur.mode == UpperTileMode::FloorFlat) {
						cell.has_floor_flat = true;
						cell.floor_flat_z = ur.z;
						cell.floor_flat_z_rel = ur.z_relative;
					}
					else if (ur.mode == UpperTileMode::Auto && overhead) {
						cell.has_ceiling = true;
						cell.ceil_z = cell.floor_h + 1.0f;
					}
					else if (ur.mode == UpperTileMode::Billboard || ur.mode == UpperTileMode::Auto) {
						cell.has_upper_bb = true;
					}
				}
				else {
					if (overhead) {
						cell.has_ceiling = true;
						cell.ceil_z = cell.floor_h + 1.0f;
					}
					else {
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
					if (loop_h) wx = WrapCoord(wx, map_w);
					if (loop_v) wy = WrapCoord(wy, map_h);

					const int anchor_x = WrapCellX(SafeFloor(wx));
					const int anchor_y = WrapCellY(SafeFloor(wy));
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
			if (uit != upper_tile_rules.end() && (uit->second.shift_x != 0.0f || uit->second.shift_y != 0.0f)) {
				shifted_upper_cells.push_back({ x, y, cell.upper_idx });
			}
		}
	}

	cells_dirty = false;
	textures_dirty = true;
}

void RaycastView::RefreshCellTextures(Scene_Map& scene) {
	const bool swaps_active = !tile_swaps.empty();
	for (int y = 0; y < map_h; ++y) {
		for (int x = 0; x < map_w; ++x) {
			CellData& cell = cells[y * map_w + x];

			BitmapRef ltex;
			if (swaps_active) {
				const int swapped_idx = GetLowerTileIndex(x, y, cached_lower_subs);
				ltex = GetChipsetLowerTexture(swapped_idx);
			}
			else {
				ltex = GetTileTexture(scene, x, y, 0);
			}

			if (ltex && ltex->bpp() == 4) {
				cell.lower_px = static_cast<const uint32_t*>(ltex->pixels());
				cell.lower_stride = ltex->pitch() / static_cast<int>(sizeof(uint32_t));
				cell.lower_opaque = IsBitmapFullyOpaque(*ltex);
			}
			else {
				cell.lower_px = nullptr;
				cell.lower_stride = 0;
				cell.lower_opaque = false;
			}

			if (cell.side_tile_idx >= 0) {
				if (BitmapRef stex = GetChipsetLowerTexture(cell.side_tile_idx); stex && stex->bpp() == 4) {
					cell.side_px = static_cast<const uint32_t*>(stex->pixels());
					cell.side_stride = stex->pitch() / static_cast<int>(sizeof(uint32_t));
					cell.side_opaque = IsBitmapFullyOpaque(*stex);
				}
				else {
					cell.side_px = cell.lower_px;
					cell.side_stride = cell.lower_stride;
					cell.side_opaque = cell.lower_opaque;
				}
			}
			else {
				cell.side_px = cell.lower_px;
				cell.side_stride = cell.lower_stride;
				cell.side_opaque = cell.lower_opaque;
			}

			const bool needs_upper_tex = cell.upper_idx > 0 &&
				(cell.has_extrude || cell.has_ceiling || cell.has_wall_hang || cell.has_floor_flat);
			if (needs_upper_tex) {
				if (BitmapRef utex = GetTileTexture(scene, x, y, 1); utex && utex->bpp() == 4) {
					cell.upper_px = static_cast<const uint32_t*>(utex->pixels());
					cell.upper_stride = utex->pitch() / static_cast<int>(sizeof(uint32_t));
					cell.upper_opaque = IsBitmapFullyOpaque(*utex);
				}
				else {
					cell.upper_px = nullptr;
					cell.upper_stride = 0;
					cell.upper_opaque = false;
				}
			}
			else {
				cell.upper_px = nullptr;
				cell.upper_stride = 0;
				cell.upper_opaque = true;
			}

			if (cell.has_extrude) {
				cell.solid_top = cell.upper_opaque ? std::max(cell.floor_h, cell.extrude_top) : cell.floor_h;
			}
			else {
				cell.solid_top = cell.floor_h;
			}
		}
	}
	textures_dirty = false;
}

void RaycastView::RefreshBoundaryTexture(Scene_Map& scene) {
	boundary_tex.reset();
	boundary_px = nullptr;
	boundary_w = 0;
	boundary_h = 0;
	boundary_stride = 0;

	switch (boundary_source) {
	case BoundarySource::None:
		boundary_dirty = false;
		return;
	case BoundarySource::LowerTileIdx:
		boundary_tex = GetChipsetLowerTexture(boundary_tile_idx);
		boundary_dirty = (boundary_tex == nullptr);
		break;
	case BoundarySource::MapTile:
		boundary_tex = GetTileTexture(scene, boundary_map_x, boundary_map_y, 0);
		boundary_dirty = (boundary_tex == nullptr);
		break;
	case BoundarySource::ImageFile:
		boundary_tex = LoadAssetBitmap(boundary_image_name, "Picture", boundary_image_transparent);
		boundary_dirty = (boundary_tex == nullptr &&
			custom_bitmap_cache.find(boundary_image_name) == custom_bitmap_cache.end());
		break;
	}

	if (boundary_tex && boundary_tex->bpp() == 4) {
		boundary_px = static_cast<const uint32_t*>(boundary_tex->pixels());
		boundary_w = boundary_tex->GetWidth();
		boundary_h = boundary_tex->GetHeight();
		boundary_stride = boundary_tex->pitch() / static_cast<int>(sizeof(uint32_t));
	}
}

void RaycastView::RefreshWallEvents(Scene_Map& scene, uint32_t frames, int cam_dir) {
	wall_events.clear();
	const int total = std::max(0, map_w * map_h);
	if (static_cast<int>(wall_event_grid.size()) != total) {
		wall_event_grid.assign(total, -1);
	}
	else {
		std::fill(wall_event_grid.begin(), wall_event_grid.end(), -1);
	}

	if (total == 0) return;

	const bool loop_h = Game_Map::LoopHorizontal();
	const bool loop_v = Game_Map::LoopVertical();
	for (auto& ev : Game_Map::GetEvents()) {
		if (!ev.IsActive() || !ev.GetActivePage()) continue;
		WallEventKind kind;
		const auto name = ev.GetName();
		if (name == "[WALL]") kind = WallEventKind::SolidTile;
		else if (name == "[WALL_D]") kind = WallEventKind::Door;
		else if (name == "[WALL_S]") kind = WallEventKind::SolidSprite;
		else continue;

		const int ex = loop_h ? Game_Map::RoundX(ev.GetX()) : ev.GetX();
		const int ey = loop_v ? Game_Map::RoundY(ev.GetY()) : ev.GetY();
		if (ex < 0 || ex >= map_w || ey < 0 || ey >= map_h) continue;

		WallEvent we;
		we.x = ex;
		we.y = ey;
		we.event_id = ev.GetId();
		we.kind = kind;
		we.is_solid = (kind == WallEventKind::Door) ? !ev.GetThrough() : true;

		if (const SpriteOverride* ov = FindEventSpriteOverride(we.event_id)) {
			we.has_override = true;
			if (ov->has_world_height) {
				we.world_height = ov->world_height;
			}
			if (ov->visible) {
				ResolvedSprite rs;
				if (ResolveSpriteOverride(*ov, ev.GetFacing(), ev.GetAnimFrame(), frames, rs)) {
					we.texture = std::move(rs.texture);
					we.src_x = rs.src_x;
					we.src_y = rs.src_y;
					we.w = rs.src_w;
					we.h = rs.src_h;
					we.px = static_cast<const uint32_t*>(we.texture->pixels());
					we.stride = we.texture->pitch() / static_cast<int>(sizeof(uint32_t));
					we.opaque = (!ov->transparent && IsBitmapFullyOpaque(*we.texture));
				}
			}
		}
		else {
			if (BitmapRef tex = scene.GetEventSprite(we.event_id, cam_dir, false); tex && tex->bpp() == 4) {
				we.texture = std::move(tex);
				we.src_x = 0;
				we.src_y = 0;
				we.w = we.texture->GetWidth();
				we.h = we.texture->GetHeight();
				we.px = static_cast<const uint32_t*>(we.texture->pixels());
				we.stride = we.texture->pitch() / static_cast<int>(sizeof(uint32_t));
				we.opaque = IsBitmapFullyOpaque(*we.texture);
			}
		}

		const int idx = static_cast<int>(wall_events.size());
		wall_events.push_back(std::move(we));
		wall_event_grid[ey * map_w + ex] = idx;
	}
}

void RaycastView::SyncCamera() {
	const bool loop_h = IsLoopHorizontal();
	const bool loop_v = IsLoopVertical();
	const float prev_x = cam_x;
	const float prev_y = cam_y;

	if (camera_mode == CameraMode::Manual) {
		cam_x = manual_x;
		cam_y = manual_y;
		cam_angle = manual_angle_rad;
		if (third_person && third_person_dist > 0.0f) {
			cam_x -= std::cos(cam_angle) * third_person_dist;
			cam_y -= std::sin(cam_angle) * third_person_dist;
			third_person_cam_offset = third_person_dist;
		}
		else {
			third_person_cam_offset = 0.0f;
		}

		if (loop_h) cam_x = WrapCoord(cam_x, map_w);
		else if (map_w > 0) cam_x = Utils::Clamp(cam_x, 0.05f, static_cast<float>(map_w) - 0.05f);
		if (loop_v) cam_y = WrapCoord(cam_y, map_h);
		else if (map_h > 0) cam_y = Utils::Clamp(cam_y, 0.05f, static_cast<float>(map_h) - 0.05f);

		locked_cam_x = cam_x;
		locked_cam_y = cam_y;
		sky_cam_x += static_cast<double>(ShortestLinearDelta(prev_x, cam_x, loop_h, map_w));
		sky_cam_y += static_cast<double>(ShortestLinearDelta(prev_y, cam_y, loop_v, map_h));
		return;
	}

	auto& player = *Main_Data::game_player;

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
			player_x += ShortestLinearDelta(player_x, target_x, Game_Map::LoopHorizontal(), map_w) * inv;
			player_y += ShortestLinearDelta(player_y, target_y, Game_Map::LoopVertical(), map_h) * inv;
			if (Game_Map::LoopHorizontal()) player_x = WrapCoord(player_x, map_w);
			if (Game_Map::LoopVertical()) player_y = WrapCoord(player_y, map_h);
			cam_angle = NormalizeAngle(cam_angle + ShortestAngleDelta(cam_angle, target_angle) * inv);
		}
		else {
			player_x = target_x;
			player_y = target_y;
			cam_angle = target_angle;
		}
	}

	const int cur_pan_x = player.GetPanX();
	const int cur_pan_y = player.GetPanY();
	const bool pan_locked = player.IsPanLocked();

	if (pan_locked) {
		if (!was_pan_locked) {
			locked_cam_x = cam_x;
			locked_cam_y = cam_y;
		}
		else {
			locked_cam_x += static_cast<float>(last_pan_x - cur_pan_x) / static_cast<float>(SCREEN_TILE_SIZE);
			locked_cam_y += static_cast<float>(last_pan_y - cur_pan_y) / static_cast<float>(SCREEN_TILE_SIZE);
		}
		cam_x = locked_cam_x;
		cam_y = locked_cam_y;
	}
	else {
		const float pan_off_x = static_cast<float>(Game_Player::GetDefaultPanX() - cur_pan_x) / static_cast<float>(SCREEN_TILE_SIZE);
		const float pan_off_y = static_cast<float>(Game_Player::GetDefaultPanY() - cur_pan_y) / static_cast<float>(SCREEN_TILE_SIZE);
		cam_x = player_x + pan_off_x;
		cam_y = player_y + pan_off_y;

		if (third_person) {
			const float back_dist = ComputeThirdPersonOffset(cam_x, cam_y, cam_angle);
			cam_x -= std::cos(cam_angle) * back_dist;
			cam_y -= std::sin(cam_angle) * back_dist;
			third_person_cam_offset = back_dist;
		}
		else {
			third_person_cam_offset = 0.0f;
		}
	}

	if (loop_h) cam_x = WrapCoord(cam_x, map_w);
	else if (map_w > 0) cam_x = Utils::Clamp(cam_x, 0.05f, static_cast<float>(map_w) - 0.05f);
	if (loop_v) cam_y = WrapCoord(cam_y, map_h);
	else if (map_h > 0) cam_y = Utils::Clamp(cam_y, 0.05f, static_cast<float>(map_h) - 0.05f);

	was_pan_locked = pan_locked;
	last_pan_x = cur_pan_x;
	last_pan_y = cur_pan_y;

	sky_cam_x += static_cast<double>(ShortestLinearDelta(prev_x, cam_x, loop_h, map_w));
	sky_cam_y += static_cast<double>(ShortestLinearDelta(prev_y, cam_y, loop_v, map_h));
}

void RaycastView::UpdateFreeMovement() {
	auto& player = *Main_Data::game_player;
	// Physical movement always uses Game_Map loop settings (independent of visual wrap_mode)
	const bool loop_h = Game_Map::LoopHorizontal();
	const bool loop_v = Game_Map::LoopVertical();

	if (loop_h) player_x = WrapCoord(player_x, map_w);
	if (loop_v) player_y = WrapCoord(player_y, map_h);

	const int cam_tx = loop_h ? Game_Map::RoundX(SafeFloor(player_x)) : SafeFloor(player_x);
	const int cam_ty = loop_v ? Game_Map::RoundY(SafeFloor(player_y)) : SafeFloor(player_y);

	if (!player.raycast_can_move) {
		if (player.IsMoving() || player.IsJumping()) {
			player_x = static_cast<float>(player.GetSpriteX()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
			player_y = static_cast<float>(player.GetSpriteY()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		}
		else if (cam_tx != player.GetX() || cam_ty != player.GetY()) {
			player_x = player.GetX() + 0.5f;
			player_y = player.GetY() + 0.5f;
		}
		if (loop_h) player_x = WrapCoord(player_x, map_w);
		if (loop_v) player_y = WrapCoord(player_y, map_h);
		if (AngleToDirection(cam_angle) != player.GetDirection()) {
			cam_angle = DirectionToAngle(player.GetDirection());
		}
		return;
	}

	if (cam_tx != player.GetX() || cam_ty != player.GetY()) {
		player_x = player.GetX() + 0.5f;
		player_y = player.GetY() + 0.5f;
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

	const CellData* cur_cell = GetCell(player.GetX(), player.GetY());
	const float cur_h = cur_cell ? cur_cell->floor_h : 0.0f;

	auto is_wall_tile = [&](int rx, int ry) {
		const CellData* c = GetCell(rx, ry);
		if (!c || c->floor_h - cur_h > max_step_height || c->has_extrude) return true;
		if (const WallEvent* we = GetWallEventAt(rx, ry)) {
			if (we->is_solid) return true;
		}
		return false;
		};

	bool abort_movement = false;
	bool any_moved = false;
	auto try_move = [&](float dx, float dy, int bump_dir) {
		if (abort_movement) return;

		const int cur_tx = loop_h ? Game_Map::RoundX(SafeFloor(player_x)) : SafeFloor(player_x);
		const int cur_ty = loop_v ? Game_Map::RoundY(SafeFloor(player_y)) : SafeFloor(player_y);
		const float next_x = player_x + dx;
		const float next_y = player_y + dy;

		auto can_enter = [&](float cand_x, float cand_y) {
			const int tx = SafeFloor(cand_x);
			const int ty = SafeFloor(cand_y);
			const int rtx = loop_h ? Game_Map::RoundX(tx) : tx;
			const int rty = loop_v ? Game_Map::RoundY(ty) : ty;
			if (!Game_Map::IsValid(rtx, rty)) return false;

			if (!player.GetThrough() && !player.IsFlying()) {
				for (float sx : { -1.0f, 1.0f }) {
					for (float sy : { -1.0f, 1.0f }) {
						const int old_cx = SafeFloor(player_x + sx * player_radius);
						const int old_cy = SafeFloor(player_y + sy * player_radius);
						const int new_cx = SafeFloor(cand_x + sx * player_radius);
						const int new_cy = SafeFloor(cand_y + sy * player_radius);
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
		}
		else {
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
		if (loop_h) player_x = WrapCoord(player_x, map_w);
		if (loop_v) player_y = WrapCoord(player_y, map_h);

		const int new_tx = loop_h ? Game_Map::RoundX(SafeFloor(player_x)) : SafeFloor(player_x);
		const int new_ty = loop_v ? Game_Map::RoundY(SafeFloor(player_y)) : SafeFloor(player_y);
		const bool changed_tile = (new_tx != cur_tx || new_ty != cur_ty);

		player.SetX(new_tx);
		player.SetY(new_ty);

		if (changed_tile) {
			player.CheckEventTriggerHere({ lcf::rpg::EventPage::Trigger_touched, lcf::rpg::EventPage::Trigger_collision }, false);
			if (ApplyFreeStepEffects(player)) abort_movement = true;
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
	if (Input::IsPressed(Input::UP)) try_move(step_x, step_y, cur_dir);
	if (Input::IsPressed(Input::DOWN)) try_move(-step_x, -step_y, (cur_dir + 2) % 4);

	const bool strafing = Input::IsPressed(Input::SHIFT);
	if (Input::IsPressed(Input::LEFT)) {
		if (strafing) {
			try_move(step_y, -step_x, (cur_dir + 3) % 4);
		}
		else if (!abort_movement) {
			cam_angle = NormalizeAngle(cam_angle - turn_speed);
			const int dir = AngleToDirection(cam_angle);
			if (!player.IsFacingLocked()) player.SetFacing(dir);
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
			if (!player.IsFacingLocked()) player.SetFacing(dir);
			player.SetDirection(dir);
		}
	}

	if (any_moved) player.SetStopCount(-1);
	player.SetThrough(orig_through);
}

void RaycastView::Update() {
	auto scene_base = Scene::Find(Scene::Map);
	if (!scene_base) return;
	auto& scene = static_cast<Scene_Map&>(*scene_base);

	EnsureSurface();
	if (surface->bpp() != 4) return;

	if (cached_map_id != Game_Map::GetMapId() || cached_chipset_id != Game_Map::GetChipset()) {
		RebuildMapData();
	}
	else {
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
	}
	else {
		anim_ab %= 4;
		if (anim_ab == 3) anim_ab = 1;
	}
	if (textures_dirty || anim_c != cached_anim_c || anim_ab != cached_anim_ab) {
		cached_anim_c = anim_c;
		cached_anim_ab = anim_ab;
		RefreshCellTextures(scene);
	}

	if (boundary_dirty) {
		RefreshBoundaryTexture(scene);
	}

	SyncCamera();

	RefreshWallEvents(scene, frames, AngleToDirection(cam_angle));

	RenderScene(scene, frames);
}

const RaycastView::WallEvent* RaycastView::GetWallEventAt(int x, int y) const {
	if (!IsValidCell(x, y)) return nullptr;
	const int idx = wall_event_grid[WrapCellY(y) * map_w + WrapCellX(x)];
	if (idx < 0 || idx >= static_cast<int>(wall_events.size())) return nullptr;
	return &wall_events[idx];
}

BitmapRef RaycastView::GetTileTexture(Scene_Map& scene, int x, int y, int layer) {
	if (!IsValidCell(x, y)) return nullptr;
	const int rx = WrapCellX(x);
	const int ry = WrapCellY(y);
	const uint32_t key = scene.GetTileCacheKey(rx, ry, layer);
	if (key == 0) return nullptr;

	auto& cache = (layer == 0) ? floor_wall_cache : upper_cache;
	auto it = cache.find(key);
	if (it != cache.end()) return it->second;

	BitmapRef tex = scene.RenderTile(rx, ry, layer);
	cache.emplace(key, tex);
	return tex;
}

BitmapRef RaycastView::GetChipsetLowerTexture(int lower_idx) {
	if (lower_idx < 0 || lower_idx >= 162) return nullptr;
	if (auto it = chipset_lower_cache.find(lower_idx); it != chipset_lower_cache.end()) return it->second;
	const auto name = Game_Map::GetChipsetName();
	if (name.empty()) return nullptr;
	if (!AsyncHandler::RequestFile("ChipSet", name)->IsReady()) return nullptr;
	BitmapRef chipset = Cache::Chipset(name);
	if (!chipset || chipset->bpp() != 4) return nullptr;

	int col = 0, row = 0;
	if (lower_idx >= 18) {
		const int id = lower_idx - 18;
		if (id < 96) { col = 12 + id % 6; row = id / 6; }
		else { col = 18 + (id - 96) % 6; row = (id - 96) / 6; }
	}
	else if (lower_idx >= 6) {
		const int block = lower_idx - 6;
		if (block < 4) { col = (block % 2) * 3; row = 8 + (block / 2) * 4; }
		else { col = 6 + (block % 2) * 3; row = ((block - 4) / 2) * 4; }
	}
	else if (lower_idx >= 3) {
		col = 3 + (lower_idx - 3); row = 4;
	}
	else {
		col = (lower_idx == 1) ? 3 : 0; row = (lower_idx == 2) ? 4 : 0;
	}

	const Rect src_rect(col * TILE_SIZE, row * TILE_SIZE, TILE_SIZE, TILE_SIZE);
	if (src_rect.x + src_rect.width > chipset->GetWidth() || src_rect.y + src_rect.height > chipset->GetHeight()) return nullptr;

	BitmapRef dst = Bitmap::Create(TILE_SIZE, TILE_SIZE, true);
	dst->Clear();
	dst->BlitFast(0, 0, *chipset, src_rect, Opacity::Opaque());
	chipset_lower_cache.emplace(lower_idx, dst);
	return dst;
}

BitmapRef RaycastView::GetChipsetUpperTexture(int upper_idx) {
	if (upper_idx <= 0 || upper_idx >= 144) return nullptr;
	if (auto it = chipset_upper_cache.find(upper_idx); it != chipset_upper_cache.end()) return it->second;
	const auto name = Game_Map::GetChipsetName();
	if (name.empty()) return nullptr;
	if (!AsyncHandler::RequestFile("ChipSet", name)->IsReady()) return nullptr;
	BitmapRef chipset = Cache::Chipset(name);
	if (!chipset || chipset->bpp() != 4) return nullptr;

	int col = 0, row = 0;
	if (upper_idx < 48) { col = 18 + upper_idx % 6; row = 8 + upper_idx / 6; }
	else { col = 24 + (upper_idx - 48) % 6; row = (upper_idx - 48) / 6; }

	const Rect src_rect(col * TILE_SIZE, row * TILE_SIZE, TILE_SIZE, TILE_SIZE);
	if (src_rect.x + src_rect.width > chipset->GetWidth() || src_rect.y + src_rect.height > chipset->GetHeight()) return nullptr;

	BitmapRef dst = Bitmap::Create(TILE_SIZE, TILE_SIZE, true);
	dst->Clear();
	dst->BlitFast(0, 0, *chipset, src_rect, Opacity::Opaque());
	chipset_upper_cache.emplace(upper_idx, dst);
	return dst;
}

BitmapRef RaycastView::GetCompositeTexture(size_t rule_idx) {
	if (rule_idx >= composite_rules.size()) return nullptr;
	CompositeRule& rule = composite_rules[rule_idx];
	if (rule.texture) return rule.texture;

	const auto chipset_name = Game_Map::GetChipsetName();
	if (chipset_name.empty()) return nullptr;
	if (!AsyncHandler::RequestFile("ChipSet", chipset_name)->IsReady()) return nullptr;

	BitmapRef chipset = Cache::Chipset(chipset_name);
	if (!chipset || chipset->bpp() != 4) return nullptr;

	BitmapRef stitched = Bitmap::Create(rule.cols * TILE_SIZE, rule.rows * TILE_SIZE, true);
	stitched->Clear();

	for (int r = 0; r < rule.rows; ++r) {
		for (int c = 0; c < rule.cols; ++c) {
			const int tile_idx = rule.tiles[r * rule.cols + c];
			if (tile_idx <= 0) continue;
			BitmapRef tile_bmp = GetChipsetUpperTexture(tile_idx);
			if (!tile_bmp) continue;
			stitched->BlitFast(c * TILE_SIZE, r * TILE_SIZE, *tile_bmp, tile_bmp->GetRect(), Opacity::Opaque());
		}
	}

	rule.texture = stitched;
	return rule.texture;
}

BitmapRef RaycastView::LoadAssetBitmap(const std::string& path, const char* default_folder, bool transparent) {
	if (path.empty()) return nullptr;

	if (auto it = custom_bitmap_cache.find(path); it != custom_bitmap_cache.end()) {
		return it->second;
	}

	const bool has_slash = (path.find('/') != std::string::npos || path.find('\\') != std::string::npos);
	const std::string stripped = StripImageExt(path);
	if (stripped.empty()) {
		custom_bitmap_cache.emplace(path, nullptr);
		return nullptr;
	}

	BitmapRef bmp;
	if (has_slash) {
		FileRequestAsync* req = AsyncHandler::RequestFile(stripped);
		req->SetGraphicFile(true);
		req->Start();
		if (!req->IsReady()) return nullptr;
		bmp = Cache::DynRpgAsset(stripped, transparent);
	}
	else {
		FileRequestAsync* req = AsyncHandler::RequestFile(default_folder, stripped);
		req->SetGraphicFile(true);
		req->Start();
		if (!req->IsReady()) return nullptr;

		const std::string_view folder(default_folder);
		if (folder == "Panorama") bmp = Cache::Panorama(stripped);
		else if (folder == "CharSet") bmp = Cache::Charset(stripped);
		else bmp = Cache::Picture(stripped, transparent);
	}

	custom_bitmap_cache.emplace(path, bmp);
	return bmp;
}

BitmapRef RaycastView::GetBackgroundBitmap(bool& out_is_map_parallax) {
	if (!bg_image_name.empty()) {
		out_is_map_parallax = false;
		return LoadAssetBitmap(bg_image_name, "Panorama", false);
	}

	out_is_map_parallax = true;
	const std::string pan_name = Game_Map::Parallax::GetName();
	if (pan_name.empty()) return nullptr;

	FileRequestAsync* req = AsyncHandler::RequestFile("Panorama", pan_name);
	req->SetGraphicFile(true);
	if (!req->IsReady()) return nullptr;
	return Cache::Panorama(pan_name);
}

const RaycastView::SpriteOverride* RaycastView::FindEventSpriteOverride(int event_id) const {
	if (auto it = event_overrides.find(event_id); it != event_overrides.end()) {
		return &it->second;
	}
	for (const auto& [tag, ov] : sprite_overrides) {
		if (ov.event_id == event_id) {
			return &ov;
		}
	}
	return nullptr;
}

bool RaycastView::ResolveSpriteOverride(const SpriteOverride& ov, int facing, int anim_frame,
	uint32_t frames, ResolvedSprite& out) {
	BitmapRef bmp = LoadAssetBitmap(ov.filename, "Picture", ov.transparent);
	if (!bmp || bmp->bpp() != 4) return false;

	const int bw = bmp->GetWidth();
	const int bh = bmp->GetHeight();
	const int cols = std::max(1, ov.angles);
	const int rows = std::max(1, ov.frames);

	const int fw = (ov.frame_width > 0) ? ov.frame_width : std::max(1, bw / cols);
	const int fh = (ov.frame_height > 0) ? ov.frame_height : std::max(1, bh / rows);

	int angle_idx = 0;
	if (cols > 1) {
		const float ev_angle = ov.follow_facing ? DirectionToAngle(facing) : 0.0f;
		const float diff = ov.reverse_angles ? (cam_angle - ev_angle) : (ev_angle - cam_angle);
		const float rel = NormalizeAngle(diff + ov.angle_offset_deg * kDegToRad);
		angle_idx = static_cast<int>(std::floor((rel / kTwoPi) * static_cast<float>(cols) + 0.5f)) % cols;
	}

	int frame_idx = 0;
	if (rows > 1) {
		if (ov.anim_speed > 0) {
			frame_idx = static_cast<int>((frames / static_cast<uint32_t>(ov.anim_speed)) % static_cast<uint32_t>(rows));
		}
		else {
			int af = anim_frame;
			if (rows == 3 && af >= lcf::rpg::EventPage::Frame_middle2) {
				af = lcf::rpg::EventPage::Frame_middle;
			}
			frame_idx = Utils::Clamp(af, 0, rows - 1);
		}
	}

	const int sx = angle_idx * fw;
	const int sy = frame_idx * fh;
	if (sx >= bw || sy >= bh) return false;

	out.texture = std::move(bmp);
	out.src_x = sx;
	out.src_y = sy;
	out.src_w = std::min(fw, bw - sx);
	out.src_h = std::min(fh, bh - sy);
	return out.src_w > 0 && out.src_h > 0;
}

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

float RaycastView::ComputeSpriteHeight(int tex_h, float fallback) const {
	if (sprite_pixel_match) {
		return static_cast<float>(tex_h) / kTileSizeF;
	}
	return fallback * (static_cast<float>(tex_h) / kCharSpriteHeightF);
}

void RaycastView::EmitUpperTileBillboards(Scene_Map& scene, int rx, int ry, int upper_idx) {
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
		billboards.push_back(std::move(bb));
		};

	auto uit = upper_tile_rules.find(upper_idx);
	if (uit == upper_tile_rules.end()) {
		if (BitmapRef tex = GetTileTexture(scene, rx, ry, 1)) {
			const float base_z = cells[ry * map_w + rx].floor_h;
			const float h = ComputeSpriteHeight(tex->GetHeight(), event_height);
			push_tile_bb(rx + 0.5f, ry + 0.5f, base_z, h, 0.0f, 0, std::move(tex), true);
		}
		return;
	}

	const UpperTileRule& rule = uit->second;
	if (rule.mode != UpperTileMode::Billboard && rule.mode != UpperTileMode::Auto) return;

	const float wx = static_cast<float>(rx) + 0.5f + rule.shift_x;
	const float wy = static_cast<float>(ry) + 0.5f + rule.shift_y;
	const CellData* anchor_cell = GetCell(SafeFloor(wx), SafeFloor(wy));
	const float base_z = (rule.z_relative && anchor_cell) ? anchor_cell->floor_h : 0.0f;

	if (BitmapRef tex = GetTileTexture(scene, rx, ry, 1)) {
		const float h = rule.has_height ? rule.height : ComputeSpriteHeight(tex->GetHeight(), event_height);
		push_tile_bb(wx, wy, base_z + rule.z, h, rule.depth_bias, 0, std::move(tex), rule.square_tile);
	}

	int extra_order = 1;
	for (const auto& sb : rule.stack) {
		if (BitmapRef stex = GetChipsetUpperTexture(sb.tile)) {
			const float sh = sb.has_height ? sb.height : ComputeSpriteHeight(stex->GetHeight(), event_height);
			push_tile_bb(wx + sb.shift_x, wy + sb.shift_y, base_z + sb.z, sh, sb.depth_bias, extra_order++, std::move(stex), true);
		}
	}
}

void RaycastView::RenderBackground(float horizon_y, int sky_end_y, float camera_z, float focal,
	float dir_x, float dir_y, float plane_x, float plane_y) {
	if (!bg_enabled || sky_end_y <= 0) return;

	bool is_map_parallax = false;
	BitmapRef bg_bmp = GetBackgroundBitmap(is_map_parallax);
	if (bg_bmp && bg_bmp->GetWidth() > 0 && bg_bmp->GetHeight() > 0) {
		if (sky_mode == kSkyModePerspective) {
			const float fog_inv = (fog_end > fog_start) ? (1.0f / (fog_end - fog_start)) : 1e6f;
			RenderSkyPerspective(*surface, *bg_bmp, sky_cam_x, sky_cam_y, sky_height, camera_z, horizon_y,
				focal, dir_x, dir_y, plane_x, plane_y, sky_end_y, is_map_parallax,
				fog_enabled, fog_color.red, fog_color.green, fog_color.blue, fog_start, fog_inv);
		}
		else {
			RenderSkyFlat(*surface, *bg_bmp, cam_angle, horizon_y, sky_end_y, is_map_parallax);
		}
	}
	else if (bg_color.alpha > 0) {
		surface->FillRect(Rect(0, 0, surface->GetWidth(), std::min(sky_end_y, surface->GetHeight())), bg_color);
	}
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
	billboards.clear();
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
	const int auto_sky_end_y = sky_visible_below_horizon ? screen_h : horizon_floor_y;
	const int sky_end_y = (horizon_scanline >= 0 && !sky_visible_below_horizon)
		? std::max(horizon_floor_y, floor_clip_top)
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
	}
	else {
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

void RaycastView::RenderFlatFloor(uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
	int floor_clip_top, float camera_z, float horizon_y, float focal,
	float dir_x, float dir_y, float plane_x, float plane_y) {
	if (camera_z <= default_height) {
		return;
	}

	const bool loop_h = IsLoopHorizontal();
	const bool loop_v = IsLoopVertical();
	const bool has_boundary = (boundary_px != nullptr && boundary_w > 0 && boundary_h > 0);
	const bool bnd_pow2_w = IsPow2(boundary_w);
	const bool bnd_pow2_h = IsPow2(boundary_h);
	const int bnd_mask_w = boundary_w - 1;
	const int bnd_mask_h = boundary_h - 1;

	const int mw = map_w;
	const int mh = map_h;
	const CellData* cell_arr = cells.data();
	const float* inv_d_arr = inv_denom_table.data();

	const int rs = Bitmap::pixel_format.r.shift;
	const int gs = Bitmap::pixel_format.g.shift;
	const int bs = Bitmap::pixel_format.b.shift;
	const int as = Bitmap::pixel_format.a.shift;
	const uint32_t alpha_mask = 0xFFu << as;

	const float fog_inv = (fog_end > fog_start) ? (1.0f / (fog_end - fog_start)) : 1e6f;
	const uint32_t fog_r = fog_color.red;
	const uint32_t fog_g = fog_color.green;
	const uint32_t fog_b = fog_color.blue;
	const uint32_t fog_px = Bitmap::pixel_format.rgba_to_uint32_t(
		static_cast<uint8_t>(fog_r), static_cast<uint8_t>(fog_g), static_cast<uint8_t>(fog_b), 255u);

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
		const uint32_t fog_t = ComputeFogFactor(row_dist, fog_enabled, fog_start, fog_inv);
		if (fog_t >= 256u) {
			std::fill_n(dst_row, screen_w, fog_px);
			continue;
		}

		const float step_x = row_dist * d_ray_x;
		const float step_y = row_dist * d_ray_y;
		float wx = cam_x + row_dist * ray_dir_x0;
		float wy = cam_y + row_dist * ray_dir_y0;
		const bool use_fast_floor = (row_dist < 4096.0f);

		for (int x = 0; x < screen_w; ++x) {
			const int raw_mx = use_fast_floor ? FastFloor(wx) : static_cast<int>(std::floor(wx));
			const int raw_my = use_fast_floor ? FastFloor(wy) : static_cast<int>(std::floor(wy));
			int mx = raw_mx;
			int my = raw_my;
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
					const int tx = Utils::Clamp(static_cast<int>((wx - static_cast<float>(raw_mx)) * kTileSizeF), 0, TILE_SIZE - 1);
					const int ty = Utils::Clamp(static_cast<int>((wy - static_cast<float>(raw_my)) * kTileSizeF), 0, TILE_SIZE - 1);
					uint32_t px = c.lower_px[ty * c.lower_stride + tx];
					if (c.lower_opaque || (px & alpha_mask) == alpha_mask) {
						dst_row[x] = (fog_t == 0u) ? px : BlendFogOpaqueFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
					}
					else if ((px & alpha_mask) != 0u) {
						if (fog_t != 0u) px = BlendFogPremulFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
						dst_row[x] = BlendPremulFast(dst_row[x], px, rs, gs, bs, as);
					}
				}
			}
			else if (has_boundary) {
				const int tx = WrapInt(SafeFloor(wx * kTileSizeF), boundary_w, bnd_pow2_w, bnd_mask_w);
				const int ty = WrapInt(SafeFloor(wy * kTileSizeF), boundary_h, bnd_pow2_h, bnd_mask_h);
				uint32_t px = boundary_px[ty * boundary_stride + tx];
				const uint32_t a = px & alpha_mask;
				if (a == alpha_mask) {
					dst_row[x] = (fog_t == 0u) ? px : BlendFogOpaqueFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
				}
				else if (a != 0u) {
					if (fog_t != 0u) px = BlendFogPremulFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
					dst_row[x] = BlendPremulFast(dst_row[x], px, rs, gs, bs, as);
				}
			}

			wx += step_x;
			wy += step_y;
		}
	}
}

void RaycastView::RenderColumns(Scene_Map& scene, uint32_t* dst_pixels, int dst_stride, int screen_w, int screen_h,
	int floor_clip_top, int horizon_floor_y, float camera_z, float horizon_y, float focal,
	float dir_x, float dir_y, float plane_x, float plane_y) {

	const int start_x = SafeFloor(cam_x);
	const int start_y = SafeFloor(cam_y);
	const bool loop_h = IsLoopHorizontal();
	const bool loop_v = IsLoopVertical();
	const int mw = map_w;
	const int mh = map_h;
	const float max_dist = max_ray_dist;
	const float inv_focal_val = 1.0f / focal;

	const bool has_boundary = (boundary_px != nullptr && boundary_w > 0 && boundary_h > 0);
	const bool bnd_pow2_w = IsPow2(boundary_w);
	const bool bnd_pow2_h = IsPow2(boundary_h);
	const int bnd_mask_w = boundary_w - 1;
	const int bnd_mask_h = boundary_h - 1;
	const float bnd_h = has_boundary_height ? boundary_height : default_height;

	const int rs = Bitmap::pixel_format.r.shift;
	const int gs = Bitmap::pixel_format.g.shift;
	const int bs = Bitmap::pixel_format.b.shift;
	const int as = Bitmap::pixel_format.a.shift;
	const uint32_t alpha_mask = 0xFFu << as;

	const uint32_t shade_256 = side_shade_256;
	const float fog_inv = (fog_end > fog_start) ? (1.0f / (fog_end - fog_start)) : 1e6f;
	const uint32_t fog_r = fog_color.red;
	const uint32_t fog_g = fog_color.green;
	const uint32_t fog_b = fog_color.blue;
	const uint32_t fog_px = Bitmap::pixel_format.rgba_to_uint32_t(
		static_cast<uint8_t>(fog_r), static_cast<uint8_t>(fog_g), static_cast<uint8_t>(fog_b), 255u);

	const CellData* cell_arr = cells.data();
	uint32_t* visited_arr = upper_visited.data();
	const uint32_t vstamp = visit_stamp;
	const int* wall_ev_arr = wall_event_grid.data();
	const float* inv_d_arr = inv_denom_table.data();

	auto draw_vertical_raw = [&](int x, int draw_y0, int draw_y1, float dist, float z_top, float wall_x, int side,
		const uint32_t* tex_pixels, int tex_src_x, int tex_src_y, int tex_w, int tex_h, int tex_stride,
		bool repeat, float world_h) {
			if (draw_y0 >= draw_y1 || !tex_pixels || tex_w <= 0 || tex_h <= 0) return;
			const int tex_x = tex_src_x + Utils::Clamp(static_cast<int>(wall_x * static_cast<float>(tex_w)), 0, tex_w - 1);
			const float inv_focal = dist * inv_focal_val;
			float v = z_top - (camera_z - (static_cast<float>(draw_y0) + 0.5f - horizon_y) * inv_focal);
			const bool shade = (side == 1 && shade_256 < 256u);
			const uint32_t fog_t = ComputeFogFactor(dist, fog_enabled, fog_start, fog_inv);

			auto emit_px = [&](int y, uint32_t px) {
				const uint32_t a = px & alpha_mask;
				if (a == 0u) return;
				if (fog_t >= 256u) {
					uint32_t& dst = dst_pixels[y * dst_stride + x];
					if (a == alpha_mask) {
						dst = fog_px;
					}
					else {
						const uint32_t fpx = BlendFogPremulFast(px, fog_r, fog_g, fog_b, 256u, rs, gs, bs, as);
						dst = BlendPremulFast(dst, fpx, rs, gs, bs, as);
					}
					return;
				}
				if (shade) px = ShadePixelFast(px, shade_256, rs, gs, bs, as);
				if (fog_t != 0u) {
					px = (a == alpha_mask)
						? BlendFogOpaqueFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as)
						: BlendFogPremulFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
				}
				uint32_t& dst = dst_pixels[y * dst_stride + x];
				dst = (a == alpha_mask) ? px : BlendPremulFast(dst, px, rs, gs, bs, as);
				};

			if (!repeat) {
				const float inv_wh = (world_h > 1e-4f) ? (static_cast<float>(tex_h) / world_h) : static_cast<float>(tex_h);
				for (int y = draw_y0; y < draw_y1; ++y) {
					const int tex_y = static_cast<int>(v * inv_wh);
					v += inv_focal;
					if (tex_y < 0 || tex_y >= tex_h) continue;
					emit_px(y, tex_pixels[(tex_src_y + tex_y) * tex_stride + tex_x]);
				}
			}
			else if (tex_h == TILE_SIZE) {
				for (int y = draw_y0; y < draw_y1; ++y) {
					const int tex_y = static_cast<int>(v * kTileSizeF + kTileWrapBias) & kTileMask;
					v += inv_focal;
					emit_px(y, tex_pixels[(tex_src_y + tex_y) * tex_stride + tex_x]);
				}
			}
			else {
				const float th_f = static_cast<float>(tex_h);
				const int bias = tex_h * 1024;
				for (int y = draw_y0; y < draw_y1; ++y) {
					const int tex_y = (static_cast<int>(v * th_f) + bias) % tex_h;
					v += inv_focal;
					emit_px(y, tex_pixels[(tex_src_y + tex_y) * tex_stride + tex_x]);
				}
			}
		};

	auto draw_horizontal_raw = [&](int x, int draw_y0, int draw_y1, float plane_z, float ray_dir_x, float ray_dir_y,
		int map_x, int map_y, const uint32_t* tex_pixels, int tex_stride) {
			if (draw_y0 >= draw_y1 || !tex_pixels) return;
			const float dz_focal = (camera_z - plane_z) * focal;
			const float rdx_t = ray_dir_x * kTileSizeF;
			const float rdy_t = ray_dir_y * kTileSizeF;
			const float base_x = (cam_x - static_cast<float>(map_x)) * kTileSizeF;
			const float base_y = (cam_y - static_cast<float>(map_y)) * kTileSizeF;

			for (int y = draw_y0; y < draw_y1; ++y) {
				const float id = inv_d_arr[y];
				if (id == 0.0f) continue;
				const float row_dist = dz_focal * id;
				if (row_dist <= 0.0f) continue;
				if (row_dist > max_dist) {
					if (fog_enabled) dst_pixels[y * dst_stride + x] = fog_px;
					continue;
				}
				const int tx = Utils::Clamp(static_cast<int>(base_x + row_dist * rdx_t), 0, TILE_SIZE - 1);
				const int ty = Utils::Clamp(static_cast<int>(base_y + row_dist * rdy_t), 0, TILE_SIZE - 1);
				uint32_t px = tex_pixels[ty * tex_stride + tx];
				const uint32_t a = px & alpha_mask;
				if (a == 0u) continue;
				const uint32_t fog_t = ComputeFogFactor(row_dist, fog_enabled, fog_start, fog_inv);
				if (fog_t >= 256u) {
					uint32_t& dst = dst_pixels[y * dst_stride + x];
					if (a == alpha_mask) {
						dst = fog_px;
					}
					else {
						const uint32_t fpx = BlendFogPremulFast(px, fog_r, fog_g, fog_b, 256u, rs, gs, bs, as);
						dst = BlendPremulFast(dst, fpx, rs, gs, bs, as);
					}
					continue;
				}
				if (a == alpha_mask) {
					dst_pixels[y * dst_stride + x] = (fog_t == 0u)
						? px
						: BlendFogOpaqueFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
				}
				else {
					if (fog_t != 0u) px = BlendFogPremulFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
					uint32_t& dst = dst_pixels[y * dst_stride + x];
					dst = BlendPremulFast(dst, px, rs, gs, bs, as);
				}
			}
		};

	auto draw_boundary_column = [&](int x, int y_top, int y_bottom, float entry_dist, float ray_dir_x, float ray_dir_y, bool first_step) {
		if (!has_boundary || camera_z <= bnd_h || y_top >= y_bottom) return;
		const float dz_focal = (camera_z - bnd_h) * focal;
		const int sy0 = std::max(y_top, horizon_floor_y);
		int sy1 = y_bottom;
		if (!first_step && entry_dist > 0.001f) {
			sy1 = std::min(y_bottom, static_cast<int>(std::ceil(horizon_y + dz_focal / entry_dist - 0.5f)));
		}
		if (sy0 >= sy1) return;

		const float rdx_t = ray_dir_x * kTileSizeF;
		const float rdy_t = ray_dir_y * kTileSizeF;
		const float base_x = cam_x * kTileSizeF;
		const float base_y = cam_y * kTileSizeF;

		for (int y = sy0; y < sy1; ++y) {
			const float id = inv_d_arr[y];
			if (id <= 0.0f) continue;
			const float row_dist = dz_focal * id;
			if (row_dist <= 0.0f) continue;
			const uint32_t fog_t = ComputeFogFactor(row_dist, fog_enabled, fog_start, fog_inv);
			if (fog_t >= 256u) {
				dst_pixels[y * dst_stride + x] = fog_px;
				continue;
			}
			const int tx = WrapInt(SafeFloor(base_x + row_dist * rdx_t), boundary_w, bnd_pow2_w, bnd_mask_w);
			const int ty = WrapInt(SafeFloor(base_y + row_dist * rdy_t), boundary_h, bnd_pow2_h, bnd_mask_h);
			uint32_t px = boundary_px[ty * boundary_stride + tx];
			const uint32_t a = px & alpha_mask;
			if (a == alpha_mask) {
				dst_pixels[y * dst_stride + x] = (fog_t == 0u)
					? px
					: BlendFogOpaqueFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
			}
			else if (a != 0u) {
				if (fog_t != 0u) px = BlendFogPremulFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
				uint32_t& dst = dst_pixels[y * dst_stride + x];
				dst = BlendPremulFast(dst, px, rs, gs, bs, as);
			}
		}
		};

	auto queue_trans_vert = [&](int x, int y0, int y1, float dist, float z_top, float wall_x, int side,
		const uint32_t* tex_px, int tex_src_x, int tex_src_y, int tex_w, int tex_h, int tex_stride,
		bool repeat, float world_h) {
			if (y0 >= y1 || !tex_px || tex_w <= 0 || tex_h <= 0) return;
			TransColDraw td;
			td.is_horiz = false;
			td.x = x; td.y0 = y0; td.y1 = y1;
			td.depth = dist; td.z_ref = z_top;
			td.wall_x = wall_x; td.side = side;
			td.repeat = repeat; td.world_h = world_h;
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
			}
			else {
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
						float bwall_x = (entry_side == 0) ? (cam_y + entry_dist * ray_dir_y) : (cam_x + entry_dist * ray_dir_x);
						bwall_x -= std::floor(bwall_x);
						if ((entry_side == 0 && ray_dir_x < 0.0f) || (entry_side == 1 && ray_dir_y > 0.0f)) {
							bwall_x = 1.0f - bwall_x;
						}
						const float inv_e = focal / entry_dist;
						const int by0 = std::max(y_top, static_cast<int>(std::ceil(horizon_y + (camera_z - bnd_h) * inv_e - 0.5f)));
						const int by1 = std::min(y_bottom, static_cast<int>(std::ceil(horizon_y + (camera_z - prev_top_h) * inv_e - 0.5f)));
						if (by0 < by1) {
							draw_vertical_raw(x, by0, by1, entry_dist, bnd_h, bwall_x, entry_side,
								boundary_px, 0, 0, boundary_w, boundary_h, boundary_stride, true, 1.0f);
							y_bottom = std::min(y_bottom, by0);
						}
					}
					else if (bnd_h < prev_top_h) {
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
				EmitUpperTileBillboards(scene, rx, ry, cell.upper_idx);
			}

			if (cell.skip_wall) {
				break;
			}

			const float cell_h = cell.floor_h;
			const float solid_top = cell.solid_top;
			const bool has_trans_extrude = (cell.has_extrude && !cell.upper_opaque);
			const bool height_changed = (!first_step && std::fabs(solid_top - prev_top_h) > 1e-4f);

			const int we_idx = (!first_step) ? wall_ev_arr[cell_idx] : -1;
			bool stop_after_wall_event = false;

			if (!first_step && entry_dist > 0.001f) {
				if (solid_top < prev_top_h) {
					PushColumnSpan(x, entry_dist, y_top, y_bottom);
				}

				float wall_x = (entry_side == 0) ? (cam_y + entry_dist * ray_dir_y) : (cam_x + entry_dist * ray_dir_x);
				wall_x -= std::floor(wall_x);
				if ((entry_side == 0 && ray_dir_x < 0.0f) || (entry_side == 1 && ray_dir_y > 0.0f)) {
					wall_x = 1.0f - wall_x;
				}

				const float inv_e = focal / entry_dist;
				const int y_bot_before_wall = y_bottom;
				bool handled_wall_event = false;

				if (we_idx >= 0) {
					const WallEvent& we = wall_events[we_idx];
					if (we.is_solid) {
						handled_wall_event = true;
						const float ev_top = cell_h + we.world_height;
						const int dy0 = std::max(y_top, static_cast<int>(std::ceil(horizon_y + (camera_z - ev_top) * inv_e - 0.5f)));
						const int dy1 = std::min(y_bottom, static_cast<int>(std::ceil(horizon_y + (camera_z - cell_h) * inv_e - 0.5f)));
						if (dy0 < dy1 && we.px) {
							if (we.opaque) {
								const bool we_repeat = (we.kind == WallEventKind::SolidTile && !we.has_override);
								draw_vertical_raw(x, dy0, dy1, entry_dist, ev_top, wall_x, entry_side,
									we.px, we.src_x, we.src_y, we.w, we.h, we.stride, we_repeat, we.world_height);
								if (dy0 < y_bottom) {
									y_bottom = dy0;
									PushColumnSpan(x, entry_dist, y_top, y_bottom);
								}
								stop_after_wall_event = true;
							}
							else {
								queue_trans_vert(x, dy0, dy1, entry_dist, ev_top, wall_x, entry_side,
									we.px, we.src_x, we.src_y, we.w, we.h, we.stride, false, we.world_height);
							}
						}

						if (cell_h > prev_top_h) {
							const int s0 = std::max(y_top, static_cast<int>(std::ceil(horizon_y + (camera_z - cell_h) * inv_e - 0.5f)));
							const int s1 = std::min(y_bottom, static_cast<int>(std::ceil(horizon_y + (camera_z - prev_top_h) * inv_e - 0.5f)));
							if (s0 < s1) {
								if (cell.side_opaque) {
									draw_vertical_raw(x, s0, s1, entry_dist, cell_h, wall_x, entry_side,
										cell.side_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.side_stride, true, 1.0f);
									y_bottom = std::min(y_bottom, s0);
									PushColumnSpan(x, entry_dist, y_top, y_bottom);
								}
								else {
									queue_trans_vert(x, s0, s1, entry_dist, cell_h, wall_x, entry_side,
										cell.side_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.side_stride, true, 1.0f);
								}
							}
						}
					}
				}

				if (!handled_wall_event && solid_top > prev_top_h) {
					const int dy0 = std::max(y_top, static_cast<int>(std::ceil(horizon_y + (camera_z - solid_top) * inv_e - 0.5f)));
					const int dy1 = std::min(y_bottom, static_cast<int>(std::ceil(horizon_y + (camera_z - prev_top_h) * inv_e - 0.5f)));

					if (dy0 < dy1) {
						if (cell.has_extrude && cell.upper_opaque && cell.extrude_top >= cell_h && cell_h > prev_top_h) {
							const int m0 = std::max(dy0, static_cast<int>(std::ceil(horizon_y + (camera_z - cell_h) * inv_e - 0.5f)));
							if (m0 < dy1) {
								if (cell.side_opaque) {
									draw_vertical_raw(x, m0, dy1, entry_dist, cell_h, wall_x, entry_side,
										cell.side_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.side_stride, true, 1.0f);
								}
								else {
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
						}
						else if (cell.has_extrude && cell.upper_opaque) {
							draw_vertical_raw(x, dy0, dy1, entry_dist, cell.extrude_top, wall_x, entry_side,
								cell.upper_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.upper_stride, true, 1.0f);
							y_bottom = std::min(y_bottom, dy0);
							PushColumnSpan(x, entry_dist, y_top, y_bottom);
						}
						else if (cell.side_opaque) {
							draw_vertical_raw(x, dy0, dy1, entry_dist, cell_h, wall_x, entry_side,
								cell.side_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.side_stride, true, 1.0f);
							y_bottom = std::min(y_bottom, dy0);
							PushColumnSpan(x, entry_dist, y_top, y_bottom);
						}
						else {
							queue_trans_vert(x, dy0, dy1, entry_dist, cell_h, wall_x, entry_side,
								cell.side_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.side_stride, true, 1.0f);
						}
					}
				}

				// Hanging wall overlay (ladders, stairs, windows, paintings, torches, signs)
				if (cell.has_wall_hang && cell.upper_px && solid_top > prev_top_h) {
					const uint8_t hit_face = GetHitFaceMask(entry_side, ray_dir_x, ray_dir_y);
					if (cell.wall_hang_faces & hit_face) {
						const float hang_bot = (cell.wall_hang_z_rel ? prev_top_h : 0.0f) + cell.wall_hang_z;
						const float hang_top = hang_bot + cell.wall_hang_h;
						const int hy0 = std::max(y_top, static_cast<int>(std::ceil(horizon_y + (camera_z - hang_top) * inv_e - 0.5f)));
						const int hy1 = std::min(y_bot_before_wall, static_cast<int>(std::ceil(horizon_y + (camera_z - hang_bot) * inv_e - 0.5f)));
						if (hy0 < hy1) {
							draw_vertical_raw(x, hy0, hy1, entry_dist, hang_top, wall_x, entry_side,
								cell.upper_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.upper_stride,
								cell.wall_hang_repeat, cell.wall_hang_h);
						}
					}
				}

				// Transparent / cutout extruded side face (does NOT block y_bottom)
				if (has_trans_extrude && cell.upper_px && cell.extrude_top > cell_h) {
					const int ey0 = std::max(y_top, static_cast<int>(std::ceil(horizon_y + (camera_z - cell.extrude_top) * inv_e - 0.5f)));
					const int ey1 = std::min(y_bottom, static_cast<int>(std::ceil(horizon_y + (camera_z - cell_h) * inv_e - 0.5f)));
					queue_trans_vert(x, ey0, ey1, entry_dist, cell.extrude_top, wall_x, entry_side,
						cell.upper_px, 0, 0, TILE_SIZE, TILE_SIZE, cell.upper_stride, true, 1.0f);
				}
			}

			// Horizontal top / floor surface (exact pixel-center rounding)
			if (camera_z > solid_top && exit_dist > 0.001f && y_top < y_bottom) {
				const int sy0 = std::max(y_top, static_cast<int>(std::ceil(horizon_y + ((camera_z - solid_top) * focal) / exit_dist - 0.5f)));
				int sy1 = y_bottom;
				if (!first_step && entry_dist > 0.001f) {
					sy1 = std::min(y_bottom, static_cast<int>(std::ceil(horizon_y + ((camera_z - solid_top) * focal) / entry_dist - 0.5f)));
				}
				if (sy0 < sy1) {
					if (cell.has_extrude && cell.upper_opaque) {
						draw_horizontal_raw(x, sy0, sy1, solid_top, ray_dir_x, ray_dir_y, map_x, map_y, cell.upper_px, cell.upper_stride);
					}
					else {
						draw_horizontal_raw(x, sy0, sy1, solid_top, ray_dir_x, ray_dir_y, map_x, map_y, cell.lower_px, cell.lower_stride);
					}

					// Flat upper-layer decal on the floor (rugs, grates, cracks, bones)
					if (cell.has_floor_flat && cell.upper_px) {
						const float fz = (cell.floor_flat_z_rel ? cell_h : 0.0f) + cell.floor_flat_z;
						if (std::fabs(fz - solid_top) < 1e-4f) {
							draw_horizontal_raw(x, sy0, sy1, fz, ray_dir_x, ray_dir_y, map_x, map_y, cell.upper_px, cell.upper_stride);
						}
						else if (camera_z > fz) {
							const int fy0 = std::max(y_top, static_cast<int>(std::ceil(horizon_y + ((camera_z - fz) * focal) / exit_dist - 0.5f)));
							int fy1 = y_bottom;
							if (!first_step && entry_dist > 0.001f) {
								fy1 = std::min(y_bottom, static_cast<int>(std::ceil(horizon_y + ((camera_z - fz) * focal) / entry_dist - 0.5f)));
							}
							const float fdepth = (entry_dist + exit_dist) * 0.5f;
							queue_trans_horiz(x, fy0, fy1, fdepth, fz, ray_dir_x, ray_dir_y, map_x, map_y, cell.upper_px, cell.upper_stride);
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
				const int ty0 = std::max(y_top, static_cast<int>(std::ceil(horizon_y + ((camera_z - cell.extrude_top) * focal) / exit_dist - 0.5f)));
				int ty1 = y_bottom;
				if (!first_step && entry_dist > 0.001f) {
					ty1 = std::min(y_bottom, static_cast<int>(std::ceil(horizon_y + ((camera_z - cell.extrude_top) * focal) / entry_dist - 0.5f)));
				}
				const float tdepth = (entry_dist + exit_dist) * 0.5f;
				queue_trans_horiz(x, ty0, ty1, tdepth, cell.extrude_top, ray_dir_x, ray_dir_y, map_x, map_y, cell.upper_px, cell.upper_stride);
			}

			// Overhead ceiling plane
			if (cell.has_ceiling && exit_dist > 0.001f && y_top < y_bottom && camera_z < cell.ceil_z) {
				int cy0 = y_top;
				if (!first_step && entry_dist > 0.001f) {
					cy0 = std::max(y_top, static_cast<int>(std::ceil(horizon_y + ((camera_z - cell.ceil_z) * focal) / entry_dist - 0.5f)));
				}
				const int cy1 = std::min(y_bottom, static_cast<int>(std::ceil(horizon_y + ((camera_z - cell.ceil_z) * focal) / exit_dist - 0.5f)));
				if (cy0 < cy1) {
					if (cell.upper_opaque) {
						draw_horizontal_raw(x, cy0, cy1, cell.ceil_z, ray_dir_x, ray_dir_y, map_x, map_y, cell.upper_px, cell.upper_stride);
						if (cy1 > y_top) {
							y_top = cy1;
							PushColumnSpan(x, exit_dist, y_top, y_bottom);
						}
					}
					else {
						const float cdepth = (entry_dist + exit_dist) * 0.5f;
						queue_trans_horiz(x, cy0, cy1, cdepth, cell.ceil_z, ray_dir_x, ray_dir_y, map_x, map_y, cell.upper_px, cell.upper_stride);
					}
				}
			}

			if (stop_after_wall_event) {
				break;
			}

			if (exit_dist >= max_dist) {
				if (fog_enabled && y_top < y_bottom) {
					const int fy0 = std::max(y_top, horizon_floor_y);
					for (int y = fy0; y < y_bottom; ++y) {
						dst_pixels[y * dst_stride + x] = fog_px;
					}
				}
				break;
			}

			prev_top_h = solid_top;
			entry_dist = exit_dist;
			entry_side = next_side;
			map_x = next_map_x;
			map_y = next_map_y;
			first_step = false;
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
	const int cam_dir = AngleToDirection(cam_angle);

	const int rs = Bitmap::pixel_format.r.shift;
	const int gs = Bitmap::pixel_format.g.shift;
	const int bs = Bitmap::pixel_format.b.shift;
	const int as = Bitmap::pixel_format.a.shift;
	const uint32_t alpha_mask = 0xFFu << as;
	const float* inv_d_arr = inv_denom_table.data();

	const uint32_t shade_256 = side_shade_256;
	const float fog_inv = (fog_end > fog_start) ? (1.0f / (fog_end - fog_start)) : 1e6f;
	const uint32_t fog_r = fog_color.red;
	const uint32_t fog_g = fog_color.green;
	const uint32_t fog_b = fog_color.blue;

	auto draw_trans_col = [&](const TransColDraw& td) {
		int clip_y0 = floor_clip_top;
		int clip_y1 = screen_h;
		if (!skip_col_clip) {
			QueryColumnClip(td.x, td.depth, screen_h, floor_clip_top, clip_y0, clip_y1);
		}
		const int y0 = std::max(td.y0, clip_y0);
		const int y1 = std::min(td.y1, clip_y1);
		if (y0 >= y1 || !td.tex_px) return;

		if (td.is_horiz) {
			const float dz_focal = (camera_z - td.z_ref) * focal;
			const float rdx_t = td.rdx * kTileSizeF;
			const float rdy_t = td.rdy * kTileSizeF;
			const float base_x = (cam_x - static_cast<float>(td.map_x)) * kTileSizeF;
			const float base_y = (cam_y - static_cast<float>(td.map_y)) * kTileSizeF;
			for (int y = y0; y < y1; ++y) {
				const float id = inv_d_arr[y];
				if (id == 0.0f) continue;
				const float row_dist = dz_focal * id;
				if (row_dist <= 0.0f || row_dist > max_ray_dist) continue;
				const int tx = Utils::Clamp(static_cast<int>(base_x + row_dist * rdx_t), 0, TILE_SIZE - 1);
				const int ty = Utils::Clamp(static_cast<int>(base_y + row_dist * rdy_t), 0, TILE_SIZE - 1);
				uint32_t px = td.tex_px[ty * td.tex_stride + tx];
				const uint32_t a = px & alpha_mask;
				if (a == 0u) continue;
				const uint32_t fog_t = ComputeFogFactor(row_dist, fog_enabled, fog_start, fog_inv);
				if (fog_t != 0u) {
					px = (a == alpha_mask)
						? BlendFogOpaqueFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as)
						: BlendFogPremulFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
				}
				if (a == alpha_mask) dst_pixels[y * dst_stride + td.x] = px;
				else {
					uint32_t& dst = dst_pixels[y * dst_stride + td.x];
					dst = BlendPremulFast(dst, px, rs, gs, bs, as);
				}
			}
		}
		else {
			const int tex_x = td.tex_src_x + Utils::Clamp(static_cast<int>(td.wall_x * static_cast<float>(td.tex_w)), 0, td.tex_w - 1);
			const float inv_focal = td.depth * inv_focal_val;
			float v = td.z_ref - (camera_z - (static_cast<float>(y0) + 0.5f - horizon_y) * inv_focal);
			const bool shade = (td.side == 1 && shade_256 < 256u);
			const uint32_t fog_t = ComputeFogFactor(td.depth, fog_enabled, fog_start, fog_inv);
			const float inv_wh = (td.world_h > 1e-4f) ? (static_cast<float>(td.tex_h) / td.world_h) : static_cast<float>(td.tex_h);
			const int th = td.tex_h;
			const bool th_pow2 = IsPow2(th);
			const int th_mask = th - 1;
			const float th_f = static_cast<float>(th);

			for (int y = y0; y < y1; ++y) {
				int tex_y;
				if (!td.repeat) {
					tex_y = static_cast<int>(v * inv_wh);
					v += inv_focal;
					if (tex_y < 0 || tex_y >= th) continue;
				}
				else {
					tex_y = WrapInt(SafeFloor(v * th_f), th, th_pow2, th_mask);
					v += inv_focal;
				}
				uint32_t px = td.tex_px[(td.tex_src_y + tex_y) * td.tex_stride + tex_x];
				const uint32_t a = px & alpha_mask;
				if (a == 0u) continue;
				if (shade && fog_t < 256u) px = ShadePixelFast(px, shade_256, rs, gs, bs, as);
				if (fog_t != 0u) {
					px = (a == alpha_mask)
						? BlendFogOpaqueFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as)
						: BlendFogPremulFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
				}
				uint32_t& dst = dst_pixels[y * dst_stride + td.x];
				dst = (a == alpha_mask) ? px : BlendPremulFast(dst, px, rs, gs, bs, as);
			}
		}
		};

	billboard_entries.clear();
	for (auto& bb : billboards) {
		billboard_entries.push_back(std::move(bb));
	}
	billboards.clear();

	// Emit upper-layer tile billboards: all of them on fast flat pass, or shifted ones missed by DDA
	const auto& pending_upper = skip_col_clip ? all_upper_bb_cells : shifted_upper_cells;
	for (const auto& sc : pending_upper) {
		const int cidx = sc.ry * map_w + sc.rx;
		if (upper_visited[cidx] == visit_stamp) continue;
		upper_visited[cidx] = visit_stamp;
		EmitUpperTileBillboards(scene, sc.rx, sc.ry, sc.upper_idx);
		for (auto& b : billboards) {
			billboard_entries.push_back(std::move(b));
		}
		billboards.clear();
	}

	// Emit multi-tile composite billboards
	for (const auto& inst : composite_instances) {
		const CompositeRule& rule = composite_rules[inst.rule_idx];
		BitmapRef tex = GetCompositeTexture(inst.rule_idx);
		if (!tex || tex->bpp() != 4) continue;
		const CellData* anchor_cell = GetCell(inst.anchor_x, inst.anchor_y);
		const float base_z = (rule.z_relative && anchor_cell) ? anchor_cell->floor_h : 0.0f;
		const float ch = rule.has_height ? rule.height : ComputeSpriteHeight(tex->GetHeight(), event_height);
		Billboard bb;
		bb.world_x = inst.world_x;
		bb.world_y = inst.world_y;
		bb.z_offset = base_z + rule.z;
		bb.height_scale = ch;
		bb.min_depth = 0.1f;
		bb.depth_bias = rule.depth_bias;
		bb.src_w = tex->GetWidth();
		bb.src_h = tex->GetHeight();
		bb.texture = std::move(tex);
		bb.square_tile = false;
		bb.is_tile = true;
		billboard_entries.push_back(std::move(bb));
	}

	// Emit hero billboard in third-person mode
	if (third_person && camera_mode == CameraMode::FollowPlayer) {
		auto& player = *Main_Data::game_player;
		float hero_z = 0.0f;
		if (const CellData* hc = GetCell(player.GetX(), player.GetY())) hero_z = hc->floor_h;

		ResolvedSprite rs_hero;
		bool got_hero = false;
		bool hide_hero = false;
		float hero_wx = player_x;
		float hero_wy = player_y;
		float hero_h_scale = hero_height;
		float hero_off_x = 0.0f;
		float hero_off_y = 0.0f;
		float hero_bias = kThirdPersonHeroDepthBias;
		bool hero_sq = false;

		if (has_hero_override) {
			if (!hero_override.visible) {
				hide_hero = true;
			}
			else {
				got_hero = ResolveSpriteOverride(hero_override, player.GetFacing(), player.GetAnimFrame(), frames, rs_hero);
				if (got_hero) {
					hero_wx = (hero_override.has_world_pos ? hero_override.world_x : player_x) + hero_override.shift_x;
					hero_wy = (hero_override.has_world_pos ? hero_override.world_y : player_y) + hero_override.shift_y;
					hero_z = (hero_override.z_relative ? hero_z : 0.0f) + hero_override.z;
					hero_h_scale = hero_override.has_world_height
						? hero_override.world_height
						: ComputeSpriteHeight(rs_hero.src_h, hero_height);
					hero_off_x = hero_override.off_x;
					hero_off_y = hero_override.off_y;
					hero_bias = hero_override.depth_bias != 0.0f ? hero_override.depth_bias : kThirdPersonHeroDepthBias;
					hero_sq = hero_override.square_tile;
				}
			}
		}

		if (!hide_hero && !got_hero) {
			BitmapRef hero_tex;
			if (player.IsAboard()) {
				if (auto* vehicle = player.GetVehicle()) {
					const int vid = vehicle->GetVehicleType();
					const int char_id = (vid == Game_Vehicle::Boat) ? Game_Character::CharBoat
						: (vid == Game_Vehicle::Ship) ? Game_Character::CharShip
						: Game_Character::CharAirship;
					hero_tex = scene.GetEventSprite(char_id, cam_dir, false);
					if (vehicle->IsFlying()) hero_z += (static_cast<float>(vehicle->GetAltitude()) * kFlightElevationMult) / kTileSizeF;
				}
			}
			else {
				hero_tex = scene.GetEventSprite(Game_Character::CharPlayer, cam_dir, false);
				hero_z += (static_cast<float>(player.GetJumpHeight()) * kJumpHeightScale) / kTileSizeF;
			}
			if (hero_tex && hero_tex->bpp() == 4) {
				rs_hero.src_w = hero_tex->GetWidth();
				rs_hero.src_h = hero_tex->GetHeight();
				rs_hero.texture = std::move(hero_tex);
				hero_h_scale = ComputeSpriteHeight(rs_hero.src_h, hero_height);
				got_hero = true;
			}
		}

		if (!hide_hero && got_hero) {
			Billboard bb;
			bb.world_x = loop_h ? WrapCoord(hero_wx, map_w) : hero_wx;
			bb.world_y = loop_v ? WrapCoord(hero_wy, map_h) : hero_wy;
			bb.z_offset = hero_z;
			bb.height_scale = hero_h_scale;
			bb.min_depth = kThirdPersonMinHeroDepth;
			bb.depth_bias = hero_bias;
			bb.screen_off_x = hero_off_x;
			bb.screen_off_y = hero_off_y;
			bb.src_x = rs_hero.src_x;
			bb.src_y = rs_hero.src_y;
			bb.src_w = rs_hero.src_w;
			bb.src_h = rs_hero.src_h;
			bb.texture = std::move(rs_hero.texture);
			bb.square_tile = hero_sq;
			billboard_entries.push_back(std::move(bb));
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
		if (loop_h) ex = WrapCoord(ex, map_w);
		if (loop_v) ey = WrapCoord(ey, map_h);
		float base_z = 0.0f;
		if (const CellData* ec = GetCell(ev.GetX(), ev.GetY())) base_z = ec->floor_h;
		float ez = base_z + (static_cast<float>(ev.GetJumpHeight()) * kJumpHeightScale) / kTileSizeF;

		const SpriteOverride* ov = FindEventSpriteOverride(ev.GetId());
		if (ov) {
			if (!ov->visible) continue;
			ResolvedSprite rs_ev;
			if (!ResolveSpriteOverride(*ov, ev.GetFacing(), ev.GetAnimFrame(), frames, rs_ev)) continue;
			float wx = (ov->has_world_pos ? ov->world_x : ex) + ov->shift_x;
			float wy = (ov->has_world_pos ? ov->world_y : ey) + ov->shift_y;
			if (loop_h) wx = WrapCoord(wx, map_w);
			if (loop_v) wy = WrapCoord(wy, map_h);
			Billboard bb;
			bb.world_x = wx;
			bb.world_y = wy;
			bb.z_offset = (ov->z_relative ? ez : 0.0f) + ov->z;
			bb.height_scale = ov->has_world_height
				? ov->world_height
				: ComputeSpriteHeight(rs_ev.src_h, event_height);
			bb.min_depth = 0.1f;
			bb.depth_bias = ov->depth_bias;
			bb.screen_off_x = ov->off_x;
			bb.screen_off_y = ov->off_y;
			bb.src_x = rs_ev.src_x;
			bb.src_y = rs_ev.src_y;
			bb.src_w = rs_ev.src_w;
			bb.src_h = rs_ev.src_h;
			bb.texture = std::move(rs_ev.texture);
			bb.square_tile = ov->square_tile;
			bb.is_tile = false;
			billboard_entries.push_back(std::move(bb));
		}
		else {
			BitmapRef tex = scene.GetEventSprite(ev.GetId(), cam_dir, false);
			if (!tex || tex->bpp() != 4) continue;
			const bool is_tile = ev.HasTileSprite();
			Billboard bb;
			bb.world_x = ex;
			bb.world_y = ey;
			bb.z_offset = ez;
			bb.height_scale = ComputeSpriteHeight(tex->GetHeight(), event_height);
			bb.min_depth = 0.1f;
			bb.src_w = tex->GetWidth();
			bb.src_h = tex->GetHeight();
			bb.texture = std::move(tex);
			bb.square_tile = is_tile;
			bb.is_tile = is_tile;
			billboard_entries.push_back(std::move(bb));
		}
	}

	// Emit unbound / free custom sprites (Mode 7 add_sprite with world coordinates)
	for (const auto& [tag, ov] : sprite_overrides) {
		if (ov.event_id >= 0 || !ov.has_world_pos || !ov.visible) continue;
		ResolvedSprite rs_sp;
		if (!ResolveSpriteOverride(ov, 0, 0, frames, rs_sp)) continue;
		float wx = ov.world_x + ov.shift_x;
		float wy = ov.world_y + ov.shift_y;
		if (loop_h) wx = WrapCoord(wx, map_w);
		if (loop_v) wy = WrapCoord(wy, map_h);
		float base_z = 0.0f;
		if (ov.z_relative) {
			if (const CellData* c = GetCell(SafeFloor(wx), SafeFloor(wy))) base_z = c->floor_h;
		}
		Billboard bb;
		bb.world_x = wx;
		bb.world_y = wy;
		bb.z_offset = base_z + ov.z;
		bb.height_scale = ov.has_world_height
			? ov.world_height
			: ComputeSpriteHeight(rs_sp.src_h, event_height);
		bb.min_depth = 0.1f;
		bb.depth_bias = ov.depth_bias;
		bb.screen_off_x = ov.off_x;
		bb.screen_off_y = ov.off_y;
		bb.src_x = rs_sp.src_x;
		bb.src_y = rs_sp.src_y;
		bb.src_w = rs_sp.src_w;
		bb.src_h = rs_sp.src_h;
		bb.texture = std::move(rs_sp.texture);
		bb.square_tile = ov.square_tile;
		billboard_entries.push_back(std::move(bb));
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
		float vx = static_cast<float>(vehicle->GetSpriteX()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		float vy = static_cast<float>(vehicle->GetSpriteY()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		if (loop_h) vx = WrapCoord(vx, map_w);
		if (loop_v) vy = WrapCoord(vy, map_h);
		float vz = 0.0f;
		if (const CellData* vc = GetCell(vehicle->GetX(), vehicle->GetY())) vz = vc->floor_h;
		if (vehicle->IsFlying()) vz += (static_cast<float>(vehicle->GetAltitude()) * kFlightElevationMult) / kTileSizeF;
		Billboard bb;
		bb.world_x = vx;
		bb.world_y = vy;
		bb.z_offset = vz;
		bb.height_scale = ComputeSpriteHeight(tex->GetHeight(), event_height);
		bb.min_depth = 0.1f;
		bb.src_w = tex->GetWidth();
		bb.src_h = tex->GetHeight();
		bb.texture = std::move(tex);
		billboard_entries.push_back(std::move(bb));
	}

	const float inv_screen_w = 1.0f / static_cast<float>(std::max(1, screen_w));
	const float max_bound = max_ray_dist * (plane_len + 0.5f);
	const float cull_dist_limit = fog_enabled ? std::min(max_ray_dist, fog_end) : max_ray_dist;

	draw_entries.clear();
	for (const auto& e : billboard_entries) {
		const float eff_x = e.world_x + global_obj_off_x;
		const float eff_y = e.world_y + global_obj_off_y;
		const float base_sx = ShortestLinearDelta(cam_x, eff_x, loop_h, map_w);
		const float base_sy = ShortestLinearDelta(cam_y, eff_y, loop_v, map_h);
		const float raw_aspect = static_cast<float>(e.src_w) / static_cast<float>(std::max(1, e.src_h));
		const float eff_aspect = (e.square_tile ? 1.0f : raw_aspect) * (e.is_tile ? 1.0f : sprite_scale_x);
		const float eff_h = e.height_scale * (e.is_tile ? 1.0f : sprite_scale_y);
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
		const float sprite_hf = wall_h * bb.height_scale * (bb.is_tile ? 1.0f : sprite_scale_y);
		const float sprite_wf = sprite_hf * (bb.square_tile ? 1.0f : raw_aspect) * (bb.is_tile ? 1.0f : sprite_scale_x);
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

		const uint32_t fog_t = ComputeFogFactor(transform_y, fog_enabled, fog_start, fog_inv);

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
			int64_t tex_y_fp = (y0 == draw_y0) ? tex_y_start_fp : (static_cast<int64_t>(y0 - raw_y0) * tex_y_step);

			for (int y = y0; y < y1; ++y, tex_y_fp += tex_y_step) {
				const int tex_y = bb.src_y + std::min(src_h - 1, std::max(0, static_cast<int>(tex_y_fp >> 16)));
				uint32_t px = tex_pixels[tex_y * tex_stride + tex_x];
				const uint32_t a = px & alpha_mask;
				if (a == 0u) continue;
				if (fog_t != 0u) {
					px = (a == alpha_mask)
						? BlendFogOpaqueFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as)
						: BlendFogPremulFast(px, fog_r, fog_g, fog_b, fog_t, rs, gs, bs, as);
				}
				if (a == alpha_mask) {
					dst_pixels[y * dst_stride + stripe] = px;
				}
				else {
					uint32_t& dst = dst_pixels[y * dst_stride + stripe];
					dst = BlendPremulFast(dst, px, rs, gs, bs, as);
				}
			}
		}
	}

	while (td_idx < td_count) {
		draw_trans_col(trans_draws[td_idx++]);
	}
}
