#ifndef EP_MULTIPLAYER_CHAT_INTERNAL_H
#define EP_MULTIPLAYER_CHAT_INTERNAL_H

#include "multiplayer/chat_panel.h"
#include "multiplayer/whitelist.h"
#include "bitmap.h"
#include "color.h"
#include "font.h"
#include "text.h"
#include "utils.h"
#include "multiplayer/text_input_buffer.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Multiplayer::chat_internal {

constexpr uint8_t kChatTypeHelpCard = 250;
constexpr size_t kMaxSentHistory = 32;
constexpr int kEmojiPickerCols = 8;

struct ChatSpan {
	enum class Kind { Text, Color, MpIcon };
	Kind kind = Kind::Text;
	std::string text;
	int color = 0;
	int col = 0;
	int row = 0;
};

// help_topic: 0=hidden/alias, 1=player, 2=privacy, 3=host, 4=oper, 5=dev
struct ChatCommandEntry {
	const char* name;
	const char* help;
	bool server_side;
	bool takes_args;
	uint8_t name_mode = 0; // 1=plain name, 2=quoted name
	uint8_t help_topic = 0;
};

inline constexpr ChatCommandEntry kChatCommands[] = {
	{ "help",        "/help [party | privacy | host | oper | dev]", false, true,  0, 0 },
	{ "l",           "/l <msg> - Local chat",                       false, true,  0, 1 },
	{ "g",           "/g <msg> - Global chat",                      false, true,  0, 1 },
	{ "p",           "/p <msg> - Party chat",                       false, true,  0, 1 },
	{ "me",          "/me <action>",                                true,  true,  0, 1 },
	{ "nick",        "/nick [name | clear]",                        false, true,  0, 1 },
	{ "who",         "/who - Players in Game Room",                 false, false, 0, 1 },
	{ "whois",       "/whois <player> - Player info",               false, true,  2, 1 },
	{ "rooms",       "/rooms - Populated maps",                     false, false, 0, 1 },
	{ "maps",        "/rooms - Populated maps",                     false, false, 0, 0 },
	{ "join",        "/join [host:port] [password]",                false, true,  0, 1 },
	{ "leave",       "/leave - Disconnect",                         false, false, 0, 1 },
	{ "scope",       "/scope [LOCAL | GLOBAL | PARTY]",             false, true,  0, 1 },
	{ "filter",      "/filter LOCAL | GLOBAL | PARTY | JOIN",       false, true,  0, 1 },
	{ "report",      "/report <player> [msgid:N] <reason>",         false, true,  2, 1 },
	{ "lobby",       "/lobby list | create | join | leave",         false, true,  0, 1 },
	{ "emojis",      "/emojis - Emoji picker",                      false, false, 0, 1 },
	{ "clear",       "/clear - Clear chat",                         false, false, 0, 1 },
	{ "mp",          "/mp - Multiplayer menu",                      false, false, 0, 1 },
	{ "party",       "/party create | list | join | leave | info",  false, true,  0, 0 },
	{ "block",       "/block <player> - Block player",              false, true,  2, 2 },
	{ "unblock",     "/unblock <player|#id> - Unblock",             false, true,  2, 2 },
	{ "ignore",      "/ignore <player> - Block player",             false, true,  2, 0 },
	{ "unignore",    "/unignore <player|#id> - Unblock",            false, true,  2, 0 },
	{ "blocklist",   "/blocklist - Blocked players",                false, false, 0, 2 },
	{ "private",     "/private [all | party | solo | hideparty]",   false, true,  0, 2 },
	{ "solo",        "/solo - Toggle solo stealth",                 false, false, 0, 2 },
	{ "hideloc",     "/hideloc [on | off] - Hide map ID",           false, true,  0, 2 },
	{ "hideguests",  "/hideguests [on | off] - Hide guests",        false, true,  0, 2 },
	{ "ids",         "/ids [on | off] - Show IDs (for msgid:N)",    false, true,  0, 2 },
	// Game Host / Co-Host
	{ "gm",          "/gm - Show Web GM code & Host Key",           false, false, 0, 3 },
	{ "hostkey",     "/hostkey - Show Web GM Host Key",             false, false, 0, 0 },
	{ "topic",       "/topic [text | clear] - Game Room topic",     false, true,  0, 3 },
	{ "say",         "/say <msg> - Announce to Game Room",          false, true,  0, 3 },
	{ "announce",    "/announce <msg> - Announce to Game Room",     false, true,  0, 0 },
	{ "alert",       "/alert <msg> - Alert Game Room",              false, true,  0, 3 },
	{ "mode",        "/mode [map_id] [+m | -m]",                    false, true,  0, 3 },
	{ "kick",        "/kick <player> [reason] - Remove from game",  false, true,  2, 3 },
	{ "mute",        "/mute <player> [reason] - Room mute",         false, true,  2, 3 },
	{ "tempmute",    "/tempmute <player> <dur> [reason]",           false, true,  2, 3 },
	{ "unmute",      "/unmute <player> - Remove room mute",         false, true,  2, 3 },
	{ "roomban",     "/roomban <player> [reason] - Game ban",       false, true,  2, 3 },
	{ "roomtempban", "/roomtempban <player> <dur> [reason]",        false, true,  2, 3 },
	{ "roomunban",   "/roomunban <ban_id> - Lift room ban",         false, true,  0, 3 },
	{ "roombans",    "/roombans - List room bans",                  false, false, 0, 3 },
	{ "roommutes",   "/roommutes - List room mutes",                false, false, 0, 3 },
	{ "cohost",      "/cohost <player> - Toggle Co-Host role",      false, true,  2, 3 },
	{ "transfer",    "/transfer <player> - Transfer Game Host",     false, true,  2, 3 },
	// Relay Admin
	{ "oper",        "/oper <password> - Relay Admin auth",         false, true,  0, 4 },
	{ "gwho",        "/gwho - All relay players",                   true,  false, 0, 4 },
	{ "gwhois",      "/gwhois <player> - Global player info",       true,  true,  2, 4 },
	{ "gsay",        "/gsay <msg> - Relay-wide announcement",       true,  true,  0, 4 },
	{ "galert",      "/galert <msg> - Relay-wide alert",            true,  true,  0, 4 },
	{ "gmotd",       "/gmotd [text] - Server MOTD",                 true,  true,  0, 4 },
	{ "motd",        "/motd [text] - Server MOTD",                  true,  true,  0, 0 },
	{ "gkick",       "/gkick <player> [reason] - Relay kick",       true,  true,  2, 4 },
	{ "gmute",       "/gmute <player|ip> [reason] - Global mute",   true,  true,  2, 4 },
	{ "gtempmute",   "/gtempmute <player|ip> <dur> [reason]",       true,  true,  2, 4 },
	{ "gunmute",     "/gunmute <player|ip> - Global unmute",        true,  true,  2, 4 },
	{ "mutes",       "/mutes - Active global mutes",                true,  false, 0, 4 },
	{ "ban",         "/ban <player|ip> [reason] - Global ban",      true,  true,  2, 4 },
	{ "tempban",     "/tempban <player|ip> <dur> [reason]",         true,  true,  2, 4 },
	{ "unban",       "/unban <ip|cidr> - Lift global ban",          true,  true,  0, 4 },
	{ "bans",        "/bans - Active global bans",                  true,  false, 0, 4 },
	{ "status",      "/status - Relay diagnostics",                 true,  false, 0, 4 },
	{ "restart",     "/restart - Restart alert",                    true,  false, 0, 4 },
	// Dev / Minigames
	{ "cmd",         "/cmd [@ch] <target> <code>, \"msg\", [p]",    false, true,  0, 5 },
	{ "remotecmd",   "/remotecmd on | off",                         false, true,  0, 5 },
	{ "sync",        "/sync pics | se | anims [on | off]",          false, true,  0, 5 },
};

inline std::pair<std::string_view, std::string_view> SplitTargetAndRest(std::string_view input) {
	std::string_view s = Utils::TrimWhitespace(input);
	if (s.empty()) return {{}, {}};
	if (s.front() == '"') {
		size_t close_idx = s.find('"', 1);
		if (close_idx != std::string_view::npos) {
			return {s.substr(1, close_idx - 1), Utils::TrimWhitespace(s.substr(close_idx + 1))};
		}
	}
	size_t sp = s.find(' ');
	if (sp == std::string_view::npos) return {s, {}};
	return {s.substr(0, sp), Utils::TrimWhitespace(s.substr(sp + 1))};
}

struct ChatLayoutRects {
	int panel_x, panel_w;
	int composer_x, composer_y, composer_w;
	int log_x, log_y, log_w, log_h;
	int offset_y, visible_log_top, header_x, header_y, header_w, frame_y;
};

inline ChatLayoutRects ComputeChatLayout(int sw, int sh, const ChatPanelDrawable::Metrics& m, int total_content_h = 0) {
	ChatLayoutRects r;
	r.panel_x = 2;
	r.panel_w = std::max(80, std::min(sw - 4, 340));
	r.composer_x = r.panel_x + 6;
	r.composer_w = std::max(8, r.panel_w - 12);
	r.composer_y = sh - m.composer_h - 6;
	int max_log_h = std::max(m.line_h * 4, static_cast<int>(sh * 0.54f));
	int avail_h = std::max(m.line_h * 2, sh - m.composer_h - m.header_h - 16);
	r.log_h = std::min(max_log_h, avail_h);
	r.log_y = r.composer_y - r.log_h - 3;
	r.log_x = r.panel_x + 6;
	r.log_w = std::max(8, r.panel_w - 14);
	r.offset_y = (total_content_h < r.log_h) ? (r.log_h - total_content_h) : 0;
	r.visible_log_top = r.log_y + r.offset_y;
	r.header_y = std::max(2, r.visible_log_top - m.header_h - 1);
	r.frame_y = std::max(0, r.header_y - 3);
	r.header_x = r.panel_x + 6;
	r.header_w = std::max(8, r.panel_w - 12);
	return r;
}

inline bool IsIdentChar(char c) {
	return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

inline bool ParseMpCoord(std::string_view token, int& out_col, int& out_row) {
	if (token.size() < 7 || token.compare(0, 3, "mp[") != 0 || token.back() != ']') return false;
	std::string_view inner = token.substr(3, token.size() - 4);
	size_t comma = inner.find(',');
	if (comma == std::string_view::npos || comma == 0 || comma + 1 >= inner.size()) return false;
	uint32_t col = 0, row = 0;
	if (!ParseStrictUint32(inner.substr(0, comma), col) || col > 255u
		|| !ParseStrictUint32(inner.substr(comma + 1), row) || row > 255u) return false;
	out_col = static_cast<int>(col);
	out_row = static_cast<int>(row);
	return true;
}

inline int MeasureSpansWidth(const Font& font, const std::vector<ChatSpan>& spans, int icon_w) {
	int total = 0;
	for (const auto& sp : spans) {
		if (sp.kind == ChatSpan::Kind::MpIcon) total += icon_w;
		else if (sp.kind == ChatSpan::Kind::Text) total += Text::GetSize(font, sp.text).width;
	}
	return total;
}

struct ChatPopupRow {
	std::string_view label;
	int ico_col = -1;
	int ico_row = 0;
};

inline int DrawChatPopupBox(Bitmap& dst, int x, int composer_y, int pop_w, int pop_h) {
	int pop_y = std::max(2, composer_y - pop_h - 1);
	DrawHighlightedRect(dst, Rect(x, pop_y, pop_w, pop_h), Color(30, 36, 48, 244), 36);
	return pop_y;
}

Rect DrawChatPopupList(
	Bitmap& dst, int x, int composer_y, int max_w,
	const std::vector<ChatPopupRow>& rows, size_t selected_idx,
	bool with_icons, uint8_t sel_alpha = 200,
	Color sel_fg = Color(248, 250, 252, 255));

std::vector<ChatSpan> ParseChatSpans(std::string_view text, bool allow_color_tags = false, bool allow_status_icons = false);
std::vector<ChatSpan> EllipsizeChatSpans(
	const Font& font, const std::vector<ChatSpan>& spans, int max_width, int icon_w);
std::vector<std::vector<ChatSpan>> WrapChatSpansImpl(
	const Font& font, const std::vector<ChatSpan>& spans,
	int first_max_width, int next_max_width, int icon_w, int base_color);
using Multiplayer::DrawMpIcon;
int DrawChatSpansLine(
	Bitmap& dst, int x, int y, int line_h, const Font& font,
	const Bitmap& sys, const std::vector<ChatSpan>& line,
	Color default_rgba = Color(242, 245, 250, 255));

std::vector<std::string> CollectKnownChatNames(const std::vector<std::string>& extra_names = {});
bool TryCompleteSlashOrMention(
	TextInputBuffer& view, const Font& font,
	const std::vector<std::string>& extra_player_names = {});
void DrawSlashCommandPopup(
	Bitmap& dst, int anchor_x, int composer_y, int max_w,
	const std::u32string& composer_u32, size_t cursor_pos);
bool ParseSlashEventCommand(
	std::string_view input, int32_t& out_code, std::string& out_str,
	std::vector<int32_t>& out_params, std::string& out_err);

} // namespace Multiplayer::chat_internal

#endif
