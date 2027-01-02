#include "window_multiplayer.h"
#include "multiplayer/ui/scene_mp_internal.h"
#include "baseui.h"
#include "color.h"
#include "game_config.h"
#include "game_system.h"
#include "input.h"
#include "multiplayer/mp_client.h"
#include "multiplayer/net_address.h"
#include "multiplayer/whitelist.h"
#include "player.h"
#include "scene_settings.h"
#include "text.h"
#include "utils.h"
#include <algorithm>
#include <fmt/format.h>

using namespace scene_mp_internal;

namespace {
std::string BuildGmUrl(std::string_view endpoint) {
	const auto& info = MP().GetServerInfo();
	return Multiplayer::ResolveGmUrl(endpoint, info.gm_url, info.server_features, Multiplayer::IsEndpointTls(endpoint));
}

const char* BadgeFontName(int font) {
	switch (font) { case 0: return "Font 1"; case 1: return "Font 2"; default: return "ChatFont"; }
}

const char* RoleTag(uint8_t role) {
	if (role == static_cast<uint8_t>(Multiplayer::SenderRole::GameHost)) return "[HOST]";
	if (role == static_cast<uint8_t>(Multiplayer::SenderRole::CoHost)) return "[CO]";
	if (role == static_cast<uint8_t>(Multiplayer::SenderRole::RelayAdmin)) return "[OP]";
	return "";
}

bool ValidateNumericRuleCsv(std::string_view sv, std::string& err) {
	err.clear();
	for (const auto& tok_raw : Multiplayer::ParseEscapedCsv(sv, false)) {
		std::string_view t = tok_raw;
		if (!t.empty() && t.front() == '!') t = Utils::TrimWhitespace(t.substr(1));
		if (t == "*") continue;
		size_t dash = t.find('-');
		if (dash != std::string_view::npos) {
			if (t.find('-', dash + 1) != std::string_view::npos) { err = "Invalid range: " + tok_raw; return false; }
			uint32_t a = 0, b = 0;
			if (!Multiplayer::ParseStrictUint32(Utils::TrimWhitespace(t.substr(0, dash)), a)
				|| !Multiplayer::ParseStrictUint32(Utils::TrimWhitespace(t.substr(dash + 1)), b)
				|| a == 0 || b == 0) {
				err = "Invalid range (named tokens not allowed): " + tok_raw;
				return false;
			}
			continue;
		}
		uint32_t v = 0;
		if (!Multiplayer::ParseStrictUint32(t, v) || v == 0) {
			err = "Invalid numeric ID (named tokens not allowed): " + tok_raw;
			return false;
		}
	}
	return true;
}
} // namespace

// --- Window_MpSidebar ---

Window_MpSidebar::Window_MpSidebar(int ix, int iy, int iwidth, int iheight)
	: Window_Selectable(ix, iy, iwidth, iheight)
{
	column_max = 1; item_max = 4; index = 0; SetOy(0);
	SetContents(Bitmap::Create(width - 16, item_max * menu_item_height));
	Refresh();
}

void Window_MpSidebar::Refresh() {
	contents->Clear();
	auto sys = Cache::SystemOrBlack();
	const bool connected = MP().IsConnected();
	const bool connecting = MP().IsConnecting();
	const bool in_lobby = MP().IsInLobby();
	const bool is_single = (MP().GetServerMode() == static_cast<uint8_t>(Multiplayer::ServerMode::SINGLE_GAME));
	struct SideItem { const char* label; bool enabled; bool locked; };
	const SideItem items[4] = {
		{ "Servers", true, connected || connecting },
		{ "Games", connected && !is_single, connected && in_lobby && !is_single },
		{ "Room", connected && in_lobby, false },
		{ "Options", true, false },
	};
	for (int i = 0; i < 4; ++i) {
		Rect r = GetItemRect(i); contents->ClearRect(r);
		Font::SystemColor col = !items[i].enabled ? Font::ColorDisabled : (items[i].locked ? Font::ColorCritical : Font::ColorDefault);
		contents->TextDraw(r.x, r.y, col, items[i].label);
		if (items[i].locked) DrawMpIcon(*contents, r.x + r.width - Multiplayer::kMpExFontCellSize, r.y, r.height, *sys, Multiplayer::MpIcon::Lock);
	}
	UpdateCursorRect();
}

void Window_MpSidebar::UpdateCursorRect() {
	if (index < 0 || index >= item_max) { SetCursorRect(Rect()); return; }
	Window_Selectable::UpdateCursorRect();
}

void Window_MpSidebar::UpdateHelp() {
	if (!active || !help_window) return;
	const bool connected = MP().IsConnected();
	const bool connecting = MP().IsConnecting();
	const bool in_lobby = MP().IsInLobby();
	const bool is_single = (MP().GetServerMode() == static_cast<uint8_t>(Multiplayer::ServerMode::SINGLE_GAME));
	switch (SelectedCategory()) {
		case MpCategory::Servers:
			help_window->SetText((connected || connecting) ? "Connected (Disconnect below to edit servers)" : "Enter: Connect, probe, add, or edit servers");
			break;
		case MpCategory::Games:
			help_window->SetText(is_single ? "Single-game server (use Servers to Disconnect)" : (in_lobby ? "Leave current game to switch" : "Browse, filter, join, or create Game Rooms"));
			break;
		case MpCategory::Room:
			help_window->SetText(in_lobby ? "Players, info, rules, party, reports & map modes" : "Join or create a Game Room first");
			break;
		case MpCategory::Options:
			help_window->SetText("Nickname, chat, badges, privacy & sync settings");
			break;
	}
}

void Window_MpSidebar::Update() { Window_Selectable::Update(); if (active) UpdateHelp(); }

// --- Window_MpButtonBar ---

Window_MpButtonBar::Window_MpButtonBar(int ix, int iy, int iwidth, int iheight)
	: Window_Selectable(ix, iy, iwidth, iheight)
{
	SetContents(Bitmap::Create(width - 16, height - 16));
	item_max = 0; column_max = 1; active = false; index = -1; SetOy(0);
}

void Window_MpButtonBar::SetButtons(std::vector<ButtonDef> defs, int initial_idx) {
	buttons = std::move(defs);
	item_max = static_cast<int>(buttons.size());
	column_max = std::max(1, item_max);
	index = (item_max <= 0) ? -1 : std::clamp(initial_idx, 0, item_max - 1);
	SetOy(0);
	Refresh();
}

void Window_MpButtonBar::Refresh() {
	contents->Clear();
	auto font = Font::Default();
	for (int i = 0; i < item_max; ++i) {
		Rect rect = GetItemRect(i); contents->ClearRect(rect);
		const auto& b = buttons[i];
		Font::SystemColor col = b.enabled ? b.color : Font::ColorDisabled;
		std::string lbl = Multiplayer::EllipsizeUtf8(*font, b.label, std::max(12, rect.width));
		contents->TextDraw(rect.x + std::max(0, (rect.width - Text::GetSize(*font, lbl).width) / 2), rect.y, col, lbl);
	}
	UpdateCursorRect();
}

void Window_MpButtonBar::UpdateCursorRect() {
	if (!active || index < 0 || item_max <= 0) { SetCursorRect(Rect()); return; }
	Window_Selectable::UpdateCursorRect();
}

void Window_MpButtonBar::UpdateHelp() {
	if (!active || !help_window || index < 0 || index >= static_cast<int>(buttons.size())) return;
	help_window->SetText(buttons[index].help);
}

bool Window_MpButtonBar::ActivateSelected() {
	if (!active || index < 0 || index >= static_cast<int>(buttons.size())) return false;
	const auto& b = buttons[index];
	if (!b.enabled || !b.on_ok) { PlaySe(Game_System::SFX_Buzzer); return false; }
	auto fn = b.on_ok; fn(); return true;
}

void Window_MpButtonBar::Update() {
	Window_Base::Update();
	if (active && item_max > 0 && index >= 0) {
		if (item_max > 1) {
			if (Input::IsRepeated(Input::RIGHT)) { PlaySe(Game_System::SFX_Cursor); index = (index + 1) % item_max; }
			else if (Input::IsRepeated(Input::LEFT)) { PlaySe(Game_System::SFX_Cursor); index = (index - 1 + item_max) % item_max; }
		}
		UpdateHelp();
	}
	UpdateCursorRect();
}

// --- Window_Multiplayer ---

Window_Multiplayer::Window_Multiplayer(int ix, int iy, int iwidth, int iheight, HostCallbacks callbacks)
	: Window_Selectable(ix, iy, iwidth, iheight), cb(std::move(callbacks))
{
	column_max = 1; item_max = 0; index = 0; SetOy(0); active = false;
	Refresh();
}

void Window_Multiplayer::ClearCreateDraft() {
	create_password.clear();
	create_topic.clear();
}

void Window_Multiplayer::ApplyPresetChoice(const std::string& preset, bool is_edit_rules) {
	if (is_edit_rules) {
		MP().GetEditLobbyRules() = MP().PresetLobbyRules(preset, MP().GetRelayLimits());
		edit_preset = preset;
		edit_rules_dirty = true;
	} else {
		MP().GetDraftLobbyRules() = MP().PresetLobbyRules(preset, MP().GetRelayLimits());
		create_preset = preset;
	}
	Refresh();
}

void Window_Multiplayer::SetView(MpCategory cat, MpSubView sub, int cursor_idx) {
	if (subview == MpSubView::RoomInfo && sub != MpSubView::RoomInfo) { show_lobby_code = false; show_host_key = false; }
	if (sub == MpSubView::CreateGame && subview != MpSubView::CreateGame) {
		const auto& c = MP().GetConfig();
		create_name = c.lobby_name.Get();
		if (create_name.empty()) {
			std::string dn = MP().GetLocalDisplayName();
			create_name = (dn.empty() ? std::string("EasyRPG") : dn) + "'s Room";
		}
		create_game_name = MP().GetLocalGameFingerprint().game_name;
		create_public = c.lobby_public.Get();
		create_share_code = true;
		create_max_players = std::min<int>(c.lobby_max_players.Get(), std::max<int>(1, MP().GetRelayLimits().max_lobby_players));
		create_preset = MP().GetRelayLimits().default_room_preset.empty() ? "coop" : MP().GetRelayLimits().default_room_preset;
		MP().GetDraftLobbyRules() = MP().PresetLobbyRules(create_preset, MP().GetRelayLimits());
	}
	if (sub == MpSubView::RoomRules && subview != MpSubView::RoomRules) {
		MP().GetEditLobbyRules() = MP().GetRequestedPolicy();
		edit_preset = MP().GetCurrentLobby().preset.empty() ? "custom" : MP().GetCurrentLobby().preset;
		edit_rules_dirty = false;
	}
	category = cat; subview = sub; SetOy(0); index = std::max(0, cursor_idx);
	Refresh();
}

void Window_Multiplayer::UpdateCursorRect() {
	if (!active || index < 0 || visible_rows.empty()) { SetCursorRect(Rect()); return; }
	Window_Selectable::UpdateCursorRect();
}

bool Window_Multiplayer::HasItems() const { return FirstSelectableIndex() >= 0; }

bool Window_Multiplayer::IsListLocked() const {
	if (subview != MpSubView::CategoryRoot) return false;
	if (category == MpCategory::Servers) return MP().IsConnected() || MP().IsConnecting();
	if (category == MpCategory::Games) {
		return MP().IsInLobby() || (MP().IsConnected() && MP().GetServerMode() == static_cast<uint8_t>(Multiplayer::ServerMode::SINGLE_GAME));
	}
	return false;
}

int Window_Multiplayer::FirstSelectableIndex() const {
	for (int i = 0; i < static_cast<int>(visible_rows.size()); ++i) if (!visible_rows[i].is_header) return i;
	return -1;
}

int Window_Multiplayer::LastSelectableIndex() const {
	for (int i = static_cast<int>(visible_rows.size()) - 1; i >= 0; --i) if (!visible_rows[i].is_header) return i;
	return -1;
}

bool Window_Multiplayer::IsHeaderRow(int idx) const {
	return idx >= 0 && idx < static_cast<int>(visible_rows.size()) && visible_rows[idx].is_header;
}

void Window_Multiplayer::SnapOffHeader(int dir) {
	const int n = static_cast<int>(visible_rows.size());
	if (n <= 0) { index = -1; return; }
	index = std::clamp(index, 0, n - 1);
	if (!visible_rows[index].is_header) return;
	const int step = (dir < 0) ? -1 : 1;
	for (int i = 1; i < n; ++i) {
		int cand = (index + i * step + n) % n;
		if (!visible_rows[cand].is_header) { SetIndex(cand); UpdateCursorRect(); return; }
	}
	index = -1;
}

void Window_Multiplayer::AddHeader(std::string label) {
	visible_rows.push_back({std::move(label), {}, {}, Font::ColorDefault, false, false, nullptr, nullptr, true});
}

bool Window_Multiplayer::HasStepOnSelected() const {
	if (!active || index < 0 || index >= static_cast<int>(visible_rows.size())) return false;
	return !visible_rows[index].is_header && visible_rows[index].enabled && visible_rows[index].has_step;
}

bool Window_Multiplayer::ActivateSelected() {
	if (!active || index < 0 || index >= static_cast<int>(visible_rows.size())) return false;
	const auto& row = visible_rows[index];
	if (row.is_header || !row.enabled || !row.on_ok) { PlaySe(Game_System::SFX_Buzzer); return false; }
	auto fn = row.on_ok; const MpSubView prev = subview; fn();
	if (subview == prev) Refresh();
	return true;
}

bool Window_Multiplayer::StepSelected(int dir) {
	if (!active || dir == 0 || index < 0 || index >= static_cast<int>(visible_rows.size())) return false;
	const auto& row = visible_rows[index];
	if (!row.enabled || !row.on_step) return false;
	auto fn = row.on_step; fn(dir); Refresh(); return true;
}

std::vector<Window_Multiplayer::ServerEntry> Window_Multiplayer::BuildServers() {
	std::vector<ServerEntry> out;
	saved_list = Multiplayer::ParseSavedServerList(MP().GetConfig().saved_servers.Get());
	for (int i = 0; i < static_cast<int>(saved_list.size()); ++i) {
		const auto& s = saved_list[i];
		out.push_back({ s.name.empty() ? s.endpoint : s.name, s.endpoint, s.password, i });
	}
	return out;
}

void Window_Multiplayer::BeginAddServer() { draft_srv_idx = -1; draft_srv_name.clear(); draft_srv_ep.clear(); draft_srv_pw.clear(); }

void Window_Multiplayer::BeginEditServer(const ServerEntry& srv) {
	draft_srv_idx = srv.saved_idx;
	if (srv.saved_idx >= 0 && srv.saved_idx < static_cast<int>(saved_list.size())) {
		draft_srv_name = saved_list[srv.saved_idx].name;
		draft_srv_ep = saved_list[srv.saved_idx].endpoint;
		draft_srv_pw = saved_list[srv.saved_idx].password;
	} else {
		draft_srv_name = (srv.title != srv.endpoint) ? srv.title : std::string();
		draft_srv_ep = srv.endpoint;
		draft_srv_pw = srv.password;
	}
}

bool Window_Multiplayer::SaveServerDraft(std::string& out_err) {
	auto list = Multiplayer::ParseSavedServerList(MP().GetConfig().saved_servers.Get());
	for (int i = 0; i < static_cast<int>(list.size()); ++i) {
		if (i != draft_srv_idx && Multiplayer::EndpointsEqual(list[i].endpoint, draft_srv_ep)) {
			out_err = "Duplicate server address already saved.";
			return false;
		}
	}
	if (draft_srv_idx >= 0 && draft_srv_idx < static_cast<int>(list.size())) {
		list[draft_srv_idx].name = Multiplayer::SanitizeSavedServerName(draft_srv_name);
		list[draft_srv_idx].endpoint = draft_srv_ep;
		list[draft_srv_idx].password = Multiplayer::SanitizeSavedServerPassword(draft_srv_pw);
		return SaveSavedServers(list);
	}
	return AddToSavedServers(draft_srv_ep, draft_srv_pw, draft_srv_name, true);
}

void Window_Multiplayer::DeleteServerEntry(int saved_idx) {
	if (saved_idx < 0 || saved_idx >= static_cast<int>(saved_list.size())) return;
	if ((MP().IsConnected() || MP().IsConnecting()) && Multiplayer::EndpointsEqual(MP().GetActiveEndpoint(), saved_list[saved_idx].endpoint)) {
		cb.feedback("Disconnect first before deleting this server."); return;
	}
	std::string rem = Multiplayer::FormatSavedServerDisplay(saved_list[saved_idx]);
	saved_list.erase(saved_list.begin() + saved_idx);
	bool saved = SaveSavedServers(saved_list);
	cb.feedback(saved ? ("Removed: " + rem) : "Removed (failed to save config.ini).");
	Refresh();
}

std::string Window_Multiplayer::GetGmUrl(bool with_credentials) const {
	std::string base = BuildGmUrl(MP().GetActiveEndpoint());
	if (base.empty() || !with_credentials) return base;
	return Multiplayer::AppendGmCredentials(base, MP().GetCurrentLobby().code, MP().GetLobbyHostKey());
}

void Window_Multiplayer::PromptDirectConnect() {
	if (MP().IsConnected() || MP().IsConnecting()) {
		PlaySe(Game_System::SFX_Buzzer); cb.feedback("Disconnect first before switching servers."); return;
	}
	PlaySe(Game_System::SFX_Decision);
#ifdef __EMSCRIPTEN__
	const char* prompt = "Server Address (host:port or ws(s)://)";
#else
	const char* prompt = "Server Address (host:port)";
#endif
	cb.edit_text(prompt, "", 128, 256, false, [this](const std::string& ep_raw) {
		std::string ep(Utils::TrimWhitespace(ep_raw));
		Multiplayer::NetAddress parsed; std::string err;
		if (!Multiplayer::ParseNetAddress(ep, parsed, &err)) { PlaySe(Game_System::SFX_Buzzer); cb.feedback("Invalid address: " + err); return false; }
		cb.set_pending_nav(MpPendingNav::ToGamesOnConnect);
		MP().ConnectTo(ep, "", true);
		cb.refresh_chrome();
		cb.feedback("Connecting to " + ep + "...");
		return true;
	});
}

void Window_Multiplayer::PromptJoinByCode() {
	if (MP().IsInLobby() || MP().GetServerMode() == static_cast<uint8_t>(Multiplayer::ServerMode::SINGLE_GAME)) {
		PlaySe(Game_System::SFX_Buzzer); cb.feedback("Leave your current game first."); return;
	}
	PlaySe(Game_System::SFX_Decision);
	cb.edit_text("Game Name or Room Code", join_target, 128, 128, false, [this](const std::string& val) {
		join_target = std::string(Utils::TrimWhitespace(val));
		if (join_target.empty()) return true;
		cb.set_pending_nav(MpPendingNav::ToRoomOnJoin);
		MP().JoinLobbyOn(MP().GetActiveEndpoint(), join_target, "", [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
			if (!ok) { cb.set_pending_nav(MpPendingNav::None); cb.feedback(std::string(msg)); }
		});
		cb.feedback("Joining '" + join_target + "'...");
		return true;
	});
}

void Window_Multiplayer::PromptJoinLobby(const std::string& target, const std::string& title, bool locked, bool fp_mismatch) {
	if (MP().IsInLobby()) { PlaySe(Game_System::SFX_Buzzer); cb.feedback("Leave your current game first."); return; }
	const std::string ep = MP().GetActiveEndpoint();
	auto do_join = [this, ep, target](const std::string& pw) {
		cb.set_pending_nav(MpPendingNav::ToRoomOnJoin);
		MP().JoinLobbyOn(ep, target, pw, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
			if (!ok) { cb.set_pending_nav(MpPendingNav::None); cb.feedback(std::string(msg)); }
		});
		cb.feedback("Joining '" + target + "'...");
	};
	if (locked) {
		PlaySe(Game_System::SFX_Decision);
		cb.edit_text((fp_mismatch ? "[DIFF GAME] Password: " : "Password: ") + (title.empty() ? target : title), "", 64, 64, true,
			[do_join](const std::string& pw) { do_join(pw); return true; });
		return;
	}
	PlaySe(Game_System::SFX_Decision);
	do_join("");
}

void Window_Multiplayer::AppendRulesRows(Multiplayer::RoomPolicy& pol, bool can_edit, bool mark_dirty) {
	const auto& lim = MP().GetRelayLimits();
	auto add = [&](std::string label, std::string value, std::string help, std::function<void()> on_ok, std::function<void(int)> on_step = nullptr, bool allowed = true) {
		visible_rows.push_back({std::move(label), std::move(value), std::move(help), Font::ColorDefault, can_edit && allowed, static_cast<bool>(on_step), std::move(on_ok), std::move(on_step)});
	};
	auto add_toggle = [&](std::string label, bool& field, bool ceiling_ok, std::string help) {
		add(std::move(label), field ? (ceiling_ok ? "ON" : "BLOCKED") : "OFF", std::move(help), [this, &field, mark_dirty]() {
			PlaySe(Game_System::SFX_Decision); field = !field; if (mark_dirty) edit_rules_dirty = true;
		}, nullptr, ceiling_ok);
	};
	auto add_range = [&](std::string label, uint16_t& field, int lo, int hi, const char* suffix, std::string help, bool allowed = true) {
		int cur = std::clamp<int>(field, lo, std::max(lo, hi));
		std::string val_str = suffix ? (std::to_string(cur) + suffix) : std::to_string(cur);
		add(std::move(label), std::move(val_str), std::move(help),
			[this, cur, lo, hi, &field, mark_dirty]() {
				PlaySe(Game_System::SFX_Decision);
				cb.edit_num(cur, lo, std::max(lo, hi), [this, &field, mark_dirty](int v) { field = static_cast<uint16_t>(v); if (mark_dirty) edit_rules_dirty = true; });
			},
			[this, cur, lo, hi, &field, mark_dirty](int dir) {
				field = static_cast<uint16_t>(Utils::Clamp(cur + dir, lo, std::max(lo, hi)));
				if (mark_dirty) edit_rules_dirty = true; PlaySe(Game_System::SFX_Cursor);
			}, allowed);
	};
	auto add_str = [&](std::string label, std::string cur, std::string prompt, size_t max_chars, size_t max_bytes, std::string help, std::function<bool(const std::string&)> on_set, bool allowed = true) {
		add(std::move(label), cur.empty() ? "(none)" : cur, std::move(help),
			[this, cur, prompt = std::move(prompt), max_chars, max_bytes, on_set = std::move(on_set)]() {
				PlaySe(Game_System::SFX_Decision);
				cb.edit_text(prompt, cur, max_chars, max_bytes, false, on_set);
			}, nullptr, allowed);
	};

	if (can_edit) {
		AddHeader("Preset");
		const std::string& cur_preset = mark_dirty ? edit_preset : create_preset;
		std::string disp = "Custom";
		std::string cur_l = Utils::LowerCase(cur_preset);
		for (const auto& pr : MP().GetRelayLimits().presets) {
			if (Utils::LowerCase(pr.id) == cur_l) { disp = pr.label.empty() ? pr.id : pr.label; break; }
		}
		if (disp == "Custom") {
			if (cur_l == "all_enabled") disp = "All Enabled";
			else if (cur_l == "coop") disp = "Co-op";
			else if (cur_l == "minigames") disp = "Minigames";
			else if (cur_l == "chat_only") disp = "Chat Only";
			else if (cur_l == "all_disabled") disp = "All Disabled";
		}
		add("Preset", disp, "Enter: Choose Game Room policy preset",
			[this, mark_dirty]() {
				PlaySe(Game_System::SFX_Decision);
				cb.preset_menu(mark_dirty);
			});
	}

	const bool pic_active = lim.allow_pictures && pol.allow_pictures;
	const bool se_active = lim.allow_se && pol.allow_se;
	const bool ba_active = lim.allow_battle_anims && pol.allow_battle_anims;
	const bool gc_active = lim.allow_global_chat && pol.allow_global_chat;
	const bool ev_active = lim.allow_custom_events && pol.allow_custom_events;
	const bool kv_active = lim.allow_room_kv && pol.allow_room_kv;

	AddHeader("Media & Chat");
	add_toggle("Sync Pictures", pol.allow_pictures, lim.allow_pictures, "Sync map pictures (ceiling from relay)");
	add_range("Max Pics/Player", pol.max_pictures_per_player, 0, lim.max_pictures_per_player, nullptr, "Max simultaneous pictures per player", pic_active);
	add_range("Picture Limit", pol.picture_limit, 1, lim.picture_limit, nullptr, "Max picture ID allowed", pic_active);
	add_str("Pictures", pol.pictures, "Pictures (*, !abc, ui_*)", 1024, Multiplayer::MAX_RULE_STRING_BYTES, "Allowed pictures CSV (ceiling: " + lim.pictures + ")",
		[this, &pol, mark_dirty](const std::string& val) { pol.pictures = val; if (mark_dirty) edit_rules_dirty = true; return true; }, pic_active);
	add_str("Pic ID Rules", pol.picture_ids_rules, "Pic ID Rules (e.g. ui_*=1-5,!3;*=1-50)", 1024, 2048, "Per-pattern picture ID rules",
		[this, &pol, mark_dirty](const std::string& val) { pol.picture_ids_rules = val; if (mark_dirty) edit_rules_dirty = true; return true; }, pic_active);
	add_toggle("Sync Sounds", pol.allow_se, lim.allow_se, "Sync nearby sound effects");
	add_range("SE Rate/s", pol.se_rate_per_sec, 1, std::max<int>(1, lim.se_rate_per_sec), "/s", "Sound effects per second (>=1)", se_active);
	add_str("Sounds", pol.sounds, "Sounds (*, !loud, sfx/*)", 1024, Multiplayer::MAX_RULE_STRING_BYTES, "Allowed sounds CSV (ceiling: " + lim.sounds + ")",
		[this, &pol, mark_dirty](const std::string& val) { pol.sounds = val; if (mark_dirty) edit_rules_dirty = true; return true; }, se_active);
	add_toggle("Battle Anims", pol.allow_battle_anims, lim.allow_battle_anims, "Sync battle animations on players");
	add_str("Anim IDs", pol.battle_anim_ids, "Anim IDs (*, 1-50, !12)", 256, 512, "Ceiling: " + (lim.battle_anim_ids.empty() ? std::string("none") : lim.battle_anim_ids),
		[this, &pol, mark_dirty](const std::string& val) {
			std::string err;
			if (!ValidateNumericRuleCsv(val, err)) { cb.feedback(err); return false; }
			pol.battle_anim_ids = Multiplayer::WhitelistPolicy::IntersectCommandCodes(val, MP().GetRelayLimits().battle_anim_ids);
			if (mark_dirty) edit_rules_dirty = true;
			return true;
		}, ba_active);
	add_toggle("Global Chat", pol.allow_global_chat, lim.allow_global_chat, "Game-wide chat across all maps");
	add_range("Chat Cooldown", pol.global_chat_cooldown_sec, lim.global_chat_cooldown_sec, 120, "s", "Min seconds between global messages", lim.allow_global_chat && gc_active);
	add_range("Chat Max Bytes", pol.chat_max_bytes, 1, lim.chat_max_bytes, "B", "Max UTF-8 bytes per chat message");
	add_range("Chat Rate/s", pol.chat_rate_per_sec, 1, std::max<int>(1, lim.chat_rate_per_sec), "/s", "Chat messages per second (>=1)");
	add_range("Kick Cooldown", pol.kick_rejoin_cooldown_sec, 0, 3600, "s", "Rejoin cooldown after host kick");

	AddHeader("Maps");
	add_str("Excluded Maps", pol.sp_maps, "SP Maps (*, 10-20, !15)", 256, 512, "Maps isolated from multiplayer (sp_maps)",
		[this, &pol, mark_dirty](const std::string& val) {
			std::string err;
			if (!ValidateNumericRuleCsv(val, err)) { cb.feedback(err); return false; }
			pol.sp_maps = val;
			if (mark_dirty) edit_rules_dirty = true;
			return true;
		});

	AddHeader("Scripting");
	add_toggle("Custom Events", pol.allow_custom_events, lim.allow_custom_events, "Custom event channels & srv:* minigames");
	add_toggle("Global Events", pol.allow_global_custom_events, ev_active && lim.allow_global_custom_events, "Allow game-wide custom events");
	add_str("Custom Channels", pol.custom_channels, "Channels (*, mg:*, !mg:cheat)", 1024, Multiplayer::MAX_RULE_STRING_BYTES, "Allowed channels CSV (ceiling: " + lim.custom_channels + ")",
		[this, &pol, mark_dirty](const std::string& val) { pol.custom_channels = val; if (mark_dirty) edit_rules_dirty = true; return true; }, ev_active);
	add_range("Event Rate/s", pol.custom_rate_per_sec, 1, std::max<int>(1, lim.custom_rate_per_sec), "/s", "Events per second (>=1)", ev_active);
	add_toggle("Room KV", pol.allow_room_kv, lim.allow_room_kv, "Shared per-map key-value store");
	add_str("KV Namespaces", pol.room_kv_namespaces, "KV (*, mg:*, !admin_*)", 1024, Multiplayer::MAX_RULE_STRING_BYTES, "Allowed KV namespaces (ceiling: " + lim.room_kv_namespaces + ")",
		[this, &pol, mark_dirty](const std::string& val) { pol.room_kv_namespaces = val; if (mark_dirty) edit_rules_dirty = true; return true; }, kv_active);
	add_range("KV Max Keys", pol.room_kv_max_keys, 0, lim.room_kv_max_keys, nullptr, "Max user KV keys per map", kv_active);
	add_str("Remote /cmd", pol.player_command_codes, "Allowed /cmd (*, 10110, A-N, !A-N)", 256, 512, "Remote /cmd allowlist (ceiling: " + lim.player_command_codes + ")",
		[this, &pol, mark_dirty](const std::string& val) {
			std::string err;
			if (!ValidateNumericRuleCsv(val, err)) { cb.feedback(err); return false; }
			pol.player_command_codes = Multiplayer::WhitelistPolicy::IntersectCommandCodes(val, MP().GetRelayLimits().player_command_codes);
			if (mark_dirty) edit_rules_dirty = true;
			cb.feedback("Effective /cmd: " + (pol.player_command_codes.empty() ? "(none)" : pol.player_command_codes));
			return true;
		}, ev_active);
}

void Window_Multiplayer::RebuildRows() {
	visible_rows.clear(); empty_notice.clear(); locked_active_idx = -1;
	const auto& cfg = MP().GetConfig();

	auto add = [&](std::string label, std::string value, std::string help, std::function<void()> on_ok,
		std::function<void(int)> on_step = nullptr, bool enabled = true, Font::SystemColor color = Font::ColorDefault) {
		visible_rows.push_back({std::move(label), std::move(value), std::move(help), color, enabled, static_cast<bool>(on_step), std::move(on_ok), std::move(on_step)});
	};
	auto add_cycle = [&](std::string label, std::string val, std::string help, std::function<void(int)> on_step) {
		add(std::move(label), std::move(val), std::move(help), [on_step]() { PlaySe(Game_System::SFX_Decision); on_step(1); }, [on_step](int dir) { on_step(dir); PlaySe(Game_System::SFX_Cursor); });
	};
	auto add_toggle = [&](std::string label, bool val, std::string help, std::function<void()> on_toggle) {
		add(std::move(label), val ? "ON" : "OFF", std::move(help), [fn = std::move(on_toggle)]() { PlaySe(Game_System::SFX_Decision); fn(); });
	};
	auto add_mp_bool = [&](std::string label, BoolConfigParam Game_ConfigMultiplayer::* mem, std::string help) {
		add_toggle(std::move(label), (cfg.*mem).Get(), std::move(help), [mem]() { auto c = MP().GetConfig(); (c.*mem).Toggle(); MP().SetConfig(c); });
	};
	auto add_range_impl = [&](std::string label, int cur, int lo, int hi, int step, const char* zero_lbl, const char* suffix, std::string help, std::function<void(int)> setter, const char* max_lbl = nullptr) {
		std::string val_str = (cur <= 0 && zero_lbl) ? std::string(zero_lbl) : (max_lbl && cur >= hi) ? std::string(max_lbl) : (suffix ? (std::to_string(cur) + suffix) : std::to_string(cur));
		add(std::move(label), std::move(val_str), std::move(help),
			[this, cur, lo, hi, setter]() { PlaySe(Game_System::SFX_Decision); cb.edit_num(cur, lo, hi, setter); },
			[cur, lo, hi, step, setter](int dir) { setter(Utils::Clamp(cur + dir * step, lo, hi)); PlaySe(Game_System::SFX_Cursor); });
	};

	const bool connected = MP().IsConnected();
	const bool in_lobby = MP().IsInLobby();
	const bool is_host = MP().IsLobbyHost();
	const bool is_mod = MP().IsLobbyModerator();
	const bool is_single = (MP().GetServerMode() == static_cast<uint8_t>(Multiplayer::ServerMode::SINGLE_GAME));

	if (subview == MpSubView::ServerEdit) {
		add("Name", draft_srv_name.empty() ? "(use address)" : draft_srv_name, "Optional display name", [this]() {
			PlaySe(Game_System::SFX_Decision);
			cb.edit_text("Server Name", draft_srv_name, 48, 128, false, [this](const std::string& v) { draft_srv_name = Multiplayer::SanitizeSavedServerName(v); return true; });
		});
		add("Address", draft_srv_ep.empty() ? "(required)" : draft_srv_ep, "Server host:port (or ws(s):// on Web)", [this]() {
			PlaySe(Game_System::SFX_Decision);
			cb.edit_text("Server Address", draft_srv_ep, 128, 256, false, [this](const std::string& ep_raw) {
				std::string ep(Utils::TrimWhitespace(ep_raw)); Multiplayer::NetAddress parsed; std::string err;
				if (!Multiplayer::ParseNetAddress(ep, parsed, &err)) { PlaySe(Game_System::SFX_Buzzer); cb.feedback("Invalid address: " + err); return false; }
				draft_srv_ep = std::move(ep); return true;
			});
		});
		add("Password", draft_srv_pw.empty() ? "(prompt)" : "(saved plaintext)", "Stored in config.ini (blank = prompt)", [this]() {
			PlaySe(Game_System::SFX_Decision);
			cb.edit_text("Saved Password (blank = clear)", draft_srv_pw, 64, 64, true, [this](const std::string& v) { draft_srv_pw = Multiplayer::SanitizeSavedServerPassword(v); return true; });
		});
		if (!draft_srv_pw.empty()) {
			add("Clear Password", "", "Remove saved password from this entry", [this]() { draft_srv_pw.clear(); cb.feedback("Password cleared."); });
		}
		return;
	}

	if (subview == MpSubView::CreateGame) {
		const int max_lim = std::max<int>(1, MP().GetRelayLimits().max_lobby_players);
		AddHeader("Game Room");
		add("Room Name", create_name.empty() ? "(required)" : create_name, "Session name (cannot look like a room code)", [this]() {
			cb.edit_text("Game Room Name", create_name, 64, 128, false, [this](const std::string& v) { create_name = v; return true; });
		});
		add("Game Title", create_game_name.empty() ? "EasyRPG Game" : create_game_name, "RPG Maker game title", [this]() {
			cb.edit_text("Game Title", create_game_name, 64, 128, false, [this](const std::string& v) { create_game_name = v; return true; });
		});
		add("Topic / MOTD", create_topic.empty() ? "(none)" : create_topic, "Shown when players join", [this]() {
			cb.edit_text("Game Topic / MOTD", create_topic, 200, 512, false, [this](const std::string& v) { create_topic = std::string(Utils::TrimWhitespace(v)); return true; });
		});
		add_toggle("Publicly Listed", create_public, "List in public Games browser", [this]() { create_public = !create_public; });
		add_toggle("Share Room Code", create_share_code, "Allow non-hosts to see the room code", [this]() { create_share_code = !create_share_code; });
		add("Password", create_password.empty() ? "(none)" : "(set)", "Optional password required to join", [this]() {
			cb.edit_text("Room Password (blank = open)", create_password, 64, 64, true, [this](const std::string& v) { create_password = v; return true; });
		});
		add_range_impl("Max Players", create_max_players, 1, max_lim, 1, nullptr, nullptr, fmt::format("1..{}", max_lim),
			[this](int v) { create_max_players = v; });
		AppendRulesRows(MP().GetDraftLobbyRules(), true, false);
		return;
	}

	if (subview == MpSubView::RoomPlayers) {
		const auto& members = MP().GetLobbyMembers();
		for (const auto& m : members) {
			std::string tag = RoleTag(m.role);
			if (m.muted) tag += " [MUTE]";
			if (m.is_oper && m.role != static_cast<uint8_t>(Multiplayer::SenderRole::RelayAdmin)) tag += " [OP]";
			std::string loc = (m.room_id >= 1) ? fmt::format("Map #{}", m.room_id) : "No Map";
			std::string val = tag.empty() ? loc : (tag + " " + loc);
			uint32_t pid = m.player_id; std::string pname = m.name; uint8_t role = m.role; bool muted = (m.muted != 0);
			add(fmt::format("#{} {}", pid, pname), std::move(val),
				(pid == MP().GetLocalPlayerId()) ? "You" : (is_mod ? "Enter: Moderate / Block / Report" : "Enter: Block / Report"),
				[this, pid, pname, role, muted]() {
					if (pid == MP().GetLocalPlayerId()) return;
					PlaySe(Game_System::SFX_Decision);
					cb.player_menu(pid, pname, role, muted);
				});
		}
		if (visible_rows.empty()) empty_notice = "No roster data yet.";
		return;
	}

	if (subview == MpSubView::RoomInfo) {
		const auto& l = MP().GetCurrentLobby();
		AddHeader("Game Room");
		add("Room Name", l.name.empty() ? MP().GetServerName() : l.name, is_host ? "Enter: Rename room" : "Active Game Room",
			[this, l]() {
				cb.edit_text("Room Name", l.name, 64, 128, false, [this](const std::string& v) {
					Multiplayer::MsgLobbyUpdateSettings req; req.field_mask = Multiplayer::SET_MASK_NAME; req.name = v;
					MP().UpdateLobbySettings(req, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Room renamed." : std::string(msg)); });
					return true;
				});
			}, nullptr, is_host && !is_single);
		add("Game Title", l.fingerprint.game_name, "Loaded RPG Maker game title", nullptr, nullptr, false);
		const bool can_edit_settings = is_host && !is_single;
		add("Visibility", l.is_public ? "Public" : "Private",
			can_edit_settings ? "Enter: Toggle Public / Private listing" : "Listing visibility",
			[this, l]() {
				Multiplayer::MsgLobbyUpdateSettings req; req.field_mask = Multiplayer::SET_MASK_IS_PUBLIC; req.is_public = l.is_public ? 0 : 1;
				MP().UpdateLobbySettings(req, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Visibility updated." : std::string(msg)); });
			}, nullptr, can_edit_settings);
		add("Max Players", fmt::format("{}/{}", MP().GetGameOnlinePlayers(), l.max_players),
			can_edit_settings ? "Enter: Change max player limit" : "Players / Max",
			[this, l]() {
				int min_v = std::max<int>(1, static_cast<int>(MP().GetGameOnlinePlayers()));
				int max_v = std::max<int>(min_v, static_cast<int>(MP().GetRelayLimits().max_lobby_players));
				cb.edit_num(std::clamp<int>(l.max_players, min_v, max_v), min_v, max_v, [this](int v) {
					Multiplayer::MsgLobbyUpdateSettings req; req.field_mask = Multiplayer::SET_MASK_MAX_PLAYERS; req.max_players = static_cast<uint16_t>(v);
					MP().UpdateLobbySettings(req, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Max players updated." : std::string(msg)); });
				});
			}, nullptr, can_edit_settings);
		add("Password", l.has_password ? "Set" : "Open",
			can_edit_settings ? "Enter: Set or clear room password (blank = open)" : "Password requirement",
			[this]() {
				cb.edit_text("Room Password (blank = open)", "", 64, 64, true, [this](const std::string& v) {
					Multiplayer::MsgLobbyUpdateSettings req; req.field_mask = Multiplayer::SET_MASK_PASSWORD; req.password = v;
					MP().UpdateLobbySettings(req, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Password updated." : std::string(msg)); });
					return true;
				});
			}, nullptr, can_edit_settings);
		if (can_edit_settings) {
			add("Share Code", l.share_code ? "ON" : "OFF", "Allow non-hosts to see the room code",
				[this, l]() {
					Multiplayer::MsgLobbyUpdateSettings req; req.field_mask = Multiplayer::SET_MASK_SHARE_CODE; req.share_code = l.share_code ? 0 : 1;
					MP().UpdateLobbySettings(req, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Share code updated." : std::string(msg)); });
				});
		}
		add("Preset", l.preset.empty() ? "custom" : l.preset, "Active room preset", nullptr, nullptr, false);
		if (!l.clamped_fields.empty()) {
			std::string joined = "Clamped: " + Multiplayer::JoinEscapedCsv(l.clamped_fields);
			add("Clamped", std::to_string(l.clamped_fields.size()) + " field(s)", std::move(joined), nullptr, nullptr, false);
		}
		add("Topic / MOTD", l.topic.empty() ? "(none)" : l.topic, is_mod ? "Enter: Edit topic" : l.topic,
			[this, l]() {
				cb.edit_text("Game Topic / MOTD", l.topic, 200, 512, false, [this](const std::string& v) {
					MP().UpdateLobbyTopic(v, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Topic updated." : std::string(msg)); });
					return true;
				});
			}, nullptr, is_mod);
		if (!is_single && !l.code.empty()) {
			add("Room Code", show_lobby_code ? l.code : "(hidden)", "Enter: Reveal, copy, or rotate room code",
				[this]() { PlaySe(Game_System::SFX_Decision); cb.room_code_menu(); });
		}
		if (is_host && !is_single) {
			const bool has_url = !GetGmUrl(false).empty();
			const std::string& hk = MP().GetLobbyHostKey();
			if (has_url || !hk.empty()) {
				add("Web GM Key", hk.empty() ? "(none)" : (show_host_key ? hk : "(hidden)"),
					has_url ? "Enter: Reveal, copy key/URL, or open Web GM" : "Enter: Reveal, copy, or rotate Host Key (GM URL not advertised)",
					[this]() { PlaySe(Game_System::SFX_Decision); cb.host_key_menu(); });
			}
		}
		add("Host Status", MP().IsHostConnected() ? "Online" : "Reconnecting (grace)", "Host connection status", nullptr, nullptr, false);
		return;
	}

	if (subview == MpSubView::RoomRules) {
		AppendRulesRows(MP().GetEditLobbyRules(), is_host, true);
		return;
	}

	if (subview == MpSubView::RoomParty) {
		const auto& pr = MP().GetLocalPartyInfo();
		if (pr.party_id == 0) {
			add("Create Party", "", "Create a new party in this Game Room", [this]() {
				cb.edit_text("Party Name", "", 64, 128, false, [this](const std::string& nm) {
					if (nm.empty()) return true;
					cb.edit_text("Party Password (blank = public)", "", 64, 64, true, [this, nm](const std::string& pw) {
						Multiplayer::MsgPartyOp op; op.action = Multiplayer::PARTY_OP_CREATE; op.name_or_target = nm; op.password = pw;
						MP().SendPartyOp(op, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Party created." : std::string(msg)); });
						return true;
					});
					return true;
				});
			});
			add("Join Party", "", "Join a party by name or #id", [this]() {
				cb.edit_text("Party Name or #ID", "", 64, 128, false, [this](const std::string& tg) {
					if (tg.empty()) return true;
					cb.edit_text("Party Password (blank = open)", "", 64, 64, true, [this, tg](const std::string& pw) {
						Multiplayer::MsgPartyOp op; op.action = Multiplayer::PARTY_OP_JOIN; op.name_or_target = tg; op.password = pw;
						MP().SendPartyOp(op, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Joined party." : std::string(msg)); });
						return true;
					});
					return true;
				});
			});
			return;
		}
		const bool is_party_mod = (pr.owner_id == MP().GetLocalPlayerId() || is_mod);
		AddHeader(fmt::format("Party #{}: {}", pr.party_id, pr.name));
		add("Description", pr.description.empty() ? "(none)" : pr.description, "Enter: Edit party description", [this, pr]() {
			cb.edit_text("Party Description", pr.description, 200, 512, false, [this](const std::string& d) {
				Multiplayer::MsgPartyOp op; op.action = Multiplayer::PARTY_OP_DESC; op.description = d;
				MP().SendPartyOp(op, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Description updated." : std::string(msg)); });
				return true;
			});
		}, nullptr, is_party_mod);
		add("Password", pr.is_public ? "Public" : "Private", "Enter: Set or clear party password (blank = public)", [this]() {
			cb.edit_text("Party Password (blank = public)", "", 64, 64, true, [this](const std::string& pw) {
				Multiplayer::MsgPartyOp op; op.action = Multiplayer::PARTY_OP_PASS; op.password = pw;
				MP().SendPartyOp(op, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Party password updated." : std::string(msg)); });
				return true;
			});
		}, nullptr, is_party_mod);
		AddHeader("Members");
		for (const auto& m : pr.members) {
			std::string loc = (m.room_id >= 1) ? fmt::format("Map #{}", m.room_id) : "Hidden / No Map";
			add(fmt::format("#{} {}", m.player_id, m.name), (m.player_id == pr.owner_id) ? ("[Owner] " + loc) : loc, "Party member", nullptr, nullptr, false);
		}
		return;
	}

	if (subview == MpSubView::RoomReports) {
		const auto& reps = MP().GetRoomReports();
		for (auto it = reps.rbegin(); it != reps.rend(); ++it) {
			add(fmt::format("#{} {} -> {}", it->report_id, it->reporter_name, it->target_name),
				it->msg_id ? fmt::format("m:{}", it->msg_id) : "", it->reason, nullptr, nullptr, false);
		}
		if (visible_rows.empty()) empty_notice = "No reports submitted.";
		return;
	}

	if (subview == MpSubView::RoomMaps) {
		int32_t cur_map = MP().GetRoomId();
		bool mod = MP().IsCurrentRoomModerated();
		add("Current Map Mode", cur_map >= 1 ? (mod ? "+m (Moderated)" : "-m (Open)") : "No Map",
			"Toggle chat moderation (+m / -m) on current map", [this, cur_map, mod]() {
				if (cur_map < 1) return;
				Multiplayer::MsgRoomMod rm; rm.room_id = cur_map; rm.action = Multiplayer::ROOM_MOD_SET_MODE; rm.moderated = mod ? 0 : 1;
				MP().SendRoomMod(rm, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Map mode updated." : std::string(msg)); });
			}, nullptr, is_mod && cur_map >= 1);
		add("Set Other Map...", "", "Toggle +m/-m on any map ID", [this]() {
			cb.edit_num(std::max<int>(1, MP().GetRoomId()), 1, 9999, [this](int mid) {
				Multiplayer::MsgRoomMod q; q.room_id = mid; q.action = Multiplayer::ROOM_MOD_GET_MODE;
				MP().SendRoomMod(q, [this, mid](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>& data) {
					if (!ok) { cb.feedback(std::string(msg)); return; }
					bool cur_m = !data.empty() && data[0] != 0;
					cb.confirm_action(cur_m ? "Set -m (Open)" : "Set +m (Moderated)",
						fmt::format("Map #{} is currently {}", mid, cur_m ? "+m" : "-m"),
						[this, mid, cur_m]() {
							Multiplayer::MsgRoomMod rm; rm.room_id = mid; rm.action = Multiplayer::ROOM_MOD_SET_MODE; rm.moderated = cur_m ? 0 : 1;
							MP().SendRoomMod(rm, [this, mid](bool ok2, Multiplayer::ErrCode, std::string_view msg2, const std::vector<uint8_t>&) {
								cb.feedback(ok2 ? fmt::format("Map #{} updated.", mid) : std::string(msg2));
							});
						});
				});
			});
		}, nullptr, is_mod);
		return;
	}

	// CategoryRoot views
	switch (category) {
		case MpCategory::Servers: {
			const bool srv_busy = connected || MP().IsConnecting();
			const std::string& active_ep = MP().GetActiveEndpoint();
			auto servers = BuildServers();
			bool matched_active = false;
			for (const auto& srv : servers) {
				const bool is_this = srv_busy && Multiplayer::EndpointsEqual(active_ep, srv.endpoint);
				if (is_this) matched_active = true;
				std::string val;
				if (!srv.password.empty()) val += "[PW] ";
				if (auto pr = MP().GetServerProbe(srv.endpoint)) {
					if (pr->online) {
						if (pr->info.protocol_version != Multiplayer::PROTOCOL_VERSION) val += "[OLD] ";
						else val += fmt::format("{}ms {}/{} ", std::max(0, pr->ping_ms), pr->info.online_players, pr->info.max_clients);
					} else val += "[OFF] ";
				}
				if (val.empty() && srv.title != srv.endpoint) val = srv.endpoint;
				if (is_this) locked_active_idx = static_cast<int>(visible_rows.size());
				add(srv.title, std::move(val),
					srv_busy ? "Disconnect below to change servers" : "Enter: Connect, Probe, Edit, or Delete",
					[this, srv]() { PlaySe(Game_System::SFX_Decision); cb.server_menu(srv); },
					nullptr, !srv_busy, is_this ? Font::ColorHeal : (srv_busy ? Font::ColorDisabled : Font::ColorDefault));
			}
			if (srv_busy && !matched_active && !active_ep.empty()) {
				locked_active_idx = 0;
				visible_rows.insert(visible_rows.begin(), {active_ep, connected ? "[ON]" : "[..]", "Active connection", Font::ColorHeal, false, false, nullptr, nullptr});
			}
			if (visible_rows.empty()) empty_notice = "No saved servers (use buttons below).";
			break;
		}
		case MpCategory::Games: {
			if (!connected) { empty_notice = "Connect to a server first."; break; }
			if (is_single) {
				locked_active_idx = 0;
				add(MP().GetServerName().empty() ? MP().GetActiveEndpoint() : MP().GetServerName(), "", "Single-game server", nullptr, nullptr, false, Font::ColorHeal);
				break;
			}
			if (in_lobby) {
				const auto& l = MP().GetCurrentLobby();
				locked_active_idx = 0;
				add(l.name.empty() ? "Current Game" : l.name, fmt::format("{}/{}", MP().GetGameOnlinePlayers(), l.max_players),
					"Leave current game below to browse others", nullptr, nullptr, false, Font::ColorHeal);
				break;
			}
			add("Search", games_search.empty() ? "(all)" : games_search, "Filter Game Rooms by name, game, or code", [this]() {
				cb.edit_text("Search Games (blank = all)", games_search, 48, 64, false, [this](const std::string& q) {
					games_search = std::string(Utils::TrimWhitespace(q)); games_offset = 0;
					MP().RequestLobbyList(MP().GetActiveEndpoint(), games_offset, kGamesPageSize, games_search, games_filter_this_game);
					return true;
				});
			});
			add_toggle("This Game Only", games_filter_this_game, "Filter to rooms matching loaded game fingerprint", [this]() {
				games_filter_this_game = !games_filter_this_game; games_offset = 0;
				MP().RequestLobbyList(MP().GetActiveEndpoint(), games_offset, kGamesPageSize, games_search, games_filter_this_game);
			});
			const auto& lobbies = MP().GetLobbyList();
			const std::string& my_hash = MP().GetLocalGameFingerprint().db_hash;
			if (lobbies.empty()) {
				add("No public games found", "", "Press Refresh or Create a Game Room", [this]() {
					MP().RequestLobbyList(MP().GetActiveEndpoint(), games_offset, kGamesPageSize, games_search, games_filter_this_game);
				});
			}
			for (const auto& entry : lobbies) {
				const bool locked = (entry.has_password != 0);
				const bool mismatch = !my_hash.empty() && !entry.fingerprint.db_hash.empty() && entry.fingerprint.db_hash != my_hash;
				std::string title = entry.name.empty() ? entry.code : entry.name;
				std::string label = std::string(locked ? "[PW] " : "") + (mismatch ? "[DIFF] " : "") + title;
				std::string val = fmt::format("{}/{}", entry.player_count, entry.max_players);
				std::string target = !entry.code.empty() ? entry.code : entry.name;
				add(std::move(label), std::move(val),
					fmt::format("Game: {}{}", entry.fingerprint.game_name, mismatch ? " (different game build!)" : ""),
					[this, target, title, locked, mismatch]() { PromptJoinLobby(target, title, locked, mismatch); });
			}
			if (games_offset > 0) {
				add("<- Prev Page", fmt::format("from {}", games_offset + 1), "Load previous page", [this]() {
					games_offset = (games_offset >= kGamesPageSize) ? (games_offset - kGamesPageSize) : 0;
					MP().RequestLobbyList(MP().GetActiveEndpoint(), games_offset, kGamesPageSize, games_search, games_filter_this_game);
				});
			}
			if (MP().GetLobbyListTotalCount() > games_offset + kGamesPageSize) {
				add("Next Page ->", fmt::format("{} total", MP().GetLobbyListTotalCount()), "Load next page", [this]() {
					games_offset += kGamesPageSize;
					MP().RequestLobbyList(MP().GetActiveEndpoint(), games_offset, kGamesPageSize, games_search, games_filter_this_game);
				});
			}
			break;
		}
		case MpCategory::Room: {
			if (!connected || !in_lobby) { empty_notice = "Not in a Game Room."; break; }
			const auto& l = MP().GetCurrentLobby();
			add("Players", fmt::format("{} in game", MP().GetGameOnlinePlayers()), "All players across all maps", [this]() { cb.open_subview(MpSubView::RoomPlayers); });
			add("Info & Code", l.name.empty() ? MP().GetServerName() : l.name, "Room settings, topic, code & Web GM", [this]() { cb.open_subview(MpSubView::RoomInfo); });
			add("Rules", is_host ? "Editable" : "View Only", "Game Room rules & presets", [this]() { cb.open_subview(MpSubView::RoomRules); });
			add("Party", MP().GetLocalPartyId() ? MP().GetLocalPartyInfo().name : "(none)", "Create, join, or manage party", [this]() { cb.open_subview(MpSubView::RoomParty); });
			if (is_mod) {
				add("Reports", std::to_string(MP().GetRoomReports().size()), "Submitted player reports", [this]() { cb.open_subview(MpSubView::RoomReports); });
				add("Map Mode", MP().IsCurrentRoomModerated() ? "+m" : "-m", "Toggle +m/-m on current map", [this]() { cb.open_subview(MpSubView::RoomMaps); });
			}
			break;
		}
		case MpCategory::Options: {
			const size_t nick_cap = connected ? std::min<size_t>(128, MP().GetActivePolicy().GetPolicy().name_max_bytes) : 128;
			AddHeader("General");
			add("Nickname", cfg.player_nickname.Get().empty() ? "(unset)" : cfg.player_nickname.Get(), "Display name (max " + std::to_string(nick_cap) + " B)", [this, nick_cap]() {
				cb.edit_text("Player Nickname", MP().GetConfig().player_nickname.Get(), 64, nick_cap, false, [this](const std::string& v) {
					MP().SendRename(v, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
						cb.refresh_chrome(); cb.feedback(ok ? "Nickname updated." : std::string(msg));
					});
					return true;
				});
			});
			add_mp_bool("Auto-Connect", &Game_ConfigMultiplayer::auto_join, "Auto-connect on map entry");
			add_mp_bool("Title Menu", &Game_ConfigMultiplayer::mp_in_title, "Show Multiplayer on Title screen");
			add_mp_bool("Pause Menu", &Game_ConfigMultiplayer::mp_in_menu, "Show Multiplayer in Pause menu");

			AddHeader("Chat & Badges");
			std::string sc = Utils::UpperCase(cfg.chat_default_scope.Get());
			add_cycle("Chat Channel", (sc == "GLOBAL") ? "GLOBAL" : (sc == "PARTY") ? "PARTY" : "LOCAL", "</>: Default channel", [](int step) {
				static constexpr const char* kS[3] = {"LOCAL", "GLOBAL", "PARTY"};
				auto c = MP().GetConfig(); std::string s = Utils::UpperCase(c.chat_default_scope.Get());
				int idx = (s == "GLOBAL") ? 1 : (s == "PARTY") ? 2 : 0;
				c.chat_default_scope.Set(kS[(idx + step + 3) % 3]); MP().SetConfig(c);
			});
			add_mp_bool("Timestamps", &Game_ConfigMultiplayer::chat_show_timestamps, "Show [HH:MM] in chat");
			add_mp_bool("Show IDs", &Game_ConfigMultiplayer::chat_show_ids, "Show player/msg IDs for /report msgid:N");
			add_mp_bool("Chat Toasts", &Game_ConfigMultiplayer::chat_toasts_enabled, "Show fading notifications when unfocused");
			add_cycle("Badge Font", BadgeFontName(cfg.badge_font.Get()), "</>: Overhead badge font", [](int step) {
				const auto& c = MP().GetConfig(); MP().SetBadgeSettings((c.badge_font.Get() + step + 3) % 3, c.badge_max_length.Get());
			});
			add_range_impl("Badge Length", cfg.badge_max_length.Get(), 0, 64, 1, "Off", " ch", "0=Off, 64=Full",
				[](int v) { MP().SetBadgeSettings(MP().GetConfig().badge_font.Get(), v); }, "Full");

			AddHeader("Privacy & Sync");
			int pm = cfg.privacy_mode.Get();
			std::string pm_val = (pm == 0) ? "All" : (pm == Multiplayer::PRIVACY_HIDE_ALL) ? "Solo" : (pm == Multiplayer::PRIVACY_HIDE_STRANGERS) ? "Party" : (pm == Multiplayer::PRIVACY_HIDE_PARTY) ? "Hide Party" : fmt::format("Mask({})", pm);
			add_cycle("Privacy Mode", std::move(pm_val), "</>: All / Party / Solo / Hide Party", [](int step) {
				static constexpr int kM[4] = {0, 1, 2, 8};
				auto c = MP().GetConfig(); int cur = c.privacy_mode.Get();
				int idx = (cur == 1) ? 1 : (cur == 2) ? 2 : (cur == 8) ? 3 : 0;
				c.privacy_mode.Set(kM[(idx + step + 4) % 4]); MP().SetConfig(c);
			});
			add_mp_bool("Hide Location", &Game_ConfigMultiplayer::hide_location, "Hide map ID in global chat and party");
			add_mp_bool("Hide Guests", &Game_ConfigMultiplayer::hide_unnamed_players, "Hide unnamed Guest players");
			add_toggle("Peer Pictures", cfg.render_peer_pictures.Get(), "Show remote pictures", []() { MP().SetShowRemotePictures(!MP().GetConfig().render_peer_pictures.Get()); });
			add_mp_bool("Map Pics Only", &Game_ConfigMultiplayer::fixed_map_pics_only, "Ignore remote screen-space HUD pictures");
			add_toggle("Peer Sounds", cfg.play_peer_sounds.Get(), "Play remote sound effects", []() { MP().SetPlayRemoteSounds(!MP().GetConfig().play_peer_sounds.Get()); });
			add_toggle("Battle Anims", cfg.render_peer_battle_anims.Get(), "Show remote battle animations", []() { MP().SetShowRemoteBattleAnims(!MP().GetConfig().render_peer_battle_anims.Get()); });
			add_mp_bool("Remote Cmds", &Game_ConfigMultiplayer::accept_remote_commands, "Allow incoming whitelisted /cmd");
			add("Allowed Cmds", cfg.allowed_remote_commands.Get(), "Local /cmd allowlist (avoid '*')", [this]() {
				cb.edit_text("Allowed /cmd Codes", MP().GetConfig().allowed_remote_commands.Get(), 128, 256, false, [this](const std::string& v) {
					if (Utils::TrimWhitespace(v) == "*") cb.feedback("Warning: '*' allows all remote commands!");
					auto c = MP().GetConfig(); c.allowed_remote_commands.Set(v); MP().SetConfig(c); return true;
				});
			});
			add_mp_bool("Debug Chat Log", &Game_ConfigMultiplayer::debug_chat_log, "Write chat messages to easyrpg_log.txt");
			break;
		}
	}
}

std::vector<Window_MpButtonBar::ButtonDef> Window_Multiplayer::BuildButtonBar() {
	std::vector<Window_MpButtonBar::ButtonDef> out;
	if (subview == MpSubView::ServerEdit) {
		Multiplayer::NetAddress dummy;
		const bool valid_ep = !draft_srv_ep.empty() && Multiplayer::ParseNetAddress(draft_srv_ep, dummy);
		out.push_back({"Save", valid_ep ? "Save server" : "Enter valid Address", valid_ep ? Font::ColorHeal : Font::ColorDefault, valid_ep, [this]() {
			std::string err;
			if (!SaveServerDraft(err)) { PlaySe(Game_System::SFX_Buzzer); cb.feedback(err.empty() ? "Failed to save." : err); return; }
			PlaySe(Game_System::SFX_Decision); cb.feedback("Saved server."); cb.close_subview();
		}});
		out.push_back({"Cancel", "Discard changes", Font::ColorDefault, true, [this]() { PlaySe(Game_System::SFX_Cancel); cb.close_subview(); }});
	} else if (subview == MpSubView::CreateGame) {
		out.push_back({"Create", "Create this Game Room", Font::ColorHeal, MP().IsConnected(), [this]() {
			std::string nm(Utils::TrimWhitespace(create_name));
			if (nm.empty()) { PlaySe(Game_System::SFX_Buzzer); cb.feedback("Room Name is required."); return; }
			Multiplayer::MsgLobbyCreate req;
			req.name = nm;
			req.fingerprint = MP().GetLocalGameFingerprint();
			if (!create_game_name.empty()) req.fingerprint.game_name = create_game_name;
			req.password = create_password;
			req.is_public = create_public ? 1 : 0;
			req.share_code = create_share_code ? 1 : 0;
			req.max_players = static_cast<uint16_t>(create_max_players);
			req.preset = create_preset;
			req.topic = create_topic;
			req.policy = MP().GetDraftLobbyRules();
			PlaySe(Game_System::SFX_Decision);
			cb.set_pending_nav(MpPendingNav::ToRoomOnJoin);
			MP().CreateLobbyOn(MP().GetActiveEndpoint(), std::move(req), [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
				if (ok) ClearCreateDraft();
				else { cb.set_pending_nav(MpPendingNav::None); cb.feedback(std::string(msg)); }
			});
			cb.feedback("Creating Game Room...");
		}});
		out.push_back({"Cancel", "Discard and return", Font::ColorDefault, true, [this]() { PlaySe(Game_System::SFX_Cancel); cb.close_subview(); }});
	} else if (subview == MpSubView::RoomRules && MP().IsLobbyHost()) {
		out.push_back({"Apply", edit_rules_dirty ? "Push rules to Game Room" : "No changes", edit_rules_dirty ? Font::ColorHeal : Font::ColorDefault, edit_rules_dirty, [this]() {
			PlaySe(Game_System::SFX_Decision);
			MP().UpdateLobbyRules(MP().GetEditLobbyRules(), [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
				if (ok) { edit_rules_dirty = false; cb.feedback("Rules applied."); cb.close_subview(); }
				else cb.feedback(std::string(msg));
			});
		}});
		out.push_back({"Cancel", "Discard edits", Font::ColorDefault, true, [this]() { PlaySe(Game_System::SFX_Cancel); edit_rules_dirty = false; cb.close_subview(); }});
	} else if (subview == MpSubView::RoomInfo && MP().IsLobbyHost() && MP().GetServerMode() != static_cast<uint8_t>(Multiplayer::ServerMode::SINGLE_GAME)) {
		out.push_back({"Close Game", "Disband this Game Room for everyone", Font::ColorCritical, true, [this]() {
			PlaySe(Game_System::SFX_Decision);
			cb.confirm_action("Close Game", "Disband this Game Room for everyone?", [this]() {
				MP().CloseLobby([this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
					cb.feedback(ok ? "Game Room closed." : std::string(msg));
				});
			});
		}});
	} else if (subview == MpSubView::RoomParty && MP().GetLocalPartyId() != 0) {
		const auto& pr = MP().GetLocalPartyInfo();
		const bool is_party_mod = (pr.owner_id == MP().GetLocalPlayerId() || MP().IsLobbyModerator());
		out.push_back({"Leave", "Leave current party", Font::ColorDefault, true, [this]() {
			Multiplayer::MsgPartyOp op; op.action = Multiplayer::PARTY_OP_LEAVE;
			MP().SendPartyOp(op, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Left party." : std::string(msg)); });
		}});
		if (is_party_mod) {
			out.push_back({"Disband", "Disband this party for all members", Font::ColorCritical, true, [this]() {
				cb.confirm_action("Disband Party", "Disband this party for all members?", [this]() {
					Multiplayer::MsgPartyOp op; op.action = Multiplayer::PARTY_OP_DISBAND;
					MP().SendPartyOp(op, [this](bool ok, Multiplayer::ErrCode, std::string_view msg, const std::vector<uint8_t>&) { cb.feedback(ok ? "Party disbanded." : std::string(msg)); });
				});
			}});
		}
	} else if (subview == MpSubView::CategoryRoot && category == MpCategory::Servers) {
		const bool busy = MP().IsConnected() || MP().IsConnecting();
		if (busy) {
			out.push_back({MP().IsConnected() ? "Disconnect" : "Cancel", "Close active connection", Font::ColorCritical, true, [this]() {
				PlaySe(Game_System::SFX_Decision); MP().Disconnect(true); cb.refresh_chrome(); cb.feedback("Disconnected.");
			}});
		} else {
			out.push_back({"Add", "Save a new server", Font::ColorHeal, true, [this]() { BeginAddServer(); cb.open_subview(MpSubView::ServerEdit); }});
			out.push_back({"LAN", "Quick-add 127.0.0.1:6500 (easyrpg-relay -local)", Font::ColorDefault, true, [this]() {
				AddToSavedServers("127.0.0.1:6500", "", "Local LAN"); MP().ProbeServer("127.0.0.1:6500"); Refresh(); cb.feedback("Added Local LAN relay.");
			}});
			out.push_back({"Direct", "Connect once without saving", Font::ColorDefault, true, [this]() { PromptDirectConnect(); }});
		}
	} else if (subview == MpSubView::CategoryRoot && category == MpCategory::Games && MP().IsConnected()) {
		const bool is_single = (MP().GetServerMode() == static_cast<uint8_t>(Multiplayer::ServerMode::SINGLE_GAME));
		if (MP().IsInLobby() || is_single) {
			out.push_back({is_single ? "Disconnect" : "Leave Game", is_single ? "Disconnect" : "Leave Game Room", Font::ColorCritical, true, [this, is_single]() {
				PlaySe(Game_System::SFX_Decision);
				if (is_single) { MP().Disconnect(true); cb.feedback("Disconnected."); }
				else { MP().LeaveLobby(); MP().RequestLobbyList(MP().GetActiveEndpoint(), 0, kGamesPageSize, games_search, games_filter_this_game); cb.feedback("Left Game Room."); }
				cb.refresh_chrome();
			}});
		} else {
			out.push_back({"Refresh", "Reload public games", Font::ColorDefault, true, [this]() {
				MP().RequestLobbyList(MP().GetActiveEndpoint(), games_offset, kGamesPageSize, games_search, games_filter_this_game); cb.feedback("Refreshing...");
			}});
			out.push_back({"Create", "Host a new Game Room", Font::ColorHeal, true, [this]() { cb.open_subview(MpSubView::CreateGame); }});
			out.push_back({"Join Code", "Join by code or name", Font::ColorDefault, true, [this]() { PromptJoinByCode(); }});
		}
	} else if (subview == MpSubView::CategoryRoot && category == MpCategory::Options) {
		out.push_back({"Save INI", "Save settings to config.ini", Font::ColorHeal, true, [this]() {
			cb.feedback(Scene_Settings::SaveConfig(true) ? "Settings saved." : "Failed to save settings.");
		}});
		out.push_back({"Back", "Return", Font::ColorDefault, true, [this]() { PlaySe(Game_System::SFX_Cancel); cb.close_subview(); }});
	}
	return out;
}

void Window_Multiplayer::DrawRow(int idx) {
	Rect rect = GetItemRect(idx); contents->ClearRect(rect);
	const auto& row = visible_rows[idx]; auto font = Font::Default();
	if (row.is_header) {
		std::string lbl = Multiplayer::EllipsizeUtf8(*font, row.label, std::max(16, rect.width - 16));
		const int tw = Text::GetSize(*font, lbl).width;
		const int tx = rect.x + std::max(0, (rect.width - tw) / 2);
		const int ly = rect.y + 6; const Color lc(255, 255, 255, 65);
		if (tx - rect.x - 4 > 0) contents->FillRect(Rect(rect.x, ly, tx - rect.x - 4, 1), lc);
		if ((rect.x + rect.width) - (tx + tw + 4) > 0) contents->FillRect(Rect(tx + tw + 4, ly, (rect.x + rect.width) - (tx + tw + 4), 1), lc);
		contents->TextDraw(tx, rect.y, static_cast<Font::SystemColor>(1), lbl);
		return;
	}
	const bool locked_hi = IsListLocked() && row.label_color == Font::ColorHeal;
	const Font::SystemColor color = locked_hi ? Font::ColorHeal : (row.enabled ? row.label_color : Font::ColorDisabled);
	if (row.value.empty()) { contents->TextDraw(rect.x, rect.y, color, Multiplayer::EllipsizeUtf8(*font, row.label, rect.width)); return; }
	const int label_w = Text::GetSize(*font, row.label).width;
	std::string value = Multiplayer::EllipsizeUtf8(*font, row.value, std::max(28, rect.width - std::min(label_w, rect.width / 2) - 8));
	std::string label = Multiplayer::EllipsizeUtf8(*font, row.label, std::max(28, rect.width - Text::GetSize(*font, value).width - 6));
	contents->TextDraw(rect.x, rect.y, color, label);
	Font::SystemColor val_color = locked_hi ? Font::ColorHeal : (row.enabled ? Font::ColorDefault : Font::ColorDisabled);
	if (!locked_hi && row.enabled && (value == "OFF" || value == "BLOCKED" || value == "(none)" || value == "(unset)" || value == "(hidden)")) val_color = Font::ColorDisabled;
	contents->TextDraw(rect.x + rect.width, rect.y, val_color, value, Text::AlignRight);
}

void Window_Multiplayer::Refresh() {
	RebuildRows();
	item_max = static_cast<int>(visible_rows.size());
	if (item_max <= 0) { index = -1; SetOy(0); }
	else if (locked_active_idx >= 0 && locked_active_idx < item_max) index = locked_active_idx;
	else { index = std::clamp(index < 0 ? 0 : index, 0, item_max - 1); if (IsHeaderRow(index)) SnapOffHeader(1); }
	const int need_h = std::max(1, item_max) * menu_item_height;
	if (!contents || contents->GetHeight() != need_h || contents->GetWidth() != width - 16) CreateContents();
	if (item_max > 0) {
		if (locked_active_idx >= 0 && locked_active_idx < item_max) SetTopRow(std::clamp(locked_active_idx - 2, 0, std::max(0, GetRowMax() - 1)));
		else if (index >= 0 && index == FirstSelectableIndex()) SetTopRow(0);
		else SetTopRow(std::clamp(GetTopRow(), 0, std::max(0, GetRowMax() - 1)));
	}
	contents->Clear();
	if (item_max == 0 && !empty_notice.empty()) {
		contents->TextDraw(0, 2, Font::ColorDisabled, Multiplayer::EllipsizeUtf8(*Font::Default(), empty_notice, contents->GetWidth()));
	} else {
		for (int i = 0; i < item_max; ++i) DrawRow(i);
	}
	if (active && help_window) UpdateHelp();
	UpdateCursorRect();
}

void Window_Multiplayer::UpdateHelp() {
	if (!active || !help_window || index < 0 || index >= static_cast<int>(visible_rows.size())) return;
	help_window->SetText(visible_rows[index].help);
}
