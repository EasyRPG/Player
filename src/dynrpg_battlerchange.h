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

 // Ported from DynBattlerChange plugin by Aubrey the Bard (MIT license).


#ifndef EP_DYNBATTLERCHANGE_H
#define EP_DYNBATTLERCHANGE_H

#include "game_dynrpg.h"
#include <string>
#include <vector>

namespace DynRpg {

class BattlerChange : public DynRpgPlugin {
public:
	BattlerChange(Game_DynRpg& instance);
	~BattlerChange() override = default;

	bool Invoke(std::string_view func, dyn_arg_list args, bool& do_yield, Game_Interpreter* interpreter) override;
	void OnBattleStart() override;

	static void TransformEnemy(int enemy_idx, bool flash, bool adjust_mana);
	static void RepositionPartyMember(int party_slot);
	static void RepositionActor(int actor_id);
	static void RepositionEnemy(int enemy_idx);

	static void GetPartyMemberPosition(int party_slot);
	static void GetActorPosition(int actor_id);
	static void GetEnemyPosition(int enemy_idx);


private:
	void LoadConfig();

    int max_enemy_party_size = 8;

	int first_enemy_id_var = 0;
	int first_party_member_pos_var = 0;
	int first_actor_pos_var = 0;
	int first_enemy_pos_var = 0;
	int first_transform_flash_var = 0;

	bool transform_at_battle_start = true;
	bool flash_at_battle_start = false;
	bool flash_on_transform = true;
	bool adjust_mana_at_battle_start = true;
	bool adjust_mana_on_transform = true;
	bool reposition_party_members_at_battle_start = true;
	bool reposition_actors_at_battle_start = true;
	bool reposition_enemies_at_battle_start = true;
};

} // namespace DynRpg

#endif
