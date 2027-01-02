#ifndef EP_MULTIPLAYER_CHAT_PANEL_H
#define EP_MULTIPLAYER_CHAT_PANEL_H

#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>
#include "drawable.h"
#include "game_config.h"
#include "memory_management.h"
#include "multiplayer/protocol.h"
#include "multiplayer/mp_exfont_data.h"
#include "multiplayer/text_input_buffer.h"

class Bitmap;
class Font;

namespace Multiplayer {

struct ChatHistoryItem {
	uint8_t type = 0;
	uint8_t channel = 1;
	uint8_t sender_role = 0;
	int32_t room_id = 0;
	uint32_t sender_id = 0;
	uint32_t msg_id = 0;
	int64_t timestamp = 0;
	std::string sender_name;
	std::string text;
	BitmapRef bitmap;
	int cached_width = 0;
	int cached_height = 0;
};

struct ToastMessageItem {
	ChatHistoryItem item;
	std::chrono::steady_clock::time_point expires_at;
};

class ChatPanelDrawable : public Drawable {
public:
	static constexpr size_t MAX_HISTORY = 400;
	static constexpr size_t MAX_TOAST_LINES = 4;
	static constexpr size_t MAX_COMPOSER_CHARS = 240;

	struct Metrics {
		int line_h = 14;
		int header_h = 18;
		int composer_h = 20;
	};

	ChatPanelDrawable();
	~ChatPanelDrawable() override;

	void Draw(Bitmap& dst) override;
	void Update();
	void Refresh();
	void RefreshHeader() { header_dirty = true; }
	void ResetHistory();

	void ApplyConfig(const Game_ConfigMultiplayer& cfg);
	void SetStatus(std::string_view s);
	void SetRoom(int32_t rid);
	void PushChatMessage(const MsgChatS2C& msg, bool is_history = false);
	void OnPartyUpdated(uint32_t party_id);
	void SetShowIds(bool show);
	void PushInfo(std::string_view text);
	void PushHelpCard(uint8_t role_kind, std::string_view text);

	bool IsFocused() const { return focused; }
	void SetFocused(bool f);

private:
	void UpdateInput();
	void RunCommandOrSend(std::string_view line);
	void RebuildHeaderBitmap(int header_w, int header_h);
	int MeasureHistoryItemHeight(const ChatHistoryItem& item, int content_w) const;
	void RebuildChatBitmap(ChatHistoryItem& item, int max_w, bool as_toast);
	void InvalidateItems(bool global_only = false);
	void RebuildComposerBitmap(int box_w, int composer_h);
	void RecomputeScrollLayout(int log_w, int log_h);
	void BlitLogViewport(Bitmap& dst, int log_x, int log_y, int log_w, int log_h);
	void ScrollBy(int delta);
	void InsertUtf8(std::string_view utf8);
	void MarkComposerDirty() { composer_dirty = true; ime_dirty = true; }
	void ShowHudPill(std::string msg);
	void SyncImeBounds();
	void PersistChatPrefs();
	void CycleActiveChannel();

	bool focused = false;
	uint32_t overlay_token = 0;
	bool toasts_enabled = true;
	bool show_ids = false;
	bool last_show_timestamps = true;
	int last_chat_font_size = 12;
	std::string last_default_scope;
	ChatChannel active_channel = ChatChannel::LOCAL;
	uint8_t channel_filter_mask = 0x0F; // bit0=LOCAL, bit1=GLOBAL, bit2=JOIN, bit3=PARTY

	std::string status_label = "Offline";
	int32_t room_id = -1;
	bool header_dirty = true;
	BitmapRef header_bitmap;

	int cached_close_btn_w = 14;
	int cached_send_btn_w = 34;
	int cached_pill_w = 28;
	int last_cooldown_shown = -1;
	Rect last_popup_rect{};

	std::deque<ChatHistoryItem> history;
	std::set<std::tuple<uint32_t, int64_t, uint32_t>> seen_msg_keys;
	int scroll_y = 0;
	int total_content_h = 0;
	bool layout_dirty = true;
	int cached_log_w = 0;
	int cached_log_h = 0;

	std::deque<ToastMessageItem> toast_queue;

	TextInputBuffer composer;
	bool composer_dirty = true;
	BitmapRef composer_bitmap;
	bool ime_dirty = true;
	Metrics ComputeMetrics() const;
	bool IsMessageVisible(uint8_t type, uint8_t channel) const;
	bool IsToastVisible(uint8_t type, uint8_t channel) const;
	std::vector<std::string> CollectRecentHistoryNames(size_t limit) const;
	void UpdateAutocomplete(bool force_open);
	void AcceptAutocomplete();
	void DrawAutocompletePopup(Bitmap& dst, int inner_x, int composer_y, int inner_w);
	void DrawEmojiPickerPopup(Bitmap& dst, int inner_x, int composer_y, int inner_w);
	struct AutocompleteCandidate { std::string label; std::string insert_text; uint8_t ico_col = 0; uint8_t ico_row = 0; };
	bool autocomplete_open = false;
	std::vector<AutocompleteCandidate> autocomplete_items;
	size_t autocomplete_idx = 0;
	size_t autocomplete_colon_pos = std::string::npos;
	bool emoji_picker_open = false;
	size_t emoji_picker_idx = 0;
	int header_tick = 0;
	int emoji_scroll_row = 0;
	std::deque<std::string> sent_history;
	int sent_history_idx = -1;
	std::string sent_draft;
	std::string hud_pill_text;
	BitmapRef hud_pill_bmp;
	std::chrono::steady_clock::time_point hud_pill_until{};
	void PushHistoryAndToast(ChatHistoryItem item, bool is_alert, bool allow_toast = true);
	void PushSentHistory(std::string_view line);
};

class ChatOverlayService {
public:
	void Update();
	void Refresh();
	void RefreshHeader();
	void ResetHistory();
	void Quit();

	void ApplyConfig(const Game_ConfigMultiplayer& cfg);
	void SetStatus(std::string_view s);
	void SetRoom(int32_t rid);
	void PushChatMessage(const MsgChatS2C& msg, bool is_history = false);
	void OnPartyUpdated(uint32_t party_id);
	void PushInfo(std::string_view text);
	bool IsFocused() const;

private:
	void EnsureReady();
	void FlushPending();

	std::unique_ptr<ChatPanelDrawable> panel;
	std::string pending_status = "Offline";
	int32_t pending_room = -1;
	struct BufferedMsg { MsgChatS2C msg; bool is_history; };
	std::deque<BufferedMsg> buffered_msgs;
	std::deque<std::string> buffered_info;
};

} // namespace Multiplayer

Multiplayer::ChatOverlayService& ChatOverlay();

#endif
