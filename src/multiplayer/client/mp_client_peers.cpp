#include "multiplayer/mp_client.h"
#include "battle_animation.h"
#include "game_battle.h"
#include "game_character.h"
#include "game_map.h"
#include "game_player.h"
#include "game_screen.h"
#include "game_system.h"
#include "game_vehicle.h"
#include "main_data.h"
#include "scene.h"
#include "scene_map.h"
#include "bitmap.h"
#include "color.h"
#include "font.h"
#include "sprite_character.h"
#include "spriteset_map.h"
#include "text.h"
#include <algorithm>
#include <cmath>

namespace {
class LocalEmoteBubble final : public Drawable {
public:
	LocalEmoteBubble() : Drawable(Priority_EventsFlying + 0x2800, Drawable::Flags::Default) {
		DrawableMgr::Register(this);
	}
	void Show(std::string_view text, int frames = 240) {
		action_text = Multiplayer::TruncateUtf8Codepoints(text, 36);
		remaining = action_text.empty() ? 0 : std::max(1, frames);
		dirty = true;
	}
	void Tick(int rox, int roy) {
		render_ox = rox;
		render_oy = roy;
		if (remaining > 0) --remaining;
		SetVisible(remaining > 0 && Main_Data::game_player != nullptr);
	}
	bool Active() const { return remaining > 0; }
	void Draw(Bitmap& dst) override {
		if (remaining <= 0 || !Main_Data::game_player || Main_Data::game_player->IsSpriteHidden()) return;
		if (dirty || !bmp) {
			dirty = false;
			auto font = Font::ChatFont();
			std::string disp = "* " + action_text;
			Rect rect = Text::GetSize(*font, disp);
			if (rect.width <= 0 || rect.height <= 0) { bmp.reset(); return; }
			bmp = Bitmap::Create(rect.width + 10, rect.height + 6, true);
			bmp->Clear();
			bmp->FillRect(bmp->GetRect(), Color(24, 28, 38, 215));
			bmp->FillRect(Rect(0, 0, bmp->GetWidth(), 1), Color(255, 226, 142, 160));
			Text::Draw(*bmp, 6, 4, *font, Color(0, 0, 0, 195), disp);
			Text::Draw(*bmp, 5, 3, *font, Color(255, 226, 142, 255), disp);
		}
		if (!bmp) return;
		float fade = (remaining < 30) ? (static_cast<float>(remaining) / 30.0f) : 1.0f;
		int alpha = std::clamp(static_cast<int>(std::lround(255.0f * fade)), 0, 255);
		if (alpha <= 0) return;
		int x = Main_Data::game_player->GetScreenX() + render_ox - bmp->GetWidth() / 2;
		int y = Main_Data::game_player->GetScreenY() + render_oy - 32 - bmp->GetHeight() - 1;
		dst.Blit(x, y, *bmp, bmp->GetRect(), Opacity(alpha));
	}
private:
	std::string action_text;
	int remaining = 0;
	int render_ox = 0;
	int render_oy = 0;
	bool dirty = true;
	BitmapRef bmp;
};
bool RectsOverlap(const Rect& a, const Rect& b) { return !b.IsEmpty() && !a.IsOutOfBounds(b); }

template <typename Fn>
void ForEachCurrentMapLoopOffset(bool include_center, Fn&& fn) {
	const int wx = std::max(Game_Map::GetTilesX(), 20) * TILE_SIZE;
	const int wy = std::max(Game_Map::GetTilesY(), 15) * TILE_SIZE;
	Multiplayer::ForEachMapLoopOffset(Game_Map::LoopHorizontal(), Game_Map::LoopVertical(), wx, wy, include_center, std::forward<Fn>(fn));
}

void GetMapRenderOffset(int& rox, int& roy) {
	rox = 0;
	roy = 0;
	if (auto scene_map = Scene::Find(Scene::Map)) {
		auto* smap = static_cast<Scene_Map*>(scene_map.get());
		if (smap->spriteset) {
			rox = smap->spriteset->GetRenderOx();
			roy = smap->spriteset->GetRenderOy();
		}
	}
}

void CreatePeerLoopClones(Multiplayer::RemotePlayerEntry& entry, int render_ox, int render_oy) {
	entry.clone_sprites.clear();
	ForEachCurrentMapLoopOffset(false, [&](int ox, int oy) {
		auto s = std::make_unique<Sprite_Character>(entry.actor.get(), ox, oy);
		s->SetRenderOx(render_ox);
		s->SetRenderOy(render_oy);
		entry.clone_sprites.push_back(std::move(s));
	});
}
} // namespace

namespace Multiplayer {

ClientManager::LocalActorState ClientManager::CaptureLocalActorState() const {
	LocalActorState st;
	if (!Main_Data::game_player) return st;
	auto* p = Main_Data::game_player.get();
	st.x = p->GetX();
	st.y = p->GetY();
	st.facing = std::clamp(p->GetFacing(), 0, 3);
	if (p->IsAboard() && p->GetVehicle()) st.facing = std::clamp(p->GetVehicle()->GetFacing(), 0, 3);
	st.speed = std::clamp(p->GetMoveSpeed(), static_cast<int>(MIN_MOVE_SPEED), static_cast<int>(MAX_MOVE_SPEED));
	st.jumping = p->IsJumping();
	st.system_graphic = Main_Data::game_system ? std::string(Main_Data::game_system->GetSystemName()) : std::string();

	auto& vs = st.visual_state;
	vs.transparency = static_cast<uint8_t>(std::clamp(p->GetTransparency(), 0, static_cast<int>(MAX_TRANSPARENCY)));

	Game_Vehicle* vh = (p->IsAboard() && p->GetVehicle()) ? p->GetVehicle() : nullptr;
	const Game_Character* src = vh ? static_cast<const Game_Character*>(vh) : p;
	st.sprite_name = ToString(src->GetSpriteName());
	st.sprite_index = static_cast<int16_t>(src->GetSpriteIndex()); // Intentionally unclamped
	vs.vehicle_type = vh ? static_cast<uint8_t>(std::clamp(static_cast<int>(vh->GetVehicleType()), 0, static_cast<int>(MAX_VEHICLE_TYPE))) : 0;
	vs.altitude = vh ? static_cast<uint8_t>(std::clamp(vh->GetAltitude(), 0, static_cast<int>(MAX_ALTITUDE))) : 0;
	vs.layer = static_cast<uint8_t>(std::clamp(src->GetLayer(), 0, static_cast<int>(MAX_LAYER)));
	vs.anim_type = static_cast<uint8_t>(std::clamp(static_cast<int>(src->GetAnimationType()), 0, static_cast<int>(MAX_ANIM_TYPE)));
	vs.move_frequency = static_cast<uint8_t>(std::clamp(src->GetMoveFrequency(), static_cast<int>(MIN_MOVE_FREQUENCY), static_cast<int>(MAX_MOVE_FREQUENCY)));
	if (src->IsSpriteHidden()) vs.flags |= ACTOR_FLAG_HIDDEN;
	if (src->IsAnimPaused()) vs.flags |= ACTOR_FLAG_ANIM_PAUSED;
	if (src->IsFacingLocked()) vs.flags |= ACTOR_FLAG_FACING_LOCKED;
	SanitizeActorVisualState(vs);
	return st;
}

void ClientManager::SyncLocalPlayerState() {
	if (IsSyncBlocked() || !Main_Data::game_player) return;
	if (!local_state_valid) {
		SnapshotLocalPlayerState();
		return;
	}

	LocalActorState cur = CaptureLocalActorState();

	const bool pos_changed = (cur.x != last_state.x || cur.y != last_state.y);
	const bool jump_started = (cur.jumping && !last_state.jumping);
	const bool any_changed = pos_changed || jump_started
		|| (cur.facing != last_state.facing)
		|| (cur.speed != last_state.speed)
		|| (cur.visual_state != last_state.visual_state)
		|| (cur.sprite_name != last_state.sprite_name || cur.sprite_index != last_state.sprite_index)
		|| (cur.system_graphic != last_state.system_graphic);
	if (!any_changed) {
		last_state.jumping = cur.jumping;
		return;
	}
	if (!CheckOutboundRate(state_tx_stamps, 28)) return;

	// Send ACTOR_STATE (including facing_locked) and FACING *before* MOVE/JUMP
	// so fixed-direction movement executes on peers with the correct lock state.
	if (cur.visual_state != last_state.visual_state) {
		SendPacket(Opcode::C2S_ACTOR_STATE, [&](BinaryWriter& w) { EncodeActorVisualState(w, cur.visual_state); }, true);
		last_state.visual_state = cur.visual_state;
	}
	if (cur.facing != last_state.facing) {
		SendPacket(Opcode::C2S_FACING, [&](BinaryWriter& w) { w.WriteU8(static_cast<uint8_t>(cur.facing)); }, true);
		last_state.facing = cur.facing;
	}
	if (cur.speed != last_state.speed) {
		SendPacket(Opcode::C2S_SPEED, [&](BinaryWriter& w) { w.WriteU8(static_cast<uint8_t>(cur.speed)); }, false);
		last_state.speed = cur.speed;
	}
	if (pos_changed || jump_started) {
		const int32_t wx = std::clamp<int32_t>(cur.x, MIN_MAP_COORD, MAX_MAP_COORD);
		const int32_t wy = std::clamp<int32_t>(cur.y, MIN_MAP_COORD, MAX_MAP_COORD);
		if (cur.jumping) {
			SendPacket(Opcode::C2S_JUMP, [&](BinaryWriter& w) { w.WriteI32(wx); w.WriteI32(wy); }, true);
		} else {
			int dx = std::abs(WrapMapDelta(cur.x - last_state.x, Game_Map::LoopHorizontal(), Game_Map::GetTilesX()));
			int dy = std::abs(WrapMapDelta(cur.y - last_state.y, Game_Map::LoopVertical(), Game_Map::GetTilesY()));
			// Only mark multi-tile jumps as teleports so fast 1-tile walks animate smoothly.
			uint8_t flags = (dx > 1 || dy > 1) ? 1 : 0;
			SendPacket(Opcode::C2S_MOVE, [&](BinaryWriter& w) { w.WriteI32(wx); w.WriteI32(wy); w.WriteU8(flags); }, flags == 1);
		}
		last_state.x = cur.x;
		last_state.y = cur.y;
	}
	last_state.jumping = cur.jumping;
	if (cur.sprite_name != last_state.sprite_name || cur.sprite_index != last_state.sprite_index) {
		if (cur.sprite_name.size() <= MAX_SPRITE_NAME_BYTES && (cur.sprite_name.empty() || IsSafeAssetName(cur.sprite_name))) {
			const int16_t safe_idx = std::clamp<int16_t>(cur.sprite_index, MIN_SPRITE_INDEX, MAX_SPRITE_INDEX);
			SendChecked(Opcode::C2S_SPRITE, [&](BinaryWriter& w) { return w.WriteStr(cur.sprite_name) && (w.WriteI16(safe_idx), true); }, true);
		}
		last_state.sprite_name = cur.sprite_name;
		last_state.sprite_index = cur.sprite_index;
	}
	if (cur.system_graphic != last_state.system_graphic) {
		if (cur.system_graphic.size() <= MAX_SYSTEM_NAME_BYTES && (cur.system_graphic.empty() || IsSafeAssetName(cur.system_graphic))) {
			SendChecked(Opcode::C2S_SYSTEM_GRAPHIC, [&](BinaryWriter& w) { return w.WriteStr(cur.system_graphic); }, true);
		}
		last_state.system_graphic = cur.system_graphic;
	}
}

void ClientManager::SyncRemoteAirshipShadows(RemotePlayerEntry& entry, int rox, int roy) {
	if (!entry.actor) return;
	const bool need_shadow = (entry.actor->GetVehicleType() == 3 && entry.actor->GetAltitude() > 0);
	if (!need_shadow || !LocalDrawableListGuard::MapDrawableList()) {
		if (!entry.airship_shadows.empty()) {
			LocalDrawableListGuard guard;
			entry.airship_shadows.clear();
		}
		return;
	}
	if (entry.airship_shadows.empty()) {
		LocalDrawableListGuard guard;
		ForEachCurrentMapLoopOffset(true, [&](int ox, int oy) {
			entry.airship_shadows.push_back(std::make_unique<RemoteAirshipShadow>(entry.actor.get(), ox, oy));
		});
	}
	for (auto& sh : entry.airship_shadows) {
		sh->SetRenderOx(rox);
		sh->SetRenderOy(roy);
		sh->Update();
	}
}

void ClientManager::TriggerEmote(uint32_t player_id, std::string_view text) {
	std::string_view action = text;
	if (StartsWith(action, "* ")) action.remove_prefix(2);
	action = Utils::TrimWhitespace(action);
	if (action.empty()) return;
	if (player_id == local_player_id) {
		if (!LocalDrawableListGuard::MapDrawableList()) return;
		if (!local_emote_drawable) {
			LocalDrawableListGuard guard;
			local_emote_drawable = std::make_unique<LocalEmoteBubble>();
		}
		static_cast<LocalEmoteBubble*>(local_emote_drawable.get())->Show(action, 240);
		return;
	}
	auto it = peers.find(player_id);
	if (it != peers.end() && it->second.badge) {
		it->second.badge->SetActionText(std::string(action), 240);
	}
}

void ClientManager::UpdateLocalEmote(int rox, int roy) {
	if (!local_emote_drawable) return;
	auto* bubble = static_cast<LocalEmoteBubble*>(local_emote_drawable.get());
	bubble->Tick(rox, roy);
	if (!bubble->Active()) {
		LocalDrawableListGuard guard;
		local_emote_drawable.reset();
	}
}

void ClientManager::SpawnOrSyncPeer(const MsgPlayerJoin& pj, bool fade_in) {
	auto scene_map = Scene::Find(Scene::Map);
	if (!scene_map) return;
	int tw = Game_Map::GetTilesX();
	int th = Game_Map::GetTilesY();

	// Remove any lingering fade-out ghost for this player ID so both aren't drawn at once.
	for (auto fit = fading_peers.begin(); fit != fading_peers.end();) {
		if (fit->player_id == pj.player_id) {
			fit->DetachDrawables();
			fit = fading_peers.erase(fit);
		} else {
			++fit;
		}
	}

	auto [it, is_new] = peers.try_emplace(pj.player_id);
	RemotePlayerEntry& entry = it->second;
	if (is_new) {
		entry.player_id = pj.player_id;
		entry.actor = std::make_unique<RemoteActor>(pj.player_id);
	} else {
		entry.step_queue.clear();
	}
	entry.name = pj.name;
	if (tw > 0 && th > 0) {
		entry.actor->SetX(std::clamp<int>(pj.pos_x, 0, tw - 1));
		entry.actor->SetY(std::clamp<int>(pj.pos_y, 0, th - 1));
	}
	int dir = std::min<int>(pj.facing, 3);
	entry.actor->SetDirection(dir);
	entry.actor->SetFacing(dir);
	entry.actor->SetMoveSpeed(std::clamp<int>(pj.speed, MIN_MOVE_SPEED, MAX_MOVE_SPEED));
	entry.actor->ApplyVisualState(pj.visual_state);
	entry.actor->SetSpriteGraphic(pj.sprite_name, pj.sprite_index);
	if (pj.has_repeating_flash) {
		entry.actor->SetRepeatingFlash(
			pj.repeating_flash.r, pj.repeating_flash.g, pj.repeating_flash.b,
			pj.repeating_flash.power, pj.repeating_flash.frames);
	} else {
		entry.actor->ClearRepeatingFlash();
	}
	if (is_new) {
		entry.actor->SetSpawnedVisible(true);
		entry.actor->SetFadeAlpha(fade_in ? 0.0f : 1.0f);
		entry.fading_in = fade_in;
		LocalDrawableListGuard guard;
		entry.sprite = std::make_unique<Sprite_Character>(entry.actor.get());
		int rox = 0, roy = 0;
		GetMapRenderOffset(rox, roy);
		entry.sprite->SetRenderOx(rox);
		entry.sprite->SetRenderOy(roy);
		CreatePeerLoopClones(entry, rox, roy);
		if (Main_Data::game_screen) {
			Tone tone = Main_Data::game_screen->GetTone();
			entry.sprite->SetTone(tone);
			for (auto& cs : entry.clone_sprites) cs->SetTone(tone);
		}
		entry.badge = std::make_unique<OverheadBadge>(pj.name, entry.actor.get(), entry.sprite.get());
		entry.badge->SetBadgeAppearance(static_cast<BadgeFont>(mp_config.badge_font.Get()), mp_config.badge_max_length.Get());
		entry.badge->SetSystemGraphic(pj.system_graphic);
		SyncRemoteAirshipShadows(entry, rox, roy);

		IncomingCustomEvent join_ev;
		join_ev.sender_id = pj.player_id;
		join_ev.audience = Audience::ROOM;
		join_ev.room_id = room_id;
		join_ev.channel = "sys:peer_join";
		custom_bus.PushIncoming(std::move(join_ev));
	} else if (entry.badge) {
		entry.badge->SetLabel(pj.name);
		entry.badge->SetSystemGraphic(pj.system_graphic);
	}
}

void ClientManager::BeginPeerFadeOut(uint32_t player_id) {
	EraseRemotePicturesForPlayer(player_id);

	auto it = peers.find(player_id);
	if (it == peers.end()) return;

	IncomingCustomEvent leave_ev;
	leave_ev.sender_id = player_id;
	leave_ev.audience = Audience::ROOM;
	leave_ev.room_id = room_id;
	leave_ev.channel = "sys:peer_leave";
	custom_bus.PushIncoming(std::move(leave_ev));

	{
		LocalDrawableListGuard guard;
		it->second.badge.reset();
		it->second.battle_animation.reset();
	}
	it->second.fading_in = false;
	if (it->second.actor) it->second.actor->ClearRepeatingFlash();
	fading_peers.push_back(std::move(it->second));
	peers.erase(it);
}

void ClientManager::AdvancePeerMovement(RemotePlayerEntry& entry) {
	if (!entry.actor) return;
	int tw = Game_Map::GetTilesX();
	int th = Game_Map::GetTilesY();
	if (tw <= 0 || th <= 0) return;

	while (!entry.step_queue.empty()) {
		const StepCommand front = entry.step_queue.front();
		if (front.kind == StepCommand::Kind::Teleport || (!entry.actor->IsSpawnedVisible() && (front.kind == StepCommand::Kind::Step || front.kind == StepCommand::Kind::Jump))) {
			int tx = Game_Map::LoopHorizontal() ? Game_Map::RoundX(front.x) : std::clamp<int>(front.x, 0, tw - 1);
			int ty = Game_Map::LoopVertical() ? Game_Map::RoundY(front.y) : std::clamp<int>(front.y, 0, th - 1);
			entry.step_queue.pop_front();
			entry.actor->SetJumping(false);
			entry.actor->SetX(tx);
			entry.actor->SetY(ty);
			entry.actor->SetRemainingStep(0);
			continue;
		}
		if (!entry.actor->IsStopping()) break;
		if (front.kind == StepCommand::Kind::Facing) {
			entry.step_queue.pop_front();
			int dir = std::min<int>(front.facing, 3);
			if (!entry.actor->IsFacingLocked()) entry.actor->SetDirection(dir);
			entry.actor->SetFacing(dir);
			continue;
		}
		if (front.kind == StepCommand::Kind::VisualState) {
			entry.step_queue.pop_front();
			entry.actor->ApplyVisualState(front.visual_state);
			continue;
		}
		int tx = Game_Map::LoopHorizontal() ? Game_Map::RoundX(front.x) : std::clamp<int>(front.x, 0, tw - 1);
		int ty = Game_Map::LoopVertical() ? Game_Map::RoundY(front.y) : std::clamp<int>(front.y, 0, th - 1);
		int dx = WrapMapDelta(tx - entry.actor->GetX(), Game_Map::LoopHorizontal(), tw);
		int dy = WrapMapDelta(ty - entry.actor->GetY(), Game_Map::LoopVertical(), th);
		if (front.kind == StepCommand::Kind::Jump) {
			entry.step_queue.pop_front();
			// Pass unwrapped delta target so Game_Character::Jump takes the shortest path across looping seams.
			const int jtx = entry.actor->GetX() + dx;
			const int jty = entry.actor->GetY() + dy;
			if (entry.actor->Jump(jtx, jty)) {
				entry.actor->SetMaxStopCountForStep();
			} else {
				entry.actor->SetJumping(false);
				entry.actor->SetX(tx);
				entry.actor->SetY(ty);
				entry.actor->SetRemainingStep(0);
			}
			break;
		}
		if (dx == 0 && dy == 0) {
			entry.step_queue.pop_front();
			continue;
		}
		if (std::abs(dx) > 6 || std::abs(dy) > 6) {
			entry.step_queue.pop_front();
			entry.actor->SetX(tx);
			entry.actor->SetY(ty);
			entry.actor->SetRemainingStep(0);
			continue;
		}
		int sx = (dx > 0) ? 1 : (dx < 0 ? -1 : 0);
		int sy = (dy > 0) ? 1 : (dy < 0 ? -1 : 0);
		static constexpr int dir_table[3][3] = {
			{Game_Character::UpLeft,   Game_Character::Up,   Game_Character::UpRight},
			{Game_Character::Left,     -1,                   Game_Character::Right},
			{Game_Character::DownLeft, Game_Character::Down, Game_Character::DownRight},
		};
		int dir = dir_table[sy + 1][sx + 1];
		if (dir >= 0 && !entry.actor->Move(dir)) {
			// Remote collision already succeeded on sender; advance 1 tile instead of stalling.
			const int nx = Game_Map::LoopHorizontal() ? Game_Map::RoundX(entry.actor->GetX() + sx) : std::clamp<int>(entry.actor->GetX() + sx, 0, tw - 1);
			const int ny = Game_Map::LoopVertical() ? Game_Map::RoundY(entry.actor->GetY() + sy) : std::clamp<int>(entry.actor->GetY() + sy, 0, th - 1);
			entry.actor->SetX(nx);
			entry.actor->SetY(ny);
			entry.actor->SetRemainingStep(0);
		}
		if (std::abs(dx) <= 1 && std::abs(dy) <= 1) entry.step_queue.pop_front();
		break;
	}

	if (entry.fading_in) {
		entry.actor->SetSpawnedVisible(true);
		entry.actor->StepFade(1.0f / 30.0f);
		if (entry.actor->GetFadeAlpha() >= 1.0f) entry.fading_in = false;
	}
}

void ClientManager::UpdateBadgeOcclusion() {
	if (++occlusion_tick < BADGE_OCCLUSION_TICK_STRIDE) return;
	occlusion_tick = 0;

	int rox = 0, roy = 0;
	GetMapRenderOffset(rox, roy);

	constexpr int kCell = 48;
	auto cell_key = [](int cx, int cy) -> int64_t {
		return (static_cast<int64_t>(cx) << 32) ^ static_cast<uint32_t>(cy);
	};
	std::unordered_map<int64_t, std::vector<std::pair<uint32_t, Rect>>> grid;
	grid.reserve(peers.size() * ((Game_Map::LoopHorizontal() || Game_Map::LoopVertical()) ? 2 : 1));
	auto insert_box = [&](uint32_t owner_id, const Rect& base) {
		ForEachCurrentMapLoopOffset(true, [&](int ox, int oy) {
			Rect b{base.x + ox, base.y + oy, base.width, base.height};
			grid[cell_key(FloorDiv(b.x, kCell), FloorDiv(b.y, kCell))].push_back({owner_id, b});
		});
	};

	if (Main_Data::game_player && !Main_Data::game_player->IsSpriteHidden() && Main_Data::game_player->GetTransparency() < 7) {
		insert_box(0, {Main_Data::game_player->GetScreenX() + rox - 12, Main_Data::game_player->GetScreenY() + roy - 32, 24, 32});
	}
	for (const auto& okv : peers) {
		if (!okv.second.actor || okv.second.actor->IsSpriteHidden()
			|| okv.second.actor->GetTransparency() == 7 || okv.second.actor->GetFadeAlpha() <= 0.01f) continue;
		Rect box{okv.second.actor->GetScreenX() + rox - 12, okv.second.actor->GetScreenY() + roy - 32, 24, 32};
		insert_box(okv.first, box);
	}

	for (auto& kv : peers) {
		auto& p = kv.second;
		if (!p.badge) continue;
		Rect badge_rect = p.badge->GetScreenBounds();
		if (badge_rect.width <= 0 || badge_rect.height <= 0) {
			p.badge->SetOccluded(false);
			continue;
		}
		bool occluded = false;
		const int gx0 = FloorDiv(badge_rect.x - 24, kCell);
		const int gx1 = FloorDiv(badge_rect.x + badge_rect.width, kCell);
		const int gy0 = FloorDiv(badge_rect.y - 32, kCell);
		const int gy1 = FloorDiv(badge_rect.y + badge_rect.height, kCell);
		for (int gy = gy0; gy <= gy1 && !occluded; ++gy) {
			for (int gx = gx0; gx <= gx1 && !occluded; ++gx) {
				auto git = grid.find(cell_key(gx, gy));
				if (git == grid.end()) continue;
				for (const auto& [oid, obox] : git->second) {
					if (oid != kv.first && RectsOverlap(badge_rect, obox)) {
						occluded = true;
						break;
					}
				}
			}
		}
		p.badge->SetOccluded(occluded);
	}
}

void ClientManager::OnMapTick() {
	SyncLocalPlayerState();

	FlashParams fp;
	if (auto mode = flash_coalescer.FlushTick(fp)) {
		if (!IsSyncBlocked()) {
			bool reliable = (*mode == FlashMode::REPEATING_STOP);
			SendPacket(Opcode::C2S_FLASH, [&](BinaryWriter& w) {
				w.WriteU8(static_cast<uint8_t>(*mode));
				EncodeFlashParams(w, fp);
			}, reliable);
		}
	}

	int rox = 0, roy = 0;
	GetMapRenderOffset(rox, roy);

	Tone tone = Main_Data::game_screen ? Main_Data::game_screen->GetTone() : Tone();
	auto sync_peer_sprites = [&](RemotePlayerEntry& p) {
		if (p.sprite) { p.sprite->SetRenderOx(rox); p.sprite->SetRenderOy(roy); p.sprite->Update(); p.sprite->SetTone(tone); }
		for (auto& cs : p.clone_sprites) { cs->SetRenderOx(rox); cs->SetRenderOy(roy); cs->Update(); cs->SetTone(tone); }
		SyncRemoteAirshipShadows(p, rox, roy);
	};
	for (auto& kv : peers) {
		auto& p = kv.second;
		AdvancePeerMovement(p);
		if (p.actor) { p.actor->TickRepeatingFlash(); p.actor->SetProcessed(false); p.actor->Update(); }
		sync_peer_sprites(p);
		if (p.badge && p.actor) p.badge->TickEffects(p.actor->GetScreenZ(0, 0));
		if (p.battle_animation) {
			p.battle_animation->Update();
			if (p.battle_animation->IsDone()) {
				LocalDrawableListGuard guard;
				p.battle_animation.reset();
			}
		}
	}

	UpdateLocalEmote(rox, roy);
	UpdateRemotePictures(rox, roy);
	UpdateBadgeOcclusion();

	for (auto it = fading_peers.begin(); it != fading_peers.end();) {
		if (!it->actor || it->actor->GetFadeAlpha() <= 0.03f) {
			it->DetachDrawables();
			it = fading_peers.erase(it);
			continue;
		}
		it->actor->StepFade(-1.0f / 30.0f);
		it->actor->SetProcessed(false);
		it->actor->Update();
		sync_peer_sprites(*it);
		++it;
	}
}

void ClientManager::OnSoundEffectPlayed(const lcf::rpg::Sound& se) {
	if (IsSyncBlocked() || Game_Battle::IsBattleRunning()) return;
	if (!Scene::instance || Scene::instance->type != Scene::Map) return;
	if (Main_Data::game_player && Main_Data::game_player->IsMenuCalling()) return;
	if (se.name.empty() || se.name == "(OFF)" || se.volume <= 0) return;
	std::string norm = NormalizeSoundName(se.name);
	if (norm.size() > 512 || !active_policy.IsSoundAllowed(norm)) return;
	if (!CheckOutboundRate(se_tx_stamps, std::max<uint16_t>(1, active_policy.GetPolicy().se_rate_per_sec))) return;
	SendChecked(Opcode::C2S_PLAY_SE, [&](BinaryWriter& w) {
		if (!w.WriteStr(norm)) return false;
		w.WriteU16(static_cast<uint16_t>(std::clamp<int>(se.volume, 0, 100)));
		w.WriteU16(static_cast<uint16_t>(std::clamp<int>(se.tempo, 10, 400)));
		return true;
	}, false);
}

void ClientManager::OnLocalFlash(int r, int g, int b, int power, int frames) {
	if (IsSyncBlocked() || Game_Battle::IsBattleRunning()) return;
	FlashParams fp{r, g, b, power, static_cast<uint16_t>(std::clamp(frames, 0, static_cast<int>(MAX_FLASH_FRAMES)))};
	ClampFlashParams(fp);
	flash_coalescer.QueueLocalFlash(fp);
}

void ClientManager::OnScreenFlash(int r, int g, int b, int power, int frames) {
	if (Game_Battle::IsBattleRunning()) return;
	for (auto& kv : peers) {
		if (kv.second.actor) kv.second.actor->Flash(r, g, b, power, frames);
	}
}

bool ClientManager::IsBattleAnimRelayed(int anim_id) const {
	return !IsSyncBlocked() && anim_id > 0 && active_policy.IsBattleAnimAllowed(static_cast<uint32_t>(anim_id));
}

void ClientManager::OnBattleAnimPlayed(int anim_id) {
	if (Game_Battle::IsBattleRunning() || !IsBattleAnimRelayed(anim_id)) return;
	SendPacket(Opcode::C2S_BATTLE_ANIM, [&](BinaryWriter& w) { w.WriteU32(static_cast<uint32_t>(anim_id)); }, false);
}

} // namespace Multiplayer
