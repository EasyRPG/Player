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


#ifndef EP_DYNRPG_GAMECLOCK_H
#define EP_DYNRPG_GAMECLOCK_H

#include <cstdint>
#include <memory>
#include <string>
#include "drawable.h"
#include "game_dynrpg.h"
#include "memory_management.h"

namespace lcf {
	class INIReader;
}

namespace DynRpg {
	/**
	 * Port of the DynRPG plugin game_clock.dll
	 * (Main Menu Game Playtime Clock v4.1 by PepsiOtaku).
	 *
	 * Counts real time, not game time, so fast forward has no effect.
	 * The playtime of earlier sessions is restored from the savegame.
	 *
	 * Settings in DynRPG.ini (numbers are variable IDs, the times are updated every frame):
	 *
	 *   [game_clock]
	 *   SessionStart=4003      time when the game was started or loaded (seconds)
	 *   SessionCurrent=4004    current time (seconds)
	 *   SessionSecs=4005       length of this session
	 *   PlaytimeSecs=4006      total playtime in seconds
	 *   PlaytimeHH=4007        total playtime as HH:MM:SS
	 *   PlaytimeMM=4008
	 *   PlaytimeSS=4009
	 *   RestartTrigger=4010    set this to change the total playtime
	 *   ForegroundVar=4011     when N > 0: use ForegroundImageN
	 *   BackgroundVar=4012     when N > 0: use BackgroundImageN
	 *   ForegroundImage=Picture\menu-time_fg.png   drawn over the main menu
	 *   BackgroundImage=Picture\Pixel.png          drawn over the default scene background
	 *   TimeTextDisplay=Time   label of the clock
	 */
	class GameClockPlugin : public DynRpgPlugin, public Drawable {
	public:
		static constexpr const char* dll_name = "game_clock";
		static constexpr const char* section = dll_name;

		explicit GameClockPlugin(Game_DynRpg& instance);
		~GameClockPlugin() override;

		bool Invoke(std::string_view, dyn_arg_list, bool&, Game_Interpreter*) override { return false; }
		void OnFrame(Scene::SceneType scene) override;
		bool OnSetVariable(int id, int value) override;
		void OnNewGame() override;
		void OnLoadGame() override;
		void OnSystemBackgroundDrawn(Bitmap& dst, const Rect& rect) override;
		void Draw(Bitmap& dst) override;

	private:
		void StartSession();
		void ResetForeground();
		void ResetBackground();
		void DrawClock();
		std::string ImageKey(const char* key, int var_id) const;
		std::string_view GetConfig(std::string_view key) const;

		std::unique_ptr<lcf::INIReader> config;

		int var_session_start = 0;
		int var_session_current = 0;
		int var_session_secs = 0;
		int var_total_secs = 0;
		int var_total_hh = 0;
		int var_total_mm = 0;
		int var_total_ss = 0;
		int var_restart_trigger = 0;
		int var_foreground = 0;
		int var_background = 0;

		/** Playtime of all earlier sessions */
		uint32_t earlier_secs = 0;
		uint8_t frame_timer = 0;
		/** Used to only draw the clock together with the menu, see Draw */
		std::weak_ptr<Scene> menu;

		BitmapRef foreground;
		BitmapRef clock;
		BitmapRef background;
		bool foreground_tried = false;
		bool background_tried = false;
	};
}

#endif
