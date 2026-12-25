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

private:
	enum class TargetType {
		Id = 0,
		Var = 1,
		Coordinates = 2,
		Hero = 3
	};

	struct Target {
		int x = 0;
		int y = 0;
		int id = 0;
		TargetType type = TargetType::Coordinates;
		Color color = Color(255, 255, 255, 255);
	};

	void LoadMap();
	void DrawMap();
	void DestroyMinimap();
	static Color ParseNamedColor(std::string_view col);

	std::weak_ptr<Scene> map_scene;
	std::map<std::string, Target> targets;
	std::vector<uint8_t> tiles;
	BitmapRef minimap;

	int map_width = 0;
	int map_height = 0;

	int xnull = 234;
	int ynull = 5;
	int wsize = 40;
	int hsize = 30;
	int alpha = 230;

	Color fgcolor = Color(100, 140, 235, 255);
	Color bgcolor = Color(100, 215, 235, 255);
	Color hero_color = Color(255, 0, 0, 255);
};

} // namespace DynRpg

#endif
