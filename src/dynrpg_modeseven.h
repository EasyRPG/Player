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

#ifndef EP_DYNRPG_MODESEVEN_H
#define EP_DYNRPG_MODESEVEN_H

#include "game_dynrpg.h"
#include "raycast_view.h"
#include <lcf/rpg/eventcommand.h>
#include <lcf/rpg/saveeventexecframe.h>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

namespace DynRpg {

class ModeSevenDrawable;

/**
 * Implements DynModeSeven plugin by Kazesui on top of RaycastView.
 */
class ModeSeven final : public DynRpgPlugin {
public:
	static constexpr char dll_name[] = "DynModeSeven";

	explicit ModeSeven(Game_DynRpg& instance);
	~ModeSeven() override;

	bool Invoke(std::string_view func, dyn_arg_list args, bool& do_yield, Game_Interpreter* interpreter) override;
	void Update() override;
	void OnNewGame() override;
	void OnLoadGame() override;
	std::optional<lcf::rpg::EventCommand> OnEventCommand(const Game_Interpreter& interpreter, lcf::rpg::SaveEventExecFrame& frame) override;

	BitmapRef GetBitmap() const;

private:
	void LoadMapToTexture();
	void UnloadResources();
	void RotateTo(float angle);
	void MoveForward(float distance);
	void ChangeHeroSprite(const std::string& file, int width, int height, int angles);
	void AddSprite(const std::string& tag, const std::string& file, int width, int height, int angles, int frames, int id, int off_x, int off_y);
	void SetBoundaryTexture(int x, int y);
	void AddBackground(const std::string& filename);

	void EnsureRaycast();
	void EnsureDrawable();
	void ApplySettingsToRaycast();
	void SyncCameraToRaycast();

	std::unique_ptr<RaycastView> raycast;
	std::unique_ptr<ModeSevenDrawable> drawable;

	float space_z = 90.0f;
	int horizon = 25;
	int horscan = 50;
	float scale_x = 260.0f;
	float scale_y = 260.0f;
	float t_angle = 270.0f;
	float rot_off = 100.0f;
	int mod7_id = 1;

	float cx = 160.0f;
	float cy = 120.0f;

	bool flying = false;
	bool wrapping = false;
	bool is_loaded = false;
	bool render_mode7 = false;
	bool using_background = true;

	std::string bg_filename;
	bool has_boundary = false;
	int boundary_x = 0;
	int boundary_y = 0;

	bool has_hero_override = false;
	RaycastView::SpriteOverride hero_override;
	std::unordered_map<int, RaycastView::SpriteOverride> event_overrides;
};

} // namespace DynRpg

#endif
