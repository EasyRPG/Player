#include "multiplayer/mp_client.h"
#include "multiplayer/chat_panel.h"
#include "battle_animation.h"
#include "game_battle.h"
#include "game_map.h"
#include "game_player.h"
#include "game_system.h"
#include "main_data.h"
#include "scene.h"
#include <lcf/reader_util.h>
#include <algorithm>
#include <cmath>

namespace Multiplayer {

namespace {
class RemoteBattleAnim final : public BattleAnimationMap {
public:
	RemoteBattleAnim(const lcf::rpg::Animation& anim, Game_Character& target)
		: BattleAnimationMap(anim, target, false), target_char(target) {}
protected:
	void ProcessAnimationTiming(const lcf::rpg::AnimationTiming& timing) override {
		ProcessAnimationFlash(timing);
		if (Game_Battle::IsBattleRunning() || !Main_Data::game_system || !Main_Data::game_player) return;
		if (!MP().GetConfig().play_peer_sounds.Get()) return;
		if (timing.se.name.empty() || timing.se.name == "(OFF)" || timing.se.volume <= 0) return;
		if (!MP().GetActivePolicy().IsSoundAllowed(timing.se.name)) return;
		int dx = WrapMapDelta(target_char.GetX() - Main_Data::game_player->GetX(), Game_Map::LoopHorizontal(), Game_Map::GetTilesX());
		int dy = WrapMapDelta(target_char.GetY() - Main_Data::game_player->GetY(), Game_Map::LoopVertical(), Game_Map::GetTilesY());
		float dist = std::hypot(static_cast<float>(dx), static_cast<float>(dy));
		constexpr float kHearingRadius = 8.5f;
		float falloff = std::max(0.0f, 1.0f - (dist / kHearingRadius));
		int vol = static_cast<int>(std::lround(falloff * falloff * std::min<int>(timing.se.volume, 100) * 0.8f));
		if (vol <= 0) return;
		lcf::rpg::Sound se = timing.se;
		se.volume = vol;
		se.tempo = std::clamp<int>(se.tempo, 10, 400);
		se.balance = std::clamp<int>(50 + dx * 6, 0, 100);
		Main_Data::game_system->SePlay(se);
	}
	void UpdateScreenFlash() override {}
private:
	const Game_Character& target_char;
};

} // namespace

void ClientManager::PruneDisallowedStateOnPolicyUpdate() {
	for (auto it = synced_pics.begin(); it != synced_pics.end();) {
		int pic_id = *it;
		auto* pic = Main_Data::game_pictures ? Main_Data::game_pictures->GetPicturePtr(pic_id) : nullptr;
		if (!pic || !pic->Exists() || !active_policy.IsPictureIdAllowed(pic->data.name, static_cast<uint16_t>(pic_id))) {
			synced_pic_anchors.erase(pic_id);
			it = synced_pics.erase(it);
		} else {
			++it;
		}
	}
	for (auto it = active_play_once_pics.begin(); it != active_play_once_pics.end();) {
		int pic_id = *it;
		auto* pic = Main_Data::game_pictures ? Main_Data::game_pictures->GetPicturePtr(pic_id) : nullptr;
		if (!pic || !pic->Exists() || !active_policy.IsPictureIdAllowed(pic->data.name, static_cast<uint16_t>(pic_id))) {
			play_once_expires.erase(pic_id);
			it = active_play_once_pics.erase(it);
		} else {
			++it;
		}
	}
	if (!active_policy.GetPolicy().allow_pictures) {
		EraseAllRemotePictures();
	}
	if (!active_policy.GetPolicy().allow_battle_anims) {
		LocalDrawableListGuard guard;
		for (auto& kv : peers) kv.second.battle_animation.reset();
	}
	if (room_id >= 1 && active_policy.IsMapExcluded(room_id)) {
		LocalDrawableListGuard guard;
		for (auto& kv : peers) {
			if (kv.second.actor) kv.second.actor->ClearRepeatingFlash();
			kv.second.battle_animation.reset();
		}
		EraseAllRemotePictures();
	}
}

void ClientManager::HandleEventFrame(const ClientEvent& ev) {
	const auto& frame = ev.frame;
	BinaryReader r(frame.payload.data(), frame.payload.size());
	auto scrub_asset = [](std::string& s) { if (!s.empty() && !IsSafeAssetName(s)) s.clear(); };
	auto apply_policy = [&](const RelayLimits& lim, const RoomPolicy& pol, std::string sname, uint8_t tags) {
		relay_limits = lim;
		active_policy = WhitelistPolicy(pol);
		server_name = std::move(sname);
		allow_server_color_tags = (tags != 0);
		if (lobby_info.lobby_id != 0 && !lobby_info.name.empty()) ChatOverlay().SetStatus(lobby_info.name);
		else if (server_mode == static_cast<uint8_t>(ServerMode::MULTI_GAME)) ChatOverlay().SetStatus("Server (No Game)");
		else if (!server_name.empty()) ChatOverlay().SetStatus(server_name);
		PruneDisallowedStateOnPolicyUpdate();
		ChatOverlay().RefreshHeader();
	};

	switch (frame.opcode) {
		case Opcode::S2C_WELCOME: {
			const MsgWelcome& w = ev.welcome;
			is_oper = false;
			local_player_id = w.player_id;
			server_mode = w.server_mode;
			local_assigned_name.clear();
			const bool had_reconn = !reconnect_token.empty();
			if (!w.reconnect_token.empty()) {
				reconnect_token = w.reconnect_token;
				session.SetReconnectToken(reconnect_token);
			}
			apply_policy(w.limits, w.policy, std::move(w.server_name), w.allow_server_color_tags);
			if (connected_on_main_thread) SendPrivacySettings();

			if (!deep_link_lobby.empty() && w.rebound_lobby_id == 0 && server_mode == static_cast<uint8_t>(ServerMode::MULTI_GAME)) {
				std::string target = std::move(deep_link_lobby);
				deep_link_lobby.clear();
				JoinLobbyOn(connected_endpoint, target, "");
				break;
			}

			if (had_reconn && w.rebound_lobby_id == 0 && server_mode == static_cast<uint8_t>(ServerMode::MULTI_GAME)) {
				ClearLobbyScopedState(false);
				ChatOverlay().PushInfo("Previous session expired.");
				if (!last_lobby_code.empty()) {
					std::string code = last_lobby_code;
					std::string pw = last_lobby_password;
					JoinLobbyOn(connected_endpoint, code, pw);
					break;
				}
			}

			const bool switching_lobby = FlushPendingLobbyAction();
			if (w.rebound_lobby_id != 0) {
				// Wait for S2C_LOBBY_INFO before rejoining map.
				break;
			}
			if (server_mode == static_cast<uint8_t>(ServerMode::MULTI_GAME) && lobby_info.lobby_id == 0 && !switching_lobby) {
				ChatOverlay().SetStatus("Server (No Game)");
			}
			break;
		}
		case Opcode::S2C_ERROR: {
			MsgError err;
			if (!DecodeError(r, err)) return;
			if (err.op_context == static_cast<uint8_t>(OpContext::LobbyJoin)
				&& err.code == ErrCode::BadPassword) {
				auth_prompt.kind = AuthPrompt::Kind::LobbyPassword;
				auth_prompt.target = last_join_target;
				auth_prompt.message = err.message.empty() ? "Incorrect game password." : err.message;
				++auth_prompt.rev;
			}
			if (err.request_id != 0) {
				ResolveRequest(err.request_id, false, err.code, err.message, {});
			} else if (!err.message.empty()) {
				ChatOverlay().PushInfo(err.message);
			}
			break;
		}
		case Opcode::S2C_RPC_RESULT: {
			MsgRPCResult res;
			if (!DecodeRPCResult(r, res)) return;
			auto key = std::make_pair(static_cast<uint8_t>(Opcode::S2C_RPC_RESULT), res.chunk.stream_id);
			if (res.chunk.chunk_total <= 1) {
				ResolveRequest(res.request_id, true, ErrCode::Invalid, "", res.payload);
				return;
			}
			auto& sb = chunk_streams[key];
			sb.chunk_total = res.chunk.chunk_total;
			sb.expires_at = std::chrono::steady_clock::now() + std::chrono::seconds(15);
			if (sb.parts.find(res.chunk.chunk_index) == sb.parts.end()) {
				sb.parts[res.chunk.chunk_index] = std::move(res.payload);
				++sb.received;
			}
			if (sb.received >= sb.chunk_total) {
				std::vector<uint8_t> combined;
				for (const auto& p : sb.parts) combined.insert(combined.end(), p.second.begin(), p.second.end());
				chunk_streams.erase(key);
				ResolveRequest(res.request_id, true, ErrCode::Invalid, "", combined);
			}
			break;
		}
		case Opcode::S2C_LOBBY_LIST: {
			MsgLobbyListChunk ch;
			if (!DecodeLobbyListChunk(r, ch)) return;
			if (ch.chunk.chunk_index == 0) lobby_list_accum.clear();
			lobby_list_accum.insert(lobby_list_accum.end(), ch.entries.begin(), ch.entries.end());
			if (ch.chunk.chunk_index + 1 >= ch.chunk.chunk_total) {
				lobby_list = std::move(lobby_list_accum);
				lobby_list_accum.clear();
				lobby_list_total_count = ch.total_count;
				++lobby_list_rev;
				ResolveRequest(ch.request_id, true, ErrCode::Invalid, "", {});
			}
			break;
		}
		case Opcode::S2C_LOBBY_INFO: {
			MsgLobbyInfo info;
			if (!DecodeLobbyInfo(r, info)) return;
			const uint32_t prev_id = lobby_info.lobby_id;
			lobby_info = std::move(info);
			requested_policy = lobby_info.requested;
			active_policy = WhitelistPolicy(lobby_info.effective);
			++lobby_state_rev;
			if (lobby_info.lobby_id == 0) {
				ClearLobbyScopedState(false);
				ChatOverlay().SetStatus(server_mode == static_cast<uint8_t>(ServerMode::MULTI_GAME)
					? "Server (No Game)" : (server_name.empty() ? "Online" : server_name));
			} else {
				if (!lobby_info.code.empty()) last_lobby_code = lobby_info.code;
				if (!lobby_info.name.empty()) ChatOverlay().SetStatus(lobby_info.name);
				if (lobby_info.lobby_id != prev_id) {
					if (prev_id != 0) {
						synced_pics.clear();
						active_play_once_pics.clear();
						play_once_expires.clear();
						local_party_info = MsgPartyUpdate{};
						ChatOverlay().ResetHistory();
					}
					if (room_id >= 1 && Main_Data::game_player) RejoinCurrentRoom();
				}
				PruneDisallowedStateOnPolicyUpdate();
			}
			ChatOverlay().RefreshHeader();
			break;
		}
		case Opcode::S2C_LOBBY_STATS: {
			MsgLobbyStats st;
			if (!DecodeLobbyStats(r, st)) return;
			if (st.lobby_id == lobby_info.lobby_id) {
				game_online_players = st.player_count;
				lobby_owner_id = st.owner_id;
				host_connected = (st.host_connected != 0);
				if (lobby_owner_id != local_player_id) lobby_host_key.clear();
				++lobby_state_rev;
				ChatOverlay().RefreshHeader();
			}
			break;
		}
		case Opcode::S2C_LOBBY_HOST_KEY: {
			std::string key;
			if (!r.ReadStr(key, 64) || !r.AtEnd()) return;
			lobby_host_key = std::move(key);
			++lobby_state_rev;
			break;
		}
		case Opcode::S2C_LOBBY_HOST_TOKEN: {
			uint32_t lid = 0;
			std::string tok;
			if (!r.ReadU32(lid) || !r.ReadStr(tok, 64) || !r.AtEnd()) return;
			if (lid != 0 && !connected_endpoint.empty()) {
				host_tokens_by_lobby[{connected_endpoint, lid}] = tok;
				session.SetHostToken(std::move(tok));
			}
			break;
		}
		case Opcode::S2C_LOBBY_MEMBERS: {
			MsgLobbyMembers mm;
			if (!DecodeLobbyMembers(r, mm)) return;
			if (mm.lobby_id != lobby_info.lobby_id) return;
			if (mm.mode == LOBBY_MEMBERS_SNAPSHOT) {
				if (mm.chunk.chunk_index == 0) lobby_members_accum.clear();
				lobby_members_accum.insert(lobby_members_accum.end(), mm.entries.begin(), mm.entries.end());
				if (mm.chunk.chunk_index + 1 >= mm.chunk.chunk_total) {
					lobby_members = std::move(lobby_members_accum);
					lobby_members_accum.clear();
					++lobby_members_rev;
				}
			} else {
				for (const auto& e : mm.entries) {
					auto it = std::find_if(lobby_members.begin(), lobby_members.end(),
						[&](const LobbyMemberEntry& m) { return m.player_id == e.player_id; });
					if (e.op == MEMBER_OP_DEL) {
						if (it != lobby_members.end()) lobby_members.erase(it);
					} else if (it != lobby_members.end()) {
						*it = e;
					} else {
						lobby_members.push_back(e);
					}
				}
				++lobby_members_rev;
			}
			break;
		}
		case Opcode::S2C_SERVER_STATS: {
			uint32_t total = 0, game_online = 0;
			if (!r.ReadU32(total) || !r.ReadU32(game_online) || !r.AtEnd()) return;
			total_online_players = total;
			game_online_players = game_online;
			ChatOverlay().RefreshHeader();
			break;
		}
		case Opcode::S2C_POLICY_UPDATE: {
			RelayLimits lim;
			RoomPolicy pol;
			std::string sname;
			uint8_t allow_tags = 1;
			if (!DecodeRelayLimits(r, lim) || !DecodeRoomPolicy(r, pol) || !r.ReadStr(sname, 128) || !r.ReadU8(allow_tags) || !r.AtEnd()) return;
			apply_policy(lim, pol, std::move(sname), allow_tags);
			break;
		}
		case Opcode::S2C_OPER_STATUS: {
			uint8_t flag = 0;
			if (!r.ReadU8(flag) || !r.AtEnd()) return;
			is_oper = (flag != 0);
			ChatOverlay().RefreshHeader();
			break;
		}
		case Opcode::S2C_ROOM_ENTER: {
			MsgRoomEnter enter;
			if (!DecodeRoomEnter(r, enter)) return;
			// Ignore stale room-enter responses without looping OnMapEnter.
			if (enter.room_id != room_id) return;
			AbortPartialStreams();
			custom_bus.ClearPendingKV();
			current_room_moderated = (enter.moderated != 0);
			total_online_players = enter.total_online_players;
			game_online_players = enter.game_online_players;
			awaiting_room_snapshot = true;
			++room_mode_rev;
			ChatOverlay().RefreshHeader();
			break;
		}
		case Opcode::S2C_ROOM_MODE: {
			int32_t rid = 0;
			uint8_t mod = 0;
			if (!r.ReadI32(rid) || !r.ReadU8(mod) || !r.AtEnd()) return;
			if (rid == room_id) {
				current_room_moderated = (mod != 0);
				++room_mode_rev;
				ChatOverlay().RefreshHeader();
			}
			break;
		}
		case Opcode::S2C_ROOM_SNAPSHOT: {
			MsgRoomSnapshot rs;
			if (!DecodeRoomSnapshot(r, rs)) return;
			if (rs.room_id != room_id) return;
			if (rs.chunk.chunk_index == 0) room_snap_accum.clear();
			room_snap_accum.insert(room_snap_accum.end(), rs.peers.begin(), rs.peers.end());
			if (rs.chunk.chunk_index + 1 >= rs.chunk.chunk_total) {
				for (auto& pj : room_snap_accum) {
					scrub_asset(pj.sprite_name);
					scrub_asset(pj.system_graphic);
					if (pj.player_id != local_player_id) SpawnOrSyncPeer(pj, false);
				}
				room_snap_accum.clear();
			}
			break;
		}
		case Opcode::S2C_PICTURE_SNAPSHOT: {
			MsgPictureSnapshot ps;
			if (!DecodePictureSnapshot(r, ps)) return;
			if (ps.room_id != room_id) return;
			if (ps.chunk.chunk_index == 0) pic_snap_accum.clear();
			pic_snap_accum.insert(pic_snap_accum.end(), ps.pics.begin(), ps.pics.end());
			if (ps.chunk.chunk_index + 1 >= ps.chunk.chunk_total) {
				if (mp_config.render_peer_pictures.Get() && !IsSyncBlocked()) {
					for (const auto& pic : pic_snap_accum) {
						if (mp_config.fixed_map_pics_only.Get() && !pic.fixed_to_map) continue;
						if (active_policy.IsPictureIdAllowed(pic.name, pic.pic_id)) ApplyRemotePictureShow(pic.player_id, pic);
					}
				}
				pic_snap_accum.clear();
			}
			break;
		}
		case Opcode::S2C_ROOM_KV_SYNC: {
			MsgRoomKVSync ks;
			if (!DecodeRoomKVSync(r, ks)) return;
			if (ks.room_id != room_id) return;
			if (ks.chunk.chunk_index == 0) kv_sync_accum.clear();
			kv_sync_accum.insert(kv_sync_accum.end(), ks.entries.begin(), ks.entries.end());
			if (ks.chunk.chunk_index + 1 >= ks.chunk.chunk_total) {
				custom_bus.ApplyRoomKVSync(kv_sync_accum, true);
				kv_sync_accum.clear();
			}
			break;
		}
		case Opcode::S2C_ROOM_READY: {
			int32_t rid = 0;
			if (!r.ReadI32(rid) || !r.AtEnd()) return;
			if (rid == room_id) {
				awaiting_room_snapshot = false;
				if (!IsSyncBlocked()) ResendActiveSyncedPictures();
			}
			break;
		}
		case Opcode::S2C_PLAYER_JOIN: {
			MsgPlayerJoin pj;
			if (!DecodePlayerJoin(r, pj)) return;
			scrub_asset(pj.sprite_name);
			scrub_asset(pj.system_graphic);
			if (pj.player_id != local_player_id) SpawnOrSyncPeer(pj, !awaiting_room_snapshot);
			break;
		}
		case Opcode::S2C_PLAYER_LEAVE: {
			uint32_t pid = 0;
			if (!r.ReadU32(pid) || !r.AtEnd()) return;
			BeginPeerFadeOut(pid);
			break;
		}
		case Opcode::S2C_PLAYER_RENAME: {
			uint32_t pid = 0;
			std::string name;
			if (!r.ReadU32(pid) || !r.ReadStr(name, MAX_DISPLAY_NAME_BYTES) || !r.AtEnd()) return;
			if (pid == local_player_id) local_assigned_name = name;
			auto it = peers.find(pid);
			if (it != peers.end()) {
				it->second.name = name;
				if (it->second.badge) it->second.badge->SetLabel(name);
			}
			for (auto& m : lobby_members) {
				if (m.player_id == pid) { m.name = name; ++lobby_members_rev; break; }
			}
			for (auto& pm : local_party_info.members) {
				if (pm.player_id == pid) { pm.name = name; ++party_state_rev; break; }
			}
			break;
		}
		case Opcode::S2C_PLAYER_MOVE: {
			uint32_t pid = 0; int32_t x = 0, y = 0; uint8_t flags = 0;
			if (!r.ReadU32(pid) || !r.ReadI32(x) || !r.ReadI32(y) || !r.ReadU8(flags) || !r.AtEnd()) return;
			auto it = peers.find(pid);
			if (it != peers.end()) {
				PushStepCommand(it->second.step_queue, {flags == 1 ? StepCommand::Kind::Teleport : StepCommand::Kind::Step, x, y}, MAX_BUFFERED_STEPS);
			}
			break;
		}
		case Opcode::S2C_PLAYER_JUMP: {
			uint32_t pid = 0; int32_t x = 0, y = 0;
			if (!r.ReadU32(pid) || !r.ReadI32(x) || !r.ReadI32(y) || !r.AtEnd()) return;
			auto it = peers.find(pid);
			if (it != peers.end()) PushStepCommand(it->second.step_queue, {StepCommand::Kind::Jump, x, y}, MAX_BUFFERED_STEPS);
			break;
		}
		case Opcode::S2C_PLAYER_FACING: {
			uint32_t pid = 0; uint8_t f = 0;
			if (!r.ReadU32(pid) || !r.ReadU8(f) || !r.AtEnd()) return;
			auto it = peers.find(pid);
			if (it != peers.end() && it->second.actor) {
				uint8_t dir = std::min<uint8_t>(f, 3);
				if (it->second.step_queue.empty() && it->second.actor->IsStopping()) {
					if (!it->second.actor->IsFacingLocked()) it->second.actor->SetDirection(dir);
					it->second.actor->SetFacing(dir);
				} else {
					StepCommand sc;
					sc.kind = StepCommand::Kind::Facing;
					sc.facing = dir;
					PushStepCommand(it->second.step_queue, sc, MAX_BUFFERED_STEPS);
				}
			}
			break;
		}
		case Opcode::S2C_PLAYER_SPEED: {
			uint32_t pid = 0; uint8_t sp = 0;
			if (!r.ReadU32(pid) || !r.ReadU8(sp) || !r.AtEnd()) return;
			auto it = peers.find(pid);
			if (it != peers.end() && it->second.actor) {
				it->second.actor->SetMoveSpeed(std::clamp<int>(sp, MIN_MOVE_SPEED, MAX_MOVE_SPEED));
			}
			break;
		}
		case Opcode::S2C_PLAYER_SPRITE: {
			uint32_t pid = 0; std::string sname; int16_t sidx = 0;
			if (!r.ReadU32(pid) || !r.ReadStr(sname, MAX_SPRITE_NAME_BYTES) || !r.ReadI16(sidx) || !r.AtEnd()) return;
			if (!sname.empty() && !IsSafeAssetName(sname)) return;
			auto it = peers.find(pid);
			if (it != peers.end() && it->second.actor) it->second.actor->SetSpriteGraphic(sname, sidx);
			break;
		}
		case Opcode::S2C_PLAYER_ACTOR_STATE: {
			uint32_t pid = 0; ActorVisualState vst;
			if (!r.ReadU32(pid) || !DecodeActorVisualState(r, vst) || !r.AtEnd()) return;
			auto it = peers.find(pid);
			if (it != peers.end() && it->second.actor) {
				if (it->second.step_queue.empty() && it->second.actor->IsStopping()) {
					it->second.actor->ApplyVisualState(vst);
				} else {
					StepCommand sc;
					sc.kind = StepCommand::Kind::VisualState;
					sc.visual_state = vst;
					PushStepCommand(it->second.step_queue, sc, MAX_BUFFERED_STEPS);
				}
			}
			break;
		}
		case Opcode::S2C_PLAYER_SYSTEM_GRAPHIC: {
			uint32_t pid = 0; std::string sysg;
			if (!r.ReadU32(pid) || !r.ReadStr(sysg, MAX_SYSTEM_NAME_BYTES) || !r.AtEnd()) return;
			if (!sysg.empty() && !IsSafeAssetName(sysg)) return;
			auto it = peers.find(pid);
			if (it != peers.end() && it->second.badge) it->second.badge->SetSystemGraphic(std::move(sysg));
			break;
		}
		case Opcode::S2C_CHAT: {
			MsgChatS2C m;
			if (!DecodeChatS2C(r, m)) return;
			if (m.type == static_cast<uint8_t>(ChatType::PLAYER_CHAT) && StartsWith(m.text, "* ")) {
				TriggerEmote(m.sender_id, m.text);
			}
			ChatOverlay().PushChatMessage(m, false);
			break;
		}
		case Opcode::S2C_CHAT_HISTORY: {
			ChunkHeader h;
			std::vector<MsgChatS2C> msgs;
			if (!DecodeChatHistoryChunk(r, h, msgs)) return;
			if (h.chunk_index == 0) chat_history_accum.clear();
			chat_history_accum.insert(chat_history_accum.end(), msgs.begin(), msgs.end());
			if (h.chunk_index + 1 >= h.chunk_total) {
				std::sort(chat_history_accum.begin(), chat_history_accum.end(),
					[](const MsgChatS2C& a, const MsgChatS2C& b) {
						if (a.timestamp != b.timestamp) return a.timestamp < b.timestamp;
						return a.msg_id < b.msg_id;
					});
				for (auto& m : chat_history_accum) ChatOverlay().PushChatMessage(m, true);
				chat_history_accum.clear();
			}
			break;
		}
		case Opcode::S2C_PARTY_UPDATE: {
			MsgPartyUpdate upd;
			if (!DecodePartyUpdate(r, upd)) return;
			local_party_info = std::move(upd);
			++party_state_rev;
			ChatOverlay().OnPartyUpdated(local_party_info.party_id);
			break;
		}
		case Opcode::S2C_REPORT_NOTICE: {
			MsgReportNotice rn;
			if (!DecodeReportNotice(r, rn)) return;
			room_reports.push_back(rn);
			if (room_reports.size() > 128) room_reports.erase(room_reports.begin());
			++room_reports_rev;
			ChatOverlay().PushInfo("[REPORT #" + std::to_string(rn.report_id) + "] " + rn.reporter_name
				+ " reported " + rn.target_name + ": " + rn.reason);
			break;
		}
		case Opcode::S2C_PLAYER_SE: {
			uint32_t pid = 0; std::string name; uint16_t volume = 0, tempo = 100;
			if (!r.ReadU32(pid) || !r.ReadStr(name, 512) || !r.ReadU16(volume) || !r.ReadU16(tempo) || !r.AtEnd()) return;
			if (Game_Battle::IsBattleRunning() || (Scene::instance && Scene::instance->type == Scene::Gameover)) return;
			if (!mp_config.play_peer_sounds.Get() || !active_policy.IsSoundAllowed(name)) return;
			auto it = peers.find(pid);
			if (it == peers.end() || !it->second.actor || !Main_Data::game_player || !Main_Data::game_system) return;
			int signed_dx = WrapMapDelta(it->second.actor->GetX() - Main_Data::game_player->GetX(), Game_Map::LoopHorizontal(), Game_Map::GetTilesX());
			int signed_dy = WrapMapDelta(it->second.actor->GetY() - Main_Data::game_player->GetY(), Game_Map::LoopVertical(), Game_Map::GetTilesY());
			float dist = std::hypot(static_cast<float>(signed_dx), static_cast<float>(signed_dy));
			constexpr float kHearingRadius = 8.5f;
			float falloff = std::max(0.0f, 1.0f - (dist / kHearingRadius));
			int attenuated_vol = static_cast<int>(std::lround(falloff * falloff * std::min<int>(volume, 100) * 0.8f));
			if (attenuated_vol <= 0) return;
			lcf::rpg::Sound se;
			se.name = std::move(name);
			se.volume = attenuated_vol;
			se.tempo = std::clamp<int>(tempo, 10, 400);
			se.balance = std::clamp<int>(50 + signed_dx * 6, 0, 100);
			Main_Data::game_system->SePlay(se);
			break;
		}
		case Opcode::S2C_PLAYER_FLASH: {
			uint32_t pid = 0; uint8_t mode = 0; FlashParams fp;
			if (!r.ReadU32(pid) || !r.ReadU8(mode) || !DecodeFlashParams(r, fp) || !r.AtEnd()) return;
			auto it = peers.find(pid);
			if (it == peers.end() || !it->second.actor) return;
			if (mode == static_cast<uint8_t>(FlashMode::REPEATING_START)) {
				it->second.actor->SetRepeatingFlash(fp.r, fp.g, fp.b, fp.power, fp.frames);
			} else if (mode == static_cast<uint8_t>(FlashMode::REPEATING_STOP)) {
				it->second.actor->ClearRepeatingFlash();
			} else {
				it->second.actor->ClearRepeatingFlash();
				it->second.actor->Flash(fp.r, fp.g, fp.b, fp.power, fp.frames);
			}
			break;
		}
		case Opcode::S2C_PLAYER_BATTLE_ANIM: {
			uint32_t pid = 0, anim_id = 0;
			if (!r.ReadU32(pid) || !r.ReadU32(anim_id) || !r.AtEnd()) return;
			if (!mp_config.render_peer_battle_anims.Get() || Game_Battle::IsBattleRunning()) return;
			if (!active_policy.IsBattleAnimAllowed(anim_id)) return;
			auto it = peers.find(pid);
			if (it == peers.end() || !it->second.actor) return;
			const auto* anim = lcf::ReaderUtil::GetElement(lcf::Data::animations, static_cast<int>(anim_id));
			if (!anim || !LocalDrawableListGuard::MapDrawableList()) {
				it->second.battle_animation.reset();
				return;
			}
			LocalDrawableListGuard guard;
			it->second.battle_animation = std::make_unique<RemoteBattleAnim>(*anim, *it->second.actor);
			break;
		}
		case Opcode::S2C_PLAYER_PICTURE_SHOW: {
			MsgPictureShow ps;
			if (!DecodePictureShow(r, ps, true)) return;
			if (IsSyncBlocked() || !mp_config.render_peer_pictures.Get()) return;
			if (mp_config.fixed_map_pics_only.Get() && !ps.fixed_to_map) return;
			if (!active_policy.IsPictureIdAllowed(ps.name, ps.pic_id)) return;
			ApplyRemotePictureShow(ps.player_id, ps);
			break;
		}
		case Opcode::S2C_PLAYER_PICTURE_MOVE: {
			MsgPictureMove pm;
			if (!DecodePictureMove(r, pm, true)) return;
			if (IsSyncBlocked() || !mp_config.render_peer_pictures.Get()) return;
			ApplyRemotePictureMove(pm.player_id, pm);
			break;
		}
		case Opcode::S2C_PLAYER_PICTURE_ERASE: {
			uint32_t pid = 0; uint16_t pic_id = 0;
			if (!r.ReadU32(pid) || !r.ReadU16(pic_id) || !r.AtEnd()) return;
			EraseRemotePicture(pid, pic_id);
			break;
		}
		case Opcode::S2C_CUSTOM_EVENT: {
			MsgCustomEvent ce;
			if (!DecodeCustomEventS2C(r, ce)) return;
			if (IsSyncBlocked() || !active_policy.GetPolicy().allow_custom_events) return;
			if (StartsWith(Utils::LowerCase(ce.channel), "sys:")) return; // reject network-spoofed sys:*
			IncomingCustomEvent in;
			in.sender_id = ce.sender_id;
			in.audience = static_cast<Audience>(ce.audience);
			in.room_id = ce.room_id;
			in.channel = std::move(ce.channel);
			in.payload = std::move(ce.payload);
			if (IsCmdChannel(in.channel)) HandleIncomingRemoteCommand(in);
			else custom_bus.PushIncoming(std::move(in));
			break;
		}
		case Opcode::S2C_ROOM_KV_UPDATE: {
			MsgRoomKVUpdate upd;
			if (!DecodeRoomKVUpdate(r, upd)) return;
			if (IsSyncBlocked()) return;
			custom_bus.ApplyRoomKVUpdate(upd);
			break;
		}
		default:
			break;
	}
}

} // namespace Multiplayer
