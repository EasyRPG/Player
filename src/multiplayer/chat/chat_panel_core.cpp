#include "multiplayer/chat/chat_internal.h"
#include "baseui.h"
#include "drawable_mgr.h"
#include "game_message.h"
#include "input.h"
#include "multiplayer/chat_filter.h"
#include "multiplayer/mp_client.h"
#include "output.h"
#include "player.h"
#include "scene.h"

namespace Multiplayer {
using namespace chat_internal;
using namespace std::chrono_literals;

ChatPanelDrawable::ChatPanelDrawable()
	: Drawable(Priority_Overlay - 21, Drawable::Flags::Global)
{
	DrawableMgr::Register(this);
	composer.max_chars = MAX_COMPOSER_CHARS;
}

ChatPanelDrawable::~ChatPanelDrawable() {
	if (focused && DisplayUi) DisplayUi->EndImeInput();
	if (overlay_token != 0) Input::ReleaseOverlay(overlay_token);
}

ChatPanelDrawable::Metrics ChatPanelDrawable::ComputeMetrics() const {
	auto font = Font::ChatFont();
	Metrics m;
	int text_h = font->GetSize('A').height;
	m.line_h = std::max(kMpExFontCellSize + 4, text_h + 4);
	m.header_h = m.line_h + 2;
	m.composer_h = m.line_h + 6;
	return m;
}

void ChatPanelDrawable::ResetHistory() {
	history.clear();
	seen_msg_keys.clear();
	toast_queue.clear();
	scroll_y = 0;
	total_content_h = 0;
	layout_dirty = true;
}

void ChatPanelDrawable::PersistChatPrefs() {
	auto cfg = MP().GetConfig();
	cfg.chat_filter_mask.Set(static_cast<int>(channel_filter_mask & 0x0F));
	cfg.chat_show_ids.Set(show_ids);
	cfg.chat_toasts_enabled.Set(toasts_enabled);
	MP().SetConfig(cfg);
}

void ChatPanelDrawable::ApplyConfig(const Game_ConfigMultiplayer& cfg) {
	std::string vis = Utils::UpperCase(cfg.chat_default_scope.Get());
	if (vis != last_default_scope) {
		last_default_scope = vis;
		if (vis == "GLOBAL") active_channel = ChatChannel::GLOBAL;
		else if (vis == "PARTY") active_channel = ChatChannel::PARTY;
		else active_channel = ChatChannel::LOCAL;
		composer_dirty = true;
	}
	channel_filter_mask = static_cast<uint8_t>(std::clamp(cfg.chat_filter_mask.Get(), 0, 15));
	toasts_enabled = cfg.chat_toasts_enabled.Get();
	const bool next_ids = cfg.chat_show_ids.Get();
	const bool next_ts = cfg.chat_show_timestamps.Get();
	const int next_px = cfg.chat_font_size.Get();
	if (show_ids != next_ids || last_show_timestamps != next_ts || last_chat_font_size != next_px) {
		show_ids = next_ids;
		last_show_timestamps = next_ts;
		last_chat_font_size = next_px;
		InvalidateItems();
		header_dirty = true;
		composer_dirty = true;
		layout_dirty = true;
	}
}

void ChatPanelDrawable::OnPartyUpdated(uint32_t party_id) {
	if (party_id == 0 && active_channel == ChatChannel::PARTY) {
		active_channel = ChatChannel::LOCAL;
		composer_dirty = true;
	}
}

void ChatPanelDrawable::CycleActiveChannel() {
	if (active_channel == ChatChannel::LOCAL) active_channel = ChatChannel::GLOBAL;
	else if (active_channel == ChatChannel::GLOBAL) active_channel = (MP().GetLocalPartyId() != 0) ? ChatChannel::PARTY : ChatChannel::LOCAL;
	else active_channel = ChatChannel::LOCAL;
	composer_dirty = true;
}

void ChatPanelDrawable::InvalidateItems(bool global_only) {
	auto match = [global_only](const ChatHistoryItem& item) {
		return !global_only || item.channel == static_cast<uint8_t>(ChatChannel::GLOBAL);
	};
	for (auto& item : history) if (match(item)) { item.bitmap.reset(); item.cached_height = 0; }
	for (auto& t : toast_queue) if (match(t.item)) t.item.bitmap.reset();
}

void ChatPanelDrawable::SetShowIds(bool show) {
	if (show_ids == show) return;
	show_ids = show;
	PersistChatPrefs();
	InvalidateItems();
	layout_dirty = true;
}

void ChatPanelDrawable::SetStatus(std::string_view s) {
	if (status_label != s) { status_label = std::string(s); header_dirty = true; }
}

void ChatPanelDrawable::SetRoom(int32_t rid) {
	if (room_id != rid) {
		room_id = rid;
		header_dirty = true;
		InvalidateItems(true);
		layout_dirty = true;
	}
}

bool ChatPanelDrawable::IsMessageVisible(uint8_t type, uint8_t channel) const {
	// Always keep SERVER_INFO (command replies, errors) visible regardless of /filter LOCAL.
	if (type == kChatTypeHelpCard || type == static_cast<uint8_t>(ChatType::SERVER_INFO)) return true;
	if (type == static_cast<uint8_t>(ChatType::SERVER_JOIN_LEAVE)) return (channel_filter_mask & 0x04) != 0;
	if (type == static_cast<uint8_t>(ChatType::SERVER_MOTD) || type == static_cast<uint8_t>(ChatType::SERVER_ALERT)) return true;
	if (channel == static_cast<uint8_t>(ChatChannel::LOCAL)) return (channel_filter_mask & 0x01) != 0;
	if (channel == static_cast<uint8_t>(ChatChannel::GLOBAL)) return (channel_filter_mask & 0x02) != 0;
	if (channel == static_cast<uint8_t>(ChatChannel::PARTY)) return (channel_filter_mask & 0x08) != 0;
	return true;
}

bool ChatPanelDrawable::IsToastVisible(uint8_t type, uint8_t channel) const {
	return type == static_cast<uint8_t>(ChatType::SERVER_ALERT) || (toasts_enabled && IsMessageVisible(type, channel));
}

void ChatPanelDrawable::PushHistoryAndToast(ChatHistoryItem item, bool is_alert, bool allow_toast) {
	const bool show_toast = allow_toast && !focused && (is_alert || IsToastVisible(item.type, item.channel));
	if (show_toast) {
		ToastMessageItem t;
		t.item = item;
		t.item.bitmap.reset();
		t.expires_at = std::chrono::steady_clock::now() + (is_alert ? 12s : 9s);
		toast_queue.push_back(std::move(t));
		while (toast_queue.size() > MAX_TOAST_LINES) {
			// Evict oldest non-alert toast first so alerts aren't pushed out immediately.
			auto it = std::find_if(toast_queue.begin(), toast_queue.end(), [](const ToastMessageItem& ti) {
				return ti.item.type != static_cast<uint8_t>(ChatType::SERVER_ALERT);
			});
			if (it != toast_queue.end()) toast_queue.erase(it);
			else toast_queue.pop_front();
		}
	}
	history.push_back(std::move(item));
	while (history.size() > MAX_HISTORY) history.pop_front();
	layout_dirty = true;
}

void ChatPanelDrawable::PushChatMessage(const MsgChatS2C& msg, bool is_history) {
	// Deduplicate history messages across map transitions / reconnects.
	if (msg.msg_id != 0) {
		auto key = std::make_tuple(msg.msg_id, msg.timestamp, msg.sender_id);
		if (!seen_msg_keys.insert(key).second) return;
		if (seen_msg_keys.size() > 2048) seen_msg_keys.erase(seen_msg_keys.begin());
	}
	const bool is_info = (msg.type == static_cast<uint8_t>(ChatType::SERVER_INFO));
	if (!is_history && MP().GetConfig().debug_chat_log.Get()) {
		Output::Debug("[MP][ch={}][Map {}] {}: {}", msg.channel, msg.room_id, msg.sender_name, msg.text);
	}
	ChatHistoryItem item;
	item.type = msg.type;
	item.channel = msg.channel;
	item.sender_role = msg.sender_role;
	item.room_id = msg.room_id;
	item.msg_id = msg.msg_id;
	item.timestamp = msg.timestamp;
	item.text = msg.text;
	item.sender_id = msg.sender_id;
	item.sender_name = msg.sender_name;
	const bool is_alert = !is_history && !is_info && msg.type == static_cast<uint8_t>(ChatType::SERVER_ALERT);
	PushHistoryAndToast(std::move(item), is_alert, !is_history);
}

void ChatPanelDrawable::PushInfo(std::string_view text) {
	ChatHistoryItem item;
	item.type = static_cast<uint8_t>(ChatType::SERVER_INFO);
	item.channel = static_cast<uint8_t>(ChatChannel::LOCAL);
	item.sender_role = static_cast<uint8_t>(SenderRole::System);
	item.timestamp = CurrentUnixSeconds();
	item.text = std::string(text);
	PushHistoryAndToast(std::move(item), false);
}

void ChatPanelDrawable::PushHelpCard(uint8_t role_kind, std::string_view text) {
	ChatHistoryItem item;
	item.type = kChatTypeHelpCard;
	item.channel = role_kind;
	item.sender_role = static_cast<uint8_t>(SenderRole::System);
	item.text = std::string(text);
	history.push_back(std::move(item));
	while (history.size() > MAX_HISTORY) history.pop_front();
	layout_dirty = true;
}

void ChatPanelDrawable::SetFocused(bool f) {
	if (f && Game_Message::IsMessageActive()) return;
	if (focused == f) return;
	focused = f;
	autocomplete_open = false;
	autocomplete_items.clear();
	emoji_picker_open = false;
	emoji_scroll_row = 0;
	sent_history_idx = -1;
	sent_draft.clear();
	composer.ime_preedit.clear();
	composer.max_bytes = MP().IsConnected() ? MP().GetActivePolicy().GetPolicy().chat_max_bytes : 600u;
	if (focused) {
		overlay_token = Input::AcquireOverlay();
		if (DisplayUi) { DisplayUi->BeginImeInput(); ime_dirty = true; }
	} else {
		if (DisplayUi) DisplayUi->EndImeInput();
		if (overlay_token != 0) { Input::ReleaseOverlay(overlay_token); overlay_token = 0; }
	}
	composer.RecomputeWidths(*Font::ChatFont());
	composer_dirty = true;
	header_dirty = true;
	layout_dirty = true;
}

void ChatPanelDrawable::Refresh() {
	header_dirty = true;
	InvalidateItems();
	composer.RecomputeWidths(*Font::ChatFont());
	composer_dirty = true;
	layout_dirty = true;
}

void ChatPanelDrawable::ShowHudPill(std::string msg) {
	hud_pill_text = std::move(msg);
	hud_pill_bmp.reset();
	hud_pill_until = std::chrono::steady_clock::now() + 1500ms;
}

std::vector<std::string> ChatPanelDrawable::CollectRecentHistoryNames(size_t limit) const {
	std::vector<std::string> names;
	for (auto it = history.rbegin(); it != history.rend() && names.size() < limit; ++it) {
		if (!it->sender_name.empty()) names.push_back(it->sender_name);
	}
	return names;
}

void ChatPanelDrawable::UpdateAutocomplete(bool force_open) {
	autocomplete_colon_pos = std::string::npos;
	autocomplete_items.clear();
	bool is_mention = false;
	const auto& u32 = composer.text_u32;
	const bool is_cmd_channel_ctx = (u32.size() >= 5 && u32[0] == U'/'
		&& Utils::StrICmp(Utils::EncodeUTF(u32.substr(1, 4)), "cmd ") == 0);

	size_t scan = composer.cursor_pos;
	bool only_ident = true;
	while (scan > 0) {
		char32_t ch = u32[scan - 1];
		if (ch == ':' && only_ident) { autocomplete_colon_pos = scan - 1; is_mention = false; break; }
		if (ch == '@' && !is_cmd_channel_ctx && (scan == 1 || u32[scan - 2] == U' ')) {
			autocomplete_colon_pos = scan - 1; is_mention = true; break;
		}
		if (ch == ' ' || ch == '\t' || ch == '\n') break;
		if (ch > 127 || !IsIdentChar(static_cast<char>(ch))) only_ident = false;
		--scan;
	}
	if (autocomplete_colon_pos == std::string::npos) { autocomplete_open = false; autocomplete_idx = 0; return; }

	std::string query = Utils::EncodeUTF(u32.substr(autocomplete_colon_pos + 1, composer.cursor_pos - autocomplete_colon_pos - 1));
	if (is_mention) {
		std::vector<std::string> known = CollectKnownChatNames(CollectRecentHistoryNames(48));
		const std::string ql = Utils::LowerCase(query);
		std::vector<std::pair<std::string, std::string>> lowered;
		lowered.reserve(known.size());
		for (auto& n : known) { std::string nl = Utils::LowerCase(n); lowered.emplace_back(std::move(n), std::move(nl)); }
		RankPrefixThenSubstring(lowered, ql, 8,
			[](const auto& p) { return std::string_view(p.second); },
			[&](const auto& p) {
				autocomplete_items.push_back({"@" + p.first, "@" + p.first + " ", static_cast<uint8_t>(MpIcon::Peers & 0xFF), static_cast<uint8_t>(MpIcon::Peers >> 8)});
			});
	} else if (!query.empty() || force_open) {
		for (const auto* em : MatchMpEmojis(query, 8)) {
			std::string tag = std::string(":") + em->name + ":";
			autocomplete_items.push_back({tag, tag + " ", em->col, em->row});
		}
	}
	autocomplete_open = !autocomplete_items.empty();
	if (autocomplete_idx >= autocomplete_items.size()) autocomplete_idx = 0;
}

void ChatPanelDrawable::AcceptAutocomplete() {
	if (!autocomplete_open || autocomplete_colon_pos == std::string::npos || autocomplete_idx >= autocomplete_items.size()) return;
	std::u32string replacement = Utils::DecodeUTF32(autocomplete_items[autocomplete_idx].insert_text);
	composer.text_u32.erase(autocomplete_colon_pos, composer.cursor_pos - autocomplete_colon_pos);
	if (composer.text_u32.size() + replacement.size() <= MAX_COMPOSER_CHARS) {
		composer.text_u32.insert(autocomplete_colon_pos, replacement);
		composer.cursor_pos = autocomplete_colon_pos + replacement.size();
		composer.select_anchor = composer.cursor_pos;
		composer.selection_active = false;
	}
	autocomplete_open = false;
	autocomplete_items.clear();
	autocomplete_idx = 0;
	composer.RecomputeWidths(*Font::ChatFont());
	MarkComposerDirty();
}

void ChatPanelDrawable::InsertUtf8(std::string_view utf8) {
	if (!composer.InsertUtf8(utf8, *Font::ChatFont())) return;
	sent_history_idx = -1;
	UpdateAutocomplete(false);
	MarkComposerDirty();
}

void ChatPanelDrawable::ScrollBy(int delta) {
	auto m = ComputeMetrics();
	auto layout = ComputeChatLayout(Player::screen_width, Player::screen_height, m);
	int max_scroll = std::max(0, total_content_h - layout.log_h);
	scroll_y = std::clamp(scroll_y + delta, 0, max_scroll);
}

void ChatPanelDrawable::Update() {
	auto now = std::chrono::steady_clock::now();
	// Expire stale toasts regardless of FIFO order (alerts expire slower than regular chat).
	for (auto it = toast_queue.begin(); it != toast_queue.end();) {
		if (now >= it->expires_at) it = toast_queue.erase(it);
		else ++it;
	}
	if (!hud_pill_text.empty() && now >= hud_pill_until) { hud_pill_text.clear(); hud_pill_bmp.reset(); }

	bool allow_scene = Scene::instance && (Scene::instance->type == Scene::Title || Scene::instance->type == Scene::Map);
	if (allow_scene && !Input::IsOverlayActive() && Input::IsSystemTriggered(Input::TOGGLE_NOTIFICATIONS)) {
		toasts_enabled = !toasts_enabled;
		PersistChatPrefs();
		ShowHudPill(toasts_enabled ? "Chat notifications: ON" : "Chat notifications: OFF");
	}
	if ((!allow_scene || Game_Message::IsMessageActive()) && focused) SetFocused(false);
	if (allow_scene && Input::IsSystemTriggered(Input::TOGGLE_CHAT)) {
		if (focused) { SetFocused(false); return; }
		if (!Input::IsOverlayActive() && !Game_Message::IsMessageActive()) { SetFocused(true); return; }
	}
	if (focused) {
		if (++header_tick >= 30) { header_tick = 0; header_dirty = true; }
		int cd = MP().GetGlobalChatCooldownRemainingSec();
		if (cd != last_cooldown_shown) { last_cooldown_shown = cd; composer_dirty = true; }
		UpdateInput();
		if (focused) composer.SyncCopyPreview();
	}
}

void ChatPanelDrawable::UpdateInput() {
	Point click_pos;
	if (Input::IsOverlayClickTriggered(click_pos)) {
		auto m_clk = ComputeMetrics();
		auto l_clk = ComputeChatLayout(Player::screen_width, Player::screen_height, m_clk, total_content_h);
		const bool in_popup = (emoji_picker_open || autocomplete_open)
			&& click_pos.x >= last_popup_rect.x && click_pos.x < last_popup_rect.x + last_popup_rect.width
			&& click_pos.y >= last_popup_rect.y && click_pos.y < last_popup_rect.y + last_popup_rect.height;
		if (click_pos.x >= l_clk.header_x + l_clk.header_w - cached_close_btn_w - 1 && click_pos.x < l_clk.header_x + l_clk.header_w
			&& click_pos.y >= l_clk.header_y && click_pos.y < l_clk.header_y + m_clk.header_h) {
			SetFocused(false);
			return;
		}
		if (!in_popup && (click_pos.x < l_clk.panel_x || click_pos.x >= l_clk.panel_x + l_clk.panel_w || click_pos.y < l_clk.frame_y)) {
			SetFocused(false);
			return;
		}
		if (click_pos.x >= l_clk.composer_x && click_pos.x < l_clk.composer_x + l_clk.composer_w
			&& click_pos.y >= l_clk.composer_y && click_pos.y < l_clk.composer_y + m_clk.composer_h) {
			if (click_pos.x < l_clk.composer_x + cached_pill_w + 4) {
				CycleActiveChannel();
				return;
			}
			if (click_pos.x >= l_clk.composer_x + l_clk.composer_w - cached_send_btn_w - 2) {
				std::string submitted = composer.GetText();
				emoji_picker_open = false;
				autocomplete_open = false;
				composer.SetText({}, *Font::ChatFont());
				MarkComposerDirty();
				RunCommandOrSend(submitted);
				return;
			}
			if (DisplayUi) DisplayUi->BeginImeInput();
		}
	}

	std::vector<Input::OverlayKeyEvent> keys;
	Input::DrainOverlayKeys(keys);

	auto m = ComputeMetrics();
	auto font = Font::ChatFont();
	auto& view = composer;
	const int scroll_step = std::max(m.line_h, Player::screen_height / 14);
	const int page_scroll = std::max(scroll_step, cached_log_h - m.line_h);

	auto after_edit = [&]() { UpdateAutocomplete(false); MarkComposerDirty(); };
	auto apply_history_text = [&](const std::string& text) { view.SetText(text, *font); after_edit(); };

	bool submitted_now = false;
	for (const auto& kev : keys) {
		switch (kev.key) {
			case Input::OverlayKey::ScrollUp:
				if (emoji_picker_open && emoji_scroll_row > 0) --emoji_scroll_row;
				else ScrollBy(-scroll_step * 2);
				break;
			case Input::OverlayKey::ScrollDown:
				if (emoji_picker_open) ++emoji_scroll_row;
				else ScrollBy(scroll_step * 2);
				break;
			case Input::OverlayKey::PageUp: ScrollBy(-page_scroll); break;
			case Input::OverlayKey::PageDown: ScrollBy(page_scroll); break;
			case Input::OverlayKey::ToggleEmoji:
				emoji_picker_open = !emoji_picker_open;
				if (emoji_picker_open) autocomplete_open = false;
				break;
			case Input::OverlayKey::Tab:
				if (emoji_picker_open) emoji_picker_open = false;
				else if (autocomplete_open) AcceptAutocomplete();
				else if (TryCompleteSlashOrMention(view, *font, CollectRecentHistoryNames(32))) {
					sent_history_idx = -1;
					MarkComposerDirty();
				} else {
					UpdateAutocomplete(true);
					if (!autocomplete_open) emoji_picker_open = true;
				}
				break;
			case Input::OverlayKey::Escape:
				if (emoji_picker_open) emoji_picker_open = false;
				else if (autocomplete_open) autocomplete_open = false;
				else { SetFocused(false); return; }
				break;
			case Input::OverlayKey::Return: {
				if (emoji_picker_open && emoji_picker_idx < kMpEmojis.size()) {
					emoji_picker_open = false;
					InsertUtf8(std::string(":") + kMpEmojis[emoji_picker_idx].name + ": ");
					break;
				}
				if (autocomplete_open) { AcceptAutocomplete(); break; }
				std::string submitted = view.GetText();
				view.SetText({}, *font);
				MarkComposerDirty();
				RunCommandOrSend(submitted);
				submitted_now = true;
				break;
			}
			case Input::OverlayKey::Up:
				if (emoji_picker_open) { if (emoji_picker_idx >= kEmojiPickerCols) emoji_picker_idx -= kEmojiPickerCols; }
				else if (autocomplete_open && !autocomplete_items.empty()) autocomplete_idx = (autocomplete_idx == 0) ? (autocomplete_items.size() - 1) : (autocomplete_idx - 1);
				else if (kev.shift || sent_history.empty()) ScrollBy(-scroll_step);
				else {
					if (sent_history_idx == -1) { sent_draft = view.GetText(); sent_history_idx = 0; }
					else if (static_cast<size_t>(sent_history_idx + 1) < sent_history.size()) ++sent_history_idx;
					apply_history_text(sent_history[sent_history.size() - 1 - static_cast<size_t>(sent_history_idx)]);
				}
				break;
			case Input::OverlayKey::Down:
				if (emoji_picker_open) { if (emoji_picker_idx + kEmojiPickerCols < kMpEmojis.size()) emoji_picker_idx += kEmojiPickerCols; }
				else if (autocomplete_open && !autocomplete_items.empty()) autocomplete_idx = (autocomplete_idx + 1) % autocomplete_items.size();
				else if (kev.shift || sent_history_idx < 0) ScrollBy(scroll_step);
				else {
					--sent_history_idx;
					if (sent_history_idx < 0) { apply_history_text(sent_draft); sent_draft.clear(); }
					else apply_history_text(sent_history[sent_history.size() - 1 - static_cast<size_t>(sent_history_idx)]);
				}
				break;
			case Input::OverlayKey::Left:
				if (emoji_picker_open) { if (emoji_picker_idx > 0) --emoji_picker_idx; break; }
				view.HandleOverlayKey(kev, *font); after_edit(); break;
			case Input::OverlayKey::Right:
				if (emoji_picker_open) { if (emoji_picker_idx + 1 < kMpEmojis.size()) ++emoji_picker_idx; break; }
				view.HandleOverlayKey(kev, *font); after_edit(); break;
			default:
				if (view.HandleOverlayKey(kev, *font)) {
					if (kev.key == Input::OverlayKey::Backspace || kev.key == Input::OverlayKey::Delete || kev.key == Input::OverlayKey::Paste
						|| kev.key == Input::OverlayKey::WordBackspace || kev.key == Input::OverlayKey::WordDelete || kev.key == Input::OverlayKey::Cut) {
						sent_history_idx = -1;
					}
					if (kev.key != Input::OverlayKey::Copy) after_edit();
				}
				break;
		}
	}

	std::string text_in = Input::ConsumeOverlayText();
	if (!submitted_now && !text_in.empty()) InsertUtf8(text_in);
}

void ChatOverlayService::EnsureReady() {
	if (panel) return;
	if (!Scene::instance) return;
	if (Scene::instance->type != Scene::Title && Scene::instance->type != Scene::Map) return;
	panel = std::make_unique<ChatPanelDrawable>();
	panel->ApplyConfig(MP().GetConfig());
	panel->SetStatus(pending_status);
	panel->SetRoom(pending_room);
	FlushPending();
}

void ChatOverlayService::FlushPending() {
	if (!panel) return;
	while (!buffered_msgs.empty()) {
		auto bm = std::move(buffered_msgs.front());
		buffered_msgs.pop_front();
		panel->PushChatMessage(bm.msg, bm.is_history);
	}
	while (!buffered_info.empty()) {
		std::string s = std::move(buffered_info.front());
		buffered_info.pop_front();
		panel->PushInfo(s);
	}
}

void ChatOverlayService::Update() { EnsureReady(); if (panel) { FlushPending(); panel->Update(); } }
void ChatOverlayService::Refresh() { if (panel) panel->Refresh(); }
void ChatOverlayService::RefreshHeader() { if (panel) panel->RefreshHeader(); }
void ChatOverlayService::ResetHistory() {
	buffered_msgs.clear();
	buffered_info.clear();
	if (panel) panel->ResetHistory();
}
void ChatOverlayService::Quit() { panel.reset(); }
void ChatOverlayService::ApplyConfig(const Game_ConfigMultiplayer& cfg) { if (panel) panel->ApplyConfig(cfg); }
void ChatOverlayService::SetStatus(std::string_view s) { pending_status = std::string(s); if (panel) panel->SetStatus(s); }
void ChatOverlayService::SetRoom(int32_t rid) { pending_room = rid; if (panel) panel->SetRoom(rid); }
void ChatOverlayService::PushChatMessage(const MsgChatS2C& msg, bool is_history) {
	EnsureReady();
	if (panel) panel->PushChatMessage(msg, is_history);
	else {
		buffered_msgs.push_back({msg, is_history});
		if (buffered_msgs.size() > 64) buffered_msgs.pop_front();
	}
}
void ChatOverlayService::OnPartyUpdated(uint32_t party_id) { if (panel) panel->OnPartyUpdated(party_id); }
void ChatOverlayService::PushInfo(std::string_view text) {
	EnsureReady();
	if (panel) panel->PushInfo(text);
	else {
		buffered_info.emplace_back(text);
		if (buffered_info.size() > 32) buffered_info.pop_front();
	}
}
bool ChatOverlayService::IsFocused() const { return panel && panel->IsFocused(); }

} // namespace Multiplayer

Multiplayer::ChatOverlayService& ChatOverlay() {
	static Multiplayer::ChatOverlayService instance;
	return instance;
}
