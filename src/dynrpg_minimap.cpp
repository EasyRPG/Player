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
#include "cache.h"
#include "drawable_mgr.h"
#include "filefinder.h"
#include "game_character.h"
#include "game_map.h"
#include "game_player.h"
#include "game_switches.h"
#include "game_system.h"
#include "game_variables.h"
#include "main_data.h"
#include "map_data.h"
#include "output.h"
#include "player.h"
#include "utils.h"

#include <lcf/data.h>
#include <lcf/lmu/reader.h>
#include <lcf/reader_util.h>

#include <algorithm>
#include <cmath>

DynRpg::MinimapPlugin::MinimapPlugin(Game_DynRpg& instance) :
	DynRpgPlugin(dll_name, instance), Drawable(Priority_Frame + 1, Drawable::Flags::Global) {
	if (DrawableMgr::GetLocalListPtr()) {
		DrawableMgr::Register(this);
	}
}

DynRpg::MinimapPlugin::~MinimapPlugin() = default;

DynRpg::MinimapPlugin::MinimapInstance& DynRpg::MinimapPlugin::Active() {
	return minimaps[active_minimap];
}

void DynRpg::MinimapPlugin::DestroyAllMinimaps() {
	minimaps.clear();
	active_minimap = "default";
}

void DynRpg::MinimapPlugin::DestroyMinimap(const std::string& name) {
	minimaps.erase(name);
}

void DynRpg::MinimapPlugin::OnNewGame() {
	DestroyAllMinimaps();
	explored_maps.clear();
	last_fog_map_id = 0;
	last_fog_x = -1;
	last_fog_y = -1;
}

void DynRpg::MinimapPlugin::OnLoadGame() {
	DestroyAllMinimaps();
	last_fog_map_id = 0;
	last_fog_x = -1;
	last_fog_y = -1;
}

void DynRpg::MinimapPlugin::RevealFog(MinimapInstance& m, int cx, int cy) {
	if (!m.fog_enabled || m.map_width <= 0 || m.map_height <= 0) {
		return;
	}

	auto& explored = explored_maps[m.loaded_map_id];
	const size_t total = static_cast<size_t>(m.map_width) * m.map_height;
	if (explored.size() != total) {
		explored.assign(total, 0);
	}

	const int r = std::max(0, m.fog_radius);
	const int r_sq = r * r;
	bool changed = false;

	for (int dy = -r; dy <= r; ++dy) {
		for (int dx = -r; dx <= r; ++dx) {
			if (dx * dx + dy * dy > r_sq) {
				continue;
			}

			int tx = cx + dx;
			int ty = cy + dy;

			if (m.map_loop_h) {
				tx = Utils::PositiveModulo(tx, m.map_width);
			} else if (tx < 0 || tx >= m.map_width) {
				continue;
			}

			if (m.map_loop_v) {
				ty = Utils::PositiveModulo(ty, m.map_height);
			} else if (ty < 0 || ty >= m.map_height) {
				continue;
			}

			const size_t idx = static_cast<size_t>(tx) + ty * m.map_width;
			if (explored[idx] == 0) {
				explored[idx] = 1;
				changed = true;
			}
		}
	}

	if (changed && m.minimap) {
		DrawMap(m);
	}
}

void DynRpg::MinimapPlugin::OnFrame(Scene::SceneType scene) {
	if (scene == Scene::Title) {
		DestroyAllMinimaps();
		return;
	}

	if (scene != Scene::Map || !Main_Data::game_player) {
		return;
	}

	const int map_id = Game_Map::GetMapId();
	const int px = Main_Data::game_player->GetX();
	const int py = Main_Data::game_player->GetY();

	if (map_id != last_fog_map_id || px != last_fog_x || py != last_fog_y) {
		last_fog_map_id = map_id;
		last_fog_x = px;
		last_fog_y = py;

		for (auto& [name, m] : minimaps) {
			if (m.fog_enabled && m.loaded_map_id == map_id) {
				RevealFog(m, px, py);
			}
		}
	}
}

std::vector<uint8_t> DynRpg::MinimapPlugin::Save() {
	std::vector<uint8_t> out;
	auto write_u32 = [&](uint32_t v) {
		out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
		out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
		out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
		out.push_back(static_cast<uint8_t>(v & 0xFF));
	};

	write_u32(static_cast<uint32_t>(explored_maps.size()));
	for (const auto& [map_id, grid] : explored_maps) {
		write_u32(static_cast<uint32_t>(map_id));
		write_u32(static_cast<uint32_t>(grid.size()));
		out.insert(out.end(), grid.begin(), grid.end());
	}
	return out;
}

void DynRpg::MinimapPlugin::Load(const std::vector<uint8_t>& data) {
	explored_maps.clear();
	size_t pos = 0;
	auto read_u32 = [&](uint32_t& v) -> bool {
		if (pos + 4 > data.size()) {
			return false;
		}
		v = (static_cast<uint32_t>(data[pos]) << 24) |
			(static_cast<uint32_t>(data[pos + 1]) << 16) |
			(static_cast<uint32_t>(data[pos + 2]) << 8) |
			static_cast<uint32_t>(data[pos + 3]);
		pos += 4;
		return true;
	};

	uint32_t count = 0;
	if (!read_u32(count)) {
		return;
	}

	for (uint32_t i = 0; i < count; ++i) {
		uint32_t map_id = 0;
		uint32_t size = 0;
		if (!read_u32(map_id) || !read_u32(size) || pos + size > data.size()) {
			break;
		}
		explored_maps[static_cast<int>(map_id)].assign(
			data.begin() + static_cast<ptrdiff_t>(pos),
			data.begin() + static_cast<ptrdiff_t>(pos + size)
		);
		pos += size;
	}
}

void DynRpg::MinimapPlugin::LoadMap(MinimapInstance& m, int map_id) {
	const int current_id = Game_Map::GetMapId();
	if (map_id <= 0 || map_id == current_id) {
		m.loaded_map_id = current_id;
		m.map_loop_h = Game_Map::LoopHorizontal();
		m.map_loop_v = Game_Map::LoopVertical();
		m.map_width = Game_Map::GetTilesX();
		m.map_height = Game_Map::GetTilesY();
		m.tiles.assign(static_cast<size_t>(m.map_width) * m.map_height, 0);
		m.terrains.assign(static_cast<size_t>(m.map_width) * m.map_height, 1);

		const auto& lower_layer = Game_Map::GetMapDataDown();
		const auto& passages = Game_Map::GetPassagesDown();
		const auto substitutions = Game_Map::GetTilesLayer(0);

		for (int y = 0; y < m.map_height; ++y) {
			for (int x = 0; x < m.map_width; ++x) {
				const size_t idx = static_cast<size_t>(x) + y * m.map_width;
				int chip_index = ChipIdToIndex(lower_layer[idx]);
				if (chip_index >= BLOCK_E_INDEX && chip_index < NUM_LOWER_TILES) {
					chip_index = substitutions[chip_index - BLOCK_E_INDEX] + BLOCK_E_INDEX;
				}
				if (chip_index >= 0 && chip_index < static_cast<int>(passages.size())) {
					m.tiles[idx] = passages[chip_index];
				}
				m.terrains[idx] = Game_Map::GetTerrainTag(x, y);
			}
		}
		return;
	}

	// Load an external MapXXXX.lmu without changing Game_Map
	const std::string filename = fmt::format("Map{:04d}.lmu", map_id);
	auto stream = FileFinder::Game().OpenFile(filename);
	if (!stream) {
		Output::Warning("Minimap: Could not open {}", filename);
		return;
	}

	auto ext_map = lcf::LMU_Reader::Load(stream, Player::encoding);
	if (!ext_map) {
		Output::Warning("Minimap: Failed to parse {}", filename);
		return;
	}

	m.loaded_map_id = map_id;
	m.map_width = ext_map->width;
	m.map_height = ext_map->height;
	m.map_loop_h = (ext_map->scroll_type == lcf::rpg::Map::ScrollType_horizontal ||
		ext_map->scroll_type == lcf::rpg::Map::ScrollType_both);
	m.map_loop_v = (ext_map->scroll_type == lcf::rpg::Map::ScrollType_vertical ||
		ext_map->scroll_type == lcf::rpg::Map::ScrollType_both);

	m.tiles.assign(static_cast<size_t>(m.map_width) * m.map_height, 0);
	m.terrains.assign(static_cast<size_t>(m.map_width) * m.map_height, 1);

	const auto* chipset = lcf::ReaderUtil::GetElement(lcf::Data::chipsets, ext_map->chipset_id);
	if (!chipset) {
		return;
	}

	const auto& passages = chipset->passable_data_lower;
	const auto& terrain_data = chipset->terrain_data;

	for (int y = 0; y < m.map_height; ++y) {
		for (int x = 0; x < m.map_width; ++x) {
			const size_t idx = static_cast<size_t>(x) + y * m.map_width;
			const int chip_index = ChipIdToIndex(ext_map->lower_layer[idx]);
			if (chip_index >= 0 && chip_index < static_cast<int>(passages.size())) {
				m.tiles[idx] = passages[chip_index];
			}
			if (chip_index >= 0 && chip_index < static_cast<int>(terrain_data.size())) {
				m.terrains[idx] = terrain_data[chip_index];
			}
		}
	}
}

Color DynRpg::MinimapPlugin::GetTileColor(const MinimapInstance& m, int x, int y, bool blocked) const {
	const int terrain_id = m.terrains[static_cast<size_t>(x) + y * m.map_width];
	Color col = blocked ? m.bgcolor : m.fgcolor;

	auto cit = m.terrain_colors.find(terrain_id);
	if (cit != m.terrain_colors.end()) {
		if (!blocked) {
			col = cit->second;
		} else {
			// Darken blocked edges/walls for contrast
			col = Color(
				static_cast<uint8_t>(cit->second.red * 0.6f),
				static_cast<uint8_t>(cit->second.green * 0.6f),
				static_cast<uint8_t>(cit->second.blue * 0.6f),
				255
			);
		}
	}

	auto ait = m.terrain_alphas.find(terrain_id);
	if (ait != m.terrain_alphas.end()) {
		col.alpha = static_cast<uint8_t>(std::clamp(ait->second, 0, 255));
	}

	return col;
}

void DynRpg::MinimapPlugin::DrawMap(MinimapInstance& m) {
	if (m.map_width <= 0 || m.map_height <= 0) {
		return;
	}

	m.minimap = Bitmap::Create(m.map_width * 2, m.map_height * 2, true);

	// Full artistic map texture override
	if (!m.fog_enabled && m.map_texture && m.map_texture->GetWidth() > 0 && m.map_texture->GetHeight() > 0) {
		m.minimap->Clear();
		m.minimap->StretchBlit(m.minimap->GetRect(), *m.map_texture, m.map_texture->GetRect(), Opacity::Opaque());
		return;
	}

	auto* px = reinterpret_cast<uint32_t*>(m.minimap->pixels());
	const int stride = m.minimap->pitch() / sizeof(uint32_t);

	auto tile_at = [&](int x, int y) -> uint8_t {
		return m.tiles[static_cast<size_t>(x) + y * m.map_width];
	};

	auto to_uint32 = [](const Color& c) -> uint32_t {
		if (c.alpha == 0) {
			return 0;
		}
		if (c.alpha == 255) {
			return Bitmap::pixel_format.rgba_to_uint32_t(c.red, c.green, c.blue, 255);
		}
		return Bitmap::pixel_format.rgba_to_uint32_t(
			static_cast<uint8_t>((c.red * c.alpha) / 255),
			static_cast<uint8_t>((c.green * c.alpha) / 255),
			static_cast<uint8_t>((c.blue * c.alpha) / 255),
			c.alpha
		);
	};

	const std::vector<uint8_t>* explored = nullptr;
	if (m.fog_enabled) {
		auto eit = explored_maps.find(m.loaded_map_id);
		if (eit != explored_maps.end() && eit->second.size() == static_cast<size_t>(m.map_width) * m.map_height) {
			explored = &eit->second;
		}
	}
	const uint32_t fog_px = to_uint32(m.fog_color);

	for (int i = 0; i < m.map_height; ++i) {
		uint32_t* row0 = px + (i * 2) * stride;
		uint32_t* row1 = px + (i * 2 + 1) * stride;

		for (int j = 0; j < m.map_width; ++j) {
			const size_t idx = static_cast<size_t>(j) + i * m.map_width;
			const int px_x = j * 2;

			if (m.fog_enabled && (!explored || (*explored)[idx] == 0)) {
				row0[px_x] = fog_px;
				row0[px_x + 1] = fog_px;
				row1[px_x] = fog_px;
				row1[px_x + 1] = fog_px;
				continue;
			}

			const int terrain_id = m.terrains[idx];

			// Per-terrain repeating texture override
			auto tit = m.terrain_textures.find(terrain_id);
			if (tit != m.terrain_textures.end() && tit->second && tit->second->GetWidth() > 0 && tit->second->GetHeight() > 0) {
				const auto& tex = tit->second;
				const auto* tex_px = reinterpret_cast<const uint32_t*>(tex->pixels());
				const int tex_stride = tex->pitch() / sizeof(uint32_t);
				const int tw = tex->GetWidth();
				const int th = tex->GetHeight();

				const int tx0 = (j * 2) % tw;
				const int tx1 = (j * 2 + 1) % tw;
				const int ty0 = (i * 2) % th;
				const int ty1 = (i * 2 + 1) % th;

				auto ait = m.terrain_alphas.find(terrain_id);
				const uint8_t t_alpha = (ait != m.terrain_alphas.end())
					? static_cast<uint8_t>(std::clamp(ait->second, 0, 255))
					: 255;

				row0[px_x] = ApplyPremultipliedAlpha(tex_px[ty0 * tex_stride + tx0], t_alpha);
				row0[px_x + 1] = ApplyPremultipliedAlpha(tex_px[ty0 * tex_stride + tx1], t_alpha);
				row1[px_x] = ApplyPremultipliedAlpha(tex_px[ty1 * tex_stride + tx0], t_alpha);
				row1[px_x + 1] = ApplyPremultipliedAlpha(tex_px[ty1 * tex_stride + tx1], t_alpha);
				continue;
			}

			const uint8_t t = tile_at(j, i);
			if (t & Passable::Wall) {
				const bool is_top_edge = (i > 0 && !(tile_at(j, i - 1) & Passable::Wall));
				const uint32_t col = to_uint32(GetTileColor(m, j, i, !is_top_edge));
				row0[px_x] = col;
				row0[px_x + 1] = col;
				row1[px_x] = col;
				row1[px_x + 1] = col;
			} else {
				const bool up_blocked = !(t & Passable::Up);
				const bool down_blocked = !(t & Passable::Down);
				const bool left_blocked = !(t & Passable::Left);
				const bool right_blocked = !(t & Passable::Right);

				row0[px_x] = to_uint32(GetTileColor(m, j, i, up_blocked || left_blocked));
				row0[px_x + 1] = to_uint32(GetTileColor(m, j, i, up_blocked || right_blocked));
				row1[px_x] = to_uint32(GetTileColor(m, j, i, down_blocked || left_blocked));
				row1[px_x + 1] = to_uint32(GetTileColor(m, j, i, down_blocked || right_blocked));
			}
		}
	}
}

void DynRpg::MinimapPlugin::BuildGlobeLut(MinimapInstance& m) {
	const int diameter = m.radius * 2;
	m.globe_lut.assign(static_cast<size_t>(diameter) * diameter, GlobeLutEntry{});
	m.globe_surface = Bitmap::Create(diameter, diameter, true);

	const float rad = static_cast<float>(m.radius);
	const float rad_sq = rad * rad;

	const float safe_zoom = std::clamp(m.zoom, 0.05f, 16.0f);
	float span_u = static_cast<float>(m.wsize * 2) / safe_zoom;
	float span_v = static_cast<float>(m.hsize * 2) / safe_zoom;

	if (m.zoom_fit && m.map_width > 0 && m.map_height > 0) {
		// Fit half the width (180Åã longitude) and the full height (pole-to-pole)
		span_u = static_cast<float>(m.map_width) / 2.0f;
		span_v = static_cast<float>(m.map_height);
	}

	m.globe_scale_u = span_u / static_cast<float>(M_PI / 2.0);
	m.globe_scale_v = span_v / static_cast<float>(M_PI / 2.0);

	for (int y = 0; y < diameter; ++y) {
		const float dy = y - rad;
		for (int x = 0; x < diameter; ++x) {
			const float dx = x - rad;
			const float dist_sq = dx * dx + dy * dy;

			if (dist_sq <= rad_sq) {
				const float dz = std::sqrt(rad_sq - dist_sq);
				const float lon = std::atan2(dx, dz);
				const float lat = std::asin(-dy / rad);

				GlobeLutEntry& entry = m.globe_lut[y * diameter + x];
				entry.du = static_cast<int16_t>(lon * m.globe_scale_u);
				entry.dv = static_cast<int16_t>(-lat * m.globe_scale_v);
				entry.valid = true;
			}
		}
	}
}

bool DynRpg::MinimapPlugin::IsTargetInViewRadius(const MinimapInstance& m, const Target& target, int hero_tx, int hero_ty) const {
	if (m.target_view_radius < 0 || target.ignore_radius) {
		return true;
	}

	int tx = 0;
	int ty = 0;
	switch (target.type) {
		case TargetType::Coordinates:
			tx = target.x / 2;
			ty = target.y / 2;
			break;
		case TargetType::Id: {
			auto* ev = (m.loaded_map_id == Game_Map::GetMapId()) ? Game_Map::GetEvent(target.id) : nullptr;
			if (!ev) {
				return false;
			}
			tx = ev->GetX();
			ty = ev->GetY();
			break;
		}
		case TargetType::Var:
			tx = Main_Data::game_variables->Get(target.x);
			ty = Main_Data::game_variables->Get(target.y);
			break;
		case TargetType::Hero:
			return true;
	}

	int dx = std::abs(tx - hero_tx);
	int dy = std::abs(ty - hero_ty);
	if (m.map_loop_h && m.map_width > 0) {
		dx = std::min(dx, m.map_width - dx);
	}
	if (m.map_loop_v && m.map_height > 0) {
		dy = std::min(dy, m.map_height - dy);
	}

	return (dx * dx + dy * dy) <= (m.target_view_radius * m.target_view_radius);
}

uint8_t DynRpg::MinimapPlugin::CalcAlpha(const MinimapInstance& m, int part_alpha) const {
	const int master = std::clamp(m.alpha, 0, 255);
	const int part = std::clamp(part_alpha, 0, 255);
	return static_cast<uint8_t>((master * part) / 255);
}

uint32_t DynRpg::MinimapPlugin::ApplyPremultipliedAlpha(uint32_t src_pixel, uint8_t eff_alpha) {
	if (eff_alpha == 255) {
		return src_pixel;
	}
	if (eff_alpha == 0) {
		return 0;
	}

	const auto& fmt = Bitmap::pixel_format;
	uint8_t r = 0;
	uint8_t g = 0;
	uint8_t b = 0;
	uint8_t a = 0;
	fmt.uint32_to_rgba(src_pixel, r, g, b, a);

	const uint8_t out_r = static_cast<uint8_t>((r * eff_alpha) / 255);
	const uint8_t out_g = static_cast<uint8_t>((g * eff_alpha) / 255);
	const uint8_t out_b = static_cast<uint8_t>((b * eff_alpha) / 255);
	const uint8_t out_a = static_cast<uint8_t>((a * eff_alpha) / 255);
	return fmt.rgba_to_uint32_t(out_r, out_g, out_b, out_a);
}

void DynRpg::MinimapPlugin::DrawGlobe(MinimapInstance& m, Bitmap& dst) {
	if (!m.globe_surface || m.globe_lut.empty()) {
		BuildGlobeLut(m);
	}

	const uint8_t eff_map_alpha = CalcAlpha(m, m.map_alpha);
	const uint8_t eff_hero_alpha = CalcAlpha(m, m.hero_alpha);
	const uint8_t eff_box_alpha = CalcAlpha(m, m.box_alpha);
	const int base_void_alpha = (m.void_alpha >= 0) ? m.void_alpha : m.map_alpha;
	const uint8_t eff_void_alpha = CalcAlpha(m, (base_void_alpha * m.void_color.alpha) / 255);

	m.globe_surface->Clear();

	const int diameter = m.radius * 2;
	const int center_x = m.radius;
	const int center_y = m.radius;
	const bool is_current_map = (m.loaded_map_id == Game_Map::GetMapId());
	const int hero_u = (Main_Data::game_player->GetSpriteX() / TILE_SIZE + 8) >> 3;
	const int hero_v = (Main_Data::game_player->GetSpriteY() / TILE_SIZE + 16) >> 3;

	const int cam_u = m.custom_center ? (m.custom_center_x * 2) : hero_u;
	const int cam_v = m.custom_center ? (m.custom_center_y * 2) : hero_v;

	const int src_w = m.minimap->GetWidth();
	const int src_h = m.minimap->GetHeight();
	const bool loop_h = m.map_loop_h;
	const bool loop_v = m.map_loop_v;

	// 1. Project terrain (skip completely if both terrain and void are invisible)
	if (eff_map_alpha > 0 || eff_void_alpha > 0) {
		const auto* src_px = reinterpret_cast<const uint32_t*>(m.minimap->pixels());
		const int src_stride = m.minimap->pitch() / sizeof(uint32_t);
		auto* dst_px = reinterpret_cast<uint32_t*>(m.globe_surface->pixels());
		const int dst_stride = m.globe_surface->pitch() / sizeof(uint32_t);

		const uint32_t void_px = Bitmap::pixel_format.rgba_to_uint32_t(
			static_cast<uint8_t>((m.void_color.red * eff_void_alpha) / 255),
			static_cast<uint8_t>((m.void_color.green * eff_void_alpha) / 255),
			static_cast<uint8_t>((m.void_color.blue * eff_void_alpha) / 255),
			eff_void_alpha
		);

		for (int y = 0; y < diameter; ++y) {
			const auto* lut_row = &m.globe_lut[y * diameter];
			auto* out_row = dst_px + y * dst_stride;

			for (int x = 0; x < diameter; ++x) {
				if (!lut_row[x].valid) {
					continue;
				}

				int u = cam_u + lut_row[x].du;
				int v = cam_v + lut_row[x].dv;
				bool out_of_bounds = false;

				if (loop_h) {
					u = Utils::PositiveModulo(u, src_w);
				} else if (u < 0 || u >= src_w) {
					out_of_bounds = true;
				}

				if (loop_v) {
					v = Utils::PositiveModulo(v, src_h);
				} else if (v < 0 || v >= src_h) {
					out_of_bounds = true;
				}

				if (out_of_bounds) {
					out_row[x] = void_px;
				} else if (eff_map_alpha > 0) {
					out_row[x] = ApplyPremultipliedAlpha(src_px[v * src_stride + u], eff_map_alpha);
				}
			}
		}
	}

	// 2. Camera viewport box in center (if enabled)
	if (m.show_view_box && eff_box_alpha > 0) {
		const float screen_px_w = (static_cast<float>(Player::screen_width) / TILE_SIZE) * 2.0f;
		const float screen_px_h = (static_cast<float>(Player::screen_height) / TILE_SIZE) * 2.0f;

		const float angle_w = screen_px_w / m.globe_scale_u;
		const float angle_h = screen_px_h / m.globe_scale_v;

		const int box_w = std::max(2, static_cast<int>(2.0f * m.radius * std::sin(std::min(angle_w / 2.0f, static_cast<float>(M_PI / 2.0)))));
		const int box_h = std::max(2, static_cast<int>(2.0f * m.radius * std::sin(std::min(angle_h / 2.0f, static_cast<float>(M_PI / 2.0)))));

		const Rect box_rect(center_x - box_w / 2, center_y - box_h / 2, box_w, box_h);
		Color bcol = m.box_color;
		bcol.alpha = eff_box_alpha;

		m.globe_surface->FillRect(Rect(box_rect.x, box_rect.y, box_w, 1), bcol);
		m.globe_surface->FillRect(Rect(box_rect.x, box_rect.y + box_h - 1, box_w, 1), bcol);
		m.globe_surface->FillRect(Rect(box_rect.x, box_rect.y, 1, box_h), bcol);
		m.globe_surface->FillRect(Rect(box_rect.x + box_w - 1, box_rect.y, 1, box_h), bcol);
	}

	// 3. Projected target markers
	const int frame = Main_Data::game_system ? Main_Data::game_system->GetFrameCounter() : 0;
	const Rect globe_clip(0, 0, diameter, diameter);
	const int hero_tx = Main_Data::game_player->GetX();
	const int hero_ty = Main_Data::game_player->GetY();

	for (const auto& [name, target] : m.targets) {
		if (!IsTargetInViewRadius(m, target, hero_tx, hero_ty)) {
			continue;
		}
		if (target.flash && target.flash_period > 1) {
			if ((frame % target.flash_period) >= (target.flash_period / 2)) {
				continue;
			}
		}

		const uint8_t eff_target_alpha = CalcAlpha(m, target.alpha >= 0 ? target.alpha : m.target_alpha);
		const uint8_t eff_outline_alpha = target.outline
			? ((target.outline_alpha >= 0) ? CalcAlpha(m, target.outline_alpha) : eff_target_alpha)
			: 0;
		if (eff_target_alpha == 0 && eff_outline_alpha == 0) {
			continue;
		}

		int tu = 0;
		int tv = 0;
		bool valid = true;

		switch (target.type) {
			case TargetType::Coordinates:
				tu = target.x;
				tv = target.y;
				break;
			case TargetType::Id: {
				auto* ev = is_current_map ? Game_Map::GetEvent(target.id) : nullptr;
				if (!ev) {
					valid = false;
					break;
				}
				tu = (ev->GetSpriteX() / TILE_SIZE + 8) >> 3;
				tv = (ev->GetSpriteY() / TILE_SIZE + 16) >> 3;
				break;
			}
			case TargetType::Var:
				tu = 2 * Main_Data::game_variables->Get(target.x);
				tv = 2 * Main_Data::game_variables->Get(target.y);
				break;
			case TargetType::Hero:
				tu = hero_u;
				tv = hero_v;
				break;
		}

		if (!valid) {
			continue;
		}

		int du = tu - cam_u;
		int dv = tv - cam_v;
		if (loop_h) {
			du = Utils::PositiveModulo(du + src_w / 2, src_w) - src_w / 2;
		}
		if (loop_v) {
			dv = Utils::PositiveModulo(dv + src_h / 2, src_h) - src_h / 2;
		}

		const float lon = du / m.globe_scale_u;
		const float lat = -dv / m.globe_scale_v;

		if (std::abs(lon) < static_cast<float>(M_PI / 2.0) && std::abs(lat) < static_cast<float>(M_PI / 2.0)) {
			const int gx = static_cast<int>(m.radius + m.radius * std::sin(lon) * std::cos(lat));
			const int gy = static_cast<int>(m.radius - m.radius * std::sin(lat));

			if (gx >= 0 && gx < diameter && gy >= 0 && gy < diameter) {
				DrawTargetMarker(*m.globe_surface, m, gx - 1, gy - 1, target, eff_target_alpha, globe_clip);
			}
		}
	}

	// 4. Hero marker (only on current map; project if custom_center is active)
	if (is_current_map && eff_hero_alpha > 0) {
		auto draw_hero_at = [&](int px, int py) {
			if (m.hero_texture && m.hero_texture->GetWidth() > 0 && m.hero_texture->GetHeight() > 0) {
				const int hw = m.hero_texture->GetWidth();
				const int hh = m.hero_texture->GetHeight();
				m.globe_surface->Blit(px - hw / 2, py - hh / 2, *m.hero_texture, m.hero_texture->GetRect(), Opacity(eff_hero_alpha));
			} else {
				Color hcol = m.hero_color;
				hcol.alpha = eff_hero_alpha;
				m.globe_surface->FillRect(Rect(px - 1, py - 1, 2, 2), hcol);
			}
		};

		if (!m.custom_center) {
			draw_hero_at(center_x, center_y);
		} else {
			int du = hero_u - cam_u;
			int dv = hero_v - cam_v;
			if (loop_h) {
				du = Utils::PositiveModulo(du + src_w / 2, src_w) - src_w / 2;
			}
			if (loop_v) {
				dv = Utils::PositiveModulo(dv + src_h / 2, src_h) - src_h / 2;
			}

			const float lon = du / m.globe_scale_u;
			const float lat = -dv / m.globe_scale_v;

			if (std::abs(lon) < static_cast<float>(M_PI / 2.0) && std::abs(lat) < static_cast<float>(M_PI / 2.0)) {
				const int gx = static_cast<int>(m.radius + m.radius * std::sin(lon) * std::cos(lat));
				const int gy = static_cast<int>(m.radius - m.radius * std::sin(lat));

				if (gx >= 0 && gx < diameter && gy >= 0 && gy < diameter) {
					draw_hero_at(gx, gy);
				}
			}
		}
	}

	// 5. Blit with Opacity::Opaque() so master alpha is not applied twice
	const int offset_x = (m.wsize * 2 - diameter) / 2;
	const int offset_y = (m.hsize * 2 - diameter) / 2;
	dst.Blit(m.xnull + offset_x, m.ynull + offset_y, *m.globe_surface, m.globe_surface->GetRect(), Opacity::Opaque());
}

void DynRpg::MinimapPlugin::DrawMinimapRect(MinimapInstance& m, Bitmap& dst) {
	const int view_w = m.wsize * 2;
	const int view_h = m.hsize * 2;
	if (view_w <= 0 || view_h <= 0) {
		return;
	}

	const uint8_t eff_map_alpha = CalcAlpha(m, m.map_alpha);
	const uint8_t eff_hero_alpha = CalcAlpha(m, m.hero_alpha);

	const bool is_current_map = (m.loaded_map_id == Game_Map::GetMapId());
	const bool loop_h = m.map_loop_h;
	const bool loop_v = m.map_loop_v;

	const int map_px_w = m.minimap->GetWidth();
	const int map_px_h = m.minimap->GetHeight();
	if (map_px_w <= 0 || map_px_h <= 0) {
		return;
	}

	double eff_zoom = std::clamp(static_cast<double>(m.zoom), 0.05, 16.0);
	double src_span_w = static_cast<double>(view_w) / eff_zoom;
	double src_span_h = static_cast<double>(view_h) / eff_zoom;

	if (m.zoom_fit) {
		const double zx = static_cast<double>(view_w) / static_cast<double>(map_px_w);
		const double zy = static_cast<double>(view_h) / static_cast<double>(map_px_h);
		if (zx <= zy) {
			eff_zoom = zx;
			src_span_w = static_cast<double>(map_px_w);
			src_span_h = static_cast<double>(view_h) / eff_zoom;
		} else {
			eff_zoom = zy;
			src_span_w = static_cast<double>(view_w) / eff_zoom;
			src_span_h = static_cast<double>(map_px_h);
		}
	}

	const bool fits_h = m.zoom_fit || src_span_w >= static_cast<double>(map_px_w) - 1e-4;
	const bool fits_v = m.zoom_fit || src_span_h >= static_cast<double>(map_px_h) - 1e-4;

	// Subtract the RPG_RT sprite center offset in map space before scaling by eff_zoom
	const int hero_mx = ((Main_Data::game_player->GetSpriteX() / TILE_SIZE + 8) >> 3) - 1;
	const int hero_my = ((Main_Data::game_player->GetSpriteY() / TILE_SIZE + 16) >> 3) - 2;

	const int cam_mx = m.custom_center ? (m.custom_center_x * 2) : hero_mx;
	const int cam_my = m.custom_center ? (m.custom_center_y * 2) : hero_my;

	double srcx = 0.0;
	double srcy = 0.0;

	if (fits_h) {
		srcx = (static_cast<double>(map_px_w) - src_span_w) / 2.0;
	} else if (loop_h) {
		srcx = std::fmod(static_cast<double>(cam_mx) - src_span_w / 2.0, static_cast<double>(map_px_w));
		if (srcx < 0.0) {
			srcx += static_cast<double>(map_px_w);
		}
	} else {
		srcx = std::clamp(static_cast<double>(cam_mx) - src_span_w / 2.0, 0.0, static_cast<double>(map_px_w) - src_span_w);
	}

	if (fits_v) {
		srcy = (static_cast<double>(map_px_h) - src_span_h) / 2.0;
	} else if (loop_v) {
		srcy = std::fmod(static_cast<double>(cam_my) - src_span_h / 2.0, static_cast<double>(map_px_h));
		if (srcy < 0.0) {
			srcy += static_cast<double>(map_px_h);
		}
	} else {
		srcy = std::clamp(static_cast<double>(cam_my) - src_span_h / 2.0, 0.0, static_cast<double>(map_px_h) - src_span_h);
	}

	if (eff_map_alpha > 0) {
		if (!m.zoom_fit && eff_zoom == 1.0) {
			const int isrcx = static_cast<int>(srcx);
			const int isrcy = static_cast<int>(srcy);

			auto blit_wrapped = [&](int sx, int sy, int dw, int dh, int dx, int dy) {
				if (dw <= 0 || dh <= 0) {
					return;
				}
				const Rect srect(sx, sy, dw, dh);
				dst.Blit(m.xnull + dx, m.ynull + dy, *m.minimap, srect, Opacity(eff_map_alpha));
			};

			const int w1 = (loop_h && !fits_h && isrcx + view_w > map_px_w) ? (map_px_w - isrcx) : std::min(view_w, map_px_w - std::max(0, isrcx));
			const int w2 = view_w - w1;
			const int h1 = (loop_v && !fits_v && isrcy + view_h > map_px_h) ? (map_px_h - isrcy) : std::min(view_h, map_px_h - std::max(0, isrcy));
			const int h2 = view_h - h1;

			const int ox = fits_h ? static_cast<int>(-srcx) : 0;
			const int oy = fits_v ? static_cast<int>(-srcy) : 0;

			blit_wrapped(std::max(0, isrcx), std::max(0, isrcy), w1, h1, ox, oy);
			if (loop_h && !fits_h && w2 > 0) {
				blit_wrapped(0, std::max(0, isrcy), w2, h1, ox + w1, oy);
			}
			if (loop_v && !fits_v && h2 > 0) {
				blit_wrapped(std::max(0, isrcx), 0, w1, h2, ox, oy + h1);
				if (loop_h && !fits_h && w2 > 0) {
					blit_wrapped(0, 0, w2, h2, ox + w1, oy + h1);
				}
			}
		} else {
			if (!m.rect_surface || m.rect_surface->GetWidth() != view_w || m.rect_surface->GetHeight() != view_h) {
				m.rect_surface = Bitmap::Create(view_w, view_h, true);
			}
			m.rect_surface->Clear();

			const auto* src_px = reinterpret_cast<const uint32_t*>(m.minimap->pixels());
			const int src_stride = m.minimap->pitch() / sizeof(uint32_t);
			auto* dst_px = reinterpret_cast<uint32_t*>(m.rect_surface->pixels());
			const int dst_stride = m.rect_surface->pitch() / sizeof(uint32_t);
			const double inv_zoom = 1.0 / eff_zoom;

			for (int y = 0; y < view_h; ++y) {
				int v = static_cast<int>(srcy + y * inv_zoom);
				if (loop_v && !fits_v) {
					v = Utils::PositiveModulo(v, map_px_h);
				} else if (v < 0 || v >= map_px_h) {
					continue;
				}

				const auto* src_row = src_px + v * src_stride;
				auto* out_row = dst_px + y * dst_stride;

				for (int x = 0; x < view_w; ++x) {
					int u = static_cast<int>(srcx + x * inv_zoom);
					if (loop_h && !fits_h) {
						u = Utils::PositiveModulo(u, map_px_w);
					} else if (u < 0 || u >= map_px_w) {
						continue;
					}

					out_row[x] = src_row[u];
				}
			}

			dst.Blit(m.xnull, m.ynull, *m.rect_surface, m.rect_surface->GetRect(), Opacity(eff_map_alpha));
		}
	}

	auto map_to_view = [&](int mx, int my, int& out_x, int& out_y) {
		double dx = static_cast<double>(mx) - srcx;
		double dy = static_cast<double>(my) - srcy;
		if (loop_h && !fits_h) {
			dx = std::fmod(dx, static_cast<double>(map_px_w));
			if (dx < 0.0) {
				dx += static_cast<double>(map_px_w);
			}
		}
		if (loop_v && !fits_v) {
			dy = std::fmod(dy, static_cast<double>(map_px_h));
			if (dy < 0.0) {
				dy += static_cast<double>(map_px_h);
			}
		}
		out_x = static_cast<int>(dx * eff_zoom);
		out_y = static_cast<int>(dy * eff_zoom);
	};

	// Markers
	const int frame = Main_Data::game_system ? Main_Data::game_system->GetFrameCounter() : 0;
	const Rect view_clip(m.xnull, m.ynull, view_w, view_h);
	const int hero_tx = Main_Data::game_player->GetX();
	const int hero_ty = Main_Data::game_player->GetY();

	for (const auto& [name, target] : m.targets) {
		if (!IsTargetInViewRadius(m, target, hero_tx, hero_ty)) {
			continue;
		}
		if (target.flash && target.flash_period > 1) {
			if ((frame % target.flash_period) >= (target.flash_period / 2)) {
				continue;
			}
		}

		const uint8_t eff_target_alpha = CalcAlpha(m, target.alpha >= 0 ? target.alpha : m.target_alpha);
		const uint8_t eff_outline_alpha = target.outline
			? ((target.outline_alpha >= 0) ? CalcAlpha(m, target.outline_alpha) : eff_target_alpha)
			: 0;
		if (eff_target_alpha == 0 && eff_outline_alpha == 0) {
			continue;
		}

		int tx = 0;
		int ty = 0;
		bool valid = true;

		switch (target.type) {
			case TargetType::Coordinates:
				tx = target.x;
				ty = target.y;
				break;
			case TargetType::Id: {
				auto* ev = is_current_map ? Game_Map::GetEvent(target.id) : nullptr;
				if (!ev) {
					valid = false;
					break;
				}
				tx = ((ev->GetSpriteX() / TILE_SIZE + 8) >> 3) - 1;
				ty = ((ev->GetSpriteY() / TILE_SIZE + 16) >> 3) - 2;
				break;
			}
			case TargetType::Var:
				tx = 2 * Main_Data::game_variables->Get(target.x);
				ty = 2 * Main_Data::game_variables->Get(target.y);
				break;
			case TargetType::Hero:
				tx = hero_mx;
				ty = hero_my;
				break;
		}

		if (!valid) {
			continue;
		}

		int draw_x = 0;
		int draw_y = 0;
		map_to_view(tx, ty, draw_x, draw_y);

		if (draw_x >= 0 && draw_x < view_w && draw_y >= 0 && draw_y < view_h) {
			DrawTargetMarker(dst, m, m.xnull + draw_x, m.ynull + draw_y, target, eff_target_alpha, view_clip);
		}
	}

	// Hero marker (only on current map)
	if (is_current_map && eff_hero_alpha > 0) {
		int hx = 0;
		int hy = 0;
		map_to_view(hero_mx, hero_my, hx, hy);

		if (m.hero_texture && m.hero_texture->GetWidth() > 0 && m.hero_texture->GetHeight() > 0) {
			const int hw = m.hero_texture->GetWidth();
			const int hh = m.hero_texture->GetHeight();
			dst.SetClipRect(view_clip);
			dst.Blit(m.xnull + hx + 1 - hw / 2, m.ynull + hy + 1 - hh / 2, *m.hero_texture, m.hero_texture->GetRect(), Opacity(eff_hero_alpha));
			dst.ResetClipRect();
		} else {
			Rect hrect(m.xnull + hx, m.ynull + hy, 2, 2);
			hrect.Adjust(view_clip);
			if (!hrect.IsEmpty()) {
				Color hcol = m.hero_color;
				hcol.alpha = eff_hero_alpha;
				dst.FillRect(hrect, hcol);
			}
		}
	}
}

void DynRpg::MinimapPlugin::DrawTargetMarker(Bitmap& dst, const MinimapInstance& m, int dx, int dy, const Target& target, uint8_t eff_target_alpha, const Rect& clip_rect) const {
	auto draw_clipped = [&](Rect r, const Color& col) {
		r.Adjust(clip_rect);
		if (!r.IsEmpty()) {
			dst.FillRect(r, col);
		}
	};

	if (target.texture && target.texture->GetWidth() > 0 && target.texture->GetHeight() > 0) {
		const int tw = target.texture->GetWidth();
		const int th = target.texture->GetHeight();
		const int tx = dx + 1 - tw / 2;
		const int ty = dy + 1 - th / 2;

		if (eff_target_alpha > 0) {
			dst.SetClipRect(clip_rect);
			dst.Blit(tx, ty, *target.texture, target.texture->GetRect(), Opacity(eff_target_alpha));
			dst.ResetClipRect();
		}

		if (target.outline) {
			const uint8_t eff_outline_alpha = (target.outline_alpha >= 0)
				? CalcAlpha(m, target.outline_alpha)
				: eff_target_alpha;
			if (eff_outline_alpha > 0) {
				Color ocol = target.outline_color;
				ocol.alpha = eff_outline_alpha;

				draw_clipped(Rect(tx - 1, ty - 1, tw + 2, 1), ocol);
				draw_clipped(Rect(tx - 1, ty + th, tw + 2, 1), ocol);
				draw_clipped(Rect(tx - 1, ty, 1, th), ocol);
				draw_clipped(Rect(tx + tw, ty, 1, th), ocol);
			}
		}
		return;
	}

	// Core 2x2 marker
	if (eff_target_alpha > 0) {
		Color tcol = target.color;
		tcol.alpha = eff_target_alpha;
		draw_clipped(Rect(dx, dy, 2, 2), tcol);
	}

	// Single pixel-wide border around the 2x2 marker (no overlapping corners)
	if (target.outline) {
		const uint8_t eff_outline_alpha = (target.outline_alpha >= 0)
			? CalcAlpha(m, target.outline_alpha)
			: eff_target_alpha;
		if (eff_outline_alpha > 0) {
			Color ocol = target.outline_color;
			ocol.alpha = eff_outline_alpha;

			draw_clipped(Rect(dx - 1, dy - 1, 4, 1), ocol);
			draw_clipped(Rect(dx - 1, dy + 2, 4, 1), ocol);
			draw_clipped(Rect(dx - 1, dy, 1, 2), ocol);
			draw_clipped(Rect(dx + 2, dy, 1, 2), ocol);
		}
	}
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
	if (Scene::instance && Scene::instance->type == Scene::Map) {
		map_scene = Scene::instance;
	}
	auto scene = map_scene.lock();
	if (!scene || DrawableMgr::GetLocalListPtr() != &scene->GetDrawableList()) {
		return;
	}

	for (auto& [name, m] : minimaps) {
		if (!m.minimap) {
			continue;
		}
		if (m.shape == MinimapShape::Globe) {
			DrawGlobe(m, dst);
		} else {
			DrawMinimapRect(m, dst);
		}
	}
}

bool DynRpg::MinimapPlugin::Invoke(std::string_view func, dyn_arg_list args, bool& /*do_yield*/, Game_Interpreter* /*interpreter*/) {
	bool okay = false;

	if (func == "select_minimap") {
		if (args.empty() || args[0].empty()) {
			active_minimap = "default";
		} else {
			active_minimap = Utils::LowerCase(Utils::TrimWhitespace(args[0]));
		}
		minimaps[active_minimap];
		return true;
	}

	if (func == "destroy_all_minimaps") {
		DestroyAllMinimaps();
		return true;
	}

	if (func == "destroy_minimap") {
		std::string name = active_minimap;
		if (!args.empty() && !args[0].empty()) {
			name = Utils::LowerCase(Utils::TrimWhitespace(args[0]));
		}
		DestroyMinimap(name);
		return true;
	}

	if (func == "is_minimap") {
		int switch_id = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (okay) {
			std::string name = active_minimap;
			if (args.size() >= 2 && !args[1].empty()) {
				name = Utils::LowerCase(Utils::TrimWhitespace(args[1]));
			}
			auto it = minimaps.find(name);
			const bool exists = (it != minimaps.end() && static_cast<bool>(it->second.minimap));
			Main_Data::game_switches->Set(switch_id, exists);
		}
		return true;
	}

	if (func == "make_minimap") {
		if (!args.empty() && !args[0].empty()) {
			active_minimap = Utils::LowerCase(Utils::TrimWhitespace(args[0]));
		}
		auto& m = Active();
		if (!m.minimap) {
			if (m.tiles.empty()) {
				LoadMap(m);
			}
			DrawMap(m);
			if (m.zoom_fit && m.shape == MinimapShape::Globe) {
				BuildGlobeLut(m);
			}
		}
		return true;
	}

	auto& m = Active();

	if (func == "load_map") {
		int map_id = 0;
		if (!args.empty() && !args[0].empty()) {
			map_id = DynRpg::ParseArg<int>(func, args, 0, &okay);
			if (!okay) {
				return true;
			}
		}
		LoadMap(m, map_id);
		if (m.minimap) {
			DrawMap(m);
			if (m.zoom_fit && m.shape == MinimapShape::Globe) {
				BuildGlobeLut(m);
			}
		}
		return true;
	}

	if (func == "make_target") {
		auto name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (okay && m.targets.find(name) == m.targets.end()) {
			m.targets.emplace(std::move(name), Target{});
		}
		return true;
	}

	if (func == "destroy_target") {
		auto name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (okay) {
			m.targets.erase(name);
		}
		return true;
	}

	if (func == "set_hero_color") {
		if (args.size() >= 4 && !args[3].empty()) {
			auto [r, g, b] = DynRpg::ParseArgs<int, int, int>(func, args, 1, &okay);
			if (okay) {
				m.hero_color = Color(r, g, b, 255);
			}
		} else if (args.size() >= 3 && !args[2].empty()) {
			auto [r, g, b] = DynRpg::ParseArgs<int, int, int>(func, args, 0, &okay);
			if (okay) {
				m.hero_color = Color(r, g, b, 255);
			}
		} else if (args.size() >= 2 && args[0].empty() && !args[1].empty()) {
			auto col_name = DynRpg::ParseArg<std::string>(func, args, 1, &okay);
			if (okay) {
				m.hero_color = ParseNamedColor(col_name);
			}
		} else if (!args.empty()) {
			auto col_name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
			if (okay) {
				m.hero_color = ParseNamedColor(col_name);
			}
		}
		return true;
	}

	if (func == "set_terrain_color") {
		int terrain_id = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (!okay || terrain_id <= 0) {
			return true;
		}

		if (args.size() >= 4 && !args[3].empty()) {
			auto [r, g, b] = DynRpg::ParseArgs<int, int, int>(func, args, 1, &okay);
			if (okay) {
				m.terrain_colors[terrain_id] = Color(r, g, b, 255);
				if (args.size() >= 5 && !args[4].empty()) {
					int a = DynRpg::ParseArg<int>(func, args, 4, &okay);
					if (okay) {
						m.terrain_alphas[terrain_id] = std::clamp(a, 0, 255);
					}
				}
			}
		} else if (args.size() >= 2) {
			auto col_name = DynRpg::ParseArg<std::string>(func, args, 1, &okay);
			if (okay) {
				if (Utils::LowerCase(col_name) == "transparent") {
					m.terrain_alphas[terrain_id] = 0;
				} else {
					m.terrain_colors[terrain_id] = ParseNamedColor(col_name);
					if (args.size() >= 3 && !args[2].empty()) {
						int a = DynRpg::ParseArg<int>(func, args, 2, &okay);
						if (okay) {
							m.terrain_alphas[terrain_id] = std::clamp(a, 0, 255);
						}
					}
				}
			}
		}

		if (m.minimap) {
			DrawMap(m);
		}
		return true;
	}

	if (func == "clear_terrain_colors") {
		m.terrain_colors.clear();
		if (m.minimap) {
			DrawMap(m);
		}
		return true;
	}

	if (func == "set_terrain_alpha") {
		int terrain_id = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (!okay || terrain_id <= 0 || args.size() < 2 || args[1].empty()) {
			return true;
		}

		const std::string val = Utils::LowerCase(Utils::TrimWhitespace(args[1]));
		if (val == "default" || val == "reset") {
			m.terrain_alphas.erase(terrain_id);
		} else {
			int a = DynRpg::ParseArg<int>(func, args, 1, &okay);
			if (!okay) {
				return true;
			}
			if (a < 0) {
				m.terrain_alphas.erase(terrain_id);
			} else {
				m.terrain_alphas[terrain_id] = std::clamp(a, 0, 255);
			}
		}

		if (m.minimap) {
			DrawMap(m);
		}
		return true;
	}

	if (func == "clear_terrain_alphas") {
		m.terrain_alphas.clear();
		if (m.minimap) {
			DrawMap(m);
		}
		return true;
	}

	if (func == "set_target_color") {
		auto name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (!okay) {
			return true;
		}
		auto it = m.targets.find(name);
		if (it == m.targets.end()) {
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
		auto it = m.targets.find(name);
		if (it == m.targets.end()) {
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

	if (func == "flash_target" || func == "set_target_flash") {
		auto name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (!okay) {
			return true;
		}
		auto it = m.targets.find(name);
		if (it == m.targets.end()) {
			return true;
		}

		if (args.size() < 2 || args[1].empty()) {
			it->second.flash = true;
			return true;
		}

		const std::string mode = Utils::LowerCase(args[1]);
		if (mode == "true" || mode == "on") {
			it->second.flash = true;
		} else if (mode == "false" || mode == "off") {
			it->second.flash = false;
			return true;
		} else {
			int val = DynRpg::ParseArg<int>(func, args, 1, &okay);
			if (!okay) {
				return true;
			}
			if (val <= 0) {
				it->second.flash = false;
				return true;
			}
			it->second.flash = true;
			if (val >= 2) {
				it->second.flash_period = val;
			}
		}

		if (args.size() >= 3 && !args[2].empty()) {
			int period = DynRpg::ParseArg<int>(func, args, 2, &okay);
			if (okay && period >= 2) {
				it->second.flash_period = period;
			}
		}
		return true;
	}

	if (func == "target_outline" || func == "set_target_outline") {
		auto name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (!okay) {
			return true;
		}
		auto it = m.targets.find(name);
		if (it == m.targets.end()) {
			return true;
		}

		if (args.size() < 2 || args[1].empty()) {
			it->second.outline = true;
			return true;
		}

		if (args.size() >= 4 && !args[3].empty()) {
			auto [r, g, b] = DynRpg::ParseArgs<int, int, int>(func, args, 1, &okay);
			if (okay) {
				it->second.outline = true;
				it->second.outline_color = Color(r, g, b, 255);
				if (args.size() >= 5 && !args[4].empty()) {
					int a = DynRpg::ParseArg<int>(func, args, 4, &okay);
					if (okay) {
						it->second.outline_alpha = (a < 0) ? -1 : std::clamp(a, 0, 255);
					}
				}
			}
		} else {
			const std::string mode = Utils::LowerCase(args[1]);
			if (mode == "false" || mode == "off" || mode == "none" || mode == "0") {
				it->second.outline = false;
			} else if (mode == "true" || mode == "on" || mode == "1") {
				it->second.outline = true;
			} else {
				it->second.outline = true;
				it->second.outline_color = ParseNamedColor(mode);
			}
		}
		return true;
	}

	if (func == "set_void_color") {
		if (args.size() >= 3 && !args[2].empty()) {
			auto [r, g, b] = DynRpg::ParseArgs<int, int, int>(func, args, 0, &okay);
			if (okay) {
				m.void_color = Color(r, g, b, 255);
			}
		} else if (!args.empty()) {
			auto col_name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
			if (okay) {
				if (Utils::LowerCase(col_name) == "transparent") {
					m.void_color = Color(0, 0, 0, 0);
				} else {
					m.void_color = ParseNamedColor(col_name);
				}
			}
		}
		return true;
	}

	if (func == "set_alpha") {
		int a = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (okay) {
			m.alpha = std::clamp(a, 0, 255);
		}
		return true;
	}

	if (func == "set_size") {
		if (args.empty()) {
			return true;
		}

		const auto dot_pos = args[0].find('.');
		if (args.size() == 1 && dot_pos != std::string::npos) {
			m.wsize = std::max(1, std::atoi(args[0].substr(0, dot_pos).c_str()));
			m.hsize = std::max(1, std::atoi(args[0].substr(dot_pos + 1).c_str()));
		} else {
			bool w_okay = false;
			int w = DynRpg::ParseArg<int>(func, args, 0, &w_okay);
			if (!w_okay) {
				return true;
			}
			m.wsize = std::max(1, w);

			if (args.size() > 1 && !args[1].empty()) {
				bool h_okay = false;
				int h = DynRpg::ParseArg<int>(func, args, 1, &h_okay);
				if (h_okay) {
					m.hsize = std::max(1, h);
				} else {
					m.hsize = m.wsize;
				}
			} else {
				m.hsize = m.wsize;
			}
		}

		m.radius = std::min(m.wsize, m.hsize);
		BuildGlobeLut(m);
		return true;
	}

	if (func == "set_position") {
		auto [x, y] = DynRpg::ParseArgs<int, int>(func, args, 0, &okay);
		if (okay) {
			m.xnull = x;
			m.ynull = y;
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
			m.fgcolor = Color(fr, fg, fb, 255);
			m.bgcolor = Color(br, bg, bb, 255);
		} else {
			auto [fg_name, bg_name] = DynRpg::ParseArgs<std::string, std::string>(func, args, 0, &okay);
			if (!okay) {
				return true;
			}
			m.fgcolor = ParseNamedColor(fg_name);
			m.bgcolor = ParseNamedColor(bg_name);
		}

		if (m.minimap) {
			DrawMap(m);
		}
		return true;
	}

	if (func == "set_shape") {
		auto shape_name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (okay) {
			std::string lower = Utils::LowerCase(shape_name);
			if (lower == "globe" || lower == "sphere") {
				m.shape = MinimapShape::Globe;
				BuildGlobeLut(m);
			} else {
				m.shape = MinimapShape::Rectangle;
			}
		}
		return true;
	}

	if (func == "set_radius") {
		int r = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (okay && r > 0) {
			m.radius = r;
			BuildGlobeLut(m);
		}
		return true;
	}

	if (func == "set_view_box" || func == "show_view_box") {
		if (args.empty()) {
			m.show_view_box = true;
		} else {
			auto val = Utils::LowerCase(DynRpg::ParseArg<std::string>(func, args, 0, &okay));
			m.show_view_box = (val == "1" || val == "true" || val == "on");
		}
		return true;
	}

	if (func == "set_box_color") {
		if (args.size() >= 3 && !args[2].empty()) {
			auto [r, g, b] = DynRpg::ParseArgs<int, int, int>(func, args, 0, &okay);
			if (okay) {
				m.box_color = Color(r, g, b, 255);
			}
		} else if (!args.empty()) {
			auto col_name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
			if (okay) {
				m.box_color = ParseNamedColor(col_name);
			}
		}
		return true;
	}

	if (func == "set_map_alpha") {
		int a = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (okay) {
			m.map_alpha = std::clamp(a, 0, 255);
		}
		return true;
	}

	if (func == "set_hero_alpha") {
		int a = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (okay) {
			m.hero_alpha = std::clamp(a, 0, 255);
		}
		return true;
	}

	if (func == "set_target_alpha") {
		if (args.size() >= 2 && !args[1].empty()) {
			auto name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
			if (!okay) {
				return true;
			}
			auto it = m.targets.find(name);
			if (it == m.targets.end()) {
				return true;
			}
			if (Utils::LowerCase(args[1]) == "default") {
				it->second.alpha = -1;
			} else {
				int a = DynRpg::ParseArg<int>(func, args, 1, &okay);
				if (okay) {
					it->second.alpha = (a < 0) ? -1 : std::clamp(a, 0, 255);
				}
			}
		} else {
			int a = DynRpg::ParseArg<int>(func, args, 0, &okay);
			if (okay) {
				m.target_alpha = std::clamp(a, 0, 255);
			}
		}
		return true;
	}

	if (func == "set_box_alpha") {
		int a = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (okay) {
			m.box_alpha = std::clamp(a, 0, 255);
		}
		return true;
	}

	if (func == "set_void_alpha") {
		if (!args.empty() && Utils::LowerCase(args[0]) == "default") {
			m.void_alpha = -1;
		} else {
			int a = DynRpg::ParseArg<int>(func, args, 0, &okay);
			if (okay) {
				m.void_alpha = (a < 0) ? -1 : std::clamp(a, 0, 255);
			}
		}
		return true;
	}

	if (func == "set_zoom") {
		if (args.empty()) {
			return true;
		}

		const std::string mode = Utils::LowerCase(Utils::TrimWhitespace(args[0]));
		if (mode == "fit") {
			m.zoom_fit = true;
		} else if (mode == "reset" || mode == "default") {
			m.zoom_fit = false;
			m.zoom = 1.0f;
		} else {
			float z = DynRpg::ParseArg<float>(func, args, 0, &okay);
			if (!okay || z <= 0.0f) {
				return true;
			}
			m.zoom_fit = false;
			m.zoom = std::clamp(z, 0.05f, 16.0f);
		}

		if (m.shape == MinimapShape::Globe) {
			BuildGlobeLut(m);
		}
		return true;
	}

	if (func == "shift_map") {
		if (!args.empty() && Utils::LowerCase(Utils::TrimWhitespace(args[0])) == "reset") {
			m.custom_center = false;
			return true;
		}

		auto [dx, dy] = DynRpg::ParseArgs<int, int>(func, args, 0, &okay);
		if (okay) {
			if (!m.custom_center) {
				m.custom_center_x = Main_Data::game_player->GetX();
				m.custom_center_y = Main_Data::game_player->GetY();
				m.custom_center = true;
			}
			m.custom_center_x += dx;
			m.custom_center_y += dy;
		}
		return true;
	}

	if (func == "center_map") {
		auto [cx, cy] = DynRpg::ParseArgs<int, int>(func, args, 0, &okay);
		if (okay) {
			m.custom_center = true;
			m.custom_center_x = cx;
			m.custom_center_y = cy;
		}
		return true;
	}

	if (func == "snap_to_player" || func == "reset_map_center") {
		m.custom_center = false;
		return true;
	}

	if (func == "set_map_texture" || func == "clear_map_texture") {
		if (func == "clear_map_texture" || args.empty() || args[0].empty() ||
			Utils::LowerCase(args[0]) == "none" || Utils::LowerCase(args[0]) == "false") {
			m.map_texture.reset();
		} else {
			m.map_texture = Cache::Picture(args[0], true);
		}

		if (m.minimap) {
			DrawMap(m);
		}
		return true;
	}

	if (func == "set_hero_texture" || func == "clear_hero_texture") {
		if (func == "clear_hero_texture" || args.empty() || args[0].empty() ||
			Utils::LowerCase(args[0]) == "none" || Utils::LowerCase(args[0]) == "false") {
			m.hero_texture.reset();
		} else {
			m.hero_texture = Cache::Picture(args[0], true);
		}
		return true;
	}

	if (func == "set_target_texture") {
		auto name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (!okay) {
			return true;
		}
		auto it = m.targets.find(name);
		if (it == m.targets.end()) {
			return true;
		}

		if (args.size() < 2 || args[1].empty() ||
			Utils::LowerCase(args[1]) == "none" || Utils::LowerCase(args[1]) == "false") {
			it->second.texture.reset();
		} else {
			it->second.texture = Cache::Picture(args[1], true);
		}
		return true;
	}

	if (func == "set_terrain_texture") {
		int terrain_id = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (!okay || terrain_id <= 0) {
			return true;
		}

		if (args.size() < 2 || args[1].empty() ||
			Utils::LowerCase(args[1]) == "none" || Utils::LowerCase(args[1]) == "false") {
			m.terrain_textures.erase(terrain_id);
		} else {
			m.terrain_textures[terrain_id] = Cache::Picture(args[1], true);
		}

		if (m.minimap) {
			DrawMap(m);
		}
		return true;
	}

	if (func == "clear_terrain_textures") {
		m.terrain_textures.clear();
		if (m.minimap) {
			DrawMap(m);
		}
		return true;
	}

	if (func == "set_fog") {
		if (args.empty()) {
			m.fog_enabled = true;
		} else {
			const std::string mode = Utils::LowerCase(Utils::TrimWhitespace(args[0]));
			m.fog_enabled = (mode == "true" || mode == "on" || mode == "1");
		}
		if (m.fog_enabled && m.loaded_map_id == Game_Map::GetMapId() && Main_Data::game_player) {
			RevealFog(m, Main_Data::game_player->GetX(), Main_Data::game_player->GetY());
		} else if (m.minimap) {
			DrawMap(m);
		}
		return true;
	}

	if (func == "set_fog_radius") {
		int r = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (okay && r >= 0) {
			m.fog_radius = r;
			if (m.fog_enabled && m.loaded_map_id == Game_Map::GetMapId() && Main_Data::game_player) {
				RevealFog(m, Main_Data::game_player->GetX(), Main_Data::game_player->GetY());
			}
		}
		return true;
	}

	if (func == "set_fog_color") {
		if (args.size() >= 3 && !args[2].empty()) {
			auto [r, g, b] = DynRpg::ParseArgs<int, int, int>(func, args, 0, &okay);
			if (okay) {
				m.fog_color = Color(r, g, b, 255);
			}
		} else if (!args.empty()) {
			auto col_name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
			if (okay) {
				m.fog_color = (Utils::LowerCase(col_name) == "transparent")
					? Color(0, 0, 0, 0)
					: ParseNamedColor(col_name);
			}
		}
		if (m.minimap && m.fog_enabled) {
			DrawMap(m);
		}
		return true;
	}

	if (func == "set_target_radius") {
		if (!args.empty() && Utils::LowerCase(Utils::TrimWhitespace(args[0])) == "none") {
			m.target_view_radius = -1;
		} else {
			int r = DynRpg::ParseArg<int>(func, args, 0, &okay);
			if (okay) {
				m.target_view_radius = (r < 0) ? -1 : r;
			}
		}
		return true;
	}

	if (func == "set_target_ignore_radius") {
		auto name = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (!okay) {
			return true;
		}
		auto it = m.targets.find(name);
		if (it == m.targets.end()) {
			return true;
		}
		if (args.size() < 2 || args[1].empty()) {
			it->second.ignore_radius = true;
		} else {
			const std::string val = Utils::LowerCase(Utils::TrimWhitespace(args[1]));
			it->second.ignore_radius = (val == "true" || val == "on" || val == "1");
		}
		return true;
	}

	return false;
}
