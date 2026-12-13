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

#ifndef EP_DYNRPG_PATHFINDER_H
#define EP_DYNRPG_PATHFINDER_H

#include "game_dynrpg.h"

namespace DynRpg {
	/**
	 * Port of the DynRPG plugin Pathfinder.dll
	 * (by anti-freak, DynRPG plugin contest 2012).
	 *
	 * Moves an event or the hero to a tile and walks around obstacles.
	 *
	 *   @findpath Event, X, Y, Speed, Frequency, MaxTiles, Switch
	 *     Event      event ID, this or hero
	 *     Speed      1 to 6, default keeps the current one (3 when missing)
	 *     Frequency  1 to 8, default keeps the current one (8 when missing)
	 *     MaxTiles   stop after this many steps (0: no limit)
	 *     Switch     ON when a path was found, otherwise OFF (0: none)
	 *
	 *   @findpath Speed, Frequency, MaxTiles, Switch
	 *     Takes the event, tile and facing from the Set Event Location command
	 *     below the comment. That command is skipped.
	 *
	 *   @findpathornearestspot
	 *     Same as @findpath, but goes to the closest tile when the target can't be reached.
	 *
	 *   @getcureventid Var      ID of the running event (common events: negative, battle events: 0)
	 *   @waituntilmove Event    does nothing (unfinished in the DLL)
	 *
	 * Uses Game_Character::CalculateMoveRoute. The DLL has its own A*, so the path can be different.
	 */
	class PathfinderPlugin : public DynRpgPlugin {
	public:
		static constexpr const char* dll_name = "Pathfinder";

		explicit PathfinderPlugin(Game_DynRpg& instance) : DynRpgPlugin(dll_name, instance) {}

		bool Invoke(std::string_view func, dyn_arg_list args, bool& do_yield, Game_Interpreter* interpreter) override;

	private:
		void FindPathCommand(std::string_view func, dyn_arg_list args, Game_Interpreter* interpreter);
	};
}

#endif
