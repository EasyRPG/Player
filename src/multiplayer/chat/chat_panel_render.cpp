#include "multiplayer/chat/chat_internal.h"
#include "baseui.h"
#include "cache.h"
#include "color.h"
#include "game_message.h"
#include "multiplayer/chat_filter.h"
#include "multiplayer/mp_client.h"
#include "multiplayer/text_input_buffer.h"
#include "player.h"
#include "scene.h"

namespace Multiplayer {
using namespace chat_internal;

namespace {
void DrawPill(Bitmap& dst, int x, int y, int w, int h, Color bg, uint8_t top_alpha,
	const Font& font, int text_h, int text_w, Color fg, std::string_view label)
{
	DrawHighlightedRect(dst, Rect(x, y, w, h), bg, top_alpha);
	DrawShadowedText(dst, x + (w - text_w) / 2, y + (h - text_h) / 2, font, fg, label);
}

bool IsPrivilegedBanner(uint8_t role) {
	return role == static_cast<uint8_t>(SenderRole::RelayAdmin) || role == static_cast<uint8_t>(SenderRole::System);
}
} // namespace

void ChatPanelDrawable::RebuildHeaderBitmap(int header_w, int header_h) {
	header_dirty = false;
	if (header_w <= 0) return;
	header_bitmap = Bitmap::Create(header_w, header_h, true);
	header_bitmap->Clear();
	auto sys = Cache::SystemOrBlack();
	auto font = Font::ChatFont();

	const bool connected = MP().IsConnected();
	const bool connecting = MP().IsConnecting();
	const bool in_lobby = MP().IsInLobby();
	int dot_icon = connected ? MpIcon::Online : (connecting ? MpIcon::Connecting : MpIcon::Offline);
	int ty = (header_h - font->GetSize('A').height) / 2;

	const int vis_pad = IsCustomChatFont() ? 0 : 1;
	int rx = header_w - 4;
	if (focused && header_w >= 24) {
		int xw = std::max(1, Text::GetSize(*font, "X").width - vis_pad);
		const int btn_w = std::max(15, xw + 10);
		const int btn_h = std::max(1, header_h - 2);
		const int bx = header_w - btn_w - 1;
		cached_close_btn_w = btn_w;
		DrawPill(*header_bitmap, bx, 1, btn_w, btn_h, Color(192, 62, 68, 230), 36, *font, font->GetSize('A').height, xw, Color(248, 250, 252, 255), "X");
		rx = bx - 6;
	}
	if ((channel_filter_mask & 0x0F) != 0x0F) {
		std::string ftag = "[F]";
		int fw = Text::GetSize(*font, ftag).width;
		rx -= fw;
		DrawShadowedText(*header_bitmap, rx, ty, *font, Color(255, 195, 90, 255), ftag);
		rx -= 5;
	}
	if (MP().IsCurrentRoomModerated()) {
		std::string mtag = "[+m]";
		int mw = Text::GetSize(*font, mtag).width;
		rx -= mw;
		DrawShadowedText(*header_bitmap, rx, ty, *font, Color(242, 139, 130, 255), mtag);
		rx -= 4;
	}
	if (in_lobby && room_id >= 1) {
		std::string map_s = "#" + std::to_string(room_id);
		int mw = Text::GetSize(*font, map_s).width;
		rx -= mw;
		DrawShadowedText(*header_bitmap, rx, ty, *font, Color(148, 184, 236, 255), map_s);
		rx -= 4;
	}
	if (in_lobby && !MP().GetActivePolicy().GetPolicy().allow_global_chat) {
		rx -= kMpExFontCellSize;
		DrawMpIcon(*header_bitmap, rx, 0, header_h, *sys, MpIcon::Lock);
		rx -= 3;
	}

	int x = 2;
	x += DrawMpIcon(*header_bitmap, x, 0, header_h, *sys, dot_icon) + 3;

	int metrics_w = 0;
	std::string ping_str; int ping_w = 0; int p_icon = MpIcon::PingGood;
	std::string count_str; int count_w = 0;
	if (connected) {
		int ping = MP().GetPingMs();
		if (ping >= 0) {
			p_icon = (ping < 80) ? MpIcon::PingGood : (ping <= 180) ? MpIcon::PingFair : MpIcon::PingPoor;
			ping_str = std::to_string(ping) + "ms";
			ping_w = kMpExFontCellSize + 3 + Text::GetSize(*font, ping_str).width;
			metrics_w += ping_w + 7;
		}
		if (in_lobby) {
			uint32_t room_cnt = static_cast<uint32_t>(MP().GetPeerCount()) + 1;
			uint32_t game_cnt = std::max(room_cnt, MP().GetGameOnlinePlayers());
			count_str = std::to_string(room_cnt) + "/" + std::to_string(game_cnt);
		} else {
			count_str = std::to_string(MP().GetTotalOnlinePlayers());
		}
		count_w = kMpExFontCellSize + 3 + Text::GetSize(*font, count_str).width;
		metrics_w += count_w + 4;
	}

	int label_budget = std::max(24, rx - x - metrics_w - 4);
	// Show active Game Room name inside a lobby, not always the relay server name.
	std::string raw_label = (in_lobby && !MP().GetCurrentLobby().name.empty())
		? MP().GetCurrentLobby().name
		: (connected && !MP().GetServerName().empty() ? MP().GetServerName() : status_label);
	if (MP().IsOper()) raw_label = "[OP] " + raw_label;
	std::string label = EllipsizeUtf8(*font, raw_label, label_budget);
	Color status_col = connected ? Color(129, 218, 148, 255) : (connecting ? Color(255, 213, 79, 255) : Color(229, 115, 115, 255));
	x += DrawShadowedText(*header_bitmap, x, ty, *font, status_col, label) + 8;

	if (connected) {
		if (!ping_str.empty() && x + ping_w < rx) {
			x += DrawMpIcon(*header_bitmap, x, 0, header_h, *sys, p_icon) + 3;
			x += DrawShadowedText(*header_bitmap, x, ty, *font, Color(220, 226, 236, 255), ping_str) + 7;
		}
		if (!count_str.empty() && x + count_w <= rx) {
			x += DrawMpIcon(*header_bitmap, x, 0, header_h, *sys, MpIcon::Peers) + 3;
			DrawShadowedText(*header_bitmap, x, ty, *font, Color(220, 226, 236, 255), count_str);
		}
	}
}

namespace {
struct ChatEntryStyle {
	bool is_server = false;
	bool is_banner = false;
	int ico = -1;
	int base_col = 0;
	Color accent;
	Color bg_rgb;
	Color text_col;
};

ChatEntryStyle ResolveChatEntryStyle(uint8_t type, uint8_t channel) {
	ChatEntryStyle s;
	s.is_server = (type != static_cast<uint8_t>(ChatType::PLAYER_CHAT));
	if (type == kChatTypeHelpCard) {
		s.is_banner = true;
		s.ico = (channel == 2) ? MpIcon::Lock : (channel == 3) ? ((2 << 8) | 9) : MpIcon::Peers;
		s.accent = (channel == 2) ? Color(240, 90, 95, 255) : (channel == 3) ? Color(75, 215, 140, 255) : Color(85, 175, 255, 255);
		s.bg_rgb = Color(28, 34, 46, 255);
		s.text_col = Color(242, 245, 250, 255);
	} else if (type == static_cast<uint8_t>(ChatType::SERVER_ALERT)) {
		s.is_banner = true; s.ico = (2 << 8) | 2; s.base_col = 5;
		s.accent = Color(239, 83, 80, 255); s.bg_rgb = Color(70, 26, 30, 255); s.text_col = Color(255, 165, 165, 255);
	} else if (type == static_cast<uint8_t>(ChatType::SERVER_MOTD)) {
		s.is_banner = true; s.ico = MpIcon::Megaphone; s.base_col = 2;
		s.accent = Color(100, 168, 252, 255); s.bg_rgb = Color(32, 44, 66, 255); s.text_col = Color(255, 226, 142, 255);
	} else if (type == static_cast<uint8_t>(ChatType::SERVER_JOIN_LEAVE)) {
		s.base_col = 1; s.accent = Color(120, 158, 210, 255); s.bg_rgb = Color(14, 18, 26, 255); s.text_col = Color(165, 194, 229, 255);
	} else if (s.is_server) {
		s.accent = Color(170, 182, 200, 255); s.bg_rgb = Color(14, 18, 26, 255); s.text_col = Color(212, 219, 232, 255);
	} else if (channel == static_cast<uint8_t>(ChatChannel::GLOBAL)) {
		s.ico = MpIcon::ScopeGlobal; s.accent = Color(102, 217, 138, 255); s.bg_rgb = Color(14, 18, 26, 255); s.text_col = Color(236, 239, 244, 255);
	} else if (channel == static_cast<uint8_t>(ChatChannel::PARTY)) {
		s.ico = MpIcon::Peers; s.accent = Color(206, 147, 255, 255); s.bg_rgb = Color(14, 18, 26, 255); s.text_col = Color(236, 239, 244, 255);
	} else {
		s.ico = MpIcon::ScopeLocal; s.accent = Color(100, 168, 252, 255); s.bg_rgb = Color(14, 18, 26, 255); s.text_col = Color(236, 239, 244, 255);
	}
	return s;
}

struct PlayerMsgTags {
	struct Seg { std::string text; Color color; };
	std::vector<Seg> segs;
	int width = 0;
};

PlayerMsgTags BuildMsgTags(
	const Font& font, const ChatEntryStyle& style, const ChatHistoryItem& item,
	int32_t current_room_id, bool show_ids, int max_width)
{
	PlayerMsgTags t;
	auto push = [&](std::string s, Color c) {
		if (s.empty()) return;
		t.width += Text::GetSize(font, s).width;
		t.segs.push_back({std::move(s), c});
	};
	if (MP().GetConfig().chat_show_timestamps.Get() && item.timestamp > 0) {
		push(FormatTimestampHHMM(item.timestamp) + " ", Color(138, 150, 168, 255));
	}
	// Show sender_role tags on both player chat and banners so Hosts cannot impersonate Relay Admins.
	if (item.sender_role == static_cast<uint8_t>(SenderRole::RelayAdmin)) push("[Admin] ", Color(234, 179, 8, 255));
	else if (item.sender_role == static_cast<uint8_t>(SenderRole::GameHost)) push("[Host] ", Color(91, 156, 246, 255));
	else if (item.sender_role == static_cast<uint8_t>(SenderRole::CoHost)) push("[Co-Host] ", Color(76, 195, 138, 255));

	if (style.is_server) return t;
	const bool is_global = (item.channel == static_cast<uint8_t>(ChatChannel::GLOBAL));
	const bool is_party = (item.channel == static_cast<uint8_t>(ChatChannel::PARTY));
	if (is_party) push("[P] ", Color(206, 147, 255, 255));
	if (is_global && item.room_id >= 1 && item.room_id != current_room_id)
		push("[" + std::to_string(item.room_id) + "] ", Color(255, 213, 128, 255));
	if (show_ids && item.msg_id > 0) push("[m:" + std::to_string(item.msg_id) + "] ", Color(150, 162, 180, 255));
	if (show_ids && item.sender_id > 0) push("#" + std::to_string(item.sender_id) + " ", Color(150, 162, 180, 255));
	const bool is_emote = StartsWith(item.text, "* ");
	Color name_col = is_emote ? Color(255, 226, 142, 255)
		: is_party ? Color(224, 182, 255, 255) : is_global ? Color(166, 240, 198, 255) : Color(130, 177, 255, 255);
	if (is_emote) push("* ", Color(255, 226, 142, 255));
	push(EllipsizeUtf8(font, item.sender_name, std::max(24, max_width / 3)), name_col);
	push(is_emote ? " " : ": ", is_emote ? Color(255, 226, 142, 255) : Color(236, 239, 244, 255));
	return t;
}

int DrawMsgTags(Bitmap& dst, int x, int ty, const Font& font, const PlayerMsgTags& t) {
	for (const auto& s : t.segs) x += DrawShadowedText(dst, x, ty, font, s.color, s.text);
	return x;
}

struct PreparedHistoryLayout {
	static constexpr int kHangIndent = 14;
	ChatEntryStyle style;
	std::vector<std::vector<ChatSpan>> wrapped;
	PlayerMsgTags tags;
	int height = 0;
	int header_h = 0;
	std::string_view help_title;
};

PreparedHistoryLayout PrepareHistoryLayout(
	const ChatHistoryItem& item, int content_w, const Font& font,
	const ChatPanelDrawable::Metrics& m, int32_t room_id, bool show_ids)
{
	PreparedHistoryLayout out;
	out.style = ResolveChatEntryStyle(item.type, item.channel);
	if (item.type == kChatTypeHelpCard) {
		size_t nl = item.text.find('\n');
		out.help_title = (nl == std::string::npos) ? std::string_view(item.text) : std::string_view(item.text.data(), nl);
		std::string_view body = (nl == std::string::npos) ? std::string_view() : std::string_view(item.text.data() + nl + 1, item.text.size() - nl - 1);
		const int inner_w = std::max(kMpExFontCellSize, content_w - 14);
		out.header_h = std::max(kMpExFontCellSize + 4, m.line_h + 2);
		out.wrapped = WrapChatSpansImpl(font, ParseChatSpans(body, true, true), inner_w, std::max(kMpExFontCellSize, inner_w - 8), kMpExFontCellSize, 0);
		out.height = std::max(1, out.header_h + 4 + static_cast<int>(out.wrapped.size()) * m.line_h + 4);
		return out;
	}

	const bool priv = IsPrivilegedBanner(item.sender_role);
	const bool is_emote = !out.style.is_server && StartsWith(item.text, "* ");
	if (is_emote) { out.style.accent = Color(255, 213, 128, 255); out.style.text_col = Color(248, 228, 178, 255); }
	const bool allow_colors = out.style.is_server && priv && MP().AllowsServerColorTags();
	std::string_view body_sv = is_emote ? std::string_view(item.text).substr(2) : std::string_view(item.text);
	auto spans = ParseChatSpans(body_sv, allow_colors, priv);
	out.tags = BuildMsgTags(font, out.style, item, room_id, show_ids, content_w);
	if (out.style.is_banner) {
		const int w = std::max(kMpExFontCellSize, content_w - (kMpExFontCellSize + 6) - out.tags.width - 4);
		out.wrapped = WrapChatSpansImpl(font, spans, w, content_w - (kMpExFontCellSize + 10), kMpExFontCellSize, out.style.base_col);
		out.height = std::max(1, static_cast<int>(out.wrapped.size()) * m.line_h + 2);
		return out;
	}
	if (out.style.is_server) {
		const int w = std::max(kMpExFontCellSize, content_w - out.tags.width - 4);
		out.wrapped = WrapChatSpansImpl(font, spans, w, content_w - 4, kMpExFontCellSize, out.style.base_col);
		out.height = std::max(1, static_cast<int>(out.wrapped.size()) * m.line_h);
		return out;
	}

	const int first_msg_x = kMpExFontCellSize + 2 + out.tags.width;
	const int first_avail = std::max(kMpExFontCellSize, content_w - first_msg_x - 2);
	const int next_avail = std::max(kMpExFontCellSize, content_w - PreparedHistoryLayout::kHangIndent - 2);
	out.wrapped = WrapChatSpansImpl(font, spans, first_avail, next_avail, kMpExFontCellSize, 0);
	out.height = std::max(1, static_cast<int>(out.wrapped.size()) * m.line_h);
	return out;
}
} // namespace

int ChatPanelDrawable::MeasureHistoryItemHeight(const ChatHistoryItem& item, int content_w) const {
	if (content_w <= 4) return 0;
	return PrepareHistoryLayout(item, content_w, *Font::ChatFont(), ComputeMetrics(), room_id, show_ids).height;
}

void ChatPanelDrawable::RebuildChatBitmap(ChatHistoryItem& item, int max_w, bool as_toast) {
	if (!as_toast) item.cached_width = max_w;
	if (max_w <= (as_toast ? 8 : 4)) { item.bitmap.reset(); return; }

	auto font = Font::ChatFont();
	auto m = ComputeMetrics();
	BitmapRef default_sys = Cache::SystemOrBlack();
	const int ty = (m.line_h - font->GetSize('A').height) / 2;

	if (as_toast) {
		auto style = ResolveChatEntryStyle(item.type, item.channel);
		const bool priv = IsPrivilegedBanner(item.sender_role);
		const bool is_emote = !style.is_server && StartsWith(item.text, "* ");
		if (is_emote) { style.accent = Color(255, 213, 128, 255); style.text_col = Color(248, 228, 178, 255); }
		std::string_view body_sv = is_emote ? std::string_view(item.text).substr(2) : std::string_view(item.text);
		auto spans = ParseChatSpans(body_sv, style.is_server && priv && MP().AllowsServerColorTags(), priv);
		auto tags = BuildMsgTags(*font, style, item, room_id, show_ids, max_w);
		const int prefix_w = 5 + (style.ico >= 0 ? kMpExFontCellSize + 3 : 0) + tags.width;
		const int right_pad = 4;
		auto clipped = EllipsizeChatSpans(*font, spans, std::max(0, max_w - prefix_w - right_pad), kMpExFontCellSize);
		const int bmp_w = std::clamp(prefix_w + MeasureSpansWidth(*font, clipped, kMpExFontCellSize) + right_pad, 12, max_w);

		item.bitmap = Bitmap::Create(bmp_w, m.line_h, true);
		item.bitmap->Clear();
		item.bitmap->FillRect(Rect(0, 0, 2, m.line_h), style.accent);
		int x = 5;
		if (style.ico >= 0) x += DrawMpIcon(*item.bitmap, x, 0, m.line_h, *default_sys, style.ico) + 3;
		x = DrawMsgTags(*item.bitmap, x, ty, *font, tags);
		DrawChatSpansLine(*item.bitmap, x, 0, m.line_h, *font, *default_sys, clipped, style.text_col);
		return;
	}

	auto lay = PrepareHistoryLayout(item, max_w, *font, m, room_id, show_ids);
	item.cached_height = lay.height;
	item.bitmap = Bitmap::Create(max_w, lay.height, true);
	item.bitmap->Clear();

	const auto& style = lay.style;
	const bool is_card = (item.type == kChatTypeHelpCard);
	if (style.is_banner) {
		Color bg = style.bg_rgb; bg.alpha = is_card ? 232 : 215;
		item.bitmap->FillRect(Rect(0, 0, max_w, lay.height), bg);
		if (is_card) {
			DrawRectOutline(*item.bitmap, Rect(0, 0, max_w, lay.height), Color(255, 255, 255, 28));
			item.bitmap->FillRect(Rect(0, 0, max_w, lay.header_h), Color(255, 255, 255, 16));
			item.bitmap->FillRect(Rect(3, lay.header_h, std::max(0, max_w - 4), 1), Color(255, 255, 255, 24));
		}
		item.bitmap->FillRect(Rect(0, 0, is_card ? 3 : 2, lay.height), style.accent);
	}
	if (is_card) {
		DrawMpIcon(*item.bitmap, 6, 0, lay.header_h, *default_sys, style.ico);
		const int title_x = 6 + kMpExFontCellSize + 4;
		DrawShadowedText(*item.bitmap, title_x, (lay.header_h - font->GetSize('A').height) / 2, *font, Color(248, 250, 252, 255),
			EllipsizeUtf8(*font, lay.help_title, std::max(16, max_w - title_x - 6)));
	}
	const int y_pad = is_card ? (lay.header_h + 3) : (style.is_banner ? 1 : 0);
	int x = is_card ? 8 : (style.is_banner ? 4 : (style.is_server ? 2 : 0));
	if (!is_card && style.ico >= 0) x += DrawMpIcon(*item.bitmap, x, y_pad, m.line_h, *default_sys, style.ico) + (style.is_banner ? 4 : 2);
	if (!is_card) x = DrawMsgTags(*item.bitmap, x, ty + y_pad, *font, lay.tags);

	const int next_x = is_card ? 8 : (!style.is_server ? PreparedHistoryLayout::kHangIndent : (style.is_banner ? (kMpExFontCellSize + 8) : 2));
	for (size_t i = 0; i < lay.wrapped.size(); ++i) {
		DrawChatSpansLine(*item.bitmap, (i == 0) ? x : next_x, y_pad + static_cast<int>(i) * m.line_h, m.line_h, *font, *default_sys, lay.wrapped[i], style.text_col);
	}
}

void ChatPanelDrawable::RebuildComposerBitmap(int box_w, int composer_h) {
	composer_dirty = false;
	if (box_w <= 16) { composer_bitmap.reset(); return; }

	composer_bitmap = Bitmap::Create(box_w, composer_h, true);
	composer_bitmap->Clear();
	composer_bitmap->FillRect(Rect(0, 0, box_w, composer_h), Color(16, 19, 26, 240));
	DrawRectOutline(*composer_bitmap, Rect(0, 0, box_w, composer_h), Color(255, 255, 255, 26));
	composer_bitmap->FillRect(Rect(0, composer_h - 1, box_w, 1), Color(100, 165, 255, 150));

	auto font = Font::ChatFont();
	auto sys = Cache::SystemOrBlack();
	const int vis_pad = IsCustomChatFont() ? 0 : 1;
	const int text_h = font->GetSize('A').height;
	const int ty = (composer_h - text_h) / 2;

	const auto& u32 = composer.text_u32;
	const bool is_cmd = !u32.empty() && u32[0] == U'/' && !(u32.size() >= 2 && u32[1] == U'/');
	const char32_t c1 = (is_cmd && u32.size() >= 3 && u32[2] == U' ') ? (u32[1] | 32) : 0;
	const bool force_local = (c1 == U'l'), force_global = (c1 == U'g'), force_party = (c1 == U'p');

	const int pill_h = std::max(1, composer_h - 4);
	const int btn_ty = 2 + (pill_h - text_h) / 2;
	int label_x = 3;
	if (is_cmd && !force_local && !force_global && !force_party) {
		int slash_w = std::max(1, Text::GetSize(*font, "/").width - vis_pad);
		int pw = std::max(20, slash_w + 14);
		cached_pill_w = pw;
		DrawPill(*composer_bitmap, 2, 2, pw, pill_h, Color(68, 62, 118, 225), 32, *font, text_h, slash_w, Color(224, 212, 255, 255), "/");
		label_x = pw + 7;
	} else {
		bool show_party = force_party || (!force_local && !force_global && active_channel == ChatChannel::PARTY);
		bool show_global = force_global || (!force_local && !force_party && active_channel == ChatChannel::GLOBAL);
		int scope_ico = show_party ? MpIcon::Peers : (show_global ? MpIcon::ScopeGlobal : MpIcon::ScopeLocal);
		int cd = show_global ? MP().GetGlobalChatCooldownRemainingSec() : 0;
		std::string label = show_party ? "P" : (show_global ? (cd > 0 ? ("G " + std::to_string(cd) + "s") : "G") : "L");
		int lw = std::max(1, Text::GetSize(*font, label).width - vis_pad);
		int pw = 5 + kMpExFontCellSize + 3 + lw + 6;
		cached_pill_w = pw;
		Color pill_bg = show_party ? Color(94, 48, 128, 225) : (show_global ? Color(34, 96, 66, 225) : Color(48, 66, 98, 225));
		Color pill_fg = show_party ? Color(228, 192, 255, 255) : (show_global ? Color(166, 240, 198, 255) : Color(168, 199, 250, 255));
		composer_bitmap->FillRect(Rect(2, 2, pw, pill_h), pill_bg);
		composer_bitmap->FillRect(Rect(2, 2, pw, 1), Color(255, 255, 255, 32));
		int ix = 7;
		ix += DrawMpIcon(*composer_bitmap, ix, 0, composer_h, *sys, scope_ico) + 3;
		DrawShadowedText(*composer_bitmap, ix, btn_ty, *font, pill_fg, label);
		label_x = pw + 7;
	}

	int sw = std::max(1, Text::GetSize(*font, "Send").width - vis_pad);
	int send_w = std::max(38, sw + 14);
	cached_send_btn_w = send_w;
	const int sb_x = box_w - send_w - 2;
	DrawPill(*composer_bitmap, sb_x, 2, send_w, pill_h, Color(56, 118, 220, 235), 42, *font, text_h, sw, Color(248, 250, 252, 255), "Send");

	int right_reserved = send_w + 6;
	if (u32.size() > (MAX_COMPOSER_CHARS * 3) / 4) {
		std::string counter = std::to_string(u32.size()) + "/" + std::to_string(MAX_COMPOSER_CHARS);
		int cw = Text::GetSize(*font, counter).width;
		Color col = (u32.size() >= MAX_COMPOSER_CHARS - 16) ? Color(239, 83, 80, 255) : Color(152, 164, 182, 255);
		DrawShadowedText(*composer_bitmap, sb_x - cw - 5, ty, *font, col, counter);
		right_reserved += cw + 7;
	}

	int text_area_w = std::max(8, box_w - label_x - right_reserved);
	composer.DrawTextArea(*composer_bitmap, label_x, 0, text_area_w, composer_h, *font, *sys, focused, "/help  Tab: complete", true);
}

namespace chat_internal {
Rect DrawChatPopupList(
	Bitmap& dst, int x, int composer_y, int max_w,
	const std::vector<ChatPopupRow>& rows, size_t selected_idx,
	bool with_icons, uint8_t sel_alpha, Color sel_fg)
{
	if (rows.empty()) return {};
	auto font = Font::ChatFont();
	BitmapRef sys = with_icons ? Cache::SystemOrBlack() : nullptr;
	const int text_h = font->GetSize('A').height;
	const int row_h = std::max(kMpExFontCellSize + 4, text_h + 4);
	const int extra_w = with_icons ? (kMpExFontCellSize + 14) : 12;
	const int pad_y = (sel_alpha > 0) ? 1 : 0;
	int pop_w = (sel_alpha > 0) ? 104 : 0;
	for (const auto& r : rows) pop_w = std::max(pop_w, Text::GetSize(*font, r.label).width + extra_w);
	pop_w = std::min(max_w, pop_w);
	const int pop_h = static_cast<int>(rows.size()) * row_h + pad_y * 2;
	const int pop_y = DrawChatPopupBox(dst, x, composer_y, pop_w, pop_h);
	const int text_x = x + (with_icons ? (kMpExFontCellSize + 8) : 5);
	const int text_budget = std::max(14, pop_w - (with_icons ? (kMpExFontCellSize + 12) : 10));
	for (size_t i = 0; i < rows.size(); ++i) {
		const int ry = pop_y + pad_y + static_cast<int>(i) * row_h;
		if (sel_alpha > 0 && i == selected_idx) dst.FillRect(Rect(x + 1, ry, pop_w - 2, row_h), Color(56, 118, 220, sel_alpha));
		if (with_icons && rows[i].ico_col >= 0) DrawMpIcon(dst, x + 4, ry, row_h, *sys, rows[i].ico_col, rows[i].ico_row);
		const int ty = ry + (row_h - text_h) / 2;
		const Color col = (sel_alpha > 0 && i == selected_idx) ? sel_fg : Color(196, 206, 222, 255);
		DrawShadowedText(dst, text_x, ty, *font, col, EllipsizeUtf8(*font, rows[i].label, text_budget));
	}
	return Rect(x, pop_y, pop_w, pop_h);
}
} // namespace chat_internal

void ChatPanelDrawable::DrawAutocompletePopup(Bitmap& dst, int inner_x, int composer_y, int inner_w) {
	if (!autocomplete_open || autocomplete_items.empty()) { last_popup_rect = {}; return; }
	std::vector<ChatPopupRow> rows;
	rows.reserve(autocomplete_items.size());
	for (const auto& item : autocomplete_items) rows.push_back({item.label, item.ico_col, item.ico_row});
	last_popup_rect = DrawChatPopupList(dst, inner_x, composer_y, inner_w, rows, autocomplete_idx, true, 200);
}

void ChatPanelDrawable::DrawEmojiPickerPopup(Bitmap& dst, int inner_x, int composer_y, int inner_w) {
	if (!emoji_picker_open || kMpEmojis.empty()) { last_popup_rect = {}; return; }
	auto font = Font::ChatFont();
	auto sys = Cache::SystemOrBlack();
	const int cell = 16;
	const int total_rows = static_cast<int>((kMpEmojis.size() + kEmojiPickerCols - 1) / kEmojiPickerCols);
	const int footer_h = std::max(14, font->GetSize('A').height + 4);
	const int max_vis_rows = std::max(1, (composer_y - footer_h - 10) / cell);
	const int vis_rows = std::min(total_rows, max_vis_rows);

	if (emoji_picker_idx >= kMpEmojis.size()) emoji_picker_idx = kMpEmojis.size() - 1;
	emoji_scroll_row = std::clamp(emoji_scroll_row, 0, std::max(0, total_rows - vis_rows));

	std::string footer_label = std::string(":") + kMpEmojis[emoji_picker_idx].name + ":";
	int pop_w = std::min(inner_w, std::max(kEmojiPickerCols * cell + 8, Text::GetSize(*font, footer_label).width + 12));
	int pop_h = vis_rows * cell + footer_h + 6;
	int pop_y = DrawChatPopupBox(dst, inner_x, composer_y, pop_w, pop_h);
	last_popup_rect = Rect(inner_x, pop_y, pop_w, pop_h);
	dst.FillRect(Rect(inner_x, pop_y + vis_rows * cell + 4, pop_w, 1), Color(255, 255, 255, 24));

	for (int vr = 0; vr < vis_rows; ++vr) {
		int r = emoji_scroll_row + vr;
		for (int c = 0; c < kEmojiPickerCols; ++c) {
			size_t idx = static_cast<size_t>(r * kEmojiPickerCols + c);
			if (idx >= kMpEmojis.size()) break;
			int cx = inner_x + 4 + c * cell;
			int cy = pop_y + 3 + vr * cell;
			if (idx == emoji_picker_idx) dst.FillRect(Rect(cx, cy, cell, cell), Color(56, 118, 220, 215));
			DrawMpIcon(dst, cx + (cell - kMpExFontCellSize) / 2, cy, cell, *sys, kMpEmojis[idx].col, kMpEmojis[idx].row);
		}
	}
	int fy = pop_y + vis_rows * cell + 6 + (footer_h - font->GetSize('A').height) / 2;
	DrawShadowedText(dst, inner_x + 5, fy, *font, Color(255, 213, 128, 255), EllipsizeUtf8(*font, footer_label, std::max(12, pop_w - 10)));
}

void ChatPanelDrawable::SyncImeBounds() {
	ime_dirty = false;
	if (!focused || !DisplayUi) return;
	auto m = ComputeMetrics();
	auto layout = ComputeChatLayout(Player::screen_width, Player::screen_height, m);
	UpdateScaledImePosition(
		layout.composer_x + cached_pill_w + 7 + composer.CaretPixelOffset(),
		layout.composer_y, 16, m.composer_h, Player::screen_width, Player::screen_height);
}

void ChatPanelDrawable::RecomputeScrollLayout(int log_w, int log_h) {
	bool at_bottom = (scroll_y >= std::max(0, total_content_h - cached_log_h));
	cached_log_w = log_w;
	cached_log_h = log_h;
	total_content_h = 0;
	for (auto& item : history) {
		if (!IsMessageVisible(item.type, item.channel)) { item.bitmap.reset(); continue; }
		if (item.cached_width != log_w || item.cached_height <= 0) {
			item.cached_width = log_w;
			item.cached_height = MeasureHistoryItemHeight(item, log_w);
			item.bitmap.reset();
		}
		if (item.cached_height > 0) total_content_h += item.cached_height + 1;
	}
	int max_scroll = std::max(0, total_content_h - log_h);
	scroll_y = at_bottom ? max_scroll : std::clamp(scroll_y, 0, max_scroll);
	layout_dirty = false;
}

void ChatPanelDrawable::BlitLogViewport(Bitmap& dst, int log_x, int log_y, int log_w, int log_h) {
	int offset_y = (total_content_h < log_h) ? (log_h - total_content_h) : 0;
	int cur_y = log_y + offset_y - scroll_y;
	for (auto& item : history) {
		if (!IsMessageVisible(item.type, item.channel)) continue;
		int eh = item.cached_height;
		if (eh <= 0) { eh = MeasureHistoryItemHeight(item, log_w); item.cached_width = log_w; item.cached_height = eh; }
		if (cur_y + eh > log_y && cur_y < log_y + log_h) {
			if (!item.bitmap || item.cached_width != log_w) { RebuildChatBitmap(item, log_w, false); eh = item.cached_height; }
			if (item.bitmap) {
				int top_crop = std::max(0, log_y - cur_y);
				int bottom_crop = std::max(0, (cur_y + eh) - (log_y + log_h));
				int vis_h = eh - top_crop - bottom_crop;
				int vis_w = std::min(log_w, item.bitmap->GetWidth());
				if (vis_h > 0 && vis_w > 0) dst.Blit(log_x, cur_y + top_crop, *item.bitmap, Rect(0, top_crop, vis_w, vis_h), Opacity::Opaque());
			}
		} else if (cur_y + eh < log_y - log_h * 2 || cur_y > log_y + log_h * 3) {
			item.bitmap.reset();
		}
		cur_y += eh + 1;
	}
}

void ChatPanelDrawable::Draw(Bitmap& dst) {
	int sw = dst.GetWidth(), sh = dst.GetHeight();
	if (sw <= 0 || sh <= 0) return;
	auto m = ComputeMetrics();

	if (focused) {
		auto layout = ComputeChatLayout(sw, sh, m, total_content_h);
		if (layout_dirty || cached_log_w != layout.log_w || cached_log_h != layout.log_h) {
			RecomputeScrollLayout(layout.log_w, layout.log_h);
			layout = ComputeChatLayout(sw, sh, m, total_content_h);
		}
		int frame_h = std::max(32, (sh - 2) - layout.frame_y);
		dst.FillRect(Rect(layout.panel_x, layout.frame_y, layout.panel_w, frame_h), Color(24, 28, 36, 232));
		int bar_h = std::min(frame_h - 2, m.header_h + 4);
		dst.FillRect(Rect(layout.panel_x + 1, layout.frame_y + 1, layout.panel_w - 2, bar_h), Color(34, 40, 52, 240));
		dst.FillRect(Rect(layout.panel_x + 1, layout.frame_y + 1 + bar_h, layout.panel_w - 2, 1), Color(255, 255, 255, 22));
		DrawRectOutline(dst, Rect(layout.panel_x, layout.frame_y, layout.panel_w, frame_h), Color(255, 255, 255, 32));

		if (header_dirty || !header_bitmap || header_bitmap->GetWidth() != layout.header_w || header_bitmap->GetHeight() != m.header_h) {
			RebuildHeaderBitmap(layout.header_w, m.header_h);
		}
		if (header_bitmap) dst.Blit(layout.header_x, layout.header_y, *header_bitmap, header_bitmap->GetRect(), Opacity::Opaque());
		BlitLogViewport(dst, layout.log_x, layout.log_y, layout.log_w, layout.log_h);

		if (total_content_h > layout.log_h) {
			int sb_x = layout.panel_x + layout.panel_w - 4;
			dst.FillRect(Rect(sb_x, layout.log_y, 2, layout.log_h), Color(255, 255, 255, 35));
			int thumb_h = std::max(12, layout.log_h * layout.log_h / total_content_h);
			int max_scroll = std::max(1, total_content_h - layout.log_h);
			int thumb_y = layout.log_y + (layout.log_h - thumb_h) * scroll_y / max_scroll;
			dst.FillRect(Rect(sb_x, thumb_y, 2, thumb_h), Color(255, 255, 255, 200));
		}
		if (composer_dirty || !composer_bitmap || composer_bitmap->GetWidth() != layout.composer_w || composer_bitmap->GetHeight() != m.composer_h) {
			RebuildComposerBitmap(layout.composer_w, m.composer_h);
		}
		if (ime_dirty) SyncImeBounds();
		if (composer_bitmap) dst.Blit(layout.composer_x, layout.composer_y, *composer_bitmap, composer_bitmap->GetRect(), Opacity::Opaque());

		last_popup_rect = {};
		if (emoji_picker_open) DrawEmojiPickerPopup(dst, layout.composer_x, layout.composer_y, layout.composer_w);
		else if (autocomplete_open) DrawAutocompletePopup(dst, layout.composer_x, layout.composer_y, layout.composer_w);
		else DrawSlashCommandPopup(dst, layout.composer_x, layout.composer_y, layout.composer_w, composer.text_u32, composer.cursor_pos);
		return;
	}

	if (!Scene::instance || (Scene::instance->type != Scene::Title && Scene::instance->type != Scene::Map)) return;
	if (!hud_pill_text.empty() && std::chrono::steady_clock::now() < hud_pill_until) {
		if (!hud_pill_bmp) {
			auto bf = Font::ChatFont();
			Rect bounds = Text::GetSize(*bf, hud_pill_text);
			if (bounds.width > 0 && bounds.height > 0) {
				hud_pill_bmp = Bitmap::Create(bounds.width + 12, bounds.height + 6, true);
				hud_pill_bmp->Fill(Color(20, 24, 32, 195));
				Text::Draw(*hud_pill_bmp, 6, 3, *bf, Color(240, 244, 255, 255), hud_pill_text);
			}
		}
		if (hud_pill_bmp) dst.Blit((sw - hud_pill_bmp->GetWidth()) / 2, static_cast<int>(sh * 0.12f), *hud_pill_bmp, hud_pill_bmp->GetRect(), Opacity::Opaque());
	}

	if (Game_Message::IsMessageActive() || toast_queue.empty()) return;
	auto now = std::chrono::steady_clock::now();
	const int max_toast_w = std::max(16, std::min(sw - 8, 300));
	int total_toast_h = 0;
	for (auto& t : toast_queue) {
		if (!IsToastVisible(t.item.type, t.item.channel)) continue;
		if (!t.item.bitmap || t.item.bitmap->GetHeight() != m.line_h || t.item.bitmap->GetWidth() > max_toast_w) {
			RebuildChatBitmap(t.item, max_toast_w, true);
		}
		if (t.item.bitmap) total_toast_h += t.item.bitmap->GetHeight() + 1;
	}
	if (total_toast_h > 0) {
		int cur_y = sh - total_toast_h - 4;
		for (auto& t : toast_queue) {
			if (!IsToastVisible(t.item.type, t.item.channel) || !t.item.bitmap) continue;
			auto rem_ms = std::chrono::duration_cast<std::chrono::milliseconds>(t.expires_at - now).count();
			float fade = (rem_ms >= 1500) ? 1.0f : std::clamp(static_cast<float>(rem_ms) / 1500.0f, 0.0f, 1.0f);
			if (fade <= 0.01f) { cur_y += t.item.bitmap->GetHeight() + 1; continue; }
			Color bg = ResolveChatEntryStyle(t.item.type, t.item.channel).bg_rgb;
			bg.alpha = static_cast<uint8_t>(185.0f * fade);
			dst.FillRect(Rect(2, cur_y, std::min(sw - 4, t.item.bitmap->GetWidth() + 2), t.item.bitmap->GetHeight() + 1), bg);
			dst.Blit(2, cur_y, *t.item.bitmap, t.item.bitmap->GetRect(), Opacity(static_cast<int>(255.0f * fade)));
			cur_y += t.item.bitmap->GetHeight() + 1;
		}
	}
}

} // namespace Multiplayer
