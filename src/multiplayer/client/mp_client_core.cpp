#include "multiplayer/mp_client.h"
#include "multiplayer/chat_filter.h"
#include "multiplayer/chat_panel.h"
#include "battle_animation.h"
#include "game_interpreter.h"
#include "game_map.h"
#include "game_player.h"
#include "main_data.h"
#include "output.h"
#include "player.h"
#include "scene.h"
#include "sprite_character.h"
#include "utils.h"
#include "drawable_list.h"
#include <lcf/data.h>
#include <algorithm>
#include <fmt/format.h>
#include <unordered_set>

namespace {
uint32_t BuildCapabilitiesMask(const Game_ConfigMultiplayer& mp_cfg) {
	uint32_t caps = Multiplayer::CAP_CUSTOM_EVENTS | Multiplayer::CAP_ROOM_KV;
	if (mp_cfg.render_peer_pictures.Get()) caps |= Multiplayer::CAP_PICTURES;
	if (mp_cfg.play_peer_sounds.Get()) caps |= Multiplayer::CAP_SE;
	if (mp_cfg.render_peer_battle_anims.Get()) caps |= Multiplayer::CAP_BATTLE_ANIMS;
	return caps;
}
} // namespace

Multiplayer::ClientManager& MP() {
	static Multiplayer::ClientManager instance;
	return instance;
}

namespace Multiplayer {

void CustomEventBus::ResetRoom() {
	channel_queues.clear();
	channel_lru.clear();
	room_kv.clear();
	pending_kv.clear();
}

void CustomEventBus::ClearPendingKV() {
	pending_kv.clear();
}

void CustomEventBus::PushIncoming(IncomingCustomEvent ev) {
	auto it = channel_queues.find(ev.channel);
	if (it == channel_queues.end()) {
		if (channel_queues.size() >= MAX_CHANNELS && !channel_lru.empty()) {
			std::string evict = std::move(channel_lru.front());
			channel_lru.pop_front();
			channel_queues.erase(evict);
		}
		channel_lru.push_back(ev.channel);
		it = channel_queues.emplace(ev.channel, std::deque<IncomingCustomEvent>{}).first;
	} else {
		auto lit = std::find(channel_lru.begin(), channel_lru.end(), ev.channel);
		if (lit != channel_lru.end()) {
			channel_lru.erase(lit);
			channel_lru.push_back(ev.channel);
		}
	}
	if (it->second.size() >= MAX_PENDING_EVENTS) it->second.pop_front();
	it->second.push_back(std::move(ev));
}

bool CustomEventBus::PollChannel(std::string_view channel, IncomingCustomEvent& out) {
	auto it = channel_queues.find(std::string(channel));
	if (it == channel_queues.end() || it->second.empty()) return false;
	out = std::move(it->second.front());
	it->second.pop_front();
	return true;
}

void CustomEventBus::ApplyRoomKVUpdate(const MsgRoomKVUpdate& upd) {
	auto k = std::make_pair(upd.ns, upd.key);
	pending_kv.erase(k);
	if (upd.op == static_cast<uint8_t>(KvOp::DEL)) room_kv.erase(k);
	else if (upd.op == static_cast<uint8_t>(KvOp::SET)) room_kv[k] = upd.value;
}

void CustomEventBus::ApplyRoomKVSync(const std::vector<KVEntry>& entries, bool replace_all) {
	if (replace_all) {
		room_kv.clear();
		pending_kv.clear();
	}
	for (const auto& e : entries) {
		room_kv[{e.ns, e.key}] = e.value;
	}
}

void CustomEventBus::SetPendingKV(std::string_view ns, std::string_view key, std::optional<std::vector<uint8_t>> value) {
	auto k = std::make_pair(std::string(ns), std::string(key));
	if (value.has_value()) {
		pending_kv[k] = {false, std::move(*value)};
	} else {
		pending_kv[k] = {true, {}};
	}
}

std::optional<std::vector<uint8_t>> CustomEventBus::GetRoomKV(std::string_view ns, std::string_view key) const {
	auto k = std::make_pair(std::string(ns), std::string(key));
	auto pit = pending_kv.find(k);
	if (pit != pending_kv.end()) {
		return pit->second.deleted ? std::nullopt : std::optional<std::vector<uint8_t>>(pit->second.value);
	}
	auto it = room_kv.find(k);
	return (it == room_kv.end()) ? std::nullopt : std::optional<std::vector<uint8_t>>(it->second);
}

std::vector<std::pair<std::string, std::string>> CustomEventBus::ListRoomKVKeys(std::string_view ns_filter) const {
	std::map<std::pair<std::string, std::string>, bool> merged;
	for (const auto& kv : room_kv) merged[kv.first] = true;
	for (const auto& pkv : pending_kv) {
		if (pkv.second.deleted) merged.erase(pkv.first);
		else merged[pkv.first] = true;
	}
	std::vector<std::pair<std::string, std::string>> out;
	for (const auto& kv : merged) {
		if (ns_filter.empty() || kv.first.first == ns_filter) out.push_back(kv.first);
	}
	return out;
}

std::vector<lcf::rpg::EventCommand> BuildEventCommandList(
	int32_t code, std::string_view str, const std::vector<int32_t>& params, int max_msg_lines)
{
	std::vector<lcf::rpg::EventCommand> list;
	auto push_cmd = [&](int32_t c, std::string_view s, bool copy_params) {
		lcf::rpg::EventCommand ev;
		ev.code = c;
		ev.indent = 0;
		ev.string = lcf::DBString(s);
		if (copy_params && !params.empty()) {
			ev.parameters = lcf::DBArray<int32_t>(params.size());
			for (size_t k = 0; k < params.size(); ++k) ev.parameters[k] = params[k];
		}
		list.push_back(std::move(ev));
	};
	if (code == 10110) {
		size_t pos = 0;
		int count = 0;
		while (max_msg_lines <= 0 || count < max_msg_lines) {
			size_t nl = str.find('\n', pos);
			std::string_view line = (nl == std::string_view::npos) ? str.substr(pos) : str.substr(pos, nl - pos);
			if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
			push_cmd(count == 0 ? 10110 : 20110, line, count == 0);
			++count;
			if (nl == std::string_view::npos) break;
			pos = nl + 1;
		}
	} else {
		push_cmd(code, str, true);
	}
	list.emplace_back();
	return list;
}

ClientManager::~ClientManager() {
	Quit();
}

void ClientManager::SetConfig(const Game_ConfigMultiplayer& mp) {
	const bool privacy_changed = (mp_config.privacy_mode.Get() != mp.privacy_mode.Get())
		|| (mp_config.hide_location.Get() != mp.hide_location.Get())
		|| (mp_config.hide_unnamed_players.Get() != mp.hide_unnamed_players.Get());
	const bool was_solo = IsSoloMode();
	const bool caps_changed = (BuildCapabilitiesMask(mp_config) != BuildCapabilitiesMask(mp));
	mp_config = mp;
	if (!mp_config.servers_seeded.Get()) {
		if (ParseSavedServerList(mp_config.saved_servers.Get()).empty()) {
			std::vector<SavedServerEntry> seeded;
			for (const auto& ep : ParseRelayServerList(mp_config.relay_servers.Get())) {
				seeded.push_back({"", ep, ""});
			}
			mp_config.saved_servers.Set(SerializeSavedServerList(seeded));
		}
		mp_config.servers_seeded.Set(true);
	}
	local_cmd_filter = EventCommandFilter::Parse(mp_config.allowed_remote_commands.Get());
	session.SetClientCaps(BuildCapabilitiesMask(mp_config));
	ChatOverlay().ApplyConfig(mp_config);
	if (connected_on_main_thread) {
		if (privacy_changed) SendPrivacySettings();
		if (caps_changed) SendCapsUpdate();
		if (was_solo && !IsSoloMode() && IsInLobby() && room_id >= 1 && !active_policy.IsMapExcluded(room_id)) {
			flash_coalescer.Reset();
			local_state_valid = false;
			SendRoomJoinPacket();
			ResendActiveSyncedPictures();
		} else if (!was_solo && IsSoloMode()) {
			flash_coalescer.Reset();
		}
	}
}

void ClientManager::UpdateLocalGameFingerprint() {
	GameFingerprint fp;
	fp.game_name = ToString(lcf::Data::system.title_name);
	if (fp.game_name.empty()) fp.game_name = "EasyRPG Game";
	fp.game_name = TruncateUtf8Bytes(fp.game_name, 128);
	fp.engine_version = Player::IsRPG2k3() ? "2k3" : "2k";
	if (Player::IsPatchManiac()) fp.engine_version += "+maniac";
	// Deterministic FNV-1a fingerprint from loaded in-memory database metadata (no blocking disk I/O).
	uint64_t h = 14695981039346656037ull;
	auto mix = [&](uint64_t v) {
		for (int i = 0; i < 8; ++i) { h ^= (v & 0xFFu); h *= 1099511628211ull; v >>= 8; }
	};
	mix(static_cast<uint64_t>(lcf::Data::actors.size()));
	mix(static_cast<uint64_t>(lcf::Data::treemap.maps.size()));
	mix(static_cast<uint64_t>(lcf::Data::switches.size()));
	mix(static_cast<uint64_t>(lcf::Data::variables.size()));
	mix(static_cast<uint64_t>(lcf::Data::animations.size()));
	mix(static_cast<uint64_t>(lcf::Data::system.ldb_id));
	fp.db_hash = fmt::format("{:016x}", h);
	local_fingerprint = std::move(fp);
}

RoomPolicy ClientManager::DefaultLobbyRules() {
	RoomPolicy r;
	r.allow_pictures = true;
	r.max_pictures_per_player = 200;
	r.picture_limit = 65535;
	r.pictures = "*";
	r.allow_se = true;
	r.se_rate_per_sec = 60;
	r.sounds = "*";
	r.allow_battle_anims = true;
	r.battle_anim_ids = "*";
	r.allow_custom_events = true;
	r.allow_global_custom_events = true;
	r.custom_channels = "*";
	r.custom_max_payload_bytes = 4096;
	r.custom_rate_per_sec = 60;
	r.allow_room_kv = true;
	r.room_kv_namespaces = "*";
	r.room_kv_max_keys = 512;
	r.room_kv_max_value_bytes = 15872;
	r.allow_global_chat = true;
	r.chat_max_bytes = 2048;
	r.chat_rate_per_sec = 30;
	r.global_chat_cooldown_sec = 0;
	r.name_max_bytes = 128;
	r.player_command_codes = "*";
	r.kick_rejoin_cooldown_sec = 0;
	return r;
}

RoomPolicy ClientManager::PresetLobbyRules(std::string_view preset, const RelayLimits& limits) {
	std::string lp = Utils::LowerCase(Utils::TrimWhitespace(preset));
	for (const auto& pr : limits.presets) {
		if (Utils::LowerCase(pr.id) == lp) return pr.policy;
	}
	RoomPolicy r = DefaultLobbyRules();
	r.allow_pictures = limits.allow_pictures;
	r.max_pictures_per_player = limits.max_pictures_per_player;
	r.picture_limit = limits.picture_limit;
	r.pictures = limits.pictures;
	r.picture_ids_rules = limits.picture_ids_rules;
	r.allow_se = limits.allow_se;
	r.se_rate_per_sec = std::max<uint16_t>(1, limits.se_rate_per_sec);
	r.sounds = limits.sounds;
	r.allow_battle_anims = false;
	r.battle_anim_ids.clear();
	r.allow_custom_events = limits.allow_custom_events;
	r.allow_global_custom_events = false;
	r.custom_channels = limits.custom_channels;
	r.custom_max_payload_bytes = limits.custom_max_payload_bytes;
	r.custom_rate_per_sec = std::max<uint16_t>(1, limits.custom_rate_per_sec);
	r.allow_room_kv = limits.allow_room_kv;
	r.room_kv_namespaces = limits.room_kv_namespaces;
	r.room_kv_max_keys = limits.room_kv_max_keys;
	r.room_kv_max_value_bytes = limits.room_kv_max_value_bytes;
	r.allow_global_chat = limits.allow_global_chat;
	r.chat_max_bytes = std::max<uint16_t>(1, limits.chat_max_bytes);
	r.chat_rate_per_sec = std::max<uint16_t>(1, limits.chat_rate_per_sec);
	r.global_chat_cooldown_sec = limits.global_chat_cooldown_sec;
	r.name_max_bytes = std::max<uint16_t>(1, limits.name_max_bytes);
	r.player_command_codes = limits.player_command_codes;
	r.sp_maps = limits.sp_maps;

	if (lp == "minigames") {
		r.allow_battle_anims = limits.allow_battle_anims;
		r.battle_anim_ids = limits.battle_anim_ids;
	} else if (lp == "all_enabled") {
		r.allow_battle_anims = limits.allow_battle_anims;
		r.battle_anim_ids = limits.battle_anim_ids;
		r.allow_global_custom_events = limits.allow_global_custom_events;
		r.kick_rejoin_cooldown_sec = 0;
	} else if (lp == "chat_only") {
		r.allow_pictures = false; r.max_pictures_per_player = 0; r.pictures.clear();
		r.allow_se = false; r.sounds.clear();
		r.allow_battle_anims = false; r.battle_anim_ids.clear();
		r.allow_custom_events = false; r.allow_global_custom_events = false; r.custom_channels.clear();
		r.allow_room_kv = false; r.room_kv_namespaces.clear();
		r.player_command_codes.clear();
	} else if (lp == "all_disabled") {
		r.allow_pictures = false; r.max_pictures_per_player = 0; r.pictures.clear(); r.picture_ids_rules.clear();
		r.allow_se = false; r.sounds.clear();
		r.allow_battle_anims = false; r.battle_anim_ids.clear();
		r.allow_custom_events = false; r.allow_global_custom_events = false; r.custom_channels.clear(); r.custom_max_payload_bytes = 0;
		r.allow_room_kv = false; r.room_kv_namespaces.clear(); r.room_kv_max_keys = 0; r.room_kv_max_value_bytes = 0;
		r.allow_global_chat = false;
		r.player_command_codes.clear();
		r.announce_joins = false; r.announce_leaves = false;
	}
	return r;
}

bool ClientManager::IsSoloMode() const {
	return (mp_config.privacy_mode.Get() & PRIVACY_HIDE_ALL) != 0;
}

bool ClientManager::IsSyncBlocked() const {
	if (!connected_on_main_thread || !IsInLobby() || room_id < 1) return true;
	if (active_policy.IsMapExcluded(room_id) || IsSoloMode()) return true;
	return false;
}

bool ClientManager::IsLobbyModerator() const {
	if (IsLobbyHost()) return true;
	if (!IsInLobby()) return false;
	return std::find(lobby_info.cohost_ids.begin(), lobby_info.cohost_ids.end(), local_player_id) != lobby_info.cohost_ids.end();
}

std::string ClientManager::FindLobbyMemberName(uint32_t player_id) const {
	for (const auto& m : lobby_members) {
		if (m.player_id == player_id) return m.name;
	}
	return FindPeerName(player_id);
}

uint32_t ClientManager::AllocRequestId(RpcCallback cb) {
	uint32_t id = next_request_id++;
	if (next_request_id == 0) next_request_id = 1;
	if (cb) {
		pending_requests[id] = {std::chrono::steady_clock::now() + std::chrono::seconds(10), std::move(cb)};
	}
	return id;
}

void ClientManager::ResolveRequest(uint32_t req_id, bool ok, ErrCode code, std::string_view msg, const std::vector<uint8_t>& data) {
	if (req_id == 0) return;
	auto it = pending_requests.find(req_id);
	if (it == pending_requests.end()) return;
	auto cb = std::move(it->second.cb);
	pending_requests.erase(it);
	if (cb) cb(ok, code, msg, data);
}

void ClientManager::CancelAllPendingRequests() {
	auto old = std::move(pending_requests);
	pending_requests.clear();
	for (auto& kv : old) {
		if (kv.second.cb) kv.second.cb(false, ErrCode::Internal, "Request cancelled", {});
	}
}

void ClientManager::TickPendingRequests() {
	auto now = std::chrono::steady_clock::now();
	if (!pending_requests.empty()) {
		std::vector<uint32_t> expired;
		for (const auto& kv : pending_requests) {
			if (now >= kv.second.expires_at) expired.push_back(kv.first);
		}
		for (uint32_t id : expired) {
			ResolveRequest(id, false, ErrCode::Internal, "Request timed out", {});
		}
	}
	for (auto it = chunk_streams.begin(); it != chunk_streams.end();) {
		if (it->second.expires_at.time_since_epoch().count() != 0 && now >= it->second.expires_at) {
			it = chunk_streams.erase(it);
		} else {
			++it;
		}
	}
}

void ClientManager::AbortPartialStreams() {
	chunk_streams.clear();
	chat_history_accum.clear();
	lobby_list_accum.clear();
	lobby_members_accum.clear();
	room_snap_accum.clear();
	pic_snap_accum.clear();
	kv_sync_accum.clear();
}

void ClientManager::Connect() {
	std::string ep = mp_config.auto_join_endpoint.Get().empty()
		? mp_config.server_endpoint.Get()
		: mp_config.auto_join_endpoint.Get();
	std::string pw;
	for (const auto& e : ParseSavedServerList(mp_config.saved_servers.Get())) {
		if (EndpointsEqual(e.endpoint, ep)) { pw = e.password; break; }
	}
	ConnectTo(ep, pw, true);
}

bool ClientManager::ConnectTo(std::string_view endpoint, std::string_view password, bool as_relay) {
	NetAddress addr;
	std::string err;
	if (!ParseNetAddress(endpoint, addr, &err)) {
		ChatOverlay().PushInfo("Invalid address: " + err);
		return false;
	}
	if (session.IsActive()) {
		if (EndpointsEqual(connected_endpoint, endpoint) && session.GetState() != ConnectionState::RECONNECT_WAIT) {
			ChatOverlay().PushInfo(connected_on_main_thread
				? "Already connected to this server."
				: "Already connecting to this server.");
			return false;
		}
		Disconnect(true);
	}
	session_mode = as_relay ? SessionMode::Relay : SessionMode::Direct;
	last_connect_had_password = !password.empty();
	connected_endpoint = std::string(Utils::TrimWhitespace(endpoint));
	reconnect_token.clear();
	session.ClearTokens();
	session.Configure(
		std::move(addr),
		std::string(password),
		mp_config.player_nickname.Get(),
		BuildCapabilitiesMask(mp_config),
		mp_config.disable_keepalive.Get(),
		false);
	session.Connect();
	return true;
}

void ClientManager::ProbeServer(std::string_view endpoint) {
	NetAddress addr;
	std::string err;
	std::string key(Utils::TrimWhitespace(endpoint));
	if (!ParseNetAddress(key, addr, &err)) {
		probe_cache[key] = {false, -1, {}, err};
		++server_probe_rev;
		return;
	}
	probe_session.Disconnect(false);
	probe_endpoint = key;
	probe_active = true;
	probe_session.Configure(std::move(addr), "", "", 0, false, true);
	probe_session.Connect();
}

std::optional<ClientManager::ServerProbeResult> ClientManager::GetServerProbe(std::string_view endpoint) const {
	for (const auto& kv : probe_cache) {
		if (EndpointsEqual(kv.first, endpoint)) return kv.second;
	}
	return std::nullopt;
}

void ClientManager::PollProbeSession() {
	if (!probe_active) return;
	std::vector<ClientEvent> evs;
	probe_session.DrainEvents(evs);
	for (const auto& ev : evs) {
		if (ev.kind == ClientEvent::Kind::ServerInfo) {
			probe_cache[probe_endpoint] = {true, probe_session.GetPingMs(), ev.server_info, {}};
			++server_probe_rev;
			probe_active = false;
			probe_session.Disconnect(false);
			return;
		}
		if (ev.kind == ClientEvent::Kind::StateChanged && ev.state == ConnectionState::DISCONNECTED) {
			if (probe_active) {
				probe_cache[probe_endpoint] = {false, -1, {}, ev.text.empty() ? "Unreachable" : ev.text};
				++server_probe_rev;
				probe_active = false;
			}
			return;
		}
	}
}

void ClientManager::QueueOrSendLobbyAction(std::string_view relay_endpoint, PendingLobbyAction action) {
	std::string target_ep(Utils::TrimWhitespace(relay_endpoint));
	if (target_ep.empty()) {
		if (!connected_endpoint.empty()) target_ep = connected_endpoint;
		else target_ep = ParseRelayServerList(mp_config.relay_servers.Get()).front();
	}
	if (connected_on_main_thread && EndpointsEqual(connected_endpoint, target_ep)) {
		pending_lobby = std::move(action);
		FlushPendingLobbyAction();
		return;
	}
	pending_lobby = std::move(action);
	if (session.IsActive() && EndpointsEqual(connected_endpoint, target_ep) && session.GetState() != ConnectionState::RECONNECT_WAIT) {
		return;
	}
	if (!ConnectTo(target_ep, "", true)) {
		if (pending_lobby.cb) pending_lobby.cb(false, ErrCode::Internal, "Failed to connect", {});
		pending_lobby = PendingLobbyAction{};
	}
}

bool ClientManager::FlushPendingLobbyAction() {
	if (!connected_on_main_thread || pending_lobby.kind == PendingLobbyKind::None) return false;
	PendingLobbyAction act = std::move(pending_lobby);
	pending_lobby = PendingLobbyAction{};
	if (server_mode == static_cast<uint8_t>(ServerMode::SINGLE_GAME) && act.kind != PendingLobbyKind::List) {
		if (act.cb) act.cb(false, ErrCode::SingleGameMode, "Single-game server does not support creating/switching lobbies.", {});
		ChatOverlay().PushInfo("Single-game server does not support creating or switching lobbies.");
		return false;
	}
	switch (act.kind) {
		case PendingLobbyKind::List:
			act.list_req.request_id = AllocRequestId(std::move(act.cb));
			SendChecked(Opcode::C2S_LOBBY_LIST, [&](BinaryWriter& w) { return EncodeLobbyListReq(w, act.list_req); });
			return false;
		case PendingLobbyKind::Create:
			act.create_req.request_id = AllocRequestId(std::move(act.cb));
			SendChecked(Opcode::C2S_LOBBY_CREATE, [&](BinaryWriter& w) { return EncodeLobbyCreate(w, act.create_req); });
			return true;
		case PendingLobbyKind::Join: {
			if (!connected_endpoint.empty() && act.join_req.host_token.empty()) {
				for (const auto& kv : host_tokens_by_lobby) {
					if (EndpointsEqual(kv.first.first, connected_endpoint)) {
						act.join_req.host_token = kv.second;
						break;
					}
				}
			}
			act.join_req.request_id = AllocRequestId(std::move(act.cb));
			SendChecked(Opcode::C2S_LOBBY_JOIN, [&](BinaryWriter& w) { return EncodeLobbyJoin(w, act.join_req); });
			return true;
		}
		case PendingLobbyKind::None:
			return false;
	}
	return false;
}

void ClientManager::RequestLobbyList(std::string_view relay_endpoint, uint16_t offset, uint16_t limit, std::string_view search, bool filter_game) {
	PendingLobbyAction act;
	act.kind = PendingLobbyKind::List;
	act.list_req.offset = offset;
	act.list_req.limit = limit;
	act.list_req.search = TruncateUtf8Bytes(search, 64);
	act.list_req.filter_by_fingerprint = filter_game;
	if (filter_game) act.list_req.fingerprint = local_fingerprint;
	QueueOrSendLobbyAction(relay_endpoint, std::move(act));
}

void ClientManager::CreateLobbyOn(std::string_view relay_endpoint, MsgLobbyCreate req, RpcCallback cb) {
	std::string_view target_ep = relay_endpoint.empty() ? std::string_view(connected_endpoint) : relay_endpoint;
	if (IsInLobby() && EndpointsEqual(connected_endpoint, target_ep)) {
		if (cb) cb(false, ErrCode::Invalid, "Leave your current game first.", {});
		else ChatOverlay().PushInfo("Leave your current game before creating a new one.");
		return;
	}
	if (req.fingerprint.game_name.empty()) req.fingerprint = local_fingerprint;
	PendingLobbyAction act;
	act.kind = PendingLobbyKind::Create;
	act.create_req = std::move(req);
	act.cb = std::move(cb);
	QueueOrSendLobbyAction(relay_endpoint, std::move(act));
}

void ClientManager::JoinLobbyOn(std::string_view relay_endpoint, std::string_view target, std::string_view password, RpcCallback cb) {
	std::string_view target_ep = relay_endpoint.empty() ? std::string_view(connected_endpoint) : relay_endpoint;
	if (IsInLobby() && EndpointsEqual(connected_endpoint, target_ep)) {
		if (cb) cb(false, ErrCode::Invalid, "Leave your current game first.", {});
		else ChatOverlay().PushInfo("Leave your current game before joining another one.");
		return;
	}
	PendingLobbyAction act;
	act.kind = PendingLobbyKind::Join;
	act.join_req.target = std::string(Utils::TrimWhitespace(target));
	act.join_req.password = std::string(password);
	last_join_target = act.join_req.target;
	last_lobby_code = act.join_req.target;
	last_lobby_password = act.join_req.password;
	act.cb = std::move(cb);
	QueueOrSendLobbyAction(relay_endpoint, std::move(act));
}

void ClientManager::CancelPendingLobbyAction() {
	if (pending_lobby.cb) pending_lobby.cb(false, ErrCode::Internal, "Cancelled", {});
	pending_lobby = PendingLobbyAction{};
}

void ClientManager::LeaveLobby(RpcCallback cb) {
	if (!connected_on_main_thread || lobby_info.lobby_id == 0) return;
	if (server_mode == static_cast<uint8_t>(ServerMode::SINGLE_GAME)) {
		if (cb) cb(false, ErrCode::SingleGameMode, "Cannot leave default lobby.", {});
		ChatOverlay().PushInfo("Cannot leave the default lobby on a single-game server.");
		return;
	}
	uint32_t req_id = AllocRequestId(std::move(cb));
	SendPacket(Opcode::C2S_LOBBY_LEAVE, [&](BinaryWriter& w) { w.WriteU32(req_id); });
	ClearLobbyScopedState(true);
	ChatOverlay().SetStatus("Server (No Game)");
}

void ClientManager::CloseLobby(RpcCallback cb) {
	if (!IsLobbyHost()) {
		if (cb) cb(false, ErrCode::PermissionDenied, "Only Game Host can close the room.", {});
		return;
	}
	uint32_t req_id = AllocRequestId(std::move(cb));
	SendPacket(Opcode::C2S_LOBBY_CLOSE, [&](BinaryWriter& w) { w.WriteU32(req_id); });
}

void ClientManager::UpdateLobbyRules(const RoomPolicy& rules, RpcCallback cb) {
	if (!IsLobbyHost()) {
		if (cb) cb(false, ErrCode::PermissionDenied, "Only Game Host can update rules.", {});
		return;
	}
	uint32_t req_id = AllocRequestId(std::move(cb));
	SendChecked(Opcode::C2S_LOBBY_UPDATE_RULES, [&](BinaryWriter& w) {
		w.WriteU32(req_id);
		return EncodeRoomPolicy(w, rules);
	});
}

void ClientManager::UpdateLobbySettings(MsgLobbyUpdateSettings req, RpcCallback cb) {
	if (!IsLobbyModerator()) {
		if (cb) cb(false, ErrCode::PermissionDenied, "Host or Co-Host required.", {});
		return;
	}
	req.request_id = AllocRequestId(std::move(cb));
	SendChecked(Opcode::C2S_LOBBY_UPDATE_SETTINGS, [&](BinaryWriter& w) { return EncodeLobbyUpdateSettings(w, req); });
}

void ClientManager::UpdateLobbyTopic(std::string_view topic, RpcCallback cb) {
	MsgLobbyUpdateSettings req;
	req.field_mask = SET_MASK_TOPIC;
	req.topic = TruncateUtf8Bytes(Utils::TrimWhitespace(topic), 512);
	UpdateLobbySettings(std::move(req), std::move(cb));
}

void ClientManager::SendOperAuth(std::string_view admin_password, RpcCallback cb) {
	if (!connected_on_main_thread) {
		if (cb) cb(false, ErrCode::NotInLobby, "Not connected.", {});
		return;
	}
	if (server_info.protocol_version != 0 && (server_info.server_features & SRV_OPER_ENABLED) == 0) {
		if (cb) cb(false, ErrCode::DisabledByPolicy, "Remote /oper is disabled on this server.", {});
		return;
	}
	if ((server_info.server_features & SRV_OPER_REQUIRES_TLS) != 0
		&& !IsEndpointTls(connected_endpoint) && !IsEndpointLoopback(connected_endpoint)) {
		if (cb) cb(false, ErrCode::PermissionDenied, "Refusing to send /oper password over unencrypted connection. Use wss:// (Web) or an SSH/VPN tunnel.", {});
		return;
	}
	uint32_t req_id = AllocRequestId(std::move(cb));
	SendChecked(Opcode::C2S_OPER_AUTH, [&](BinaryWriter& w) {
		w.WriteU32(req_id);
		return w.WriteStr(admin_password);
	});
}

void ClientManager::SendGameModPlayer(MsgGameModPlayer req, RpcCallback cb) {
	req.request_id = AllocRequestId(std::move(cb));
	SendChecked(Opcode::C2S_GAME_MOD_PLAYER, [&](BinaryWriter& w) { return EncodeGameModPlayer(w, req); });
}

void ClientManager::SendGameBroadcast(uint8_t kind, std::string_view text, RpcCallback cb) {
	MsgGameBroadcast req;
	req.request_id = AllocRequestId(std::move(cb));
	req.kind = kind;
	req.text = TruncateUtf8Bytes(text, 512);
	SendChecked(Opcode::C2S_GAME_BROADCAST, [&](BinaryWriter& w) { return EncodeGameBroadcast(w, req); });
}

void ClientManager::SendGameQuery(MsgGameQuery req, RpcCallback cb) {
	req.request_id = AllocRequestId(std::move(cb));
	SendChecked(Opcode::C2S_GAME_QUERY, [&](BinaryWriter& w) { return EncodeGameQuery(w, req); });
}

void ClientManager::SendRoomMod(MsgRoomMod req, RpcCallback cb) {
	req.request_id = AllocRequestId(std::move(cb));
	SendChecked(Opcode::C2S_ROOM_MOD, [&](BinaryWriter& w) { return EncodeRoomMod(w, req); });
}

void ClientManager::SendPartyOp(MsgPartyOp req, RpcCallback cb) {
	req.request_id = AllocRequestId(std::move(cb));
	SendChecked(Opcode::C2S_PARTY_OP, [&](BinaryWriter& w) { return EncodePartyOp(w, req); });
}

void ClientManager::SendBlockOp(MsgBlockOp req, RpcCallback cb) {
	req.request_id = AllocRequestId(std::move(cb));
	SendChecked(Opcode::C2S_BLOCK_OP, [&](BinaryWriter& w) { return EncodeBlockOp(w, req); });
}

void ClientManager::SendReportSubmit(uint32_t target_id, uint32_t msg_id, std::string_view reason, RpcCallback cb) {
	MsgReportSubmit req;
	req.request_id = AllocRequestId(std::move(cb));
	req.target_player_id = target_id;
	req.msg_id = msg_id;
	req.reason = TruncateUtf8Bytes(reason, 256);
	SendChecked(Opcode::C2S_REPORT_SUBMIT, [&](BinaryWriter& w) { return EncodeReportSubmit(w, req); });
}

void ClientManager::SendAdminCmd(MsgAdminCmd req, RpcCallback cb) {
	req.request_id = AllocRequestId(std::move(cb));
	SendChecked(Opcode::C2S_ADMIN_CMD, [&](BinaryWriter& w) { return EncodeAdminCmd(w, req); });
}

void ClientManager::ClearLobbyScopedState(bool clear_host_token) {
	if (clear_host_token && lobby_info.lobby_id != 0) {
		host_tokens_by_lobby.erase({connected_endpoint, lobby_info.lobby_id});
		session.SetHostToken({});
		last_lobby_code.clear();
		last_lobby_password.clear();
	}
	AbortPartialStreams();
	lobby_info = MsgLobbyInfo{};
	lobby_owner_id = 0;
	host_connected = true;
	current_room_moderated = false;
	lobby_host_key.clear();
	lobby_members.clear();
	room_reports.clear();
	local_party_info = MsgPartyUpdate{};
	local_assigned_name.clear();
	game_online_players = 0;
	synced_pics.clear();
	active_play_once_pics.clear();
	play_once_expires.clear();
	dirty_pics.clear();
	synced_pic_anchors.clear();
	requested_policy = RoomPolicy{};
	active_policy = WhitelistPolicy{};
	++lobby_state_rev;
	++lobby_members_rev;
	++party_state_rev;
	++room_reports_rev;
	++room_mode_rev;
	Reset();
	ChatOverlay().ResetHistory();
}

void ClientManager::ResetConnectionFields() {
	AbortPartialStreams();
	connected_on_main_thread = false;
	is_oper = false;
	local_player_id = 0;
	local_assigned_name.clear();
	total_online_players = 0;
	game_online_players = 0;
	server_mode = 0;
	server_name.clear();
	lobby_info = MsgLobbyInfo{};
	lobby_owner_id = 0;
	host_connected = true;
	current_room_moderated = false;
	lobby_host_key.clear();
	lobby_members.clear();
	local_party_info = MsgPartyUpdate{};
	awaiting_room_snapshot = false;
	local_state_valid = false;
	++lobby_state_rev;
	++lobby_members_rev;
	++party_state_rev;
	Reset();
	ChatOverlay().SetStatus("Offline");
}

void ClientManager::Disconnect(bool flush_reliable) {
	if (flush_reliable && connected_on_main_thread) {
		if (room_id >= 1) session.EnqueueSend(Opcode::C2S_ROOM_LEAVE, {}, true);
		if (lobby_info.lobby_id != 0 && server_mode != static_cast<uint8_t>(ServerMode::SINGLE_GAME)) {
			BinaryWriter w;
			w.WriteU32(0);
			session.EnqueueSend(Opcode::C2S_LOBBY_LEAVE, w.Take(), true);
		}
	}
	CancelAllPendingRequests();
	session.Disconnect(flush_reliable);
	session.ClearTokens();
	session_mode = SessionMode::None;
	connected_endpoint.clear();
	reconnect_token.clear();
	host_tokens_by_lobby.clear();
	last_lobby_code.clear();
	last_lobby_password.clear();
	last_connect_had_password = false;
	last_join_target.clear();
	server_info = MsgServerInfo{};
	relay_limits = RelayLimits{};
	requested_policy = RoomPolicy{};
	active_policy = WhitelistPolicy{};
	lobby_list.clear();
	lobby_list_total_count = 0;
	room_reports.clear();
	synced_pics.clear();
	active_play_once_pics.clear();
	play_once_expires.clear();
	dirty_pics.clear();
	synced_pic_anchors.clear();
	allow_server_color_tags = true;
	pending_lobby = PendingLobbyAction{};
	++lobby_list_rev;
	++room_reports_rev;
	ResetConnectionFields();
	ChatOverlay().ResetHistory();
	ChatOverlay().SetRoom(-1);
}

void ClientManager::Quit() {
	probe_session.Disconnect(false);
	Disconnect(true);
	ClearBadgeCharsetCache();
}

void ClientManager::OnReturnToTitle() {
	synced_pics.clear();
	active_play_once_pics.clear();
	play_once_expires.clear();
	dirty_pics.clear();
	synced_pic_anchors.clear();
	OnMapExit();
}

void ClientManager::OnGameDatabaseLoaded() {
	Disconnect(true);
	ClearBadgeCharsetCache();
	auth_prompt = AuthPrompt{};
	draft_lobby_rules = DefaultLobbyRules();
	edit_lobby_rules = DefaultLobbyRules();
	UpdateLocalGameFingerprint();
}

void ClientManager::Reset() {
	auto scene_map = Scene::Find(Scene::Map);
	if (scene_map) {
		std::unordered_set<Drawable*> owned;
		owned.reserve(peers.size() * 4 + fading_peers.size() * 2 + remote_pictures.size() * 2);
		auto collect_peer = [&](const RemotePlayerEntry& p) {
			if (p.sprite) owned.insert(p.sprite.get());
			for (const auto& cs : p.clone_sprites) owned.insert(cs.get());
			for (const auto& sh : p.airship_shadows) owned.insert(sh.get());
			if (p.badge) owned.insert(p.badge.get());
			if (p.battle_animation) owned.insert(p.battle_animation.get());
		};
		for (const auto& kv : peers) collect_peer(kv.second);
		for (const auto& p : fading_peers) collect_peer(p);
		for (const auto& pkv : remote_pictures) {
			for (const auto& kv : pkv.second) {
				if (kv.second.sprite) owned.insert(kv.second.sprite.get());
			}
		}
		if (local_emote_drawable) owned.insert(local_emote_drawable.get());
		if (!owned.empty()) {
			scene_map->GetDrawableList().Retain([&](Drawable* d) {
				return owned.find(d) == owned.end();
			});
		}
	}
	DrawableList dummy_list;
	LocalDrawableListGuard guard(&dummy_list);
	local_emote_drawable.reset();
	for (auto& kv : peers) kv.second.DetachDrawables(&dummy_list);
	for (auto& p : fading_peers) p.DetachDrawables(&dummy_list);
	peers.clear();
	fading_peers.clear();
	custom_bus.ResetRoom();
	EraseAllRemotePictures();
	flash_coalescer.Reset();
	occlusion_tick = 0;
}

void ClientManager::OnMapExit() {
	if (connected_on_main_thread && room_id >= 1) {
		session.EnqueueSend(Opcode::C2S_ROOM_LEAVE, {}, true);
	}
	AbortPartialStreams();
	room_id = -1;
	current_room_moderated = false;
	active_play_once_pics.clear();
	play_once_expires.clear();
	dirty_pics.clear();
	Reset();
	ClearBadgeCharsetCache();
	local_state_valid = false;
	ChatOverlay().SetRoom(-1);
}

std::string ClientManager::FindPeerName(uint32_t player_id) const {
	auto it = peers.find(player_id);
	return (it != peers.end()) ? it->second.name : std::string();
}

std::vector<ClientManager::PeerSnapshot> ClientManager::GetPeerSnapshots() const {
	std::vector<PeerSnapshot> out;
	out.reserve(peers.size());
	for (const auto& kv : peers) out.push_back({kv.first, kv.second.name});
	std::sort(out.begin(), out.end(), [](const PeerSnapshot& a, const PeerSnapshot& b) {
		return a.player_id < b.player_id;
	});
	return out;
}

void ClientManager::SnapshotLocalPlayerState() {
	if (!Main_Data::game_player) {
		local_state_valid = false;
		return;
	}
	last_state = CaptureLocalActorState();
	local_state_valid = true;
}

void ClientManager::SendRoomJoinPacket() {
	if (!connected_on_main_thread || room_id < 1 || !Main_Data::game_player || !IsInLobby()) return;
	SnapshotLocalPlayerState();
	MsgRoomJoin rj;
	rj.request_id = AllocRequestId([this](bool ok, ErrCode, std::string_view msg, const std::vector<uint8_t>&) {
		if (!ok) {
			awaiting_room_snapshot = false;
			if (!msg.empty()) ChatOverlay().PushInfo(msg);
		}
	});
	rj.room_id = room_id;
	rj.pos_x = last_state.x;
	rj.pos_y = last_state.y;
	rj.facing = static_cast<uint8_t>(last_state.facing);
	rj.speed = static_cast<uint8_t>(last_state.speed);
	rj.visual_state = last_state.visual_state;
	// Fallback invalid/overlong optional sprite/system names to "" instead of dropping join.
	rj.sprite_name = (last_state.sprite_name.size() <= MAX_SPRITE_NAME_BYTES && IsSafeAssetName(last_state.sprite_name)) ? last_state.sprite_name : "";
	rj.sprite_index = last_state.sprite_index;
	rj.system_graphic = (last_state.system_graphic.size() <= MAX_SYSTEM_NAME_BYTES && IsSafeAssetName(last_state.system_graphic)) ? last_state.system_graphic : "";
	SendChecked(Opcode::C2S_ROOM_JOIN, [&](BinaryWriter& w) { return EncodeRoomJoin(w, rj); }, true);
}

void ClientManager::RejoinCurrentRoom() {
	Reset();
	if (!IsInLobby() || room_id < 1) {
		awaiting_room_snapshot = false;
		return;
	}
	awaiting_room_snapshot = true;
	SendRoomJoinPacket();
}

void ClientManager::OnMapEnter(int32_t map_id) {
	if (map_id < 1) return;
	room_id = map_id;
	ChatOverlay().SetRoom(map_id);
	if (!session.IsActive() && mp_config.auto_join.Get()) Connect();
	if (IsInLobby()) RejoinCurrentRoom();
}

void ClientManager::ApplyCliDeepLink(std::string_view endpoint, std::string_view lobby, std::string_view nick, std::string_view pw, bool auto_join) {
	if (!nick.empty()) {
		mp_config.player_nickname.Set(std::string(nick));
		session.SetDisplayName(std::string(nick));
	}
	if (!endpoint.empty()) {
		mp_config.auto_join_endpoint.Set(std::string(endpoint));
		deep_link_lobby = std::string(lobby);
		if (auto_join) {
			ConnectTo(endpoint, pw, true);
		}
	}
}

void ClientManager::PreloadManifestHint(std::string_view yaml_text) {
	// Lightweight key extraction for bundled Multiplayer/manifest.yml preset hints.
	auto get_val = [&](std::string_view key) -> std::string {
		size_t pos = 0;
		while (pos < yaml_text.size()) {
			size_t nl = yaml_text.find('\n', pos);
			std::string_view line = (nl == std::string_view::npos) ? yaml_text.substr(pos) : yaml_text.substr(pos, nl - pos);
			line = Utils::TrimWhitespace(line);
			if (StartsWith(line, key) && line.size() > key.size() && line[key.size()] == ':') {
				std::string_view v = Utils::TrimWhitespace(line.substr(key.size() + 1));
				if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) {
					v = v.substr(1, v.size() - 2);
				}
				return std::string(v);
			}
			if (nl == std::string_view::npos) break;
			pos = nl + 1;
		}
		return {};
	};
	std::string preset = get_val("default_room_preset");
	if (!preset.empty()) draft_lobby_rules = PresetLobbyRules(preset, relay_limits);
	std::string sp = get_val("sp_maps");
	if (!sp.empty()) draft_lobby_rules.sp_maps = sp;
}

void ClientManager::Update() {
	PollProbeSession();
	TickPendingRequests();

	// Briefly retry deferred remote /cmd entries when foreground interpreter frees up.
	if (!deferred_remote_cmds.empty() && Scene::instance && Scene::instance->type == Scene::Map) {
		auto& interp = Game_Interpreter::GetForegroundInterpreter();
		if (!interp.IsRunning()) {
			IncomingCustomEvent ev = std::move(deferred_remote_cmds.front());
			deferred_remote_cmds.pop_front();
			HandleIncomingRemoteCommand(ev);
		}
	}

	std::vector<ClientEvent> events;
	session.DrainEvents(events);
	for (const auto& ev : events) {
		switch (ev.kind) {
			case ClientEvent::Kind::StateChanged:
				switch (ev.state) {
					case ConnectionState::DISCONNECTED:
						pending_lobby = PendingLobbyAction{};
						CancelAllPendingRequests();
						ResetConnectionFields();
						if (!ev.text.empty()) ChatOverlay().PushInfo("Disconnected: " + ev.text);
						break;
					case ConnectionState::RECONNECT_WAIT:
						CancelAllPendingRequests();
						ResetConnectionFields();
						if (!ev.text.empty()) ChatOverlay().PushInfo("Disconnected: " + ev.text);
						break;
					case ConnectionState::CONNECTING:
					case ConnectionState::HANDSHAKING:
						connected_on_main_thread = false;
						ChatOverlay().SetStatus("Connecting...");
						break;
					case ConnectionState::CONNECTED:
						connected_on_main_thread = true;
						break;
				}
				break;
			case ClientEvent::Kind::ServerInfo:
				server_info = ev.server_info;
				server_mode = ev.server_info.server_mode;
				total_online_players = ev.server_info.online_players;
				if (ev.server_info.protocol_version == PROTOCOL_VERSION
					&& ev.server_info.requires_password && !last_connect_had_password) {
					auth_prompt.kind = AuthPrompt::Kind::ServerPassword;
					auth_prompt.target = connected_endpoint;
					auth_prompt.message = "Password required for " + (ev.server_info.server_name.empty() ? connected_endpoint : ev.server_info.server_name);
					++auth_prompt.rev;
				}
				break;
			case ClientEvent::Kind::Rejected:
				if (ev.reject_reason == RejectReason::BAD_PASSWORD) {
					auth_prompt.kind = AuthPrompt::Kind::ServerPassword;
					auth_prompt.target = connected_endpoint;
					auth_prompt.message = ev.text.empty() ? "Incorrect server password." : ev.text;
					++auth_prompt.rev;
				} else if (ev.reject_reason == RejectReason::KICKED || ev.reject_reason == RejectReason::VERSION_MISMATCH
					|| ev.reject_reason == RejectReason::BAD_HANDSHAKE || ev.reject_reason == RejectReason::PROTOCOL_ERROR) {
					reconnect_token.clear();
					session.SetReconnectToken({});
				}
				break;
			case ClientEvent::Kind::SystemNotice:
				if (!ev.text.empty()) ChatOverlay().PushInfo(ev.text);
				break;
			case ClientEvent::Kind::Frame:
				HandleEventFrame(ev);
				break;
		}
	}
}

std::string ClientManager::GetLocalDisplayName() const {
	if (!local_assigned_name.empty()) return local_assigned_name;
	std::string cfg_name = mp_config.player_nickname.Get();
	return cfg_name.empty() ? "Guest" : cfg_name;
}

bool ClientManager::CheckOutboundRate(std::deque<std::chrono::steady_clock::time_point>& stamps, uint16_t per_sec) {
	if (per_sec == 0) return false;
	auto now = std::chrono::steady_clock::now();
	while (!stamps.empty() && now - stamps.front() >= std::chrono::seconds(1)) stamps.pop_front();
	if (stamps.size() >= per_sec) return false;
	stamps.push_back(now);
	return true;
}

int ClientManager::GetGlobalChatCooldownRemainingSec() const {
	uint16_t cd = active_policy.GetPolicy().global_chat_cooldown_sec;
	if (cd == 0 || last_global_chat_sent.time_since_epoch().count() == 0 || IsLobbyModerator()) return 0;
	auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - last_global_chat_sent).count();
	return elapsed >= cd ? 0 : static_cast<int>(cd - elapsed);
}

void ClientManager::SendChat(ChatChannel channel, std::string_view text) {
	if (!connected_on_main_thread) {
		ChatOverlay().PushInfo("Not connected.");
		return;
	}
	const bool is_slash = !text.empty() && text.front() == '/' && !(text.size() >= 2 && text[1] == '/');
	if (!is_slash) {
		if (!IsInLobby()) {
			ChatOverlay().PushInfo("Join a Game Room first (/mp or /lobby join).");
			return;
		}
		if (channel == ChatChannel::GLOBAL && !active_policy.GetPolicy().allow_global_chat) {
			ChatOverlay().PushInfo("Global chat is disabled in this Game Room.");
			return;
		}
		if (channel == ChatChannel::PARTY && local_party_info.party_id == 0) {
			ChatOverlay().PushInfo("You are not in a party (/party create <name> or /party join <id>).");
			return;
		}
		if (channel == ChatChannel::LOCAL && current_room_moderated && !IsLobbyModerator()) {
			ChatOverlay().PushInfo("Map chat is moderated (+m).");
			return;
		}
		if (!IsOper() && !CheckOutboundRate(chat_tx_stamps, std::max<uint16_t>(1, active_policy.GetPolicy().chat_rate_per_sec))) {
			ChatOverlay().PushInfo("Slow down (chat rate limit).");
			return;
		}
		if (channel == ChatChannel::GLOBAL) {
			int rem = GetGlobalChatCooldownRemainingSec();
			if (rem > 0) {
				ChatOverlay().PushInfo("Global chat cooldown: wait " + std::to_string(rem) + "s.");
				return;
			}
			last_global_chat_sent = std::chrono::steady_clock::now();
		}
	}
	std::string msg = TruncateUtf8Bytes(text, active_policy.GetPolicy().chat_max_bytes);
	if (msg.empty()) return;
	SendChecked(Opcode::C2S_CHAT, [&](BinaryWriter& w) {
		w.WriteU8(static_cast<uint8_t>(channel));
		return w.WriteStr(msg);
	}, true);
}

void ClientManager::SendRename(std::string_view name, RpcCallback cb) {
	std::string clean = StripControlChars(name, "\\", true);
	uint16_t cap = std::min<uint16_t>(MAX_DISPLAY_NAME_BYTES, connected_on_main_thread ? active_policy.GetPolicy().name_max_bytes : MAX_DISPLAY_NAME_BYTES);
	std::string trimmed = TruncateUtf8Bytes(clean, cap);
	if (!connected_on_main_thread) {
		mp_config.player_nickname.Set(trimmed);
		session.SetDisplayName(trimmed);
		if (cb) cb(true, ErrCode::Invalid, "", {});
		return;
	}
	uint32_t req_id = AllocRequestId([this, trimmed, cb = std::move(cb)](bool ok, ErrCode code, std::string_view msg, const std::vector<uint8_t>& data) {
		if (ok) {
			mp_config.player_nickname.Set(trimmed);
			session.SetDisplayName(trimmed);
		}
		if (cb) cb(ok, code, msg, data);
		else if (!ok && !msg.empty()) ChatOverlay().PushInfo(msg);
	});
	SendChecked(Opcode::C2S_RENAME, [&](BinaryWriter& w) {
		w.WriteU32(req_id);
		return w.WriteStr(trimmed);
	}, true);
}

void ClientManager::SetBadgeSettings(int font, int max_length) {
	font = std::clamp(font, 0, 2);
	max_length = std::clamp(max_length, 0, 64);
	mp_config.badge_font.Set(font);
	mp_config.badge_max_length.Set(max_length);
	auto bf = static_cast<BadgeFont>(font);
	for (auto& kv : peers) {
		if (kv.second.badge) kv.second.badge->SetBadgeAppearance(bf, max_length);
	}
}

void ClientManager::RefreshBadges() {
	for (auto& kv : peers) {
		if (kv.second.badge) kv.second.badge->MarkLabelDirty();
	}
}

void ClientManager::SendPrivacySettings(RpcCallback cb) {
	if (!connected_on_main_thread) return;
	uint32_t req_id = AllocRequestId(std::move(cb));
	SendPacket(Opcode::C2S_PRIVACY_SET, [&](BinaryWriter& w) {
		w.WriteU32(req_id);
		w.WriteU8(static_cast<uint8_t>(std::clamp(mp_config.privacy_mode.Get(), 0, 15)));
		w.WriteU8(mp_config.hide_location.Get() ? 1 : 0);
		w.WriteU8(mp_config.hide_unnamed_players.Get() ? 1 : 0);
	}, true);
}

void ClientManager::SendCapsUpdate() {
	if (!connected_on_main_thread) return;
	auto now = std::chrono::steady_clock::now();
	if (last_caps_send.time_since_epoch().count() != 0 && now - last_caps_send < std::chrono::milliseconds(250)) {
		return;
	}
	last_caps_send = now;
	uint32_t caps = BuildCapabilitiesMask(mp_config);
	session.SetClientCaps(caps);
	SendPacket(Opcode::C2S_UPDATE_CAPS, [&](BinaryWriter& w) { w.WriteU32(caps); }, true);
}

void ClientManager::SetShowRemotePictures(bool enabled) {
	mp_config.render_peer_pictures.Set(enabled);
	if (!enabled) EraseAllRemotePictures();
	SendCapsUpdate();
}

void ClientManager::SetPlayRemoteSounds(bool enabled) {
	mp_config.play_peer_sounds.Set(enabled);
	SendCapsUpdate();
}

void ClientManager::SetShowRemoteBattleAnims(bool enabled) {
	mp_config.render_peer_battle_anims.Set(enabled);
	SendCapsUpdate();
}

void ClientManager::HandleIncomingRemoteCommand(const IncomingCustomEvent& ev) {
	if (!mp_config.accept_remote_commands.Get()) return;
	if (!Scene::instance || Scene::instance->type != Scene::Map) return;
	auto& interp = Game_Interpreter::GetForegroundInterpreter();
	if (interp.IsRunning()) {
		if (deferred_remote_cmds.size() < 4) deferred_remote_cmds.push_back(ev);
		return;
	}

	const auto now = std::chrono::steady_clock::now();
	auto ck = std::make_pair(ev.sender_id, ev.channel);
	auto cit = remote_cmd_cooldowns.find(ck);
	if (cit != remote_cmd_cooldowns.end() && now - cit->second < std::chrono::milliseconds(500)) {
		return;
	}

	int32_t code = 0;
	std::string str;
	std::vector<int32_t> params;
	if (!DecodeCmdPayload(ev.payload, code, str, params)) return;
	if (!local_cmd_filter.IsAllowed(static_cast<uint32_t>(code))) {
		if (last_blocked_cmd_notice.time_since_epoch().count() == 0 || now - last_blocked_cmd_notice >= std::chrono::seconds(3)) {
			last_blocked_cmd_notice = now;
			ChatOverlay().PushInfo("Blocked remote /cmd " + std::to_string(code) + " (AllowedRemoteCommands)");
		}
		return;
	}

	// Sanitize potentially disruptive RPG Maker 10110 control escapes from non-system peers.
	if (code == 10110 && ev.sender_id != 0) {
		std::string safe;
		safe.reserve(str.size());
		for (size_t i = 0; i < str.size(); ++i) {
			if (str[i] == '\\' && i + 1 < str.size()) {
				char nx = str[i + 1];
				if (nx == '^' || nx == '$' || nx == '>' || nx == '<' || nx == '!' || nx == '|') {
					++i;
					continue;
				}
			}
			safe.push_back(str[i]);
		}
		str = std::move(safe);
	}

	remote_cmd_cooldowns[ck] = now;
	interp.Push<InterpreterExecutionType::DebugCall, InterpreterEventType::None>(
		BuildEventCommandList(code, str, params, 4), 0);
}

bool ClientManager::SendCustomEvent(Audience audience, uint32_t target_id, std::string_view channel, std::vector<uint8_t> payload, RpcCallback cb) {
	if (IsSyncBlocked() || channel.empty()) return false;
	if (StartsWith(Utils::LowerCase(channel), "sys:")) return false;
	if (audience == Audience::PLAYER && (target_id == 0 || target_id == local_player_id)) return false;

	const auto& rp = active_policy.GetPolicy();
	const std::string lower_ch = Utils::LowerCase(channel);
	if ((lower_ch == "easyrpg:cmd" || StartsWith(lower_ch, "easyrpg:cmd:")) && !IsCmdChannel(channel)) return false;
	if (StartsWith(lower_ch, "srv:") && !StartsWith(channel, "srv:")) return false;
	if (StartsWith(lower_ch, "own:")) return false;
	const bool is_cmd = IsCmdChannel(channel);
	const bool is_srv = !is_cmd && channel.size() > 4 && StartsWith(channel, "srv:");
	if (is_srv && audience == Audience::GLOBAL) return false;
	if (!is_cmd) {
		if (!active_policy.IsCustomChannelAllowed(channel)) return false;
		if (!is_srv && audience == Audience::GLOBAL && !rp.allow_global_custom_events) return false;
	} else {
		if (!rp.allow_custom_events) return false;
		if (audience == Audience::GLOBAL && !rp.allow_global_custom_events && !IsLobbyModerator()) return false;
	}
	if (payload.size() > CustomEventPayloadLimit(rp.custom_max_payload_bytes, channel)) return false;
	if (!CheckOutboundRate(custom_tx_stamps, std::max<uint16_t>(1, rp.custom_rate_per_sec))) return false;

	MsgCustomEvent ce;
	ce.request_id = AllocRequestId(std::move(cb));
	ce.audience = static_cast<uint8_t>(audience);
	ce.target_id = target_id;
	ce.channel = std::string(channel);
	ce.payload = std::move(payload);

	return SendChecked(Opcode::C2S_CUSTOM_EVENT, [&](BinaryWriter& w) { return EncodeCustomEventC2S(w, ce); }, true);
}

bool ClientManager::SetRoomKV(std::string_view ns, std::string_view key, std::vector<uint8_t> value, RpcCallback cb) {
	if (IsSyncBlocked() || key.empty()) return false;
	if (IsServerOnlyNamespace(ns)) return false;
	if (IsOwnNamespace(ns)) {
		uint32_t owner_id = 0;
		if (!StartsWith(ns, "own:") || !ParseStrictUint32(ns.substr(4), owner_id) || owner_id == 0) return false;
		if (owner_id != local_player_id && !IsLobbyModerator() && !IsOper()) return false;
	}
	if (!active_policy.IsRoomKVAllowed(ns)) return false;
	if (value.size() > RoomKVValueLimit(active_policy.GetPolicy().room_kv_max_value_bytes, ns, key)) return false;

	std::string ns_s(ns), key_s(key);
	custom_bus.SetPendingKV(ns_s, key_s, value);
	uint32_t req_id = AllocRequestId([this, ns_s, key_s, cb = std::move(cb)](bool ok, ErrCode code, std::string_view msg, const std::vector<uint8_t>& data) {
		if (!ok) custom_bus.ClearPendingKV();
		if (cb) cb(ok, code, msg, data);
	});
	bool sent = SendChecked(Opcode::C2S_ROOM_KV_SET, [&](BinaryWriter& w) {
		w.WriteU32(req_id);
		return w.WriteStr(ns) && w.WriteStr(key) && w.WriteBytes(value);
	}, true);
	if (!sent) custom_bus.ClearPendingKV();
	return sent;
}

bool ClientManager::DeleteRoomKV(std::string_view ns, std::string_view key, RpcCallback cb) {
	if (IsSyncBlocked() || key.empty()) return false;
	if (IsServerOnlyNamespace(ns)) return false;
	if (IsOwnNamespace(ns)) {
		uint32_t owner_id = 0;
		if (!StartsWith(ns, "own:") || !ParseStrictUint32(ns.substr(4), owner_id) || owner_id == 0) return false;
		if (owner_id != local_player_id && !IsLobbyModerator() && !IsOper()) return false;
	}
	if (!active_policy.IsRoomKVAllowed(ns)) return false;

	custom_bus.SetPendingKV(ns, key, std::nullopt);
	uint32_t req_id = AllocRequestId([this, cb = std::move(cb)](bool ok, ErrCode code, std::string_view msg, const std::vector<uint8_t>& data) {
		if (!ok) custom_bus.ClearPendingKV();
		if (cb) cb(ok, code, msg, data);
	});
	bool sent = SendChecked(Opcode::C2S_ROOM_KV_DELETE, [&](BinaryWriter& w) {
		w.WriteU32(req_id);
		return w.WriteStr(ns) && w.WriteStr(key);
	}, true);
	if (!sent) custom_bus.ClearPendingKV();
	return sent;
}

} // namespace Multiplayer
