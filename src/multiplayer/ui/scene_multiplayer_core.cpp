#include "scene_multiplayer.h"
#include "multiplayer/ui/scene_mp_internal.h"
#include "game_system.h"
#include "input.h"
#include "multiplayer/net_address.h"
#include "scene_settings.h"
#include <algorithm>
#include <cmath>
#include <fmt/format.h>

using namespace scene_mp_internal;

namespace {
constexpr int kStatusH = 32;
constexpr int kSidebarW = 100;
constexpr int kHelpH = 30;
constexpr int kButtonBarH = 32;
constexpr int kBodyY = kStatusH;
constexpr int kBodyH = MENU_HEIGHT - kStatusH - kHelpH;
constexpr int kContentW = MENU_WIDTH - kSidebarW;
} // namespace

Scene_Multiplayer::Scene_Multiplayer() { type = Scene::Multiplayer; }

void Scene_Multiplayer::Start() {
	const int ox = Player::menu_offset_x;
	const int oy = Player::menu_offset_y;

	status_window = std::make_unique<Window_MultiplayerStatus>(ox, oy, MENU_WIDTH, kStatusH);
	sidebar = std::make_unique<Window_MpSidebar>(ox, oy + kBodyY, kSidebarW, kBodyH);

	Window_Multiplayer::HostCallbacks cb;
	cb.edit_text = [this](const std::string& title, const std::string& initial, size_t max_chars,
		size_t max_bytes, bool mask, std::function<bool(const std::string&)> on_ok) {
		OpenTextEdit(title, initial, max_chars, std::move(on_ok), max_bytes, mask);
	};
	cb.edit_num = [this](int cur, int min_v, int max_v, std::function<void(int)> on_ok) {
		OpenNumberEdit(cur, min_v, max_v, std::move(on_ok));
	};
	cb.server_menu = [this](const Window_Multiplayer::ServerEntry& srv) { OpenServerActionMenu(srv); };
	cb.player_menu = [this](uint32_t pid, const std::string& pname, uint8_t role, bool is_muted) { OpenPlayerActionMenu(pid, pname, role, is_muted); };
	cb.room_code_menu = [this]() { OpenRoomCodeMenu(); };
	cb.host_key_menu = [this]() { OpenHostKeyMenu(); };
	cb.preset_menu = [this](bool is_edit) { OpenPresetMenu(is_edit); };
	cb.confirm_action = [this](const std::string& label, const std::string& help, std::function<void()> on_ok) { OpenConfirmMenu(label, help, std::move(on_ok)); };
	cb.open_subview = [this](MpSubView sub) { OpenSubView(sub); };
	cb.close_subview = [this]() { CloseSubView(); };
	cb.set_pending_nav = [this](MpPendingNav p) { pending_nav = p; };
	cb.feedback = [this](std::string msg) { ShowFeedback(std::move(msg)); };
	cb.refresh_chrome = [this]() { status_window->Refresh(); sidebar->Refresh(); };

	main_window = std::make_unique<Window_Multiplayer>(ox + kSidebarW, oy + kBodyY, kContentW, kBodyH, std::move(cb));
	button_bar = std::make_unique<Window_MpButtonBar>(ox + kSidebarW, oy + kBodyY + kBodyH - kButtonBarH, kContentW, kButtonBarH);
	button_bar->SetVisible(false);
	help_window = std::make_unique<Window_Help>(ox, oy + MENU_HEIGHT - kHelpH, MENU_WIDTH, kHelpH);

	last_conn = MP().IsConnected();
	last_connecting = MP().IsConnecting();
	last_in_lobby = MP().IsInLobby();
	last_peer_count = MP().GetPeerCount();
	last_room_id = MP().GetRoomId();
	last_lobby_list_rev = MP().GetLobbyListRevision();
	last_lobby_state_rev = MP().GetLobbyStateRevision();
	last_members_rev = MP().GetLobbyMembersRevision();
	last_party_rev = MP().GetPartyStateRevision();
	last_reports_rev = MP().GetRoomReportsRevision();
	last_mode_rev = MP().GetRoomModeRevision();
	last_probe_rev = MP().GetServerProbeRevision();
	// Keep last_auth_prompt_rev = 0 so pending AuthPrompts from auto_join / /join show immediately.
	last_auth_prompt_rev = 0;

	int initial_cat = 0;
	if (last_conn) {
		const bool is_single = (MP().GetServerMode() == static_cast<uint8_t>(Multiplayer::ServerMode::SINGLE_GAME));
		initial_cat = last_in_lobby ? 2 : (is_single ? 0 : 1);
		if (initial_cat == 1) MP().RequestLobbyList(MP().GetActiveEndpoint());
	}
	sidebar->SetIndex(initial_cat);
	SyncContentLayout(static_cast<MpCategory>(initial_cat), MpSubView::CategoryRoot, 0);
	SetFocusZone(FocusZone::Sidebar);
	status_window->Refresh();
}

void Scene_Multiplayer::SyncContentLayout(MpCategory cat, MpSubView sub, int cursor) {
	main_window->SetView(cat, sub, cursor);
	auto btns = main_window->BuildButtonBar();
	const bool has_btns = !btns.empty();
	const int want_h = has_btns ? (kBodyH - kButtonBarH) : kBodyH;
	if (main_window->GetHeight() != want_h) { main_window->SetHeight(want_h); main_window->Refresh(); }
	button_bar->SetVisible(has_btns);
	button_bar->SetButtons(std::move(btns), 0);
}

void Scene_Multiplayer::SetFocusZone(FocusZone z) {
	focus_zone = z;
	sidebar->SetActive(z == FocusZone::Sidebar);
	main_window->SetActive(z == FocusZone::Content);
	button_bar->SetActive(z == FocusZone::Buttons);
	sidebar->UpdateCursorRect(); main_window->UpdateCursorRect(); button_bar->UpdateCursorRect();
	RefreshActiveHelp();
}

void Scene_Multiplayer::OpenSubView(MpSubView sub) {
	if (main_window->GetCategory() == MpCategory::Room && main_window->GetSubView() == MpSubView::CategoryRoot) {
		saved_room_cursor = std::max(0, main_window->GetIndex());
	}
	SyncContentLayout(main_window->GetCategory(), sub, 0);
	SetFocusZone(main_window->HasItems() ? FocusZone::Content : (button_bar->HasButtons() ? FocusZone::Buttons : FocusZone::Sidebar));
}

void Scene_Multiplayer::CloseSubView() {
	const MpCategory cat = main_window->GetCategory();
	if (main_window->GetSubView() == MpSubView::CategoryRoot) { SetFocusZone(FocusZone::Sidebar); return; }
	SyncContentLayout(cat, MpSubView::CategoryRoot, (cat == MpCategory::Room) ? saved_room_cursor : 0);
	SetFocusZone(main_window->HasItems() ? FocusZone::Content : FocusZone::Sidebar);
}

void Scene_Multiplayer::RefreshActiveHelp() {
	const bool allow_help = (feedback_frames == 0 && mode == Mode::Main);
	sidebar->SetHelpWindow(allow_help && focus_zone == FocusZone::Sidebar ? help_window.get() : nullptr);
	main_window->SetHelpWindow(allow_help && focus_zone == FocusZone::Content ? help_window.get() : nullptr);
	button_bar->SetHelpWindow(allow_help && focus_zone == FocusZone::Buttons ? help_window.get() : nullptr);
	if (!allow_help) return;
	if (focus_zone == FocusZone::Sidebar) sidebar->UpdateHelp();
	else if (focus_zone == FocusZone::Content) main_window->UpdateHelp();
	else button_bar->UpdateHelp();
}

void Scene_Multiplayer::ShowFeedback(std::string msg) {
	if (help_window) help_window->SetText(std::move(msg));
	feedback_frames = 140;
	RefreshActiveHelp();
}

void Scene_Multiplayer::OpenPopup(Mode m, std::vector<std::string> items, std::string help_text) {
	mode = m;
	popup_actions = items;
	sidebar->SetActive(false); main_window->SetActive(false); button_bar->SetActive(false);
	popup_window = std::make_unique<Window_Command>(std::move(items), -1);
	popup_window->SetX(Player::menu_offset_x + (MENU_WIDTH - popup_window->GetWidth()) / 2);
	popup_window->SetY(Player::menu_offset_y + (MENU_HEIGHT - popup_window->GetHeight()) / 2);
	popup_window->SetZ(Priority_Window + 30);
	popup_window->SetActive(true);
	if (help_window) help_window->SetText(std::move(help_text));
}

void Scene_Multiplayer::OpenServerActionMenu(const Window_Multiplayer::ServerEntry& srv) {
	if (MP().IsConnected() || MP().IsConnecting()) {
		PlaySe(Game_System::SFX_Buzzer); ShowFeedback("Disconnect first before managing servers."); return;
	}
	action_server = srv;
	OpenPopup(Mode::ServerAction, {"Connect", "Probe", "Edit", "Delete", "Cancel"}, srv.endpoint);
}

void Scene_Multiplayer::OpenPlayerActionMenu(uint32_t player_id, const std::string& player_name, uint8_t role, bool is_muted) {
	action_player_id = player_id;
	action_player_name = player_name;
	action_player_role = role;
	std::vector<std::string> items;
	if (Multiplayer::CanModerateRole(MP().IsLobbyHost(), MP().IsLobbyModerator(), role)) {
		items.push_back("Kick");
		items.push_back("Room Ban");
		items.push_back(is_muted ? "Unmute" : "Mute");
		if (MP().IsLobbyHost()) {
			items.push_back(role == static_cast<uint8_t>(Multiplayer::SenderRole::CoHost) ? "Remove Co-Host" : "Make Co-Host");
			items.push_back("Transfer Host");
		}
	}
	items.push_back("Block");
	items.push_back("Unblock");
	items.push_back("Report");
	items.push_back("Cancel");
	OpenPopup(Mode::PlayerAction, std::move(items), fmt::format("Player #{} {}", player_id, player_name));
}

void Scene_Multiplayer::OpenRoomCodeMenu() {
	std::vector<std::string> items = {main_window->IsShowingLobbyCode() ? "Hide Code" : "Reveal Code", "Copy Code"};
	if (MP().IsLobbyHost()) items.push_back("Rotate Code");
	items.push_back("Cancel");
	OpenPopup(Mode::RoomCodeAction, std::move(items), "Room Code");
}

void Scene_Multiplayer::OpenHostKeyMenu() {
	if (MP().GetLobbyHostKey().empty()) { PlaySe(Game_System::SFX_Buzzer); ShowFeedback("No Host Key available."); return; }
	std::vector<std::string> items = {main_window->IsShowingHostKey() ? "Hide Key" : "Reveal Key", "Copy Key"};
	if (!main_window->GetGmUrl(false).empty()) {
		items.push_back("Copy GM URL");
		items.push_back("Open Web GM");
	}
	items.push_back("Rotate Key");
	items.push_back("Cancel");
	OpenPopup(Mode::HostKeyAction, std::move(items), "Web GM Host Key");
}

void Scene_Multiplayer::OpenPresetMenu(bool is_edit_rules) {
	preset_is_edit_rules = is_edit_rules;
	popup_preset_ids.clear();
	std::vector<std::string> items;
	const auto& dyn = MP().GetRelayLimits().presets;
	if (!dyn.empty()) {
		for (const auto& pr : dyn) {
			items.push_back(pr.label.empty() ? pr.id : pr.label);
			popup_preset_ids.push_back(pr.id);
		}
	} else {
		items = {"All Enabled", "Co-op", "Minigames", "Chat Only", "All Disabled"};
		popup_preset_ids = {"all_enabled", "coop", "minigames", "chat_only", "all_disabled"};
	}
	items.push_back("Cancel");
	OpenPopup(Mode::PresetSelect, std::move(items), "Select Game Room policy preset");
}

void Scene_Multiplayer::OpenConfirmMenu(const std::string& label, const std::string& help_text, std::function<void()> on_confirm) {
	confirm_callback = std::move(on_confirm);
	OpenPopup(Mode::ConfirmAction, {label, "Cancel"}, help_text);
}

void Scene_Multiplayer::OpenTextEdit(std::string title, std::string initial, size_t max_chars,
	std::function<bool(const std::string&)> on_confirm, size_t max_bytes, bool mask_text)
{
	if (mode == Mode::TextEdit) return;
	text_on_confirm = std::move(on_confirm);
	mode = Mode::TextEdit;
	sidebar->SetActive(false); main_window->SetActive(false); button_bar->SetActive(false);
	text_window = std::make_unique<Window_MpTextInput>(
		Player::menu_offset_x + 8, Player::menu_offset_y + 80, MENU_WIDTH - 16, 80,
		title, initial, max_chars, max_bytes, mask_text);
	text_window->SetActive(true);
}

void Scene_Multiplayer::OpenNumberEdit(int cur_val, int min_val, int max_val, std::function<void(int)> on_confirm) {
	num_on_confirm = std::move(on_confirm); num_min = min_val; num_max = max_val; mode = Mode::NumberEdit;
	sidebar->SetActive(false); main_window->SetActive(false); button_bar->SetActive(false);
	const int digits = (max_val <= 0) ? 1 : (static_cast<int>(std::log10(max_val)) + 1);
	const int win_w = std::max(128, (digits + 1) * 12 + 16);
	number_window = std::make_unique<Window_NumberInput>(
		main_window->GetX() + main_window->GetWidth() / 2 - win_w / 2,
		main_window->GetY() + main_window->GetHeight() / 2 - 16, win_w, 32);
	number_window->SetMaxDigits(digits);
	number_window->SetNumber(Utils::Clamp(cur_val, min_val, max_val));
	number_window->SetZ(Priority_Window + 40); number_window->SetOpacity(255);
	number_window->SetActive(true); number_window->SetVisible(true);
	if (help_window) help_window->SetText(fmt::format("Input {} to {}", min_val, max_val));
}

void Scene_Multiplayer::ReturnToMain() {
	popup_window.reset(); text_window.reset(); number_window.reset();
	popup_actions.clear(); confirm_callback = nullptr; text_on_confirm = nullptr; num_on_confirm = nullptr;
	mode = Mode::Main;
	main_window->Refresh();
	auto btns = main_window->BuildButtonBar();
	button_bar->SetVisible(!btns.empty());
	if (!btns.empty()) button_bar->SetButtons(std::move(btns), std::max(0, button_bar->GetIndex()));
	SetFocusZone(focus_zone);
}

void Scene_Multiplayer::vUpdate() {
	if (!status_window || !sidebar || !main_window || !button_bar || !help_window) {
		return;
	}
	status_window->Update();
	help_window->Update();
	if (feedback_frames > 0 && --feedback_frames == 0) RefreshActiveHelp();

	const auto& ap = MP().GetAuthPrompt();
	if (ap.rev != last_auth_prompt_rev && ap.kind != Multiplayer::ClientManager::AuthPrompt::Kind::None && mode != Mode::TextEdit) {
		last_auth_prompt_rev = ap.rev;
		const auto kind = ap.kind; const std::string target = ap.target; const std::string msg = ap.message;
		MP().ClearAuthPrompt();
		OpenTextEdit(msg.empty() ? "Password Required" : msg, "", 64, [this, kind, target](const std::string& pw) {
			if (pw.empty()) { pending_nav = MpPendingNav::None; return true; }
			if (kind == Multiplayer::ClientManager::AuthPrompt::Kind::ServerPassword) {
				pending_nav = MpPendingNav::ToGamesOnConnect;
				MP().ConnectTo(target, pw, true);
				ShowFeedback("Connecting to " + target + "...");
			} else {
				pending_nav = MpPendingNav::ToRoomOnJoin;
				MP().JoinLobbyOn(MP().GetActiveEndpoint(), target, pw);
				ShowFeedback("Joining '" + target + "'...");
			}
			return true;
		}, 64, true);
	}

	const bool conn = MP().IsConnected();
	const bool connecting = MP().IsConnecting();
	const bool in_lobby = MP().IsInLobby();
	const bool is_single = (MP().GetServerMode() == static_cast<uint8_t>(Multiplayer::ServerMode::SINGLE_GAME));
	const uint32_t lr = MP().GetLobbyListRevision();
	const uint32_t sr = MP().GetLobbyStateRevision();
	const uint32_t mr = MP().GetLobbyMembersRevision();
	const uint32_t pr = MP().GetPartyStateRevision();
	const uint32_t rr = MP().GetRoomReportsRevision();
	const uint32_t modr = MP().GetRoomModeRevision();
	const uint32_t prbr = MP().GetServerProbeRevision();
	const size_t peer_cnt = MP().GetPeerCount();
	const int32_t room_id = MP().GetRoomId();

	const bool state_changed = (conn != last_conn) || (connecting != last_connecting) || (in_lobby != last_in_lobby);
	const bool rev_changed = (lr != last_lobby_list_rev) || (sr != last_lobby_state_rev) || (mr != last_members_rev)
		|| (pr != last_party_rev) || (rr != last_reports_rev) || (modr != last_mode_rev) || (prbr != last_probe_rev);
	const bool peers_changed = (peer_cnt != last_peer_count) || (room_id != last_room_id);

	last_conn = conn; last_connecting = connecting; last_in_lobby = in_lobby;
	last_lobby_list_rev = lr; last_lobby_state_rev = sr; last_members_rev = mr;
	last_party_rev = pr; last_reports_rev = rr; last_mode_rev = modr; last_probe_rev = prbr;
	last_peer_count = peer_cnt; last_room_id = room_id;

	const MpCategory cat = sidebar->SelectedCategory();
	const MpSubView sub = main_window->GetSubView();
	const bool invalid_subview =
		(!conn && !connecting && (sub == MpSubView::CreateGame || sub == MpSubView::RoomPlayers || sub == MpSubView::RoomInfo || sub == MpSubView::RoomRules || sub == MpSubView::RoomParty || sub == MpSubView::RoomReports || sub == MpSubView::RoomMaps))
		|| (conn && !in_lobby && (sub == MpSubView::RoomPlayers || sub == MpSubView::RoomInfo || sub == MpSubView::RoomRules || sub == MpSubView::RoomParty || sub == MpSubView::RoomReports || sub == MpSubView::RoomMaps))
		|| ((sub == MpSubView::RoomReports || sub == MpSubView::RoomMaps) && !MP().IsLobbyModerator());

	if (invalid_subview && (state_changed || rev_changed)) {
		if (mode != Mode::Main) ReturnToMain();
		SyncContentLayout(cat, MpSubView::CategoryRoot, 0);
		SetFocusZone(FocusZone::Sidebar);
		ShowFeedback(!conn && !connecting ? "Disconnected from server." : "Room closed or role changed.");
	} else if (mode == Mode::Main) {
		if (pending_nav == MpPendingNav::ToGamesOnConnect && conn) {
			pending_nav = MpPendingNav::None;
			if (in_lobby) {
				sidebar->SetIndex(static_cast<int>(MpCategory::Room));
				SyncContentLayout(MpCategory::Room, MpSubView::CategoryRoot, 0);
			} else if (!is_single) {
				MP().RequestLobbyList(MP().GetActiveEndpoint());
				sidebar->SetIndex(static_cast<int>(MpCategory::Games));
				SyncContentLayout(MpCategory::Games, MpSubView::CategoryRoot, 0);
			}
			sidebar->Refresh(); SetFocusZone(FocusZone::Sidebar);
		} else if (pending_nav == MpPendingNav::ToRoomOnJoin && conn && in_lobby) {
			pending_nav = MpPendingNav::None;
			sidebar->SetIndex(static_cast<int>(MpCategory::Room)); sidebar->Refresh();
			SyncContentLayout(MpCategory::Room, MpSubView::CategoryRoot, 0);
			SetFocusZone(FocusZone::Sidebar);
		} else if (state_changed || rev_changed || peers_changed) {
			sidebar->Refresh();
			if (sub == MpSubView::RoomRules && main_window->IsEditRulesDirty()) {
				ShowFeedback("Room rules updated externally; Apply or Cancel.");
			} else if (sub == MpSubView::CategoryRoot && (cat == MpCategory::Servers || cat == MpCategory::Games || cat == MpCategory::Room)) {
				SyncContentLayout(cat, MpSubView::CategoryRoot, std::max(0, main_window->GetIndex()));
			} else if (sub != MpSubView::CreateGame && sub != MpSubView::ServerEdit) {
				main_window->Refresh();
			}
		}
	}

	if (state_changed || rev_changed || peers_changed || ++status_refresh_tick >= 30) {
		status_refresh_tick = 0; status_window->Refresh();
	}

	switch (mode) {
		case Mode::Main: UpdateMain(); break;
		case Mode::TextEdit: UpdateTextEdit(); break;
		case Mode::NumberEdit: UpdateNumberEdit(); break;
		default: UpdatePopup(); break;
	}
}

void Scene_Multiplayer::UpdateMain() {
	if (Input::IsTriggered(Input::MOUSE_LEFT)) {
		Point mp = Input::GetMousePosition();
		auto in_win = [&](const Window_Base& w) {
			return w.IsVisible() && mp.x >= w.GetX() && mp.x < w.GetX() + w.GetWidth() && mp.y >= w.GetY() && mp.y < w.GetY() + w.GetHeight();
		};
		if (in_win(*sidebar) && focus_zone != FocusZone::Sidebar) SetFocusZone(FocusZone::Sidebar);
		else if (in_win(*button_bar) && button_bar->HasButtons() && focus_zone != FocusZone::Buttons) SetFocusZone(FocusZone::Buttons);
		else if (in_win(*main_window) && main_window->HasItems() && !main_window->IsListLocked() && focus_zone != FocusZone::Content) SetFocusZone(FocusZone::Content);
	}

	const MpCategory cat = sidebar->SelectedCategory();
	const MpSubView sub = main_window->GetSubView();

	if (focus_zone == FocusZone::Sidebar) {
		const int prev_cat = sidebar->GetIndex();
		sidebar->Update(); main_window->Update(); button_bar->Update();
		if (sidebar->GetIndex() != prev_cat) {
			pending_nav = MpPendingNav::None;
			SyncContentLayout(sidebar->SelectedCategory(), MpSubView::CategoryRoot, 0);
			RefreshActiveHelp();
		}
		if (Input::IsTriggered(Input::CANCEL)) {
			PlaySe(Game_System::SFX_Cancel); pending_nav = MpPendingNav::None;
			if (Player::player_config.settings_autosave.Get()) Scene_Settings::SaveConfig(true);
			Scene::Pop(); return;
		}
		if (Input::IsTriggered(Input::DECISION) || Input::IsTriggered(Input::RIGHT)) {
			const bool is_single = (MP().GetServerMode() == static_cast<uint8_t>(Multiplayer::ServerMode::SINGLE_GAME));
			if (cat == MpCategory::Games && (!MP().IsConnected() || is_single)) {
				PlaySe(Game_System::SFX_Buzzer);
				ShowFeedback(is_single ? "Single-game server (use Servers to Disconnect)." : "Connect to a server first."); return;
			}
			if (cat == MpCategory::Room && !MP().IsInLobby()) {
				PlaySe(Game_System::SFX_Buzzer); ShowFeedback("Join or create a Game Room first."); return;
			}
			if (main_window->IsListLocked() && button_bar->HasButtons()) { PlaySe(Game_System::SFX_Cursor); SetFocusZone(FocusZone::Buttons); }
			else if (main_window->HasItems()) { PlaySe(Game_System::SFX_Decision); SetFocusZone(FocusZone::Content); }
			else if (button_bar->HasButtons()) { PlaySe(Game_System::SFX_Cursor); SetFocusZone(FocusZone::Buttons); }
			else PlaySe(Game_System::SFX_Buzzer);
		}
		return;
	}

	if (focus_zone == FocusZone::Buttons) {
		sidebar->Update(); main_window->Update(); button_bar->Update();
		if (Input::IsTriggered(Input::UP)) {
			PlaySe(Game_System::SFX_Cursor);
			int last_sel = main_window->LastSelectableIndex();
			if (!main_window->IsListLocked() && last_sel >= 0) { main_window->SetIndex(last_sel); SetFocusZone(FocusZone::Content); }
			else SetFocusZone(FocusZone::Sidebar);
			return;
		}
		if (Input::IsTriggered(Input::DOWN)) {
			PlaySe(Game_System::SFX_Cursor);
			int first_sel = main_window->FirstSelectableIndex();
			if (!main_window->IsListLocked() && first_sel >= 0) { main_window->SetIndex(first_sel); main_window->SetTopRow(0); SetFocusZone(FocusZone::Content); }
			else SetFocusZone(FocusZone::Sidebar);
			return;
		}
		if (Input::IsTriggered(Input::CANCEL)) { PlaySe(Game_System::SFX_Cancel); CloseSubView(); return; }
		if (Input::IsTriggered(Input::DECISION)) { button_bar->ActivateSelected(); status_window->Refresh(); sidebar->Refresh(); }
		return;
	}

	const int first_sel = main_window->FirstSelectableIndex();
	const int last_sel = main_window->LastSelectableIndex();
	const int prev_idx = main_window->GetIndex();
	if (button_bar->HasButtons() && last_sel >= 0 && prev_idx == last_sel && Input::IsTriggered(Input::DOWN)) {
		PlaySe(Game_System::SFX_Cursor); SetFocusZone(FocusZone::Buttons); return;
	}
	if (button_bar->HasButtons() && first_sel >= 0 && prev_idx == first_sel && Input::IsTriggered(Input::UP)) {
		PlaySe(Game_System::SFX_Cursor); SetFocusZone(FocusZone::Buttons); return;
	}
	sidebar->Update(); main_window->Update(); button_bar->Update();
	if (main_window->IsHeaderRow(main_window->GetIndex())) {
		main_window->SnapOffHeader(main_window->GetIndex() < prev_idx ? -1 : 1);
	}
	if (main_window->GetIndex() != prev_idx && feedback_frames == 0) main_window->UpdateHelp();
	if (Input::IsTriggered(Input::CANCEL)) { PlaySe(Game_System::SFX_Cancel); CloseSubView(); return; }
	if (sub == MpSubView::CategoryRoot && !main_window->HasStepOnSelected() && Input::IsTriggered(Input::LEFT)) {
		PlaySe(Game_System::SFX_Cursor); SetFocusZone(FocusZone::Sidebar); return;
	}
	int dir = Input::IsRepeated(Input::RIGHT) ? 1 : (Input::IsRepeated(Input::LEFT) ? -1 : 0);
	if (dir != 0 && main_window->HasStepOnSelected()) {
		main_window->StepSelected(dir);
		auto btns = main_window->BuildButtonBar();
		if (!btns.empty()) button_bar->SetButtons(std::move(btns), std::max(0, button_bar->GetIndex()));
		status_window->Refresh(); return;
	}
	if (Input::IsTriggered(Input::DECISION)) {
		main_window->ActivateSelected();
		auto btns = main_window->BuildButtonBar();
		button_bar->SetVisible(!btns.empty());
		if (!btns.empty()) button_bar->SetButtons(std::move(btns), std::max(0, button_bar->GetIndex()));
		status_window->Refresh(); sidebar->Refresh();
	}
}

void Scene_Multiplayer::UpdatePopup() {
	popup_window->Update();
	if (Input::IsTriggered(Input::CANCEL)) { PlaySe(Game_System::SFX_Cancel); ReturnToMain(); return; }
	if (!Input::IsTriggered(Input::DECISION)) return;

	const int ch = popup_window->GetIndex();
	const std::string action = (ch >= 0 && ch < static_cast<int>(popup_actions.size())) ? popup_actions[ch] : "Cancel";
	if (action == "Cancel") { PlaySe(Game_System::SFX_Cancel); ReturnToMain(); return; }

	if (mode == Mode::ConfirmAction) {
		auto fn = std::move(confirm_callback);
		ReturnToMain();
		if (fn) { PlaySe(Game_System::SFX_Decision); fn(); }
		return;
	}

	if (mode == Mode::PresetSelect) {
		std::string preset = (ch >= 0 && ch < static_cast<int>(popup_preset_ids.size())) ? popup_preset_ids[ch] : "coop";
		bool is_edit = preset_is_edit_rules;
		PlaySe(Game_System::SFX_Decision);
		ReturnToMain();
		main_window->ApplyPresetChoice(preset, is_edit);
		ShowFeedback("Preset applied: " + action);
		return;
	}

	if (mode == Mode::ServerAction) {
		if (action == "Connect") {
			pending_nav = MpPendingNav::ToGamesOnConnect;
			MP().ConnectTo(action_server.endpoint, action_server.password, true);
			ShowFeedback("Connecting to " + action_server.endpoint + "...");
		} else if (action == "Probe") {
			MP().ProbeServer(action_server.endpoint);
			ShowFeedback("Probing " + action_server.endpoint + "...");
		} else if (action == "Edit") {
			ReturnToMain(); main_window->BeginEditServer(action_server); OpenSubView(MpSubView::ServerEdit); return;
		} else if (action == "Delete") {
			int idx = action_server.saved_idx;
			std::string ep = action_server.endpoint;
			ReturnToMain();
			OpenConfirmMenu("Delete Server", "Remove " + ep + " from saved list?", [this, idx]() { main_window->DeleteServerEntry(idx); });
			return;
		}
		ReturnToMain(); return;
	}

	if (mode == Mode::RoomCodeAction) {
		if (action == "Reveal Code" || action == "Hide Code") main_window->ToggleShowLobbyCode();
		else if (action == "Copy Code") {
			if (DisplayUi && !MP().GetCurrentLobby().code.empty()) DisplayUi->WriteClipboard(MP().GetCurrentLobby().code);
			ShowFeedback("Copied room code.");
		} else if (action == "Rotate Code") {
			ReturnToMain();
			OpenConfirmMenu("Rotate Code", "Invalidate current room code?", [this]() {
				Multiplayer::MsgLobbyUpdateSettings req; req.field_mask = Multiplayer::SET_MASK_ROTATE_CODE;
				MP().UpdateLobbySettings(req, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { ShowFeedback(ok ? "Room code rotated." : std::string(msg)); });
			});
			return;
		}
		ReturnToMain(); return;
	}

	if (mode == Mode::HostKeyAction) {
		if (action == "Reveal Key" || action == "Hide Key") main_window->ToggleShowHostKey();
		else if (action == "Copy Key") {
			if (DisplayUi) DisplayUi->WriteClipboard(MP().GetLobbyHostKey());
			ShowFeedback("Copied Host Key.");
		} else if (action == "Copy GM URL") {
			std::string u = main_window->GetGmUrl(false);
			if (DisplayUi && !u.empty()) { DisplayUi->WriteClipboard(u); ShowFeedback("Copied GM URL."); }
		} else if (action == "Open Web GM") {
			std::string base = main_window->GetGmUrl(false);
			std::string full = main_window->GetGmUrl(true);
			if (!base.empty() && Multiplayer::IsHttpUrl(base) && DisplayUi) {
				if (DisplayUi->OpenURL(full)) {
					ShowFeedback(base.rfind("http://", 0) == 0 ? "WARNING: Opened HTTP Web GM (pre-filled)." : "Opened Web GM (pre-filled).");
				} else {
					DisplayUi->WriteClipboard(base);
					ShowFeedback("Could not open browser; copied GM URL.");
				}
			}
		} else if (action == "Rotate Key") {
			ReturnToMain();
			OpenConfirmMenu("Rotate Host Key", "Log out existing Web GM host sessions?", [this]() {
				Multiplayer::MsgLobbyUpdateSettings req; req.field_mask = Multiplayer::SET_MASK_ROTATE_HOST_KEY;
				MP().UpdateLobbySettings(req, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { ShowFeedback(ok ? "Host Key rotated." : std::string(msg)); });
			});
			return;
		}
		ReturnToMain(); return;
	}

	if (mode == Mode::PlayerAction) {
		uint32_t pid = action_player_id;
		std::string pname = action_player_name;
		auto fb = [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
			ShowFeedback(ok ? "Action applied." : std::string(msg));
		};
		if (action == "Room Ban") {
			ReturnToMain();
			OpenConfirmMenu("Ban " + pname, fmt::format("Ban #{} from this Game Room?", pid), [pid, fb]() {
				Multiplayer::MsgGameModPlayer gm; gm.target_player_id = pid; gm.action = Multiplayer::MOD_ACTION_BAN;
				MP().SendGameModPlayer(gm, fb);
			});
			return;
		} else if (action == "Transfer Host") {
			ReturnToMain();
			OpenConfirmMenu("Transfer Host", fmt::format("Give Game Host ownership to #{} {}?", pid, pname), [pid, fb]() {
				Multiplayer::MsgGameModPlayer gm; gm.target_player_id = pid; gm.action = Multiplayer::MOD_ACTION_TRANSFER_HOST;
				MP().SendGameModPlayer(gm, fb);
			});
			return;
		} else if (action == "Kick" || action == "Mute" || action == "Unmute"
			|| action == "Make Co-Host" || action == "Remove Co-Host") {
			Multiplayer::MsgGameModPlayer gm; gm.target_player_id = pid;
			if (action == "Kick") gm.action = Multiplayer::MOD_ACTION_KICK;
			else if (action == "Mute") gm.action = Multiplayer::MOD_ACTION_MUTE;
			else if (action == "Unmute") gm.action = Multiplayer::MOD_ACTION_UNMUTE;
			else if (action == "Make Co-Host") gm.action = Multiplayer::MOD_ACTION_SET_COHOST;
			else gm.action = Multiplayer::MOD_ACTION_REMOVE_COHOST;
			MP().SendGameModPlayer(gm, fb);
		} else if (action == "Block" || action == "Unblock") {
			Multiplayer::MsgBlockOp bo; bo.action = (action == "Block") ? Multiplayer::BLOCK_OP_BLOCK : Multiplayer::BLOCK_OP_UNBLOCK; bo.target_player_id = pid;
			MP().SendBlockOp(bo, fb);
		} else if (action == "Report") {
			ReturnToMain();
			OpenTextEdit("Report " + action_player_name + " (reason)", "", 160, [this, pid, fb](const std::string& reason) {
				if (!reason.empty()) MP().SendReportSubmit(pid, 0, reason, fb);
				return true;
			}, 256, false);
			return;
		}
		ReturnToMain(); return;
	}
}

void Scene_Multiplayer::UpdateNumberEdit() {
	number_window->Update();
	if (Input::IsTriggered(Input::CANCEL)) { PlaySe(Game_System::SFX_Cancel); ReturnToMain(); return; }
	if (!Input::IsTriggered(Input::DECISION)) return;
	if (num_on_confirm) num_on_confirm(Utils::Clamp(number_window->GetNumber(), num_min, num_max));
	PlaySe(Game_System::SFX_Decision); ReturnToMain();
}

void Scene_Multiplayer::UpdateTextEdit() {
	text_window->Update();
	if (text_window->IsCancelled()) { ReturnToMain(); return; }
	if (!text_window->IsConfirmed()) return;
	Window_MpTextInput* prev = text_window.get();
	const bool ok = text_on_confirm ? text_on_confirm(text_window->GetText()) : true;
	if (text_window.get() != prev) return;
	if (!ok) { text_window->Reopen(); return; }
	ReturnToMain();
}
