// Progressive scaffold: binary codec implementations follow in the next commit.
#include "multiplayer/protocol.h"
#include "utils.h"
#include <algorithm>

namespace Multiplayer {

std::string TruncateUtf8Codepoints(std::string_view utf8, size_t max_codepoints) {
	if (max_codepoints == 0 || utf8.empty()) return {};
	if (max_codepoints >= utf8.size()) return std::string(utf8);
	auto r = Utils::UTF8Skip(utf8.data(), utf8.data() + utf8.size(), static_cast<int>(max_codepoints));
	return std::string(utf8.data(), static_cast<size_t>(r.next - utf8.data()));
}

std::string TruncateUtf8Bytes(std::string_view utf8, size_t max_bytes) {
	(void)max_bytes;
	return std::string(utf8);
}

std::string TruncateCommandCodes(std::string_view s, size_t max_bytes) {
	return std::string(s.substr(0, std::min(s.size(), max_bytes)));
}

bool IsValidUtf8(std::string_view s) {
	return s.find('\0') == std::string_view::npos;
}

// TODO(protocol): implement BinaryWriter/BinaryReader and v12 message serializers.

} // namespace Multiplayer
