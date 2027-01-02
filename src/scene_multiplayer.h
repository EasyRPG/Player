#ifndef EP_SCENE_MULTIPLAYER_H
#define EP_SCENE_MULTIPLAYER_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include "scene.h"
#include "window_command.h"
#include "window_help.h"
#include "window_multiplayer.h"
#include "window_numberinput.h"

class Scene_Multiplayer final : public Scene {
public:
	Scene_Multiplayer();

	void Start() override;
	void vUpdate() override;

private:
	enum class Mode {
		Main,
		TextEdit,
		NumberEdit,
		ServerAction,
		PlayerAction,
		RoomCodeAction,
		HostKeyAction,
		PresetSelect,
		ConfirmAction,
	};
	enum class FocusZone { Sidebar, Content, Buttons };

	void SetFocusZone(FocusZone z);
	void SyncContentLayout(MpCategory cat, MpSubView sub, int cursor = 0);
	void OpenSubView(MpSubView sub);
	void CloseSubView();
	void RefreshActiveHelp();

	void OpenPopup(Mode m, std::vector<std::string> items, std::string help_text);
	void OpenServerActionMenu(const Window_Multiplayer::ServerEntry& srv);
	void OpenPlayerActionMenu(uint32_t player_id, const std::string& player_name, uint8_t role, bool is_muted);
	void OpenRoomCodeMenu();
	void OpenHostKeyMenu();
	void OpenPresetMenu(bool is_edit_rules);
	void OpenConfirmMenu(const std::string& label, const std::string& help_text, std::function<void()> on_confirm);

	void UpdateMain();
	void UpdatePopup();
	void UpdateTextEdit();
	void UpdateNumberEdit();
	void OpenTextEdit(
		std::string title,
		std::string initial,
		size_t max_chars,
		std::function<bool(const std::string&)> on_confirm,
		size_t max_bytes = 0,
		bool mask_text = false);
	void OpenNumberEdit(int cur_val, int min_val, int max_val, std::function<void(int)> on_confirm);
	void ReturnToMain();
	void ShowFeedback(std::string msg);

	std::unique_ptr<Window_MultiplayerStatus> status_window;
	std::unique_ptr<Window_MpSidebar> sidebar;
	std::unique_ptr<Window_Multiplayer> main_window;
	std::unique_ptr<Window_MpButtonBar> button_bar;
	std::unique_ptr<Window_Help> help_window;
	std::unique_ptr<Window_Command> popup_window;
	std::unique_ptr<Window_MpTextInput> text_window;
	std::unique_ptr<Window_NumberInput> number_window;

	FocusZone focus_zone = FocusZone::Sidebar;
	Mode mode = Mode::Main;
	MpPendingNav pending_nav = MpPendingNav::None;

	int saved_room_cursor = 0;
	int num_min = 0;
	int num_max = 0;
	Window_Multiplayer::ServerEntry action_server;
	uint32_t action_player_id = 0;
	std::string action_player_name;
	uint8_t action_player_role = 0;
	std::vector<std::string> popup_actions;
	std::vector<std::string> popup_preset_ids;

	bool preset_is_edit_rules = false;
	std::function<void()> confirm_callback;
	std::function<bool(const std::string&)> text_on_confirm;
	std::function<void(int)> num_on_confirm;

	int status_refresh_tick = 0;
	int feedback_frames = 0;
	bool last_conn = false;
	bool last_connecting = false;
	bool last_in_lobby = false;
	size_t last_peer_count = 0;
	int32_t last_room_id = -1;
	uint32_t last_lobby_list_rev = 0;
	uint32_t last_lobby_state_rev = 0;
	uint32_t last_members_rev = 0;
	uint32_t last_party_rev = 0;
	uint32_t last_reports_rev = 0;
	uint32_t last_mode_rev = 0;
	uint32_t last_probe_rev = 0;
	uint32_t last_auth_prompt_rev = 0;
};

#endif // EP_SCENE_MULTIPLAYER_H
