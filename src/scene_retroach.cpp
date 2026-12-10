#include "scene_retroach.h"

#include <iterator>
#include <string_view>
#include <vector>
#include "bitmap.h"
#include "font.h"
#include "game_system.h"
#include "input.h"
#include "main_data.h"
#include "player.h"
#include "retroachievements.h"
#include "scene_achievements.h"
#include "text.h"
#include "utils.h"
#include "window_base.h"
#include "window_command.h"
#include "window_keyboard.h"

// ≪ Section Index ≫
// Search with the "≪ " prefix to jump to a heading
//
// Menu & Account Panel
// Credential Editor
// Login & Session
// Menu Input

namespace {

	enum MenuCommand {
		EditUsername,
		EditPassword,
		SignIn,
		ViewAchievements,
		SignOut,
		ReturnToTitle
	};

	std::string last_username;

	constexpr std::size_t username_limit = 32;
	constexpr std::size_t password_limit = 128;

	// Account entry uses every native page regardless of the game's encoding

	constexpr Window_Keyboard::Mode keyboard_pages[] = {
		Window_Keyboard::Letter,
		Window_Keyboard::AsciiSymbol,
		Window_Keyboard::Symbol,
		Window_Keyboard::Hiragana,
		Window_Keyboard::Katakana,
		Window_Keyboard::Hangul1,
		Window_Keyboard::Hangul2,
		Window_Keyboard::ZhCn1,
		Window_Keyboard::ZhCn2,
		Window_Keyboard::ZhTw1,
		Window_Keyboard::ZhTw2,
		Window_Keyboard::RuCyrl
	};
	static_assert(std::size(keyboard_pages) == Window_Keyboard::MODE_END);

	void PlaySystemSound(Game_System::sys_sfx sound) {
		auto& system = *Main_Data::game_system;
		system.SePlay(system.GetSystemSE(sound));
	}

} // namespace

// ≪ Menu & Account Panel ≫

Scene_RetroAch::Scene_RetroAch() {
	type = Scene::RetroAchievements;
}

void Scene_RetroAch::Start() {
	mode = Mode::Main;
	waiting_for_login = false;
	password.clear();

	if (RetroAchievements::IsLoggedIn()) {
		username = RetroAchievements::GetUsername();
		last_username = username;
		status_text = "Logged in.";
	} else {
		username = last_username;
		status_text = username.empty() ? "Enter username and password." : "Enter your password.";
	}

	constexpr int command_width = 112;
	command_window = std::make_unique<Window_Command>(
		std::vector<std::string>{"Username", "Password", "Login", "Achievements", "Logout", "Back"},
		command_width
	);
	command_window->SetX(Player::menu_offset_x);
	command_window->SetY(Player::menu_offset_y);
	command_window->SetHeight(MENU_HEIGHT);
	command_window->SetIndex(EditUsername);
	command_window->SetActive(true);

	const int info_width = MENU_WIDTH - command_width;
	info_window = std::make_unique<Window_Base>(
		Player::menu_offset_x + command_width, Player::menu_offset_y, info_width, MENU_HEIGHT
	);
	info_window->SetContents(Bitmap::Create(info_width - 16, MENU_HEIGHT - 16));
	info_window->SetActive(false);

	RefreshAccountCommands();
	RefreshInfoWindow();
}

void Scene_RetroAch::RefreshAccountCommands() {
	const bool logged_in = RetroAchievements::IsLoggedIn();
	command_window->SetItemEnabled(ViewAchievements, logged_in);
	command_window->SetItemEnabled(SignOut, logged_in || RetroAchievements::HasSavedLogin());
}

void Scene_RetroAch::RefreshInfoWindow() {
	const auto contents = info_window->GetContents();
	const bool logged_in = RetroAchievements::IsLoggedIn();

	contents->Clear();
	contents->TextDraw(0, 0, 1, "RetroAchievements");
	contents->TextDraw(0, 28, 1, "Username:");
	contents->TextDraw(0, 44, Font::ColorDefault, username.empty() ? "<not set>" : username);
	contents->TextDraw(0, 72, 1, "Password:");
	contents->TextDraw(0, 88, Font::ColorDefault, password.empty() ? "<not entered>" : MaskPassword());
	contents->TextDraw(0, 120, 1, "Account:");

	if (logged_in) {
		const auto& display_name = RetroAchievements::GetDisplayName();
		contents->TextDraw(0, 136, 1, display_name.empty() ? username : display_name);
		contents->TextDraw(0, 152, Font::ColorDefault, "Score: " + std::to_string(RetroAchievements::GetScore()));
	} else {
		contents->TextDraw(0, 136, Font::ColorDefault, "<not logged in>");
	}

	contents->TextDraw(0, 184, 1, "Status:");
	contents->TextDraw(0, 200, logged_in ? 1 : Font::ColorDefault, status_text);
}

// ≪ Credential Editor ≫

std::string Scene_RetroAch::MaskPassword() const {
	return std::string(Utils::UTF8Length(password), '*');
}

void Scene_RetroAch::BeginCredentialInput(Mode field) {
	mode = field;
	keyboard_page = 0;
	command_window->SetActive(false);
	command_window->SetVisible(false);
	info_window->SetVisible(false);

	constexpr int input_height = 40;
	constexpr int keyboard_width = 256;
	const int keyboard_x = Player::menu_offset_x + (MENU_WIDTH - keyboard_width) / 2;
	const int keyboard_y = Player::menu_offset_y + input_height;

	input_window = std::make_unique<Window_Base>(
		Player::menu_offset_x, Player::menu_offset_y, MENU_WIDTH, input_height
	);
	input_window->SetContents(Bitmap::Create(MENU_WIDTH - 16, input_height - 16));
	keyboard_window = std::make_unique<Window_Keyboard>(keyboard_x, keyboard_y, keyboard_width, 184, "Done");
	keyboard_window->SetActive(true);
	RefreshKeyboardPage();
	RefreshCredentialWindow();
}

void Scene_RetroAch::RefreshKeyboardPage() {
	const auto next_page = (keyboard_page + 1) % std::size(keyboard_pages);
	keyboard_window->SetMode(keyboard_pages[keyboard_page], keyboard_pages[next_page]);
}

void Scene_RetroAch::RefreshCredentialWindow() {
	const bool editing_password = mode == Mode::PasswordInput;
	auto displayed = editing_password ? MaskPassword() : username;
	displayed += '_';

	const auto contents = input_window->GetContents();
	const auto font = Font::Default();
	contents->Clear();
	const int text_x = contents->TextDraw(0, 2, Font::ColorDefault, editing_password ? "Password: " : "Username: ").x;

	// Keep the caret visible when the value exceeds the window width

	std::string_view visible = displayed;
	const int available_width = contents->GetWidth() - text_x;
	while (!visible.empty() && Text::GetSize(*font, visible).width >= available_width) {
		const auto next = Utils::UTF8Next(visible.data(), visible.data() + visible.size()).next;
		visible.remove_prefix(next - visible.data());
	}
	contents->TextDraw(text_x, 2, Font::ColorDefault, visible);
}

void Scene_RetroAch::UpdateCredentialInput() {
	keyboard_window->Update();
	input_window->Update();

	const bool editing_password = mode == Mode::PasswordInput;
	auto& value = editing_password ? password : username;

	if (Input::IsTriggered(Input::CANCEL)) {
		if (value.empty()) {
			FinishCredentialInput();
			return;
		}
		auto characters = Utils::DecodeUTF32(value);
		if (!characters.empty()) {
			characters.pop_back();
		}
		value = Utils::EncodeUTF(characters);
		PlaySystemSound(Game_System::SFX_Cancel);
		RefreshCredentialWindow();
		return;
	}

	if (!Input::IsTriggered(Input::DECISION)) {
		return;
	}

	const auto& selected = keyboard_window->GetSelected();
	if (selected == Window_Keyboard::DONE) {
		PlaySystemSound(Game_System::SFX_Decision);
		FinishCredentialInput();
		return;
	}
	if (selected == Window_Keyboard::NEXT_PAGE) {
		keyboard_page = (keyboard_page + 1) % std::size(keyboard_pages);
		RefreshKeyboardPage();
		PlaySystemSound(Game_System::SFX_Decision);
		return;
	}

	const std::string_view text = selected == Window_Keyboard::SPACE ? std::string_view(" ") : selected;
	const auto limit = editing_password ? password_limit : username_limit;
	if (text.empty() || value.size() + text.size() > limit) {
		PlaySystemSound(Game_System::SFX_Buzzer);
		return;
	}

	value += text;
	PlaySystemSound(Game_System::SFX_Decision);
	RefreshCredentialWindow();
}

void Scene_RetroAch::FinishCredentialInput() {
	if (mode == Mode::UsernameInput) {
		last_username = username;
		status_text = username.empty() ? "Enter username and password." : "Enter your password.";
	} else {
		status_text = password.empty() ? "Enter your password." : "Ready to log in.";
	}

	keyboard_window.reset();
	input_window.reset();
	mode = Mode::Main;
	info_window->SetVisible(true);
	command_window->SetVisible(true);
	command_window->SetActive(true);
	RefreshInfoWindow();
}

// ≪ Login & Session ≫

void Scene_RetroAch::BeginLogin() {
	if (username.empty() || password.empty()) {
		status_text = username.empty() ? "Enter username first." : "Enter password first.";
		PlaySystemSound(Game_System::SFX_Buzzer);
		RefreshInfoWindow();
		return;
	}

	status_text = "Logging in...";
	waiting_for_login = true;
	command_window->SetActive(false);
	RefreshInfoWindow();

	RetroAchievements::BeginLogin(username, password);
	UpdateLoginState();
}

void Scene_RetroAch::UpdateLoginState() {
	if (!waiting_for_login || RetroAchievements::IsLoginPending()) {
		return;
	}

	waiting_for_login = false;
	password.clear();
	command_window->SetActive(true);

	if (RetroAchievements::IsLoggedIn()) {
		username = RetroAchievements::GetUsername();
		last_username = username;
		status_text = "Login successful!";
		PlaySystemSound(Game_System::SFX_Decision);
	} else {
		status_text = "Login failed.";
		PlaySystemSound(Game_System::SFX_Buzzer);
	}

	RefreshAccountCommands();
	RefreshInfoWindow();
}

// ≪ Menu Input ≫

void Scene_RetroAch::vUpdate() {
	if (mode != Mode::Main) {
		UpdateCredentialInput();
		return;
	}

	UpdateLoginState();
	command_window->Update();
	info_window->Update();

	if (waiting_for_login) {
		return;
	}

	if (Input::IsTriggered(Input::DECISION)) {
		switch (command_window->GetIndex()) {
		case EditUsername:
			PlaySystemSound(Game_System::SFX_Decision);
			BeginCredentialInput(Mode::UsernameInput);
			return;
		case EditPassword:
			PlaySystemSound(Game_System::SFX_Decision);
			BeginCredentialInput(Mode::PasswordInput);
			return;
		case SignIn:
			BeginLogin();
			return;
		case ViewAchievements:
			if (!RetroAchievements::IsLoggedIn()) {
				PlaySystemSound(Game_System::SFX_Buzzer);
				status_text = "Log in to view achievements.";
				RefreshInfoWindow();
				return;
			}
			PlaySystemSound(Game_System::SFX_Decision);
			Scene::Push(std::make_shared<Scene_Achievements>());
			return;
		case SignOut:
			if (!command_window->IsItemEnabled(SignOut)) {
				PlaySystemSound(Game_System::SFX_Buzzer);
				return;
			}
			RetroAchievements::Logout();
			password.clear();
			status_text = "Logged out.";
			PlaySystemSound(Game_System::SFX_Cancel);
			RefreshAccountCommands();
			RefreshInfoWindow();
			return;
		case ReturnToTitle:
			PlaySystemSound(Game_System::SFX_Cancel);
			Scene::Pop();
			return;
		default:
			break;
		}
	}

	if (Input::IsTriggered(Input::CANCEL)) {
		PlaySystemSound(Game_System::SFX_Cancel);
		Scene::Pop();
	}
}
