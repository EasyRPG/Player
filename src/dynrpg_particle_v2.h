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
	 * Behaves as the DLL. Settings of DynRPG.ini, which the DLL doesn't have,
	 * fix mistakes of it:
	 *
	 *   [KazeParticles]
	 *   FixRedBlueSwapping=1   The DLL swaps red and blue of the color of textured
	 *                          particles (pfx_set_texture).
	 *   FixCentering=1         The DLL doesn't center the texture on the particle, it
	 *                          is too far to the bottom right.
	 *   FixStreamPosition=1    The DLL can move another stream of the effect than the
	 *                          one given to pfx_set_position.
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
		bool fix_red_blue_swapping = false;
		bool fix_centering = false;
		bool fix_stream_position = false;
	};
}

#endif
