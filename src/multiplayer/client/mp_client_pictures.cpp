#include "multiplayer/mp_client.h"
#include "cache.h"
#include "bitmap.h"
#include "game_battle.h"
#include "game_map.h"
#include "game_player.h"
#include "game_screen.h"
#include "main_data.h"
#include "options.h"
#include "player.h"
#include "scene.h"
#include "scene_map.h"
#include "spriteset_map.h"
#include "sprite.h"
#include "sprite_picture.h"
#include <lcf/rpg/savepicture.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace Multiplayer {

namespace {
// Match YNO's modify_args formula: map scroll (1/16 px) minus camera pan (1/32 px -> /2 in 1/16 px units).
int32_t EffectiveCamX16() {
	int32_t mx = Game_Map::GetPositionX();
	if (Main_Data::game_player) mx -= Main_Data::game_player->GetPanX() / 2;
	return mx;
}

int32_t EffectiveCamY16() {
	int32_t my = Game_Map::GetPositionY();
	if (Main_Data::game_player) my -= Main_Data::game_player->GetPanY() / 2;
	return my;
}

int32_t SubpixelToPixelsFloor(int32_t v16) {
	return static_cast<int32_t>(std::floor(static_cast<double>(v16) / TILE_SIZE));
}

void GetCurrentMapRenderOffset(int& rox, int& roy) {
	rox = 0;
	roy = 0;
	if (auto smap = Scene::Find(Scene::Map)) {
		auto* scene_map = static_cast<Scene_Map*>(smap.get());
		if (scene_map->spriteset) {
			rox = scene_map->spriteset->GetRenderOx();
			roy = scene_map->spriteset->GetRenderOy();
		}
	}
}

uint8_t PackPictureFlags(const lcf::rpg::SavePicture::Flags& flags) {
	uint8_t out = 0;
	for (size_t i = 0; i < flags.flags.size() && i < 8; ++i) {
		if (flags.flags[i]) out |= static_cast<uint8_t>(1u << i);
	}
	return out;
}

int32_t WrapRotationMilli(double rotation, uint8_t effect_mode) {
	const double period = (effect_mode == lcf::rpg::SavePicture::Effect_maniac_fixed_angle) ? 360.0 : 256.0;
	double wrapped = std::fmod(rotation, period);
	if (wrapped < 0.0) wrapped += period;
	return static_cast<int32_t>(std::lround(wrapped * 1000.0));
}

int32_t WrapWaver(int32_t waver) {
	int32_t w = waver % 256;
	return w < 0 ? (w + 256) : w;
}
} // namespace

void RemotePicture::Detach() {
	req_id.reset();
	LocalDrawableListGuard guard;
	sprite.reset();
}

void RemotePicture::ApplyOrigin(bool is_move) {
	if (!sprite || !sprite->GetBitmap()) return;
	const auto& bmp = sprite->GetBitmap();
	const int fw = bmp->GetWidth() / std::max<uint16_t>(1, spritesheet_cols);
	const int fh = bmp->GetHeight() / std::max<uint16_t>(1, spritesheet_rows);
	if (is_move) {
		if (pending_move_origin != 0) {
			Game_Pictures::ApplyOriginOffset(fin[VS_X], fin[VS_Y], fw, fh, pending_move_origin);
			pending_move_origin = 0;
		}
		return;
	}
	if (pending_show_origin != 0) {
		Game_Pictures::ApplyOriginOffset(cur[VS_X], cur[VS_Y], fw, fh, pending_show_origin);
		if (!has_pending_move) {
			fin[VS_X] = cur[VS_X];
			fin[VS_Y] = cur[VS_Y];
		}
		pending_show_origin = 0;
	}
	if (has_pending_move && pending_move_origin != 0) {
		Game_Pictures::ApplyOriginOffset(fin[VS_X], fin[VS_Y], fw, fh, pending_move_origin);
		pending_move_origin = 0;
	}
}

void RemotePicture::Update(int render_ox, int render_oy, bool advance_state) {
	// Advance even while async bitmap loads so rotation, wave phase, move
	// duration, and spritesheet frames match Game_Pictures::Picture::Update.
	if (advance_state) {
		if (time_left > 0) {
			--time_left;
		}
		const double dt = static_cast<double>(time_left + 1);
		auto interpolate = [dt](double current, double finish) {
			return (finish - current) / dt + current;
		};

		if (time_left <= 0) {
			for (size_t i = 0; i < VS_FX; ++i) {
				cur[i] = fin[i];
			}
			has_pending_move = false;
		} else {
			for (size_t i = 0; i < VS_FX; ++i) {
				cur[i] = interpolate(cur[i], fin[i]);
			}
		}

		// When a move picture disables rotation, continue rotating until one
		// full revolution completes (matches RPG_RT / EasyRPG Player quirk).
		if (effect_mode == lcf::rpg::SavePicture::Effect_none && cur[VS_FX] > 0.0) {
			const int pwr = static_cast<int>(cur[VS_FX]);
			if (pwr > 0) {
				const int et = 256 / pwr;
				if (et < time_left || rotation > 0.0) {
					rotation = std::fmod(rotation, 256.0);
					rotation += cur[VS_FX];
					if (et >= time_left && rotation >= 256.0) {
						rotation = 0.0;
					}
				}
			}
		}

		if (effect_mode != lcf::rpg::SavePicture::Effect_none) {
			cur[VS_FX] = interpolate(cur[VS_FX], fin[VS_FX]);
		}

		if (effect_mode == lcf::rpg::SavePicture::Effect_rotation) {
			rotation += cur[VS_FX];
		} else if (effect_mode == lcf::rpg::SavePicture::Effect_wave) {
			waver += 8;
		} else if (effect_mode == lcf::rpg::SavePicture::Effect_maniac_fixed_angle) {
			rotation = cur[VS_FX];
		}

		const uint32_t total_frames = static_cast<uint32_t>(spritesheet_cols) * static_cast<uint32_t>(spritesheet_rows);
		if (total_frames > 1 && !play_once_finished) {
			++anim_frames;
			if (spritesheet_speed > 0 && anim_frames > spritesheet_speed) {
				anim_frames = 1;
				++spritesheet_frame;
				if (spritesheet_frame >= total_frames) {
					spritesheet_frame = 0;
					if (spritesheet_play_once != 0) play_once_finished = true;
				}
			}
		}
	}

	if (!sprite || !sprite->GetBitmap()) return;

	const uint32_t total_frames = static_cast<uint32_t>(spritesheet_cols) * static_cast<uint32_t>(spritesheet_rows);
	if (total_frames > 1 && last_spritesheet_frame != static_cast<int>(spritesheet_frame)) {
		last_spritesheet_frame = static_cast<int>(spritesheet_frame);
		sprite->SetSrcRect(Sprite_Picture::CalcSpritesheetRect(
			sprite->GetBitmap()->GetWidth(), sprite->GetBitmap()->GetHeight(),
			spritesheet_cols, spritesheet_rows, spritesheet_frame));
	}

	if (play_once_finished) {
		sprite->SetVisible(false);
		return;
	}

	int draw_x = static_cast<int>(std::lround(cur[VS_X]));
	int draw_y = static_cast<int>(std::lround(cur[VS_Y]));
	if (fixed_to_map) {
		int dx = WrapMapDelta(anchor_map_x - EffectiveCamX16(), Game_Map::LoopHorizontal(), Game_Map::GetTilesX() * SCREEN_TILE_SIZE);
		int dy = WrapMapDelta(anchor_map_y - EffectiveCamY16(), Game_Map::LoopVertical(), Game_Map::GetTilesY() * SCREEN_TILE_SIZE);
		draw_x += SubpixelToPixelsFloor(dx);
		draw_y += SubpixelToPixelsFloor(dy);
		if (!Player::game_config.fake_resolution.Get()) {
			draw_x += render_ox;
			draw_y += render_oy;
		}
	}

	const int top_t = static_cast<int>(std::lround(cur[VS_TOP_T]));
	const int bot_t = Sprite_Picture::HasBottomTransFeature()
		? static_cast<int>(std::lround(cur[VS_BOT_T]))
		: top_t;
	const double zoom_x = cur[VS_MAG] / 100.0;
	const double zoom_y = Player::IsPatchManiac() ? (cur[VS_MAG_H] / 100.0) : zoom_x;

	Sprite_Picture::VisualState vs;
	vs.x = draw_x;
	vs.y = draw_y;
	vs.zoom_x = zoom_x;
	vs.zoom_y = zoom_y;
	vs.top_trans = top_t;
	vs.bottom_trans = bot_t;
	vs.red = static_cast<int>(cur[VS_R]);
	vs.green = static_cast<int>(cur[VS_G]);
	vs.blue = static_cast<int>(cur[VS_B]);
	vs.saturation = static_cast<int>(cur[VS_S]);
	vs.effect_mode = effect_mode;
	vs.rotation = rotation;
	vs.waver = waver;
	vs.waver_depth = static_cast<int>(cur[VS_FX]) * 2;
	vs.flip_x = (flip_flags & 1) != 0;
	vs.flip_y = (flip_flags & 2) != 0;
	vs.blend_mode = blend_mode;
	vs.affected_by_tint = (pic_flags & 16) != 0;
	vs.affected_by_flash = (pic_flags & 32) != 0;
	vs.affected_by_shake = (pic_flags & 64) != 0;
	vs.fixed_to_map = fixed_to_map;
	sprite->SetVisible(Sprite_Picture::ApplyVisualState(*sprite, vs));
}

PicTransform ClientManager::CapturePicTransform(const Game_Pictures::Params& params) const {
	PicTransform t;
	t.position_x = params.position_x;
	t.position_y = params.position_y;
	t.map_x = EffectiveCamX16();
	t.map_y = EffectiveCamY16();
	t.magnify = params.magnify_width;
	t.magnify_height = Player::IsPatchManiac() ? params.magnify_height : params.magnify_width;
	t.top_trans = params.top_trans;
	t.bottom_trans = Sprite_Picture::HasBottomTransFeature() ? params.bottom_trans : params.top_trans;
	t.red = params.red;
	t.green = params.green;
	t.blue = params.blue;
	t.saturation = params.saturation;
	t.effect_mode = static_cast<uint8_t>(std::clamp(params.effect_mode, 0, static_cast<int>(MAX_PIC_EFFECT_MODE)));
	t.effect_power = params.effect_power;
	t.flip_flags = (params.flip_x ? 1u : 0u) | (params.flip_y ? 2u : 0u);
	t.blend_mode = static_cast<uint8_t>(std::clamp(params.blend_mode, 0, static_cast<int>(MAX_PIC_BLEND_MODE)));
	t.origin = static_cast<uint8_t>(std::clamp(params.origin, 0, static_cast<int>(MAX_ORIGIN)));
	ClampPicTransform(t);
	return t;
}

void ClientManager::PruneExpiredPlayOncePics() {
	if (play_once_expires.empty()) return;
	const auto now = std::chrono::steady_clock::now();
	for (auto it = play_once_expires.begin(); it != play_once_expires.end();) {
		if (now >= it->second) {
			active_play_once_pics.erase(it->first);
			it = play_once_expires.erase(it);
		} else {
			++it;
		}
	}
}

size_t ClientManager::CountTrackedPictures() const {
	size_t total = synced_pics.size();
	for (int id : active_play_once_pics) {
		if (synced_pics.find(id) == synced_pics.end()) ++total;
	}
	return total;
}

void ClientManager::OnPictureShow(int pic_id, const Game_Pictures::ShowParams& params) {
	if (Game_Battle::IsBattleRunning() || pic_id < 1 || pic_id > static_cast<int>(MAX_PIC_ID)) return;
	Game_Pictures::Picture* pic = Main_Data::game_pictures ? Main_Data::game_pictures->GetPicturePtr(pic_id) : nullptr;
	if (pic && !pic->IsOnMap()) return;

	const std::string& eff_name = pic ? pic->data.name : params.name;
	const bool is_play_once = pic ? (pic->data.spritesheet_play_once != 0) : params.spritesheet_play_once;
	const bool fixed_to_map = pic ? (pic->data.fixed_to_map != 0) : params.fixed_to_map;

	// Record locally before S2C_WELCOME so auto_join resends active pictures on S2C_ROOM_READY.
	if (!connected_on_main_thread) {
		if (!is_play_once) {
			synced_pics.insert(pic_id);
			synced_pic_anchors[pic_id] = {EffectiveCamX16(), EffectiveCamY16(), fixed_to_map};
		}
		return;
	}

	const auto& rp = active_policy.GetPolicy();
	const bool allowed = rp.max_pictures_per_player > 0
		&& eff_name.size() <= MAX_PIC_NAME_BYTES
		&& active_policy.IsPictureIdAllowed(eff_name, static_cast<uint16_t>(pic_id));
	if (!allowed) {
		const bool had_p = synced_pics.erase(pic_id) > 0;
		const bool had_o = active_play_once_pics.erase(pic_id) > 0;
		play_once_expires.erase(pic_id);
		dirty_pics.erase(pic_id);
		synced_pic_anchors.erase(pic_id);
		if ((had_p || had_o) && !IsSyncBlocked()) {
			SendPacket(Opcode::C2S_PICTURE_ERASE, [&](BinaryWriter& w) { w.WriteU16(static_cast<uint16_t>(pic_id)); }, true);
		}
		return;
	}

	PruneExpiredPlayOncePics();
	const int raw_cols = pic ? std::max<int>(1, pic->data.spritesheet_cols) : std::max<int>(1, params.spritesheet_cols);
	const int raw_rows = pic ? std::max<int>(1, pic->data.spritesheet_rows) : std::max<int>(1, params.spritesheet_rows);
	if (raw_cols > static_cast<int>(MAX_SPRITESHEET_DIM) || raw_rows > static_cast<int>(MAX_SPRITESHEET_DIM)) {
		return;
	}
	const bool already_tracked = (synced_pics.count(pic_id) > 0 || active_play_once_pics.count(pic_id) > 0);
	if (!already_tracked && CountTrackedPictures() >= rp.max_pictures_per_player) {
		return;
	}
	if (is_play_once) {
		synced_pics.erase(pic_id);
		active_play_once_pics.insert(pic_id);
		play_once_expires[pic_id] = std::chrono::steady_clock::now() + std::chrono::seconds(30);
	} else {
		active_play_once_pics.erase(pic_id);
		play_once_expires.erase(pic_id);
		synced_pics.insert(pic_id);
	}

	const int32_t cur_mx = EffectiveCamX16();
	const int32_t cur_my = EffectiveCamY16();
	synced_pic_anchors[pic_id] = {cur_mx, cur_my, fixed_to_map};

	if (IsSyncBlocked()) {
		dirty_pics.insert(pic_id);
		return;
	}
	if (!CheckOutboundRate(pic_tx_stamps, 60)) {
		dirty_pics.insert(pic_id);
		return;
	}

	MsgPictureShow m;
	m.pic_id = static_cast<uint16_t>(pic_id);
	m.transform = CapturePicTransform(params);
	m.transform.map_x = cur_mx;
	m.transform.map_y = cur_my;
	if (pic && pic->Exists()) {
		// Use Game_Pictures::Picture::Show's sanitized state so RPG Maker's uninitialized
		// garbage effect_power on Effect_none and resolved layer/flags/name match locally.
		m.transform.position_x = static_cast<int32_t>(std::lround(pic->data.current_x));
		m.transform.position_y = static_cast<int32_t>(std::lround(pic->data.current_y));
		m.transform.effect_mode = static_cast<uint8_t>(std::clamp<int>(pic->data.effect_mode, 0, static_cast<int>(MAX_PIC_EFFECT_MODE)));
		m.transform.effect_power = static_cast<int32_t>(std::lround(pic->data.finish_effect_power));
		if (m.transform.effect_mode == lcf::rpg::SavePicture::Effect_none) {
			m.transform.effect_power = 0;
		}
		m.transform.map_layer = static_cast<uint8_t>(std::clamp<int>(pic->data.map_layer, 0, static_cast<int>(MAX_PIC_MAP_LAYER)));
		m.transform.pic_flags = PackPictureFlags(pic->data.flags);
		m.transform.spritesheet_cols = static_cast<uint16_t>(std::clamp<int>(pic->data.spritesheet_cols, 1, static_cast<int>(MAX_SPRITESHEET_DIM)));
		m.transform.spritesheet_rows = static_cast<uint16_t>(std::clamp<int>(pic->data.spritesheet_rows, 1, static_cast<int>(MAX_SPRITESHEET_DIM)));
		m.transform.spritesheet_frame = static_cast<uint16_t>(std::clamp<int>(pic->data.spritesheet_frame, 0, static_cast<int>(MAX_SPRITESHEET_FRAME)));
		m.transform.spritesheet_speed = static_cast<uint8_t>(std::clamp<int>(pic->data.spritesheet_speed, 0, 255));
		m.transform.spritesheet_play_once = pic->data.spritesheet_play_once ? 1 : 0;
		m.transform.origin = static_cast<uint8_t>(std::clamp(pic->origin, 0, static_cast<int>(MAX_ORIGIN)));
		m.name = pic->data.name;
		m.use_transparent_color = pic->data.use_transparent_color ? 1 : 0;
		m.fixed_to_map = pic->data.fixed_to_map ? 1 : 0;
		m.rotation_milli = std::clamp<int32_t>(WrapRotationMilli(pic->data.current_rotation, m.transform.effect_mode), MIN_ROTATION_MILLI, MAX_ROTATION_MILLI);
		m.waver = std::clamp<int32_t>(WrapWaver(pic->data.current_waver), 0, MAX_WAVER);
		ClampPicTransform(m.transform);
	} else {
		if (m.transform.effect_mode == lcf::rpg::SavePicture::Effect_none) {
			m.transform.effect_power = 0;
		}
		m.transform.map_layer = static_cast<uint8_t>(std::clamp(params.map_layer, 0, static_cast<int>(MAX_PIC_MAP_LAYER)));
		m.transform.pic_flags = static_cast<uint8_t>(params.flags & 0x7F);
		m.transform.spritesheet_cols = static_cast<uint16_t>(std::clamp(params.spritesheet_cols, 1, static_cast<int>(MAX_SPRITESHEET_DIM)));
		m.transform.spritesheet_rows = static_cast<uint16_t>(std::clamp(params.spritesheet_rows, 1, static_cast<int>(MAX_SPRITESHEET_DIM)));
		m.transform.spritesheet_frame = static_cast<uint16_t>(std::clamp(params.spritesheet_frame, 0, static_cast<int>(MAX_SPRITESHEET_FRAME)));
		m.transform.spritesheet_speed = static_cast<uint8_t>(std::clamp(params.spritesheet_speed, 0, 255));
		m.transform.spritesheet_play_once = is_play_once ? 1 : 0;
		m.name = params.name;
		m.use_transparent_color = params.use_transparent_color ? 1 : 0;
		m.fixed_to_map = params.fixed_to_map ? 1 : 0;
	}

	if (SendChecked(Opcode::C2S_PICTURE_SHOW, [&](BinaryWriter& w) { return EncodePictureShow(w, m, false); }, true)) {
		dirty_pics.erase(pic_id);
	} else {
		dirty_pics.insert(pic_id);
	}
}

void ClientManager::OnPictureMove(int pic_id, const Game_Pictures::MoveParams& params, int duration) {
	if (Game_Battle::IsBattleRunning() || pic_id < 1 || pic_id > static_cast<int>(MAX_PIC_ID)) return;
	if (synced_pics.find(pic_id) == synced_pics.end() && active_play_once_pics.find(pic_id) == active_play_once_pics.end()) return;
	// If a Show for this pic_id is still waiting to flush, keep it coalesced so Move never precedes Show.
	if (dirty_pics.find(pic_id) != dirty_pics.end()) return;
	if (IsSyncBlocked() || !CheckOutboundRate(pic_tx_stamps, 60)) {
		dirty_pics.insert(pic_id);
		return;
	}

	Game_Pictures::Picture* pic = Main_Data::game_pictures ? Main_Data::game_pictures->GetPicturePtr(pic_id) : nullptr;
	MsgPictureMove m;
	m.pic_id = static_cast<uint16_t>(pic_id);
	m.transform = CapturePicTransform(params);
	if (pic && pic->Exists()) {
		m.transform.position_x = static_cast<int32_t>(std::lround(pic->data.finish_x));
		m.transform.position_y = static_cast<int32_t>(std::lround(pic->data.finish_y));
		m.transform.effect_mode = static_cast<uint8_t>(std::clamp<int>(pic->data.effect_mode, 0, static_cast<int>(MAX_PIC_EFFECT_MODE)));
		m.transform.effect_power = static_cast<int32_t>(std::lround(pic->data.finish_effect_power));
		if (m.transform.effect_mode == lcf::rpg::SavePicture::Effect_none && pic->data.finish_effect_power == 0.0) {
			m.transform.effect_power = 0;
		}
		m.transform.flip_flags = ((pic->data.easyrpg_flip & lcf::rpg::SavePicture::EasyRpgFlip_x) ? 1u : 0u)
			| ((pic->data.easyrpg_flip & lcf::rpg::SavePicture::EasyRpgFlip_y) ? 2u : 0u);
		m.transform.blend_mode = static_cast<uint8_t>(std::clamp<int>(pic->data.easyrpg_blend_mode, 0, static_cast<int>(MAX_PIC_BLEND_MODE)));
		// ApplyOrigin(true) already transformed finish_x/y when bitmap was ready and reset pic->origin to 0.
		m.transform.origin = static_cast<uint8_t>(std::clamp(pic->origin, 0, static_cast<int>(MAX_ORIGIN)));
		ClampPicTransform(m.transform);
	} else if (m.transform.effect_mode == lcf::rpg::SavePicture::Effect_none) {
		m.transform.effect_power = 0;
	}

	// Convert move target into the Show-time anchor frame so scrolling between
	// ShowPicture and MovePicture never shifts fixed_to_map pictures.
	auto ait = synced_pic_anchors.find(pic_id);
	if (ait != synced_pic_anchors.end() && ait->second.fixed_to_map) {
		int dx = WrapMapDelta(EffectiveCamX16() - ait->second.map_x, Game_Map::LoopHorizontal(), Game_Map::GetTilesX() * SCREEN_TILE_SIZE);
		int dy = WrapMapDelta(EffectiveCamY16() - ait->second.map_y, Game_Map::LoopVertical(), Game_Map::GetTilesY() * SCREEN_TILE_SIZE);
		m.transform.position_x += SubpixelToPixelsFloor(dx);
		m.transform.position_y += SubpixelToPixelsFloor(dy);
		m.transform.map_x = ait->second.map_x;
		m.transform.map_y = ait->second.map_y;
		ClampPicTransform(m.transform);
	}
	m.duration = static_cast<int16_t>(std::clamp(duration, static_cast<int>(MIN_PIC_DURATION), static_cast<int>(MAX_PIC_DURATION)));

	if (!SendChecked(Opcode::C2S_PICTURE_MOVE, [&](BinaryWriter& w) { return EncodePictureMove(w, m, false); }, true)) {
		dirty_pics.insert(pic_id);
	}
}

void ClientManager::OnPictureErase(int pic_id) {
	if (Game_Battle::IsBattleRunning() || pic_id < 1 || pic_id > static_cast<int>(MAX_PIC_ID)) return;
	dirty_pics.erase(pic_id);
	const bool had = (synced_pics.erase(pic_id) > 0) || (active_play_once_pics.erase(pic_id) > 0);
	play_once_expires.erase(pic_id);
	synced_pic_anchors.erase(pic_id);
	if (!had || !connected_on_main_thread || !IsInLobby() || room_id < 1) return;

	// Never drop erase packets due to lowered PictureLimit or Solo state.
	SendPacket(Opcode::C2S_PICTURE_ERASE, [&](BinaryWriter& w) { w.WriteU16(static_cast<uint16_t>(pic_id)); }, true);
}

void ClientManager::OnAllLocalPicturesErased() {
	if (Game_Battle::IsBattleRunning()) return;
	if (synced_pics.empty() && active_play_once_pics.empty()) return;
	std::vector<int> ids;
	ids.reserve(synced_pics.size() + active_play_once_pics.size());
	for (int id : synced_pics) ids.push_back(id);
	for (int id : active_play_once_pics) ids.push_back(id);
	synced_pics.clear();
	active_play_once_pics.clear();
	play_once_expires.clear();
	dirty_pics.clear();
	synced_pic_anchors.clear();
	if (!connected_on_main_thread || !IsInLobby() || room_id < 1) return;
	for (int id : ids) {
		if (id >= 1 && id <= static_cast<int>(MAX_PIC_ID)) {
			SendPacket(Opcode::C2S_PICTURE_ERASE, [&](BinaryWriter& w) { w.WriteU16(static_cast<uint16_t>(id)); }, true);
		}
	}
}

void ClientManager::SendPictureSnapshot(int pic_id, bool bypass_rate_limit) {
	if (!Main_Data::game_pictures || pic_id < 1 || pic_id > static_cast<int>(MAX_PIC_ID)) return;
	auto* pic = Main_Data::game_pictures->GetPicturePtr(pic_id);
	if (!pic || !pic->Exists() || !pic->IsNormalPicture() || !pic->IsOnMap()
		|| !active_policy.IsPictureIdAllowed(pic->data.name, static_cast<uint16_t>(pic_id))) {
		OnPictureErase(pic_id);
		return;
	}
	if (bypass_rate_limit) {
		pic_tx_stamps.clear();
	}
	// Clear dirty flag before re-invoking OnPictureShow so a live flush can proceed and Move isn't blocked.
	dirty_pics.erase(pic_id);
	Game_Pictures::ShowParams sp = pic->GetShowParams(true);
	sp.position_x = static_cast<int>(std::lround(pic->data.current_x));
	sp.position_y = static_cast<int>(std::lround(pic->data.current_y));
	sp.origin = pic->origin;
	OnPictureShow(pic_id, sp);
	if (dirty_pics.find(pic_id) != dirty_pics.end()) {
		return;
	}
	if (pic->data.time_left > 0) {
		Game_Pictures::MoveParams mp;
		static_cast<Game_Pictures::Params&>(mp) = pic->GetShowParams(false);
		mp.position_x = static_cast<int>(std::lround(pic->data.finish_x));
		mp.position_y = static_cast<int>(std::lround(pic->data.finish_y));
		mp.origin = pic->origin;
		OnPictureMove(pic_id, mp, -std::clamp<int>(pic->data.time_left, 1, 32767));
	}
}

void ClientManager::FlushDirtyPictures() {
	if (dirty_pics.empty() || IsSyncBlocked() || !Main_Data::game_pictures) return;
	auto now = std::chrono::steady_clock::now();
	while (!pic_tx_stamps.empty() && now - pic_tx_stamps.front() >= std::chrono::seconds(1)) {
		pic_tx_stamps.pop_front();
	}
	while (!dirty_pics.empty() && pic_tx_stamps.size() + 2 <= 60) {
		const int pic_id = *dirty_pics.begin();
		SendPictureSnapshot(pic_id, false);
		if (dirty_pics.find(pic_id) != dirty_pics.end()) {
			break;
		}
	}
}

void ClientManager::OnPictureIdSwapped(int id1, int id2) {
	if (id1 == id2 || Game_Battle::IsBattleRunning() || !Main_Data::game_pictures) return;
	const bool tracked1 = (synced_pics.count(id1) > 0 || active_play_once_pics.count(id1) > 0);
	const bool tracked2 = (synced_pics.count(id2) > 0 || active_play_once_pics.count(id2) > 0);
	if (!tracked1 && !tracked2) return;

	SendPictureSnapshot(id1, true);
	SendPictureSnapshot(id2, true);
}

void ClientManager::ResendActiveSyncedPictures() {
	if (IsSyncBlocked() || !Main_Data::game_pictures) return;
	const uint16_t max_pics = active_policy.GetPolicy().max_pictures_per_player;
	uint16_t sent = 0;

	for (auto it = synced_pics.begin(); it != synced_pics.end();) {
		const int pic_id = *it;
		auto* pic = (pic_id >= 1 && pic_id <= static_cast<int>(MAX_PIC_ID))
			? Main_Data::game_pictures->GetPicturePtr(pic_id) : nullptr;
		if (!pic || !pic->Exists() || !pic->IsNormalPicture() || !pic->IsOnMap() || pic->data.spritesheet_play_once
			|| !active_policy.IsPictureIdAllowed(pic->data.name, static_cast<uint16_t>(pic_id))) {
			dirty_pics.erase(pic_id);
			synced_pic_anchors.erase(pic_id);
			it = synced_pics.erase(it);
			continue;
		}
		if (sent < max_pics) {
			// Avoid dropping active picture snapshots on room entry due to the normal 60/s burst cap.
			SendPictureSnapshot(pic_id, true);
			++sent;
		}
		++it;
	}
}

void RemotePicture::ApplyTargetTransform(const PicTransform& raw_pt, bool is_move) {
	PicTransform pt = raw_pt;
	ClampPicTransform(pt);
	const double prev_fin_x = fin[VS_X];
	const double prev_fin_y = fin[VS_Y];
	const double prev_cur_fx = cur[VS_FX];
	const double prev_fin_fx = fin[VS_FX];
	const uint8_t prev_mode = effect_mode;
	const uint8_t prev_flip = flip_flags;
	const uint8_t prev_blend = blend_mode;

	if (!is_move) {
		anchor_map_x = pt.map_x;
		anchor_map_y = pt.map_y;
	}
	const int32_t eff_mag_h = Player::IsPatchManiac() ? pt.magnify_height : pt.magnify;
	const int32_t eff_bot_t = Sprite_Picture::HasBottomTransFeature() ? pt.bottom_trans : pt.top_trans;
	const bool ignore_position = is_move && Player::IsLegacy() && fixed_to_map;
	fin = {
		ignore_position ? prev_fin_x : static_cast<double>(pt.position_x),
		ignore_position ? prev_fin_y : static_cast<double>(pt.position_y),
		static_cast<double>(pt.magnify), static_cast<double>(eff_mag_h),
		static_cast<double>(pt.top_trans), static_cast<double>(eff_bot_t),
		static_cast<double>(pt.red), static_cast<double>(pt.green),
		static_cast<double>(pt.blue), static_cast<double>(pt.saturation),
		static_cast<double>(pt.effect_power),
	};
	flip_flags = pt.flip_flags;
	blend_mode = pt.blend_mode;
	if (!is_move) {
		effect_mode = pt.effect_mode;
		// Match Game_Pictures::Picture::Show: zero garbage effect_power on Effect_none.
		if (pt.effect_mode == lcf::rpg::SavePicture::Effect_none) {
			fin[VS_FX] = 0.0;
		}
		cur = fin;
		map_layer = pt.map_layer;
		pic_flags = pt.pic_flags;
		rotation = (pt.effect_mode == lcf::rpg::SavePicture::Effect_maniac_fixed_angle) ? fin[VS_FX] : 0.0;
		waver = 0;
		time_left = 0;
		has_pending_move = false;
		spritesheet_cols = pt.spritesheet_cols;
		spritesheet_rows = pt.spritesheet_rows;
		spritesheet_frame = pt.spritesheet_frame;
		last_spritesheet_frame = -1;
		spritesheet_speed = pt.spritesheet_speed;
		spritesheet_play_once = pt.spritesheet_play_once;
		play_once_finished = false;
		anim_frames = 0;
		pending_show_origin = pt.origin;
		pending_move_origin = 0;
	} else {
		has_pending_move = (time_left > 0);
		if (pt.origin != 0) {
			pending_move_origin = pt.origin;
			ApplyOrigin(true);
		} else {
			pending_move_origin = 0;
		}
		// Mirror Game_Pictures::Picture::Move effect transitions.
		const bool started_with_no_effect =
			prev_mode == lcf::rpg::SavePicture::Effect_none && prev_fin_fx == 0.0;
		if (Player::IsRPG2k() && started_with_no_effect) {
			effect_mode = prev_mode;
			cur[VS_FX] = prev_cur_fx;
			fin[VS_FX] = prev_fin_fx;
			flip_flags = prev_flip;
			blend_mode = prev_blend;
		} else if (prev_mode == lcf::rpg::SavePicture::Effect_none && pt.effect_mode == lcf::rpg::SavePicture::Effect_none) {
			effect_mode = prev_mode;
			cur[VS_FX] = prev_cur_fx;
			fin[VS_FX] = prev_fin_fx;
		} else if (prev_mode == pt.effect_mode) {
			effect_mode = prev_mode;
			cur[VS_FX] = prev_cur_fx;
			fin[VS_FX] = static_cast<double>(pt.effect_power);
		} else if (prev_mode == lcf::rpg::SavePicture::Effect_rotation && pt.effect_mode == lcf::rpg::SavePicture::Effect_none) {
			effect_mode = lcf::rpg::SavePicture::Effect_none;
			cur[VS_FX] = prev_cur_fx;
			fin[VS_FX] = prev_fin_fx;
		} else if (prev_mode == lcf::rpg::SavePicture::Effect_wave && pt.effect_mode == lcf::rpg::SavePicture::Effect_none) {
			effect_mode = lcf::rpg::SavePicture::Effect_wave;
			cur[VS_FX] = prev_cur_fx;
			fin[VS_FX] = 0.0;
		} else {
			effect_mode = pt.effect_mode;
			cur[VS_FX] = static_cast<double>(pt.effect_power);
			fin[VS_FX] = static_cast<double>(pt.effect_power);
		}
		if (effect_mode == lcf::rpg::SavePicture::Effect_maniac_fixed_angle && time_left == 0) {
			rotation = fin[VS_FX];
		}
	}
}

void ClientManager::ApplyRemotePictureShow(uint32_t player_id, const MsgPictureShow& ps) {
	if (ps.pic_id == 0) return;
	auto scene_map = Scene::Find(Scene::Map);
	if (!scene_map) return;

	auto& pmap = remote_pictures[player_id];
	auto& rp = pmap[ps.pic_id];
	rp.Detach();

	rp.use_transparent_color = (ps.use_transparent_color != 0);
	rp.fixed_to_map = (ps.fixed_to_map != 0);
	rp.ApplyTargetTransform(ps.transform, false);
	if (ps.rotation_milli != 0) rp.rotation = static_cast<double>(ps.rotation_milli) / 1000.0;
	if (ps.waver != 0) rp.waver = ps.waver;

	FileRequestAsync* req = AsyncHandler::RequestFile("Picture", ps.name);
	// Remote peer pictures must not block the local player's map transitions.
	req->SetGraphicFile(false);
	rp.req_id = req->Bind([this, player_id, pic_id = ps.pic_id](FileRequestResult* res) {
		auto pit = remote_pictures.find(player_id);
		if (pit == remote_pictures.end()) return;
		auto rit = pit->second.find(pic_id);
		if (rit == pit->second.end()) return;
		if (!res || !res->success) {
			rit->second.Detach();
			pit->second.erase(rit);
			if (pit->second.empty()) remote_pictures.erase(pit);
			return;
		}
		auto smap = Scene::Find(Scene::Map);
		if (!smap) return;
		auto& pic = rit->second;
		pic.req_id.reset();
		BitmapRef bmp = Cache::Picture(res->file, pic.use_transparent_color);
		if (!bmp) {
			pic.Detach();
			pit->second.erase(rit);
			if (pit->second.empty()) remote_pictures.erase(pit);
			return;
		}
		LocalDrawableListGuard guard;
		pic.sprite = std::make_unique<Sprite>();
		pic.sprite->SetBitmap(bmp);
		if (static_cast<uint32_t>(pic.spritesheet_cols) * static_cast<uint32_t>(pic.spritesheet_rows) > 1) {
			pic.sprite->SetSrcRect(Sprite_Picture::CalcSpritesheetRect(
				bmp->GetWidth(), bmp->GetHeight(), pic.spritesheet_cols, pic.spritesheet_rows, pic.spritesheet_frame));
			pic.last_spritesheet_frame = static_cast<int>(pic.spritesheet_frame);
		}
		// Keep remote non-fixed pictures strictly below Priority_Window / local HUD.
		Drawable::Z_t z = Player::IsMajorUpdatedVersion()
			? (Drawable::GetPriorityForMapLayer(pic.map_layer > 0 ? pic.map_layer : 7) + static_cast<Drawable::Z_t>(pic_id) * 10 - 1)
			: (Priority_PictureOld + static_cast<Drawable::Z_t>(pic_id));
		if (!pic.fixed_to_map && z >= Priority_Window) {
			const Drawable::Z_t band = static_cast<Drawable::Z_t>(std::clamp<int>(pic.map_layer, 8, 10) - 8);
			z = Priority_Window - 256 + band * 64 + (static_cast<Drawable::Z_t>(pic_id) & 0x3F);
		}
		pic.sprite->SetZ(z);
		pic.ApplyOrigin(false);
		int rox = 0, roy = 0;
		GetCurrentMapRenderOffset(rox, roy);
		// Position without advancing simulation so rotation/wave/time_left don't double-tick.
		pic.Update(rox, roy, false);
	});
	req->Start();
}

void ClientManager::ApplyRemotePictureMove(uint32_t player_id, const MsgPictureMove& pm) {
	if (pm.pic_id == 0) return;
	auto pit = remote_pictures.find(player_id);
	if (pit == remote_pictures.end()) return;
	auto rit = pit->second.find(pm.pic_id);
	if (rit == pit->second.end()) return;
	auto& rp = rit->second;
	rp.time_left = (pm.duration < 0) ? -pm.duration : (pm.duration * DEFAULT_FPS / 10);
	rp.ApplyTargetTransform(pm.transform, true);
}

void ClientManager::EraseRemotePicture(uint32_t player_id, uint16_t pic_id) {
	auto pit = remote_pictures.find(player_id);
	if (pit == remote_pictures.end()) return;
	auto rit = pit->second.find(pic_id);
	if (rit != pit->second.end()) {
		rit->second.Detach();
		pit->second.erase(rit);
	}
	if (pit->second.empty()) remote_pictures.erase(pit);
}

void ClientManager::EraseRemotePicturesForPlayer(uint32_t player_id) {
	auto pit = remote_pictures.find(player_id);
	if (pit == remote_pictures.end()) return;
	for (auto& kv : pit->second) kv.second.Detach();
	remote_pictures.erase(pit);
}

void ClientManager::EraseAllRemotePictures() {
	for (auto& pkv : remote_pictures) {
		for (auto& kv : pkv.second) kv.second.Detach();
	}
	remote_pictures.clear();
}

void ClientManager::UpdateRemotePictures(int render_ox, int render_oy) {
	FlushDirtyPictures();
	for (auto pit = remote_pictures.begin(); pit != remote_pictures.end();) {
		for (auto rit = pit->second.begin(); rit != pit->second.end();) {
			rit->second.Update(render_ox, render_oy, true);
			if (rit->second.play_once_finished) {
				rit->second.Detach();
				rit = pit->second.erase(rit);
			} else {
				++rit;
			}
		}
		if (pit->second.empty()) pit = remote_pictures.erase(pit);
		else ++pit;
	}
}

} // namespace Multiplayer
