#include "multiplayer/net_address.h"
#include "multiplayer/chat_filter.h"
#include "multiplayer/protocol.h"
#include "multiplayer/whitelist.h"
#include "utils.h"

namespace Multiplayer {

static bool HasWhitespaceOrControl(std::string_view sv) {
	for (unsigned char c : sv) {
		if (c <= 0x20 || c == 0x7F) return true;
	}
	return false;
}

static bool ParsePort(std::string_view port_sv, uint16_t& port_out, std::string* err) {
	uint32_t acc = 0;
	if (!ParseStrictUint32(port_sv, acc) || acc == 0 || acc > 65535u) {
		if (err) *err = port_sv.empty() ? "Empty port" : "Invalid or out-of-range port (1..65535)";
		return false;
	}
	port_out = static_cast<uint16_t>(acc);
	return true;
}

bool ParseNetAddress(std::string_view input, NetAddress& out, std::string* err) {
	out = NetAddress{};
	input = Utils::TrimWhitespace(input);
	if (input.empty()) {
		if (err) *err = "Address is empty";
		return false;
	}
	if (input.find('|') != std::string_view::npos) {
		if (err) *err = "Address cannot contain '|'";
		return false;
	}
	if (HasWhitespaceOrControl(input)) {
		if (err) *err = "Address cannot contain whitespace or control characters";
		return false;
	}

	uint16_t default_port = DEFAULT_PORT;
	size_t scheme_end = input.find("://");
	if (scheme_end != std::string_view::npos) {
		std::string scheme = Utils::LowerCase(input.substr(0, scheme_end));
		if (scheme == "wss") {
			out.has_scheme = true; out.use_tls = true; default_port = 443;
		} else if (scheme == "ws") {
			out.has_scheme = true; out.use_tls = false; default_port = 80;
		} else if (scheme == "https") {
			out.has_scheme = true; out.use_tls = true; out.is_http_scheme = true; default_port = 443;
		} else if (scheme == "http") {
			out.has_scheme = true; out.use_tls = false; out.is_http_scheme = true; default_port = 80;
		} else {
			if (err) *err = "Unsupported scheme (use ws://, wss://, http://, or https://)";
			return false;
		}
		input.remove_prefix(scheme_end + 3);
	}

	size_t delim = input.find_first_of("/?#");
	if (delim != std::string_view::npos) {
		out.path.assign(input.substr(delim));
		input = input.substr(0, delim);
	}

	if (input.empty()) {
		if (err) *err = "Address host is empty";
		return false;
	}

	if (input.front() == '[') {
		auto close_pos = input.find(']');
		if (close_pos == std::string_view::npos) {
			if (err) *err = "Unclosed '[' in IPv6 address";
			return false;
		}
		std::string_view host_sv = input.substr(1, close_pos - 1);
		if (host_sv.empty()) {
			if (err) *err = "Empty IPv6 host";
			return false;
		}
		std::string_view rest = input.substr(close_pos + 1);
		uint16_t port = default_port;
		if (!rest.empty()) {
			if (rest.front() != ':') {
				if (err) *err = "Unexpected characters after ']'";
				return false;
			}
			if (!ParsePort(rest.substr(1), port, err)) return false;
			out.has_explicit_port = true;
		}
		out.host.assign(host_sv);
		out.port = port;
		out.is_ipv6_literal = true;
		return true;
	}

	auto first_colon = input.find(':');
	if (first_colon != std::string_view::npos) {
		if (input.find(':', first_colon + 1) != std::string_view::npos) {
			if (err) *err = "IPv6 addresses must be enclosed in brackets";
			return false;
		}
		std::string_view host_sv = input.substr(0, first_colon);
		if (host_sv.empty()) {
			if (err) *err = "Host is empty";
			return false;
		}
		uint16_t port = default_port;
		if (!ParsePort(input.substr(first_colon + 1), port, err)) return false;
		out.host.assign(host_sv);
		out.port = port;
		out.has_explicit_port = true;
		return true;
	}

	out.host.assign(input);
	out.port = default_port;
	return true;
}

std::string FormatNetAddress(const NetAddress& addr) {
	std::string out;
	if (addr.has_scheme) {
		if (addr.is_http_scheme) out = addr.use_tls ? "https://" : "http://";
		else out = addr.use_tls ? "wss://" : "ws://";
	}
	if (addr.is_ipv6_literal || addr.host.find(':') != std::string::npos) {
		out += "[" + addr.host + "]";
	} else {
		out += addr.host;
	}
	const bool default_scheme_port = addr.has_scheme && ((addr.use_tls && addr.port == 443) || (!addr.use_tls && addr.port == 80));
	if (!default_scheme_port || addr.has_explicit_port) {
		out += ":" + std::to_string(addr.port);
	}
	out += addr.path;
	return out;
}

static std::string NormalizeEndpointPath(std::string_view path) {
	if (path == "/") return {};
	if (path.size() > 1 && path.back() == '/') return std::string(path.substr(0, path.size() - 1));
	return std::string(path);
}

bool EndpointsEqual(std::string_view a, std::string_view b) {
	NetAddress na, nb;
	if (!ParseNetAddress(a, na) || !ParseNetAddress(b, nb)) {
		return Utils::StrICmp(Utils::TrimWhitespace(a), Utils::TrimWhitespace(b)) == 0;
	}
	return Utils::StrICmp(na.host, nb.host) == 0
		&& na.port == nb.port
		&& na.has_scheme == nb.has_scheme
		&& na.is_http_scheme == nb.is_http_scheme
		&& na.use_tls == nb.use_tls
		&& NormalizeEndpointPath(na.path) == NormalizeEndpointPath(nb.path);
}

bool IsHttpUrl(std::string_view url) {
	NetAddress a;
	return ParseNetAddress(url, a) && a.has_scheme && a.is_http_scheme && !a.host.empty();
}

static bool ParseIpv4Octets(std::string_view host, uint8_t out[4]) {
	size_t pos = 0;
	for (int i = 0; i < 4; ++i) {
		size_t dot = (i < 3) ? host.find('.', pos) : host.size();
		if (dot == std::string_view::npos || dot == pos || (dot - pos) > 3) return false;
		uint32_t val = 0;
		for (size_t k = pos; k < dot; ++k) {
			unsigned char c = static_cast<unsigned char>(host[k]);
			if (c < '0' || c > '9') return false;
			val = val * 10 + (c - '0');
		}
		if (val > 255) return false;
		out[i] = static_cast<uint8_t>(val);
		pos = dot + 1;
	}
	return pos == host.size() + 1;
}

static int HexDigit(char c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
	if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
	return -1;
}

bool IsLoopbackHost(std::string_view host) {
	std::string h = Utils::LowerCase(Utils::TrimWhitespace(host));
	if (h.size() >= 2 && h.front() == '[' && h.back() == ']') {
		h = h.substr(1, h.size() - 2);
	}
	if (h == "localhost" || h == "::1" || h == "0:0:0:0:0:0:0:1" || EndsWith(h, ".localhost")) return true;
	std::string_view sv(h);
	if (StartsWith(sv, "::ffff:")) sv.remove_prefix(7);
	uint8_t o[4]{};
	return ParseIpv4Octets(sv, o) && o[0] == 127;
}

bool IsPrivateOrLocalHost(std::string_view host) {
	std::string h = Utils::LowerCase(Utils::TrimWhitespace(host));
	if (h.empty()) return false;
	if (h.size() >= 2 && h.front() == '[' && h.back() == ']') h = h.substr(1, h.size() - 2);
	if (IsLoopbackHost(h)) return true;
	if (h.size() > 6 && EndsWith(h, ".local")) return true;

	std::string_view sv(h);
	if (StartsWith(sv, "::ffff:")) sv.remove_prefix(7);

	uint8_t o[4]{};
	if (ParseIpv4Octets(sv, o)) {
		if (o[0] == 10) return true;
		if (o[0] == 172 && o[1] >= 16 && o[1] <= 31) return true;
		if (o[0] == 192 && o[1] == 168) return true;
		if (o[0] == 169 && o[1] == 254) return true;
		return false;
	}

	size_t colon = sv.find(':');
	if (colon == 4) {
		int d0 = HexDigit(sv[0]), d1 = HexDigit(sv[1]), d2 = HexDigit(sv[2]), d3 = HexDigit(sv[3]);
		if (d0 >= 0 && d1 >= 0 && d2 >= 0 && d3 >= 0) {
			uint32_t first_group = static_cast<uint32_t>((d0 << 12) | (d1 << 8) | (d2 << 4) | d3);
			if ((first_group & 0xFE00u) == 0xFC00u) return true;
			if ((first_group & 0xFFC0u) == 0xFE80u) return true;
		}
	}
	return false;
}

static std::string EscapeBar(std::string_view raw) {
	std::string out;
	out.reserve(raw.size());
	for (char c : raw) {
		if (c == '\\' || c == '|') out.push_back('\\');
		out.push_back(c);
	}
	return out;
}

static std::vector<std::string> SplitEscapedBars(std::string_view raw) {
	std::vector<std::string> parts;
	std::string cur;
	for (size_t i = 0; i < raw.size(); ++i) {
		if (raw[i] == '\\' && i + 1 < raw.size() && (raw[i + 1] == '|' || raw[i + 1] == '\\')) {
			cur.push_back(raw[++i]);
		} else if (raw[i] == '|') {
			parts.push_back(std::move(cur));
			cur.clear();
		} else {
			cur.push_back(raw[i]);
		}
	}
	parts.push_back(std::move(cur));
	return parts;
}

std::string SanitizeSavedServerName(std::string_view raw) { return StripControlChars(raw, {}, false); }
std::string SanitizeSavedServerPassword(std::string_view raw) { return StripControlChars(raw, {}, false); }

SavedServerEntry DecodeSavedServerEntry(std::string_view raw) {
	auto parts = SplitEscapedBars(raw);
	if (parts.size() == 1) {
		return { "", std::string(Utils::TrimWhitespace(parts[0])), "" };
	}
	if (parts.size() == 2) {
		std::string ep(Utils::TrimWhitespace(parts[1]));
		if (ep.empty()) return { "", std::string(Utils::TrimWhitespace(parts[0])), "" };
		return { SanitizeSavedServerName(parts[0]), std::move(ep), "" };
	}
	std::string ep(Utils::TrimWhitespace(parts[1]));
	if (ep.empty()) return { "", std::string(Utils::TrimWhitespace(parts[0])), "" };
	std::string pw = parts[2];
	for (size_t i = 3; i < parts.size(); ++i) pw += "|" + parts[i];
	return { SanitizeSavedServerName(parts[0]), std::move(ep), SanitizeSavedServerPassword(pw) };
}

std::string EncodeSavedServerEntry(const SavedServerEntry& e) {
	std::string clean_name = EscapeBar(SanitizeSavedServerName(e.name));
	std::string clean_pass = EscapeBar(SanitizeSavedServerPassword(e.password));
	if (!clean_pass.empty()) return clean_name + "|" + e.endpoint + "|" + clean_pass;
	if (clean_name.empty()) return e.endpoint;
	return clean_name + "|" + e.endpoint;
}

std::vector<SavedServerEntry> ParseSavedServerList(std::string_view csv) {
	std::vector<SavedServerEntry> out;
	// Preserve leading/trailing spaces in saved names and passwords.
	for (const auto& item : ParseEscapedCsv(csv, false, false)) {
		SavedServerEntry e = DecodeSavedServerEntry(item);
		if (!e.endpoint.empty()) out.push_back(std::move(e));
	}
	return out;
}

std::string SerializeSavedServerList(const std::vector<SavedServerEntry>& list) {
	std::vector<std::string> raw;
	raw.reserve(list.size());
	for (const auto& e : list) {
		if (!e.endpoint.empty()) raw.push_back(EncodeSavedServerEntry(e));
	}
	return JoinEscapedCsv(raw);
}

std::string FormatSavedServerDisplay(const SavedServerEntry& e) {
	if (e.name.empty()) return e.endpoint;
	return e.name + " [" + e.endpoint + "]";
}

static std::string PercentEncodeFragmentVal(std::string_view s) {
	static constexpr char kHex[] = "0123456789ABCDEF";
	std::string out;
	out.reserve(s.size());
	for (unsigned char c : s) {
		const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
			|| (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
		if (unreserved) {
			out.push_back(static_cast<char>(c));
		} else {
			out.push_back('%');
			out.push_back(kHex[(c >> 4) & 0x0F]);
			out.push_back(kHex[c & 0x0F]);
		}
	}
	return out;
}

bool IsEndpointLoopback(std::string_view endpoint) {
	NetAddress addr;
	return ParseNetAddress(endpoint, addr) && IsLoopbackHost(addr.host);
}

bool IsEndpointTls(std::string_view endpoint) {
	NetAddress addr;
	if (!ParseNetAddress(endpoint, addr)) return false;
	if (addr.has_scheme) return addr.use_tls;
#ifdef __EMSCRIPTEN__
	return !IsPrivateOrLocalHost(addr.host);
#else
	return false;
#endif
}

std::string ResolveGmUrl(std::string_view endpoint, std::string_view advertised_gm_url, uint32_t server_features, bool is_tls_conn) {
	if (!advertised_gm_url.empty() && IsHttpUrl(advertised_gm_url)) {
		return std::string(advertised_gm_url);
	}
	if ((server_features & SRV_WEB_GM) == 0) {
		return {};
	}
	NetAddress addr;
	if (!ParseNetAddress(endpoint, addr)) {
		return {};
	}
	const bool use_tls = addr.has_scheme ? addr.use_tls : is_tls_conn;
	std::string scheme = use_tls ? "https://" : "http://";
	std::string host = (addr.is_ipv6_literal || addr.host.find(':') != std::string::npos)
		? ("[" + addr.host + "]")
		: addr.host;
	uint16_t eff_port = addr.port;
#ifdef __EMSCRIPTEN__
	if (!addr.has_scheme && !addr.has_explicit_port && use_tls) {
		eff_port = 443;
	}
#endif
	const bool default_port = (use_tls && eff_port == 443) || (!use_tls && eff_port == 80);
	std::string path = addr.path;
	const size_t qf = path.find_first_of("?#");
	if (qf != std::string::npos) path.resize(qf);
	while (!path.empty() && path.back() == '/') path.pop_back();
	return scheme + host + (default_port ? std::string() : (":" + std::to_string(eff_port))) + path + "/gm";
}

std::string AppendGmCredentials(std::string_view base_url, std::string_view code, std::string_view host_key) {
	if (base_url.empty()) return {};
	std::string out(base_url);
	const size_t hash = out.find('#');
	if (hash != std::string::npos) out.resize(hash);
	if (!code.empty() || !host_key.empty()) {
		out += "#code=" + PercentEncodeFragmentVal(code) + "&key=" + PercentEncodeFragmentVal(host_key);
	}
	return out;
}

std::vector<std::string> ParseRelayServerList(std::string_view csv) {
	auto items = ParseEscapedCsv(csv, false, true);
	if (items.empty()) items.emplace_back("x.easyrpg.org");
	return items;
}

} // namespace Multiplayer
