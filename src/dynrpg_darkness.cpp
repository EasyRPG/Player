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

// Headers
#include "dynrpg_darkness.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>

#include "async_handler.h"
#include "bitmap.h"
#include "cache.h"
#include "drawable.h"
#include "drawable_mgr.h"
#include "game_battle.h"
#include "game_map.h"
#include "game_pictures.h"
#include "game_player.h"
#include "game_strings.h"
#include "game_switches.h"
#include "game_system.h"
#include "game_variables.h"
#include "main_data.h"
#include "player.h"
#include "sprite_picture.h"
#include "utils.h"

namespace {

struct Light {
	bool enabled = true;
	int fixed = 0;
	int x = 0;
	int y = 0;
	int width = 0;
	int height = 0;
	int opacity = 255;
	int texture_opacity = 255;
	int flicker_amp = 0;
	int flicker_speed = 4;
	std::string mask_name;
	std::string texture_name;
	int tint_r = 255;
	int tint_g = 255;
	int tint_b = 255;
};

struct DarknessConfig {
	bool enabled = true;
	bool require_pic = true;
	int pic_id = 50;
	int layer = 7;

	int var_offset_x = 0;
	int var_offset_y = 16;

	int player_var_x = 41;
	int player_var_y = 42;

	bool ambient_zone_enabled = true;
	int ambient_zone_x = 66;
	int ambient_zone_y = 22;
	int ambient_zone_scale = 4;
	int ambient_min_alpha = 64;
	int ambient_max_alpha = 255;
	int ambient_auto_red_tint = 1;
	int ambient_auto_green_tint = 0;
	int ambient_auto_blue_tint = 0;

	int ambient_alpha = 255;
	bool use_solid_color = false;
	Color ambient_color = Color(0, 0, 0, 255);

	bool custom_tone = false;
	Tone ambient_tone = Tone(128, 128, 128, 128);

	std::string black_texture = "black";
	std::string default_light_texture = "lightB";

	bool clear_on_map_change = false;
};

class DarknessOverlay final : public Drawable {
public:
	DarknessOverlay();
	~DarknessOverlay() override = default;

	void Update();
	void Draw(Bitmap& dst) override;
	void ClearLights(bool only_fixed = false);

	void RequestBlackTexture(std::string_view name);
	void RequestLightTexture(std::string_view name);
	BitmapRef GetLightBitmap(const std::string& name);
	BitmapRef GetTintedLightBitmap(const std::string& name, int r, int g, int b);

	DarknessConfig cfg;
	std::map<std::string, Light> lights;

private:
	Rect CalcLightRect(const Light& l, int bmp_w, int bmp_h, int cam_x, int cam_y, int frames) const;
	void CutLight8Bit(const Bitmap& src_bmp, int dst_x, int dst_y, int clip_left, int clip_top, int wi, int hi, int draw_w, int draw_h, int opacity);

	BitmapRef black_src_bmp;
	std::unordered_map<std::string, BitmapRef> light_cache;
	std::unordered_map<std::string, FileRequestBinding> request_ids;
	FileRequestBinding black_request_id;

	BitmapRef black_bmp;
	BitmapRef toned_bmp;

	bool default_textures_requested = false;
	int last_map_id = 0;
};

std::unique_ptr<DarknessOverlay> overlay;
std::map<std::string_view, std::function<bool(dyn_arg_list)>> function_list;

DarknessOverlay::DarknessOverlay() :
	Drawable(Priority_PictureOld + 50, Drawable::Flags::Shared)
{
	DrawableMgr::Register(this);
}

void DarknessOverlay::ClearLights(bool only_fixed) {
	if (!only_fixed) {
		lights.clear();
		return;
	}
	for (auto it = lights.begin(); it != lights.end(); ) {
		if (it->second.fixed != 0) {
			it = lights.erase(it);
		} else {
			++it;
		}
	}
}

void DarknessOverlay::RequestBlackTexture(std::string_view name) {
	cfg.black_texture = ToString(name);
	black_src_bmp.reset();

	if (cfg.black_texture.empty()) {
		cfg.use_solid_color = true;
		return;
	}

	FileRequestAsync* req = AsyncHandler::RequestFile("Picture", cfg.black_texture);
	req->SetGraphicFile(true);
	black_request_id = req->Bind([this](FileRequestResult* result) {
		black_src_bmp = Cache::Picture(result->file, true);
	});
	req->Start();
}

void DarknessOverlay::RequestLightTexture(std::string_view name) {
	if (name.empty() || Utils::StrICmp(name, "none") == 0) {
		return;
	}

	std::string key = ToString(name);
	if (light_cache.count(key)) {
		return;
	}

	FileRequestAsync* req = AsyncHandler::RequestFile("Picture", key);
	req->SetGraphicFile(true);
	request_ids[key] = req->Bind([this, key](FileRequestResult* result) {
		light_cache[key] = Cache::Picture(result->file, true);
	});
	req->Start();
}

BitmapRef DarknessOverlay::GetLightBitmap(const std::string& name) {
	const std::string& target = name.empty() ? cfg.default_light_texture : name;
	if (target.empty() || Utils::StrICmp(target, "none") == 0) {
		return nullptr;
	}

	auto it = light_cache.find(target);
	if (it != light_cache.end()) {
		return it->second;
	}

	RequestLightTexture(target);
	it = light_cache.find(target);
	return (it != light_cache.end()) ? it->second : nullptr;
}

BitmapRef DarknessOverlay::GetTintedLightBitmap(const std::string& name, int r, int g, int b) {
	BitmapRef base_bmp = GetLightBitmap(name);
	if (!base_bmp) {
		return nullptr;
	}

	if (r == 255 && g == 255 && b == 255) {
		return base_bmp;
	}

	Tone tint_tone(
		Utils::Clamp(r * 128 / 255, 0, 128),
		Utils::Clamp(g * 128 / 255, 0, 128),
		Utils::Clamp(b * 128 / 255, 0, 128),
		128
	);

	return Cache::SpriteEffect(base_bmp, base_bmp->GetRect(), false, false, tint_tone, Color(0, 0, 0, 0));
}

Rect DarknessOverlay::CalcLightRect(const Light& l, int bmp_w, int bmp_h, int cam_x, int cam_y, int frames) const {
	int draw_w = (l.width > 0) ? l.width : bmp_w;
	int draw_h = (l.height > 0) ? l.height : bmp_h;

	if (l.flicker_amp > 0) {
		float phase = static_cast<float>(frames) * (0.05f * std::max(1, l.flicker_speed));
		int delta = static_cast<int>(std::sin(phase) * l.flicker_amp);
		draw_w = std::max(1, draw_w + delta);
		draw_h = std::max(1, draw_h + delta);
	}

	int x = 0;
	int y = 0;

	if (l.fixed == 1) {
		x = l.x - cam_x;
		y = l.y - cam_y;
	} else if (l.fixed == 2) {
		x = l.x * TILE_SIZE + (TILE_SIZE / 2) - (draw_w / 2) - cam_x;
		y = l.y * TILE_SIZE + (TILE_SIZE / 2) - (draw_h / 2) - cam_y;
	} else {
		x = Main_Data::game_variables->Get(l.x) - (draw_w / 2) - cfg.var_offset_x;
		y = Main_Data::game_variables->Get(l.y) - (draw_h / 2) - cfg.var_offset_y;
	}

	return Rect(x, y, draw_w, draw_h);
}

void DarknessOverlay::CutLight8Bit(const Bitmap& src_bmp, int dst_x, int dst_y, int clip_left, int clip_top, int wi, int hi, int draw_w, int draw_h, int opacity) {
	const int light_w = src_bmp.GetWidth();
	const int light_h = src_bmp.GetHeight();
	const Color corner = src_bmp.GetColorAt(0, 0);

	uint32_t* dst_pixels = reinterpret_cast<uint32_t*>(black_bmp->pixels());
	const uint32_t* src_pixels = reinterpret_cast<const uint32_t*>(src_bmp.pixels());
	const int dst_stride = black_bmp->pitch() / sizeof(uint32_t);
	const int src_stride = src_bmp.pitch() / sizeof(uint32_t);

	for (int row = 0; row < hi; ++row) {
		const int sy = ((clip_top + row) * light_h) / draw_h;
		uint32_t* drow = dst_pixels + (dst_y + row) * dst_stride + dst_x;
		const uint32_t* srow = src_pixels + sy * src_stride;

		for (int col = 0; col < wi; ++col) {
			const int sx = ((clip_left + col) * light_w) / draw_w;
			uint8_t r, g, b, a;
			Bitmap::pixel_format.uint32_to_rgba(srow[sx], r, g, b, a);

			if (a < 255) {
				int cut = (255 - a) * opacity / 255;
				if (cut >= 255) {
					drow[col] = 0;
				} else if (cut > 0) {
					uint8_t dr, dg, db, da;
					Bitmap::pixel_format.uint32_to_rgba(drow[col], dr, dg, db, da);
					int factor = 255 - cut;
					drow[col] = Bitmap::pixel_format.rgba_to_uint32_t(dr * factor / 255, dg * factor / 255, db * factor / 255, da * factor / 255);
				}
			} else if (r != corner.red || g != corner.green || b != corner.blue) {
				drow[col] = srow[sx];
			}
		}
	}
}

void DarknessOverlay::Update() {
	int cur_map = Game_Map::GetMapId();
	if (last_map_id != 0 && cur_map != last_map_id && cfg.clear_on_map_change) {
		ClearLights(true);
	}
	last_map_id = cur_map;

	if (!cfg.enabled) {
		return;
	}

	if (cfg.require_pic) {
		const Game_Pictures::Picture* pic = Main_Data::game_pictures->GetPicturePtr(cfg.pic_id);
		if (!pic || !pic->Exists() || !pic->sprite) {
			return;
		}
		SetZ(pic->sprite->GetZ() + 1);
	} else {
		Drawable::Z_t z = Drawable::GetPriorityForMapLayer(cfg.layer);
		if (Game_Battle::IsBattleRunning()) {
			z = Drawable::GetPriorityForBattleLayer(cfg.layer);
		}
		SetZ(z > 0 ? z : Priority_PictureNew);
	}

	if (!default_textures_requested) {
		default_textures_requested = true;
		if (!cfg.use_solid_color && !cfg.black_texture.empty()) {
			RequestBlackTexture(cfg.black_texture);
		}
		RequestLightTexture(cfg.default_light_texture);
	}
}

void DarknessOverlay::Draw(Bitmap& dst) {
	if (!cfg.enabled) {
		return;
	}

	if (cfg.require_pic) {
		const Game_Pictures::Picture* pic = Main_Data::game_pictures->GetPicturePtr(cfg.pic_id);
		if (!pic || !pic->Exists() || !pic->sprite) {
			return;
		}
		if (Game_Battle::IsBattleRunning() ? !pic->IsOnBattle() : !pic->IsOnMap()) {
			return;
		}
	}

	const int w = dst.GetWidth();
	const int h = dst.GetHeight();
	if (w <= 0 || h <= 0) {
		return;
	}

	if (!black_bmp || black_bmp->GetWidth() != w || black_bmp->GetHeight() != h) {
		black_bmp = Bitmap::Create(w, h, true);
		toned_bmp = Bitmap::Create(w, h, true);
	}

	const int cam_x = Game_Map::GetDisplayX() / TILE_SIZE;
	const int cam_y = Game_Map::GetDisplayY() / TILE_SIZE;
	const int frames = Main_Data::game_system ? Main_Data::game_system->GetFrameCounter() : 0;

	int final_alpha = cfg.ambient_alpha;
	Tone auto_tone;

	if (cfg.ambient_zone_enabled) {
		int px = (cfg.player_var_x > 0) ? Main_Data::game_variables->Get(cfg.player_var_x) : Main_Data::game_player->GetX();
		int py = (cfg.player_var_y > 0) ? Main_Data::game_variables->Get(cfg.player_var_y) : Main_Data::game_player->GetY();

		int dx = px - cfg.ambient_zone_x;
		int dy = py - cfg.ambient_zone_y;
		int xval = (dx * dx + dy * dy) * cfg.ambient_zone_scale;
		int zone_alpha = Utils::Clamp(xval, cfg.ambient_min_alpha, cfg.ambient_max_alpha);
		final_alpha = (zone_alpha * cfg.ambient_alpha) / 255;

		if (cfg.ambient_auto_red_tint > 0 || cfg.ambient_auto_green_tint > 0 || cfg.ambient_auto_blue_tint > 0) {
			float proximity = 0.0f;
			if (cfg.ambient_max_alpha > cfg.ambient_min_alpha) {
				proximity = static_cast<float>(cfg.ambient_max_alpha - zone_alpha) / static_cast<float>(cfg.ambient_max_alpha - cfg.ambient_min_alpha);
			} else {
				proximity = 1.0f;
			}

			auto calc_channel_tone = [proximity](int tint_setting) -> int {
				if (tint_setting <= 0) {
					return 128;
				}
				float weight = 1.0f;
				if (tint_setting > 1 && tint_setting <= 100) {
					weight = static_cast<float>(tint_setting) / 100.0f;
				} else if (tint_setting > 100) {
					weight = static_cast<float>(std::min(255, tint_setting)) / 255.0f;
				}
				return Utils::Clamp(128 + static_cast<int>(std::round(proximity * weight * 127.0f)), 0, 255);
			};

			auto_tone = Tone(
				calc_channel_tone(cfg.ambient_auto_red_tint),
				calc_channel_tone(cfg.ambient_auto_green_tint),
				calc_channel_tone(cfg.ambient_auto_blue_tint),
				128
			);
		}
	}

	// Pass 1: Base darkness layer + cut-out alpha masks onto black_bmp
	if (final_alpha > 0) {
		if (!cfg.use_solid_color && black_src_bmp) {
			black_bmp->TiledBlit(0, 0, black_src_bmp->GetRect(), *black_src_bmp, black_bmp->GetRect(), Opacity::Opaque(), Bitmap::BlendMode::NormalWithoutAlpha);
		} else {
			black_bmp->Fill(cfg.ambient_color);
		}

		for (const auto& [tag, l] : lights) {
			if (!l.enabled || l.opacity <= 0) {
				continue;
			}

			if (Utils::StrICmp(l.mask_name, "none") == 0) {
				continue;
			}

			BitmapRef mask_bmp = GetLightBitmap(l.mask_name);
			if (!mask_bmp || mask_bmp->GetWidth() <= 0 || mask_bmp->GetHeight() <= 0) {
				continue;
			}

			Rect dst_rect = CalcLightRect(l, mask_bmp->GetWidth(), mask_bmp->GetHeight(), cam_x, cam_y, frames);
			if (dst_rect.width <= 0 || dst_rect.height <= 0) {
				continue;
			}

			if (mask_bmp->GetColorAt(0, 0).alpha > 0) {
				int clip_left = std::max(0, -dst_rect.x);
				int clip_top = std::max(0, -dst_rect.y);
				int dst_x = std::max(0, dst_rect.x);
				int dst_y = std::max(0, dst_rect.y);
				int dst_right = std::min(w, dst_rect.x + dst_rect.width);
				int dst_bottom = std::min(h, dst_rect.y + dst_rect.height);
				int wi = dst_right - dst_x;
				int hi = dst_bottom - dst_y;
				if (wi > 0 && hi > 0) {
					CutLight8Bit(*mask_bmp, dst_x, dst_y, clip_left, clip_top, wi, hi, dst_rect.width, dst_rect.height, l.opacity);
				}
			} else {
				black_bmp->StretchBlit(dst_rect, *mask_bmp, mask_bmp->GetRect(), Opacity(l.opacity), Bitmap::BlendMode::DstOut);
			}
		}

		bool has_custom_tone = cfg.custom_tone && cfg.ambient_tone != Tone();
		bool has_auto_tone = auto_tone != Tone();

		if (has_custom_tone || has_auto_tone) {
			const Bitmap* tone_src = black_bmp.get();
			if (has_custom_tone) {
				toned_bmp->Clear();
				toned_bmp->ToneBlit(0, 0, *tone_src, tone_src->GetRect(), cfg.ambient_tone, Opacity::Opaque());
				tone_src = toned_bmp.get();
			}
			if (has_auto_tone) {
				if (tone_src != toned_bmp.get()) {
					toned_bmp->Clear();
				}
				toned_bmp->ToneBlit(0, 0, *tone_src, tone_src->GetRect(), auto_tone, Opacity::Opaque());
			}
			dst.Blit(0, 0, *toned_bmp, toned_bmp->GetRect(), Opacity(final_alpha));
		} else {
			dst.Blit(0, 0, *black_bmp, black_bmp->GetRect(), Opacity(final_alpha));
		}
	}

	// Pass 2: Draw additive light textures/tints directly over the rendered scene & cut-out holes
	for (const auto& [tag, l] : lights) {
		if (!l.enabled || l.opacity <= 0) {
			continue;
		}

		bool has_overlay_tex = !l.texture_name.empty();
		bool has_tint = (l.tint_r != 255 || l.tint_g != 255 || l.tint_b != 255);
		if (!has_overlay_tex && !has_tint) {
			continue;
		}

		BitmapRef overlay_bmp = GetTintedLightBitmap(l.texture_name, l.tint_r, l.tint_g, l.tint_b);
		if (!overlay_bmp || overlay_bmp->GetWidth() <= 0 || overlay_bmp->GetHeight() <= 0) {
			continue;
		}

		Rect dst_rect = CalcLightRect(l, overlay_bmp->GetWidth(), overlay_bmp->GetHeight(), cam_x, cam_y, frames);
		if (dst_rect.width <= 0 || dst_rect.height <= 0) {
			continue;
		}

		dst.StretchBlit(dst_rect, *overlay_bmp, overlay_bmp->GetRect(), Opacity(l.texture_opacity), Bitmap::BlendMode::Additive);
	}
}

void RegisterFunctions() {
	if (!function_list.empty()) {
		return;
	}

	function_list["new_light"] = [](dyn_arg_list args) {
		bool okay = false;
		std::string tag;
		int x = 0;
		int y = 0;
		int fixed = 0;

		std::tie(tag, x, y, fixed) = DynRpg::ParseArgs<std::string, int, int, int>("new_light", args, &okay);
		if (!okay) {
			return true;
		}

		Light item;
		item.fixed = fixed;
		item.x = x;
		item.y = y;

		if (args.size() >= 6) {
			auto [w, h] = DynRpg::ParseArgs<int, int>("new_light", args.subspan(4), &okay);
			if (okay) {
				item.width = w;
				item.height = h;
			}
		}

		if (args.size() >= 7) {
			auto [mask] = DynRpg::ParseArgs<std::string>("new_light", args.subspan(6), &okay);
			if (okay) {
				item.mask_name = mask;
				overlay->RequestLightTexture(mask);
			}
		}

		overlay->lights[tag] = item;
		return true;
	};

	auto remove_light = [](dyn_arg_list args) {
		bool okay = false;
		auto [tag] = DynRpg::ParseArgs<std::string>("remove_light", args, &okay);
		if (okay) {
			overlay->lights.erase(tag);
		}
		return true;
	};
	function_list["remove_light"] = remove_light;
	function_list["darkness_remove_light"] = remove_light;

	auto clear_lights = [](dyn_arg_list args) {
		bool only_fixed = false;
		if (!args.empty()) {
			bool okay = false;
			auto [mode] = DynRpg::ParseArgs<int>("clear_lights", args, &okay);
			if (okay) {
				only_fixed = (mode != 0);
			}
		}
		overlay->ClearLights(only_fixed);
		return true;
	};
	function_list["clear_lights"] = clear_lights;
	function_list["darkness_clear_lights"] = clear_lights;

	function_list["darkness_enable_light"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [tag, enabled] = DynRpg::ParseArgs<std::string, int>("darkness_enable_light", args, &okay);
		if (okay) {
			auto it = overlay->lights.find(tag);
			if (it != overlay->lights.end()) {
				it->second.enabled = (enabled != 0);
			}
		}
		return true;
	};

	function_list["darkness_set_light_pos"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [tag, x, y] = DynRpg::ParseArgs<std::string, int, int>("darkness_set_light_pos", args, &okay);
		if (okay) {
			auto it = overlay->lights.find(tag);
			if (it != overlay->lights.end()) {
				it->second.x = x;
				it->second.y = y;
				if (args.size() >= 4) {
					auto [fixed] = DynRpg::ParseArgs<int>("darkness_set_light_pos", args.subspan(3), &okay);
					if (okay) {
						it->second.fixed = fixed;
					}
				}
			}
		}
		return true;
	};

	function_list["darkness_set_light_size"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [tag, w, h] = DynRpg::ParseArgs<std::string, int, int>("darkness_set_light_size", args, &okay);
		if (okay) {
			auto it = overlay->lights.find(tag);
			if (it != overlay->lights.end()) {
				it->second.width = w;
				it->second.height = h;
			}
		}
		return true;
	};

	function_list["darkness_set_light_opacity"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [tag, alpha] = DynRpg::ParseArgs<std::string, int>("darkness_set_light_opacity", args, &okay);
		if (okay) {
			auto it = overlay->lights.find(tag);
			if (it != overlay->lights.end()) {
				it->second.opacity = Utils::Clamp(alpha, 0, 255);
			}
		}
		return true;
	};

	function_list["darkness_set_light_mask"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [tag, filename] = DynRpg::ParseArgs<std::string, std::string>("darkness_set_light_mask", args, &okay);
		if (okay) {
			auto it = overlay->lights.find(tag);
			if (it != overlay->lights.end()) {
				it->second.mask_name = filename;
				overlay->RequestLightTexture(filename);
			}
		}
		return true;
	};

	function_list["darkness_set_light_texture"] = [](dyn_arg_list args) {
		bool okay = false;
		std::string tag, filename;
		int r = 255, g = 255, b = 255;

		std::tie(tag, filename) = DynRpg::ParseArgs<std::string, std::string>("darkness_set_light_texture", args, &okay);
		if (!okay) {
			return true;
		}

		if (args.size() >= 5) {
			int parsed_r, parsed_g, parsed_b;
			std::tie(std::ignore, std::ignore, parsed_r, parsed_g, parsed_b) =
				DynRpg::ParseArgs<std::string, std::string, int, int, int>("darkness_set_light_texture", args, &okay);
			if (okay) {
				r = Utils::Clamp(parsed_r, 0, 255);
				g = Utils::Clamp(parsed_g, 0, 255);
				b = Utils::Clamp(parsed_b, 0, 255);
			}
		}

		auto it = overlay->lights.find(tag);
		if (it != overlay->lights.end()) {
			it->second.texture_name = filename;
			it->second.tint_r = r;
			it->second.tint_g = g;
			it->second.tint_b = b;
			overlay->RequestLightTexture(filename);
		}
		return true;
	};

	function_list["darkness_set_light_texture_opacity"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [tag, alpha] = DynRpg::ParseArgs<std::string, int>("darkness_set_light_texture_opacity", args, &okay);
		if (okay) {
			auto it = overlay->lights.find(tag);
			if (it != overlay->lights.end()) {
				it->second.texture_opacity = Utils::Clamp(alpha, 0, 255);
			}
		}
		return true;
	};

	function_list["darkness_set_light_flicker"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [tag, amp] = DynRpg::ParseArgs<std::string, int>("darkness_set_light_flicker", args, &okay);
		if (okay) {
			auto it = overlay->lights.find(tag);
			if (it != overlay->lights.end()) {
				it->second.flicker_amp = std::max(0, amp);
				if (args.size() >= 3) {
					auto [speed] = DynRpg::ParseArgs<int>("darkness_set_light_flicker", args.subspan(2), &okay);
					if (okay) {
						it->second.flicker_speed = std::max(1, speed);
					}
				}
			}
		}
		return true;
	};

	function_list["darkness_set_enabled"] = [](dyn_arg_list args) {
		if (args.empty()) {
			return true;
		}
		bool okay = false;
		auto [enabled_str] = DynRpg::ParseArgs<std::string>("darkness_set_enabled", args, &okay);
		if (okay) {
			std::string s = Utils::LowerCase(enabled_str);
			overlay->cfg.enabled = (s == "1" || s == "true" || s == "enable" || s == "enabled" || s == "on" || atoi(s.c_str()) != 0);
		}
		return true;
	};

	function_list["darkness_set_pic"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [pic_id] = DynRpg::ParseArgs<int>("darkness_set_pic", args, &okay);
		if (okay) {
			overlay->cfg.pic_id = pic_id;
			overlay->cfg.require_pic = (pic_id > 0);
		}
		return true;
	};

	function_list["darkness_set_layer"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [layer] = DynRpg::ParseArgs<int>("darkness_set_layer", args, &okay);
		if (okay) {
			overlay->cfg.layer = layer;
			overlay->cfg.require_pic = false;
		}
		return true;
	};

	function_list["darkness_set_default_light"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [filename] = DynRpg::ParseArgs<std::string>("darkness_set_default_light", args, &okay);
		if (okay) {
			overlay->cfg.default_light_texture = filename;
			overlay->RequestLightTexture(filename);
		}
		return true;
	};

	function_list["darkness_set_black_texture"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [filename] = DynRpg::ParseArgs<std::string>("darkness_set_black_texture", args, &okay);
		if (okay) {
			overlay->cfg.use_solid_color = filename.empty();
			overlay->RequestBlackTexture(filename);
		}
		return true;
	};

	function_list["darkness_set_var_offset"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [ox, oy] = DynRpg::ParseArgs<int, int>("darkness_set_var_offset", args, &okay);
		if (okay) {
			overlay->cfg.var_offset_x = ox;
			overlay->cfg.var_offset_y = oy;
		}
		return true;
	};

	function_list["darkness_set_player_vars"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [vx, vy] = DynRpg::ParseArgs<int, int>("darkness_set_player_vars", args, &okay);
		if (okay) {
			overlay->cfg.player_var_x = vx;
			overlay->cfg.player_var_y = vy;
		}
		return true;
	};

	function_list["darkness_set_opacity"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [alpha] = DynRpg::ParseArgs<int>("darkness_set_opacity", args, &okay);
		if (okay) {
			overlay->cfg.ambient_alpha = Utils::Clamp(alpha, 0, 255);
		}
		return true;
	};

	function_list["darkness_set_color"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [r, g, b] = DynRpg::ParseArgs<int, int, int>("darkness_set_color", args, &okay);
		if (okay) {
			overlay->cfg.ambient_color = Color(Utils::Clamp(r, 0, 255), Utils::Clamp(g, 0, 255), Utils::Clamp(b, 0, 255), 255);
			overlay->cfg.use_solid_color = true;
		}
		return true;
	};

	function_list["darkness_set_tone"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [r, g, b] = DynRpg::ParseArgs<int, int, int>("darkness_set_tone", args, &okay);
		if (okay) {
			int sat = 100;
			if (args.size() >= 4) {
				auto [s] = DynRpg::ParseArgs<int>("darkness_set_tone", args.subspan(3), &okay);
				if (okay) {
					sat = s;
				}
			}
			overlay->cfg.ambient_tone = Tone(
				Utils::Clamp(r * 128 / 100, 0, 255),
				Utils::Clamp(g * 128 / 100, 0, 255),
				Utils::Clamp(b * 128 / 100, 0, 255),
				Utils::Clamp(sat * 128 / 100, 0, 255)
			);
			overlay->cfg.custom_tone = true;
		}
		return true;
	};

	function_list["darkness_reset_tone"] = [](dyn_arg_list) {
		overlay->cfg.custom_tone = false;
		overlay->cfg.ambient_tone = Tone(128, 128, 128, 128);
		return true;
	};

	function_list["darkness_set_ambient_zone"] = [](dyn_arg_list args) {
		if (args.empty()) {
			return true;
		}

		bool okay = false;
		auto [enabled_str] = DynRpg::ParseArgs<std::string>("darkness_set_ambient_zone", args, &okay);
		if (!okay) {
			return true;
		}

		std::string s = Utils::LowerCase(enabled_str);
		bool enabled = (s == "1" || s == "true" || s == "enable" || s == "enabled" || s == "on" || atoi(s.c_str()) != 0);

		overlay->cfg.ambient_zone_enabled = enabled;

		if (args.size() >= 3) {
			auto [zx, zy] = DynRpg::ParseArgs<int, int>("darkness_set_ambient_zone", args.subspan(1), &okay);
			if (okay) {
				overlay->cfg.ambient_zone_x = zx;
				overlay->cfg.ambient_zone_y = zy;
			}
		}
		if (args.size() >= 4) {
			auto [scale] = DynRpg::ParseArgs<int>("darkness_set_ambient_zone", args.subspan(3), &okay);
			if (okay) {
				overlay->cfg.ambient_zone_scale = std::max(1, scale);
			}
		}
		if (args.size() >= 6) {
			auto [min_a, max_a] = DynRpg::ParseArgs<int, int>("darkness_set_ambient_zone", args.subspan(4), &okay);
			if (okay) {
				overlay->cfg.ambient_min_alpha = Utils::Clamp(min_a, 0, 255);
				overlay->cfg.ambient_max_alpha = Utils::Clamp(max_a, 0, 255);
			}
		}
		if (args.size() >= 7) {
			auto [auto_red] = DynRpg::ParseArgs<int>("darkness_set_ambient_zone", args.subspan(6), &okay);
			if (okay) {
				overlay->cfg.ambient_auto_red_tint = auto_red;
				if (args.size() == 7) {
					overlay->cfg.ambient_auto_green_tint = 0;
					overlay->cfg.ambient_auto_blue_tint = 0;
				}
			}
		}
		if (args.size() >= 8) {
			auto [auto_green] = DynRpg::ParseArgs<int>("darkness_set_ambient_zone", args.subspan(7), &okay);
			if (okay) {
				overlay->cfg.ambient_auto_green_tint = auto_green;
			}
		}
		if (args.size() >= 9) {
			auto [auto_blue] = DynRpg::ParseArgs<int>("darkness_set_ambient_zone", args.subspan(8), &okay);
			if (okay) {
				overlay->cfg.ambient_auto_blue_tint = auto_blue;
			}
		}
		return true;
	};

	function_list["darkness_set_ambient_zone_tint"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [r, g, b] = DynRpg::ParseArgs<int, int, int>("darkness_set_ambient_zone_tint", args, &okay);
		if (okay) {
			overlay->cfg.ambient_auto_red_tint = r;
			overlay->cfg.ambient_auto_green_tint = g;
			overlay->cfg.ambient_auto_blue_tint = b;
		}
		return true;
	};

	auto set_light_tint = [](dyn_arg_list args) {
		bool okay = false;
		std::string tag;
		int r = 255, g = 255, b = 255;

		std::tie(tag, r, g, b) = DynRpg::ParseArgs<std::string, int, int, int>("darkness_set_light_texture_tint", args, &okay);
		if (!okay) {
			return true;
		}

		auto it = overlay->lights.find(tag);
		if (it != overlay->lights.end()) {
			it->second.tint_r = Utils::Clamp(r, 0, 255);
			it->second.tint_g = Utils::Clamp(g, 0, 255);
			it->second.tint_b = Utils::Clamp(b, 0, 255);
		}
		return true;
	};

	function_list["darkness_set_light_texture_tint"] = set_light_tint;
	function_list["darkness_set_light_texture_color"] = set_light_tint;

	function_list["darkness_clear_on_map_change"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [enabled] = DynRpg::ParseArgs<int>("darkness_clear_on_map_change", args, &okay);
		if (okay) {
			overlay->cfg.clear_on_map_change = (enabled != 0);
		}
		return true;
	};

	// --- GLOBAL GETTERS ---

	function_list["darkness_get_enabled"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [switch_id] = DynRpg::ParseArgs<int>("darkness_get_enabled", args, &okay);
		if (okay && switch_id > 0) {
			Main_Data::game_switches->Set(switch_id, overlay->cfg.enabled);
			Game_Map::SetNeedRefreshForSwitchChange(switch_id);
		}
		return true;
	};

	function_list["darkness_get_pic"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [var_id] = DynRpg::ParseArgs<int>("darkness_get_pic", args, &okay);
		if (okay && var_id > 0) {
			Main_Data::game_variables->Set(var_id, overlay->cfg.pic_id);
			Game_Map::SetNeedRefreshForVarChange(var_id);
		}
		return true;
	};

	function_list["darkness_get_layer"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [var_id] = DynRpg::ParseArgs<int>("darkness_get_layer", args, &okay);
		if (okay && var_id > 0) {
			Main_Data::game_variables->Set(var_id, overlay->cfg.layer);
			Game_Map::SetNeedRefreshForVarChange(var_id);
		}
		return true;
	};

	function_list["darkness_get_opacity"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [var_id] = DynRpg::ParseArgs<int>("darkness_get_opacity", args, &okay);
		if (okay && var_id > 0) {
			Main_Data::game_variables->Set(var_id, overlay->cfg.ambient_alpha);
			Game_Map::SetNeedRefreshForVarChange(var_id);
		}
		return true;
	};

	function_list["darkness_get_color"] = [](dyn_arg_list args) {
		bool okay = false;
		int var_r = 0, var_g = 0, var_b = 0;
		std::tie(var_r, var_g, var_b) = DynRpg::ParseArgs<int, int, int>("darkness_get_color", args, &okay);
		if (okay) {
			if (var_r > 0) { Main_Data::game_variables->Set(var_r, overlay->cfg.ambient_color.red); Game_Map::SetNeedRefreshForVarChange(var_r); }
			if (var_g > 0) { Main_Data::game_variables->Set(var_g, overlay->cfg.ambient_color.green); Game_Map::SetNeedRefreshForVarChange(var_g); }
			if (var_b > 0) { Main_Data::game_variables->Set(var_b, overlay->cfg.ambient_color.blue); Game_Map::SetNeedRefreshForVarChange(var_b); }
		}
		return true;
	};

	function_list["darkness_get_default_light"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [str_var_id] = DynRpg::ParseArgs<int>("darkness_get_default_light", args, &okay);
		if (okay && str_var_id > 0) {
			Main_Data::game_strings->Asg(str_var_id, overlay->cfg.default_light_texture);
		}
		return true;
	};

	function_list["darkness_get_black_texture"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [str_var_id] = DynRpg::ParseArgs<int>("darkness_get_black_texture", args, &okay);
		if (okay && str_var_id > 0) {
			Main_Data::game_strings->Asg(str_var_id, overlay->cfg.black_texture);
		}
		return true;
	};

	function_list["darkness_get_var_offset"] = [](dyn_arg_list args) {
		bool okay = false;
		int var_x = 0, var_y = 0;
		std::tie(var_x, var_y) = DynRpg::ParseArgs<int, int>("darkness_get_var_offset", args, &okay);
		if (okay) {
			if (var_x > 0) { Main_Data::game_variables->Set(var_x, overlay->cfg.var_offset_x); Game_Map::SetNeedRefreshForVarChange(var_x); }
			if (var_y > 0) { Main_Data::game_variables->Set(var_y, overlay->cfg.var_offset_y); Game_Map::SetNeedRefreshForVarChange(var_y); }
		}
		return true;
	};

	function_list["darkness_get_player_vars"] = [](dyn_arg_list args) {
		bool okay = false;
		int var_x = 0, var_y = 0;
		std::tie(var_x, var_y) = DynRpg::ParseArgs<int, int>("darkness_get_player_vars", args, &okay);
		if (okay) {
			if (var_x > 0) { Main_Data::game_variables->Set(var_x, overlay->cfg.player_var_x); Game_Map::SetNeedRefreshForVarChange(var_x); }
			if (var_y > 0) { Main_Data::game_variables->Set(var_y, overlay->cfg.player_var_y); Game_Map::SetNeedRefreshForVarChange(var_y); }
		}
		return true;
	};

	function_list["darkness_get_light_texture_tint"] = [](dyn_arg_list args) {
		bool okay = false;
		std::string tag;
		int var_r = 0, var_g = 0, var_b = 0;
		std::tie(tag, var_r, var_g, var_b) = DynRpg::ParseArgs<std::string, int, int, int>("darkness_get_light_texture_tint", args, &okay);
		if (okay) {
			auto it = overlay->lights.find(tag);
			if (it != overlay->lights.end()) {
				if (var_r > 0) { Main_Data::game_variables->Set(var_r, it->second.tint_r); Game_Map::SetNeedRefreshForVarChange(var_r); }
				if (var_g > 0) { Main_Data::game_variables->Set(var_g, it->second.tint_g); Game_Map::SetNeedRefreshForVarChange(var_g); }
				if (var_b > 0) { Main_Data::game_variables->Set(var_b, it->second.tint_b); Game_Map::SetNeedRefreshForVarChange(var_b); }
			}
		}
		return true;
	};

	function_list["darkness_get_clear_on_map_change"] = [](dyn_arg_list args) {
		bool okay = false;
		auto [switch_id] = DynRpg::ParseArgs<int>("darkness_get_clear_on_map_change", args, &okay);
		if (okay && switch_id > 0) {
			Main_Data::game_switches->Set(switch_id, overlay->cfg.clear_on_map_change);
			Game_Map::SetNeedRefreshForSwitchChange(switch_id);
		}
		return true;
	};


	// --- PER-LIGHT GETTERS ---

	function_list["darkness_get_light_enabled"] = [](dyn_arg_list args) {
		bool okay = false;
		std::string tag;
		int switch_id = 0;
		std::tie(tag, switch_id) = DynRpg::ParseArgs<std::string, int>("darkness_get_light_enabled", args, &okay);
		if (okay && switch_id > 0) {
			auto it = overlay->lights.find(tag);
			bool val = (it != overlay->lights.end()) ? it->second.enabled : false;
			Main_Data::game_switches->Set(switch_id, val);
			Game_Map::SetNeedRefreshForSwitchChange(switch_id);
		}
		return true;
	};

	function_list["darkness_get_light_pos"] = [](dyn_arg_list args) {
		bool okay = false;
		std::string tag;
		int var_x = 0, var_y = 0, var_fixed = 0;
		std::tie(tag, var_x, var_y, var_fixed) = DynRpg::ParseArgs<std::string, int, int, int>("darkness_get_light_pos", args, &okay);
		if (okay) {
			auto it = overlay->lights.find(tag);
			if (it != overlay->lights.end()) {
				if (var_x > 0) { Main_Data::game_variables->Set(var_x, it->second.x); Game_Map::SetNeedRefreshForVarChange(var_x); }
				if (var_y > 0) { Main_Data::game_variables->Set(var_y, it->second.y); Game_Map::SetNeedRefreshForVarChange(var_y); }
				if (var_fixed > 0) { Main_Data::game_variables->Set(var_fixed, it->second.fixed); Game_Map::SetNeedRefreshForVarChange(var_fixed); }
			}
		}
		return true;
	};

	function_list["darkness_get_light_size"] = [](dyn_arg_list args) {
		bool okay = false;
		std::string tag;
		int var_w = 0, var_h = 0;
		std::tie(tag, var_w, var_h) = DynRpg::ParseArgs<std::string, int, int>("darkness_get_light_size", args, &okay);
		if (okay) {
			auto it = overlay->lights.find(tag);
			if (it != overlay->lights.end()) {
				if (var_w > 0) { Main_Data::game_variables->Set(var_w, it->second.width); Game_Map::SetNeedRefreshForVarChange(var_w); }
				if (var_h > 0) { Main_Data::game_variables->Set(var_h, it->second.height); Game_Map::SetNeedRefreshForVarChange(var_h); }
			}
		}
		return true;
	};

	function_list["darkness_get_light_opacity"] = [](dyn_arg_list args) {
		bool okay = false;
		std::string tag;
		int var_id = 0;
		std::tie(tag, var_id) = DynRpg::ParseArgs<std::string, int>("darkness_get_light_opacity", args, &okay);
		if (okay && var_id > 0) {
			auto it = overlay->lights.find(tag);
			int val = (it != overlay->lights.end()) ? it->second.opacity : 0;
			Main_Data::game_variables->Set(var_id, val);
			Game_Map::SetNeedRefreshForVarChange(var_id);
		}
		return true;
	};

	function_list["darkness_get_light_texture_opacity"] = [](dyn_arg_list args) {
		bool okay = false;
		std::string tag;
		int var_id = 0;
		std::tie(tag, var_id) = DynRpg::ParseArgs<std::string, int>("darkness_get_light_texture_opacity", args, &okay);
		if (okay && var_id > 0) {
			auto it = overlay->lights.find(tag);
			int val = (it != overlay->lights.end()) ? it->second.texture_opacity : 0;
			Main_Data::game_variables->Set(var_id, val);
			Game_Map::SetNeedRefreshForVarChange(var_id);
		}
		return true;
	};

	function_list["darkness_get_light_mask"] = [](dyn_arg_list args) {
		bool okay = false;
		std::string tag;
		int str_var_id = 0;
		std::tie(tag, str_var_id) = DynRpg::ParseArgs<std::string, int>("darkness_get_light_mask", args, &okay);
		if (okay && str_var_id > 0) {
			auto it = overlay->lights.find(tag);
			std::string val = (it != overlay->lights.end()) ? it->second.mask_name : "";
			Main_Data::game_strings->Asg(str_var_id, val);
		}
		return true;
	};

	function_list["darkness_get_light_texture"] = [](dyn_arg_list args) {
		bool okay = false;
		std::string tag;
		int str_var_id = 0;
		int var_r = 0, var_g = 0, var_b = 0;
		std::tie(tag, str_var_id, var_r, var_g, var_b) = DynRpg::ParseArgs<std::string, int, int, int, int>("darkness_get_light_texture", args, &okay);
		if (okay) {
			auto it = overlay->lights.find(tag);
			if (it != overlay->lights.end()) {
				if (str_var_id > 0) { Main_Data::game_strings->Asg(str_var_id, it->second.texture_name); }
				if (var_r > 0) { Main_Data::game_variables->Set(var_r, it->second.tint_r); Game_Map::SetNeedRefreshForVarChange(var_r); }
				if (var_g > 0) { Main_Data::game_variables->Set(var_g, it->second.tint_g); Game_Map::SetNeedRefreshForVarChange(var_g); }
				if (var_b > 0) { Main_Data::game_variables->Set(var_b, it->second.tint_b); Game_Map::SetNeedRefreshForVarChange(var_b); }
			}
		}
		return true;
	};

	function_list["darkness_get_light_flicker"] = [](dyn_arg_list args) {
		bool okay = false;
		std::string tag;
		int var_amp = 0, var_speed = 0;
		std::tie(tag, var_amp, var_speed) = DynRpg::ParseArgs<std::string, int, int>("darkness_get_light_flicker", args, &okay);
		if (okay) {
			auto it = overlay->lights.find(tag);
			if (it != overlay->lights.end()) {
				if (var_amp > 0) { Main_Data::game_variables->Set(var_amp, it->second.flicker_amp); Game_Map::SetNeedRefreshForVarChange(var_amp); }
				if (var_speed > 0) { Main_Data::game_variables->Set(var_speed, it->second.flicker_speed); Game_Map::SetNeedRefreshForVarChange(var_speed); }
			}
		}
		return true;
	};
}

}

DynRpg::Darkness::Darkness(Game_DynRpg& instance) :
	DynRpgPlugin("Darkness", instance)
{
	overlay = std::make_unique<DarknessOverlay>();
	RegisterFunctions();
}

DynRpg::Darkness::~Darkness() {
	overlay.reset();
}

bool DynRpg::Darkness::Invoke(std::string_view func, dyn_arg_list args, bool&, Game_Interpreter*) {
	auto it = function_list.find(func);
	if (it != function_list.end()) {
		return it->second(args);
	}
	return false;
}

void DynRpg::Darkness::Update() {
	if (overlay) {
		overlay->Update();
	}
}

void DynRpg::Darkness::Load(const std::vector<uint8_t>& in_buffer) {
	if (!overlay) {
		return;
	}

	overlay->lights.clear();

	std::string str(reinterpret_cast<const char*>(in_buffer.data()), in_buffer.size());
	std::stringstream ss(str);
	std::string line;

	while (Utils::ReadLine(ss, line)) {
		if (line.empty()) {
			continue;
		}

		auto tokens = Utils::Tokenize(line, [](char32_t c) { return c == '|'; });
		if (tokens.empty()) {
			continue;
		}

		if (tokens[0] == "CFG" && tokens.size() >= 26) {
			auto& c = overlay->cfg;
			c.enabled = atoi(tokens[1].c_str()) != 0;
			c.require_pic = atoi(tokens[2].c_str()) != 0;
			c.pic_id = atoi(tokens[3].c_str());
			c.layer = atoi(tokens[4].c_str());
			c.var_offset_x = atoi(tokens[5].c_str());
			c.var_offset_y = atoi(tokens[6].c_str());
			c.player_var_x = atoi(tokens[7].c_str());
			c.player_var_y = atoi(tokens[8].c_str());
			c.ambient_zone_enabled = atoi(tokens[9].c_str()) != 0;
			c.ambient_zone_x = atoi(tokens[10].c_str());
			c.ambient_zone_y = atoi(tokens[11].c_str());
			c.ambient_zone_scale = atoi(tokens[12].c_str());
			c.ambient_min_alpha = atoi(tokens[13].c_str());
			c.ambient_max_alpha = atoi(tokens[14].c_str());

			size_t idx = 15;
			if (tokens.size() >= 31) {
				c.ambient_auto_red_tint = atoi(tokens[idx++].c_str());
				c.ambient_auto_green_tint = atoi(tokens[idx++].c_str());
				c.ambient_auto_blue_tint = atoi(tokens[idx++].c_str());
			} else {
				c.ambient_auto_red_tint = atoi(tokens[idx++].c_str());
				c.ambient_auto_green_tint = 0;
				c.ambient_auto_blue_tint = 0;
			}

			c.ambient_alpha = atoi(tokens[idx++].c_str());
			c.use_solid_color = atoi(tokens[idx++].c_str()) != 0;
			c.ambient_color = Color(atoi(tokens[idx].c_str()), atoi(tokens[idx + 1].c_str()), atoi(tokens[idx + 2].c_str()), 255);
			idx += 3;
			c.custom_tone = atoi(tokens[idx++].c_str()) != 0;
			c.ambient_tone = Tone(atoi(tokens[idx].c_str()), atoi(tokens[idx + 1].c_str()), atoi(tokens[idx + 2].c_str()), atoi(tokens[idx + 3].c_str()));
			idx += 4;

			if (tokens.size() > idx + 2) {
				c.black_texture = tokens[idx++];
				c.default_light_texture = tokens[idx++];
				c.clear_on_map_change = atoi(tokens[idx++].c_str()) != 0;
			}

			if (!c.use_solid_color && !c.black_texture.empty()) {
				overlay->RequestBlackTexture(c.black_texture);
			}
			overlay->RequestLightTexture(c.default_light_texture);
		} else if (tokens[0] == "LIT" && tokens.size() >= 11) {
			Light item;
			item.enabled = atoi(tokens[2].c_str()) != 0;
			item.fixed = atoi(tokens[3].c_str());
			item.x = atoi(tokens[4].c_str());
			item.y = atoi(tokens[5].c_str());
			item.width = atoi(tokens[6].c_str());
			item.height = atoi(tokens[7].c_str());
			item.opacity = atoi(tokens[8].c_str());
			item.flicker_amp = atoi(tokens[9].c_str());
			item.flicker_speed = atoi(tokens[10].c_str());

			size_t tok_idx = 11;
			if (tokens.size() > tok_idx) {
				item.texture_name = tokens[tok_idx++];
				overlay->RequestLightTexture(item.texture_name);
			}
			if (tokens.size() >= tok_idx + 3) {
				item.tint_r = atoi(tokens[tok_idx++].c_str());
				item.tint_g = atoi(tokens[tok_idx++].c_str());
				item.tint_b = atoi(tokens[tok_idx++].c_str());
			}
			if (tokens.size() > tok_idx) {
				item.mask_name = tokens[tok_idx++];
				overlay->RequestLightTexture(item.mask_name);
			}
			if (tokens.size() > tok_idx) {
				item.texture_opacity = atoi(tokens[tok_idx++].c_str());
			} else {
				item.texture_opacity = 255;
			}
			overlay->lights[tokens[1]] = item;
		}
	}
}

std::vector<uint8_t> DynRpg::Darkness::Save() {
	std::vector<uint8_t> save_data;
	if (!overlay) {
		return save_data;
	}

	const auto& c = overlay->cfg;
	std::stringstream ss;
	ss << "CFG|"
		<< (c.enabled ? 1 : 0) << "|"
		<< (c.require_pic ? 1 : 0) << "|"
		<< c.pic_id << "|"
		<< c.layer << "|"
		<< c.var_offset_x << "|"
		<< c.var_offset_y << "|"
		<< c.player_var_x << "|"
		<< c.player_var_y << "|"
		<< (c.ambient_zone_enabled ? 1 : 0) << "|"
		<< c.ambient_zone_x << "|"
		<< c.ambient_zone_y << "|"
		<< c.ambient_zone_scale << "|"
		<< c.ambient_min_alpha << "|"
		<< c.ambient_max_alpha << "|"
		<< c.ambient_auto_red_tint << "|"
		<< c.ambient_auto_green_tint << "|"
		<< c.ambient_auto_blue_tint << "|"
		<< c.ambient_alpha << "|"
		<< (c.use_solid_color ? 1 : 0) << "|"
		<< static_cast<int>(c.ambient_color.red) << "|"
		<< static_cast<int>(c.ambient_color.green) << "|"
		<< static_cast<int>(c.ambient_color.blue) << "|"
		<< (c.custom_tone ? 1 : 0) << "|"
		<< c.ambient_tone.red << "|"
		<< c.ambient_tone.green << "|"
		<< c.ambient_tone.blue << "|"
		<< c.ambient_tone.gray << "|"
		<< c.black_texture << "|"
		<< c.default_light_texture << "|"
		<< (c.clear_on_map_change ? 1 : 0) << "\n";

	for (const auto& [tag, l] : overlay->lights) {
		ss << "LIT|"
			<< tag << "|"
			<< (l.enabled ? 1 : 0) << "|"
			<< l.fixed << "|"
			<< l.x << "|"
			<< l.y << "|"
			<< l.width << "|"
			<< l.height << "|"
			<< l.opacity << "|"
			<< l.flicker_amp << "|"
			<< l.flicker_speed << "|"
			<< l.texture_name << "|"
			<< l.tint_r << "|"
			<< l.tint_g << "|"
			<< l.tint_b << "|"
			<< l.mask_name << "\n"
			<< l.texture_opacity << "\n";
	}

	std::string s = ss.str();
	save_data.assign(s.begin(), s.end());
	return save_data;
}
