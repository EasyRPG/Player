#ifndef EP_WINDOW_MULTIPLAYER_H
#define EP_WINDOW_MULTIPLAYER_H

#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "font.h"
#include "window_base.h"
#include "window_selectable.h"
#include "multiplayer/net_address.h"
#include "multiplayer/protocol.h"
#include "multiplayer/text_input_buffer.h"

enum class MpCategory : int {
	Servers = 0,
	Games = 1,
	Room = 2,
	Options = 3,
};

enum class MpSubView {
	CategoryRoot = 0,
	ServerEdit,
	CreateGame,
	RoomPlayers,
	RoomInfo,
	RoomRules,
	RoomParty,
	RoomReports,
	RoomMaps,
};

enum class MpPendingNav {
	None = 0,
	ToGamesOnConnect,
	ToRoomOnJoin,
};

class Window_MultiplayerStatus final : public Window_Base {
public:
	Window_MultiplayerStatus(int ix, int iy, int iwidth, int iheight);
	void Refresh();

private:
	std::string last_sig;
};

class Window_MpSidebar final : public Window_Selectable {
public:
	Window_MpSidebar(int ix, int iy, int iwidth, int iheight);

	void Refresh();
	void Update() override;
	void UpdateCursorRect() override;
	void UpdateHelp() override;

	MpCategory SelectedCategory() const { return static_cast<MpCategory>(std::max(0, index)); }
};

class Window_MpButtonBar final : public Window_Selectable {
public:
	struct ButtonDef {
		std::string label;
		std::string help;
		Font::SystemColor color = Font::ColorDefault;
		bool enabled = true;
		std::function<void()> on_ok;
	};

	Window_MpButtonBar(int ix, int iy, int iwidth, int iheight);

	void SetButtons(std::vector<ButtonDef> defs, int initial_idx = 0);
	void Refresh();
	void Update() override;
	void UpdateCursorRect() override;
	void UpdateHelp() override;

	bool HasButtons() const { return !buttons.empty(); }
	bool ActivateSelected();

private:
	std::vector<ButtonDef> buttons;
};

class Window_Multiplayer : public Window_Selectable {
public:
	struct ServerEntry {
		std::string title;
		std::string endpoint;
		std::string password;
		int saved_idx = -1;
	};

	struct MenuRow {
		std::string label;
		std::string value;
		std::string help;
		Font::SystemColor label_color = Font::ColorDefault;
		bool enabled = true;
		bool has_step = false;
		std::function<void()> on_ok;
		std::function<void(int dir)> on_step;
		bool is_header = false;
	};

	struct HostCallbacks {
		std::function<void(const std::string&, const std::string&, size_t, size_t, bool, std::function<bool(const std::string&)>)> edit_text;
		std::function<void(int, int, int, std::function<void(int)>)> edit_num;
		std::function<void(const ServerEntry&)> server_menu;
		std::function<void(uint32_t, const std::string&, uint8_t, bool)> player_menu;
		std::function<void()> room_code_menu;
		std::function<void()> host_key_menu;
		std::function<void(bool)> preset_menu;
		std::function<void(const std::string&, const std::string&, std::function<void()>)> confirm_action;
		std::function<void(MpSubView)> open_subview;
		std::function<void()> close_subview;
		std::function<void(MpPendingNav)> set_pending_nav;
		std::function<void(std::string)> feedback;
		std::function<void()> refresh_chrome;
	};

	Window_Multiplayer(int ix, int iy, int iwidth, int iheight, HostCallbacks callbacks);

	void Refresh();
	void UpdateCursorRect() override;
	void UpdateHelp() override;

	void SetView(MpCategory cat, MpSubView sub, int cursor_idx = 0);
	MpCategory GetCategory() const { return category; }
	MpSubView GetSubView() const { return subview; }

	bool HasItems() const;
	bool IsListLocked() const;
	bool IsEditRulesDirty() const { return edit_rules_dirty; }
	int FirstSelectableIndex() const;
	int LastSelectableIndex() const;
	bool IsHeaderRow(int idx) const;
	void SnapOffHeader(int dir);
	bool HasStepOnSelected() const;

	bool ActivateSelected();
	bool StepSelected(int dir);

	void BeginAddServer();
	void BeginEditServer(const ServerEntry& srv);
	void DeleteServerEntry(int saved_idx);
	void PromptDirectConnect();
	void PromptJoinByCode();
	void PromptJoinLobby(const std::string& target, const std::string& title, bool locked, bool fp_mismatch);

	void ToggleShowLobbyCode() { show_lobby_code = !show_lobby_code; }
	bool IsShowingLobbyCode() const { return show_lobby_code; }
	void ToggleShowHostKey() { show_host_key = !show_host_key; }
	bool IsShowingHostKey() const { return show_host_key; }
	std::string GetGmUrl(bool with_credentials = false) const;
	void ClearCreateDraft();
	void ApplyPresetChoice(const std::string& preset, bool is_edit_rules);

	std::vector<Window_MpButtonBar::ButtonDef> BuildButtonBar();

private:
	void AddHeader(std::string label);
	void RebuildRows();
	void DrawRow(int idx);
	std::vector<ServerEntry> BuildServers();
	bool SaveServerDraft(std::string& out_err);
	void AppendRulesRows(Multiplayer::RoomPolicy& pol, bool can_edit, bool mark_dirty);

	HostCallbacks cb;
	MpCategory category = MpCategory::Servers;
	MpSubView subview = MpSubView::CategoryRoot;

	std::vector<MenuRow> visible_rows;
	std::vector<Multiplayer::SavedServerEntry> saved_list;
	std::string empty_notice;
	int locked_active_idx = -1;

	int draft_srv_idx = -1;
	std::string draft_srv_name;
	std::string draft_srv_ep;
	std::string draft_srv_pw;

	// Local CreateGame draft fields (never mutate global config on Cancel).
	std::string create_name;
	std::string create_game_name;
	bool create_public = true;
	bool create_share_code = true;
	int create_max_players = 10;
	std::string create_preset = "coop";
	std::string edit_preset = "coop";
	std::string create_password;
	std::string create_topic;

	// Games browser search / filter / pagination.
	std::string games_search;
	bool games_filter_this_game = false;
	uint16_t games_offset = 0;
	static constexpr uint16_t kGamesPageSize = 25;

	std::string join_target;
	bool show_lobby_code = false;
	bool show_host_key = false;
	bool edit_rules_dirty = false;
};

class Window_MpTextInput : public Window_Base {
public:
	Window_MpTextInput(int ix, int iy, int iwidth, int iheight, std::string title, std::string initial, size_t max_chars, size_t max_bytes = 0, bool mask_text = false);
	~Window_MpTextInput() override;

	void Update() override;
	void Refresh();

	bool IsConfirmed() const { return confirmed; }
	bool IsCancelled() const { return cancelled; }
	void Reopen() { confirmed = false; cancelled = false; input_buf.RecomputeWidths(*Font::Default()); dirty = true; ime_dirty = true; Refresh(); }
	std::string GetText() const;

private:
	enum class FocusArea { TextBox = 0, ActionBar = 1, KeyboardGrid = 2 };

	void Cancel();
	void CloseOverlay();
	void SyncImeBounds();
	void RepositionForKeyboard();
	void ToggleKeyboard();
	void ActivateActionButton(int btn_idx);
	void ActivateKeyboardKey(int row, int col);

	std::string title;
	Multiplayer::TextInputBuffer input_buf;
	uint32_t overlay_token = 0;
	bool dirty = true;
	bool ime_dirty = true;
	bool confirmed = false;
	bool cancelled = false;
	bool keyboard_open = false;
	bool kb_upper = false;
	FocusArea focus_area = FocusArea::TextBox;
	int action_idx = 0;
	int kb_row = 0;
	int kb_col = 0;
};

#endif // EP_WINDOW_MULTIPLAYER_H
