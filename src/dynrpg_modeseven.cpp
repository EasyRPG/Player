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

#include "dynrpg_modeseven.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include "bitmap.h"
#include "color.h"
#include "drawable.h"
#include "drawable_mgr.h"
#include "game_map.h"
#include "game_pictures.h"
#include "game_player.h"
#include "game_variables.h"
#include "main_data.h"
#include "options.h"
#include "player.h"
#include "scene.h"

namespace DynRpg {

namespace {

constexpr float kDegToRad = 0.01745329251994329577f;

bool ParseBoolParam(std::string_view arg) {
	if (arg.empty()) {
		return false;
	}
	const char c = arg.front();
	if (c == 't' || c == 'T' || c == 'y' || c == 'Y') {
		return true;
	}
	if (c == 'f' || c == 'F' || c == 'n' || c == 'N') {
		return false;
	}
	return std::atoi(std::string(arg).c_str()) != 0;
}

void ApplyProjectionToRaycast(RaycastView& raycast, float scale_x, float scale_y, float space_z, int horizon, int horscan) {
	const float sx = std::max(1.0f, scale_x);
	const float sy = std::max(1.0f, scale_y);
	const float half_w = std::max(1.0f, static_cast<float>(Player::screen_width) * 0.5f);
	const float half_h = static_cast<float>(Player::screen_height) * 0.5f;
	const float cam_h = std::max(1.0f, std::fabs(space_z / static_cast<float>(TILE_SIZE)));

	raycast.SetMaxRayDistance(std::clamp(cam_h * sy * 2.0f + 16.0f, 64.0f, 1024.0f));
	raycast.SetFocalScale(sx / half_w, sy / half_w);
	raycast.SetSpriteScale(1.0f, 120.0f / sy);
	raycast.SetHorizonOffset(-half_h - static_cast<float>(horizon) + 0.5f);
	raycast.SetHorizonScanline(std::max(0, horscan));
}

RaycastView::SpriteOverride MakeModeSevenSpriteOverride(
	int event_id,
	const std::string& file,
	int width,
	int height,
	int angles,
	int frames,
	int off_x,
	int off_y) {
	RaycastView::SpriteOverride ov;
	ov.event_id = event_id;
	ov.filename = file;
	ov.angles = std::max(1, angles);
	ov.frames = std::max(1, frames);
	ov.frame_width = (ov.angles > 1 && width > 0) ? width : 0;
	ov.frame_height = (ov.frames > 1 && height > 0) ? height : 0;
	ov.anim_speed = (ov.frames > 1) ? 8 : 0;
	ov.follow_facing = true;
	ov.reverse_angles = false;
	ov.angle_offset_deg = 0.0f;
	ov.shift_x = static_cast<float>(off_x) / static_cast<float>(TILE_SIZE);
	ov.shift_y = static_cast<float>(off_y) / static_cast<float>(TILE_SIZE);
	ov.has_world_height = (height > 0);
	ov.world_height = static_cast<float>(height) / static_cast<float>(TILE_SIZE);
	ov.square_tile = true;
	ov.scale_x = (width > 0 && height > 0) ? (static_cast<float>(width) / static_cast<float>(height)) : 1.0f;
	ov.scale_y = 1.0f;
	ov.transparent = true;
	ov.visible = true;
	return ov;
}

} // namespace

class ModeSevenDrawable : public Drawable {
public:
	explicit ModeSevenDrawable(const ModeSeven& owner)
		: Drawable(0, Drawable::Flags::Shared), owner(owner) {
		DrawableMgr::Register(this);
		SetVisible(false);
	}

	~ModeSevenDrawable() override = default;

	void Draw(Bitmap& dst) override {
		if (!Scene::instance || Scene::instance->type != Scene::Map) {
			return;
		}
		BitmapRef bmp = owner.GetBitmap();
		if (bmp) {
			dst.Blit(0, 0, *bmp, bmp->GetRect(), Opacity::Opaque());
		}
	}

private:
	const ModeSeven& owner;
};

ModeSeven::ModeSeven(Game_DynRpg& instance)
	: DynRpgPlugin(dll_name, instance) {
}

ModeSeven::~ModeSeven() = default;

BitmapRef ModeSeven::GetBitmap() const {
	return raycast ? raycast->GetBitmap() : nullptr;
}

void ModeSeven::EnsureRaycast() {
	if (!raycast) {
		raycast = std::make_unique<RaycastView>(RaycastView::kMoveTypeDisabled);
		ApplySettingsToRaycast();
	}
}

void ModeSeven::EnsureDrawable() {
	if (!drawable && Scene::instance && Scene::instance->type == Scene::Map) {
		drawable = std::make_unique<ModeSevenDrawable>(*this);
	}
}

void ModeSeven::ApplySettingsToRaycast() {
	if (!raycast) {
		return;
	}

	raycast->SetLegacyTerrainRules(false);
	raycast->SetDefaultUpperTileMode(RaycastView::UpperTileMode::FloorFlat);
	raycast->SetPlayerVisible(true);
	raycast->SetSpritePixelMatch(true);
	raycast->SetSkyMode(RaycastView::kSkyModeFlat);
	raycast->SetSkyPitchScroll(false);
	raycast->SetUseMapParallax(false);
	raycast->SetClipBillboardsAtHorscan(false);
	raycast->SetFov(90);
	raycast->SetTargetMode(RaycastView::TargetMode::Point);
	raycast->SetBackgroundColor(Color(0, 0, 0, 255));

	raycast->SetWrapMode(wrapping ? RaycastView::WrapMode::Wrap : RaycastView::WrapMode::Clamp);
	raycast->SetBackgroundEnabled(using_background);
	if (bg_filename.empty()) {
		raycast->ClearBackgroundImage();
	} else {
		raycast->SetBackgroundImage(bg_filename);
	}
	if (has_boundary) {
		raycast->SetBoundaryMapTile(boundary_x, boundary_y);
	} else {
		raycast->ClearBoundaryTexture();
	}

	if (has_hero_override) {
		raycast->SetHeroSpriteOverride(hero_override);
	} else {
		raycast->ClearHeroSpriteOverride();
	}
	for (const auto& [ev_id, ov] : event_overrides) {
		raycast->SetEventSpriteOverride(ev_id, ov);
	}

	SyncCameraToRaycast();
}

void ModeSeven::SyncCameraToRaycast() {
	if (!raycast) {
		return;
	}

	ApplyProjectionToRaycast(*raycast, scale_x, scale_y, space_z, horizon, horscan);

	if (!flying && Main_Data::game_player) {
		auto& player = *Main_Data::game_player;
		const float px = static_cast<float>(player.GetSpriteX()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.5f;
		const float py = static_cast<float>(player.GetSpriteY()) / static_cast<float>(SCREEN_TILE_SIZE) + 0.625f;
		cx = px * static_cast<float>(TILE_SIZE);
		cy = py * static_cast<float>(TILE_SIZE);
		raycast->SetTargetPosition(px, py, 0.0f, false);
	} else {
		raycast->SetTargetPosition(cx / static_cast<float>(TILE_SIZE), cy / static_cast<float>(TILE_SIZE), 0.0f, false);
	}

	raycast->SetCameraPosition(0.0f, -rot_off / static_cast<float>(TILE_SIZE), space_z / static_cast<float>(TILE_SIZE), false);
	raycast->RotateCameraTo(t_angle);
}

void ModeSeven::RotateTo(float angle) {
	angle = std::fmod(angle, 360.0f);
	if (angle < 0.0f) {
		angle += 360.0f;
	}
	t_angle = angle;
}

void ModeSeven::MoveForward(float distance) {
	cx += distance * std::cos(t_angle * kDegToRad);
	cy += distance * std::sin(t_angle * kDegToRad);
}

void ModeSeven::LoadMapToTexture() {
	raycast.reset();
	EnsureRaycast();
	is_loaded = true;
}

void ModeSeven::UnloadResources() {
	has_hero_override = false;
	hero_override = {};
	event_overrides.clear();
	bg_filename.clear();
	has_boundary = false;
	boundary_x = 0;
	boundary_y = 0;
	is_loaded = false;
	render_mode7 = false;
	if (drawable) {
		if (Scene::instance && Scene::instance->type == Scene::Map) {
			drawable.reset();
		} else {
			drawable->SetVisible(false);
		}
	}
	raycast.reset();
}

void ModeSeven::ChangeHeroSprite(const std::string& file, int width, int height, int angles) {
	hero_override = MakeModeSevenSpriteOverride(0, file, width, height, angles, 1, 0, 0);
	has_hero_override = true;
	if (raycast) {
		raycast->SetHeroSpriteOverride(hero_override);
	}
}

void ModeSeven::AddSprite(const std::string& /*tag*/, const std::string& file, int width, int height, int angles, int frames, int id, int off_x, int off_y) {
	if (id < 0) {
		return;
	}
	auto ov = MakeModeSevenSpriteOverride(id, file, width, height, angles, frames, off_x, off_y);
	if (id == 0) {
		hero_override = ov;
		has_hero_override = true;
		if (raycast) {
			raycast->SetHeroSpriteOverride(hero_override);
		}
	} else {
		event_overrides[id] = ov;
		if (raycast) {
			raycast->SetEventSpriteOverride(id, ov);
		}
	}
}

void ModeSeven::SetBoundaryTexture(int x, int y) {
	has_boundary = true;
	boundary_x = x;
	boundary_y = y;
	if (raycast) {
		raycast->SetBoundaryMapTile(x, y);
	}
}

void ModeSeven::AddBackground(const std::string& filename) {
	bg_filename = filename;
	if (raycast) {
		if (bg_filename.empty()) {
			raycast->ClearBackgroundImage();
		} else {
			raycast->SetBackgroundImage(bg_filename);
		}
	}
}

bool ModeSeven::Invoke(std::string_view func, dyn_arg_list args, bool& /*do_yield*/, Game_Interpreter* /*interpreter*/) {
	bool okay = false;

	if (func == "rotate_to") {
		const float angle = DynRpg::ParseArg<float>(func, args, 0, &okay);
		if (okay) {
			RotateTo(angle);
		}
		return true;
	}
	if (func == "rotate_right_by") {
		const float delta = DynRpg::ParseArg<float>(func, args, 0, &okay);
		if (okay) {
			RotateTo(t_angle + delta);
		}
		return true;
	}
	if (func == "rotate_left_by") {
		const float delta = DynRpg::ParseArg<float>(func, args, 0, &okay);
		if (okay) {
			RotateTo(t_angle - delta);
		}
		return true;
	}
	if (func == "move_forward") {
		const float dist = DynRpg::ParseArg<float>(func, args, 0, &okay);
		if (okay) {
			MoveForward(dist);
		}
		return true;
	}
	if (func == "set_move_mode") {
		return true;
	}
	if (func == "change_hero_sprite") {
		auto [file, width, height, angles] = DynRpg::ParseArgs<std::string, int, int, int>(func, args, &okay);
		if (okay) {
			ChangeHeroSprite(file, width, height, angles);
		}
		return true;
	}
	if (func == "add_sprite") {
		auto [tag, file, width, height, angles, frames, id] =
			DynRpg::ParseArgs<std::string, std::string, int, int, int, int, int>(func, args, &okay);
		if (!okay) {
			return true;
		}
		int off_x = 0;
		int off_y = 0;
		if (args.size() > 7) {
			bool off_x_ok = false;
			const int parsed_x = DynRpg::ParseArg<int>(func, args, 7, &off_x_ok);
			if (off_x_ok) {
				off_x = parsed_x;
			}
		}
		if (args.size() > 8) {
			bool off_y_ok = false;
			const int parsed_y = DynRpg::ParseArg<int>(func, args, 8, &off_y_ok);
			if (off_y_ok) {
				off_y = parsed_y;
			}
		}
		AddSprite(tag, file, width, height, angles, frames, id, off_x, off_y);
		return true;
	}
	if (func == "set_background") {
		const std::string file = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (okay) {
			AddBackground(file);
		}
		return true;
	}
	if (func == "swap_tile") {
		return true;
	}
	if (func == "load_map_to_texture") {
		LoadMapToTexture();
		return true;
	}
	if (func == "set_boundary_texture") {
		if (args.size() >= 2) {
			auto [x, y] = DynRpg::ParseArgs<int, int>(func, args, &okay);
			if (okay) {
				SetBoundaryTexture(x, y);
			}
		}
		return true;
	}
	if (func == "set_texture_scale") {
		const float scale = DynRpg::ParseArg<float>(func, args, 0, &okay);
		if (okay) {
			scale_x = scale;
			scale_y = scale;
		}
		return true;
	}
	if (func == "set_z_value") {
		const float z = DynRpg::ParseArg<float>(func, args, 0, &okay);
		if (okay) {
			space_z = z;
		}
		return true;
	}
	if (func == "set_horizon") {
		auto [hs, hz] = DynRpg::ParseArgs<int, int>(func, args, &okay);
		if (okay) {
			horscan = hs;
			horizon = hz;
		}
		return true;
	}
	if (func == "set_rotational_offset") {
		const float off = DynRpg::ParseArg<float>(func, args, 0, &okay);
		if (okay) {
			rot_off = off;
		}
		return true;
	}
	if (func == "set_wrapping") {
		const std::string val = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (okay) {
			wrapping = ParseBoolParam(val);
			if (raycast) {
				raycast->SetWrapMode(wrapping ? RaycastView::WrapMode::Wrap : RaycastView::WrapMode::Clamp);
			}
		}
		return true;
	}
	if (func == "set_mode7_picture_id") {
		const int id = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (okay) {
			mod7_id = id;
		}
		return true;
	}
	if (func == "init_mode7") {
		const std::string val = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (okay) {
			render_mode7 = ParseBoolParam(val);
		}
		return true;
	}
	if (func == "load_boundary_texture") {
		return true;
	}
	if (func == "is_mode7_rendering") {
		const int var_id = DynRpg::ParseArg<int>(func, args, 0, &okay);
		if (okay && Main_Data::game_variables) {
			Main_Data::game_variables->Set(var_id, render_mode7 ? 1 : 0);
			Game_Map::SetNeedRefreshForVarChange(var_id);
		}
		return true;
	}
	if (func == "usingbackground") {
		const std::string val = DynRpg::ParseArg<std::string>(func, args, 0, &okay);
		if (okay) {
			using_background = ParseBoolParam(val);
			if (raycast) {
				raycast->SetBackgroundEnabled(using_background);
			}
		}
		return true;
	}
	if (func == "unload_mode_seven") {
		UnloadResources();
		return true;
	}

	return false;
}

void ModeSeven::Update() {
	if (!render_mode7 || !is_loaded || !raycast ||
		!Scene::instance || Scene::instance->type != Scene::Map ||
		!Main_Data::game_pictures) {
		if (drawable) {
			drawable->SetVisible(false);
		}
		return;
	}

	auto* pic = Main_Data::game_pictures->GetPicturePtr(mod7_id);
	if (!pic || !pic->Exists() || !pic->IsOnMap() || !pic->sprite) {
		if (drawable) {
			drawable->SetVisible(false);
		}
		return;
	}

	EnsureDrawable();
	if (!drawable) {
		return;
	}

	drawable->SetZ(pic->sprite->GetZ() + 1);
	drawable->SetVisible(true);

	SyncCameraToRaycast();
	raycast->Update();
}

void ModeSeven::OnNewGame() {
	UnloadResources();
}

void ModeSeven::OnLoadGame() {
	UnloadResources();
}

std::optional<lcf::rpg::EventCommand> ModeSeven::OnEventCommand(const Game_Interpreter&, lcf::rpg::SaveEventExecFrame& frame) {
	if (frame.current_command >= 0 && frame.current_command < static_cast<int32_t>(frame.commands.size())) {
		const auto code = static_cast<lcf::rpg::EventCommand::Code>(frame.commands[frame.current_command].code);
		if (code == lcf::rpg::EventCommand::Code::Teleport ||
			code == lcf::rpg::EventCommand::Code::RecallToLocation) {
			UnloadResources();
		}
	}
	return {};
}

} // namespace DynRpg
