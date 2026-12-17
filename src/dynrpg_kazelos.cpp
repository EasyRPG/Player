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

// Port of KazeLoS.dll (Kaze Line of Sight 1.01) by Kazesui.
// The source was not published, so this is based on the code of the DLL.

// Headers
#include "dynrpg_kazelos.h"
#include <cmath>
#include "game_character.h"
#include "game_interpreter.h"
#include "game_map.h"
#include "game_switches.h"
#include "main_data.h"
#include "map_data.h"

namespace {
	/** @return whether the tile at a screen position blocks the sight */
	bool IsWall(float screen_x, float screen_y) {
		// The display position is in 1/16 pixels
		const int x = Game_Map::RoundX(static_cast<int>(std::floor((screen_x + Game_Map::GetDisplayX() / 16) / TILE_SIZE)));
		const int y = Game_Map::RoundY(static_cast<int>(std::floor((screen_y + Game_Map::GetDisplayY() / 16) / TILE_SIZE)));
		const int any_direction = Passable::Down | Passable::Left | Passable::Right | Passable::Up;
		return !Game_Map::IsValid(x, y) || !Game_Map::IsPassableTile(nullptr, any_direction, x, y, false, true);
	}

	/** Screen position in pixels */
	struct Spot {
		int x = 0;
		int y = 0;
	};

	/** @return center of the character's tile, also correct while the character moves */
	Spot CharacterSpot(const Game_Character& character) {
		return {character.GetScreenX(), character.GetScreenY() - TILE_SIZE / 2};
	}

	/** @return where the character looks in radians (0: right, pi/2: down) */
	float Facing(const Game_Character& character) {
		// Up, Right, Down, Left
		constexpr float angles[] = { -M_PI / 2, 0, M_PI / 2, M_PI };
		return angles[character.GetFacing() & 3];
	}

	/**
	 * Same check as in the DLL.
	 *
	 * @param viewer position of the viewer
	 * @param target position of the target
	 * @param fov field of view in degrees
	 * @param range how far the viewer can see in pixels
	 * @param direction where the viewer looks in radians
	 * @return whether the viewer sees the target
	 */
	bool Sees(Spot viewer, Spot target, float fov, float range, float direction) {
		const float dx = target.x - viewer.x;
		const float dy = target.y - viewer.y;

		// Angle between the direction and the target, in [-pi, pi]
		const double angle = std::remainder(direction - std::atan2(dy, dx), 2 * M_PI);
		if (std::abs(angle) > fov * M_PI / 360) {
			return false;
		}

		const float distance = std::hypot(dx, dy);
		if (distance > range) {
			return false;
		}

		// Look for a wall every 8 pixels.
		// The last position can be slightly behind the target.
		const int points = static_cast<int>(std::ceil(distance / 8));
		for (int i = 1; i <= points; ++i) {
			const float t = 8 * i / distance;
			if (IsWall(viewer.x + dx * t, viewer.y + dy * t)) {
				return false;
			}
		}
		return true;
	}

	enum class Kind {
		Hero,
		This,
		Event,
		Point
	};

	struct Command {
		std::string_view name;
		Kind viewer;
		Kind target;
	};

	constexpr Command commands[] = {
		{"hero_see_event", Kind::Hero, Kind::Event},
		{"hero_see_point", Kind::Hero, Kind::Point},
		{"this_see_hero", Kind::This, Kind::Hero},
		{"this_see_event", Kind::This, Kind::Event},
		{"this_see_point", Kind::This, Kind::Point},
		{"event_see_hero", Kind::Event, Kind::Hero},
		{"event_see_event", Kind::Event, Kind::Event},
		{"event_see_point", Kind::Event, Kind::Point},
		{"point_see_point", Kind::Point, Kind::Point},
	};
}

bool DynRpg::KazeLosPlugin::Invoke(std::string_view func, dyn_arg_list args, bool&, Game_Interpreter* interpreter) {
	const Command* command = nullptr;
	for (const auto& com: commands) {
		if (func == com.name) {
			command = &com;
			break;
		}
	}
	if (!command) {
		return false;
	}

	// Returns 0 when the argument is missing or not a number
	auto number = [&](int i) {
		return DynRpg::ParseArg<float>(func, args, i);
	};

	// GetCharacter shows a warning when the event doesn't exist
	auto character = [&](Kind kind, int& arg) -> Game_Character* {
		int id = Game_Character::CharPlayer;
		if (kind == Kind::This) {
			id = Game_Character::CharThisEvent;
		} else if (kind == Kind::Event) {
			id = static_cast<int>(number(arg++));
		}
		return interpreter ? interpreter->GetCharacter(id, func) : nullptr;
	};
	auto point = [&](int& arg) {
		const int x = static_cast<int>(number(arg++));
		const int y = static_cast<int>(number(arg++));
		return Spot{x, y};
	};

	// Order: Switch, viewer (event), target, viewer (point), Width, Radius, Direction (point)
	int arg = 1;
	Game_Character* viewer = nullptr;
	if (command->viewer != Kind::Point && !(viewer = character(command->viewer, arg))) {
		return true;
	}

	Spot target;
	if (command->target == Kind::Point) {
		target = point(arg);
	} else if (auto* target_character = character(command->target, arg)) {
		target = CharacterSpot(*target_character);
	} else {
		return true;
	}

	Spot from;
	if (viewer) {
		from = CharacterSpot(*viewer);
	} else {
		from = point(arg);
	}

	const float fov = number(arg++);
	const float range = number(arg++);
	const float direction = viewer ? Facing(*viewer) : number(arg) * M_PI / 180;

	const bool sees = Sees(from, target, fov, range, direction);
	Main_Data::game_switches->Set(static_cast<int>(number(0)), sees);
	return true;
}
