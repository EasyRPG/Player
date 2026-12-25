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

// Port of Pathfinder.dll by anti-freak (DynRPG plugin contest 2012)

// Headers
#include "dynrpg_pathfinder.h"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <lcf/rpg/movecommand.h>
#include <lcf/rpg/moveroute.h>
#include <lcf/rpg/saveeventexecframe.h>
#include "game_character.h"
#include "game_interpreter.h"
#include "game_map.h"
#include "game_switches.h"
#include "game_variables.h"
#include "main_data.h"
#include "output.h"

namespace {
	using Cmd = lcf::rpg::EventCommand::Code;
	using Move = lcf::rpg::MoveCommand::Code;

	constexpr int MoveCode(Move code) {
		return static_cast<int>(code);
	}

	/** @return whether the argument exists and is not empty */
	bool HasArg(dyn_arg_list args, int i) {
		return i < static_cast<int>(args.size()) && !args[i].empty();
	}

	/** @return the argument or the fallback value when it doesn't exist or is not a number */
	int NumberArg(std::string_view func, dyn_arg_list args, int i, int missing) {
		if (!HasArg(args, i)) {
			return missing;
		}
		bool okay = true;
		const int value = DynRpg::ParseArg<int>(func, args, i, &okay);
		return okay ? value : missing;
	}

	/** The DLL uses unsigned numbers: Negative numbers wrap around */
	uint32_t ToUint(int value) {
		return static_cast<uint32_t>(value);
	}

	bool IsToken(dyn_arg_list args, int i, std::string_view token) {
		return i < static_cast<int>(args.size()) && args[i] == token;
	}

	/**
	 * Moves a character to a tile. The original DLL reimplements the A* algorithm
	 * from scratch. Here, we use Game_Character::CalculateMoveRoute.
	 *
	 * @param nearest go to the closest tile when the target can't be reached
	 * @param max_steps stop after this many steps (0: no limit)
	 * @param face move command that is executed at the end to change the facing
	 * @return whether a path was found
	 */
	bool MoveTo(Game_Character& character, int x, int y, bool nearest, uint32_t max_steps, std::optional<int> face, int frequency) {
		if (character.GetX() == x && character.GetY() == y) {
			// Already there, the DLL finds no path in this case
			return false;
		}

		// Returns a path to the closest tile when the target can't be reached
		Game_Character::CalculateMoveRouteArgs args;
		args.dest_x = x;
		args.dest_y = y;
		args.frequency = frequency;
		character.CalculateMoveRoute(args);
		if (!character.IsMoveRouteOverwritten()) {
			return false;
		}
		auto route = character.GetMoveRoute();
		character.CancelMoveRoute();

		int end_x = character.GetX();
		int end_y = character.GetY();
		for (const auto& move: route.move_commands) {
			end_x += (move.command_id == MoveCode(Move::move_right)) - (move.command_id == MoveCode(Move::move_left));
			end_y += (move.command_id == MoveCode(Move::move_down)) - (move.command_id == MoveCode(Move::move_up));
		}
		if (!nearest && (Game_Map::RoundX(end_x) != x || Game_Map::RoundY(end_y) != y)) {
			return false;
		}

		if (max_steps != 0 && route.move_commands.size() > max_steps) {
			route.move_commands.resize(max_steps);
		}
		if (face) {
			lcf::rpg::MoveCommand move;
			move.command_id = *face;
			route.move_commands.push_back(move);
		}
		character.ForceMoveRoute(route, frequency);
		return true;
	}
}

void DynRpg::PathfinderPlugin::FindPathCommand(std::string_view func, dyn_arg_list args, Game_Interpreter* interpreter) {
	Game_Character* character = nullptr;
	int x = 0;
	int y = 0;
	// Index of the Speed argument
	int param = 0;
	std::optional<int> face;

	// Find the command below the comment
	lcf::rpg::SaveEventExecFrame* frame = interpreter ? &Game_DynRpg::GetFrame(*interpreter) : nullptr;
	size_t next = 0;
	if (frame) {
		next = frame->current_command + 1;
		while (next < frame->commands.size() && frame->commands[next].code == static_cast<int32_t>(Cmd::Comment_2)) {
			++next;
		}
	}

	if (frame && next < frame->commands.size() && frame->commands[next].code == static_cast<int32_t>(Cmd::ChangeEventLocation)) {
		const auto& com = frame->commands[next];
		auto com_param = [&](size_t i) { return i < com.parameters.size() ? com.parameters[i] : 0; };

		character = interpreter->GetCharacter(com_param(0), func);

		if (com_param(1) == 0) {
			x = com_param(2);
			y = com_param(3);
		} else {
			x = Main_Data::game_variables->Get(com_param(2));
			y = Main_Data::game_variables->Get(com_param(3));
		}

		switch (com_param(4)) {
			case 1:
				face = MoveCode(Move::face_up);
				break;
			case 2:
				face = MoveCode(Move::face_right);
				break;
			case 3:
				face = MoveCode(Move::face_down);
				break;
			case 4:
				face = MoveCode(Move::face_left);
				break;
			default:
				break;
		}

		// Skip the Set Event Location
		frame->current_command = static_cast<int>(next) + 1;
	} else if (args.size() >= 3) {
		bool okay = true;
		const int target_x = DynRpg::ParseArg<int>(func, args, 1, &okay);
		const int target_y = okay ? DynRpg::ParseArg<int>(func, args, 2, &okay) : 0;
		if (!okay) {
			return;
		}
		if (target_x > Game_Map::GetTilesX() - 1 || target_x < 0 || target_y > Game_Map::GetTilesY() - 1 || target_y < 0) {
			Output::Warning("{}: Tile {},{} is not on the map", func, target_x, target_y);
			return;
		}
		x = target_x;
		y = target_y;

		int id = Game_Character::CharThisEvent;
		if (IsToken(args, 0, "hero")) {
			id = Game_Character::CharPlayer;
		} else if (!IsToken(args, 0, "this")) {
			id = DynRpg::ParseArg<int>(func, args, 0, &okay);
			if (!okay || id <= 0) {
				return;
			}
		}
		// GetCharacter shows a warning when the event doesn't exist
		character = interpreter ? interpreter->GetCharacter(id, func) : nullptr;

		param = 3;
	} else {
		Output::Warning("{}: Needs Event, X, Y, or a Set Event Location after it", func);
		return;
	}

	int speed = 3;
	if (character && IsToken(args, param, "default")) {
		speed = character->GetMoveSpeed();
	} else if (HasArg(args, param)) {
		speed = static_cast<int>(std::clamp<uint32_t>(ToUint(NumberArg(func, args, param, 3)), 1, 6));
	}

	int frequency = 8;
	if (character && IsToken(args, param + 1, "default")) {
		frequency = character->GetMoveFrequency();
	} else if (HasArg(args, param + 1)) {
		frequency = static_cast<int>(std::clamp<uint32_t>(ToUint(NumberArg(func, args, param + 1, 8)), 1, 8));
	}

	const uint32_t max_steps = ToUint(NumberArg(func, args, param + 2, 0));

	const bool found = character && MoveTo(*character, x, y, func == "findpathornearestspot", max_steps, face, frequency);
	if (found) {
		character->SetMoveSpeed(speed);
	}

	const int switch_id = NumberArg(func, args, param + 3, 0);
	if (switch_id > 0) {
		Main_Data::game_switches->Set(switch_id, found);
	}
}

bool DynRpg::PathfinderPlugin::Invoke(std::string_view func, dyn_arg_list args, bool&, Game_Interpreter* interpreter) {
	if (func == "findpath" || func == "findpathornearestspot") {
		FindPathCommand(func, args, interpreter);
		return true;
	}

	if (func == "getcureventid") {
		const int var = NumberArg(func, args, 0, 0);
		if (var > 0) {
			Main_Data::game_variables->Set(var, interpreter ? Game_DynRpg::GetEventId(*interpreter) : 0);
		}
		return true;
	}

	if (func == "waituntilmove") {
		// Unfinished in the DLL
		return true;
	}

	return false;
}
