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

#ifndef EP_DYNRPG_DATAACCESS_H
#define EP_DYNRPG_DATAACCESS_H

#include "game_dynrpg.h"

namespace DynRpg {
	/**
	 * Port of the DynRPG plugin DynDataAccess.dll
	 * (by Aubrey the Bard, DJC and xshobux).
	 *
	 * Reads and writes data that event commands can't access.
	 *
	 * All commands start with @dyndataaccess_. Member is 1 to 4 and Enemy is 1 to 8.
	 * V is the variable for the result, N is the new value:
	 *
	 *   get_party_member_id V, Member              actor ID, 0 for an empty slot
	 *   get_party_member_all_ids V                 all 4 actor IDs in V to V+3
	 *   set_party_member_critical_rate N, Member   critical hit chance of 1/N (database)
	 *   set_party_member_guard_type N, Member      1: mighty guard, 0: normal guard
	 *   get/set_party_member_database_attribute_resistance V|N, Member, Attribute
	 *       get: damage rate in the database, set: rank (0-4: A-E)
	 *   get/set_party_member_current_attribute_resistance V|N, Member, Attribute
	 *       rank shift in battle (0: one rank down, 1: unchanged, 2: one rank up)
	 *   get_party_member_condition_turns V, Member, Condition   0: not inflicted
	 *   get_party_member_condition_turns_total V, Member, Priority
	 *       sum of the turns of all conditions with this priority or higher
	 *   get_party_member_condition_total V, Member, Priority
	 *       number of conditions with this priority or higher
	 *   get/set_party_member_database_condition_resistance V|N, Member, Condition
	 *       get: rate in the database, set: rank (0-4: A-E)
	 *   set_party_member_combo Command, Member, Times
	 *   get/set_party_member_animation2 V|N, Member   battle animation in the database
	 *   get_party_member_defeated_count V
	 *   set_battle_bg "Backdrop\file.png"
	 *   get_troop_initial_size V                   number of enemies in the troop
	 *   get_item_attribute V, Item, Attribute      1 when the item has the attribute
	 *   get_enemy_database_id, get_enemy_current_hp/mp, get_enemy_max_hp/mp,
	 *   get_enemy_attack/defense/intelligence/agility V, Enemy
	 *   set_enemy_current_hp/mp N, Enemy
	 *   get_enemy_all_stats V, Enemy
	 *       ID, HP, MP, max HP, max MP, attack, defense, intelligence and agility in V to V+8
	 *   get_enemy_database_stats V, Enemy
	 *       base attack, defense, intelligence and agility in V to V+3
	 *   set_enemy_attack/defense/intelligence/agility N, Enemy
	 *   get_enemy_attribute/condition_resistance V, Enemy, Attribute|Condition
	 *       rate in the database
	 *   get_enemy_condition_turns V, Enemy, Condition
	 *   force_enemy_condition Enemy, Condition, Rank
	 *       inflicts the condition when the enemy has a lower rank (5: always)
	 *   get/set_enemy_atb V|N, Enemy               ATB gauge (300000: full)
	 *   enemy_text_popup "text", Enemy
	 *   enemy_number_popup N, Enemy, Color
	 *   enemy_flash Enemy, Red, Green, Blue, Intensity, Frames
	 *   set_enemy_sprite "Monster\file.png", Enemy
	 *   get_enemy_defeated_count V, get_enemy_undefeated_count V
	 *   get/set_encounter_rate_current V|N         current encounter steps of the map
	 *   get_database_encounter_rate V              encounter steps set in the editor
	 *   get/set_skill_cost V|N, Skill
	 *   set_skill_attack_influence N, Skill
	 *   set_skill_effect_rating N, Skill
	 *   set_terrain_initiative_rate N, Terrain
	 *
	 * Changes of the database are lost when the Player is closed (same in RPG_RT).
	 *
	 * Shows a warning where RPG_RT would crash, e.g. when the enemy doesn't exist.
	 *
	 * Unlike in RPG_RT attributes are never shifted by more than one rank and images
	 * must be in Backdrop or Monster.
	 */
	class DataAccessPlugin : public DynRpgPlugin {
	public:
		static constexpr const char* dll_name = "DynDataAccess";

		explicit DataAccessPlugin(Game_DynRpg& instance) : DynRpgPlugin(dll_name, instance) {}

		bool Invoke(std::string_view func, dyn_arg_list args, bool& do_yield, Game_Interpreter* interpreter) override;
	};
}

#endif
