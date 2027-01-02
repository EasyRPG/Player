#ifndef EP_MULTIPLAYER_MP_CLIENT_H
#define EP_MULTIPLAYER_MP_CLIENT_H

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <lcf/rpg/eventcommand.h>
#include <lcf/rpg/sound.h>
#include "async_handler.h"
#include "game_config.h"
#include "game_pictures.h"
#include "multiplayer/client_session.h"
#include "multiplayer/mp_sync_helpers.h"
#include "multiplayer/protocol.h"
#include "multiplayer/remote_actor.h"
#include "multiplayer/whitelist.h"

class Sprite;

namespace Multiplayer {

inline bool CanModerateRole(bool is_host, bool is_mod, uint8_t target_role) {
	if (target_role == static_cast<uint8_t>(SenderRole::GameHost)) return false;
	if (is_host) return true;
	return is_mod && target_role != static_cast<uint8_t>(SenderRole::CoHost);
}

struct IncomingCustomEvent {
	uint32_t sender_id = 0;
	Audience audience = Audience::ROOM;
	int32_t room_id = 0;
	std::string channel;
	std::vector<uint8_t> payload;
};

class CustomEventBus {
public:
	static constexpr size_t MAX_PENDING_EVENTS = 256;
	static constexpr size_t MAX_CHANNELS = 128;

	void ResetRoom();
	void ClearPendingKV();
	void PushIncoming(IncomingCustomEvent ev);
	bool PollChannel(std::string_view channel, IncomingCustomEvent& out);
	void ApplyRoomKVUpdate(const MsgRoomKVUpdate& upd);
	void ApplyRoomKVSync(const std::vector<KVEntry>& entries, bool replace_all);
	void SetPendingKV(std::string_view ns, std::string_view key, std::optional<std::vector<uint8_t>> value);
	std::optional<std::vector<uint8_t>> GetRoomKV(std::string_view ns, std::string_view key) const;
	std::vector<std::pair<std::string, std::string>> ListRoomKVKeys(std::string_view ns_filter = {}) const;

private:
	struct PendingKVEntry {
		bool deleted = false;
		std::vector<uint8_t> value;
	};
	std::unordered_map<std::string, std::deque<IncomingCustomEvent>> channel_queues;
	std::deque<std::string> channel_lru;
	std::map<std::pair<std::string, std::string>, std::vector<uint8_t>> room_kv;
	std::map<std::pair<std::string, std::string>, PendingKVEntry> pending_kv;
};

std::vector<lcf::rpg::EventCommand> BuildEventCommandList(
	int32_t code, std::string_view str, const std::vector<int32_t>& params, int max_msg_lines = 0);

struct RemotePicture {
	bool use_transparent_color = false;
	bool fixed_to_map = false;

	enum VisualSlot { VS_X, VS_Y, VS_MAG, VS_MAG_H, VS_TOP_T, VS_BOT_T, VS_R, VS_G, VS_B, VS_S, VS_FX, VS_COUNT };
	std::array<double, VS_COUNT> cur{0, 0, 100, 100, 0, 0, 100, 100, 100, 100, 0};
	std::array<double, VS_COUNT> fin{0, 0, 100, 100, 0, 0, 100, 100, 100, 100, 0};
	int32_t anchor_map_x = 0, anchor_map_y = 0;
	uint8_t flip_flags = 0, blend_mode = 0, map_layer = 7, pic_flags = 0;
	uint8_t effect_mode = 0;
	double rotation = 0;
	int waver = 0;
	int time_left = 0;

	uint16_t spritesheet_cols = 1;
	uint16_t spritesheet_rows = 1;
	uint16_t spritesheet_frame = 0;
	int last_spritesheet_frame = -1;
	uint8_t spritesheet_speed = 0;
	uint8_t spritesheet_play_once = 0;
	bool play_once_finished = false;
	int anim_frames = 0;
	uint8_t pending_show_origin = 0;
	uint8_t pending_move_origin = 0;
	bool has_pending_move = false;

	FileRequestBinding req_id;
	std::unique_ptr<Sprite> sprite;

	void Detach();
	void ApplyTargetTransform(const PicTransform& pt, bool is_move);
	void ApplyOrigin(bool is_move);
	void Update(int render_ox, int render_oy, bool advance_state = true);
};

class ClientManager {
public:
	struct PeerSnapshot {
		uint32_t player_id = 0;
		std::string name;
	};
	struct ServerProbeResult {
		bool online = false;
		int ping_ms = -1;
		MsgServerInfo info;
		std::string error;
	};
	struct LocalActorState {
		int x = 0;
		int y = 0;
		int facing = 2;
		int speed = 4;
		bool jumping = false;
		ActorVisualState visual_state;
		std::string sprite_name;
		int16_t sprite_index = 0;
		std::string system_graphic;
	};
	struct PendingRequest {
		std::chrono::steady_clock::time_point expires_at{};
		std::function<void(bool ok, ErrCode code, std::string_view msg, const std::vector<uint8_t>& data)> cb;
	};
	using RpcCallback = std::function<void(bool ok, ErrCode code, std::string_view msg, const std::vector<uint8_t>& data)>;

	static constexpr size_t MAX_BUFFERED_STEPS = 5;
	static constexpr int BADGE_OCCLUSION_TICK_STRIDE = 6;

	enum class SessionMode { None, Direct, Relay };

	ClientManager() = default;
	~ClientManager();

	void SetConfig(const Game_ConfigMultiplayer& mp_cfg);
	const Game_ConfigMultiplayer& GetConfig() const { return mp_config; }
	void UpdateLocalGameFingerprint();
	const GameFingerprint& GetLocalGameFingerprint() const { return local_fingerprint; }

	void Connect();
	bool ConnectTo(std::string_view endpoint, std::string_view password = {}, bool as_relay = true);
	void ProbeServer(std::string_view endpoint);
	std::optional<ServerProbeResult> GetServerProbe(std::string_view endpoint) const;
	SessionMode GetSessionMode() const { return session_mode; }
	void Disconnect(bool flush_reliable = true);
	void Quit();
	void Reset();
	void OnMapExit();
	void OnReturnToTitle();
	void OnGameDatabaseLoaded();

	// Game Room (lobby) API
	void RequestLobbyList(std::string_view relay_endpoint = {}, uint16_t offset = 0, uint16_t limit = 50, std::string_view search = {}, bool filter_game = false);
	void CreateLobbyOn(std::string_view relay_endpoint, MsgLobbyCreate req, RpcCallback cb = nullptr);
	void JoinLobbyOn(std::string_view relay_endpoint, std::string_view target, std::string_view password = {}, RpcCallback cb = nullptr);
	void LeaveLobby(RpcCallback cb = nullptr);
	void CloseLobby(RpcCallback cb = nullptr);
	void UpdateLobbyRules(const RoomPolicy& rules, RpcCallback cb = nullptr);
	void UpdateLobbySettings(MsgLobbyUpdateSettings req, RpcCallback cb = nullptr);
	void UpdateLobbyTopic(std::string_view topic, RpcCallback cb = nullptr);

	// Typed RPCs
	void SendOperAuth(std::string_view admin_password, RpcCallback cb = nullptr);
	void SendGameModPlayer(MsgGameModPlayer req, RpcCallback cb = nullptr);
	void SendGameBroadcast(uint8_t kind, std::string_view text, RpcCallback cb = nullptr);
	void SendGameQuery(MsgGameQuery req, RpcCallback cb = nullptr);
	void SendRoomMod(MsgRoomMod req, RpcCallback cb = nullptr);
	void SendPartyOp(MsgPartyOp req, RpcCallback cb = nullptr);
	void SendBlockOp(MsgBlockOp req, RpcCallback cb = nullptr);
	void SendReportSubmit(uint32_t target_id, uint32_t msg_id, std::string_view reason, RpcCallback cb = nullptr);
	void SendAdminCmd(MsgAdminCmd req, RpcCallback cb = nullptr);

	static RoomPolicy DefaultLobbyRules();
	static RoomPolicy PresetLobbyRules(std::string_view preset, const RelayLimits& limits);
	RoomPolicy& GetDraftLobbyRules() { return draft_lobby_rules; }
	const RoomPolicy& GetDraftLobbyRules() const { return draft_lobby_rules; }
	void ResetDraftLobbyRules() { draft_lobby_rules = DefaultLobbyRules(); }
	RoomPolicy& GetEditLobbyRules() { return edit_lobby_rules; }
	const RoomPolicy& GetEditLobbyRules() const { return edit_lobby_rules; }
	void CancelPendingLobbyAction();

	const std::vector<LobbyEntry>& GetLobbyList() const { return lobby_list; }
	uint16_t GetLobbyListTotalCount() const { return lobby_list_total_count; }
	const MsgLobbyInfo& GetCurrentLobby() const { return lobby_info; }
	const std::vector<LobbyMemberEntry>& GetLobbyMembers() const { return lobby_members; }
	std::string FindLobbyMemberName(uint32_t player_id) const;
	const std::vector<MsgReportNotice>& GetRoomReports() const { return room_reports; }
	const std::string& GetLobbyHostKey() const { return lobby_host_key; }
	const RelayLimits& GetRelayLimits() const { return relay_limits; }
	bool IsInLobby() const { return connected_on_main_thread && lobby_info.lobby_id != 0; }
	bool IsLobbyHost() const { return IsInLobby() && server_mode != static_cast<uint8_t>(ServerMode::SINGLE_GAME) && lobby_owner_id == local_player_id; }
	bool IsLobbyModerator() const;
	uint32_t GetLobbyOwnerId() const { return lobby_owner_id; }
	bool IsHostConnected() const { return host_connected; }
	bool IsCurrentRoomModerated() const { return current_room_moderated; }

	uint32_t GetLobbyListRevision() const { return lobby_list_rev; }
	uint32_t GetLobbyStateRevision() const { return lobby_state_rev; }
	uint32_t GetLobbyMembersRevision() const { return lobby_members_rev; }
	uint32_t GetPartyStateRevision() const { return party_state_rev; }
	uint32_t GetRoomReportsRevision() const { return room_reports_rev; }
	uint32_t GetRoomModeRevision() const { return room_mode_rev; }
	uint32_t GetServerProbeRevision() const { return server_probe_rev; }
	const std::string& GetActiveEndpoint() const { return connected_endpoint; }

	void Update();
	void OnMapTick();
	void OnMapEnter(int32_t map_id);

	void OnSoundEffectPlayed(const lcf::rpg::Sound& se);
	void OnLocalFlash(int r, int g, int b, int power, int frames);
	void OnScreenFlash(int r, int g, int b, int power, int frames);
	void OnBattleAnimPlayed(int anim_id);
	bool IsBattleAnimRelayed(int anim_id) const;
	void SendCapsUpdate();

	void OnPictureShow(int pic_id, const Game_Pictures::ShowParams& params);
	void OnPictureMove(int pic_id, const Game_Pictures::MoveParams& params, int duration);
	void OnPictureErase(int pic_id);
	void OnAllLocalPicturesErased();
	void OnPictureIdSwapped(int id1, int id2);

	void SendChat(ChatChannel channel, std::string_view text);
	void SendRename(std::string_view name, RpcCallback cb = nullptr);
	void SendPrivacySettings(RpcCallback cb = nullptr);
	void SetBadgeSettings(int font, int max_length);
	void RefreshBadges();
	void SetShowRemotePictures(bool enabled);
	void SetPlayRemoteSounds(bool enabled);
	void SetShowRemoteBattleAnims(bool enabled);
	int GetGlobalChatCooldownRemainingSec() const;

	bool SendCustomEvent(Audience audience, uint32_t target_id, std::string_view channel, std::vector<uint8_t> payload, RpcCallback cb = nullptr);
	bool SetRoomKV(std::string_view ns, std::string_view key, std::vector<uint8_t> value, RpcCallback cb = nullptr);
	bool DeleteRoomKV(std::string_view ns, std::string_view key, RpcCallback cb = nullptr);
	CustomEventBus& CustomEvents() { return custom_bus; }

	uint32_t GetLocalPlayerId() const { return local_player_id; }
	std::string GetLocalDisplayName() const;
	bool IsOper() const { return connected_on_main_thread && is_oper; }
	int GetPingMs() const { return session.GetPingMs(); }
	const WhitelistPolicy& GetActivePolicy() const { return active_policy; }
	const RoomPolicy& GetRequestedPolicy() const { return requested_policy; }
	size_t GetPeerCount() const { return peers.size(); }
	bool IsConnecting() const { auto st = session.GetState(); return st == ConnectionState::CONNECTING || st == ConnectionState::HANDSHAKING; }
	bool IsConnected() const { return connected_on_main_thread; }
	struct AuthPrompt {
		enum class Kind { None, ServerPassword, LobbyPassword };
		Kind kind = Kind::None;
		std::string target;
		std::string message;
		uint32_t rev = 0;
	};
	const AuthPrompt& GetAuthPrompt() const { return auth_prompt; }
	void ClearAuthPrompt() { auth_prompt.kind = AuthPrompt::Kind::None; }
	uint8_t GetServerMode() const { return server_mode; }
	const MsgServerInfo& GetServerInfo() const { return server_info; }
	uint32_t GetTotalOnlinePlayers() const { return total_online_players; }
	uint32_t GetGameOnlinePlayers() const { return game_online_players; }
	const std::string& GetServerName() const { return server_name; }
	bool AllowsServerColorTags() const { return allow_server_color_tags; }
	std::vector<PeerSnapshot> GetPeerSnapshots() const;
	std::string FindPeerName(uint32_t player_id) const;
	uint32_t GetLocalPartyId() const { return local_party_info.party_id; }
	const MsgPartyUpdate& GetLocalPartyInfo() const { return local_party_info; }
	int32_t GetRoomId() const { return room_id; }
	bool IsSessionActive() const { return session.IsActive(); }
	bool IsSyncBlocked() const;
	bool IsSoloMode() const;

	// Deep-link / manifest helpers
	void ApplyCliDeepLink(std::string_view endpoint, std::string_view lobby, std::string_view nick, std::string_view pw, bool auto_join);
	void PreloadManifestHint(std::string_view yaml_text);

private:
	enum class PendingLobbyKind { None, List, Create, Join };
	struct PendingLobbyAction {
		PendingLobbyKind kind = PendingLobbyKind::None;
		MsgLobbyListReq list_req;
		MsgLobbyCreate create_req;
		MsgLobbyJoin join_req;
		RpcCallback cb;
	};
	struct StreamBuffer {
		uint16_t chunk_total = 0;
		uint16_t received = 0;
		std::chrono::steady_clock::time_point expires_at{};
		std::map<uint16_t, std::vector<uint8_t>> parts;
	};

	uint32_t AllocRequestId(RpcCallback cb = nullptr);
	void ResolveRequest(uint32_t req_id, bool ok, ErrCode code, std::string_view msg, const std::vector<uint8_t>& data);
	void CancelAllPendingRequests();
	void TickPendingRequests();
	void AbortPartialStreams();
	void HandleEventFrame(const ClientEvent& ev);
	void HandleIncomingRemoteCommand(const IncomingCustomEvent& ev);
	void QueueOrSendLobbyAction(std::string_view relay_endpoint, PendingLobbyAction action);
	bool FlushPendingLobbyAction();
	void PollProbeSession();
	void PruneDisallowedStateOnPolicyUpdate();
	LocalActorState CaptureLocalActorState() const;
	void ResetConnectionFields();
	void ClearLobbyScopedState(bool clear_host_token);
	void SendRoomJoinPacket();
	void RejoinCurrentRoom();
	void SnapshotLocalPlayerState();
	void SyncLocalPlayerState();
	void TriggerEmote(uint32_t player_id, std::string_view text);
	void UpdateLocalEmote(int rox, int roy);
	void SpawnOrSyncPeer(const MsgPlayerJoin& pj, bool fade_in);
	void BeginPeerFadeOut(uint32_t player_id);
	void AdvancePeerMovement(RemotePlayerEntry& entry);
	void SyncRemoteAirshipShadows(RemotePlayerEntry& entry, int rox, int roy);
	void UpdateBadgeOcclusion();
	void ApplyRemotePictureShow(uint32_t player_id, const MsgPictureShow& ps);
	void ApplyRemotePictureMove(uint32_t player_id, const MsgPictureMove& pm);
	void EraseRemotePicture(uint32_t player_id, uint16_t pic_id);
	void EraseAllRemotePictures();
	void EraseRemotePicturesForPlayer(uint32_t player_id);
	void UpdateRemotePictures(int render_ox, int render_oy);
	void SendPictureSnapshot(int pic_id, bool bypass_rate_limit);
	void FlushDirtyPictures();
	void ResendActiveSyncedPictures();
	size_t CountTrackedPictures() const;
	void PruneExpiredPlayOncePics();
	PicTransform CapturePicTransform(const Game_Pictures::Params& params) const;
	bool CheckOutboundRate(std::deque<std::chrono::steady_clock::time_point>& stamps, uint16_t per_sec);

	template <typename Fn>
	bool SendPacket(Opcode op, Fn&& fn, bool reliable = true) {
		BinaryWriter w;
		fn(w);
		return session.EnqueueSend(op, w.Take(), reliable);
	}
	template <typename Fn>
	bool SendChecked(Opcode op, Fn&& fn, bool reliable = true) {
		BinaryWriter w;
		if (!fn(w)) return false;
		return session.EnqueueSend(op, w.Take(), reliable);
	}

	Game_ConfigMultiplayer mp_config;
	GameFingerprint local_fingerprint;
	RelayLimits relay_limits;
	RoomPolicy requested_policy;
	WhitelistPolicy active_policy;

	ClientSession session;
	ClientSession probe_session;
	std::string probe_endpoint;
	bool probe_active = false;
	std::map<std::string, ServerProbeResult> probe_cache;
	CustomEventBus custom_bus;

	bool connected_on_main_thread = false;
	bool is_oper = false;
	uint32_t local_player_id = 0;
	EventCommandFilter local_cmd_filter = EventCommandFilter::Parse("10110");
	std::string local_assigned_name;
	bool allow_server_color_tags = true;
	std::string server_name;
	std::string connected_endpoint;
	std::string reconnect_token;
	std::map<std::pair<std::string, uint32_t>, std::string> host_tokens_by_lobby;
	std::string last_lobby_code;
	std::string last_lobby_password;
	uint32_t total_online_players = 0;
	uint32_t game_online_players = 0;
	uint8_t server_mode = 0;
	bool last_connect_had_password = false;
	std::string last_join_target;
	MsgServerInfo server_info;
	AuthPrompt auth_prompt;
	MsgPartyUpdate local_party_info;
	MsgLobbyInfo lobby_info;
	uint32_t lobby_owner_id = 0;
	bool host_connected = true;
	bool current_room_moderated = false;
	std::vector<LobbyMemberEntry> lobby_members;
	std::vector<MsgReportNotice> room_reports;
	std::string lobby_host_key;
	std::vector<LobbyEntry> lobby_list;
	uint16_t lobby_list_total_count = 0;
	uint32_t lobby_list_rev = 0;
	uint32_t lobby_state_rev = 0;
	uint32_t lobby_members_rev = 0;
	uint32_t party_state_rev = 0;
	uint32_t room_reports_rev = 0;
	uint32_t room_mode_rev = 0;
	uint32_t server_probe_rev = 0;

	uint32_t next_request_id = 1;
	std::unordered_map<uint32_t, PendingRequest> pending_requests;
	std::map<std::pair<uint8_t, uint32_t>, StreamBuffer> chunk_streams;
	std::vector<MsgChatS2C> chat_history_accum;
	std::vector<LobbyEntry> lobby_list_accum;
	std::vector<LobbyMemberEntry> lobby_members_accum;
	std::vector<MsgPlayerJoin> room_snap_accum;
	std::vector<MsgPictureShow> pic_snap_accum;
	std::vector<KVEntry> kv_sync_accum;

	PendingLobbyAction pending_lobby;
	std::string deep_link_lobby;
	SessionMode session_mode = SessionMode::None;
	RoomPolicy draft_lobby_rules = DefaultLobbyRules();
	RoomPolicy edit_lobby_rules = DefaultLobbyRules();
	int32_t room_id = -1;
	bool awaiting_room_snapshot = false;

	bool local_state_valid = false;
	LocalActorState last_state;

	std::unordered_map<uint32_t, RemotePlayerEntry> peers;
	std::vector<RemotePlayerEntry> fading_peers;
	std::unique_ptr<Drawable> local_emote_drawable;
	struct PicAnchor { int32_t map_x = 0; int32_t map_y = 0; bool fixed_to_map = false; };
	std::set<int> synced_pics;
	std::set<int> active_play_once_pics;
	std::unordered_map<int, std::chrono::steady_clock::time_point> play_once_expires;
	std::set<int> dirty_pics;
	std::unordered_map<int, PicAnchor> synced_pic_anchors;
	std::unordered_map<uint32_t, std::unordered_map<uint16_t, RemotePicture>> remote_pictures;

	std::map<std::pair<uint32_t, std::string>, std::chrono::steady_clock::time_point> remote_cmd_cooldowns;
	std::chrono::steady_clock::time_point last_blocked_cmd_notice{};
	std::chrono::steady_clock::time_point last_global_chat_sent{};
	std::chrono::steady_clock::time_point last_caps_send{};
	std::deque<std::chrono::steady_clock::time_point> se_tx_stamps;
	std::deque<std::chrono::steady_clock::time_point> state_tx_stamps;
	std::deque<std::chrono::steady_clock::time_point> custom_tx_stamps;
	std::deque<std::chrono::steady_clock::time_point> chat_tx_stamps;
	std::deque<std::chrono::steady_clock::time_point> pic_tx_stamps;
	std::deque<IncomingCustomEvent> deferred_remote_cmds;

	FlashCoalescer flash_coalescer;
	int occlusion_tick = 0;
};

} // namespace Multiplayer

Multiplayer::ClientManager& MP();

#endif
