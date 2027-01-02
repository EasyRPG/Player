#include "window_multiplayer.h"
#include "cache.h"
#include "game_system.h"
#include "main_data.h"
#include "multiplayer/mp_client.h"
#include "multiplayer/ui/scene_mp_internal.h"
#include "text.h"
#include <algorithm>
#include <fmt/format.h>

Window_MultiplayerStatus::Window_MultiplayerStatus(int ix, int iy, int iwidth, int iheight)
	: Window_Base(ix, iy, iwidth, iheight)
{
	SetContents(Bitmap::Create(width - 16, height - 16));
	Refresh();
}

void Window_MultiplayerStatus::Refresh() {
	auto sys = Cache::SystemOrBlack();
	auto font = Font::Default();
	const int cw = contents->GetWidth();

	const bool connected = MP().IsConnected();
	const bool connecting = MP().IsConnecting();
	const bool in_lobby = MP().IsInLobby();
	const bool is_single = (MP().GetServerMode() == static_cast<uint8_t>(Multiplayer::ServerMode::SINGLE_GAME));
	const auto& lobby = MP().GetCurrentLobby();
	const int ping = connected ? MP().GetPingMs() : -1;
	const uint32_t map_cnt = static_cast<uint32_t>(MP().GetPeerCount()) + 1;
	const uint32_t game_cnt = std::max(map_cnt, MP().GetGameOnlinePlayers());
	const uint32_t total_online = connected ? std::max(game_cnt, MP().GetTotalOnlinePlayers()) : 0;
	const std::string& server_name = MP().GetServerName();
	const std::string& active_ep = MP().GetActiveEndpoint();
	const bool host_conn = MP().IsHostConnected();
	const bool mod_map = MP().IsCurrentRoomModerated();
	const std::string sys_name = Main_Data::game_system ? std::string(Main_Data::game_system->GetSystemName()) : std::string();

	std::string sig = fmt::format("{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}/{}/{}|{}",
		connected ? 1 : 0, connecting ? 1 : 0, in_lobby ? 1 : 0, is_single ? 1 : 0,
		host_conn ? 1 : 0, mod_map ? 1 : 0, lobby.is_public, lobby.has_password,
		MP().GetLobbyOwnerId(), ping, server_name, active_ep, lobby.name,
		map_cnt, game_cnt, lobby.max_players, sys_name);
	if (sig == last_sig) return;
	last_sig = std::move(sig);

	contents->Clear();

	constexpr int kIcoW = Multiplayer::kMpExFontCellSize;
	int rx = cw;
	if (connected) {
		if (ping >= 0) {
			std::string ping_s = fmt::format("{}ms", ping);
			int pw = Text::GetSize(*font, ping_s).width;
			rx -= pw;
			Text::Draw(*contents, rx, 2, *font, *sys, Font::ColorDefault, ping_s);
			int p_ico = (ping < 80) ? Multiplayer::MpIcon::PingGood
				: (ping <= 180) ? Multiplayer::MpIcon::PingFair : Multiplayer::MpIcon::PingPoor;
			rx -= kIcoW + 2;
			scene_mp_internal::DrawMpIcon(*contents, rx, 2, kIcoW, *sys, p_ico);
			rx -= 6;
		}
		std::string count_s = in_lobby
			? (is_single ? fmt::format("M:{} S:{}", map_cnt, total_online) : fmt::format("M:{} G:{}/{}", map_cnt, game_cnt, lobby.max_players))
			: fmt::format("S:{}", total_online);
		int count_w = Text::GetSize(*font, count_s).width;
		rx -= count_w;
		Text::Draw(*contents, rx, 2, *font, *sys, Font::ColorHeal, count_s);
		rx -= kIcoW + 2;
		scene_mp_internal::DrawMpIcon(*contents, rx, 2, kIcoW, *sys, Multiplayer::MpIcon::Peers);
		rx -= 6;
	} else {
		std::string right = connecting ? "Connecting..." : "Offline";
		int rw = Text::GetSize(*font, right).width;
		rx -= rw;
		Text::Draw(*contents, rx, 2, *font, *sys, connecting ? Font::ColorDefault : Font::ColorDisabled, right);
		rx -= 6;
	}

	int dot_ico = connected ? Multiplayer::MpIcon::Online
		: (connecting ? Multiplayer::MpIcon::Connecting : Multiplayer::MpIcon::Offline);
	int lx = scene_mp_internal::DrawMpIcon(*contents, 0, 2, kIcoW, *sys, dot_ico) + 3;

	std::string left;
	Font::SystemColor left_col = Font::ColorDefault;
	if (connected && in_lobby) {
		left = fmt::format("Game: {}", lobby.name.empty() ? "Active Game" : lobby.name);
		if (mod_map) left += " [+m]";
		if (!host_conn) left += " (host reconnecting)";
		left_col = Font::ColorHeal;
	} else if (connected) {
		left = fmt::format("Server: {}", server_name.empty() ? active_ep : server_name);
		left_col = Font::ColorHeal;
	} else if (connecting) {
		left = fmt::format("Connecting: {}", active_ep);
	} else {
		left = "Multiplayer";
	}

	left = Multiplayer::EllipsizeUtf8(*font, left, std::max(32, rx - lx));
	Text::Draw(*contents, lx, 2, *font, *sys, left_col, left);
}
