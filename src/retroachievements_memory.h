#ifndef EP_RETROACHIEVEMENTS_MEMORY_H
#define EP_RETROACHIEVEMENTS_MEMORY_H

#include <cstdint>
#include <vector>

// ≪ Section Index ≫
// EVMM v1
// Switches, Variables & Inventory
// Map & Player State
// Party
// Foreground Events
// Playtime & Scene
// Actors
// Save Loading
// Gameplay Change Flags
// Current Map Events
// Active Battle
// Last Finished Battle
// Allied Battle Actions
// Enemies
// Actor Skills
// Address Helpers: Switches, Variables, Inventory & Party
// Address Helpers: Actors & Skills
// Address Helpers: Map Events & Enemies
// Memory Access
// Save Protection & Tracking Resets
// Notifications: Switches, Variables & Items
// Notifications: Map, Player, Gold & Scene
// Notifications: Party & Actors
// Notifications: Map & Common Events
// Notifications: Battle, Enemies & Allied Actions
// Debug Checks

namespace RetroAchievementsMemory {

	// ≪ EVMM v1 ≫
	// Multi-byte fields = little-endian | addresses & enum values

	// ≪ Switches, Variables & Inventory ≫
	// Switches: 1 byte (0 = off, 1 = on) | variables & item counts: signed 32-bit
	// Address helpers use RPG Maker IDs

	constexpr std::uint32_t SWITCH_BASE = 0x00000000;
	constexpr std::uint32_t VARIABLE_BASE = 0x00100000;
	constexpr std::uint32_t ITEM_BASE = 0x00200000;

	// ≪ Map & Player State ≫
	// Gold = restored from saves | steps = successful moves on current map (reset on map change)
	// Direction: 0 up, 1 right, 2 down, 3 left | 4 up-right, 5 down-right, 6 down-left, 7 up-left

	constexpr std::uint32_t STATE_BASE = 0x00300000;
	constexpr std::uint32_t CURRENT_MAP_ID = STATE_BASE + 0x00;
	constexpr std::uint32_t PLAYER_X = STATE_BASE + 0x04;
	constexpr std::uint32_t PLAYER_Y = STATE_BASE + 0x08;
	constexpr std::uint32_t GOLD = STATE_BASE + 0x0C;
	constexpr std::uint32_t STEPS = STATE_BASE + 0x10;
	constexpr std::uint32_t PLAYER_DIRECTION = STATE_BASE + 0x14;

	// ≪ Party ≫
	// Party slots hold actor IDs | slot 0 = leader | slots 1–3 = remaining members

	constexpr std::uint32_t PARTY_SIZE = STATE_BASE + 0x18;
	constexpr std::uint32_t PARTY_LEADER_ACTOR_ID = STATE_BASE + 0x1C;
	constexpr std::uint32_t PARTY_SLOT_BASE = STATE_BASE + 0x20;
	constexpr std::uint32_t PARTY_SLOT_COUNT = 4;
	constexpr std::uint32_t PARTY_SLOT_STRIDE = 4;

	// ≪ Foreground Events ≫
	// Current map/common event ID: 0 = none | decision flag: started by player interaction
	// Finish counter change = newly completed map event

	constexpr std::uint32_t CURRENT_EVENT_ID = STATE_BASE + 0x30;
	constexpr std::uint32_t CURRENT_EVENT_BY_DECISION = STATE_BASE + 0x34;
	constexpr std::uint32_t LAST_FINISHED_EVENT_ID = STATE_BASE + 0x38;
	constexpr std::uint32_t LAST_FINISHED_EVENT_MAP_ID = STATE_BASE + 0x3C;
	constexpr std::uint32_t LAST_FINISHED_EVENT_PAGE = STATE_BASE + 0x40;
	constexpr std::uint32_t LAST_FINISHED_EVENT_BY_DECISION = STATE_BASE + 0x44;
	constexpr std::uint32_t EVENT_FINISH_COUNTER = STATE_BASE + 0x48;
	constexpr std::uint32_t CURRENT_COMMON_EVENT_ID = STATE_BASE + 0x4C;

	// ≪ Playtime & Scene ≫
	// Frames = restored from saves | seconds = derived from frames
	// SceneState = stable EVMM IDs independent of EasyRPG scene numbering

	constexpr std::uint32_t PLAYTIME_FRAMES = STATE_BASE + 0x64;
	constexpr std::uint32_t PLAYTIME_SECONDS = STATE_BASE + 0x68;
	constexpr std::uint32_t CURRENT_SCENE = STATE_BASE + 0x6C;

	enum class SceneState : std::uint32_t {
		Null = 0,
		Title = 1,
		Map = 2,
		Menu = 3,
		Item = 4,
		Skill = 5,
		Equip = 6,
		ActorTarget = 7,
		Save = 8,
		Load = 9,
		End = 10,
		Battle = 11,
		Shop = 12,
		Name = 13,
		GameOver = 14,
		Debug = 15,
		Teleport = 16,
		Unknown = 255
	};

	// ≪ Actors ≫
	// ID = 0x100-byte block (0 = unused)
	// Stats & equipment IDs: signed 32-bit (0 = empty equipment slot | shield includes off-hand)

	constexpr std::uint32_t ACTOR_BASE = 0x00400000;
	constexpr std::uint32_t ACTOR_STRIDE = 0x100;
	constexpr std::uint32_t ACTOR_ID_OFFSET = 0x00;
	constexpr std::uint32_t ACTOR_PARTY_POSITION_OFFSET = 0x04;
	constexpr std::uint32_t ACTOR_IN_PARTY_OFFSET = 0x08;
	constexpr std::uint32_t ACTOR_LEVEL_OFFSET = 0x0C;
	constexpr std::uint32_t ACTOR_EXP_OFFSET = 0x10;
	constexpr std::uint32_t ACTOR_HP_OFFSET = 0x14;
	constexpr std::uint32_t ACTOR_MAX_HP_OFFSET = 0x18;
	constexpr std::uint32_t ACTOR_SP_OFFSET = 0x1C;
	constexpr std::uint32_t ACTOR_MAX_SP_OFFSET = 0x20;
	constexpr std::uint32_t ACTOR_WEAPON_OFFSET = 0x24;
	constexpr std::uint32_t ACTOR_SHIELD_OFFSET = 0x28;
	constexpr std::uint32_t ACTOR_BODY_OFFSET = 0x2C;
	constexpr std::uint32_t ACTOR_HEAD_OFFSET = 0x30;
	constexpr std::uint32_t ACTOR_ACCESSORY_OFFSET = 0x34;

	// ≪ Save Loading ≫
	// LOAD_STATE: 1 byte (0 = normal, 1 = loading)
	// LOAD_COUNTER: 4 bytes (0 on new game | +1 per valid save loaded)

	constexpr std::uint32_t DERIVED_BASE = 0x00500000;
	constexpr std::uint32_t LOAD_STATE = DERIVED_BASE + 0x0000;
	constexpr std::uint32_t LOAD_COUNTER = DERIVED_BASE + 0x0004;

	// ≪ Gameplay Change Flags ≫
	// Address = region base + ID | 1 byte per ID
	// Value 1 = named change occurred during gameplay since last save load

	constexpr std::uint32_t SWITCH_ON_SINCE_LOAD_BASE = DERIVED_BASE + 0x10000;
	constexpr std::uint32_t SWITCH_OFF_SINCE_LOAD_BASE = DERIVED_BASE + 0x20000;
	constexpr std::uint32_t VARIABLE_CHANGED_SINCE_LOAD_BASE = DERIVED_BASE + 0x30000;
	constexpr std::uint32_t VARIABLE_INCREASED_SINCE_LOAD_BASE = DERIVED_BASE + 0x40000;
	constexpr std::uint32_t VARIABLE_DECREASED_SINCE_LOAD_BASE = DERIVED_BASE + 0x50000;
	constexpr std::uint32_t ITEM_CHANGED_SINCE_LOAD_BASE = DERIVED_BASE + 0x60000;
	constexpr std::uint32_t ITEM_INCREASED_SINCE_LOAD_BASE = DERIVED_BASE + 0x70000;
	constexpr std::uint32_t ITEM_DECREASED_SINCE_LOAD_BASE = DERIVED_BASE + 0x80000;
	constexpr std::uint32_t TRACKED_ID_MAX = 0xFFFF;

	// ≪ Current Map Events ≫
	// Map-local event ID = 0x100-byte block

	constexpr std::uint32_t EVENT_BASE = 0x00600000;
	constexpr std::uint32_t EVENT_STRIDE = 0x100;
	constexpr std::uint32_t EVENT_ID_OFFSET = 0x00;
	constexpr std::uint32_t EVENT_EXISTS_OFFSET = 0x04;
	constexpr std::uint32_t EVENT_X_OFFSET = 0x08;
	constexpr std::uint32_t EVENT_Y_OFFSET = 0x0C;
	constexpr std::uint32_t EVENT_DIRECTION_OFFSET = 0x10;
	constexpr std::uint32_t EVENT_ACTIVE_PAGE_OFFSET = 0x14;
	constexpr std::uint32_t EVENT_ACTIVE_OFFSET = 0x18;
	constexpr std::uint32_t EVENT_TRIGGER_OFFSET = 0x1C;
	constexpr std::uint32_t EVENT_WAITING_EXECUTION_OFFSET = 0x20;
	constexpr std::uint32_t EVENT_BY_DECISION_OFFSET = 0x24;

	// ≪ Active Battle ≫
	// Active flag: 1 = in battle | enemy count includes defeated enemies
	// Global turn counter resets at battle start

	constexpr std::uint32_t BATTLE_BASE = 0x00700000;
	constexpr std::uint32_t BATTLE_ACTIVE = BATTLE_BASE + 0x00;
	constexpr std::uint32_t CURRENT_TROOP_ID = BATTLE_BASE + 0x04;
	constexpr std::uint32_t ENEMY_COUNT = BATTLE_BASE + 0x08;
	constexpr std::uint32_t BATTLE_TURN = BATTLE_BASE + 0x0C;

	// ≪ Last Finished Battle ≫
	// Finish counter: +1 per completed battle | troop ID, result & turn count persist after battle
	// Result values = BattleResultState

	constexpr std::uint32_t LAST_BATTLE_TROOP_ID = BATTLE_BASE + 0x10;
	constexpr std::uint32_t LAST_BATTLE_RESULT = BATTLE_BASE + 0x14;
	constexpr std::uint32_t LAST_BATTLE_TURNS = BATTLE_BASE + 0x18;
	constexpr std::uint32_t BATTLE_FINISH_COUNTER = BATTLE_BASE + 0x1C;

	enum class BattleResultState : std::uint32_t {
		None = 0,
		Victory = 1,
		Escape = 2,
		Defeat = 3,
		Abort = 4,
		Unknown = 255
	};

	// ≪ Allied Battle Actions ≫
	// Counter: +1 when an allied attack, skill, item or defend action starts
	// Skill/item ID: 0 until used | action data persists until next battle

	constexpr std::uint32_t LAST_ACTION_TYPE = BATTLE_BASE + 0x20;
	constexpr std::uint32_t LAST_ACTION_ACTOR_ID = BATTLE_BASE + 0x24;
	constexpr std::uint32_t LAST_SKILL_ID = BATTLE_BASE + 0x28;
	constexpr std::uint32_t LAST_ITEM_ID = BATTLE_BASE + 0x2C;
	constexpr std::uint32_t ACTION_COUNTER = BATTLE_BASE + 0x30;
	constexpr std::uint32_t DEFEND_COUNT = BATTLE_BASE + 0x34;

	enum class BattleActionState : std::uint32_t {
		None = 0,
		Attack = 1,
		Skill = 2,
		Item = 3,
		Defend = 4,
		Unknown = 255
	};

	// ≪ Enemies ≫
	// Troop order = zero-based slot | 0x100 bytes per slot

	constexpr std::uint32_t ENEMY_BASE = BATTLE_BASE + 0x100;
	constexpr std::uint32_t ENEMY_STRIDE = 0x100;
	constexpr std::uint32_t ENEMY_ID_OFFSET = 0x00;
	constexpr std::uint32_t ENEMY_HP_OFFSET = 0x04;
	constexpr std::uint32_t ENEMY_MAX_HP_OFFSET = 0x08;
	constexpr std::uint32_t ENEMY_SP_OFFSET = 0x0C;
	constexpr std::uint32_t ENEMY_MAX_SP_OFFSET = 0x10;
	constexpr std::uint32_t ENEMY_ALIVE_OFFSET = 0x14;

	// ≪ Actor Skills ≫
	// Actor range: 0x10000 bytes | 1 byte per skill (0 = unlearned, 1 = learned)
	// Actor ID 0 & skill ID 0: unused

	constexpr std::uint32_t ACTOR_SKILL_BASE = 0x00800000;
	constexpr std::uint32_t ACTOR_SKILL_STRIDE = 0x10000;
	constexpr std::uint32_t ACTOR_SKILL_MAX_ID = 0x7FFF;
	constexpr std::uint32_t ACTOR_SKILL_REGION_END =
		ACTOR_SKILL_BASE + (ACTOR_SKILL_MAX_ID * ACTOR_SKILL_STRIDE) + ACTOR_SKILL_MAX_ID;

	// ≪ Address Helpers: Switches, Variables, Inventory & Party ≫

	constexpr std::uint32_t SwitchAddress(std::uint32_t switch_id) {
		return SWITCH_BASE + switch_id;
	}

	constexpr std::uint32_t VariableAddress(std::uint32_t variable_id) {
		return VARIABLE_BASE + (variable_id * 4);
	}

	constexpr std::uint32_t ItemAddress(std::uint32_t item_id) {
		return ITEM_BASE + (item_id * 4);
	}

	constexpr std::uint32_t PartySlotAddress(std::uint32_t slot) {
		return PARTY_SLOT_BASE + (slot * PARTY_SLOT_STRIDE);
	}

	// ≪ Address Helpers: Actors & Skills ≫

	constexpr std::uint32_t ActorAddress(std::uint32_t actor_id) {
		return ACTOR_BASE + (actor_id * ACTOR_STRIDE);
	}

	constexpr std::uint32_t ActorPartyPositionAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_PARTY_POSITION_OFFSET;
	}

	constexpr std::uint32_t ActorInPartyAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_IN_PARTY_OFFSET;
	}

	constexpr std::uint32_t ActorLevelAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_LEVEL_OFFSET;
	}

	constexpr std::uint32_t ActorExpAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_EXP_OFFSET;
	}

	constexpr std::uint32_t ActorHpAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_HP_OFFSET;
	}

	constexpr std::uint32_t ActorMaxHpAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_MAX_HP_OFFSET;
	}

	constexpr std::uint32_t ActorSpAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_SP_OFFSET;
	}

	constexpr std::uint32_t ActorMaxSpAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_MAX_SP_OFFSET;
	}

	constexpr std::uint32_t ActorWeaponAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_WEAPON_OFFSET;
	}

	constexpr std::uint32_t ActorShieldAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_SHIELD_OFFSET;
	}

	constexpr std::uint32_t ActorBodyAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_BODY_OFFSET;
	}

	constexpr std::uint32_t ActorHeadAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_HEAD_OFFSET;
	}

	constexpr std::uint32_t ActorAccessoryAddress(std::uint32_t actor_id) {
		return ActorAddress(actor_id) + ACTOR_ACCESSORY_OFFSET;
	}

	constexpr std::uint32_t ActorSkillBaseAddress(std::uint32_t actor_id) {
		return ACTOR_SKILL_BASE + (actor_id * ACTOR_SKILL_STRIDE);
	}

	constexpr std::uint32_t ActorSkillAddress(std::uint32_t actor_id, std::uint32_t skill_id) {
		return ActorSkillBaseAddress(actor_id) + skill_id;
	}

	// ≪ Address Helpers: Map Events & Enemies ≫

	constexpr std::uint32_t EventAddress(std::uint32_t event_id) {
		return EVENT_BASE + (event_id * EVENT_STRIDE);
	}

	constexpr std::uint32_t EventXAddress(std::uint32_t event_id) {
		return EventAddress(event_id) + EVENT_X_OFFSET;
	}

	constexpr std::uint32_t EventYAddress(std::uint32_t event_id) {
		return EventAddress(event_id) + EVENT_Y_OFFSET;
	}

	constexpr std::uint32_t EventPageAddress(std::uint32_t event_id) {
		return EventAddress(event_id) + EVENT_ACTIVE_PAGE_OFFSET;
	}

	constexpr std::uint32_t EnemyAddress(std::uint32_t enemy_slot) {
		return ENEMY_BASE + (enemy_slot * ENEMY_STRIDE);
	}

	constexpr std::uint32_t EnemyIdAddress(std::uint32_t enemy_slot) {
		return EnemyAddress(enemy_slot) + ENEMY_ID_OFFSET;
	}

	constexpr std::uint32_t EnemyHpAddress(std::uint32_t enemy_slot) {
		return EnemyAddress(enemy_slot) + ENEMY_HP_OFFSET;
	}

	constexpr std::uint32_t EnemyMaxHpAddress(std::uint32_t enemy_slot) {
		return EnemyAddress(enemy_slot) + ENEMY_MAX_HP_OFFSET;
	}

	constexpr std::uint32_t EnemySpAddress(std::uint32_t enemy_slot) {
		return EnemyAddress(enemy_slot) + ENEMY_SP_OFFSET;
	}

	constexpr std::uint32_t EnemyMaxSpAddress(std::uint32_t enemy_slot) {
		return EnemyAddress(enemy_slot) + ENEMY_MAX_SP_OFFSET;
	}

	constexpr std::uint32_t EnemyAliveAddress(std::uint32_t enemy_slot) {
		return EnemyAddress(enemy_slot) + ENEMY_ALIVE_OFFSET;
	}

	// ≪ Memory Access ≫
	// Read: copy EVMM bytes into caller buffer | return bytes read

	std::uint32_t Read(std::uint32_t address, std::uint8_t* buffer, std::uint32_t num_bytes);

	// ≪ Save Protection & Tracking Resets ≫
	// BeginSaveLoad / EndSaveLoad: bracket save restore | skip gameplay change tracking during restore

	void BeginSaveLoad();
	void EndSaveLoad();
	bool IsLoadingSave();
	void ResetRuntimeTracking();
	void ResetRunTracking();

	// ≪ Notifications: Switches, Variables & Items ≫

	void NotifySwitchChanged(std::uint32_t switch_id, bool old_value, bool new_value);
	void NotifyVariableChanged(
		std::uint32_t variable_id,
		std::int32_t old_value,
		std::int32_t new_value
	);
	void NotifyItemChanged(std::uint32_t item_id, std::int32_t old_count, std::int32_t new_count);

	// ≪ Notifications: Map, Player, Gold & Scene ≫

	void NotifyMapChanged(std::int32_t old_map_id, std::int32_t new_map_id);
	void NotifyPlayerPositionChanged(
		std::int32_t old_x,
		std::int32_t old_y,
		std::int32_t new_x,
		std::int32_t new_y
	);
	void NotifyPlayerDirectionChanged(std::int32_t old_direction, std::int32_t new_direction);
	void NotifyPlayerStep();
	void NotifyGoldChanged(std::int32_t old_gold, std::int32_t new_gold);
	void NotifySceneChanged(std::int32_t old_scene_type, std::int32_t new_scene_type);

	// ≪ Notifications: Party & Actors ≫

	void NotifyPartyLeaderChanged(std::int32_t old_actor_id, std::int32_t new_actor_id);
	void NotifyPartyChanged(
		const std::vector<std::int16_t>& old_party,
		const std::vector<std::int16_t>& new_party
	);
	void NotifyActorLevelChanged(
		std::uint32_t actor_id,
		std::int32_t old_level,
		std::int32_t new_level
	);
	void NotifyActorExpChanged(std::uint32_t actor_id, std::int32_t old_exp, std::int32_t new_exp);
	void NotifyActorHpChanged(
		std::uint32_t actor_id,
		std::int32_t old_hp,
		std::int32_t new_hp,
		std::int32_t max_hp
	);
	void NotifyActorMaxHpChanged(
		std::uint32_t actor_id,
		std::int32_t old_max_hp,
		std::int32_t new_max_hp,
		std::int32_t current_hp
	);
	void NotifyActorSpChanged(
		std::uint32_t actor_id,
		std::int32_t old_sp,
		std::int32_t new_sp,
		std::int32_t max_sp
	);
	void NotifyActorMaxSpChanged(
		std::uint32_t actor_id,
		std::int32_t old_max_sp,
		std::int32_t new_max_sp,
		std::int32_t current_sp
	);
	void NotifyActorEquipmentChanged(
		std::uint32_t actor_id,
		std::int32_t equip_type,
		std::int32_t old_item_id,
		std::int32_t new_item_id
	);
	void NotifyActorSkillChanged(
		std::uint32_t actor_id,
		std::uint32_t skill_id,
		bool old_value,
		bool new_value
	);

	// ≪ Notifications: Map & Common Events ≫

	void NotifyEventStarted(std::int32_t map_id, std::int32_t event_id, bool by_decision_key);
	void NotifyEventPageChanged(
		std::int32_t map_id,
		std::int32_t event_id,
		std::int32_t old_page,
		std::int32_t new_page
	);
	void NotifyEventFinished(
		std::int32_t map_id,
		std::int32_t event_id,
		std::int32_t page_id,
		bool by_decision_key
	);
	void NotifyCommonEventChanged(std::int32_t old_common_event_id, std::int32_t new_common_event_id);

	// ≪ Notifications: Battle, Enemies & Allied Actions ≫

	void NotifyBattleActiveChanged(bool old_value, bool new_value);
	void NotifyCurrentTroopChanged(std::int32_t new_troop_id);
	void NotifyTroopEncountered(std::int32_t troop_id);
	void NotifyBattleTurns(std::uint32_t turns);
	void NotifyBattleResult(std::int32_t battle_result);
	void NotifyEnemyCountChanged(std::int32_t old_count, std::int32_t new_count);
	void NotifyEnemyHpChanged(
		std::uint32_t enemy_slot,
		std::int32_t old_hp,
		std::int32_t new_hp,
		std::int32_t max_hp
	);
	void NotifyEnemySpChanged(
		std::uint32_t enemy_slot,
		std::int32_t old_sp,
		std::int32_t new_sp,
		std::int32_t max_sp
	);
	void NotifyEnemyAliveChanged(std::uint32_t enemy_slot, bool old_alive, bool new_alive);
	void NotifyBattleActionType(
		std::uint32_t actor_id,
		std::int32_t action_type,
		std::int32_t action_id,
		std::int32_t used_item_id
	);

	// ≪ Debug Checks ≫

	void DebugTestSwitch(std::uint32_t switch_id);
	void DebugTestSwitchProtection(std::uint32_t switch_id);
	void DebugTestVariable(std::uint32_t variable_id);
	void DebugTestItem(std::uint32_t item_id);
	void DebugTestMapId();
	void DebugPlaytime(const char* source);
	void DebugTestPartyVitals();
	void DebugTestAllActorSkills();
	void DebugEvent(std::uint32_t event_id);
	void DebugTestBattleActive();
	void DebugTestCurrentTroopId();
	void DebugTestBattleTurn();
	void DebugCheckBattleTurn();
	void DebugTestEnemyCount();
	void DebugTestEnemyIds();
	void DebugTestEnemyHp();

} // namespace RetroAchievementsMemory

#endif
