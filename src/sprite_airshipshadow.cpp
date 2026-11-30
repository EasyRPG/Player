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
#include "cache.h"
#include "bitmap.h"
#include "game_character.h"
#include "game_map.h"
#include "game_player.h"
#include "game_system.h"
#include "game_vehicle.h"
#include "main_data.h"
#include "player.h"
#include "sprite_airshipshadow.h"
#include "utils.h"
#include <string>

Sprite_AirshipShadow::Sprite_AirshipShadow(int x_offset, int y_offset) :
	Sprite_AirshipShadow(nullptr, x_offset, y_offset) {
}

Sprite_AirshipShadow::Sprite_AirshipShadow(Game_Character* character, int x_offset, int y_offset) :
	target_character(character), x_offset(x_offset), y_offset(y_offset) {
	SetBitmap(Bitmap::Create(16, 16));
	GetBitmap()->SetId("AirshipShadow");

	SetOx(TILE_SIZE / 2);
	SetOy(TILE_SIZE);

	RecreateShadow();
}

// Draws the two shadow sprites to a single intermediate bitmap to be blit to the map
// Needs to be recalled when the System graphic changes
void Sprite_AirshipShadow::RecreateShadow() {
	GetBitmap()->Clear();

	// RPG_RT never displays shadows if there is no system graphic.
	BitmapRef system = Cache::System();
	if (!system) {
		return;
	}

	// Offset of the shadow in the System graphic as per
	// https://wiki.easyrpg.org/development/technical-details/system-graphics
	// TODO 26% opacity looks okay, but isn't accurate to RPG_RT
	Opacity opacity = Opacity(0.26 * 255);
	GetBitmap()->Blit(0, 0, *system, Rect(128,32,16,16), opacity);
	GetBitmap()->Blit(0, 0, *system, Rect(128+16,32,16,16), opacity);
}

void Sprite_AirshipShadow::Draw(Bitmap &dst) {
	Game_Character* target = target_character ? target_character : Game_Map::GetVehicle(Game_Vehicle::Airship);
	if (!target) {
		return;
	}
	const int altitude = target->GetAltitude();
	const int max_altitude = TILE_SIZE;
	const double opacity = Utils::Clamp((double)altitude / max_altitude, 0.0, 1.0);
	SetOpacity(opacity * 255);

	SetX(Main_Data::game_player->GetScreenX() + x_offset);
	SetY(Main_Data::game_player->GetScreenY(false) + y_offset);

	Sprite::Draw(dst);
}

void Sprite_AirshipShadow::Update() {
	Game_Character* target = target_character ? target_character : Game_Map::GetVehicle(Game_Vehicle::Airship);
	if (!target) {
		SetVisible(false);
		return;
	}

	const int altitude = target->GetAltitude();
	bool show = false;
	if (target_character) {
		show = target->IsVisible() && altitude > 0;
	} else {
		auto* airship = static_cast<Game_Vehicle*>(target);
		show = Main_Data::game_player->InAirship() || (airship->IsInCurrentMap() && altitude > 0);
	}

	if (!show) {
		SetVisible(false);
		return;
	}
	SetVisible(true);

	// Synchronized with target priority (drawn directly underneath the character)
	SetZ(target->GetScreenZ(x_offset, y_offset) - 1);
}
