#ifndef EP_MULTIPLAYER_SCENE_MP_INTERNAL_H
#define EP_MULTIPLAYER_SCENE_MP_INTERNAL_H

#include "cache.h"
#include "font.h"
#include "game_system.h"
#include "main_data.h"
#include "multiplayer/mp_client.h"
#include "multiplayer/mp_exfont_data.h"
#include "multiplayer/net_address.h"
#include "multiplayer/text_input_buffer.h"
#include "scene_settings.h"
#include "utils.h"
#include <string>
#include <string_view>

namespace scene_mp_internal {

using Multiplayer::DrawMpIcon;

inline void PlaySe(int sfx) {
	if (Main_Data::game_system) {
		Main_Data::game_system->SePlay(Main_Data::game_system->GetSystemSE(sfx));
	}
}

inline bool SaveSavedServers(const std::vector<Multiplayer::SavedServerEntry>& list) {
	auto cfg = MP().GetConfig();
	cfg.saved_servers.Set(Multiplayer::SerializeSavedServerList(list));
	cfg.servers_seeded.Set(true);
	MP().SetConfig(cfg);
	return Scene_Settings::SaveConfig(true);
}

inline bool AddToSavedServers(std::string_view endpoint, std::string_view password = {}, std::string_view name = {}, bool overwrite = false) {
	std::string ep(Utils::TrimWhitespace(endpoint));
	if (ep.empty()) return false;
	std::string clean_name = Multiplayer::SanitizeSavedServerName(name);
	std::string clean_pw = Multiplayer::SanitizeSavedServerPassword(password);
	auto list = Multiplayer::ParseSavedServerList(MP().GetConfig().saved_servers.Get());
	bool updated = false;
	for (auto& e : list) {
		if (Multiplayer::EndpointsEqual(e.endpoint, ep)) {
			if (overwrite) { e.name = clean_name; e.endpoint = ep; e.password = clean_pw; }
			else if (!clean_pw.empty() && e.password != clean_pw) { e.password = clean_pw; }
			else { return true; }
			updated = true;
			break;
		}
	}
	if (!updated) {
		list.insert(list.begin(), { clean_name, ep, clean_pw });
		if (list.size() > 32) list.resize(32);
	}
	return SaveSavedServers(list);
}

} // namespace scene_mp_internal

#endif
