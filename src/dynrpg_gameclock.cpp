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


// Port of game_clock.dll (Main Menu Game Playtime Clock v4.1) by PepsiOtaku

// Headers
#include "dynrpg_gameclock.h"
#include "async_handler.h"
#include "bitmap.h"
#include "cache.h"
#include "drawable_mgr.h"
#include "filefinder.h"
#include "font.h"
#include "game_clock.h"
#include "game_variables.h"
#include "main_data.h"
#include "player.h"
#include "rect.h"
#include "text.h"

#include <algorithm>
#include <chrono>
#include <fmt/format.h>
#include <lcf/inireader.h>

namespace {
	/** @return variable value or 0 when not configured in DynRPG.ini */
	int GetVar(int id) {
		return id > 0 ? Main_Data::game_variables->Get(id) : 0;
	}

	/** Sets the variable. Does nothing when not configured in DynRPG.ini */
	void SetVar(int id, int value) {
		if (id > 0) {
			Main_Data::game_dynrpg->SetVariable(id, value);
		}
	}

	/** Real time in seconds. RPG_RT uses GetTickCount() / 1000 */
	uint32_t ClockSeconds() {
		auto secs = std::chrono::duration_cast<std::chrono::seconds>(Game_Clock::now().time_since_epoch());
		return static_cast<uint32_t>(secs.count());
	}

	/**
	 * Loads an image configured in DynRPG.ini
	 *
	 * @param path image path, e.g. "Picture\file.png"
	 * @param transparent whether to use the mask color
	 * @param done set to true when loaded or missing, stays false while downloading
	 * @return the image (empty when the file is missing), null while downloading or when no path is configured
	 */
	BitmapRef LoadIniImage(std::string_view path, bool transparent, bool& done) {
		// Async requests want the name without extension
		const std::string name = DynRpg::StripImageExtension(ToString(path));
		if (name.empty()) {
			done = true;
			return {};
		}
		auto* request = AsyncHandler::RequestFile(name);
		request->SetGraphicFile(true);
		request->Start();
		if (!request->IsReady()) {
			return {};
		}
		done = true;
		return Cache::DynRpgAsset(name, transparent);
	}
}

DynRpg::GameClockPlugin::GameClockPlugin(Game_DynRpg& instance) :
	DynRpgPlugin(dll_name, instance), Drawable(Priority_Timer, Drawable::Flags::Global) {
	if (DrawableMgr::GetLocalListPtr()) {
		DrawableMgr::Register(this);
	}

	if (auto is = FileFinder::Game() ? FileFinder::Game().OpenFile("DynRPG.ini") : Filesystem_Stream::InputStream()) {
		config = std::make_unique<lcf::INIReader>(is);
	}
	if (!config) {
		return;
	}
	auto get_int = [&](std::string_view key) {
		return static_cast<int>(config->GetInteger(section, key, 0));
	};
	var_session_start = get_int("SessionStart");
	var_session_current = get_int("SessionCurrent");
	var_session_secs = get_int("SessionSecs");
	var_total_secs = get_int("PlaytimeSecs");
	var_total_hh = get_int("PlaytimeHH");
	var_total_mm = get_int("PlaytimeMM");
	var_total_ss = get_int("PlaytimeSS");
	var_restart_trigger = get_int("RestartTrigger");
	var_foreground = get_int("ForegroundVar");
	var_background = get_int("BackgroundVar");
}

DynRpg::GameClockPlugin::~GameClockPlugin() = default;

std::string_view DynRpg::GameClockPlugin::GetConfig(std::string_view key) const {
	return config ? config->GetString(section, key, "") : std::string_view();
}

void DynRpg::GameClockPlugin::StartSession() {
	SetVar(var_session_start, static_cast<int>(ClockSeconds()));
}

void DynRpg::GameClockPlugin::ResetForeground() {
	foreground.reset();
	foreground_tried = false;
	clock.reset();
}

void DynRpg::GameClockPlugin::ResetBackground() {
	background.reset();
	background_tried = false;
}

void DynRpg::GameClockPlugin::OnNewGame() {
	StartSession();
	earlier_secs = 0;
}

void DynRpg::GameClockPlugin::OnLoadGame() {
	StartSession();
	earlier_secs = static_cast<uint32_t>(GetVar(var_total_secs));

	// The image variables can be different in the loaded save.
	// The DLL doesn't do this and keeps showing the old images.
	ResetForeground();
	ResetBackground();
}

bool DynRpg::GameClockPlugin::OnSetVariable(int id, int value) {
	if (id == var_restart_trigger) {
		// Restart counting from the new value
		StartSession();
		earlier_secs = static_cast<uint32_t>(value);
	}
	if (id == var_foreground) {
		ResetForeground();
	}
	if (id == var_background) {
		ResetBackground();
	}
	return true;
}

std::string DynRpg::GameClockPlugin::ImageKey(const char* key, int var_id) const {
	// e.g. ForegroundImage2 when the variable is 2
	int n = GetVar(var_id);
	return n > 0 ? std::string(key) + std::to_string(n) : std::string(key);
}

void DynRpg::GameClockPlugin::OnFrame(Scene::SceneType scene) {
	const uint32_t now = ClockSeconds();
	SetVar(var_session_current, static_cast<int>(now));
	const uint32_t session_secs = now - static_cast<uint32_t>(GetVar(var_session_start));
	SetVar(var_session_secs, static_cast<int>(session_secs));

	const uint32_t total_secs = earlier_secs + session_secs;
	SetVar(var_total_secs, static_cast<int>(total_secs));
	SetVar(var_total_hh, static_cast<uint16_t>(total_secs / 3600));
	SetVar(var_total_mm, static_cast<uint8_t>(total_secs % 3600 / 60));
	SetVar(var_total_ss, static_cast<uint8_t>(total_secs % 60));

	// Only the main menu shows the clock
	if (scene != Scene::Menu) {
		// Force a redraw when the menu is opened again
		frame_timer = 0;
		return;
	}
	if (frame_timer != 0) {
		++frame_timer;
	}
	if (frame_timer > 11 || frame_timer == 0) {
		frame_timer = 1;
		DrawClock();
	}
}

void DynRpg::GameClockPlugin::DrawClock() {
	if (!foreground_tried) {
		foreground = LoadIniImage(GetConfig(ImageKey("ForegroundImage", var_foreground)), true, foreground_tried);
	}

	if (!clock) {
		clock = Bitmap::Create(88, 208, true);
	}
	clock->Clear();

	// Right-align the hours (6 pixels per digit)
	const int hh = GetVar(var_total_hh);
	const int offset = std::max(14, 44 - 6 * static_cast<int>(std::to_string(hh).size()));
	// The ":" use a different color and are drawn separately
	const std::string time = fmt::format("{} {:02d} {:02d}", hh, GetVar(var_total_mm), GetVar(var_total_ss));

	auto font = Font::Default();
	auto system = Cache::SystemOrBlack();
	Text::Draw(*clock, offset, 184, *font, *system, 0, time);
	Text::Draw(*clock, 8, 168, *font, *system, 1, GetConfig("TimeTextDisplay"));
	Text::Draw(*clock, 26, 184, *font, *system, 1, "   :  :  ");
}

void DynRpg::GameClockPlugin::Draw(Bitmap& dst) {
	// During transitions Scene::instance doesn't match what is on the screen.
	// Check the drawable list instead so the clock fades together with the menu.
	if (Scene::instance && Scene::instance->type == Scene::Menu) {
		menu = Scene::instance;
	}
	auto menu_scene = menu.lock();
	if (!menu_scene || DrawableMgr::GetLocalListPtr() != &menu_scene->GetDrawableList()) {
		return;
	}
	if (frame_timer == 0) {
		// The transition is drawn before the first OnFrame, so draw the clock now
		frame_timer = 1;
		DrawClock();
	}
	if (foreground) {
		dst.Blit(Player::menu_offset_x, Player::menu_offset_y, *foreground, foreground->GetRect(), Opacity::Opaque());
	}
	if (clock) {
		dst.Blit(Player::menu_offset_x, Player::menu_offset_y, *clock, clock->GetRect(), Opacity::Opaque());
	}
}

void DynRpg::GameClockPlugin::OnSystemBackgroundDrawn(Bitmap& dst, const Rect& rect) {
	if (!background_tried) {
		background = LoadIniImage(GetConfig(ImageKey("BackgroundImage", var_background)), false, background_tried);
	}
	if (!background) {
		return;
	}
	// the part of the image under the area drawn, in the coordinates of RPG_RT's 320x240 screen.
	// Only the image: outside of it, the background stays
	Rect src(rect.x - Player::menu_offset_x, rect.y - Player::menu_offset_y, rect.width, rect.height);
	src.Adjust(background->GetRect());
	if (src.IsEmpty()) {
		return;
	}
	dst.Blit(Player::menu_offset_x + src.x, Player::menu_offset_y + src.y, *background, src, Opacity::Opaque());
}
