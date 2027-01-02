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
#include <cmath>

#include "sprite_picture.h"
#include "main_data.h"
#include "game_pictures.h"
#include "game_battle.h"
#include "game_screen.h"
#include "game_windows.h"
#include "player.h"
#include "bitmap.h"
#include "game_map.h"

Sprite_Picture::Sprite_Picture(int pic_id, Drawable::Flags flags)
	: Sprite(flags),
	pic_id(pic_id),
	feature_spritesheet(Player::IsRPG2k3ECommands()),
	feature_priority_layers(Player::IsMajorUpdatedVersion()),
	feature_bottom_trans(Player::IsRPG2k3() && !Player::IsRPG2k3E() && !Player::game_config.patch_powermode.Get())
{
	// Initialize Z value for legacy pictures. Will be overriden in OnPictureShow if
	// priority layers feature is enabled.
	// Battle Animations are below pictures
	SetZ(Priority_PictureOld + pic_id);
}

void Sprite_Picture::OnPictureShow() {
	last_spritesheet_frame = std::numeric_limits<int>::min();

	const bool is_battle = Game_Battle::IsBattleRunning();
	const auto& pic = Main_Data::game_pictures->GetPicture(pic_id);

	if (feature_priority_layers) {
		// Battle Animations are above pictures
		Drawable::Z_t priority;
		if (is_battle) {
			priority = Drawable::GetPriorityForBattleLayer(pic.data.battle_layer);
		} else {
			priority = Drawable::GetPriorityForMapLayer(pic.data.map_layer);
		}
		if (priority > 0) {
			// Small offset (10) to ensure there is space for graphics that are
			// drawn at the image position (e.g. DynRPG Text Plugin)
			SetZ(priority + pic_id * 10);
		}
	}
}

Rect Sprite_Picture::CalcSpritesheetRect(int img_w, int img_h, int cols, int rows, int frame) {
	cols = std::max(1, cols);
	rows = std::max(1, rows);
	const int sw = img_w / cols;
	const int sh = img_h / rows;
	return Rect{ sw * (frame % cols), sh * ((frame / cols) % rows), sw, sh };
}

bool Sprite_Picture::HasBottomTransFeature() {
	return (Player::IsRPG2k3() && !Player::IsRPG2k3E() && !Player::game_config.patch_powermode.Get());
}

bool Sprite_Picture::ApplyVisualState(Sprite& sprite, const VisualState& vs) {
	int x = vs.x;
	int y = vs.y;
	if (vs.affected_by_shake && Main_Data::game_screen) {
		x -= Main_Data::game_screen->GetShakeOffsetX();
		y -= Main_Data::game_screen->GetShakeOffsetY();
	}
	if (Player::game_config.fake_resolution.Get()) {
		if (vs.fixed_to_map) {
			const int map_width = Game_Map::GetTilesX() * TILE_SIZE;
			if (map_width < Player::screen_width) {
				x += (Player::screen_width - map_width) / 2;
			}
			const int map_height = Game_Map::GetTilesY() * TILE_SIZE;
			if (map_height < Player::screen_height) {
				y += (Player::screen_height - map_height) / 2;
			}
		} else {
			x += Player::menu_offset_x;
			y += Player::menu_offset_y;
		}
	}
	sprite.SetX(x);
	sprite.SetY(y);

	sprite.SetZoomX(vs.zoom_x);
	sprite.SetZoomY(vs.zoom_y);

	const Rect sr = sprite.GetSrcRect();
	sprite.SetOx(sr.width / 2);
	sprite.SetOy(sr.height / 2);

	if (vs.effect_mode == lcf::rpg::SavePicture::Effect_maniac_fixed_angle) {
		sprite.SetAngle(vs.rotation * (2 * M_PI) / 360);
	} else if (vs.effect_mode != lcf::rpg::SavePicture::Effect_wave) {
		sprite.SetAngle(vs.rotation * (2 * M_PI) / 256);
	} else {
		sprite.SetAngle(0.0);
	}
	sprite.SetWaverPhase(vs.effect_mode == lcf::rpg::SavePicture::Effect_wave ? vs.waver * (2 * M_PI) / 256 : 0.0);
	sprite.SetWaverDepth(vs.effect_mode == lcf::rpg::SavePicture::Effect_wave ? vs.waver_depth : 0);

	const int eff_top_trans = std::clamp(vs.top_trans, 0, 100);
	const int eff_bot_trans = HasBottomTransFeature() ? std::clamp(vs.bottom_trans, 0, 100) : eff_top_trans;
	sprite.SetOpacity(
		static_cast<int>(255 * (100 - eff_top_trans) / 100),
		static_cast<int>(255 * (100 - eff_bot_trans) / 100));
	sprite.SetBushDepth(eff_bot_trans != eff_top_trans ? (sr.height / 2) : 0);

	Tone tone(
		static_cast<int>(vs.red * 128 / 100),
		static_cast<int>(vs.green * 128 / 100),
		static_cast<int>(vs.blue * 128 / 100),
		static_cast<int>(vs.saturation * 128 / 100));
	if (vs.affected_by_tint && Main_Data::game_screen) {
		tone = Blend(tone, Main_Data::game_screen->GetTone());
	}
	sprite.SetTone(tone);

	if (vs.affected_by_flash && Main_Data::game_screen) {
		sprite.SetFlashEffect(Main_Data::game_screen->GetFlashColor());
	} else {
		sprite.SetFlashEffect(Color());
	}

	sprite.SetFlipX(vs.flip_x);
	sprite.SetFlipY(vs.flip_y);
	sprite.SetBlendType(vs.blend_mode);

	// Don't draw anything if zoom is at zero, helps avoid a glitchy rotated sprite in the top left corner
	return vs.zoom_x > 0.0 && vs.zoom_y > 0.0;
}

bool Sprite_Picture::RefreshPictureState() {
	const auto& pic = Main_Data::game_pictures->GetPicture(pic_id);
	const auto& data = pic.data;

	auto& bitmap = GetBitmap();

	if (!bitmap) {
		return false;
	}

	if (pic.IsWindowAttached()) {
		// Paint the Window on the Picture
		const auto& window = Main_Data::game_windows->GetWindow(pic_id);
		window.window->Draw(*bitmap.get());
	}

	const bool is_battle = Game_Battle::IsBattleRunning();

	if (is_battle ? !pic.IsOnBattle() : !pic.IsOnMap()) {
		return false;
	}

	// RPG Maker 2k3 1.12: Spritesheets
	if (feature_spritesheet
			&& pic.NumSpriteSheetFrames() > 1
			&& last_spritesheet_frame != data.spritesheet_frame)
	{
		last_spritesheet_frame = data.spritesheet_frame;
		SetSrcRect(CalcSpritesheetRect(bitmap->GetWidth(), bitmap->GetHeight(),
			data.spritesheet_cols, data.spritesheet_rows, data.spritesheet_frame));
	}

	// Only older versions of RPG_RT apply the effects of current_bot_trans chunk.
	const int top_trans = data.current_top_trans;
	const int bottom_trans = feature_bottom_trans ? data.current_bot_trans : top_trans;

	VisualState vs;
	vs.x = data.current_x;
	vs.y = data.current_y;
	vs.zoom_x = data.current_magnify / 100.0;
	vs.zoom_y = (Player::IsPatchManiac() ? data.maniac_current_magnify_height : data.current_magnify) / 100.0;
	vs.top_trans = top_trans;
	vs.bottom_trans = bottom_trans;
	vs.red = data.current_red;
	vs.green = data.current_green;
	vs.blue = data.current_blue;
	vs.saturation = data.current_sat;
	vs.effect_mode = data.effect_mode;
	vs.rotation = data.current_rotation;
	vs.waver = data.current_waver;
	vs.waver_depth = data.current_effect_power * 2;
	vs.flip_x = (data.easyrpg_flip & lcf::rpg::SavePicture::EasyRpgFlip_x) == lcf::rpg::SavePicture::EasyRpgFlip_x;
	vs.flip_y = (data.easyrpg_flip & lcf::rpg::SavePicture::EasyRpgFlip_y) == lcf::rpg::SavePicture::EasyRpgFlip_y;
	vs.blend_mode = data.easyrpg_blend_mode;
	vs.affected_by_tint = data.flags.affected_by_tint;
	vs.affected_by_flash = data.flags.affected_by_flash;
	vs.affected_by_shake = data.flags.affected_by_shake;
	vs.fixed_to_map = data.fixed_to_map;

	SetBushDepth(bottom_trans != top_trans ? GetHeight() / 2 : 0);
	return ApplyVisualState(*this, vs);
}

void Sprite_Picture::Draw(Bitmap& dst) {
	if (!RefreshPictureState()) {
		return;
	}

	Sprite::Draw(dst);
}

int Sprite_Picture::GetFrameWidth() const {
	const auto& pic = Main_Data::game_pictures->GetPicture(pic_id);
	const auto& data = pic.data;

	auto& bitmap = GetBitmap();
	assert(bitmap);

	if (feature_spritesheet && pic.NumSpriteSheetFrames() > 1) {
		return bitmap->GetWidth() / data.spritesheet_cols;
	} else {
		return bitmap->GetWidth();
	}
}

int Sprite_Picture::GetFrameHeight() const {
	const auto& pic = Main_Data::game_pictures->GetPicture(pic_id);
	const auto& data = pic.data;

	auto& bitmap = GetBitmap();
	assert(bitmap);

	if (feature_spritesheet && pic.NumSpriteSheetFrames() > 1) {
		return bitmap->GetHeight() / data.spritesheet_rows;
	} else {
		return bitmap->GetHeight();
	}
}
