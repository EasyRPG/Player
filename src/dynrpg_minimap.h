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
#ifndef EP_DYNRPG_MINIMAP_H
#define EP_DYNRPG_MINIMAP_H

#include "bitmap.h"
#include "color.h"
#include "drawable.h"
#include "game_dynrpg.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

class Scene;

namespace DynRpg {

class MinimapPlugin : public DynRpgPlugin, public Drawable {
public:
	static constexpr char dll_name[] = "minimap";

	MinimapPlugin(Game_DynRpg& instance);
	~MinimapPlugin() override;

	bool Invoke(std::string_view func, dyn_arg_list args, bool& do_yield, Game_Interpreter* interpreter) override;
	void OnNewGame() override;
	void OnLoadGame() override;
	void OnFrame(Scene::SceneType scene) override;
	void Draw(Bitmap& dst) override;
	std::vector<uint8_t> Save() override;
	void Load(const std::vector<uint8_t>& data) override;

private:
	enum class TargetType {
		Id = 0,
		Var = 1,
		Coordinates = 2,
		Hero = 3
	};

	enum class MinimapShape {
		Rectangle,
		Circle,
		Globe
	};

	struct GlobeLutEntry {
		int16_t du = 0;
		int16_t dv = 0;
		bool valid = false;
	};

	struct Target {
		int x = 0;
		int y = 0;
		int id = 0;
		int alpha = -1; // -1 = inherit global target_alpha
		bool outline = false;
		Color outline_color = Color(255, 0, 0, 255);
		int outline_alpha = -1; // -1 = follow target's effective alpha
		bool flash = false;
		int flash_period = 30;
		bool ignore_radius = false;
		BitmapRef texture; // Optional custom icon (e.g. red X)
		TargetType type = TargetType::Coordinates;
		Color color = Color(255, 255, 255, 255);
	};

	struct MinimapInstance {
		float zoom = 1.0f;
		bool zoom_fit = false;
		float globe_scale_u = 1.0f;
		float globe_scale_v = 1.0f;
		BitmapRef rect_surface;

		BitmapRef map_texture;
		BitmapRef hero_texture;
		std::map<int, BitmapRef> terrain_textures;

		int alpha = 230;        // Master alpha (legacy @set_alpha)
		int map_alpha = 255;    // Terrain layer alpha
		int hero_alpha = 255;   // Hero marker alpha
		int target_alpha = 255; // Default target marker alpha
		int box_alpha = 255;    // Camera viewport box alpha
		int void_alpha = -1;    // Non-looping border void alpha (-1 = follow map_alpha)

		Color void_color = Color(0, 0, 0, 255);

		int loaded_map_id = 0;
		bool map_loop_h = false;
		bool map_loop_v = false;

		bool show_view_box = false;
		Color box_color = Color(0, 0, 0, 255);

		bool fog_enabled = false;
		int fog_radius = 3;
		Color fog_color = Color(0, 0, 0, 255);
		int target_view_radius = -1; // -1 = unlimited

		std::map<std::string, Target> targets;
		std::vector<uint8_t> tiles;
		std::vector<int> terrains;
		std::map<int, Color> terrain_colors;
		std::map<int, int> terrain_alphas;
		BitmapRef minimap;

		MinimapShape shape = MinimapShape::Rectangle;
		int radius = 40;
		BitmapRef globe_surface;
		std::vector<GlobeLutEntry> globe_lut;

		int map_width = 0;
		int map_height = 0;

		int xnull = 234;
		int ynull = 5;
		int wsize = 40;
		int hsize = 30;

		bool custom_center = false;
		int custom_center_x = 0; // In tiles
		int custom_center_y = 0; // In tiles

		Color fgcolor = Color(100, 140, 235, 255);
		Color bgcolor = Color(100, 215, 235, 255);
		Color hero_color = Color(255, 0, 0, 255);
	};

	MinimapInstance& Active();
	void DestroyAllMinimaps();
	void DestroyMinimap(const std::string& name);

	void LoadMap(MinimapInstance& m, int map_id = 0);
	void DrawMap(MinimapInstance& m);
	void BuildGlobeLut(MinimapInstance& m);
	void DrawGlobe(MinimapInstance& m, Bitmap& dst);
	void DrawMinimapRect(MinimapInstance& m, Bitmap& dst);
	void DrawTargetMarker(Bitmap& dst, const MinimapInstance& m, int dx, int dy, const Target& target, uint8_t eff_target_alpha, const Rect& clip_rect) const;

	void RevealFog(MinimapInstance& m, int cx, int cy);
	bool IsTargetInViewRadius(const MinimapInstance& m, const Target& target, int hero_tx, int hero_ty) const;

	uint8_t CalcAlpha(const MinimapInstance& m, int part_alpha) const;
	static uint32_t ApplyPremultipliedAlpha(uint32_t src_pixel, uint8_t eff_alpha);
	Color GetTileColor(const MinimapInstance& m, int x, int y, bool blocked) const;
	static Color ParseNamedColor(std::string_view col);

	std::weak_ptr<Scene> map_scene;
	std::map<std::string, MinimapInstance> minimaps;
	std::string active_minimap = "default";

	std::map<int, std::vector<uint8_t>> explored_maps;
	int last_fog_map_id = 0;
	int last_fog_x = -1;
	int last_fog_y = -1;
};

} // namespace DynRpg

#endif
