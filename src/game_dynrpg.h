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

#ifndef EP_GAME_DYNRPG_H
#define EP_GAME_DYNRPG_H

#include <cstdint>
#include <locale>
#include <optional>
#include <vector>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include "output.h"
#include "scene.h"
#include "utils.h"
#include <lcf/rpg/eventcommand.h>

// Headers
namespace lcf::rpg {
	class SaveEventExecFrame;
}

class Bitmap;
class DynRpgPlugin;
class Game_Interpreter;
class Rect;

using dyn_arg_list = const Span<std::string>;
using dynfunc = bool(*)(dyn_arg_list);

/** Contains helper functions for parsing */
namespace DynRpg {
	class EasyRpgPlugin;

	std::string ParseVarArg(std::string_view func_name, dyn_arg_list args, int index, bool& parse_okay);
	std::string ParseCommand(std::string command, std::vector<std::string>& params);

	/**
	 * Strips the file extension from a path passed to a plugin.
	 *
	 * Plugins load their assets with RPG::Image::loadFromFile, which expects a
	 * complete file name including the extension, while our FileFinder
	 * looks the name up without one and adds the extension itself.
	 *
	 * @param file_name file name as passed to the plugin
	 * @return file_name without an image extension
	 */
	std::string StripImageExtension(std::string file_name);

	namespace detail {
		template <typename T>
		inline bool parse_arg(std::string_view, dyn_arg_list, const int, T&, bool&) {
			static_assert(sizeof(T) == -1, "Only parsing int, float and std::string supported");
			return false;
		}

		// FIXME: Extracting floats that are followed by chars behaviour varies depending on the C++ library
		// see https://bugs.llvm.org/show_bug.cgi?id=17782
		template <>
		inline bool parse_arg(std::string_view func_name, dyn_arg_list args, const int i, float& value, bool& parse_okay) {
			if (!parse_okay) return false;
			value = 0.0;
			if (args[i].empty()) {
				parse_okay = true;
				return parse_okay;
			}
			std::istringstream iss(args[i]);
			iss.imbue(std::locale::classic());
			iss >> value;
			parse_okay = !iss.fail();
			if (!parse_okay) {
				Output::Warning("{}: Arg {} ({}) is not numeric", func_name, i, args[i]);
				parse_okay = false;
			}
			return parse_okay;
		}

		template <>
		inline bool parse_arg(std::string_view func_name, dyn_arg_list args, const int i, int& value, bool& parse_okay) {
			if (!parse_okay) return false;
			value = 0;
			if (args[i].empty()) {
				parse_okay = true;
				return parse_okay;
			}
			std::istringstream iss(args[i]);
			iss >> value;
			parse_okay = !iss.fail();
			if (!parse_okay) {
				Output::Warning("{}: Arg {} ({}) is not an integer", func_name, i, args[i]);
				parse_okay = false;
			}
			return parse_okay;
		}

		template <>
		inline bool parse_arg(std::string_view, dyn_arg_list args, const int i, std::string& value, bool& parse_okay) {
			if (!parse_okay) return false;
			value = args[i];
			parse_okay = true;
			return parse_okay;
		}

		template <typename Tuple, std::size_t... I>
		inline void parse_args(std::string_view func_name, dyn_arg_list in, int start_index, Tuple& value, bool& parse_okay, std::index_sequence<I...>) {
			(void)std::initializer_list<bool>{parse_arg(func_name, in, start_index + static_cast<int>(I), std::get<I>(value), parse_okay)...};
		}
	}

	template <typename... Targs>
	std::tuple<Targs...> ParseArgs(std::string_view func_name, dyn_arg_list args, int start_index, bool* parse_okay = nullptr) {
		std::tuple<Targs...> t;
		const size_t available = (start_index >= 0 && static_cast<size_t>(start_index) <= args.size())
			? args.size() - static_cast<size_t>(start_index) : 0;
		if (available < sizeof...(Targs)) {
			if (parse_okay)
				*parse_okay = false;
			Output::Warning("{}: Got {} args (needs {} or more)", func_name, available, sizeof...(Targs));
			return t;
		}
		bool okay = true;
		detail::parse_args(func_name, args, start_index, t, okay, std::make_index_sequence<sizeof...(Targs)>{});
		if (parse_okay)
			*parse_okay = okay;
		return t;
	}

	template <typename... Targs>
	std::tuple<Targs...> ParseArgs(std::string_view func_name, dyn_arg_list args, bool* parse_okay = nullptr) {
		return ParseArgs<Targs...>(func_name, args, 0, parse_okay);
	}

	template <typename Targ>
	Targ ParseArg(std::string_view func_name, dyn_arg_list args, int index, bool* parse_okay = nullptr) {
		Targ value{};
		if (index < 0 || index >= static_cast<int>(args.size())) {
			Output::Warning("{}: Argument index {} out of range", func_name, index);
			if (parse_okay)
				*parse_okay = false;
			return value;
		}
		bool okay = true;
		detail::parse_arg(func_name, args, index, value, okay);
		if (parse_okay)
			*parse_okay = okay;
		return value;
	}
}

/**
 * Implements DynRPG Patch (kinda, plugins cannot be executed directly and must be reimplemented)
 */
class Game_DynRpg {
public:
	/**
	 * With the DynRPG patch, the plugins see the writes of the variables of
	 * Main_Data::game_variables (see OnSetVariable): create it after them.
	 */
	Game_DynRpg();

	bool Invoke(std::string_view command, Game_Interpreter* interpreter = nullptr);
	void Update();

	/**
	 * Loads the DynRPG data of a save, then calls DynRPG onLoadGame.
	 *
	 * @param slot save slot
	 */
	void Load(int slot);
	void Save(int slot);

	/** DynRPG onNewGame: a new game was started. */
	void OnNewGame();

	/**
	 * Whether a plugin runs for the game.
	 * DynRPG.ini decides when it has the section of the plugin: [<name>]
	 * turns it on, unless the section has Enabled=0.
	 * Without the section, a plugin that changes the game without being
	 * called by a comment is on when the game has DynPlugins/<name>.dll, as
	 * with RPG_RT, and a plugin that only acts when a comment calls it
	 * (by_comment) is on.
	 * So a new game doesn't need a DLL file, and a game can turn a plugin off.
	 *
	 * @param name name of the DLL without extension, also the section
	 * @param by_comment the plugin only acts when a comment calls it
	 */
	static bool HasPlugin(std::string_view name, bool by_comment = false);

	/**
	 * DynRPG onSetVariable: called before the engine writes a variable,
	 * whatever writes it (event commands, battle, input...).
	 * Plugins writing variables themselves don't trigger it, see SetVariable.
	 *
	 * @param id variable written
	 * @param value its new value
	 * @return false when a plugin prevents the write
	 */
	bool OnSetVariable(int id, int value);

	/**
	 * Writes a variable as a plugin does (RPG::variables[id] = value):
	 * without calling OnSetVariable.
	 */
	void SetVariable(int id, int value);

	/**
	 * RPG::battleSpeed of the DynRPG patch: the ATB gauges of all battlers
	 * fill at this percentage of their speed. 100 unless a plugin sets it.
	 * Loads the plugins.
	 */
	int GetBattleSpeed();

	/**
	 * DynRPG onFrame: called once per frame, in every scene.
	 *
	 * @param scene the current scene
	 */
	void OnFrame(Scene::SceneType scene);

	/**
	 * DynRPG onSystemBackgroundDrawn: the background behind the windows of
	 * a menu was drawn, plugins may draw their own over it.
	 */
	void OnSystemBackgroundDrawn(Scene::SceneType scene, Bitmap& dst);

	/**
	 * DynRPG onSystemBackgroundDrawn for a part of the screen.
	 *
	 * @param dst the screen
	 * @param rect the area that was drawn
	 */
	void OnSystemBackgroundDrawn(Bitmap& dst, const Rect& rect);

	/**
	 * DynRPG onEventCommand: called before each event command is executed.
	 * Plugins (e.g. DynParams) may rewrite the command, like DynRPG plugins
	 * rewrite the script line in RPG_RT. The rewritten command replaces the
	 * current command of the frame.
	 *
	 * @param interpreter interpreter running the command
	 * @param frame its current frame, at the command about to be executed
	 * @return the command as it was before a plugin rewrote it, none when
	 *   unchanged. DynRPG restores it once the command was executed.
	 */
	std::optional<lcf::rpg::EventCommand> OnEventCommand(const Game_Interpreter& interpreter, lcf::rpg::SaveEventExecFrame& frame);

	/** @return raw text of the DynRPG comment being invoked (e.g. "@func 1, 2") */
	std::string_view GetCurrentComment() const { return current_comment; }

	/**
	 * @return the frame of the event running a plugin call, at the comment
	 *   (RPG::EventScriptData of DynRPG: plugins may read the next commands
	 *   and move to another one)
	 */
	static lcf::rpg::SaveEventExecFrame& GetFrame(Game_Interpreter& interpreter);

	/**
	 * @return eventId of the DynRPG callbacks for the event running a plugin
	 *   call: the map event, minus the ID of a common event, 0 for a battle event
	 */
	static int GetEventId(Game_Interpreter& interpreter);

private:
	friend DynRpg::EasyRpgPlugin;

	std::string current_comment;

	bool Invoke(std::string_view func, dyn_arg_list args, Game_Interpreter* interpreter = nullptr);
	void InitPlugins();

	/**
	 * Adds a plugin when the game uses it (see HasPlugin).
	 *
	 * @tparam T the plugin: T::dll_name is the name of its DLL and of its
	 *   section in DynRPG.ini
	 * @param by_comment the plugin only acts when a comment calls it
	 */
	template <typename T>
	void AddPlugin(bool by_comment = false);
	void LoadPluginData(int slot);

	using dyn_rpg_func = std::unordered_map<std::string, dynfunc>;

	bool plugins_loaded = false;
	bool plugin_write = false;

	// Registered DynRpg Plugins
	std::vector<std::unique_ptr<DynRpgPlugin>> plugins;

	// DynRpg Function table
	dyn_rpg_func dyn_rpg_functions;
};

/** Base class for implementing a DynRpg Plugins */
class DynRpgPlugin {
public:
	explicit DynRpgPlugin(std::string identifier, Game_DynRpg& instance) : instance(instance), identifier(std::move(identifier)) {}
	DynRpgPlugin() = delete;
	virtual ~DynRpgPlugin() = default;

	std::string_view GetIdentifier() const { return identifier; }
	virtual bool Invoke(std::string_view func, dyn_arg_list args, bool& do_yield, Game_Interpreter* interpreter) = 0;
	virtual void Update() {}
	virtual void Load(const std::vector<uint8_t>&) {}
	virtual std::vector<uint8_t> Save() { return {}; }
	/**
	 * DynRPG onEventCommand, see Game_DynRpg::OnEventCommand
	 *
	 * @return the rewritten command, none to leave it unchanged
	 */
	virtual std::optional<lcf::rpg::EventCommand> OnEventCommand(const Game_Interpreter&, lcf::rpg::SaveEventExecFrame&) { return {}; }
	/** See Game_DynRpg::OnSetVariable, false prevents the write */
	virtual bool OnSetVariable(int, int) { return true; }
	/** See Game_DynRpg::GetBattleSpeed, none to leave it */
	virtual std::optional<int> GetBattleSpeed() { return {}; }
	/** See Game_DynRpg::OnNewGame */
	virtual void OnNewGame() {}
	/** DynRPG onLoadGame: a game was loaded, after Load() got the plugin's save data */
	virtual void OnLoadGame() {}
	/** See Game_DynRpg::OnFrame */
	virtual void OnFrame(Scene::SceneType) {}
	/** See Game_DynRpg::OnSystemBackgroundDrawn, rect is the area that was drawn */
	virtual void OnSystemBackgroundDrawn(Bitmap&, const Rect&) {}

protected:
	Game_DynRpg& instance;

private:
	std::string identifier;
};

template <typename T>
void Game_DynRpg::AddPlugin(bool by_comment) {
	if (HasPlugin(T::dll_name, by_comment)) {
		plugins.emplace_back(new T(*this));
	}
}

#endif
