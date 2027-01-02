#include "multiplayer/chat_filter.h"
#include "multiplayer/protocol.h"
#include "multiplayer/whitelist.h"
#include "utils.h"
#include <chrono>
#include <ctime>

namespace Multiplayer {

namespace {
bool IsDisallowedCodepoint(char32_t ch) {
	if (ch < 0x20u || ch == 0x7Fu) return true;
	if (ch >= 0x80u && ch <= 0x9Fu) return true;
	if ((ch >= 0x200Bu && ch <= 0x200Fu) || ch == 0xFEFFu) return true;
	if (ch == 0x2028u || ch == 0x2029u) return true;
	if ((ch >= 0x202Au && ch <= 0x202Eu) || (ch >= 0x2066u && ch <= 0x2069u)) return true;
	return false;
}
} // namespace

int64_t CurrentUnixSeconds() {
	return static_cast<int64_t>(
		std::chrono::duration_cast<std::chrono::seconds>(
			std::chrono::system_clock::now().time_since_epoch()).count());
}

std::string StripControlChars(std::string_view raw, std::string_view extra_forbidden, bool trim) {
	std::string cleaned;
	cleaned.reserve(raw.size());
	const char* it = raw.data();
	const char* const end = it + raw.size();
	while (it < end) {
		auto ret = Utils::UTF8Next(it, end);
		if (ret.next == it) { ++it; continue; }
		const size_t step = static_cast<size_t>(ret.next - it);
		if (ret.ch == 0 || ret.ch > 0x10FFFFu || (ret.ch >= 0xD800u && ret.ch <= 0xDFFFu) || step != Utf8CodepointBytes(ret.ch)) {
			it = ret.next;
			continue;
		}
		if (!IsDisallowedCodepoint(ret.ch)) {
			if (ret.ch >= 0x80u || extra_forbidden.find(static_cast<char>(ret.ch)) == std::string_view::npos) {
				cleaned.append(it, step);
			}
		}
		it = ret.next;
	}
	return trim ? std::string(Utils::TrimWhitespace(cleaned)) : cleaned;
}

std::string FormatLocalTime(int64_t unix_sec, const char* fmt) {
	if (unix_sec <= 0) return {};
	std::time_t t = static_cast<std::time_t>(unix_sec);
	std::tm tm_buf{};
#ifdef _WIN32
	localtime_s(&tm_buf, &t);
#else
	localtime_r(&t, &tm_buf);
#endif
	return Utils::FormatDate(&tm_buf, fmt);
}

bool ParsePrivacyMode(std::string_view raw, uint8_t& out_mode) {
	std::string lower = Utils::LowerCase(Utils::TrimWhitespace(raw));
	if (lower == "all" || lower == "open" || lower == "public" || lower == "off") { out_mode = 0; return true; }
	if (lower == "party") { out_mode = PRIVACY_HIDE_STRANGERS; return true; }
	if (lower == "solo" || lower == "hidden" || lower == "stealth") { out_mode = PRIVACY_HIDE_ALL; return true; }
	if (lower == "hideparty" || lower == "hide_party" || lower == "noparty" || lower == "strangers") { out_mode = PRIVACY_HIDE_PARTY; return true; }
	uint32_t val = 0;
	if (!ParseStrictUint32(lower, val) || val > 15u) return false;
	out_mode = static_cast<uint8_t>(val);
	return true;
}

std::string PrivacyModeName(uint8_t mode) {
	if (mode == 0) return "all";
	if (mode == PRIVACY_HIDE_ALL) return "solo";
	if (mode == PRIVACY_HIDE_STRANGERS) return "party";
	if (mode == PRIVACY_HIDE_PARTY) return "hideparty";
	return std::to_string(mode);
}

bool ParseToggleArg(std::string_view arg, bool current) {
	std::string lower = Utils::LowerCase(Utils::TrimWhitespace(arg));
	if (lower == "on" || lower == "1" || lower == "true") return true;
	if (lower == "off" || lower == "0" || lower == "false") return false;
	return !current;
}

} // namespace Multiplayer
