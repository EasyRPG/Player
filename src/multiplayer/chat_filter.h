#ifndef EP_MULTIPLAYER_CHAT_FILTER_H
#define EP_MULTIPLAYER_CHAT_FILTER_H

#include <cstdint>
#include <string>
#include <string_view>

namespace Multiplayer {

int64_t CurrentUnixSeconds();
std::string StripControlChars(std::string_view raw, std::string_view extra_forbidden = {}, bool trim = false);
inline std::string SanitizeChatText(std::string_view raw) { return StripControlChars(raw, {}, true); }
std::string FormatLocalTime(int64_t unix_sec, const char* fmt);
inline std::string FormatTimestampHHMM(int64_t unix_sec) { return FormatLocalTime(unix_sec, "%H:%M"); }
bool ParsePrivacyMode(std::string_view raw, uint8_t& out_mode);
std::string PrivacyModeName(uint8_t mode);
bool ParseToggleArg(std::string_view arg, bool current);

} // namespace Multiplayer

#endif
