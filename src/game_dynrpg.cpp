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
#include "game_dynrpg.h"
#include "filefinder.h"
#include "game_actors.h"
#include "game_interpreter.h"
#include "game_interpreter_shared.h"
#include "game_map.h"
#include "game_strings.h"
#include "game_switches.h"
#include "game_variables.h"
#include "main_data.h"
#include "options.h"
#include "output.h"
#include "player.h"
#include "rect.h"

#include <cstring>
#include <fstream>
#include <lcf/inireader.h>
#include <lcf/rpg/saveeventexecframe.h>

#include "dynrpg_easyrpg.h"
#include "dynrpg_dataaccess.h"
#include "dynrpg_textplugin.h"
#include "dynrpg_particle_v1.h"
#include "dynrpg_particle_v2.h"
#include "dynrpg_params.h"


enum DynRpg_ParseMode {
	ParseMode_Function,
	ParseMode_WaitForComma,
	ParseMode_WaitForArg,
	ParseMode_String,
	ParseMode_Token
};

// Var arg referenced by $n
std::string DynRpg::ParseVarArg(std::string_view func_name, dyn_arg_list args, int index, bool& parse_okay) {
	parse_okay = true;
	if (index >= static_cast<int>(args.size())) {
		parse_okay = false;
		Output::Warning("{}: Vararg {} out of range", func_name, index);
		return {};
	}

	std::string::iterator text_index, end;
	std::string text = args[index];
	text_index = text.begin();
	end = text.end();

	std::stringstream msg;

	for (; text_index != end; ++text_index) {
		char chr = *text_index;

		// Test for "" -> append "
		// otherwise end of string
		if (chr == '$' && std::distance(text_index, end) > 1) {
			char n = *std::next(text_index, 1);

			if (n == '$') {
				// $$ = $
				msg << n;
				++text_index;
			} else if (n >= '1' && n <= '9') {
				int i = (int)(n - '0');

				if (i + index < static_cast<int>(args.size())) {
					msg << args[i + index];
				}
				else {
					// $-ref out of range
					parse_okay = false;
					Output::Warning("{}: Vararg $-ref {} out of range", func_name, i);
					return {};
				}

				++text_index;
			} else {
				msg << chr;
			}
		} else {
			msg << chr;
		}
	}

	return msg.str();
}


static std::string ParseToken(std::string token, std::string_view function_name) {
	std::string::iterator text_index, end;
	text_index = token.begin();
	end = token.end();

	char chr = *text_index;

	bool first = true;

	bool number_encountered = false;

	std::stringstream var_part;
	std::stringstream number_part;

	for (;;) {
		// This loop checks if the token is to be substituted
		// If a token is (regex) [NT]?V+[0-9]+ it is resolved to a var or an actor
		// T is an EasyRPG extension: It will return a Maniac Patch String Var
		if (text_index != end) {
			chr = *text_index;
		}

		if (text_index == end) {
			// Variable reference
			std::string tmp = number_part.str();
			int number = atoi(tmp.c_str());
			tmp = var_part.str();
			if (tmp.empty()) {
				return token;
			}

			// Convert backwards (var_part is stored uppercase)
			for (std::string::reverse_iterator it = tmp.rbegin(); it != tmp.rend(); ++it) {
				if (*it == 'N') {
					if (!Main_Data::game_actors->ActorExists(number)) {
						Output::Warning("{}: Invalid actor id {} in {}", function_name, number, token);
						return {};
					}

					// N (Actor Name) is last
					return ToString(Main_Data::game_actors->GetActor(number)->GetName());
				} else if (*it == 'T' && Player::IsPatchManiac()) {
					// T (String Var) is last
					return ToString(Main_Data::game_strings->Get(number));
				} else {
					// Variable
					number = Main_Data::game_variables->Get(number);
				}
			}

			number_part.str("");
			number_part << number;
			return number_part.str();
		} else if (number_encountered || (chr >= '0' && chr <= '9')) {
			number_encountered = true;
			number_part << chr;
		} else if (chr == 'N' || chr == 'n') {
			// DynRPG tokens are case-insensitive ("v12" == "V12")
			if (!first) {
				break;
			}
			var_part << 'N';
		} else if (chr == 'V' || chr == 'v') {
			var_part << 'V';
		} else if ((chr == 'T' || chr == 't') && Player::IsPatchManiac()) {
			if (!first) {
				break;
			}
			var_part << 'T';
		} else {
			break;
		}

		++text_index;
		first = false;
	}

	// Normal token
	Utils::LowerCaseInPlace(token);
	return token;
}

namespace {
	/**
	 * Must be active while plugin code runs (RAII).
	 *
	 * Switches and variables set by a plugin then refresh the event pages and
	 * don't trigger OnSetVariable (DynRPG doesn't do this either).
	 *
	 * RPG_RT refreshes later: When the next event command sets a switch or variable.
	 */
	class PluginCall {
	public:
		PluginCall() {
			if (Main_Data::game_switches) {
				switch_hook = Main_Data::game_switches->SetWriteHook([](int id) {
					Game_Map::SetNeedRefreshForSwitchChange(id);
				});
			}
			if (Main_Data::game_variables) {
				variable_hook = Main_Data::game_variables->SetWriteHook([](int id, Game_Variables::Var_t) {
					Game_Map::SetNeedRefreshForVarChange(id);
					return true;
				});
			}
		}

		~PluginCall() {
			if (Main_Data::game_switches) {
				Main_Data::game_switches->SetWriteHook(switch_hook);
			}
			if (Main_Data::game_variables) {
				Main_Data::game_variables->SetWriteHook(variable_hook);
			}
		}

		PluginCall(const PluginCall&) = delete;
		PluginCall& operator=(const PluginCall&) = delete;

	private:
		Game_Switches::WriteHook switch_hook = nullptr;
		Game_Variables::WriteHook variable_hook = nullptr;
	};
}

void Game_DynRpg::InitPlugins() {
	if (plugins_loaded) {
		return;
	}

	if (Player::IsPatchDynRpg() || Player::HasEasyRpgExtensions()) {
		plugins.emplace_back(new DynRpg::EasyRpgPlugin(*this));
	}

	if (Player::IsPatchDynRpg()) {
		// true: plugins called by comments, on unless DynRPG.ini turns them off
		AddPlugin<DynRpg::TextPlugin>(true);
		AddPlugin<DynRpg::ParticleV1>(true);
		AddPlugin<DynRpg::ParticleV2>(true);
		AddPlugin<DynRpg::ParamsPlugin>(true);
		AddPlugin<DynRpg::DataAccessPlugin>(true);
	}

	plugins_loaded = true;
}

Game_DynRpg::Game_DynRpg() {
	if (Player::IsPatchDynRpg() && Main_Data::game_variables) {
		Main_Data::game_variables->SetWriteHook([](int id, Game_Variables::Var_t value) {
			return !Main_Data::game_dynrpg || Main_Data::game_dynrpg->OnSetVariable(id, value);
		});
	}
}

void Game_DynRpg::OnNewGame() {
	if (!Player::IsPatchDynRpg()) {
		return;
	}
	InitPlugins();
	PluginCall call;
	for (auto& plugin : plugins) {
		plugin->OnNewGame();
	}
}

bool Game_DynRpg::HasPlugin(std::string_view name, bool by_comment) {
	auto fs = FileFinder::Game();
	if (!fs) {
		return by_comment;
	}

	if (auto is = fs.OpenFile("DynRPG.ini")) {
		lcf::INIReader ini(is);
		if (ini.HasSection(name)) {
			return ini.GetBoolean(name, "Enabled", true);
		}
	}

	// As RPG_RT, which loads the DLLs of DynPlugins
	return by_comment || !fs.FindFile("DynPlugins", ToString(name) + ".dll").empty();
}

bool Game_DynRpg::OnSetVariable(int id, int value) {
	InitPlugins();
	PluginCall call;
	for (auto& plugin : plugins) {
		if (!plugin->OnSetVariable(id, value)) {
			return false;
		}
	}
	return true;
}

int Game_DynRpg::GetBattleSpeed() {
	InitPlugins();
	PluginCall call;
	for (auto& plugin : plugins) {
		if (auto speed = plugin->GetBattleSpeed()) {
			return *speed;
		}
	}
	return 100;
}

void Game_DynRpg::OnFrame(Scene::SceneType scene) {
	if (!Player::IsPatchDynRpg() || !Main_Data::game_variables) {
		return;
	}
	InitPlugins();
	PluginCall call;
	for (auto& plugin : plugins) {
		plugin->OnFrame(scene);
	}
}

void Game_DynRpg::OnSystemBackgroundDrawn(Scene::SceneType scene, Bitmap& dst) {
	if (plugins.empty()) {
		return;
	}
	Rect rect;
	switch (scene) {
		case Scene::Menu:
		case Scene::Item:
		case Scene::Skill:
		case Scene::Equip:
		case Scene::ActorTarget:
		case Scene::Status:
		case Scene::Order:
		case Scene::End:
		case Scene::Shop:
		case Scene::Name:
			rect = Rect(Player::menu_offset_x, Player::menu_offset_y, MENU_WIDTH, MENU_HEIGHT);
			break;
		case Scene::Save:
		case Scene::Load:
			// DynRPG: "In the save/load menu, there is only the small part at the top drawn"
			rect = Rect(Player::menu_offset_x, Player::menu_offset_y, MENU_WIDTH, 32);
			break;
		default:
			return;
	}
	for (auto& plugin : plugins) {
		plugin->OnSystemBackgroundDrawn(dst, rect);
	}
}

lcf::rpg::SaveEventExecFrame& Game_DynRpg::GetFrame(Game_Interpreter& interpreter) {
	return interpreter.GetFrame();
}

int Game_DynRpg::GetEventId(Game_Interpreter& interpreter) {
	const auto& frame = GetFrame(interpreter);
	if (frame.event_id > 0) {
		return frame.event_id;
	}
	using EventType = Game_Interpreter_Shared::EventType;
	if ((frame.maniac_event_info >> 4) == static_cast<int>(EventType::CommonEvent)) {
		return -frame.maniac_event_id;
	}
	return 0;
}

std::string DynRpg::ParseCommand(std::string command, std::vector<std::string>& args) {
	if (command.empty()) {
		// Not a DynRPG function (empty comment)
		return {};
	}

	std::string::iterator text_index, end;
	text_index = command.begin();
	end = command.end();

	char chr = *text_index;

	if (chr != '@') {
		// Not a DynRPG function, normal comment
		return {};
	}

	DynRpg_ParseMode mode = ParseMode_Function;
	std::string function_name;
	std::string tmp;
	std::stringstream token;

	++text_index;

	// Parameters can be of type Token, Number or String
	// Strings are in "", a "-literal is represented by ""
	// Number is a valid float number
	// Tokens are Strings without "" and with Whitespace stripped o_O

	// All arguments are passed as string to the DynRpg functions and are
	// converted to int or float on demand.

	for (;;) {
		if (text_index != end) {
			chr = *text_index;
		}

		if (text_index == end) {
			switch (mode) {
				case ParseMode_Function:
					// End of function token
					function_name = Utils::LowerCase(token.str());
					if (function_name.empty()) {
						// empty function name
						Output::Warning("Empty DynRPG function name");
						return {};
					}
					break;
				case ParseMode_WaitForComma:
					// no-op
					break;
				case ParseMode_WaitForArg:
					if (!args.empty()) {
						// Found , but no token -> empty arg
						args.emplace_back("");
					}
					break;
				case ParseMode_String:
					// Unterminated literal, handled like a terminated literal
					args.emplace_back(token.str());
					break;
				case ParseMode_Token:
					tmp = ParseToken(token.str(), function_name);
					args.emplace_back(tmp);
					break;
			}

			break;
		} else if (chr == ' ') {
			switch (mode) {
				case ParseMode_Function:
					// End of function token
					function_name = Utils::LowerCase(token.str());
					if (function_name.empty()) {
						// empty function name
						Output::Warning("Empty DynRPG function name");
						return {};
					}
					token.str("");

					mode = ParseMode_WaitForArg;
					break;
				case ParseMode_WaitForComma:
				case ParseMode_WaitForArg:
					// no-op
					break;
				case ParseMode_String:
					token << chr;
					break;
				case ParseMode_Token:
					// Skip whitespace
					break;
			}
		} else if (chr == ',') {
			switch (mode) {
				case ParseMode_Function:
					// End of function token
					function_name = Utils::LowerCase(token.str());
					if (function_name.empty()) {
						// empty function name
						Output::Warning("Empty DynRPG function name");
						return {};
					}
					token.str("");
					// Empty arg
					args.emplace_back("");
					mode = ParseMode_WaitForArg;
					break;
				case ParseMode_WaitForComma:
					mode = ParseMode_WaitForArg;
					break;
				case ParseMode_WaitForArg:
					// Empty arg
					args.emplace_back("");
					break;
				case ParseMode_String:
					token << chr;
					break;
				case ParseMode_Token:
					tmp = ParseToken(token.str(), function_name);
					args.emplace_back(tmp);
					// already on a comma
					mode = ParseMode_WaitForArg;
					token.str("");
					break;
			}
		} else if ((chr == '\r' || chr == '\n') && mode != ParseMode_Function) {
			// DynRPG skips the line breaks between comment lines, even in strings
		} else {
			// Anything else that isn't special purpose
			switch (mode) {
				case ParseMode_Function:
					token << chr;
					break;
				case ParseMode_WaitForComma:
					Output::Warning("{}: Expected \",\", got token", function_name);
					return {};
				case ParseMode_WaitForArg:
					if (chr == '"') {
						mode = ParseMode_String;
						// begin of string
					}
					else {
						mode = ParseMode_Token;
						token << chr;
					}
					break;
				case ParseMode_String:
					if (chr == '"') {
						// Test for "" -> append "
						// otherwise end of string
						if (std::distance(text_index, end) > 1 && *std::next(text_index, 1) == '"') {
							token << '"';
							++text_index;
						}
						else {
							// End of string
							args.emplace_back(token.str());

							mode = ParseMode_WaitForComma;
							token.str("");
						}
					}
					else {
						token << chr;
					}
					break;
				case ParseMode_Token:
					token << chr;
					break;
			}
		}

		++text_index;
	}

	return function_name;
}

std::string DynRpg::StripImageExtension(std::string file_name) {
	const std::string lower = Utils::LowerCase(file_name);
	for (std::string_view ext : FileFinder::IMG_TYPES) {
		if (lower.size() > ext.size() && lower.compare(lower.size() - ext.size(), ext.size(), ext) == 0) {
			file_name.erase(file_name.size() - ext.size());
			break;
		}
	}
	return file_name;
}

bool Game_DynRpg::Invoke(std::string_view command, Game_Interpreter* interpreter) {
	InitPlugins();

	std::vector<std::string> args;
	std::string function_name = DynRpg::ParseCommand(ToString(command), args);

	if (function_name.empty()) {
		return true;
	}

	current_comment = ToString(command);
	bool result = Invoke(function_name, args, interpreter);
	current_comment.clear();
	return result;
}

bool Game_DynRpg::Invoke(std::string_view func, dyn_arg_list args, Game_Interpreter* interpreter) {
	InitPlugins();

	bool yield = false;

	PluginCall call;
	for (auto& plugin: plugins) {
		if (plugin->Invoke(func, args, yield, interpreter)) {
			return !yield;
		}
	}

	Output::Warning("Unsupported DynRPG function: {}", func);
	return true;
}

std::string get_filename(int slot) {
	auto fs = FileFinder::Save();

	std::string filename = std::string("Save") + (slot <= 9 ? "0" : "") + std::to_string(slot) + ".dyn";

	std::string found = fs.FindFile(filename);

	if (found.empty()) {
		found = filename;
	}

	return found;
}

void Game_DynRpg::Load(int slot) {
	if (!Player::IsPatchDynRpg()) {
		return;
	}

	InitPlugins();
	PluginCall call;
	LoadPluginData(slot);

	for (auto& plugin : plugins) {
		plugin->OnLoadGame();
	}
}

void Game_DynRpg::LoadPluginData(int slot) {
	std::string filename = get_filename(slot);

	auto in = FileFinder::Save().OpenInputStream(filename);

	if (!in) {
		// Normal for saves made before DynRPG state was stored (e.g. by RPG_RT)
		Output::Debug("No DynRPG save data: {}", filename);
		return;
	}

	std::vector<uint8_t> in_buffer;
	in_buffer.resize(8);

	in.read((char*)in_buffer.data(), 8);

	if (strncmp((char*)in_buffer.data(), "DYNSAVE1", 8) != 0) {
		Output::Warning("Corrupted DynRPG save: {}", filename);
		return;
	}

	while (!(in.eof() || in.fail())) {
		// Read header length followed by header (Plugin Identifier)

		uint32_t len;
		in.read((char *) &len, 4);
		Utils::SwapByteOrder(len);

		in_buffer.resize(len);
		in.read((char*)in_buffer.data(), len);

		// Find a plugin that feels responsible
		bool have_one = false;

		for (auto &plugin : plugins) {
			if (strncmp((char*)in_buffer.data(), plugin->GetIdentifier().data(), len) == 0) {
				// Chunk length
				in.read((char *) &len, 4);
				Utils::SwapByteOrder(len);

				if (len > 0) {
					// Read chunk
					in_buffer.resize(len);
					in.read((char*)in_buffer.data(), len);

					plugin->Load(in_buffer);
				}

				have_one = true;
				break;
			}
		}

		if (!have_one) {
			// Skip this chunk, no plugin found
			in.read((char *) &len, 4);
			Utils::SwapByteOrder(len);

			in.seekg(len, std::ios::cur);
		}
	}
}

void Game_DynRpg::Save(int slot) {
	if (!Player::IsPatchDynRpg()) {
		return;
	}

	InitPlugins();

	std::string filename = get_filename(slot);

	auto out = FileFinder::Save().OpenOutputStream(filename);

	if (!out) {
		Output::Warning("Couldn't write DynRPG save: {}", filename);
		return;
	}

	std::string header = "DYNSAVE1";

	out.write(header.c_str(), 8);

	PluginCall call;
	for (auto &plugin : plugins) {
		uint32_t len = plugin->GetIdentifier().size();
		Utils::SwapByteOrder(len);

		out.write((char*)&len, 4);
		out.write(plugin->GetIdentifier().data(), len);

		std::vector<uint8_t> data = plugin->Save();
		len = data.size();
		Utils::SwapByteOrder(len);

		out.write((char*)&len, 4);
		out.write((char*)data.data(), data.size());
	}
}

void Game_DynRpg::Update() {
	PluginCall call;
	for (auto& plugin : plugins) {
		plugin->Update();
	}
}

std::optional<lcf::rpg::EventCommand> Game_DynRpg::OnEventCommand(const Game_Interpreter& interpreter, lcf::rpg::SaveEventExecFrame& frame) {
	std::optional<lcf::rpg::EventCommand> original;
	PluginCall call;
	for (auto& plugin : plugins) {
		auto rewritten = plugin->OnEventCommand(interpreter, frame);
		if (rewritten) {
			auto& com = frame.commands[frame.current_command];
			if (!original) {
				original = std::move(com);
			}
			com = std::move(*rewritten);
		}
	}
	return original;
}

