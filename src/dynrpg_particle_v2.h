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

#ifndef EP_DYNRPG_PARTICLE_V2_H
#define EP_DYNRPG_PARTICLE_V2_H

#include <string_view>
#include <map>

#include "game_dynrpg.h"

class ParticleEffectV2;

namespace DynRpg {
	/**
	 * Particle Effects V2 by Kazesui (KazeParticles.dll).
	 *
	 * Behaves as the DLL, with its bugs. A setting of DynRPG.ini, which the DLL
	 * doesn't have, fixes all of them:
	 *
	 *   [KazeParticles]
	 *   Bugfix=1
	 *
	 * The bugs are:
	 * - Red and blue of the color of textured particles (pfx_set_texture) are swapped.
	 * - The texture is not centered on the particle, it is too far to the bottom right.
	 * - pfx_set_position can move another stream of the effect than the given one.
	 */
	class ParticleV2 : public DynRpgPlugin {
	public:
		static constexpr const char* dll_name = "KazeParticles";

		explicit ParticleV2(Game_DynRpg& instance);

		bool Invoke(std::string_view func, dyn_arg_list args, bool& do_yield, Game_Interpreter* interpreter) override;
		void Update() override;

	private:
		using EffectMap = std::map<std::string, std::unique_ptr<ParticleEffectV2>>;

		EffectMap pfx_list;
		bool bugfix = false;
	};
}

#endif
