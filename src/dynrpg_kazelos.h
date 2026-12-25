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

#ifndef EP_DYNRPG_KAZELOS_H
#define EP_DYNRPG_KAZELOS_H

#include "game_dynrpg.h"

namespace DynRpg {
	/**
	 * Port of the DynRPG plugin KazeLoS.dll
	 * (Kaze Line of Sight 1.01 by Kazesui).
	 *
	 * Sets a switch to whether a source can see a target:
	 *
	 *   @hero_see_event Switch, Event, Width, Radius
	 *   @hero_see_point Switch, X, Y, Width, Radius
	 *   @this_see_hero Switch, Width, Radius
	 *   @this_see_event Switch, Event, Width, Radius
	 *   @this_see_point Switch, X, Y, Width, Radius
	 *   @event_see_hero Switch, Source, Width, Radius
	 *   @event_see_event Switch, Source, Target, Width, Radius
	 *   @event_see_point Switch, Source, X, Y, Width, Radius
	 *   @point_see_point Switch, X, Y, SourceX, SourceY, Width, Radius, Direction
	 *
	 *   X, Y       screen position in pixels
	 *   Width      angle of the sight field in degrees, half on each side
	 *   Radius     how far the source can see in pixels
	 *   Direction  where the source looks in degrees (0: right, 90: down)
	 *
	 * Only tiles that are completely impassable block the sight, events don't.
	 *
	 * The readme is wrong about point_see_point: The DLL wants the target before the source.
	 *
	 * Unlike the DLL this also works with changed tiles and on looping maps.
	 */
	class KazeLosPlugin : public DynRpgPlugin {
	public:
		static constexpr const char* dll_name = "KazeLoS";

		explicit KazeLosPlugin(Game_DynRpg& instance) : DynRpgPlugin(dll_name, instance) {}

		bool Invoke(std::string_view func, dyn_arg_list args, bool& do_yield, Game_Interpreter* interpreter) override;
	};
}

#endif
