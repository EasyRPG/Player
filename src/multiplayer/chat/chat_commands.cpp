#include "multiplayer/chat/chat_internal.h"
#include "multiplayer/chat_filter.h"
#include "json_helper.h"
#include "color.h"
#include "game_interpreter.h"
#include "multiplayer/mp_client.h"
#include "multiplayer/net_address.h"
#include "multiplayer/text_input_buffer.h"
#include "player.h"
#include "scene.h"
#include "scene_multiplayer.h"
#include <limits>
#include <unordered_set>

namespace Multiplayer {
using namespace chat_internal;

namespace {
std::string BuildGmUrlInline(std::string_view endpoint) {
	const auto& info = MP().GetServerInfo();
	return ResolveGmUrl(endpoint, info.gm_url, info.server_features, IsEndpointTls(endpoint));
}

bool ParseDurationSec(std::string_view raw, uint32_t& out_sec) {
	std::string_view s = Utils::TrimWhitespace(raw);
	if (s.empty()) return false;
	uint64_t total = 0;
	size_t i = 0;
	while (i < s.size()) {
		if (!std::isdigit(static_cast<unsigned char>(s[i]))) return false;
		uint64_t val = 0;
		while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
			val = val * 10 + static_cast<uint64_t>(s[i] - '0');
			if (val > 3650ull * 86400ull) return false;
			++i;
		}
		if (i >= s.size()) return false;
		char u = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i++])));
		uint64_t mult = (u == 's') ? 1 : (u == 'm') ? 60 : (u == 'h') ? 3600 : (u == 'd') ? 86400 : 0;
		if (mult == 0) return false;
		total += val * mult;
		if (total > 3650ull * 86400ull) return false;
	}
	if (total == 0) return false;
	out_sec = static_cast<uint32_t>(std::min<uint64_t>(total, std::numeric_limits<uint32_t>::max()));
	return true;
}

uint32_t ResolveLobbyMemberId(std::string_view tok) {
	std::string_view clean = tok;
	if (!clean.empty() && clean.front() == '#') clean.remove_prefix(1);
	uint32_t id = 0;
	if (ParseStrictUint32(clean, id) && id > 0) return id;
	std::string nl = Utils::LowerCase(tok);
	for (const auto& m : MP().GetLobbyMembers()) {
		if (Utils::LowerCase(m.name) == nl) return m.player_id;
	}
	return 0;
}

bool IsSensitiveChatCommand(std::string_view trimmed) {
	auto strip_channel_alias = [](std::string_view s) {
		std::string low = Utils::LowerCase(s);
		if (StartsWith(low, "/l ") || StartsWith(low, "/g ") || StartsWith(low, "/p ")) {
			return Utils::TrimWhitespace(s.substr(3));
		}
		return s;
	};
	std::string_view s = strip_channel_alias(trimmed);
	if (s.empty() || s.front() != '/') return false;
	auto [cmd_raw, rest] = SplitTargetAndRest(s.substr(1));
	std::string cmd = Utils::LowerCase(cmd_raw);
	if (cmd == "oper") return !rest.empty();
	if (cmd == "join") {
		auto [ep, pw] = SplitTargetAndRest(rest);
		return !ep.empty() && !pw.empty();
	}
	if (cmd == "party") {
		auto [sub_raw, arg] = SplitTargetAndRest(rest);
		std::string sub = Utils::LowerCase(sub_raw);
		if (sub == "create" || sub == "join") {
			auto [name, pw] = SplitTargetAndRest(arg);
			return !name.empty() && !pw.empty();
		}
		if (sub == "pass") {
			return !arg.empty() && Utils::LowerCase(arg) != "clear";
		}
	}
	if (cmd == "lobby") {
		auto [sub_raw, arg] = SplitTargetAndRest(rest);
		std::string sub = Utils::LowerCase(sub_raw);
		if (sub == "join" || sub == "create") {
			auto [name, pw] = SplitTargetAndRest(arg);
			return !name.empty() && !pw.empty();
		}
	}
	return false;
}
} // namespace

namespace chat_internal {

std::string LongestCommonPrefix(const std::vector<std::string>& items) {
	if (items.empty()) return {};
	std::string prefix = items[0];
	for (size_t i = 1; i < items.size() && !prefix.empty(); ++i) {
		size_t j = 0;
		const size_t lim = std::min(prefix.size(), items[i].size());
		while (j < lim && std::tolower(static_cast<unsigned char>(prefix[j])) == std::tolower(static_cast<unsigned char>(items[i][j]))) ++j;
		prefix.resize(j);
	}
	return prefix;
}

std::vector<std::string> CollectKnownChatNames(const std::vector<std::string>& extra_names) {
	std::vector<std::string> names;
	std::unordered_set<std::string> seen;
	auto add_unique = [&](const std::string& n) {
		if (!n.empty() && seen.insert(Utils::LowerCase(n)).second) names.push_back(n);
	};
	for (const auto& m : MP().GetLobbyMembers()) add_unique(m.name);
	for (const auto& peer : MP().GetPeerSnapshots()) add_unique(peer.name);
	for (const auto& mem : MP().GetLocalPartyInfo().members) add_unique(mem.name);
	for (const auto& extra : extra_names) add_unique(extra);
	return names;
}

bool TryCompleteSlashOrMention(
	TextInputBuffer& view, const Font& font, const std::vector<std::string>& extra_player_names)
{
	if (view.cursor_pos == 0) return false;

	auto replace_range = [&](size_t start, const std::string& utf8) {
		std::u32string rep = Utils::DecodeUTF32(utf8);
		if (view.text_u32.size() - (view.cursor_pos - start) + rep.size() > view.max_chars) return false;
		view.text_u32.erase(start, view.cursor_pos - start);
		view.text_u32.insert(start, rep);
		view.cursor_pos = start + rep.size();
		view.select_anchor = view.cursor_pos;
		view.selection_active = false;
		view.RecomputeWidths(font);
		return true;
	};

	auto apply_matches = [&](size_t start, const std::string& query, const std::vector<std::string>& matches, bool add_space) {
		if (matches.empty()) return false;
		if (matches.size() == 1) return replace_range(start, matches[0] + (add_space ? " " : ""));
		std::string q_lower = Utils::LowerCase(query);
		for (size_t i = 0; i < matches.size(); ++i) {
			if (Utils::LowerCase(matches[i]) == q_lower) return replace_range(start, matches[(i + 1) % matches.size()]);
		}
		std::string lcp = LongestCommonPrefix(matches);
		if (lcp.size() > query.size()) return replace_range(start, lcp);
		return replace_range(start, matches[0]);
	};

	auto match_names = [&](const std::string& q_lower, bool quote_spaces) {
		std::vector<std::string> out;
		for (const auto& name : CollectKnownChatNames(extra_player_names)) {
			std::string nl = Utils::LowerCase(name);
			if (nl.size() >= q_lower.size() && nl.compare(0, q_lower.size(), q_lower) == 0) {
				out.push_back((quote_spaces && name.find(' ') != std::string::npos) ? ("\"" + name + "\"") : name);
			}
		}
		return out;
	};

	if (view.text_u32[0] == U'/') {
		bool has_space = false;
		for (size_t i = 1; i < view.cursor_pos; ++i) {
			if (view.text_u32[i] == U' ') { has_space = true; break; }
		}
		if (!has_space) {
			std::string query = Utils::LowerCase(Utils::EncodeUTF(view.text_u32.substr(1, view.cursor_pos - 1)));
			std::vector<std::string> matches;
			bool single_takes_args = false;
			for (const auto& entry : kChatCommands) {
				std::string_view cname(entry.name);
				if (cname.size() >= query.size() && cname.compare(0, query.size(), query) == 0) {
					matches.emplace_back(entry.name);
					single_takes_args = entry.takes_args;
				}
			}
			return apply_matches(1, query, matches, matches.size() == 1 && single_takes_args);
		}
	}

	size_t scan = view.cursor_pos;
	while (scan > 0 && view.text_u32[scan - 1] != U' ' && view.text_u32[scan - 1] != U'@') --scan;
	if (scan > 0 && view.text_u32[scan - 1] == U'@') {
		std::string before = Utils::LowerCase(Utils::EncodeUTF(view.text_u32.substr(0, scan)));
		std::string query = Utils::EncodeUTF(view.text_u32.substr(scan, view.cursor_pos - scan));
		if (StartsWith(before, "/cmd ")) {
			std::vector<std::string> ch_matches;
			std::string ql = Utils::LowerCase(query);
			for (const auto& pair : ParseChannelRulePairs(MP().GetRelayLimits().channel_command_codes)) {
				if (StartsWith(Utils::LowerCase(pair.first), ql)) ch_matches.push_back(pair.first);
			}
			return apply_matches(scan, query, ch_matches, true);
		}
		return apply_matches(scan, query, match_names(Utils::LowerCase(query), false), true);
	}

	if (view.text_u32[0] == U'/') {
		std::string before = Utils::EncodeUTF(view.text_u32.substr(0, view.cursor_pos));
		std::string before_lower = Utils::LowerCase(before);
		auto try_list = [&](std::string_view pfx, const std::vector<std::string>& opts) -> bool {
			if (!StartsWith(before_lower, pfx)) return false;
			size_t start_cp = static_cast<size_t>(Utils::UTF8Length(std::string_view(before).substr(0, pfx.size())));
			std::string q = Utils::LowerCase(before.substr(pfx.size()));
			std::vector<std::string> matches;
			for (const auto& o : opts) {
				if (StartsWith(Utils::LowerCase(o), q)) matches.push_back(o);
			}
			return apply_matches(start_cp, before.substr(pfx.size()), matches, matches.size() == 1);
		};
		auto try_name_pfx = [&](std::string_view pfx, bool quote) -> bool {
			if (!StartsWith(before_lower, pfx)) return false;
			size_t start_cp = static_cast<size_t>(Utils::UTF8Length(std::string_view(before).substr(0, pfx.size())));
			std::string raw_arg = before.substr(pfx.size()), q = raw_arg;
			if (!q.empty() && q.front() == '"') q.erase(q.begin());
			if (!q.empty() && q.back() == '"') q.pop_back();
			auto ms = match_names(Utils::LowerCase(q), quote);
			return !ms.empty() && apply_matches(start_cp, raw_arg, ms, quote);
		};
		for (const auto& e : kChatCommands) {
			if (e.name_mode && try_name_pfx(std::string("/") + e.name + " ", e.name_mode == 2)) return true;
		}
		if (try_name_pfx("/party kick ", true) || try_name_pfx("/party transfer ", true)) return true;
		if (try_list("/private ", {"all", "party", "solo", "hideparty"})) return true;
		if (try_list("/party ", {"create", "join", "leave", "list", "info", "kick", "transfer", "desc", "pass", "disband"})) return true;
		if (try_list("/lobby ", {"list", "create", "join", "leave"})) return true;
		if (try_list("/help ", {"player", "party", "privacy", "host", "oper", "dev"})) return true;
		if (try_list("/sync ", {"pics", "se", "anims"})) return true;
		if (StartsWith(before_lower, "/lobby join ")) {
			std::vector<std::string> targets;
			for (const auto& l : MP().GetLobbyList()) {
				if (!l.code.empty()) targets.push_back(l.code);
			}
			return try_list("/lobby join ", targets);
		}
	}
	return false;
}

void DrawSlashCommandPopup(
	Bitmap& dst, int anchor_x, int composer_y, int max_w,
	const std::u32string& composer_u32, size_t cursor_pos)
{
	if (composer_u32.empty() || composer_u32[0] != U'/') return;
	if (composer_u32.size() >= 2 && composer_u32[1] == U'/') return;

	size_t space_pos = composer_u32.find(U' ');
	if (space_pos != std::u32string::npos && cursor_pos > space_pos) {
		std::string typed_cmd = Utils::LowerCase(Utils::EncodeUTF(composer_u32.substr(1, space_pos - 1)));
		for (const auto& entry : kChatCommands) {
			if (typed_cmd == entry.name) {
				DrawChatPopupList(dst, anchor_x, composer_y, max_w, {{entry.help}}, 0, false, 0, Color(168, 199, 250, 255));
				return;
			}
		}
		return;
	}

	std::string query = Utils::LowerCase(Utils::EncodeUTF(composer_u32.substr(1, cursor_pos - 1)));
	std::vector<ChatPopupRow> rows;
	for (const auto& entry : kChatCommands) {
		std::string_view cname(entry.name);
		if (cname.size() >= query.size() && cname.compare(0, query.size(), query) == 0) {
			rows.push_back({entry.help});
			if (rows.size() >= 7) break;
		}
	}
	if (!rows.empty()) DrawChatPopupList(dst, anchor_x, composer_y, max_w, rows, 0, false, 0, Color(196, 206, 222, 255));
}

bool ParseSlashEventCommand(
	std::string_view input, int32_t& out_code, std::string& out_str,
	std::vector<int32_t>& out_params, std::string& out_err)
{
	out_code = 0; out_str.clear(); out_params.clear(); out_err.clear();
	if (!IsValidUtf8(input)) { out_err = "Invalid UTF-8 or NUL byte"; return false; }
#ifdef HAVE_NLOHMANN_JSON
	std::string wrapped = "[" + std::string(input) + "]";
	auto parsed = Json_Helper::Parse(wrapped);
	if (!parsed || !parsed->is_array() || parsed->empty()) {
		out_err = "Expected: <code>, \"msg\", [params]";
		return false;
	}
	if (!(*parsed)[0].is_number_integer() || (*parsed)[0].is_number_float()) {
		out_err = "Expected integer command code";
		return false;
	}
	int64_t c = (*parsed)[0].get<int64_t>();
	if (c <= 0 || c > std::numeric_limits<int32_t>::max()) {
		out_err = "Command code out of range";
		return false;
	}
	out_code = static_cast<int32_t>(c);
	size_t next_idx = 1;
	if (next_idx < parsed->size() && (*parsed)[next_idx].is_string()) {
		out_str = (*parsed)[next_idx].get<std::string>();
		if (!IsValidUtf8(out_str) || out_str.size() > 200) {
			out_err = "Command string invalid or >200 bytes";
			return false;
		}
		++next_idx;
	}
	if (next_idx < parsed->size()) {
		if (!(*parsed)[next_idx].is_array()) { out_err = "Expected params array"; return false; }
		if ((*parsed)[next_idx].size() > 16) { out_err = "Max 16 params"; return false; }
		for (const auto& item : (*parsed)[next_idx]) {
			if (!item.is_number_integer() || item.is_number_float()) { out_err = "Params must be integers"; return false; }
			int64_t iv = item.get<int64_t>();
			if (iv < std::numeric_limits<int32_t>::min() || iv > std::numeric_limits<int32_t>::max()) {
				out_err = "Parameter out of 32-bit range";
				return false;
			}
			out_params.push_back(static_cast<int32_t>(iv));
		}
		++next_idx;
	}
	if (next_idx != parsed->size()) { out_err = "Unexpected extra arguments"; return false; }
	return true;
#else
	(void)input;
	out_err = "JSON support disabled";
	return false;
#endif
}

} // namespace chat_internal

void ChatPanelDrawable::PushSentHistory(std::string_view line) {
	if (line.empty()) return;
	if (sent_history.empty() || sent_history.back() != line) {
		sent_history.emplace_back(line);
		while (sent_history.size() > kMaxSentHistory) sent_history.pop_front();
	}
	sent_history_idx = -1;
	sent_draft.clear();
}

void ChatPanelDrawable::RunCommandOrSend(std::string_view line) {
	std::string_view trimmed = Utils::TrimWhitespace(line);
	if (trimmed.empty()) return;

	if (!IsSensitiveChatCommand(trimmed)) PushSentHistory(trimmed);

	// Literal // escape forwards untouched to relay (which strips one leading slash).
	if (trimmed.size() >= 2 && trimmed[0] == '/' && trimmed[1] == '/') {
		MP().SendChat(active_channel, trimmed);
		return;
	}
	if (trimmed.front() != '/') {
		MP().SendChat(active_channel, trimmed);
		return;
	}

	auto [cmd_raw, rest] = SplitTargetAndRest(trimmed.substr(1));
	std::string cmd = Utils::LowerCase(cmd_raw);

	auto rpc_feedback = [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
		if (!ok && !msg.empty()) ChatOverlay().PushInfo(msg);
	};

	if (cmd == "clear") { ResetHistory(); sent_history.clear(); sent_history_idx = -1; sent_draft.clear(); return; }

	if (cmd == "help") {
		const std::string topic = Utils::LowerCase(rest);
		auto format_topic = [](const char* title, uint8_t tid, const char* footer) {
			std::string body(title);
			for (const auto& e : kChatCommands) {
				if (e.help_topic != tid) continue;
				std::string_view h(e.help);
				size_t sep = h.find(" - ");
				std::string_view lhs = (sep == std::string_view::npos) ? h : h.substr(0, sep);
				size_t sp1 = lhs.find(' ');
				body += "\n\\c[1]" + std::string(lhs.substr(0, sp1));
				if (sp1 != std::string_view::npos) body += " \\c[2]" + std::string(lhs.substr(sp1 + 1));
				if (sep != std::string_view::npos) body += "\\c[0] - \\c[3]" + std::string(h.substr(sep + 3));
				body += "\\c[0]";
			}
			if (footer) { body += "\n\\c[3]"; body += footer; }
			return body;
		};
		if (topic == "party" || topic == "p") {
			PushHelpCard(0,
				"Help: Parties\n"
				"\\c[1]/party create \\c[2]<name> [pass]\\c[0] | \\c[1]join \\c[2]<party> [pass]\\c[0] | \\c[1]leave\\c[0]\n"
				"\\c[1]/party list\\c[0] | \\c[1]info\\c[0] | \\c[1]kick | transfer \\c[2]<player>\\c[0]\n"
				"\\c[1]/party desc \\c[2]<text>\\c[0] | \\c[1]pass \\c[2]<pass|clear>\\c[0] | \\c[1]disband\\c[0]");
		} else if (topic == "privacy" || topic == "block" || topic == "ignore") {
			PushHelpCard(0, format_topic("Help: Privacy & Blocking (use /ids on for msgid:N)", 2, "See also: /help party, /help host"));
		} else if (topic == "host" || topic == "cohost" || topic == "mod") {
			PushHelpCard(2, format_topic("Help: Game Host / Co-Host", 3, "See also: /help oper, /help dev"));
		} else if (topic == "oper" || topic == "admin") {
			PushHelpCard(2, format_topic("Help: Relay Admin (infrastructure)", 4, "See also: /help host, /help dev"));
		} else if (topic == "dev" || topic == "cmd" || topic == "events" || topic == "kv") {
			PushHelpCard(3, format_topic("Help: Minigame & Dev", 5, "See also: /help host"));
		} else {
			PushHelpCard(0, format_topic("Help: Player  (/help party | privacy | host | oper | dev)", 1, "Tip: prefix // to send a literal leading slash."));
		}
		return;
	}

	if (cmd == "mp" || cmd == "menu") {
		SetFocused(false);
		if (Scene::instance && Scene::instance->type == Scene::Map) {
			Scene::instance->SetRequestedScene(std::make_shared<Scene_Multiplayer>());
		} else if (Scene::instance && Scene::instance->type == Scene::Title) {
			Scene::Push(std::make_shared<Scene_Multiplayer>());
		} else {
			PushInfo("Open Multiplayer from Settings or Title.");
		}
		return;
	}

	if (cmd == "l" || cmd == "g" || cmd == "p") {
		if (!rest.empty()) {
			ChatChannel ch = (cmd == "g") ? ChatChannel::GLOBAL : (cmd == "p") ? ChatChannel::PARTY : ChatChannel::LOCAL;
			// Escape leading '/' so '/l /oper pw' sends literal text instead of executing /oper.
			std::string body = (rest.front() == '/') ? ("/" + std::string(rest)) : std::string(rest);
			MP().SendChat(ch, body);
		} else {
			PushInfo("Usage: /" + cmd + " <message>");
		}
		return;
	}

	if (cmd == "emojis") { emoji_picker_open = true; autocomplete_open = false; return; }

	if (cmd == "me") {
		if (rest.empty()) { PushInfo("Usage: /me <action>"); return; }
		if (!MP().IsConnected()) { PushInfo("Not connected."); return; }
		MP().SendChat(active_channel, trimmed);
		return;
	}

	if (cmd == "gm" || cmd == "hostkey") {
		if (!MP().IsInLobby() || MP().GetServerMode() == static_cast<uint8_t>(ServerMode::SINGLE_GAME)) {
			PushInfo("Join or create a hosted Game Room first.");
			return;
		}
		if (!MP().IsLobbyHost()) {
			PushInfo("Only the Game Host can view the Host Key.");
			return;
		}
		std::string url = BuildGmUrlInline(MP().GetActiveEndpoint());
		PushInfo("Web GM: " + (url.empty() ? std::string("(isolated/not advertised)") : url)
			+ " | Code: " + MP().GetCurrentLobby().code
			+ " | Host Key: " + (MP().GetLobbyHostKey().empty() ? "(not received)" : MP().GetLobbyHostKey()));
		return;
	}

	if (cmd == "topic") {
		if (!MP().IsInLobby()) { PushInfo("Join a hosted Game Room first."); return; }
		if (rest.empty()) {
			const auto& t = MP().GetCurrentLobby().topic;
			PushInfo(t.empty() ? "No game topic set." : ("Topic: " + t));
			return;
		}
		if (!MP().IsLobbyModerator()) { PushInfo("Only Game Host or Co-Host can edit the topic."); return; }
		std::string_view next_topic = (Utils::LowerCase(rest) == "clear") ? std::string_view() : rest;
		MP().UpdateLobbyTopic(next_topic, [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
			ChatOverlay().PushInfo(ok ? "Game topic updated." : std::string(msg));
		});
		return;
	}

	if (cmd == "oper") {
		if (rest.empty()) { PushInfo("Usage: /oper <admin_password>"); return; }
		MP().SendOperAuth(rest, [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
			ChatOverlay().PushInfo(ok ? "Authenticated as Relay Admin." : std::string(msg));
		});
		return;
	}

	if (cmd == "who") {
		MsgGameQuery q; q.kind = QUERY_WHO;
		MP().SendGameQuery(q, [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>& data) {
			if (!ok) { ChatOverlay().PushInfo(msg); return; }
			ChatOverlay().PushInfo(data.empty() ? "No players." : std::string(data.begin(), data.end()));
		});
		return;
	}

	if (cmd == "whois") {
		auto tok = SplitTargetAndRest(rest).first;
		if (tok.empty()) { PushInfo("Usage: /whois <player | #id>"); return; }
		MsgGameQuery q; q.kind = QUERY_WHOIS; q.target_str = std::string(tok);
		MP().SendGameQuery(q, [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>& data) {
			if (!ok) { ChatOverlay().PushInfo(msg); return; }
			ChatOverlay().PushInfo(std::string(data.begin(), data.end()));
		});
		return;
	}

	if (cmd == "rooms" || cmd == "maps") {
		MsgGameQuery q; q.kind = QUERY_MAPS;
		MP().SendGameQuery(q, [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>& data) {
			if (!ok) { ChatOverlay().PushInfo(msg); return; }
			ChatOverlay().PushInfo(std::string(data.begin(), data.end()));
		});
		return;
	}

	if (cmd == "block" || cmd == "ignore" || cmd == "unblock" || cmd == "unignore") {
		auto tok = SplitTargetAndRest(rest).first;
		if (tok.empty()) { PushInfo("Usage: /" + cmd + " <player | #id>"); return; }
		MsgBlockOp op;
		op.action = (cmd == "block" || cmd == "ignore") ? BLOCK_OP_BLOCK : BLOCK_OP_UNBLOCK;
		op.target_str = std::string(tok);
		op.target_player_id = ResolveLobbyMemberId(tok);
		MP().SendBlockOp(op, [cmd](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
			ChatOverlay().PushInfo(ok ? (cmd + " updated.") : std::string(msg));
		});
		return;
	}

	if (cmd == "blocklist") {
		MsgGameQuery q; q.kind = QUERY_BLOCKLIST;
		MP().SendGameQuery(q, [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>& data) {
			if (!ok) { ChatOverlay().PushInfo(msg); return; }
			ChatOverlay().PushInfo(std::string(data.begin(), data.end()));
		});
		return;
	}

	if (cmd == "report") {
		auto [tok, tail] = SplitTargetAndRest(rest);
		if (tok.empty()) { PushInfo("Usage: /report <player> [msgid:N] <reason>"); return; }
		uint32_t tid = ResolveLobbyMemberId(tok);
		if (tid == 0) { PushInfo("Player not found in this Game Room."); return; }
		uint32_t mid = 0;
		if (StartsWith(Utils::LowerCase(tail), "msgid:")) {
			auto [mtok, rem] = SplitTargetAndRest(tail.substr(6));
			ParseStrictUint32(mtok, mid);
			tail = rem;
		}
		if (tail.empty()) { PushInfo("Report reason is required."); return; }
		MP().SendReportSubmit(tid, mid, tail, [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
			ChatOverlay().PushInfo(ok ? "Report submitted to Game Host / Co-Hosts." : std::string(msg));
		});
		return;
	}

	if (cmd == "party") {
		auto [sub_raw, arg] = SplitTargetAndRest(rest);
		std::string sub = Utils::LowerCase(sub_raw);
		if (sub == "list" || sub == "info") {
			MsgGameQuery q; q.kind = (sub == "list") ? QUERY_PARTY_LIST : QUERY_PARTY_INFO;
			MP().SendGameQuery(q, [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>& data) {
				if (!ok) { ChatOverlay().PushInfo(msg); return; }
				ChatOverlay().PushInfo(std::string(data.begin(), data.end()));
			});
			return;
		}
		MsgPartyOp op;
		if (sub == "create") {
			auto [nm, pw] = SplitTargetAndRest(arg);
			if (nm.empty()) { PushInfo("Usage: /party create <name> [password]"); return; }
			op.action = PARTY_OP_CREATE; op.name_or_target = std::string(nm); op.password = std::string(pw);
		} else if (sub == "join") {
			auto [tg, pw] = SplitTargetAndRest(arg);
			if (tg.empty()) { PushInfo("Usage: /party join <party|#id> [password]"); return; }
			op.action = PARTY_OP_JOIN; op.name_or_target = std::string(tg); op.password = std::string(pw);
		} else if (sub == "leave") {
			op.action = PARTY_OP_LEAVE;
		} else if (sub == "kick" || sub == "transfer") {
			auto tg = SplitTargetAndRest(arg).first;
			op.action = (sub == "kick") ? PARTY_OP_KICK : PARTY_OP_TRANSFER;
			op.target_player_id = ResolveLobbyMemberId(tg);
			if (op.target_player_id == 0) { PushInfo("Player not found."); return; }
		} else if (sub == "desc") {
			op.action = PARTY_OP_DESC; op.description = std::string(arg);
		} else if (sub == "pass") {
			op.action = PARTY_OP_PASS;
			op.password = (Utils::LowerCase(arg) == "clear") ? std::string() : std::string(arg);
		} else if (sub == "disband") {
			op.action = PARTY_OP_DISBAND;
		} else {
			PushInfo("Usage: /party create | list | join | leave | info | kick | transfer | desc | pass | disband");
			return;
		}
		MP().SendPartyOp(op, rpc_feedback);
		return;
	}

	if (cmd == "mode") {
		if (!MP().IsInLobby()) { PushInfo("Join a Game Room first."); return; }
		MsgRoomMod rm;
		if (rest.empty()) {
			rm.room_id = MP().GetRoomId(); rm.action = ROOM_MOD_GET_MODE;
		} else if (Utils::LowerCase(rest) == "+m" || Utils::LowerCase(rest) == "-m") {
			rm.room_id = MP().GetRoomId(); rm.action = ROOM_MOD_SET_MODE; rm.moderated = (rest == "+m" || rest == "+M") ? 1 : 0;
		} else {
			auto [t1, t2] = SplitTargetAndRest(rest);
			uint32_t rid = 0;
			if (!ParseStrictUint32(t1, rid) || rid == 0) { PushInfo("Usage: /mode [map_id] [+m | -m]"); return; }
			rm.room_id = static_cast<int32_t>(rid);
			if (t2.empty()) rm.action = ROOM_MOD_GET_MODE;
			else { rm.action = ROOM_MOD_SET_MODE; rm.moderated = (Utils::LowerCase(t2) == "+m") ? 1 : 0; }
		}
		MP().SendRoomMod(rm, [rm](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>& data) {
			if (!ok) { ChatOverlay().PushInfo(msg); return; }
			if (rm.action == ROOM_MOD_GET_MODE) {
				bool m = !data.empty() && data[0] != 0;
				ChatOverlay().PushInfo("Map #" + std::to_string(rm.room_id) + " mode: " + (m ? "+m" : "-m"));
			} else {
				ChatOverlay().PushInfo("Map #" + std::to_string(rm.room_id) + " updated.");
			}
		});
		return;
	}

	if (cmd == "say" || cmd == "announce" || cmd == "alert") {
		if (rest.empty()) { PushInfo("Usage: /" + cmd + " <message>"); return; }
		if (StartsWith(Utils::LowerCase(rest), "all:")) {
			MP().SendChat(ChatChannel::GLOBAL, trimmed);
			return;
		}
		MP().SendGameBroadcast(cmd == "alert" ? 1 : 0, rest, rpc_feedback);
		return;
	}

	if (cmd == "kick" || cmd == "mute" || cmd == "tempmute" || cmd == "unmute"
		|| cmd == "roomban" || cmd == "roomtempban" || cmd == "roomunban"
		|| cmd == "cohost" || cmd == "transfer") {
		MsgGameModPlayer gm;
		if (cmd == "roomunban") {
			gm.action = MOD_ACTION_UNBAN; gm.token_or_ban_id = std::string(rest);
		} else {
			auto [tok, tail] = SplitTargetAndRest(rest);
			gm.target_player_id = ResolveLobbyMemberId(tok);
			if (gm.target_player_id == 0 && cmd == "unmute" && !tok.empty()) {
				gm.action = MOD_ACTION_UNMUTE;
				gm.token_or_ban_id = std::string(tok);
			} else if (gm.target_player_id == 0) {
				PushInfo("Player not found in this Game Room.");
				return;
			} else if (cmd == "kick") { gm.action = MOD_ACTION_KICK; gm.reason = std::string(tail); }
			else if (cmd == "mute") { gm.action = MOD_ACTION_MUTE; gm.reason = std::string(tail); }
			else if (cmd == "unmute") { gm.action = MOD_ACTION_UNMUTE; }
			else if (cmd == "roomban") { gm.action = MOD_ACTION_BAN; gm.reason = std::string(tail); }
			else if (cmd == "cohost") {
				bool is_co = false;
				for (uint32_t cid : MP().GetCurrentLobby().cohost_ids) if (cid == gm.target_player_id) is_co = true;
				gm.action = is_co ? MOD_ACTION_REMOVE_COHOST : MOD_ACTION_SET_COHOST;
			} else if (cmd == "transfer") { gm.action = MOD_ACTION_TRANSFER_HOST; }
			else {
				auto [dur_s, rem] = SplitTargetAndRest(tail);
				if (!ParseDurationSec(dur_s, gm.duration_sec)) { PushInfo("Invalid duration (e.g. 60s, 30m, 1h, 7d)."); return; }
				gm.action = (cmd == "tempmute") ? MOD_ACTION_TEMPMUTE : MOD_ACTION_TEMPBAN;
				gm.reason = std::string(rem);
			}
		}
		MP().SendGameModPlayer(gm, [cmd](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
			ChatOverlay().PushInfo(ok ? ("/" + cmd + " done.") : std::string(msg));
		});
		return;
	}

	if (cmd == "roombans" || cmd == "roommutes") {
		MsgGameQuery q; q.kind = (cmd == "roombans") ? QUERY_ROOM_BANS : QUERY_ROOM_MUTES;
		MP().SendGameQuery(q, [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>& data) {
			ChatOverlay().PushInfo(ok ? std::string(data.begin(), data.end()) : std::string(msg));
		});
		return;
	}

	if (cmd == "lobby") {
		auto [sub_raw, arg] = SplitTargetAndRest(rest);
		std::string sub = Utils::LowerCase(sub_raw);
		std::string relay = MP().IsConnected() ? MP().GetActiveEndpoint() : ParseRelayServerList(MP().GetConfig().relay_servers.Get()).front();
		if (sub == "list") {
			MP().RequestLobbyList(relay, 0, 50, arg, false);
			PushInfo("Requested Game Room list from " + relay + "...");
		} else if (sub == "create") {
			auto [nm, pw] = SplitTargetAndRest(arg);
			MsgLobbyCreate req;
			req.name = nm.empty() ? "My Game Room" : std::string(nm);
			req.fingerprint = MP().GetLocalGameFingerprint();
			req.password = std::string(pw);
			req.is_public = MP().GetConfig().lobby_public.Get() ? 1 : 0;
			req.share_code = 1;
			req.max_players = static_cast<uint16_t>(MP().GetConfig().lobby_max_players.Get());
			const auto& lim = MP().GetRelayLimits();
			req.preset = lim.default_room_preset.empty() ? "all_enabled" : lim.default_room_preset;
			req.policy = MP().PresetLobbyRules(req.preset, lim);
			MP().CreateLobbyOn(relay, std::move(req), [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
				ChatOverlay().PushInfo(ok ? "Game Room created." : std::string(msg));
			});
		} else if (sub == "join" && !arg.empty()) {
			auto [target, pw] = SplitTargetAndRest(arg);
			MP().JoinLobbyOn(relay, target, pw, [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
				ChatOverlay().PushInfo(ok ? "Joined Game Room." : std::string(msg));
			});
		} else if (sub == "leave") {
			if (!MP().IsInLobby()) { PushInfo("You are not in a Game Room."); return; }
			MP().LeaveLobby(rpc_feedback);
		} else {
			PushInfo("Usage: /lobby list [search] | create [\"name\"] [pass] | join <name|code> [pass] | leave");
		}
		return;
	}

	if (cmd == "join") {
		if (!rest.empty()) {
			auto [ep_sv, pw_sv] = SplitTargetAndRest(rest);
			NetAddress parsed; std::string err;
			if (!ParseNetAddress(ep_sv, parsed, &err)) { PushInfo("Invalid address: " + err); return; }
			std::string pw(pw_sv);
			if (pw.empty()) {
				for (const auto& entry : ParseSavedServerList(MP().GetConfig().saved_servers.Get())) {
					if (EndpointsEqual(entry.endpoint, ep_sv)) { pw = entry.password; break; }
				}
			}
			MP().ConnectTo(ep_sv, pw, true);
			return;
		}
		MP().Connect();
		return;
	}

	if (cmd == "leave") { MP().Disconnect(true); PushInfo("Disconnected."); return; }

	if (cmd == "nick") {
		if (!rest.empty()) {
			std::string nick = (rest == "clear") ? std::string() : std::string(rest);
			MP().SendRename(nick, [](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
				if (ok) ChatOverlay().PushInfo("Nickname: " + MP().GetLocalDisplayName());
				else ChatOverlay().PushInfo(msg);
			});
			return;
		}
		PushInfo("Nickname: " + MP().GetLocalDisplayName());
		return;
	}

	if (cmd == "scope") {
		if (!rest.empty()) {
			std::string up = Utils::UpperCase(rest);
			if (up == "LOCAL" || up == "GLOBAL" || up == "PARTY") {
				active_channel = (up == "GLOBAL") ? ChatChannel::GLOBAL : (up == "PARTY") ? ChatChannel::PARTY : ChatChannel::LOCAL;
				auto cfg = MP().GetConfig(); cfg.chat_default_scope.Set(up); MP().SetConfig(cfg);
				composer_dirty = true;
			} else { PushInfo("Usage: /scope [LOCAL | GLOBAL | PARTY]"); return; }
		}
		const char* label = (active_channel == ChatChannel::GLOBAL) ? "GLOBAL" : (active_channel == ChatChannel::PARTY) ? "PARTY" : "LOCAL";
		PushInfo(std::string("Chat channel: ") + label);
		return;
	}

	if (cmd == "filter") {
		if (!rest.empty()) {
			std::string up = Utils::UpperCase(rest);
			if (up == "LOCAL") channel_filter_mask ^= 0x01;
			else if (up == "GLOBAL") channel_filter_mask ^= 0x02;
			else if (up == "JOIN" || up == "JOINS") channel_filter_mask ^= 0x04;
			else if (up == "PARTY") channel_filter_mask ^= 0x08;
			else { PushInfo("Usage: /filter LOCAL | GLOBAL | PARTY | JOIN"); return; }
			PersistChatPrefs();
			header_dirty = true;
			layout_dirty = true;
		}
		std::string st = std::string("Visible: ")
			+ ((channel_filter_mask & 0x01) ? "LOCAL " : "")
			+ ((channel_filter_mask & 0x02) ? "GLOBAL " : "")
			+ ((channel_filter_mask & 0x08) ? "PARTY " : "")
			+ ((channel_filter_mask & 0x04) ? "JOIN" : "");
		if (channel_filter_mask == 0) st += "NONE";
		PushInfo(st);
		return;
	}

	if (cmd == "sync") {
		auto [sub_raw, val] = SplitTargetAndRest(rest);
		std::string sub = Utils::LowerCase(sub_raw);
		if (sub == "pics") {
			bool next = ParseToggleArg(val, MP().GetConfig().render_peer_pictures.Get());
			MP().SetShowRemotePictures(next); PushInfo(next ? "Peer pictures: ON" : "Peer pictures: OFF");
		} else if (sub == "se") {
			bool next = ParseToggleArg(val, MP().GetConfig().play_peer_sounds.Get());
			MP().SetPlayRemoteSounds(next); PushInfo(next ? "Peer sounds: ON" : "Peer sounds: OFF");
		} else if (sub == "anims") {
			bool next = ParseToggleArg(val, MP().GetConfig().render_peer_battle_anims.Get());
			MP().SetShowRemoteBattleAnims(next); PushInfo(next ? "Peer battle anims: ON" : "Peer battle anims: OFF");
		} else {
			PushInfo("Usage: /sync pics | se | anims [on | off]");
		}
		return;
	}

	if (cmd == "cmd") {
		static constexpr const char* kCmdUsage = "Usage: /cmd [@ch] <local|room|all|server|id> <code>, \"msg\", [p]";
		std::string wire_ch = "easyrpg:cmd";
		std::string sub_ch;
		std::string_view cursor = rest;
		if (!cursor.empty() && cursor.front() == '@') {
			auto [ch_tok, after] = SplitTargetAndRest(cursor.substr(1));
			if (ch_tok.empty()) { PushInfo(kCmdUsage); return; }
			sub_ch = std::string(ch_tok);
			wire_ch += ':' + sub_ch;
			cursor = after;
		}
		auto [target_raw, cmd_part] = SplitTargetAndRest(cursor);
		if (target_raw.empty() || cmd_part.empty()) { PushInfo(kCmdUsage); return; }
		std::string target_s = Utils::LowerCase(target_raw);

		int32_t code = 0; std::string str; std::vector<int32_t> params; std::string err;
		if (!ParseSlashEventCommand(cmd_part, code, str, params, err)) { PushInfo("Invalid /cmd (" + err + ")"); return; }

		if (target_s == "local" || target_s == "self") {
			if (!Scene::instance || Scene::instance->type != Scene::Map) { PushInfo("Enter a map first."); return; }
			if (!Player::debug_flag) { PushInfo("/cmd local requires --test-play."); return; }
			Game_Interpreter::GetForegroundInterpreter().Push<InterpreterExecutionType::DebugCall, InterpreterEventType::None>(BuildEventCommandList(code, str, params), 0);
			SetFocused(false);
			return;
		}
		if (!MP().IsConnected()) { PushInfo("Not connected."); return; }

		BinaryWriter bw;
		if (!EncodeCmdPayload(bw, code, str, params)) { PushInfo("Command payload too large."); return; }

		if (MP().IsOper() && (target_s == "server" || StartsWith(target_s, "game:") || StartsWith(target_s, "lobby:")
			|| StartsWith(target_s, "room:") || StartsWith(target_s, "map:"))) {
			auto resolve_lobby_tok = [](std::string_view tok) -> uint32_t {
				std::string up = Utils::UpperCase(tok);
				if (MP().IsInLobby() && Utils::UpperCase(MP().GetCurrentLobby().code) == up) {
					return MP().GetCurrentLobby().lobby_id;
				}
				for (const auto& entry : MP().GetLobbyList()) {
					if (Utils::UpperCase(entry.code) == up) return entry.lobby_id;
				}
				uint32_t lid = 0;
				if (ParseStrictUint32(tok, lid)) return lid;
				return 0;
			};
			MsgAdminCmd ac;
			ac.channel = sub_ch;
			ac.cmd_payload = bw.Take();
			if (target_s == "server") {
				ac.target_kind = ADMIN_TARGET_SERVER;
			} else if (StartsWith(target_s, "game:") || StartsWith(target_s, "lobby:")) {
				size_t colon = target_raw.find(':');
				std::string_view tok = target_raw.substr(colon + 1);
				ac.target_kind = ADMIN_TARGET_GAME;
				ac.lobby_id = tok.empty() ? MP().GetCurrentLobby().lobby_id : resolve_lobby_tok(tok);
				if (ac.lobby_id == 0) { PushInfo("Unknown Game Room: " + std::string(tok)); return; }
			} else {
				size_t colon1 = target_raw.find(':');
				std::string_view tail = target_raw.substr(colon1 + 1);
				size_t colon2 = tail.find(':');
				ac.target_kind = ADMIN_TARGET_ROOM;
				uint32_t rid = 0;
				if (colon2 != std::string_view::npos) {
					ac.lobby_id = resolve_lobby_tok(tail.substr(0, colon2));
					if (ac.lobby_id == 0 || !ParseStrictUint32(tail.substr(colon2 + 1), rid) || rid == 0) {
						PushInfo(kCmdUsage); return;
					}
				} else {
					ac.lobby_id = MP().GetCurrentLobby().lobby_id;
					if (!ParseStrictUint32(tail, rid) || rid == 0) { PushInfo(kCmdUsage); return; }
				}
				ac.room_id = static_cast<int32_t>(rid);
			}
			MP().SendAdminCmd(ac, rpc_feedback);
			SetFocused(false);
			return;
		}

		Audience aud = Audience::ROOM; uint32_t target_id = 0;
		if (target_s == "room") aud = Audience::ROOM;
		else if (target_s == "all" || target_s == "global") aud = Audience::GLOBAL;
		else if (!ParseStrictUint32(target_s, target_id) || target_id == 0) { PushInfo(kCmdUsage); return; }
		else aud = Audience::PLAYER;

		if (!MP().SendCustomEvent(aud, target_id, wire_ch, bw.Take(), rpc_feedback)) {
			PushInfo("Could not send /cmd (blocked by policy or payload size).");
			return;
		}
		SetFocused(false);
		return;
	}

	if (cmd == "ids") { bool next = ParseToggleArg(rest, show_ids); SetShowIds(next); PushInfo(std::string("Chat IDs: ") + (next ? "ON" : "OFF")); return; }

	if (cmd == "hideloc" || cmd == "hideguests" || cmd == "remotecmd") {
		auto cfg = MP().GetConfig();
		auto& param = (cmd == "hideloc") ? cfg.hide_location : (cmd == "hideguests") ? cfg.hide_unnamed_players : cfg.accept_remote_commands;
		const char* label = (cmd == "hideloc") ? "Hide location: " : (cmd == "hideguests") ? "Hide unnamed guests: " : "Remote commands: ";
		bool next = ParseToggleArg(rest, param.Get());
		param.Set(next); MP().SetConfig(cfg); PushInfo(std::string(label) + (next ? "ON" : "OFF"));
		return;
	}

	if (cmd == "private" || cmd == "solo") {
		auto cfg = MP().GetConfig();
		uint8_t cur = static_cast<uint8_t>(std::clamp(cfg.privacy_mode.Get(), 0, 15));
		uint8_t next = cur;
		if (cmd == "solo") {
			// Clear ONLY PRIVACY_HIDE_ALL bit when toggling off.
			next = (cur & PRIVACY_HIDE_ALL) ? static_cast<uint8_t>(cur & ~PRIVACY_HIDE_ALL) : static_cast<uint8_t>(cur | PRIVACY_HIDE_ALL);
		} else if (rest.empty()) {
			PushInfo("Privacy mode: " + PrivacyModeName(cur) + " (all | party | solo | hideparty)");
			return;
		} else if (!ParsePrivacyMode(rest, next)) {
			PushInfo("Usage: /private [all | party | solo | hideparty]");
			return;
		}
		cfg.privacy_mode.Set(static_cast<int>(next)); MP().SetConfig(cfg);
		PushInfo("Privacy mode set to " + PrivacyModeName(next) + ".");
		return;
	}

	// Relay Admin infrastructure slash commands routed directly to server.
	bool is_server_cmd = false;
	for (const auto& entry : kChatCommands) {
		if (entry.server_side && cmd == entry.name) { is_server_cmd = true; break; }
	}
	if (is_server_cmd) {
		if (!MP().IsConnected()) { PushInfo("Not connected."); return; }
		MP().SendChat(active_channel, trimmed);
		return;
	}

	PushInfo("Unknown command. Type /help");
}

} // namespace Multiplayer
