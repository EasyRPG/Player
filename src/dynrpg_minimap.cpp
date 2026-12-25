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

// Ported from Minimap Plugin for DynRPG by Kazesui

// Headers
#include "dynrpg_minimap.h"
#include "drawable_mgr.h"
#include "game_character.h"
#include "game_map.h"
#include "game_player.h"
#include "game_switches.h"
#include "game_variables.h"
#include "main_data.h"
#include "map_data.h"
#include "output.h"
#include "utils.h"

#include <algorithm>

DynRpg::MinimapPlugin::MinimapPlugin(Game_DynRpg& instance) :
	DynRpgPlugin(dll_name, instance), Drawable(Priority_Frame + 1, Drawable::Flags::Global) {
	if (DrawableMgr::GetLocalListPtr()) {
		DrawableMgr::Register(this);
	}
}

DynRpg::MinimapPlugin::~MinimapPlugin() = default;

void DynRpg::MinimapPlugin::OnNewGame() {
	DestroyMinimap();
}

void DynRpg::MinimapPlugin::OnLoadGame() {
	DestroyMinimap();
}

void DynRpg::MinimapPlugin::OnFrame(Scene::SceneType scene) {
	if (scene == Scene::Title) {
		DestroyMinimap();
	}
}

void DynRpg::MinimapPlugin::LoadMap() {
	map_width = Game_Map::GetTilesX();
	map_height = Game_Map::GetTilesY();
	tiles.assign(static_cast<size_t>(map_width) * map_height, 0);

	const auto& lower_layer = Game_Map::GetMapDataDown();
	const auto& passages = Game_Map::GetPassagesDown();
	const auto substitutions = Game_Map::GetTilesLayer(0);

	for (int y = 0; y < map_height; ++y) {
		for (int x = 0; x < map_width; ++x) {
			const size_t idx = static_cast<size_t>(x) + y * map_width;
			int chip_index = ChipIdToIndex(lower_layer[idx]);
			if (chip_index >= BLOCK_E_INDEX && chip_index < NUM_LOWER_TILES) {
				chip_index = substitutions[chip_index - BLOCK_E_INDEX] + BLOCK_E_INDEX;
			}
			if (chip_index >= 0 && chip_index < static_cast<int>(passages.size())) {
				tiles[idx] = passages[chip_index];
			}
		}
	}
}

void DynRpg::MinimapPlugin::DrawMap() {
	if (map_width <= 0 || map_height <= 0) {
		return;
	}

	minimap = Bitmap::Create(map_width * 2, map_height * 2, false);
	auto* px = reinterpret_cast<uint32_t*>(minimap->pixels());
	const int stride = minimap->pitch() / sizeof(uint32_t);

	const uint32_t fg = Bitmap::pixel_format.rgba_to_uint32_t(fgcolor.red, fgcolor.green, fgcolor.blue, 255);
	const uint32_t bg = Bitmap::pixel_format.rgba_to_uint32_t(bgcolor.red, bgcolor.green, bgcolor.blue, 255);

	auto tile_at = [&](int x, int y) -> uint8_t {
		return tiles[static_cast<size_t>(x) + y * map_width];
	};

	for (int i = 0; i < map_height; ++i) {
		uint32_t* row0 = px + (i * 2) * stride;
		uint32_t* row1 = px + (i * 2 + 1) * stride;

		for (int j = 0; j < map_width; ++j) {
			const uint8_t t = tile_at(j, i);
			const int px_x = j * 2;

			if (t & Passable::Wall) {
				const uint32_t col = (i > 0 && !(tile_at(j, i - 1) & Passable::Wall)) ? fg : bg;
				row0[px_x] = col;
				row0[px_x + 1] = col;
				row1[px_x] = col;
				row1[px_x + 1] = col;
			} else {
				const bool up_blocked = !(t & Passable::Up);
				const bool down_blocked = !(t & Passable::Down);
				const bool left_blocked = !(t & Passable::Left);
				const bool right_blocked = !(t & Passable::Right);

				row0[px_x] = (up_blocked || left_blocked) ? bg : fg;
				row0[px_x + 1] = (up_blocked || right_blocked) ? bg : fg;
				row1[px_x] = (down_blocked || left_blocked) ? bg : fg;
				row1[px_x + 1] = (down_blocked || right_blocked) ? bg : fg;
			}
		}
	}
}

void DynRpg::MinimapPlugin::DestroyMinimap() {
	minimap.reset();
	targets.clear();
	tiles.clear();
	map_width = 0;
	map_height = 0;
}

Color DynRpg::MinimapPlugin::ParseNamedColor(std::string_view col) {
	std::string lower = Utils::LowerCase(col);
	if (lower == "red") return Color(255, 0, 0, 255);
	if (lower == "blue") return Color(0, 0, 255, 255);
	if (lower == "cyan") return Color(0, 255, 255, 255);
	if (lower == "green") return Color(0, 255, 0, 255);
	if (lower == "white") return Color(255, 255, 255, 255);
	if (lower == "black") return Color(0, 0, 0, 255);
	if (lower == "yellow") return Color(255, 255, 0, 255);
	if (lower == "magenta") return Color(255, 0, 255, 255);
	return Color(0, 0, 0, 255);
}

void DynRpg::MinimapPlugin::Draw(Bitmap& dst) {
	if (!minimap) {
		return;
	}

	if (Scene::instance && Scene::instance->type == Scene::Map) {
		map_scene = Scene::instance;
	}
	auto scene = map_scene.lock();
	if (!scene || DrawableMgr::GetLocalListPtr() != &scene->GetDrawableList()) {
		return;
	}

	const int view_w = wsize * 2;
	const int view_h = hsize * 2;
	if (view_w <= 0 || view_h <= 0) {
		return;
	}

	const int srcxmax = std::max(0, (map_width - wsize) * 2);
	const int srcymax = std::max(0, (map_height - hsize) * 2);

	int hero_x = (Main_Data::game_player->GetSpriteX() / TILE_SIZE + 8) >> 3;
	int hero_y = (Main_Data::game_player->GetSpriteY() / TILE_SIZE + 16) >> 3;

	const int srcx = std::clamp(hero_x - wsize, 0, srcxmax);
	const int srcy = std::clamp(hero_y - hsize, 0, srcymax);

	const Rect src_rect(
		srcx,
		srcy,
		std::min(view_w, minimap->GetWidth() - srcx),
		std::min(view_h, minimap->GetHeight() - srcy)
	);
	if (!src_rect.IsEmpty()) {
		dst.Blit(xnull, ynull, *minimap, src_rect, Opacity(alpha));
	}

	for (const auto& [name, target] : targets) {
		int draw_x = 0;
		int draw_y = 0;
		bool valid = true;

		switch (target.type) {
			case TargetType::Coordinates:
				draw_x = target.x - srcx;
				draw_y = target.y - srcy;
				break;
			case TargetType::Id: {
				auto* ev = Game_Map::GetEvent(target.id);
				if (!ev) {
					valid = false;
					break;
				}
				const int ev_x = (ev->GetSpriteX() / TILE_SIZE + 8) >> 3;
				const int ev_y = (ev->GetSpriteY() / TILE_SIZE + 16) >> 3;
				draw_x = ev_x - srcx - 1;
				draw_y = ev_y - srcy - 2;
				break;
			}
			case TargetType::Var:
				draw_x = 2 * Main_Data::game_variables->Get(target.x) - srcx;
				draw_y = 2 * Main_Data::game_variables->Get(target.y) - srcy;
				break;
			case TargetType::Hero:
				draw_x = 2 * Main_Data::game_player->GetX() - srcx;
				draw_y = 2 * Main_Data::game_player->GetY() - srcy;
				break;
		}

		if (valid && draw_x >= 0 && draw_x < view_w && draw_y >= 0 && draw_y < view_h) {
			Color col = target.color;
			col.alpha = static_cast<uint8_t>(std::clamp(alpha, 0, 255));
			dst.FillRect(Rect(xnull + draw_x, ynull + draw_y, 2, 2), col);
		}
	}

	hero_x += xnull - 1 - srcx;
	hero_y += ynull - 2 - srcy;

	Color hcol = hero_color;
	hcol.alpha = static_cast<uint8_t>(std::clamp(alpha, 0, 255));
	dst.FillRect(Rect(hero_x, hero_y, 2, 2), hcol);
}

bool DynRpg::MinimapPlugin::Invoke(std::string_view func, dyn_arg_list args, bool& /*do_yield*/, Game_Interpreter* /*interpreter*/) {
	bool okay = false;

	if (func == "load_map") {
		LoadMap();
		return true;
	}

	if (func == "make_target") {
		auto name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (okay && targets.find(name) == targets.end()) {
			targets.emplace(std::move(name), Target{});
		}
		return true;
	}

	if (func == "destroy_target") {
		auto name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (okay) {
			targets.erase(name);
		}
		return true;
	}

	if (func == "set_hero_color") {
		// Original DLL erroneously read parameters[1..3] instead of [0..2];
		// support both forms and trailing commas cleanly.
		if (args.size() >= 4 && !args[3].empty()) {
			auto [r, g, b] = DynRpg::ParseArgs<int, int, int>(func, args, 1, &okay);
			if (okay) {
				hero_color = Color(r, g, b, 255);
			}
		} else if (args.size() >= 3 && !args[2].empty()) {
			auto [r, g, b] = DynRpg::ParseArgs<int, int, int>(func, args, 0, &okay);
			if (okay) {
				hero_color = Color(r, g, b, 255);
			}
		} else if (args.size() >= 2 && args[0].empty() && !args[1].empty()) {
			auto col_name = DynRpg::ParseArg<std::string>(func, args, 1, &okay);
			if (okay) {
				hero_color = ParseNamedColor(col_name);
			}
		} else if (!args.empty()) {
			auto col_name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
			if (okay) {
				hero_color = ParseNamedColor(col_name);
			}
		}
		return true;
	}

	if (func == "set_target_color") {
		auto name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (!okay) {
			return true;
		}
		auto it = targets.find(name);
		if (it == targets.end()) {
			return true;
		}
		if (args.size() >= 4) {
			auto [r, g, b] = DynRpg::ParseArgs<int, int, int>(func, args, 1, &okay);
			if (okay) {
				it->second.color = Color(r, g, b, 255);
			}
		} else {
			auto col_name = DynRpg::ParseArg<std::string>(func, args, 1, &okay);
			if (okay) {
				it->second.color = ParseNamedColor(col_name);
			}
		}
		return true;
	}

	if (func == "set_target_link") {
		auto [name, link_type] = DynRpg::ParseArgs<std::string, std::string>(func, args, 0, &okay);
		if (!okay) {
			return true;
		}
		auto it = targets.find(name);
		if (it == targets.end()) {
			return true;
		}

		const char mode = link_type.size() > 5 ? link_type[5] : '\0';
		switch (mode) {
			case 'i': {
				int id = DynRpg::ParseArg<int>(func, args, 2, &okay);
				if (okay) {
					it->second.type = TargetType::Id;
					it->second.id = id;
				}
				break;
			}
			case 'v': {
				auto [vx, vy] = DynRpg::ParseArgs<int, int>(func, args, 2, &okay);
				if (okay) {
					it->second.type = TargetType::Var;
					it->second.x = vx;
					it->second.y = vy;
				}
				break;
			}
			case 'c': {
				auto [cx, cy] = DynRpg::ParseArgs<int, int>(func, args, 2, &okay);
				if (okay) {
					it->second.type = TargetType::Coordinates;
					it->second.x = cx * 2;
					it->second.y = cy * 2;
				}
				break;
			}
			default:
				Output::Warning("Minimap: Invalid link command '{}'", link_type);
				break;
		}
		return true;
	}

	if (func == "set_alpha") {
		int a = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (okay) {
			alpha = std::clamp(a, 0, 255);
		}
		return true;
	}

	if (func == "set_size") {
		bool w_okay = false;
		int w = DynRpg::ParseArg<int>(func, args, 0, &w_okay);
		if (!w_okay) {
			return true;
		}
		wsize = w;

		if (args.size() > 1 && !args[1].empty()) {
			bool h_okay = false;
			int h = DynRpg::ParseArg<int>(func, args, 1, &h_okay);
			if (h_okay) {
				hsize = h;
			}
		}
		return true;
	}

	if (func == "set_position") {
		auto [x, y] = DynRpg::ParseArgs<int, int>(func, args, 0, &okay);
		if (okay) {
			xnull = x;
			ynull = y;
		}
		return true;
	}

	if (func == "set_map_color") {
		if (args.size() >= 6) {
			auto [fr, fg, fb] = DynRpg::ParseArgs<int, int, int>(func, args, 0, &okay);
			if (!okay) {
				return true;
			}
			auto [br, bg, bb] = DynRpg::ParseArgs<int, int, int>(func, args, 3, &okay);
			if (!okay) {
				return true;
			}
			fgcolor = Color(fr, fg, fb, 255);
			bgcolor = Color(br, bg, bb, 255);
		} else {
			auto [fg_name, bg_name] = DynRpg::ParseArgs<std::string, std::string>(func, args, 0, &okay);
			if (!okay) {
				return true;
			}
			fgcolor = ParseNamedColor(fg_name);
			bgcolor = ParseNamedColor(bg_name);
		}

		if (minimap) {
			DrawMap();
		}
		return true;
	}

	if (func == "make_minimap") {
		if (!minimap) {
			if (tiles.empty() || map_width != Game_Map::GetTilesX() || map_height != Game_Map::GetTilesY()) {
				LoadMap();
			}
			DrawMap();
		}
		return true;
	}

	if (func == "destroy_minimap") {
		if (minimap) {
			DestroyMinimap();
		}
		return true;
	}

	if (func == "is_minimap") {
		int switch_id = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (okay) {
			Main_Data::game_switches->Set(switch_id, static_cast<bool>(minimap));
		}
		return true;
	}

	return false;
}
