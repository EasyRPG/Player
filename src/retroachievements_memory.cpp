#include "retroachievements_memory.h"
#include "main_data.h"
#include "game_player.h"
#include "output.h"
#include "game_party.h"
#include "game_switches.h"
#include "game_variables.h"
#include <lcf/data.h>
#include "game_system.h"
#include <lcf/reader_util.h>
#include <vector>
#include "game_interpreter.h"
#include "game_map.h"
#include "game_event.h"
#include "game_map.h"
#include "game_interpreter_map.h"
#include "scene.h"
#include <unordered_set>
#include "game_actor.h"
#include "game_actors.h"
#include "game_battle.h"
#include "game_enemyparty.h"
#include <lcf/rpg/enemyaction.h>
#include <string>
#include <fmt/format.h>

#ifdef HAVE_EVMM_DEBUG_VIEWER
#include "evmm_debug_viewer_client.h"
#endif

//   ≪ Section Index ≫
//   Search for a section name with the "≪ " prefix to jump to its heading
//
//   Runtime State
//   Debug Output
//   EVMM Value Mappings
//   Memory Access
//   Switches
//   Variables
//   Save Loading & Change Flags
//   Inventory
//   Map, Player & Party
//   Actors
//   Actor Skills
//   Foreground Map Event
//   Current Map Events
//   Last Finished Map Event
//   Foreground Common Event
//   Playtime & Scene
//   Battle State
//   Allied Battle Actions
//   Last Finished Battle
//   Enemies
//   Battle Result & Finish Counter
//   Allied Item & Action Counters
//   Save Protection & Tracking Resets
//   Notifications: Switches, Variables & Items
//   Notifications: Map, Player, Gold & Scene
//   Notifications: Party & Actors
//   Notifications: Map & Common Events
//   Notifications: Battle, Enemies & Allied Actions
//   Debug Checks: Map, Party & Actors
//   Debug Checks: Battle & Enemies

namespace RetroAchievementsMemory {

	// ≪ Runtime State ≫

	namespace {

		bool loading_save = false;

		// Switch changes since last load
		std::unordered_set<std::uint32_t> switches_turned_on_since_load;
		std::unordered_set<std::uint32_t> switches_turned_off_since_load;

		// Variable changes since last load
		std::unordered_set<std::uint32_t> variables_changed_since_load;
		std::unordered_set<std::uint32_t> variables_increased_since_load;
		std::unordered_set<std::uint32_t> variables_decreased_since_load;

		// Item count changes since last load
		std::unordered_set<std::uint32_t> items_changed_since_load;
		std::unordered_set<std::uint32_t> items_increased_since_load;
		std::unordered_set<std::uint32_t> items_decreased_since_load;

		// Last finished foreground event
		std::int32_t last_finished_event_id = 0;
		std::int32_t last_finished_event_map_id = 0;
		std::int32_t last_finished_event_page = 0;
		std::int32_t last_finished_event_by_decision = 0;
		std::uint32_t event_finish_counter = 0;

		// Save loads since New Game
		std::uint32_t load_counter = 0;

		// Steps on current map
		std::uint32_t map_steps = 0;

		// Most recently reported troop
		std::int32_t current_troop_id = 0;

		// Troop for the active battle
		std::int32_t active_battle_troop_id = 0;

		// Troop for the last finished battle
		std::int32_t last_battle_troop_id = 0;

		// Last turn reported by the debug check
		std::int32_t last_debug_battle_turn = -1;

		// Result of the last finished battle
		BattleResultState last_battle_result = BattleResultState::None;
		// Final turn of the last finished battle
		std::uint32_t last_battle_turns = 0;

		// Allied actions started
		std::uint32_t action_counter = 0;

		// Allied defend actions started
		std::uint32_t defend_count = 0;

		bool IsTrackableId(std::uint32_t id) {
			return id > 0 && id <= TRACKED_ID_MAX;
		}
		// Battle finishes since runtime tracking reset
		std::uint32_t battle_finish_counter = 0;

		// Last allied action and most recent skill/item IDs
		BattleActionState last_action_type = BattleActionState::None;
		std::uint32_t last_action_actor_id = 0;
		std::uint32_t last_skill_id = 0;
		std::uint32_t last_item_id = 0;

	}

	// ≪ Debug Output ≫

#ifdef HAVE_EVMM_DEBUG_VIEWER
	thread_local std::vector<std::string> evmm_debug_section_stack;
#endif

	void DebugSection(const char* title) {
		Output::Debug("");

		Output::Debug("==================== {} ====================", title);

#ifdef HAVE_EVMM_DEBUG_VIEWER
		if (title != nullptr && title[0] != '\0') {
			evmm_debug_section_stack.emplace_back(title);

			EvmmDebugViewer::Send(title, "__EVMM_SECTION_BEGIN__");
		}
#endif
	}

	void DebugSectionEnd() {
		Output::Debug("------------------------------------------------------------");

#ifdef HAVE_EVMM_DEBUG_VIEWER
		if (!evmm_debug_section_stack.empty()) {
			const std::string category = evmm_debug_section_stack.back();

			EvmmDebugViewer::Send(category.c_str(), "__EVMM_SECTION_END__");

			evmm_debug_section_stack.pop_back();
		}
#endif
	}

	void EvmmDebug(const char* category, const std::string& message) {
		Output::Debug("{}", message);

#ifdef HAVE_EVMM_DEBUG_VIEWER
		if (category != nullptr && category[0] != '\0') {
			EvmmDebugViewer::Send(category, message.c_str());
		}
#endif
	}

	// ≪ EVMM Value Mappings ≫

	SceneState SceneStateFromEasyRPG(std::int32_t scene_type) {
		switch (static_cast<Scene::SceneType>(scene_type)) {
		case Scene::Null:
			return SceneState::Null;

		case Scene::Title:
			return SceneState::Title;

		case Scene::Map:
			return SceneState::Map;

		case Scene::Menu:
			return SceneState::Menu;

		case Scene::Item:
			return SceneState::Item;

		case Scene::Skill:
			return SceneState::Skill;

		case Scene::Equip:
			return SceneState::Equip;

		case Scene::ActorTarget:
			return SceneState::ActorTarget;

		case Scene::Save:
			return SceneState::Save;

		case Scene::Load:
			return SceneState::Load;

		case Scene::End:
			return SceneState::End;

		case Scene::Battle:
			return SceneState::Battle;

		case Scene::Shop:
			return SceneState::Shop;

		case Scene::Name:
			return SceneState::Name;

		case Scene::Gameover:
			return SceneState::GameOver;

		case Scene::Debug:
			return SceneState::Debug;

		case Scene::Teleport:
			return SceneState::Teleport;
		default:
			return SceneState::Unknown;
		}
	}

	const char* SceneStateName(SceneState state) {
		switch (state) {
		case SceneState::Null:
			return "NULL";

		case SceneState::Title:
			return "TITLE";

		case SceneState::Map:
			return "MAP";

		case SceneState::Menu:
			return "MENU";

		case SceneState::Item:
			return "ITEM";

		case SceneState::Skill:
			return "SKILL";

		case SceneState::Equip:
			return "EQUIP";

		case SceneState::ActorTarget:
			return "ACTOR TARGET";

		case SceneState::Save:
			return "SAVE";

		case SceneState::Load:
			return "LOAD";

		case SceneState::End:
			return "END";

		case SceneState::Battle:
			return "BATTLE";

		case SceneState::Shop:
			return "SHOP";

		case SceneState::Name:
			return "NAME";

		case SceneState::GameOver:
			return "GAME OVER";

		case SceneState::Debug:
			return "DEBUG";

		case SceneState::Teleport:
			return "TELEPORT";

		default:
			return "UNKNOWN";
		}
	}

	BattleResultState BattleResultStateFromEasyRPG(std::int32_t battle_result) {
		switch (static_cast<BattleResult>(battle_result)) {
		case BattleResult::Victory:
			return BattleResultState::Victory;

		case BattleResult::Escape:
			return BattleResultState::Escape;

		case BattleResult::Defeat:
			return BattleResultState::Defeat;

		case BattleResult::Abort:
			return BattleResultState::Abort;

		default:
			return BattleResultState::Unknown;
		}
	}

	BattleActionState BattleActionStateFromEasyRPG(std::int32_t action_type, std::int32_t action_id,
												   std::int32_t used_item_id) {
		// Item-triggered skills count as item actions
		if (used_item_id > 0) {
			return BattleActionState::Item;
		}

		if (action_type == lcf::rpg::EnemyAction::Kind_skill) {
			return BattleActionState::Skill;
		}

		if (action_type == lcf::rpg::EnemyAction::Kind_basic) {
			switch (action_id) {
			case lcf::rpg::EnemyAction::Basic_attack:
			case lcf::rpg::EnemyAction::Basic_dual_attack:
				return BattleActionState::Attack;

			case lcf::rpg::EnemyAction::Basic_defense:
				return BattleActionState::Defend;

			default:
				break;
			}
		}

		return BattleActionState::Unknown;
	}

	const char* BattleActionStateName(BattleActionState state) {
		switch (state) {
		case BattleActionState::None:
			return "NONE";

		case BattleActionState::Attack:
			return "ATTACK";

		case BattleActionState::Skill:
			return "SKILL";

		case BattleActionState::Item:
			return "ITEM";

		case BattleActionState::Defend:
			return "DEFEND";

		default:
			return "UNKNOWN";
		}
	}

	// ≪ Memory Access ≫

	std::uint32_t Read(std::uint32_t address, std::uint8_t* buffer, std::uint32_t num_bytes) {
		if (buffer == nullptr || num_bytes == 0) {
			return 0;
		}
		std::uint32_t bytes_read = 0;
		while (bytes_read < num_bytes) {
			const std::uint32_t current_address = address + bytes_read;

			// ≪ Switches ≫

			// 1 byte per switch | switch 0 unused

			if (current_address >= SWITCH_BASE && current_address < VARIABLE_BASE) {
				if (!Main_Data::game_switches) {
					break;
				}
				const std::uint32_t switch_id = current_address - SWITCH_BASE;

				if (switch_id == 0) {
					break;
				}

				if (!Main_Data::game_switches->IsValid(static_cast<int>(switch_id))) {
					break;
				}
				buffer[bytes_read] = Main_Data::game_switches->Get(static_cast<int>(switch_id)) ? 1 : 0;
				++bytes_read;

				continue;
			}

			// ≪ Variables ≫

			// Signed 32-bit | variable 0 unused

			if (current_address >= VARIABLE_BASE && current_address < ITEM_BASE) {
				const std::uint32_t relative_address = current_address - VARIABLE_BASE;
				const std::uint32_t variable_id = relative_address / 4;
				const std::uint32_t byte_index = relative_address % 4;

				if (variable_id == 0) {
					break;
				}
				if (!Main_Data::game_variables ||
					!Main_Data::game_variables->IsValid(static_cast<int>(variable_id))) {
					break;
				}
				const std::int32_t variable_value =
					static_cast<std::int32_t>(Main_Data::game_variables->Get(static_cast<int>(variable_id)));
				const std::uint32_t raw_value = static_cast<std::uint32_t>(variable_value);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;

				continue;
			}

			// ≪ Save Loading & Change Flags ≫

			// Load state: 1 byte | 1 = loading

			if (current_address == LOAD_STATE) {
				buffer[bytes_read] = loading_save ? 1 : 0;

				++bytes_read;

				continue;
			}

			// Load counter: unsigned 32-bit
			if (current_address >= LOAD_COUNTER && current_address < LOAD_COUNTER + 4) {
				const std::uint32_t byte_index = current_address - LOAD_COUNTER;

				const std::uint32_t raw_value = load_counter;

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;

				continue;
			}

			// Switch OFF to ON
			if (current_address >= SWITCH_ON_SINCE_LOAD_BASE &&
				current_address <= SWITCH_ON_SINCE_LOAD_BASE + TRACKED_ID_MAX) {
				const std::uint32_t switch_id = current_address - SWITCH_ON_SINCE_LOAD_BASE;

				buffer[bytes_read] = switches_turned_on_since_load.count(switch_id) != 0 ? 1 : 0;

				++bytes_read;

				continue;
			}
			// Switch ON to OFF
			if (current_address >= SWITCH_OFF_SINCE_LOAD_BASE &&
				current_address <= SWITCH_OFF_SINCE_LOAD_BASE + TRACKED_ID_MAX) {
				const std::uint32_t switch_id = current_address - SWITCH_OFF_SINCE_LOAD_BASE;

				buffer[bytes_read] = switches_turned_off_since_load.count(switch_id) != 0 ? 1 : 0;

				++bytes_read;

				continue;
			}

			// Variable changed
			if (current_address >= VARIABLE_CHANGED_SINCE_LOAD_BASE &&
				current_address <= VARIABLE_CHANGED_SINCE_LOAD_BASE + TRACKED_ID_MAX) {
				const std::uint32_t variable_id = current_address - VARIABLE_CHANGED_SINCE_LOAD_BASE;

				buffer[bytes_read] = variables_changed_since_load.count(variable_id) != 0 ? 1 : 0;

				++bytes_read;

				continue;
			}

			// Variable increased
			if (current_address >= VARIABLE_INCREASED_SINCE_LOAD_BASE &&
				current_address <= VARIABLE_INCREASED_SINCE_LOAD_BASE + TRACKED_ID_MAX) {
				const std::uint32_t variable_id = current_address - VARIABLE_INCREASED_SINCE_LOAD_BASE;

				buffer[bytes_read] = variables_increased_since_load.count(variable_id) != 0 ? 1 : 0;

				++bytes_read;

				continue;
			}

			// Variable decreased
			if (current_address >= VARIABLE_DECREASED_SINCE_LOAD_BASE &&
				current_address <= VARIABLE_DECREASED_SINCE_LOAD_BASE + TRACKED_ID_MAX) {
				const std::uint32_t variable_id = current_address - VARIABLE_DECREASED_SINCE_LOAD_BASE;

				buffer[bytes_read] = variables_decreased_since_load.count(variable_id) != 0 ? 1 : 0;

				++bytes_read;

				continue;
			}

			// ≪ Inventory ≫

			// Signed 32-bit count per item | item 0 unused

			if (current_address >= ITEM_BASE && current_address < STATE_BASE) {
				if (!Main_Data::game_party) {
					break;
				}
				const std::uint32_t relative_address = current_address - ITEM_BASE;
				const std::uint32_t item_id = relative_address / 4;
				const std::uint32_t byte_index = relative_address % 4;

				if (item_id == 0) {
					break;
				}
				const std::int32_t item_count =
					static_cast<std::int32_t>(Main_Data::game_party->GetItemCount(static_cast<int>(item_id)));
				const std::uint32_t raw_value = static_cast<std::uint32_t>(item_count);
				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);
				++bytes_read;
				continue;
			}
			// Item count changed
			if (current_address >= ITEM_CHANGED_SINCE_LOAD_BASE &&
				current_address <= ITEM_CHANGED_SINCE_LOAD_BASE + TRACKED_ID_MAX) {
				const std::uint32_t item_id = current_address - ITEM_CHANGED_SINCE_LOAD_BASE;
				buffer[bytes_read] = items_changed_since_load.count(item_id) != 0 ? 1 : 0;
				++bytes_read;
				continue;
			}
			// Item count increased
			if (current_address >= ITEM_INCREASED_SINCE_LOAD_BASE &&
				current_address <= ITEM_INCREASED_SINCE_LOAD_BASE + TRACKED_ID_MAX) {
				const std::uint32_t item_id = current_address - ITEM_INCREASED_SINCE_LOAD_BASE;
				buffer[bytes_read] = items_increased_since_load.count(item_id) != 0 ? 1 : 0;
				++bytes_read;

				continue;
			}
			// Item count decreased
			if (current_address >= ITEM_DECREASED_SINCE_LOAD_BASE &&
				current_address <= ITEM_DECREASED_SINCE_LOAD_BASE + TRACKED_ID_MAX) {
				const std::uint32_t item_id = current_address - ITEM_DECREASED_SINCE_LOAD_BASE;

				buffer[bytes_read] = items_decreased_since_load.count(item_id) != 0 ? 1 : 0;

				++bytes_read;

				continue;
			}

			// ≪ Map, Player & Party ≫

			// Map ID

			if (current_address >= CURRENT_MAP_ID && current_address < CURRENT_MAP_ID + 4) {
				if (!Main_Data::game_player) {
					break;
				}
				const std::uint32_t byte_index = current_address - CURRENT_MAP_ID;
				const std::int32_t map_id = static_cast<std::int32_t>(Main_Data::game_player->GetMapId());
				const std::uint32_t raw_value = static_cast<std::uint32_t>(map_id);
				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);
				++bytes_read;
				continue;
			}

			if (current_address >= PLAYER_X && current_address < PLAYER_X + 4) {
				if (!Main_Data::game_player) {
					break;
				}

				const std::uint32_t byte_index = current_address - PLAYER_X;

				const std::int32_t player_x = static_cast<std::int32_t>(Main_Data::game_player->GetX());
				const std::uint32_t raw_value = static_cast<std::uint32_t>(player_x);
				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;

				continue;
			}

			if (current_address >= PLAYER_Y && current_address < PLAYER_Y + 4) {
				if (!Main_Data::game_player) {
					break;
				}

				const std::uint32_t byte_index = current_address - PLAYER_Y;

				const std::int32_t player_y = static_cast<std::int32_t>(Main_Data::game_player->GetY());

				const std::uint32_t raw_value = static_cast<std::uint32_t>(player_y);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;

				continue;
			}
			// Steps reset on map change
			if (current_address >= STEPS && current_address < STEPS + 4) {
				const std::uint32_t byte_index = current_address - STEPS;

				const std::uint32_t raw_value = map_steps;

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;

				continue;
			}

			if (current_address >= PLAYER_DIRECTION && current_address < PLAYER_DIRECTION + 4) {
				const std::uint32_t byte_index = current_address - PLAYER_DIRECTION;

				std::int32_t direction = 0;

				if (Main_Data::game_player) {
					direction = static_cast<std::int32_t>(Main_Data::game_player->GetDirection());
				}

				const std::uint32_t raw_value = static_cast<std::uint32_t>(direction);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);
				++bytes_read;

				continue;
			}
			// Gold comes from save-compatible party data
			if (current_address >= GOLD && current_address < GOLD + 4) {
				if (!Main_Data::game_party) {
					break;
				}

				const std::uint32_t byte_index = current_address - GOLD;

				const std::int32_t gold =
					static_cast<std::int32_t>(Main_Data::game_party->GetSaveData().gold);

				const std::uint32_t raw_value = static_cast<std::uint32_t>(gold);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;

				continue;
			}

			if (current_address >= PARTY_SIZE && current_address < PARTY_SIZE + 4) {
				if (!Main_Data::game_party) {
					break;
				}

				const std::uint32_t byte_index = current_address - PARTY_SIZE;
				const std::int32_t party_size =
					static_cast<std::int32_t>(Main_Data::game_party->GetSaveData().party.size());

				const std::uint32_t raw_value = static_cast<std::uint32_t>(party_size);
				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);
				++bytes_read;

				continue;
			}
			// Party slots: actor ID | 0 = empty
			if (current_address >= PARTY_SLOT_BASE &&
				current_address < PARTY_SLOT_BASE + (PARTY_SLOT_COUNT * PARTY_SLOT_STRIDE)) {
				if (!Main_Data::game_party) {
					break;
				}
				const std::uint32_t relative_address = current_address - PARTY_SLOT_BASE;
				const std::uint32_t slot = relative_address / PARTY_SLOT_STRIDE;
				const std::uint32_t byte_index = relative_address % PARTY_SLOT_STRIDE;
				const auto& party = Main_Data::game_party->GetSaveData().party;
				std::int32_t actor_id = 0;
				if (slot < party.size()) {
					actor_id = static_cast<std::int32_t>(party[slot]);
				}
				const std::uint32_t raw_value = static_cast<std::uint32_t>(actor_id);
				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);
				++bytes_read;

				continue;
			}
			// Leader ID: 0 = empty party
			if (current_address >= PARTY_LEADER_ACTOR_ID && current_address < PARTY_LEADER_ACTOR_ID + 4) {
				if (!Main_Data::game_party) {
					break;
				}

				std::int32_t leader_actor_id = 0;

				const auto& party = Main_Data::game_party->GetSaveData().party;

				if (!party.empty()) {
					leader_actor_id = static_cast<std::int32_t>(party.front());
				}

				const std::uint32_t byte_index = current_address - PARTY_LEADER_ACTOR_ID;

				const std::uint32_t raw_value = static_cast<std::uint32_t>(leader_actor_id);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);
				++bytes_read;
				continue;
			}

			// ≪ Actors ≫

			if (current_address >= ACTOR_BASE + ACTOR_STRIDE && current_address < DERIVED_BASE) {
				if (!Main_Data::game_party) {
					break;
				}
				const std::uint32_t relative_address = current_address - ACTOR_BASE;
				const std::uint32_t actor_id = relative_address / ACTOR_STRIDE;
				const std::uint32_t actor_offset = relative_address % ACTOR_STRIDE;

				if (actor_id == 0) {
					break;
				}

				const auto* actor_data =
					lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));

				if (!actor_data) {
					break;
				}

				Game_Actor* runtime_actor = nullptr;

				if (Main_Data::game_actors) {
					runtime_actor = Main_Data::game_actors->GetActor(static_cast<int>(actor_id));
				}

				std::int32_t field_value = 0;
				std::uint32_t byte_index = 0;

				if (actor_offset >= ACTOR_ID_OFFSET && actor_offset < ACTOR_ID_OFFSET + 4) {
					field_value = static_cast<std::int32_t>(actor_id);

					byte_index = actor_offset - ACTOR_ID_OFFSET;
				} else if (actor_offset >= ACTOR_PARTY_POSITION_OFFSET &&
						   actor_offset < ACTOR_PARTY_POSITION_OFFSET + 4) {
					field_value = static_cast<std::int32_t>(
						Main_Data::game_party->GetActorPositionInParty(static_cast<int>(actor_id)));

					byte_index = actor_offset - ACTOR_PARTY_POSITION_OFFSET;
				} else if (actor_offset >= ACTOR_IN_PARTY_OFFSET &&
						   actor_offset < ACTOR_IN_PARTY_OFFSET + 4) {
					field_value = Main_Data::game_party->IsActorInParty(static_cast<int>(actor_id)) ? 1 : 0;

					byte_index = actor_offset - ACTOR_IN_PARTY_OFFSET;
				} else if (actor_offset >= ACTOR_HP_OFFSET && actor_offset < ACTOR_HP_OFFSET + 4) {
					if (!runtime_actor) {
						break;
					}

					field_value = static_cast<std::int32_t>(runtime_actor->GetHp());

					byte_index = actor_offset - ACTOR_HP_OFFSET;
				} else if (actor_offset >= ACTOR_MAX_HP_OFFSET && actor_offset < ACTOR_MAX_HP_OFFSET + 4) {
					if (!runtime_actor) {
						break;
					}

					field_value = static_cast<std::int32_t>(runtime_actor->GetMaxHp());

					byte_index = actor_offset - ACTOR_MAX_HP_OFFSET;
				} else if (actor_offset >= ACTOR_SP_OFFSET && actor_offset < ACTOR_SP_OFFSET + 4) {
					if (!runtime_actor) {
						break;
					}

					field_value = static_cast<std::int32_t>(runtime_actor->GetSp());

					byte_index = actor_offset - ACTOR_SP_OFFSET;
				} else if (actor_offset >= ACTOR_MAX_SP_OFFSET && actor_offset < ACTOR_MAX_SP_OFFSET + 4) {
					if (!runtime_actor) {
						break;
					}

					field_value = static_cast<std::int32_t>(runtime_actor->GetMaxSp());

					byte_index = actor_offset - ACTOR_MAX_SP_OFFSET;
				} else if (actor_offset >= ACTOR_LEVEL_OFFSET && actor_offset < ACTOR_LEVEL_OFFSET + 4) {
					if (!runtime_actor) {
						break;
					}

					field_value = static_cast<std::int32_t>(runtime_actor->GetLevel());

					byte_index = actor_offset - ACTOR_LEVEL_OFFSET;
				} else if (actor_offset >= ACTOR_EXP_OFFSET && actor_offset < ACTOR_EXP_OFFSET + 4) {
					if (!runtime_actor) {
						break;
					}
					field_value = static_cast<std::int32_t>(runtime_actor->GetExp());
					byte_index = actor_offset - ACTOR_EXP_OFFSET;
				}

				else if (actor_offset >= ACTOR_WEAPON_OFFSET && actor_offset < ACTOR_WEAPON_OFFSET + 4) {
					if (!runtime_actor) {
						break;
					}

					field_value = static_cast<std::int32_t>(runtime_actor->GetWeaponId());

					byte_index = actor_offset - ACTOR_WEAPON_OFFSET;
				}

				// Off-hand slot can hold a second weapon
				else if (actor_offset >= ACTOR_SHIELD_OFFSET && actor_offset < ACTOR_SHIELD_OFFSET + 4) {
					if (!runtime_actor) {
						break;
					}

					field_value = static_cast<std::int32_t>(runtime_actor->GetShieldId());

					byte_index = actor_offset - ACTOR_SHIELD_OFFSET;
				}

				else if (actor_offset >= ACTOR_BODY_OFFSET && actor_offset < ACTOR_BODY_OFFSET + 4) {
					if (!runtime_actor) {
						break;
					}

					field_value = static_cast<std::int32_t>(runtime_actor->GetArmorId());

					byte_index = actor_offset - ACTOR_BODY_OFFSET;
				}

				else if (actor_offset >= ACTOR_HEAD_OFFSET && actor_offset < ACTOR_HEAD_OFFSET + 4) {
					if (!runtime_actor) {
						break;
					}

					field_value = static_cast<std::int32_t>(runtime_actor->GetHelmetId());

					byte_index = actor_offset - ACTOR_HEAD_OFFSET;
				}

				else if (actor_offset >= ACTOR_ACCESSORY_OFFSET &&
						 actor_offset < ACTOR_ACCESSORY_OFFSET + 4) {
					if (!runtime_actor) {
						break;
					}

					field_value = static_cast<std::int32_t>(runtime_actor->GetAccessoryId());

					byte_index = actor_offset - ACTOR_ACCESSORY_OFFSET;
				} else {
					break;
				}

				const std::uint32_t raw_value = static_cast<std::uint32_t>(field_value);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;

				continue;
			}

			// ≪ Actor Skills ≫

			// 1 byte per actor/skill pair | 1 = learned

			if (current_address >= ACTOR_SKILL_BASE && current_address <= ACTOR_SKILL_REGION_END) {
				const std::uint32_t relative_address = current_address - ACTOR_SKILL_BASE;

				const std::uint32_t actor_id = relative_address / ACTOR_SKILL_STRIDE;

				const std::uint32_t skill_id = relative_address % ACTOR_SKILL_STRIDE;

				std::uint8_t learned = 0;

				// Invalid or unused IDs read as 0
				if (actor_id > 0 && actor_id <= ACTOR_SKILL_MAX_ID && skill_id > 0 &&
					skill_id <= ACTOR_SKILL_MAX_ID) {
					const auto* actor_data =
						lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));

					const auto* skill_data =
						lcf::ReaderUtil::GetElement(lcf::Data::skills, static_cast<int>(skill_id));

					if (actor_data && skill_data && Main_Data::game_actors) {
						Game_Actor* runtime_actor =
							Main_Data::game_actors->GetActor(static_cast<int>(actor_id));

						if (runtime_actor) {
							learned = runtime_actor->IsSkillLearned(static_cast<int>(skill_id)) ? 1 : 0;
						}
					}
				}

				buffer[bytes_read] = learned;

				++bytes_read;
				continue;
			}

			// ≪ Foreground Map Event ≫

			// ID 0 = no foreground map event

			if (current_address >= CURRENT_EVENT_ID && current_address < CURRENT_EVENT_ID + 4) {
				const std::uint32_t byte_index = current_address - CURRENT_EVENT_ID;

				const std::int32_t event_id =
					static_cast<std::int32_t>(Game_Map::GetInterpreter().GetCurrentEventId());

				const std::uint32_t raw_value = static_cast<std::uint32_t>(event_id);
				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);
				++bytes_read;
				continue;
			}
			// 1 = started by player interaction
			if (current_address >= CURRENT_EVENT_BY_DECISION &&
				current_address < CURRENT_EVENT_BY_DECISION + 4) {
				const std::uint32_t byte_index = current_address - CURRENT_EVENT_BY_DECISION;

				const int event_id = Game_Map::GetInterpreter().GetCurrentEventId();

				std::int32_t by_decision = 0;

				if (event_id > 0) {
					const auto* event = Game_Map::GetEvent(event_id);

					if (event && event->WasStartedByDecisionKey()) {
						by_decision = 1;
					}
				}

				const std::uint32_t raw_value = static_cast<std::uint32_t>(by_decision);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);
				++bytes_read;
				continue;
			}

			// ≪ Current Map Events ≫

			if (current_address >= EVENT_BASE + EVENT_STRIDE && current_address < BATTLE_BASE) {
				const std::uint32_t relative_address = current_address - EVENT_BASE;

				const std::uint32_t event_id = relative_address / EVENT_STRIDE;

				const std::uint32_t event_offset = relative_address % EVENT_STRIDE;

				if (event_id == 0) {
					break;
				}

				Game_Event* event = Game_Map::GetEvent(static_cast<int>(event_id));

				std::int32_t field_value = 0;
				std::uint32_t byte_index = 0;

				// Missing event ID reads as 0
				if (event_offset >= EVENT_ID_OFFSET && event_offset < EVENT_ID_OFFSET + 4) {
					field_value = event ? static_cast<std::int32_t>(event_id) : 0;

					byte_index = event_offset - EVENT_ID_OFFSET;
				}

				else if (event_offset >= EVENT_EXISTS_OFFSET && event_offset < EVENT_EXISTS_OFFSET + 4) {
					field_value = event ? 1 : 0;

					byte_index = event_offset - EVENT_EXISTS_OFFSET;
				}

				// Remaining fields require an existing event
				else if (!event) {
					field_value = 0;

					byte_index = event_offset % 4;
				}

				else if (event_offset >= EVENT_X_OFFSET && event_offset < EVENT_X_OFFSET + 4) {
					field_value = static_cast<std::int32_t>(event->GetX());

					byte_index = event_offset - EVENT_X_OFFSET;
				}

				else if (event_offset >= EVENT_Y_OFFSET && event_offset < EVENT_Y_OFFSET + 4) {
					field_value = static_cast<std::int32_t>(event->GetY());

					byte_index = event_offset - EVENT_Y_OFFSET;
				}

				else if (event_offset >= EVENT_DIRECTION_OFFSET &&
						 event_offset < EVENT_DIRECTION_OFFSET + 4) {
					field_value = static_cast<std::int32_t>(event->GetDirection());

					byte_index = event_offset - EVENT_DIRECTION_OFFSET;
				}
				// Active page: 0 = none
				else if (event_offset >= EVENT_ACTIVE_PAGE_OFFSET &&
						 event_offset < EVENT_ACTIVE_PAGE_OFFSET + 4) {
					const auto* active_page = event->GetActivePage();

					field_value = active_page ? static_cast<std::int32_t>(active_page->ID) : 0;

					byte_index = event_offset - EVENT_ACTIVE_PAGE_OFFSET;
				}
				// Active flag: 0 = inactive or erased
				else if (event_offset >= EVENT_ACTIVE_OFFSET && event_offset < EVENT_ACTIVE_OFFSET + 4) {
					field_value = event->IsActive() ? 1 : 0;

					byte_index = event_offset - EVENT_ACTIVE_OFFSET;
				}
				// Trigger: -1 without an active page | otherwise RPG Maker trigger value
				else if (event_offset >= EVENT_TRIGGER_OFFSET && event_offset < EVENT_TRIGGER_OFFSET + 4) {
					const auto trigger = event->GetTrigger();

					field_value = trigger.has_value() ? static_cast<std::int32_t>(trigger.value()) : -1;

					byte_index = event_offset - EVENT_TRIGGER_OFFSET;
				}

				else if (event_offset >= EVENT_WAITING_EXECUTION_OFFSET &&
						 event_offset < EVENT_WAITING_EXECUTION_OFFSET + 4) {
					field_value = event->IsWaitingForegroundExecution() ? 1 : 0;

					byte_index = event_offset - EVENT_WAITING_EXECUTION_OFFSET;
				}

				else if (event_offset >= EVENT_BY_DECISION_OFFSET &&
						 event_offset < EVENT_BY_DECISION_OFFSET + 4) {
					field_value = event->WasStartedByDecisionKey() ? 1 : 0;

					byte_index = event_offset - EVENT_BY_DECISION_OFFSET;
				} else {
					break;
				}
				const std::uint32_t raw_value = static_cast<std::uint32_t>(field_value);
				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);
				++bytes_read;
				continue;
			}

			// ≪ Last Finished Map Event ≫

			// Fields: 32-bit little-endian

			if ((current_address >= LAST_FINISHED_EVENT_ID && current_address < LAST_FINISHED_EVENT_ID + 4) ||
				(current_address >= LAST_FINISHED_EVENT_MAP_ID &&
				 current_address < LAST_FINISHED_EVENT_MAP_ID + 4) ||
				(current_address >= LAST_FINISHED_EVENT_PAGE &&
				 current_address < LAST_FINISHED_EVENT_PAGE + 4) ||
				(current_address >= LAST_FINISHED_EVENT_BY_DECISION &&
				 current_address < LAST_FINISHED_EVENT_BY_DECISION + 4) ||
				(current_address >= EVENT_FINISH_COUNTER && current_address < EVENT_FINISH_COUNTER + 4)) {
				std::uint32_t field_address = 0;
				std::uint32_t raw_value = 0;

				if (current_address >= LAST_FINISHED_EVENT_ID &&
					current_address < LAST_FINISHED_EVENT_ID + 4) {
					field_address = LAST_FINISHED_EVENT_ID;

					raw_value = static_cast<std::uint32_t>(last_finished_event_id);
				} else if (current_address >= LAST_FINISHED_EVENT_MAP_ID &&
						   current_address < LAST_FINISHED_EVENT_MAP_ID + 4) {
					field_address = LAST_FINISHED_EVENT_MAP_ID;

					raw_value = static_cast<std::uint32_t>(last_finished_event_map_id);
				} else if (current_address >= LAST_FINISHED_EVENT_PAGE &&
						   current_address < LAST_FINISHED_EVENT_PAGE + 4) {
					field_address = LAST_FINISHED_EVENT_PAGE;

					raw_value = static_cast<std::uint32_t>(last_finished_event_page);
				} else if (current_address >= LAST_FINISHED_EVENT_BY_DECISION &&
						   current_address < LAST_FINISHED_EVENT_BY_DECISION + 4) {
					field_address = LAST_FINISHED_EVENT_BY_DECISION;

					raw_value = static_cast<std::uint32_t>(last_finished_event_by_decision);
				} else {
					field_address = EVENT_FINISH_COUNTER;

					raw_value = event_finish_counter;
				}

				const std::uint32_t byte_index = current_address - field_address;

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;

				continue;
			}

			// ≪ Foreground Common Event ≫

			// ID 0 = no foreground common event

			if (current_address >= CURRENT_COMMON_EVENT_ID && current_address < CURRENT_COMMON_EVENT_ID + 4) {
				const std::uint32_t byte_index = current_address - CURRENT_COMMON_EVENT_ID;

				const std::int32_t common_event_id =
					static_cast<std::int32_t>(Game_Map::GetInterpreter().GetCurrentCommonEventId());

				const std::uint32_t raw_value = static_cast<std::uint32_t>(common_event_id);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);
				++bytes_read;
				continue;
			}

			// ≪ Playtime & Scene ≫

			// Playtime frames: restored from saves

			if (current_address >= PLAYTIME_FRAMES && current_address < PLAYTIME_FRAMES + 4) {
				const std::uint32_t byte_index = current_address - PLAYTIME_FRAMES;

				std::int32_t frame_count = 0;

				if (Main_Data::game_system) {
					frame_count = static_cast<std::int32_t>(Main_Data::game_system->GetFrameCounter());
				}
				const std::uint32_t raw_value = static_cast<std::uint32_t>(frame_count);
				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);
				++bytes_read;
				continue;
			}

			if (current_address >= PLAYTIME_SECONDS && current_address < PLAYTIME_SECONDS + 4) {
				const std::uint32_t byte_index = current_address - PLAYTIME_SECONDS;

				std::int32_t seconds = 0;

				if (Main_Data::game_system) {
					const std::int32_t frame_count =
						static_cast<std::int32_t>(Main_Data::game_system->GetFrameCounter());

					seconds = frame_count / 60;
				}

				const std::uint32_t raw_value = static_cast<std::uint32_t>(seconds);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;

				continue;
			}
			// Scene ID uses the stable EVMM mapping
			if (current_address >= CURRENT_SCENE && current_address < CURRENT_SCENE + 4) {
				const std::uint32_t byte_index = current_address - CURRENT_SCENE;

				SceneState scene_state = SceneState::Null;

				if (Scene::instance) {
					scene_state = SceneStateFromEasyRPG(static_cast<std::int32_t>(Scene::instance->type));
				}

				const std::uint32_t raw_value = static_cast<std::uint32_t>(scene_state);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);
				++bytes_read;

				continue;
			}

			// ≪ Battle State ≫

			// Active flag: 0 = no battle | 1 = battle running

			if (current_address >= BATTLE_ACTIVE && current_address < BATTLE_ACTIVE + 4) {
				const std::uint32_t byte_index = current_address - BATTLE_ACTIVE;

				const std::uint32_t battle_active = Game_Battle::IsBattleRunning() ? 1u : 0u;

				buffer[bytes_read] = static_cast<std::uint8_t>((battle_active >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			if (current_address >= CURRENT_TROOP_ID && current_address < CURRENT_TROOP_ID + 4) {
				const std::uint32_t byte_index = current_address - CURRENT_TROOP_ID;

				const std::uint32_t raw_value = static_cast<std::uint32_t>(current_troop_id);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			if (current_address >= ENEMY_COUNT && current_address < ENEMY_COUNT + 4) {
				const std::uint32_t byte_index = current_address - ENEMY_COUNT;

				std::uint32_t enemy_count = 0;

				if (Game_Battle::IsBattleRunning() && Main_Data::game_enemyparty) {
					enemy_count = static_cast<std::uint32_t>(Main_Data::game_enemyparty->GetBattlerCount());
				}

				buffer[bytes_read] = static_cast<std::uint8_t>((enemy_count >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}
			// Turn: 0 before the first turn or outside battle
			if (current_address >= BATTLE_TURN && current_address < BATTLE_TURN + 4) {
				const std::uint32_t byte_index = current_address - BATTLE_TURN;

				std::uint32_t battle_turn = 0;

				if (Game_Battle::IsBattleRunning()) {
					battle_turn = static_cast<std::uint32_t>(Game_Battle::GetTurn());
				}
				buffer[bytes_read] = static_cast<std::uint8_t>((battle_turn >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			// ≪ Allied Battle Actions ≫

			if (current_address >= LAST_ACTION_TYPE && current_address < LAST_ACTION_TYPE + 4) {
				const std::uint32_t byte_index = current_address - LAST_ACTION_TYPE;

				const std::uint32_t raw_value = static_cast<std::uint32_t>(last_action_type);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			if (current_address >= LAST_ACTION_ACTOR_ID && current_address < LAST_ACTION_ACTOR_ID + 4) {
				const std::uint32_t byte_index = current_address - LAST_ACTION_ACTOR_ID;

				const std::uint32_t raw_value = last_action_actor_id;

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			if (current_address >= LAST_SKILL_ID && current_address < LAST_SKILL_ID + 4) {
				const std::uint32_t byte_index = current_address - LAST_SKILL_ID;

				const std::uint32_t raw_value = last_skill_id;

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			// ≪ Last Finished Battle ≫

			// Troop ID: 0 until a battle finishes

			if (current_address >= LAST_BATTLE_TROOP_ID && current_address < LAST_BATTLE_TROOP_ID + 4) {
				const std::uint32_t byte_index = current_address - LAST_BATTLE_TROOP_ID;

				const std::uint32_t raw_value = static_cast<std::uint32_t>(last_battle_troop_id);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			if (current_address >= LAST_BATTLE_TURNS && current_address < LAST_BATTLE_TURNS + 4) {
				const std::uint32_t byte_index = current_address - LAST_BATTLE_TURNS;

				const std::uint32_t raw_value = last_battle_turns;

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			// ≪ Enemies ≫

			// 0x100-byte block per troop slot

			if (current_address >= ENEMY_BASE && current_address < ACTOR_SKILL_BASE) {
				const std::uint32_t relative_address = current_address - ENEMY_BASE;

				const std::uint32_t enemy_slot = relative_address / ENEMY_STRIDE;

				const std::uint32_t enemy_offset = relative_address % ENEMY_STRIDE;

				Game_Enemy* enemy = nullptr;

				if (Game_Battle::IsBattleRunning() && Main_Data::game_enemyparty) {
					enemy = Main_Data::game_enemyparty->GetEnemy(static_cast<int>(enemy_slot));
				}

				std::int32_t field_value = 0;
				std::uint32_t byte_index = 0;

				if (enemy_offset >= ENEMY_ID_OFFSET && enemy_offset < ENEMY_ID_OFFSET + 4) {
					field_value = enemy ? static_cast<std::int32_t>(enemy->GetId()) : 0;

					byte_index = enemy_offset - ENEMY_ID_OFFSET;
				}

				else if (enemy_offset >= ENEMY_HP_OFFSET && enemy_offset < ENEMY_HP_OFFSET + 4) {
					field_value = enemy ? static_cast<std::int32_t>(enemy->GetHp()) : 0;

					byte_index = enemy_offset - ENEMY_HP_OFFSET;
				}

				else if (enemy_offset >= ENEMY_MAX_HP_OFFSET && enemy_offset < ENEMY_MAX_HP_OFFSET + 4) {
					field_value = enemy ? static_cast<std::int32_t>(enemy->GetMaxHp()) : 0;

					byte_index = enemy_offset - ENEMY_MAX_HP_OFFSET;
				}

				else if (enemy_offset >= ENEMY_SP_OFFSET && enemy_offset < ENEMY_SP_OFFSET + 4) {
					field_value = enemy ? static_cast<std::int32_t>(enemy->GetSp()) : 0;

					byte_index = enemy_offset - ENEMY_SP_OFFSET;
				}

				else if (enemy_offset >= ENEMY_MAX_SP_OFFSET && enemy_offset < ENEMY_MAX_SP_OFFSET + 4) {
					field_value = enemy ? static_cast<std::int32_t>(enemy->GetMaxSp()) : 0;

					byte_index = enemy_offset - ENEMY_MAX_SP_OFFSET;
				}
				// Alive: 0 = dead | 1 = alive
				else if (enemy_offset >= ENEMY_ALIVE_OFFSET && enemy_offset < ENEMY_ALIVE_OFFSET + 4) {
					field_value = enemy && !enemy->IsDead() ? 1 : 0;

					byte_index = enemy_offset - ENEMY_ALIVE_OFFSET;
				} else {
					break;
				}

				const std::uint32_t raw_value = static_cast<std::uint32_t>(field_value);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			// ≪ Battle Result & Finish Counter ≫

			if (current_address >= LAST_BATTLE_RESULT && current_address < LAST_BATTLE_RESULT + 4) {
				const std::uint32_t byte_index = current_address - LAST_BATTLE_RESULT;

				const std::uint32_t raw_value = static_cast<std::uint32_t>(last_battle_result);

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			if (current_address >= BATTLE_FINISH_COUNTER && current_address < BATTLE_FINISH_COUNTER + 4) {
				const std::uint32_t byte_index = current_address - BATTLE_FINISH_COUNTER;

				const std::uint32_t raw_value = battle_finish_counter;

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			// ≪ Allied Item & Action Counters ≫

			if (current_address >= LAST_ITEM_ID && current_address < LAST_ITEM_ID + 4) {
				const std::uint32_t byte_index = current_address - LAST_ITEM_ID;

				const std::uint32_t raw_value = last_item_id;

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			if (current_address >= ACTION_COUNTER && current_address < ACTION_COUNTER + 4) {
				const std::uint32_t byte_index = current_address - ACTION_COUNTER;

				const std::uint32_t raw_value = action_counter;

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}

			if (current_address >= DEFEND_COUNT && current_address < DEFEND_COUNT + 4) {
				const std::uint32_t byte_index = current_address - DEFEND_COUNT;

				const std::uint32_t raw_value = defend_count;

				buffer[bytes_read] = static_cast<std::uint8_t>((raw_value >> (byte_index * 8)) & 0xFF);

				++bytes_read;
				continue;
			}
			break;
		}
		return bytes_read;
	}

	// ≪ Save Protection & Tracking Resets ≫

	void BeginSaveLoad() {
		loading_save = true;

		++load_counter;

		DebugSection("RUN LOAD");

		EvmmDebug("RUN LOAD",
				  fmt::format("Load Counter | Value={} | Addr=0x{:08X}", load_counter, LOAD_COUNTER));

		EvmmDebug("RUN LOAD", fmt::format("One Session | INVALIDATED BY LOAD"));

		DebugSectionEnd();

		ResetRuntimeTracking();
	}

	void EndSaveLoad() {
		// Clear changes made through setters during save loading

		ResetRuntimeTracking();

		loading_save = false;
		EvmmDebug("RUN LOAD", fmt::format("RA Memory: Save loading finished."));
	}

	bool IsLoadingSave() {
		return loading_save;
	}

	void ResetRuntimeTracking() {

		switches_turned_on_since_load.clear();
		switches_turned_off_since_load.clear();
		variables_changed_since_load.clear();
		last_battle_result = BattleResultState::None;
		last_action_type = BattleActionState::None;
		last_action_actor_id = 0;
		last_item_id = 0;
		action_counter = 0;
		battle_finish_counter = 0;
		variables_increased_since_load.clear();
		variables_decreased_since_load.clear();
		items_changed_since_load.clear();
		items_increased_since_load.clear();
		items_decreased_since_load.clear();
		last_finished_event_id = 0;
		last_finished_event_map_id = 0;
		last_battle_troop_id = 0;
		active_battle_troop_id = 0;
		last_finished_event_page = 0;
		last_finished_event_by_decision = 0;
		event_finish_counter = 0;
		last_battle_turns = 0;
		defend_count = 0;
		EvmmDebug(loading_save ? "RUN LOAD" : "RUN", fmt::format("RA Memory: Runtime tracking reset."));
	}

	void ResetRunTracking() {
		load_counter = 0;
		last_action_type = BattleActionState::None;
		last_battle_result = BattleResultState::None;
		last_battle_turns = 0;
		last_action_actor_id = 0;

		DebugSection("RUN");

		EvmmDebug("RUN",
				  fmt::format("New Run | Load Counter={} | Addr=0x{:08X}", load_counter, LOAD_COUNTER));
		DebugSectionEnd();
	}

	// ≪ Notifications: Switches, Variables & Items ≫

	void NotifySwitchChanged(std::uint32_t switch_id, bool old_value, bool new_value) {
		if (loading_save || !IsTrackableId(switch_id)) {
			return;
		}
		if (old_value == new_value) {
			return;
		}
		if (!old_value && new_value) {
			last_action_type = BattleActionState::None;
			last_action_actor_id = 0;
		}
		const auto* switch_data =
			lcf::ReaderUtil::GetElement(lcf::Data::switches, static_cast<int>(switch_id));
		const std::uint32_t address = SwitchAddress(switch_id);
		const char* old_state = old_value ? "ON" : "OFF";
		const char* new_state = new_value ? "ON" : "OFF";
		const std::uint8_t old_raw = old_value ? 0x01 : 0x00;
		const std::uint8_t new_raw = new_value ? 0x01 : 0x00;
		if (switch_data) {
			DebugSection("SWITCH");
			EvmmDebug("SWITCH",
					  fmt::format("RA Switch Change: Switch {} \"{}\" | Addr=0x{:08X} | Old={} | New={}",
								  switch_id, switch_data->name, SwitchAddress(switch_id), old_value ? 1 : 0,
								  new_value ? 1 : 0));
			DebugSectionEnd();
		} else {
			DebugSection("SWITCH");
			EvmmDebug(
				"SWITCH",
				fmt::format(
					"RA Switch Change: Switch {} \"Unknown Switch\" | Addr=0x{:08X} | {} (0x{:02X}) -> {} (0x{:02X})",
					switch_id, address, old_state, old_raw, new_state, new_raw));
			DebugSectionEnd();
		}
		if (!old_value && new_value) {
			switches_turned_on_since_load.insert(switch_id);
		}
		if (old_value && !new_value) {
			switches_turned_off_since_load.insert(switch_id);
		}
	}

	void NotifyVariableChanged(std::uint32_t variable_id, std::int32_t old_value, std::int32_t new_value) {
		if (loading_save || !IsTrackableId(variable_id)) {
			return;
		}

		if (old_value == new_value) {
			return;
		}

		const auto* variable =
			lcf::ReaderUtil::GetElement(lcf::Data::variables, static_cast<int>(variable_id));

		const std::uint32_t address = VariableAddress(variable_id);

		if (variable) {
			DebugSection("VARIABLE");
			EvmmDebug(
				"VARIABLE",
				fmt::format(
					"RA Variable Change: Variable {} \"{}\" | Addr=0x{:08X} | Old={} | New={} | NewHex=0x{:08X}",
					variable_id, variable->name, address, old_value, new_value,
					static_cast<std::uint32_t>(new_value)));
			DebugSectionEnd();
		} else {
			DebugSection("VARIABLE");
			EvmmDebug(
				"VARIABLE",
				fmt::format(
					"RA Variable Change: Variable {} \"Unknown Variable\" | Addr=0x{:08X} | Old={} | New={} | NewHex=0x{:08X}",
					variable_id, address, old_value, new_value, static_cast<std::uint32_t>(new_value)));
			DebugSectionEnd();
		}

		variables_changed_since_load.insert(variable_id);

		if (new_value > old_value) {
			variables_increased_since_load.insert(variable_id);
		}

		if (new_value < old_value) {
			variables_decreased_since_load.insert(variable_id);
		}
	}

	void NotifyItemChanged(std::uint32_t item_id, std::int32_t old_count, std::int32_t new_count) {
		if (loading_save || !IsTrackableId(item_id)) {
			return;
		}
		if (old_count == new_count) {
			return;
		}
		const auto* item = lcf::ReaderUtil::GetElement(lcf::Data::items, static_cast<int>(item_id));
		const std::uint32_t address = ItemAddress(item_id);
		if (item) {
			DebugSection("ITEM");
			EvmmDebug("ITEM", fmt::format("RA Item Change: Item {} \"{}\" | Addr=0x{:08X} | Old={} | New={}",
										  item_id, item->name, address, old_count, new_count));
			DebugSectionEnd();
		} else {
			DebugSection("ITEM");
			EvmmDebug(
				"ITEM",
				fmt::format("RA Item Change: Item {} \"Unknown Item\" | Addr=0x{:08X} | Old={} | New={}",
							item_id, address, old_count, new_count));
			DebugSectionEnd();
		}
		items_changed_since_load.insert(item_id);
		if (new_count > old_count) {
			items_increased_since_load.insert(item_id);
		}
		if (new_count < old_count) {
			items_decreased_since_load.insert(item_id);
		}
	}

	// ≪ Notifications: Map, Player, Gold & Scene ≫

	void NotifyMapChanged(std::int32_t old_map_id, std::int32_t new_map_id) {
		if (old_map_id == new_map_id) {
			return;
		}
		// A map change resets the step count
		map_steps = 0;
		const auto* old_map = lcf::ReaderUtil::GetElement(lcf::Data::treemap.maps, old_map_id);
		const auto* new_map = lcf::ReaderUtil::GetElement(lcf::Data::treemap.maps, new_map_id);
		const std::uint32_t raw_value = static_cast<std::uint32_t>(new_map_id);
		if (old_map && new_map) {
			DebugSection("MAP");
			EvmmDebug(
				"MAP",
				fmt::format(
					"RA Map Change: Map {} \"{}\" -> Map {} \"{}\" | Addr=0x{:08X} | Value={} (0x{:08X})",
					old_map_id, old_map->name, new_map_id, new_map->name, CURRENT_MAP_ID, new_map_id,
					raw_value));
			DebugSectionEnd();
			return;
		}
		if (new_map) {
			DebugSection("MAP");
			EvmmDebug(
				"MAP",
				fmt::format("RA Map Change: Map {} -> Map {} \"{}\" | Addr=0x{:08X} | Value={} (0x{:08X})",
							old_map_id, new_map_id, new_map->name, CURRENT_MAP_ID, new_map_id, raw_value));
			DebugSectionEnd();
			return;
		}
		EvmmDebug("MAP",
				  fmt::format(
					  "RA Map Change: Map {} -> Map {} \"Unknown Map\" | Addr=0x{:08X} | Value={} (0x{:08X})",
					  old_map_id, new_map_id, CURRENT_MAP_ID, new_map_id, raw_value));
	}

	void NotifyPlayerPositionChanged(std::int32_t old_x, std::int32_t old_y, std::int32_t new_x,
									 std::int32_t new_y) {
		if (old_x == new_x && old_y == new_y) {
			return;
		}

		DebugSection("PLAYER POSITION");

		EvmmDebug("PLAYER POSITION", fmt::format("X | Addr=0x{:08X} | {} -> {}", PLAYER_X, old_x, new_x));

		EvmmDebug("PLAYER POSITION", fmt::format("Y | Addr=0x{:08X} | {} -> {}", PLAYER_Y, old_y, new_y));

		EvmmDebug("PLAYER POSITION",
				  fmt::format("Current Position | X={} | Y={} | XAddr=0x{:08X} | YAddr=0x{:08X}", new_x,
							  new_y, PLAYER_X, PLAYER_Y));

		DebugSectionEnd();
	}

	void NotifyPlayerDirectionChanged(std::int32_t old_direction, std::int32_t new_direction) {
		if (old_direction == new_direction) {
			return;
		}

		auto DirectionToString = [](std::int32_t direction) -> const char* {
			switch (direction) {
			case 0:
				return "UP";

			case 1:
				return "RIGHT";

			case 2:
				return "DOWN";

			case 3:
				return "LEFT";

			case 4:
				return "UP-RIGHT";

			case 5:
				return "DOWN-RIGHT";

			case 6:
				return "DOWN-LEFT";

			case 7:
				return "UP-LEFT";

			default:
				return "UNKNOWN";
			}
		};

		DebugSection("PLAYER DIRECTION");

		EvmmDebug("PLAYER DIRECTION",
				  fmt::format("Direction | {} ({}) -> {} ({}) | Addr=0x{:08X}",
							  DirectionToString(old_direction), old_direction,
							  DirectionToString(new_direction), new_direction, PLAYER_DIRECTION));

		if (Main_Data::game_player) {
			EvmmDebug("PLAYER DIRECTION",
					  fmt::format("Map={} | Position=({}, {})", Main_Data::game_player->GetMapId(),
								  Main_Data::game_player->GetX(), Main_Data::game_player->GetY()));
		}
		DebugSectionEnd();
	}

	void NotifyPlayerStep() {
		if (loading_save) {
			return;
		}

		++map_steps;

		DebugSection("PLAYER STEPS");

		if (Main_Data::game_player) {
			EvmmDebug("PLAYER STEPS", fmt::format("Map={} | Steps={} | Addr=0x{:08X}",
												  Main_Data::game_player->GetMapId(), map_steps, STEPS));

			EvmmDebug("PLAYER STEPS", fmt::format("Position | X={} | Y={}", Main_Data::game_player->GetX(),
												  Main_Data::game_player->GetY()));
		} else {
			EvmmDebug("PLAYER STEPS", fmt::format("Steps={} | Addr=0x{:08X}", map_steps, STEPS));
		}
		DebugSectionEnd();
	}

	void NotifyGoldChanged(std::int32_t old_gold, std::int32_t new_gold) {
		if (old_gold == new_gold) {
			return;
		}

		DebugSection("GOLD");

		EvmmDebug("GOLD", fmt::format("Source={} | Gold | Addr=0x{:08X} | {} -> {}",
									  loading_save ? "SAVE LOAD" : "GAMEPLAY", GOLD, old_gold, new_gold));

		if (new_gold > old_gold) {
			EvmmDebug("GOLD", fmt::format("Change | GAIN | Amount=+{}", new_gold - old_gold));
		} else {
			EvmmDebug("GOLD", fmt::format("Change | LOSS | Amount=-{}", old_gold - new_gold));
		}

		DebugSectionEnd();
	}

	void NotifySceneChanged(std::int32_t old_scene_type, std::int32_t new_scene_type) {
		const SceneState old_state = SceneStateFromEasyRPG(old_scene_type);

		const SceneState new_state = SceneStateFromEasyRPG(new_scene_type);

		if (old_state == new_state) {
			return;
		}

		DebugSection("SCENE");

		EvmmDebug("SCENE",
				  fmt::format("Scene | {} ({}) -> {} ({}) | Addr=0x{:08X}", SceneStateName(old_state),
							  static_cast<std::uint32_t>(old_state), SceneStateName(new_state),
							  static_cast<std::uint32_t>(new_state), CURRENT_SCENE));
		DebugSectionEnd();
	}

	// ≪ Notifications: Party & Actors ≫

	void NotifyPartyChanged(const std::vector<std::int16_t>& old_party,
							const std::vector<std::int16_t>& new_party) {
		if (old_party == new_party) {
			return;
		}

		DebugSection("PARTY");
		EvmmDebug("PARTY", fmt::format("Source={} | Size Addr=0x{:08X} | {} -> {}",
									   loading_save ? "SAVE LOAD" : "GAMEPLAY", PARTY_SIZE, old_party.size(),
									   new_party.size()));

		const std::int32_t leader_id = new_party.empty() ? 0 : static_cast<std::int32_t>(new_party.front());

		EvmmDebug("PARTY",
				  fmt::format("Leader | Addr=0x{:08X} | Actor={}", PARTY_LEADER_ACTOR_ID, leader_id));

		for (std::uint32_t slot = 0; slot < PARTY_SLOT_COUNT; ++slot) {
			const std::uint32_t slot_address = PartySlotAddress(slot);

			if (slot >= new_party.size()) {
				EvmmDebug("PARTY", fmt::format("Slot {} | Addr=0x{:08X} | Empty", slot, slot_address));

				continue;
			}

			const std::uint32_t actor_id = static_cast<std::uint32_t>(new_party[slot]);

			const auto* actor = lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));
			const std::uint32_t actor_address = ActorAddress(actor_id);
			const std::uint32_t position_address = ActorPartyPositionAddress(actor_id);
			const std::uint32_t in_party_address = ActorInPartyAddress(actor_id);
			if (actor) {
				EvmmDebug(
					"PARTY",
					fmt::format(
						"Slot {} | Addr=0x{:08X} | Actor {} \"{}\" | ActorBase=0x{:08X} | PartyPosAddr=0x{:08X} | InPartyAddr=0x{:08X}",
						slot, slot_address, actor_id, actor->name, actor_address, position_address,
						in_party_address));
			} else {
				EvmmDebug(
					"PARTY",
					fmt::format(
						"Slot {} | Addr=0x{:08X} | Actor {} \"Unknown Actor\" | ActorBase=0x{:08X} | PartyPosAddr=0x{:08X} | InPartyAddr=0x{:08X}",
						slot, slot_address, actor_id, actor_address, position_address, in_party_address));
			}
		}
		RetroAchievementsMemory::DebugTestPartyVitals();
		RetroAchievementsMemory::DebugTestAllActorSkills();
		DebugSectionEnd();
	}

	void NotifyActorLevelChanged(std::uint32_t actor_id, std::int32_t old_level, std::int32_t new_level) {
		if (old_level == new_level) {
			return;
		}

		if (!Main_Data::game_party || !Main_Data::game_party->IsActorInParty(static_cast<int>(actor_id))) {
			return;
		}

		const auto* actor_data = lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));

		DebugSection("ACTOR LEVEL");

		if (actor_data) {
			EvmmDebug("ACTOR LEVEL", fmt::format("Actor {} \"{}\"", actor_id, actor_data->name));
		} else {
			EvmmDebug("ACTOR LEVEL", fmt::format("Actor {}", actor_id));
		}

		EvmmDebug("ACTOR LEVEL", fmt::format("Level | Addr=0x{:08X} | {} -> {}", ActorLevelAddress(actor_id),
											 old_level, new_level));

		if (new_level > old_level) {
			EvmmDebug("ACTOR LEVEL", fmt::format("Change | LEVEL UP | Amount=+{}", new_level - old_level));
		} else {
			EvmmDebug("ACTOR LEVEL", fmt::format("Change | LEVEL DOWN | Amount=-{}", old_level - new_level));
		}

		DebugSectionEnd();
	}

	void NotifyActorExpChanged(std::uint32_t actor_id, std::int32_t old_exp, std::int32_t new_exp) {
		if (old_exp == new_exp) {
			return;
		}

		if (!Main_Data::game_party || !Main_Data::game_party->IsActorInParty(static_cast<int>(actor_id))) {
			return;
		}

		const auto* actor_data = lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));

		DebugSection("ACTOR EXP");

		if (actor_data) {
			EvmmDebug("ACTOR EXP", fmt::format("Actor {} \"{}\"", actor_id, actor_data->name));
		} else {
			EvmmDebug("ACTOR EXP", fmt::format("Actor {}", actor_id));
		}

		EvmmDebug("ACTOR EXP",
				  fmt::format("EXP | Addr=0x{:08X} | {} -> {}", ActorExpAddress(actor_id), old_exp, new_exp));

		if (new_exp > old_exp) {
			EvmmDebug("ACTOR EXP", fmt::format("Change | GAIN | Amount=+{}", new_exp - old_exp));
		} else {
			EvmmDebug("ACTOR EXP", fmt::format("Change | LOSS | Amount=-{}", old_exp - new_exp));
		}

		DebugSectionEnd();
	}

	void NotifyActorHpChanged(std::uint32_t actor_id, std::int32_t old_hp, std::int32_t new_hp,
							  std::int32_t max_hp) {
		if (old_hp == new_hp) {
			return;
		}

		// Report active party members only
		if (!Main_Data::game_party || !Main_Data::game_party->IsActorInParty(static_cast<int>(actor_id))) {
			return;
		}

		const auto* actor_data = lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));

		DebugSection("ACTOR HP");

		if (actor_data) {
			EvmmDebug("ACTOR HP", fmt::format("Actor {} \"{}\"", actor_id, actor_data->name));
		} else {
			EvmmDebug("ACTOR HP", fmt::format("Actor {}", actor_id));
		}

		EvmmDebug("ACTOR HP",
				  fmt::format("HP | Addr=0x{:08X} | {} -> {} | Max={} | MaxAddr=0x{:08X}",
							  ActorHpAddress(actor_id), old_hp, new_hp, max_hp, ActorMaxHpAddress(actor_id)));

		if (new_hp > old_hp) {
			EvmmDebug("ACTOR HP", fmt::format("Change | RECOVERY | Amount=+{}", new_hp - old_hp));
		} else {
			EvmmDebug("ACTOR HP", fmt::format("Change | LOSS | Amount=-{}", old_hp - new_hp));
		}

		DebugSectionEnd();
	}

	void NotifyActorMaxHpChanged(std::uint32_t actor_id, std::int32_t old_max_hp, std::int32_t new_max_hp,
								 std::int32_t current_hp) {
		if (old_max_hp == new_max_hp) {
			return;
		}

		if (!Main_Data::game_party || !Main_Data::game_party->IsActorInParty(static_cast<int>(actor_id))) {
			return;
		}

		const auto* actor_data = lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));

		DebugSection("ACTOR MAX HP");

		if (actor_data) {
			EvmmDebug("ACTOR MAX HP", fmt::format("Actor {} \"{}\"", actor_id, actor_data->name));
		} else {
			EvmmDebug("ACTOR MAX HP", fmt::format("Actor {}", actor_id));
		}

		EvmmDebug("ACTOR MAX HP",
				  fmt::format("Max HP | Addr=0x{:08X} | {} -> {} | Current HP={} | HpAddr=0x{:08X}",
							  ActorMaxHpAddress(actor_id), old_max_hp, new_max_hp, current_hp,
							  ActorHpAddress(actor_id)));

		DebugSectionEnd();
	}

	void NotifyActorSpChanged(std::uint32_t actor_id, std::int32_t old_sp, std::int32_t new_sp,
							  std::int32_t max_sp) {
		if (old_sp == new_sp) {
			return;
		}

		if (!Main_Data::game_party || !Main_Data::game_party->IsActorInParty(static_cast<int>(actor_id))) {
			return;
		}

		const auto* actor_data = lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));

		DebugSection("ACTOR SP");

		if (actor_data) {
			EvmmDebug("ACTOR SP", fmt::format("Actor {} \"{}\"", actor_id, actor_data->name));
		} else {
			EvmmDebug("ACTOR SP", fmt::format("Actor {}", actor_id));
		}

		EvmmDebug("ACTOR SP",
				  fmt::format("SP | Addr=0x{:08X} | {} -> {} | Max={} | MaxAddr=0x{:08X}",
							  ActorSpAddress(actor_id), old_sp, new_sp, max_sp, ActorMaxSpAddress(actor_id)));

		if (new_sp > old_sp) {
			EvmmDebug("ACTOR SP", fmt::format("Change | RECOVERY | Amount=+{}", new_sp - old_sp));
		} else {
			EvmmDebug("ACTOR SP", fmt::format("Change | COST/LOSS | Amount=-{}", old_sp - new_sp));
		}

		DebugSectionEnd();
	}

	void NotifyActorMaxSpChanged(std::uint32_t actor_id, std::int32_t old_max_sp, std::int32_t new_max_sp,
								 std::int32_t current_sp) {
		if (old_max_sp == new_max_sp) {
			return;
		}

		if (!Main_Data::game_party || !Main_Data::game_party->IsActorInParty(static_cast<int>(actor_id))) {
			return;
		}

		const auto* actor_data = lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));

		DebugSection("ACTOR MAX SP");

		if (actor_data) {
			EvmmDebug("ACTOR MAX SP", fmt::format("Actor {} \"{}\"", actor_id, actor_data->name));
		} else {
			EvmmDebug("ACTOR MAX SP", fmt::format("Actor {}", actor_id));
		}

		EvmmDebug("ACTOR MAX SP",
				  fmt::format("Max SP | Addr=0x{:08X} | {} -> {} | Current SP={} | SpAddr=0x{:08X}",
							  ActorMaxSpAddress(actor_id), old_max_sp, new_max_sp, current_sp,
							  ActorSpAddress(actor_id)));

		DebugSectionEnd();
	}

	void NotifyActorEquipmentChanged(std::uint32_t actor_id, std::int32_t equip_type,
									 std::int32_t old_item_id, std::int32_t new_item_id) {
		if (old_item_id == new_item_id) {
			return;
		}

		// Skip equipment notifications during save restoration
		if (loading_save) {
			return;
		}

		const char* slot_name = nullptr;

		std::uint32_t address = 0;

		switch (equip_type) {
		case 1:
			slot_name = "WEAPON";

			address = ActorWeaponAddress(actor_id);

			break;

		case 2:
			slot_name = "SHIELD / OFF-HAND";

			address = ActorShieldAddress(actor_id);

			break;

		case 3:
			slot_name = "BODY";

			address = ActorBodyAddress(actor_id);

			break;

		case 4:
			slot_name = "HEAD";

			address = ActorHeadAddress(actor_id);

			break;
		case 5:
			slot_name = "ACCESSORY";

			address = ActorAccessoryAddress(actor_id);

			break;

		default:
			return;
		}

		const auto* actor_data = lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));

		const auto* old_item =
			old_item_id > 0 ? lcf::ReaderUtil::GetElement(lcf::Data::items, static_cast<int>(old_item_id))
							: nullptr;

		const auto* new_item =
			new_item_id > 0 ? lcf::ReaderUtil::GetElement(lcf::Data::items, static_cast<int>(new_item_id))
							: nullptr;

		DebugSection("ACTOR EQUIPMENT");

		if (actor_data) {
			EvmmDebug("ACTOR EQUIPMENT", fmt::format("Actor {} \"{}\"", actor_id, actor_data->name));
		} else {
			EvmmDebug("ACTOR EQUIPMENT", fmt::format("Actor {}", actor_id));
		}

		EvmmDebug("ACTOR EQUIPMENT", fmt::format("Slot | {} | Addr=0x{:08X}", slot_name, address));

		if (old_item_id <= 0) {
			EvmmDebug("ACTOR EQUIPMENT", fmt::format("Old | 0 | None"));
		} else if (old_item) {
			EvmmDebug("ACTOR EQUIPMENT", fmt::format("Old | {} \"{}\"", old_item_id, old_item->name));
		} else {
			EvmmDebug("ACTOR EQUIPMENT", fmt::format("Old | {} \"Unknown Item\"", old_item_id));
		}

		if (new_item_id <= 0) {
			EvmmDebug("ACTOR EQUIPMENT", fmt::format("New | 0 | None"));
		} else if (new_item) {
			EvmmDebug("ACTOR EQUIPMENT", fmt::format("New | {} \"{}\"", new_item_id, new_item->name));
		} else {
			EvmmDebug("ACTOR EQUIPMENT", fmt::format("New | {} \"Unknown Item\"", new_item_id));
		}

		if (old_item_id == 0 && new_item_id > 0) {
			EvmmDebug("ACTOR EQUIPMENT", fmt::format("Change | EQUIPPED"));
		} else if (old_item_id > 0 && new_item_id == 0) {
			EvmmDebug("ACTOR EQUIPMENT", fmt::format("Change | UNEQUIPPED"));
		} else {
			EvmmDebug("ACTOR EQUIPMENT", fmt::format("Change | REPLACED"));
		}

		DebugSectionEnd();
	}

	void NotifyActorSkillChanged(std::uint32_t actor_id, std::uint32_t skill_id, bool old_value,
								 bool new_value) {
		if (old_value == new_value) {
			return;
		}

		const auto* actor_data = lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));

		const auto* skill_data = lcf::ReaderUtil::GetElement(lcf::Data::skills, static_cast<int>(skill_id));

		DebugSection("ACTOR SKILL");

		if (actor_data) {
			EvmmDebug("ACTOR SKILL", fmt::format("Actor {} \"{}\"", actor_id, actor_data->name));
		} else {
			EvmmDebug("ACTOR SKILL", fmt::format("Actor {}", actor_id));
		}

		if (skill_data) {
			EvmmDebug("ACTOR SKILL", fmt::format("Skill {} \"{}\"", skill_id, skill_data->name));
		} else {
			EvmmDebug("ACTOR SKILL", fmt::format("Skill {}", skill_id));
		}

		EvmmDebug("ACTOR SKILL", fmt::format("Addr=0x{:08X}", ActorSkillAddress(actor_id, skill_id)));

		EvmmDebug("ACTOR SKILL", fmt::format("State | {} -> {}", old_value ? "LEARNED" : "NOT LEARNED",
											 new_value ? "LEARNED" : "NOT LEARNED"));

		DebugSectionEnd();
	}

	// ≪ Notifications: Map & Common Events ≫

	void NotifyEventStarted(std::int32_t map_id, std::int32_t event_id, bool by_decision_key) {
		Game_Event* event = Game_Map::GetEvent(event_id);

		DebugSection("EVENT START");

		if (event) {
			std::int32_t page_id = 0;

			const auto* active_page = event->GetActivePage();

			if (active_page) {
				page_id = static_cast<std::int32_t>(active_page->ID);
			}

			EvmmDebug("EVENT START", fmt::format("Map {} | Event {} | Page={}", map_id, event_id, page_id));

			EvmmDebug("EVENT START",
					  fmt::format("Current Event | ID={} | Addr=0x{:08X}", event_id, CURRENT_EVENT_ID));

			EvmmDebug("EVENT START", fmt::format("Active Page | Value={} | Addr=0x{:08X}", page_id,
												 EventPageAddress(static_cast<std::uint32_t>(event_id))));

			EvmmDebug("EVENT START", fmt::format("StartedBy={} | DecisionAddr=0x{:08X}",
												 by_decision_key ? "DECISION KEY" : "AUTOMATIC/COLLISION",
												 CURRENT_EVENT_BY_DECISION));
			EvmmDebug("EVENT START",
					  fmt::format("Position | X={} | Y={} | XAddr=0x{:08X} | YAddr=0x{:08X}", event->GetX(),
								  event->GetY(),
								  EventAddress(static_cast<std::uint32_t>(event_id)) + EVENT_X_OFFSET,
								  EventAddress(static_cast<std::uint32_t>(event_id)) + EVENT_Y_OFFSET));
		} else {
			EvmmDebug("EVENT START", fmt::format("Map {} | Event {} \"Unknown Event\"", map_id, event_id));
		}
		DebugSectionEnd();
	}

	void NotifyEventPageChanged(std::int32_t map_id, std::int32_t event_id, std::int32_t old_page,
								std::int32_t new_page) {
		if (old_page == new_page) {
			return;
		}

		Game_Event* event = Game_Map::GetEvent(event_id);

		DebugSection("EVENT PAGE");
		if (event) {
			EvmmDebug("EVENT PAGE",
					  fmt::format("Map {} | Event {} | Base=0x{:08X}", event->GetMapId(), event->GetId(),
								  EventAddress(static_cast<std::uint32_t>(event_id))));

			EvmmDebug("EVENT PAGE",
					  fmt::format("Position | X={} | Y={} | XAddr=0x{:08X} | YAddr=0x{:08X}", event->GetX(),
								  event->GetY(),
								  EventAddress(static_cast<std::uint32_t>(event_id)) + EVENT_X_OFFSET,
								  EventAddress(static_cast<std::uint32_t>(event_id)) + EVENT_Y_OFFSET));
		} else {
			EvmmDebug("EVENT PAGE", fmt::format("Map {} | Event {}", map_id, event_id));
		}

		EvmmDebug("EVENT PAGE", fmt::format("Page | {} -> {} | Addr=0x{:08X}", old_page, new_page,
											EventPageAddress(static_cast<std::uint32_t>(event_id))));
		DebugSectionEnd();
	}

	void NotifyEventFinished(std::int32_t map_id, std::int32_t event_id, std::int32_t page_id,
							 bool by_decision_key) {
		// Skip event completion tracking during save restoration
		if (loading_save) {
			return;
		}

		last_finished_event_id = event_id;

		last_finished_event_map_id = map_id;

		last_finished_event_page = page_id;

		last_finished_event_by_decision = by_decision_key ? 1 : 0;

		++event_finish_counter;

		Game_Event* event = Game_Map::GetEvent(event_id);

		DebugSection("EVENT FINISH");

		EvmmDebug("EVENT FINISH", fmt::format("Map {} | Event {} | Page={}", map_id, event_id, page_id));

		EvmmDebug("EVENT FINISH", fmt::format("Last Finished Event | ID={} | Addr=0x{:08X}", event_id,
											  LAST_FINISHED_EVENT_ID));

		EvmmDebug("EVENT FINISH", fmt::format("Last Finished Map | ID={} | Addr=0x{:08X}", map_id,
											  LAST_FINISHED_EVENT_MAP_ID));

		EvmmDebug("EVENT FINISH", fmt::format("Last Finished Page | Value={} | Addr=0x{:08X}", page_id,
											  LAST_FINISHED_EVENT_PAGE));

		EvmmDebug("EVENT FINISH", fmt::format("StartedBy={} | Addr=0x{:08X}",
											  by_decision_key ? "DECISION KEY" : "AUTOMATIC/COLLISION",
											  LAST_FINISHED_EVENT_BY_DECISION));

		EvmmDebug("EVENT FINISH", fmt::format("Finish Counter | Value={} | Addr=0x{:08X}",
											  event_finish_counter, EVENT_FINISH_COUNTER));

		if (event) {
			EvmmDebug("EVENT FINISH",
					  fmt::format("Position | X={} | Y={} | XAddr=0x{:08X} | YAddr=0x{:08X}", event->GetX(),
								  event->GetY(),
								  EventAddress(static_cast<std::uint32_t>(event_id)) + EVENT_X_OFFSET,
								  EventAddress(static_cast<std::uint32_t>(event_id)) + EVENT_Y_OFFSET));
		}
		DebugSectionEnd();
	}

	void NotifyCommonEventChanged(std::int32_t old_common_event_id, std::int32_t new_common_event_id) {
		if (old_common_event_id == new_common_event_id) {
			return;
		}
		DebugSection("COMMON EVENT");
		EvmmDebug("COMMON EVENT",
				  fmt::format("Current Common Event | Addr=0x{:08X} | {} -> {}", CURRENT_COMMON_EVENT_ID,
							  old_common_event_id, new_common_event_id));
		DebugSectionEnd();
	}

	// ≪ Notifications: Battle, Enemies & Allied Actions ≫

	void NotifyBattleActiveChanged(bool old_value, bool new_value) {

		if (old_value == new_value) {
			return;
		}

		// Reset action tracking at battle start | keep it readable after battle
		if (!old_value && new_value) {
			last_action_type = BattleActionState::None;

			last_action_actor_id = 0;

			last_skill_id = 0;

			last_item_id = 0;

			action_counter = 0;

			defend_count = 0;
		}

		// Record a finish only for a tracked active troop
		if (old_value && !new_value) {
			if (active_battle_troop_id > 0) {
				last_battle_troop_id = active_battle_troop_id;

				// Increment last | result, turns and final troop must already be available
				++battle_finish_counter;

				DebugSection("BATTLE FINISH");

				EvmmDebug("BATTLE FINISH", fmt::format("Last Troop | Addr=0x{:08X} | ID={}",
													   LAST_BATTLE_TROOP_ID, last_battle_troop_id));

				if (last_battle_troop_id > 0) {
					const auto* troop_data =
						lcf::ReaderUtil::GetElement(lcf::Data::troops, last_battle_troop_id);

					if (troop_data) {
						EvmmDebug("BATTLE FINISH",
								  fmt::format("Troop {} \"{}\"", last_battle_troop_id, troop_data->name));
					}
				}

				EvmmDebug("BATTLE FINISH", fmt::format("Finish Counter | Addr=0x{:08X} | Value={}",
													   BATTLE_FINISH_COUNTER, battle_finish_counter));

				DebugSectionEnd();
			}

			// Clear the active troop after the finish
			active_battle_troop_id = 0;
		}

		DebugSection("BATTLE STATE");

		EvmmDebug("BATTLE STATE",
				  fmt::format("Battle Active | Addr=0x{:08X} | {} -> {}", BATTLE_ACTIVE,
							  old_value ? "ACTIVE" : "INACTIVE", new_value ? "ACTIVE" : "INACTIVE"));

		EvmmDebug("BATTLE STATE", fmt::format("Value | {} -> {}", old_value ? 1 : 0, new_value ? 1 : 0));

		DebugSectionEnd();
	}

	void NotifyCurrentTroopChanged(std::int32_t new_troop_id) {
		const std::int32_t old_troop_id = current_troop_id;

		if (old_troop_id == new_troop_id) {
			return;
		}

		current_troop_id = new_troop_id;

		if (new_troop_id > 0) {
			active_battle_troop_id = new_troop_id;
		}

		DebugSection("CURRENT TROOP");

		EvmmDebug("CURRENT TROOP", fmt::format("Troop ID | Addr=0x{:08X} | {} -> {}", CURRENT_TROOP_ID,
											   old_troop_id, new_troop_id));

		if (new_troop_id > 0) {
			const auto* troop_data = lcf::ReaderUtil::GetElement(lcf::Data::troops, new_troop_id);

			if (troop_data) {
				EvmmDebug("CURRENT TROOP", fmt::format("Troop {} \"{}\"", new_troop_id, troop_data->name));
			}
		} else {
			EvmmDebug("CURRENT TROOP", fmt::format("No active Troop"));
		}

		DebugSectionEnd();
	}

	void NotifyTroopEncountered(std::int32_t troop_id) {
		if (troop_id <= 0) {
			return;
		}

		const auto* troop_data = lcf::ReaderUtil::GetElement(lcf::Data::troops, troop_id);

		DebugSection("TROOP ENCOUNTER");

		if (troop_data) {
			EvmmDebug("TROOP ENCOUNTER", fmt::format("Troop {} \"{}\" | Addr=0x{:08X}", troop_id,
													 troop_data->name, CURRENT_TROOP_ID));
		} else {
			EvmmDebug("TROOP ENCOUNTER", fmt::format("Troop {} | Addr=0x{:08X}", troop_id, CURRENT_TROOP_ID));
		}

		EvmmDebug("TROOP ENCOUNTER", fmt::format("Encountered"));

		DebugSectionEnd();
	}

	void NotifyBattleTurns(std::uint32_t turns) {
		last_battle_turns = turns;

		DebugSection("BATTLE FINISH TURNS");

		EvmmDebug("BATTLE FINISH TURNS",
				  fmt::format("Turns | Addr=0x{:08X} | Final={}", LAST_BATTLE_TURNS, last_battle_turns));

		DebugSectionEnd();
	}

	void NotifyBattleResult(std::int32_t battle_result) {
		const BattleResultState new_result = BattleResultStateFromEasyRPG(battle_result);

		last_battle_result = new_result;

		DebugSection("BATTLE RESULT");

		const char* result_name = "UNKNOWN";

		switch (new_result) {
		case BattleResultState::None:
			result_name = "NONE";
			break;

		case BattleResultState::Victory:
			result_name = "VICTORY";
			break;

		case BattleResultState::Escape:
			result_name = "ESCAPE";
			break;

		case BattleResultState::Defeat:
			result_name = "DEFEAT";
			break;

		case BattleResultState::Abort:
			result_name = "ABORT";
			break;

		default:
			break;
		}

		EvmmDebug("BATTLE RESULT", fmt::format("Result | Addr=0x{:08X} | {} ({})", LAST_BATTLE_RESULT,
											   result_name, static_cast<std::uint32_t>(new_result)));

		DebugSectionEnd();
	}

	void NotifyEnemyCountChanged(std::int32_t old_count, std::int32_t new_count) {
		if (old_count == new_count) {
			return;
		}

		DebugSection("ENEMY COUNT");

		EvmmDebug("ENEMY COUNT",
				  fmt::format("Enemy Count | Addr=0x{:08X} | {} -> {}", ENEMY_COUNT, old_count, new_count));

		if (new_count > 0) {
			EvmmDebug("ENEMY COUNT", fmt::format("Battle Enemy Instances={}", new_count));
		} else {
			EvmmDebug("ENEMY COUNT", fmt::format("No active Enemy instances"));
		}

		DebugSectionEnd();
	}

	void NotifyEnemyHpChanged(std::uint32_t enemy_slot, std::int32_t old_hp, std::int32_t new_hp,
							  std::int32_t max_hp) {
		if (old_hp == new_hp) {
			return;
		}

		if (!Game_Battle::IsBattleRunning() || !Main_Data::game_enemyparty) {
			return;
		}

		Game_Enemy* enemy = Main_Data::game_enemyparty->GetEnemy(static_cast<int>(enemy_slot));

		if (!enemy) {
			return;
		}

		DebugSection("ENEMY HP");

		EvmmDebug("ENEMY HP", fmt::format("Enemy Slot {} | Enemy {} \"{}\"", enemy_slot, enemy->GetId(),
										  enemy->GetName()));

		EvmmDebug("ENEMY HP", fmt::format("HP | Addr=0x{:08X} | {} -> {} | Max={} | MaxAddr=0x{:08X}",
										  EnemyHpAddress(enemy_slot), old_hp, new_hp, max_hp,
										  EnemyMaxHpAddress(enemy_slot)));

		if (new_hp > old_hp) {
			EvmmDebug("ENEMY HP", fmt::format("Change | RECOVERY | Amount=+{}", new_hp - old_hp));
		} else {
			EvmmDebug("ENEMY HP", fmt::format("Change | LOSS | Amount=-{}", old_hp - new_hp));
		}

		DebugSectionEnd();
	}

	void NotifyEnemySpChanged(std::uint32_t enemy_slot, std::int32_t old_sp, std::int32_t new_sp,
							  std::int32_t max_sp) {
		if (old_sp == new_sp) {
			return;
		}

		if (!Game_Battle::IsBattleRunning() || !Main_Data::game_enemyparty) {
			return;
		}

		Game_Enemy* enemy = Main_Data::game_enemyparty->GetEnemy(static_cast<int>(enemy_slot));

		if (!enemy) {
			return;
		}

		DebugSection("ENEMY SP");

		EvmmDebug("ENEMY SP", fmt::format("Enemy Slot {} | Enemy {} \"{}\"", enemy_slot, enemy->GetId(),
										  enemy->GetName()));

		EvmmDebug("ENEMY SP", fmt::format("SP | Addr=0x{:08X} | {} -> {} | Max={} | MaxAddr=0x{:08X}",
										  EnemySpAddress(enemy_slot), old_sp, new_sp, max_sp,
										  EnemyMaxSpAddress(enemy_slot)));

		if (new_sp > old_sp) {
			EvmmDebug("ENEMY SP", fmt::format("Change | RECOVERY | Amount=+{}", new_sp - old_sp));
		} else {
			EvmmDebug("ENEMY SP", fmt::format("Change | LOSS | Amount=-{}", old_sp - new_sp));
		}

		DebugSectionEnd();
	}

	void NotifyEnemyAliveChanged(std::uint32_t enemy_slot, bool old_alive, bool new_alive) {
		if (old_alive == new_alive) {
			return;
		}

		if (!Game_Battle::IsBattleRunning() || !Main_Data::game_enemyparty) {
			return;
		}

		Game_Enemy* enemy = Main_Data::game_enemyparty->GetEnemy(static_cast<int>(enemy_slot));

		if (!enemy) {
			return;
		}

		DebugSection("ENEMY ALIVE");

		EvmmDebug("ENEMY ALIVE", fmt::format("Enemy Slot {} | Enemy {} \"{}\"", enemy_slot, enemy->GetId(),
											 enemy->GetName()));

		EvmmDebug("ENEMY ALIVE",
				  fmt::format("Alive | Addr=0x{:08X} | {} -> {}", EnemyAliveAddress(enemy_slot),
							  old_alive ? 1 : 0, new_alive ? 1 : 0));

		EvmmDebug("ENEMY ALIVE", fmt::format("State | {} -> {}", old_alive ? "ALIVE" : "DEAD",
											 new_alive ? "ALIVE" : "DEAD"));

		DebugSectionEnd();
	}

	void NotifyBattleActionType(std::uint32_t actor_id, std::int32_t action_type, std::int32_t action_id,
								std::int32_t used_item_id) {
		const BattleActionState new_action =
			BattleActionStateFromEasyRPG(action_type, action_id, used_item_id);

		if (new_action == BattleActionState::Unknown) {
			return;
		}

		// Count actions when they actually start
		++action_counter;

		if (new_action == BattleActionState::Defend) {
			++defend_count;
		}

		last_action_type = new_action;

		last_action_actor_id = actor_id;

		// Update the last skill only for a skill action
		if (new_action == BattleActionState::Skill) {
			last_skill_id = static_cast<std::uint32_t>(action_id);
		}

		// Update the last item only when an item was used
		if (new_action == BattleActionState::Item && used_item_id > 0) {
			last_item_id = static_cast<std::uint32_t>(used_item_id);
		}

		const auto* actor_data = lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));

		DebugSection("BATTLE ACTION");

		if (actor_data) {
			EvmmDebug("BATTLE ACTION", fmt::format("Actor | ID={} \"{}\" | Addr=0x{:08X}", actor_id,
												   actor_data->name, LAST_ACTION_ACTOR_ID));
		} else {
			EvmmDebug("BATTLE ACTION",
					  fmt::format("Actor | ID={} | Addr=0x{:08X}", actor_id, LAST_ACTION_ACTOR_ID));
		}

		EvmmDebug("BATTLE ACTION",
				  fmt::format("Action | Addr=0x{:08X} | {} ({})", LAST_ACTION_TYPE,
							  BattleActionStateName(new_action), static_cast<std::uint32_t>(new_action)));

		// Show the stored skill, even after another action
		if (last_skill_id > 0) {
			const auto* skill_data =
				lcf::ReaderUtil::GetElement(lcf::Data::skills, static_cast<int>(last_skill_id));

			if (skill_data) {
				EvmmDebug("BATTLE ACTION", fmt::format("Skill | Addr=0x{:08X} | Used | ID={} \"{}\"",
													   LAST_SKILL_ID, last_skill_id, skill_data->name));
			} else {
				EvmmDebug("BATTLE ACTION",
						  fmt::format("Skill | Addr=0x{:08X} | Used | ID={}", LAST_SKILL_ID, last_skill_id));
			}
		} else {
			EvmmDebug("BATTLE ACTION", fmt::format("Skill | Addr=0x{:08X} | None was used", LAST_SKILL_ID));
		}

		// Show the stored item, even after another action
		if (last_item_id > 0) {
			const auto* item_data =
				lcf::ReaderUtil::GetElement(lcf::Data::items, static_cast<int>(last_item_id));

			if (item_data) {
				EvmmDebug("BATTLE ACTION", fmt::format("Item | Addr=0x{:08X} | Used | ID={} \"{}\"",
													   LAST_ITEM_ID, last_item_id, item_data->name));
			} else {
				EvmmDebug("BATTLE ACTION",
						  fmt::format("Item | Addr=0x{:08X} | Used | ID={}", LAST_ITEM_ID, last_item_id));
			}
		} else {
			EvmmDebug("BATTLE ACTION", fmt::format("Item | Addr=0x{:08X} | None was used", LAST_ITEM_ID));
		}

		EvmmDebug("BATTLE ACTION",
				  fmt::format("Action Counter | Addr=0x{:08X} | Value={}", ACTION_COUNTER, action_counter));

		EvmmDebug("BATTLE ACTION",
				  fmt::format("Defend Count | Addr=0x{:08X} | Value={}", DEFEND_COUNT, defend_count));

		DebugSectionEnd();
	}

	// ≪ Debug Checks: Map, Party & Actors ≫

	void DebugTestMapId() {
		std::uint8_t bytes[4] = {0xFF, 0xFF, 0xFF, 0xFF};
		const std::uint32_t bytes_read = Read(CURRENT_MAP_ID, bytes, 4);
		if (bytes_read != 4) {
			EvmmDebug("MAP", fmt::format("RA Memory Test: Current Map ID could not be read."));

			return;
		}
		const std::uint32_t raw_value =
			static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
			(static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);
		const std::int32_t map_id = static_cast<std::int32_t>(raw_value);
		const auto* map = lcf::ReaderUtil::GetElement(lcf::Data::treemap.maps, map_id);
		if (map) {
			DebugSection("MAP");
			EvmmDebug(
				"MAP",
				fmt::format(
					"RA Memory Test: Map {} \"{}\" | Addr=0x{:08X} | Value={} (0x{:08X}) | Bytes=[{:02X} {:02X} {:02X} {:02X}]",
					map_id, map->name, CURRENT_MAP_ID, map_id, raw_value, bytes[0], bytes[1], bytes[2],
					bytes[3]));
			DebugSectionEnd();
			return;
		}
		EvmmDebug(
			"MAP",
			fmt::format(
				"RA Memory Test: Map {} \"Unknown Map\" | Addr=0x{:08X} | Value={} (0x{:08X}) | Bytes=[{:02X} {:02X} {:02X} {:02X}]",
				map_id, CURRENT_MAP_ID, map_id, raw_value, bytes[0], bytes[1], bytes[2], bytes[3]));
	}

	void DebugTestGold() {
		std::uint8_t bytes[4] = {0xFF, 0xFF, 0xFF, 0xFF};

		const std::uint32_t bytes_read = Read(GOLD, bytes, 4);

		if (bytes_read != 4) {
			EvmmDebug("GOLD TEST", fmt::format("RA Memory Test: Gold could not be read."));

			return;
		}

		const std::uint32_t raw_value =
			static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
			(static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);

		const std::int32_t gold = static_cast<std::int32_t>(raw_value);

		DebugSection("GOLD TEST");

		EvmmDebug("GOLD TEST", fmt::format("Gold | Addr=0x{:08X} | Value={} | [{:02X} {:02X} {:02X} {:02X}]",
										   GOLD, gold, bytes[0], bytes[1], bytes[2], bytes[3]));

		DebugSectionEnd();
	}

	void DebugPlaytime(const char* source) {
		if (!Main_Data::game_system) {
			return;
		}

		const std::int32_t frames = static_cast<std::int32_t>(Main_Data::game_system->GetFrameCounter());

		const std::int32_t total_seconds = frames / 60;

		const std::int32_t hours = total_seconds / 3600;

		const std::int32_t minutes = (total_seconds % 3600) / 60;

		const std::int32_t seconds = total_seconds % 60;

		DebugSection("PLAYTIME");

		EvmmDebug("PLAYTIME",
				  fmt::format("Source={} | Time={:02}:{:02}:{:02}", source, hours, minutes, seconds));

		EvmmDebug("PLAYTIME", fmt::format("Frames | Value={} | Addr=0x{:08X}", frames, PLAYTIME_FRAMES));

		EvmmDebug("PLAYTIME",
				  fmt::format("Seconds | Value={} | Addr=0x{:08X}", total_seconds, PLAYTIME_SECONDS));

		DebugSectionEnd();
	}

	void DebugTestPartyVitals() {
		if (!Main_Data::game_party) {
			EvmmDebug("PARTY VITALS", fmt::format("RA Memory Test: Party is not available."));

			return;
		}

		const auto& party = Main_Data::game_party->GetSaveData().party;

		DebugSection("PARTY VITALS");

		EvmmDebug("PARTY VITALS", fmt::format("Party Size={}", party.size()));

		if (party.empty()) {
			EvmmDebug("PARTY VITALS", fmt::format("No party members."));

			DebugSectionEnd();
			return;
		}

		// Read signed 32-bit values through the EVMM to check the exposed bytes
		auto read_int32 = [](std::uint32_t address, std::int32_t& value) -> bool {
			std::uint8_t bytes[4] = {0, 0, 0, 0};

			const std::uint32_t bytes_read = Read(address, bytes, 4);

			if (bytes_read != 4) {
				return false;
			}

			const std::uint32_t raw_value =
				static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
				(static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);

			value = static_cast<std::int32_t>(raw_value);

			return true;
		};

		for (std::uint32_t slot = 0; slot < party.size(); ++slot) {
			const std::uint32_t actor_id = static_cast<std::uint32_t>(party[slot]);

			const auto* actor_data =
				lcf::ReaderUtil::GetElement(lcf::Data::actors, static_cast<int>(actor_id));

			const std::uint32_t level_address = ActorLevelAddress(actor_id);

			const std::uint32_t exp_address = ActorExpAddress(actor_id);

			const std::uint32_t hp_address = ActorHpAddress(actor_id);

			const std::uint32_t max_hp_address = ActorMaxHpAddress(actor_id);

			const std::uint32_t sp_address = ActorSpAddress(actor_id);

			const std::uint32_t max_sp_address = ActorMaxSpAddress(actor_id);

			std::int32_t level = 0;
			std::int32_t exp = 0;
			std::int32_t hp = 0;
			std::int32_t max_hp = 0;
			std::int32_t sp = 0;
			std::int32_t max_sp = 0;

			const bool level_ok = read_int32(level_address, level);

			const bool exp_ok = read_int32(exp_address, exp);

			const bool hp_ok = read_int32(hp_address, hp);

			const bool max_hp_ok = read_int32(max_hp_address, max_hp);

			const bool sp_ok = read_int32(sp_address, sp);

			const bool max_sp_ok = read_int32(max_sp_address, max_sp);

			if (!level_ok || !exp_ok || !hp_ok || !max_hp_ok || !sp_ok || !max_sp_ok) {
				EvmmDebug("PARTY VITALS",
						  fmt::format("Slot {} | Actor {} | EVMM read failed.", slot, actor_id));

				continue;
			}

			if (actor_data) {
				EvmmDebug("PARTY VITALS",
						  fmt::format("Slot {} | Actor {} \"{}\"", slot, actor_id, actor_data->name));
			} else {
				EvmmDebug("PARTY VITALS", fmt::format("Slot {} | Actor {}", slot, actor_id));
			}

			EvmmDebug("PARTY VITALS", fmt::format("Level | Addr=0x{:08X} | {}", level_address, level));

			EvmmDebug("PARTY VITALS", fmt::format("EXP   | Addr=0x{:08X} | {}", exp_address, exp));

			EvmmDebug("PARTY VITALS", fmt::format("HP    | Addr=0x{:08X} | {}/{} | MaxAddr=0x{:08X}",
												  hp_address, hp, max_hp, max_hp_address));

			EvmmDebug("PARTY VITALS", fmt::format("SP    | Addr=0x{:08X} | {}/{} | MaxAddr=0x{:08X}",
												  sp_address, sp, max_sp, max_sp_address));
		}
		DebugSectionEnd();
	}

	void DebugTestAllActorSkills() {
		DebugSection("ALL ACTOR SKILLS DEBUG");

		EvmmDebug("ALL ACTOR SKILLS DEBUG", fmt::format("Actors={}", lcf::Data::actors.size()));

		for (const auto& actor_data : lcf::Data::actors) {
			const std::uint32_t actor_id = static_cast<std::uint32_t>(actor_data.ID);

			if (actor_id == 0 || actor_id > ACTOR_SKILL_MAX_ID) {
				continue;
			}

			const std::uint32_t actor_base = ActorAddress(actor_id);

			const std::uint32_t actor_skill_base = ActorSkillBaseAddress(actor_id);

			EvmmDebug("ALL ACTOR SKILLS DEBUG",
					  fmt::format("Actor {} \"{}\" | ActorBase=0x{:08X} | SkillBase=0x{:08X}", actor_id,
								  actor_data.name, actor_base, actor_skill_base));

			// Use the database learning schedule, including skills above the actor's current level
			if (actor_data.skills.empty()) {
				EvmmDebug("ALL ACTOR SKILLS DEBUG", fmt::format("This character doesn't learn any skills"));
				EvmmDebug("ALL ACTOR SKILLS DEBUG", fmt::format(""));
				continue;
			}

			for (const lcf::rpg::Learning& learning : actor_data.skills) {
				if (learning.skill_id <= 0 ||
					learning.skill_id > static_cast<std::int32_t>(ACTOR_SKILL_MAX_ID)) {
					continue;
				}

				const std::uint32_t skill_id = static_cast<std::uint32_t>(learning.skill_id);

				const auto* skill_data =
					lcf::ReaderUtil::GetElement(lcf::Data::skills, static_cast<int>(skill_id));

				if (!skill_data) {
					EvmmDebug("ALL ACTOR SKILLS DEBUG",
							  fmt::format("Level {} | Skill {} | Invalid Skill", learning.level, skill_id));

					continue;
				}

				const std::uint32_t address = ActorSkillAddress(actor_id, skill_id);

				std::uint8_t current_value = 0;

				const std::uint32_t bytes_read = Read(address, &current_value, 1);

				if (bytes_read != 1) {
					EvmmDebug("ALL ACTOR SKILLS DEBUG",
							  fmt::format("Level {} | Skill {} \"{}\" | Addr=0x{:08X} | EVMM read failed",
										  learning.level, skill_id, skill_data->name, address));

					continue;
				}

				EvmmDebug("ALL ACTOR SKILLS DEBUG",
						  fmt::format("Level {} | Skill {} \"{}\" | Addr=0x{:08X} | Learned={}",
									  learning.level, skill_id, skill_data->name, address, current_value));
			}
			EvmmDebug("ALL ACTOR SKILLS DEBUG", fmt::format(""));
		}

		DebugSectionEnd();
	}

	// ≪ Debug Checks: Battle & Enemies ≫

	void DebugTestBattleActive() {
		std::uint8_t bytes[4] = {0, 0, 0, 0};

		const std::uint32_t bytes_read = Read(BATTLE_ACTIVE, bytes, 4);

		DebugSection("BATTLE ACTIVE");

		if (bytes_read != 4) {
			EvmmDebug("BATTLE ACTIVE",
					  fmt::format("Battle Active | Addr=0x{:08X} | EVMM read failed", BATTLE_ACTIVE));

			DebugSectionEnd();
			return;
		}

		const std::uint32_t value =
			static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
			(static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);

		EvmmDebug("BATTLE ACTIVE", fmt::format("Battle Active | Addr=0x{:08X} | Value={} | State={}",
											   BATTLE_ACTIVE, value, value != 0 ? "ACTIVE" : "INACTIVE"));

		EvmmDebug("BATTLE ACTIVE", fmt::format("Bytes | [{:02X} {:02X} {:02X} {:02X}]", bytes[0], bytes[1],
											   bytes[2], bytes[3]));

		DebugSectionEnd();
	}

	void DebugTestCurrentTroopId() {
		std::uint8_t bytes[4] = {0, 0, 0, 0};

		const std::uint32_t bytes_read = Read(CURRENT_TROOP_ID, bytes, 4);

		DebugSection("CURRENT TROOP TEST");

		if (bytes_read != 4) {
			EvmmDebug("CURRENT TROOP TEST",
					  fmt::format("Current Troop | Addr=0x{:08X} | EVMM read failed", CURRENT_TROOP_ID));

			DebugSectionEnd();
			return;
		}

		const std::uint32_t raw_value =
			static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
			(static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);

		const std::int32_t troop_id = static_cast<std::int32_t>(raw_value);

		EvmmDebug("CURRENT TROOP TEST",
				  fmt::format("Current Troop | Addr=0x{:08X} | ID={} | [{:02X} {:02X} {:02X} {:02X}]",
							  CURRENT_TROOP_ID, troop_id, bytes[0], bytes[1], bytes[2], bytes[3]));

		DebugSectionEnd();
	}

	void DebugTestBattleTurn() {
		std::uint8_t bytes[4] = {0, 0, 0, 0};

		const std::uint32_t bytes_read = Read(BATTLE_TURN, bytes, 4);

		DebugSection("BATTLE TURN");

		if (bytes_read != 4) {
			EvmmDebug("BATTLE TURN",
					  fmt::format("Battle Turn | Addr=0x{:08X} | EVMM read failed", BATTLE_TURN));

			DebugSectionEnd();
			return;
		}

		const std::uint32_t battle_turn =
			static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
			(static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);

		EvmmDebug("BATTLE TURN",
				  fmt::format("Battle Turn | Addr=0x{:08X} | Value={} | [{:02X} {:02X} {:02X} {:02X}]",
							  BATTLE_TURN, battle_turn, bytes[0], bytes[1], bytes[2], bytes[3]));

		DebugSectionEnd();
	}

	void DebugCheckBattleTurn() {
		if (!Game_Battle::IsBattleRunning()) {
			last_debug_battle_turn = -1;
			return;
		}

		const std::int32_t current_turn = static_cast<std::int32_t>(Game_Battle::GetTurn());

		if (current_turn == last_debug_battle_turn) {
			return;
		}

		const std::int32_t old_turn = last_debug_battle_turn;

		last_debug_battle_turn = current_turn;

		DebugSection("BATTLE TURN");

		if (old_turn < 0) {
			EvmmDebug("BATTLE TURN",
					  fmt::format("Battle Turn | Addr=0x{:08X} | Initial={}", BATTLE_TURN, current_turn));
		} else {
			EvmmDebug("BATTLE TURN", fmt::format("Battle Turn | Addr=0x{:08X} | {} -> {}", BATTLE_TURN,
												 old_turn, current_turn));
		}

		DebugSectionEnd();
	}

	void DebugTestEnemyCount() {
		std::uint8_t bytes[4] = {0, 0, 0, 0};

		const std::uint32_t bytes_read = Read(ENEMY_COUNT, bytes, 4);

		DebugSection("ENEMY COUNT TEST");

		if (bytes_read != 4) {
			EvmmDebug("ENEMY COUNT TEST",
					  fmt::format("Enemy Count | Addr=0x{:08X} | EVMM read failed", ENEMY_COUNT));

			DebugSectionEnd();
			return;
		}

		const std::uint32_t enemy_count =
			static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
			(static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);

		EvmmDebug("ENEMY COUNT TEST",
				  fmt::format("Enemy Count | Addr=0x{:08X} | Value={} | [{:02X} {:02X} {:02X} {:02X}]",
							  ENEMY_COUNT, enemy_count, bytes[0], bytes[1], bytes[2], bytes[3]));

		DebugSectionEnd();
	}

	void DebugTestEnemyIds() {
		DebugSection("ENEMY IDS TEST");

		if (!Game_Battle::IsBattleRunning() || !Main_Data::game_enemyparty) {
			EvmmDebug("ENEMY IDS TEST", fmt::format("No active battle."));

			DebugSectionEnd();
			return;
		}

		const std::int32_t enemy_count =
			static_cast<std::int32_t>(Main_Data::game_enemyparty->GetBattlerCount());

		EvmmDebug("ENEMY IDS TEST", fmt::format("Enemy Count={} | Addr=0x{:08X}", enemy_count, ENEMY_COUNT));

		EvmmDebug("ENEMY IDS TEST", fmt::format(""));

		for (std::int32_t slot = 0; slot < enemy_count; ++slot) {
			const std::uint32_t enemy_base = EnemyAddress(static_cast<std::uint32_t>(slot));

			const std::uint32_t enemy_id_address = EnemyIdAddress(static_cast<std::uint32_t>(slot));

			std::uint8_t bytes[4] = {0, 0, 0, 0};

			const std::uint32_t bytes_read = Read(enemy_id_address, bytes, 4);

			if (bytes_read != 4) {
				EvmmDebug(
					"ENEMY IDS TEST",
					fmt::format("Enemy Slot {} | EnemyBase=0x{:08X} | IDAddr=0x{:08X} | EVMM read failed",
								slot, enemy_base, enemy_id_address));

				continue;
			}

			const std::uint32_t raw_value =
				static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
				(static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);

			const std::int32_t enemy_id = static_cast<std::int32_t>(raw_value);

			const auto* enemy_data = lcf::ReaderUtil::GetElement(lcf::Data::enemies, enemy_id);

			if (enemy_data) {
				EvmmDebug(
					"ENEMY IDS TEST",
					fmt::format("Enemy Slot {} | EnemyBase=0x{:08X} | IDAddr=0x{:08X} | Enemy {} \"{}\"",
								slot, enemy_base, enemy_id_address, enemy_id, enemy_data->name));
			} else {
				EvmmDebug("ENEMY IDS TEST",
						  fmt::format("Enemy Slot {} | EnemyBase=0x{:08X} | IDAddr=0x{:08X} | Enemy ID={}",
									  slot, enemy_base, enemy_id_address, enemy_id));
			}
		}

		EvmmDebug("ENEMY IDS TEST", fmt::format(""));

		DebugSectionEnd();
	}

	void DebugTestEnemyHp() {
		DebugSection("ENEMY HP TEST");

		if (!Game_Battle::IsBattleRunning() || !Main_Data::game_enemyparty) {
			EvmmDebug("ENEMY HP TEST", fmt::format("No active battle."));

			DebugSectionEnd();
			return;
		}

		const std::int32_t enemy_count =
			static_cast<std::int32_t>(Main_Data::game_enemyparty->GetBattlerCount());

		auto read_int32 = [](std::uint32_t address, std::int32_t& value) -> bool {
			std::uint8_t bytes[4] = {0, 0, 0, 0};

			const std::uint32_t bytes_read = Read(address, bytes, 4);

			if (bytes_read != 4) {
				return false;
			}

			const std::uint32_t raw_value =
				static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
				(static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);

			value = static_cast<std::int32_t>(raw_value);

			return true;
		};

		for (std::int32_t slot = 0; slot < enemy_count; ++slot) {
			const std::uint32_t hp_address = EnemyHpAddress(static_cast<std::uint32_t>(slot));

			const std::uint32_t max_hp_address = EnemyMaxHpAddress(static_cast<std::uint32_t>(slot));

			std::int32_t hp = 0;
			std::int32_t max_hp = 0;

			const bool hp_ok = read_int32(hp_address, hp);

			const bool max_hp_ok = read_int32(max_hp_address, max_hp);

			if (!hp_ok || !max_hp_ok) {
				EvmmDebug("ENEMY HP TEST", fmt::format("Enemy Slot {} | EVMM read failed", slot));

				continue;
			}

			Game_Enemy* enemy = Main_Data::game_enemyparty->GetEnemy(slot);

			if (enemy) {
				EvmmDebug(
					"ENEMY HP TEST",
					fmt::format(
						"Enemy Slot {} | Enemy {} \"{}\" | HP={}/{} | HPAddr=0x{:08X} | MaxHPAddr=0x{:08X}",
						slot, enemy->GetId(), enemy->GetName(), hp, max_hp, hp_address, max_hp_address));
			}
		}

		DebugSectionEnd();
	}

} // namespace RetroAchievementsMemory
