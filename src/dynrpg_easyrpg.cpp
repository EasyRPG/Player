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

// Headers
#include <map>

#include "dynrpg_easyrpg.h"
#include "main_data.h"
#include "game_variables.h"
#include "game_event.h"
#include "game_interpreter.h"
#include "utils.h"
#include "version.h"

static bool EasyOput(dyn_arg_list args) {
	auto func = "output";
	bool okay = false;
	std::string mode;
	std::tie(mode, std::ignore) = DynRpg::ParseArgs<std::string, std::string>(func, args, &okay);
	if (!okay)
		return true;
	mode = Utils::LowerCase(mode);

	auto msg = DynRpg::ParseVarArg(func, args, 1, okay);

	if (mode == "debug") {
		Output::DebugStr(msg);
	} else if (mode == "info") {
		Output::InfoStr(msg);
	} else if (mode == "warning") {
		Output::WarningStr(msg);
	} else if (mode == "error") {
		Output::ErrorStr(msg);
	}

	return true;
}

bool DynRpg::EasyRpgPlugin::EasyCall(dyn_arg_list args, bool& do_yield, Game_Interpreter* interpreter) {
	auto func_name = std::get<0>(DynRpg::ParseArgs<std::string>("call", args));

	if (func_name.empty()) {
		// empty function name
		Output::Warning("call: Empty RPGSS function name");

		return true;
	}

	for (auto& plugin: instance.plugins) {
		if (plugin->Invoke(func_name, args.subspan(1), do_yield, interpreter)) {
			return true;
		}
	}

	return false;
}

static bool EasyAdd(dyn_arg_list args) {
	auto func = "easyrpg_add";
	bool okay = false;

	int target_var;
	int val;
	std::tie(target_var, val) = DynRpg::ParseArgs<int, int>(func, args, &okay);
	if (!okay)
		return true;

	for (size_t i = 2; i < args.size(); ++i) {
		val += std::get<0>(DynRpg::ParseArgs<int>(func, args.subspan(i), &okay));
		if (!okay)
			return true;
	}

	Main_Data::game_variables->Set(target_var, val);

	return true;
}

static Game_Vehicle::Type ParseWaterVehicleType(std::string_view str, bool& valid) {
	std::string lower = Utils::LowerCase(str);
	if (lower == "boat" || lower == "skiff") {
		valid = true;
		return Game_Vehicle::Boat;
	}
	if (lower == "ship") {
		valid = true;
		return Game_Vehicle::Ship;
	}
	if (lower == "auto" || lower == "any" || lower == "water") {
		valid = true;
		return Game_Vehicle::None;
	}
	valid = false;
	return Game_Vehicle::None;
}

bool DynRpg::EasyRpgPlugin::Invoke(std::string_view func, dyn_arg_list args, bool& do_yield, Game_Interpreter* interpreter) {
	if (func == "call") {
		return EasyCall(args, do_yield, interpreter);
	} else if (func == "easyrpg_output") {
		return EasyOput(args);
	} else if (func == "easyrpg_add") {
		return EasyAdd(args);
	} else if (func == "easyrpg_event_ascend" || func == "easyrpg_event_descend" ||
			func == "easyrpg_event_fly" || func == "easyrpg_event_land") {
		bool okay = false;
		int char_id = Game_Character::CharThisEvent;

		if (args.empty()) {
			okay = true;
		} else {
			std::tie(char_id) = DynRpg::ParseArgs<int>(func, args, &okay);
		}
		if (!okay || !interpreter) {
			return true;
		}

		if (char_id == 0) {
			char_id = Game_Character::CharThisEvent;
		}

		Game_Character* target = interpreter->GetCharacter(char_id, func);
		if (target && target->GetType() == Game_Character::Event) {
			auto* ev = static_cast<Game_Event*>(target);
			if (!ev->IsAirshipEvent()) {
				Output::Warning("{}: Event {} does not have [Airship] in its name", func, ev->GetId());
				return true;
			}
			if (func == "easyrpg_event_ascend") {
				ev->StartAscent();
			} else if (func == "easyrpg_event_descend") {
				ev->StartDescent();
			} else if (func == "easyrpg_event_fly") {
				ev->SetCustomFlying(true);
			} else {
				if (ev->CanLand()) {
					ev->SetCustomFlying(false);
				} else {
					Output::Debug("Cannot land event {}: Tile is not landable.", ev->GetId());
				}
			}
		}
		return true;
	} else if (func == "easyrpg_player_vehicle_mode") {
		auto func_name = "easyrpg_player_vehicle_mode";
		bool okay = false;
		std::string mode_str;
		std::tie(mode_str) = DynRpg::ParseArgs<std::string>(func_name, args, &okay);
		if (!okay) return true;

		std::string lower_mode = Utils::LowerCase(mode_str);
		if (lower_mode == "boat" || lower_mode == "skiff") {
			Main_Data::game_player->SetVehicleCollisionOverride(Game_Vehicle::Boat);
		} else if (lower_mode == "ship") {
			Main_Data::game_player->SetVehicleCollisionOverride(Game_Vehicle::Ship);
		} else if (lower_mode == "airship") {
			Main_Data::game_player->SetVehicleCollisionOverride(Game_Vehicle::Airship);
		} else {
			// "none", "walk", "off", etc.
			Main_Data::game_player->SetVehicleCollisionOverride(Game_Vehicle::None);
		}
		return true;
	} else if (func == "easyrpg_player_fly") {
		Main_Data::game_player->SetCustomFlying(true);
		return true;
	} else if (func == "easyrpg_player_land") {
		// Only allow landing if the current tile allows airship landing
		if (Game_Map::CanLandAirship(Main_Data::game_player->GetX(), Main_Data::game_player->GetY())) {
			Main_Data::game_player->SetCustomFlying(false);
		} else {
			Output::Debug("Cannot land player: Tile is not landable.");
		}
		return true;
	} else if (func == "easyrpg_event_vehicle") {
		bool okay = false;
		int char_id = Game_Character::CharThisEvent;
		std::string type_str;

		if (args.size() == 1) {
			std::tie(type_str) = DynRpg::ParseArgs<std::string>(func, args, &okay);
		} else if (args.size() >= 2) {
			std::tie(char_id, type_str) = DynRpg::ParseArgs<int, std::string>(func, args, &okay);
		}

		if (!okay || !interpreter) {
			return true;
		}

		if (char_id == 0) {
			char_id = Game_Character::CharThisEvent;
		}

		Game_Character* target = interpreter->GetCharacter(char_id, func);
		if (target && target->GetType() == Game_Character::Event) {
			auto* ev = static_cast<Game_Event*>(target);
			std::string lower_type = Utils::LowerCase(type_str);

			if (lower_type == "boat") {
				ev->SetVehicleType(Game_Vehicle::Boat);
			} else if (lower_type == "ship") {
				ev->SetVehicleType(Game_Vehicle::Ship);
			} else if (lower_type == "airship") {
				ev->SetVehicleType(Game_Vehicle::Airship);
			} else if (lower_type == "walk" || lower_type == "none") {
				ev->SetVehicleType(Game_Vehicle::None);
			} else if (lower_type == "default" || lower_type == "reset") {
				ev->ResetVehicleType();
			} else {
				Output::Warning("{}: Unknown vehicle type '{}'. Valid types: boat, ship, airship, walk, default", func, type_str);
			}
		}
		return true;
	} else if (func == "easyrpg_event_boat" || func == "easyrpg_event_ship" ||
			 func == "easyrpg_event_airship" || func == "easyrpg_event_walk") {
		bool okay = false;
		int char_id = Game_Character::CharThisEvent;

		if (args.empty()) {
			okay = true;
		} else {
			std::tie(char_id) = DynRpg::ParseArgs<int>(func, args, &okay);
		}

		if (!okay || !interpreter) {
			return true;
		}

		if (char_id == 0) {
			char_id = Game_Character::CharThisEvent;
		}

		Game_Character* target = interpreter->GetCharacter(char_id, func);
		if (target && target->GetType() == Game_Character::Event) {
			auto* ev = static_cast<Game_Event*>(target);
			if (func == "easyrpg_event_boat") {
				ev->SetVehicleType(Game_Vehicle::Boat);
			} else if (func == "easyrpg_event_ship") {
				ev->SetVehicleType(Game_Vehicle::Ship);
			} else if (func == "easyrpg_event_airship") {
				ev->SetVehicleType(Game_Vehicle::Airship);
			} else {
				ev->SetVehicleType(Game_Vehicle::None);
			}
		}
		return true;
	} else if (func == "easyrpg_player_ascend") {
		Main_Data::game_player->StartCustomAscent();
		return true;
	}
	else if (func == "easyrpg_player_descend") {
		Main_Data::game_player->StartCustomDescent();
		return true;
	} else if (func == "easyrpg_player_descend_water" || func == "easyrpg_player_land_water") {
		Game_Vehicle::Type water_type = Game_Vehicle::None;
		if (!args.empty()) {
			bool okay = false;
			std::string mode_str;
			std::tie(mode_str) = DynRpg::ParseArgs<std::string>(func, args, &okay);
			if (!okay) {
				return true;
			}
			bool valid = false;
			water_type = ParseWaterVehicleType(mode_str, valid);
			if (!valid) {
				Output::Warning("{}: Unknown water mode '{}'. Valid modes: boat, ship, auto", func, mode_str);
				return true;
			}
		}

		if (func == "easyrpg_player_descend_water") {
			Main_Data::game_player->StartCustomDescentToWater(water_type);
		} else {
			auto landed_mode = Game_Map::CanLandInWater(
				Main_Data::game_player->GetX(),
				Main_Data::game_player->GetY(),
				water_type);
			if (landed_mode != Game_Vehicle::None) {
				Main_Data::game_player->LandInWater(landed_mode);
			} else {
				Output::Debug("Cannot land player in water: Tile is not valid water.");
			}
		}
		return true;
	} else if (func == "easyrpg_event_descend_water" || func == "easyrpg_event_land_water") {
		bool okay = false;
		int char_id = Game_Character::CharThisEvent;
		Game_Vehicle::Type water_type = Game_Vehicle::None;

		if (args.empty()) {
			okay = true;
		} else if (args.size() == 1) {
			std::string arg_str;
			std::tie(arg_str) = DynRpg::ParseArgs<std::string>(func, args, &okay);
			if (okay) {
				bool valid_mode = false;
				water_type = ParseWaterVehicleType(arg_str, valid_mode);
				if (!valid_mode) {
					std::tie(char_id) = DynRpg::ParseArgs<int>(func, args, &okay);
				}
			}
		} else {
			std::string mode_str;
			std::tie(char_id, mode_str) = DynRpg::ParseArgs<int, std::string>(func, args, &okay);
			if (okay) {
				bool valid_mode = false;
				water_type = ParseWaterVehicleType(mode_str, valid_mode);
				if (!valid_mode) {
					Output::Warning("{}: Unknown water mode '{}'. Valid modes: boat, ship, auto", func, mode_str);
					return true;
				}
			}
		}

		if (!okay || !interpreter) {
			return true;
		}

		if (char_id == 0) {
			char_id = Game_Character::CharThisEvent;
		}

		Game_Character* target = interpreter->GetCharacter(char_id, func);
		if (target && target->GetType() == Game_Character::Event) {
			auto* ev = static_cast<Game_Event*>(target);
			if (!ev->IsAirshipEvent()) {
				Output::Warning("{}: Event {} does not have [Airship] in its name", func, ev->GetId());
				return true;
			}
			if (func == "easyrpg_event_descend_water") {
				ev->StartDescentToWater(water_type);
			} else {
				auto landed_mode = ev->CanLandInWater(water_type);
				if (landed_mode != Game_Vehicle::None) {
					ev->LandInWater(landed_mode);
				} else {
					Output::Debug("Cannot land event {} in water: Tile is not valid water.", ev->GetId());
				}
			}
		}
		return true;
	}
	return false;
}

void DynRpg::EasyRpgPlugin::Load(const std::vector<uint8_t>& buffer) {
	if (buffer.size() < 4) {
		Output::Warning("EasyRpgPlugin: Bad savegame data");
	} else {
		uint32_t ver;
		memcpy(&ver, buffer.data(), 4);
		Utils::SwapByteOrder(ver);
		Output::Debug("DynRpg Savegame version {}", ver);
	}
}

std::vector<uint8_t> DynRpg::EasyRpgPlugin::Save() {
	std::vector<uint8_t> save_data;
	save_data.resize(4);

	uint32_t version = PLAYER_SAVEGAME_VERSION;
	Utils::SwapByteOrder(version);
	memcpy(&save_data[0], reinterpret_cast<char*>(&version), 4);

	return save_data;
}
