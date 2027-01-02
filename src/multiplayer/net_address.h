#ifndef EP_MULTIPLAYER_NET_ADDRESS_H
#define EP_MULTIPLAYER_NET_ADDRESS_H

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Multiplayer {

constexpr uint16_t DEFAULT_PORT = 6500;

struct NetAddress {
	std::string host;
	uint16_t port = DEFAULT_PORT;
	bool is_ipv6_literal = false;
	bool has_scheme = false;
	bool has_explicit_port = false;
	bool use_tls = false;
	bool is_http_scheme = false;
	std::string path;
};

struct SavedServerEntry {
	std::string name;
	std::string endpoint;
	std::string password;
};

bool ParseNetAddress(std::string_view input, NetAddress& out, std::string* err = nullptr);
std::string FormatNetAddress(const NetAddress& addr);
bool EndpointsEqual(std::string_view a, std::string_view b);
bool IsHttpUrl(std::string_view url);
bool IsLoopbackHost(std::string_view host);
bool IsPrivateOrLocalHost(std::string_view host);
bool IsEndpointLoopback(std::string_view endpoint);
bool IsEndpointTls(std::string_view endpoint);
std::string ResolveGmUrl(std::string_view endpoint, std::string_view advertised_gm_url, uint32_t server_features, bool is_tls_conn);
std::string AppendGmCredentials(std::string_view base_url, std::string_view code, std::string_view host_key);

std::string SanitizeSavedServerName(std::string_view raw);
std::string SanitizeSavedServerPassword(std::string_view raw);
SavedServerEntry DecodeSavedServerEntry(std::string_view raw);
std::string EncodeSavedServerEntry(const SavedServerEntry& e);
std::vector<SavedServerEntry> ParseSavedServerList(std::string_view csv);
std::string SerializeSavedServerList(const std::vector<SavedServerEntry>& list);
std::string FormatSavedServerDisplay(const SavedServerEntry& e);
std::vector<std::string> ParseRelayServerList(std::string_view csv);

} // namespace Multiplayer

#endif
