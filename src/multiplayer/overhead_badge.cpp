#include "multiplayer/overhead_badge.h"
#include "multiplayer/mp_sync_helpers.h"
#include "multiplayer/protocol.h"
#include "multiplayer/remote_actor.h"
#include "bitmap.h"
#include "color.h"
#include "tone.h"
#include "cache.h"
#include "drawable_mgr.h"
#include "font.h"
#include "game_map.h"
#include "game_screen.h"
#include "main_data.h"
#include "sprite_character.h"
#include "text.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_map>

namespace Multiplayer {

namespace {
struct CharsetCellKey {
	std::string name;
	int char_idx = 0, facing = 0, frame = 0;
	bool operator==(const CharsetCellKey& o) const {
		return char_idx == o.char_idx && facing == o.facing && frame == o.frame && name == o.name;
	}
};
struct CharsetCellKeyHash {
	size_t operator()(const CharsetCellKey& k) const {
		size_t h = std::hash<std::string>{}(k.name);
		h ^= static_cast<size_t>((k.char_idx << 8) | (k.facing << 4) | k.frame) + 0x9e3779b9u + (h << 6) + (h >> 2);
		return h;
	}
};
constexpr size_t kMaxHeadroomCacheEntries = 256;
std::unordered_map<CharsetCellKey, std::optional<int>, CharsetCellKeyHash> g_headroom_cache;

std::optional<int> MeasureCharsetHeadroom(std::string_view charset_name, int char_idx, int facing, int frame) {
	if (charset_name.empty() || char_idx < 0 || char_idx >= 8) return std::nullopt;
	CharsetCellKey key{std::string(charset_name), char_idx, facing, frame};
	auto it = g_headroom_cache.find(key);
	if (it != g_headroom_cache.end()) return it->second;

	BitmapRef bmp = Cache::Charset(charset_name);
	if (!bmp || bmp->GetWidth() < 72 || bmp->GetHeight() < 128 || (bmp->GetWidth() % 72 != 0) || (bmp->GetHeight() % 128 != 0)) {
		return std::nullopt;
	}
	const Rect cr = Sprite_Character::GetCharacterRect(charset_name, char_idx, bmp->GetRect());
	const int cell_w = cr.width / 3, cell_h = cr.height / 4;
	const int sx = cr.x + frame * cell_w;
	const int sy = cr.y + facing * cell_h;

	std::optional<int> top_opaque;
	for (int y = 0; y < cell_h && !top_opaque.has_value(); ++y) {
		for (int x = 0; x < cell_w; ++x) {
			if (bmp->GetColorAt(sx + x, sy + y).alpha != 0) { top_opaque = y; break; }
		}
	}
	std::optional<int> headroom;
	if (top_opaque.has_value()) {
		headroom = std::clamp((*top_opaque * 32) / std::max(1, cell_h), 0, 16);
	}
	if (g_headroom_cache.size() >= kMaxHeadroomCacheEntries) g_headroom_cache.clear();
	g_headroom_cache.emplace(std::move(key), headroom);
	return headroom;
}
} // namespace

void ClearBadgeCharsetCache() { g_headroom_cache.clear(); }

OverheadBadge::OverheadBadge(std::string label, const RemoteActor* a, const Sprite_Character* s)
	: Drawable(Priority_EventsFlying + 0x2000, Drawable::Flags::Default)
	, label_text(std::move(label)), actor(a), sprite(s)
{
	DrawableMgr::Register(this);
}

void OverheadBadge::SetLabel(std::string label) {
	if (label_text != label) {
		label_text = std::move(label);
		if (action_frames <= 0) label_dirty = true;
	}
}

void OverheadBadge::SetActionText(std::string action, int frames) {
	action_text = TruncateUtf8Codepoints(action, 36);
	action_frames = action_text.empty() ? 0 : std::max(1, frames);
	label_dirty = true;
}

void OverheadBadge::SetSystemGraphic(std::string sys_name) {
	if (system_graphic == sys_name) return;
	system_graphic = std::move(sys_name);
	if (system_graphic.empty()) { sys_req.reset(); label_dirty = true; return; }
	FileRequestAsync* request = AsyncHandler::RequestFile("System", system_graphic);
	request->SetGraphicFile(true);
	sys_req = request->Bind(&OverheadBadge::OnSystemReady, this, system_graphic);
	request->Start();
}

void OverheadBadge::OnSystemReady(FileRequestResult*, std::string requested_name) {
	if (requested_name == system_graphic) label_dirty = true;
}

void OverheadBadge::SetBadgeAppearance(BadgeFont font, int max_length) {
	max_length = std::clamp(max_length, 0, 64);
	if (badge_font != font || badge_max_length != max_length) {
		badge_font = font;
		badge_max_length = max_length;
		if (badge_max_length <= 0) label_bmp.reset();
		label_dirty = true;
	}
}

void OverheadBadge::TickEffects(Drawable::Z_t actor_z) {
	// Dedicated Z-band above all actors on the same row so player ID gaps >=128 never cover badges.
	SetZ(Priority_EventsFlying + 0x2000 + (actor_z & 0x0FFFu));
	if (action_frames > 0 && --action_frames == 0) {
		action_text.clear();
		label_dirty = true;
	}
	constexpr float kFadeStep = 0.04f;
	if (occluded && occlusion_alpha > 0.45f) occlusion_alpha = std::max(0.45f, occlusion_alpha - kFadeStep);
	else if (!occluded && occlusion_alpha < 1.0f) occlusion_alpha = std::min(1.0f, occlusion_alpha + kFadeStep);
}

void OverheadBadge::RebuildLabelBitmap() {
	label_dirty = false;
	if (action_frames > 0 && !action_text.empty()) {
		FontRef font = Font::ChatFont();
		std::string disp = "* " + action_text;
		Rect rect = Text::GetSize(*font, disp);
		if (rect.width <= 0 || rect.height <= 0) { label_bmp.reset(); return; }
		label_bmp = Bitmap::Create(rect.width + 10, rect.height + 6, true);
		label_bmp->Clear();
		label_bmp->FillRect(label_bmp->GetRect(), Color(24, 28, 38, 215));
		label_bmp->FillRect(Rect(0, 0, label_bmp->GetWidth(), 1), Color(255, 226, 142, 160));
		Text::Draw(*label_bmp, 6, 4, *font, Color(0, 0, 0, 195), disp);
		Text::Draw(*label_bmp, 5, 3, *font, Color(255, 226, 142, 255), disp);
		label_fx_stale = true;
		return;
	}
	if (badge_max_length <= 0 || label_text.empty()) {
		label_bmp.reset();
		return;
	}

	FontRef font;
	switch (badge_font) {
		case BadgeFont::Font1: font = Font::Default(false); break;
		case BadgeFont::Font2: font = Font::Default(true); break;
		case BadgeFont::ChatFont:
		default: font = Font::ChatFont(); break;
	}

	std::string display_text = (badge_max_length >= 64)
		? label_text
		: TruncateUtf8Codepoints(label_text, static_cast<size_t>(badge_max_length));

	Rect rect = Text::GetSize(*font, display_text);
	if (rect.width <= 0 || rect.height <= 0) {
		label_bmp.reset();
		return;
	}

	BitmapRef sys_bmp = !system_graphic.empty() ? Cache::System(system_graphic) : nullptr;
	if (!sys_bmp) sys_bmp = Cache::SystemOrBlack();

	label_bmp = Bitmap::Create(rect.width + 2, rect.height + 2, true);
	label_bmp->Clear();
	Text::Draw(*label_bmp, 0, 0, *font, *sys_bmp, Font::ColorDefault, display_text);
	label_fx_stale = true;
}

int OverheadBadge::ComputeSpriteHeadroom() const {
	if (!actor) return 0;
	std::string_view sname = actor->GetSpriteName();
	int char_idx = actor->GetSpriteIndex();
	if (last_headroom_charset != sname || last_headroom_index != char_idx) {
		last_headroom_charset = std::string(sname);
		last_headroom_index = char_idx;
		last_valid_headroom = 0;
	}
	int facing = std::clamp(actor->GetFacing(), 0, 3);
	int raw_frame = actor->GetAnimFrame();
	int frame = (raw_frame == 3) ? 1 : std::clamp(raw_frame, 0, 2);
	if (auto measured = MeasureCharsetHeadroom(sname, char_idx, facing, frame)) {
		last_valid_headroom = *measured;
	}
	return last_valid_headroom;
}

Rect OverheadBadge::GetScreenBounds() {
	if (!actor || !sprite || actor->IsSpriteHidden() || actor->GetTransparency() == 7 || actor->GetFadeAlpha() <= 0.01f || (badge_max_length <= 0 && action_frames <= 0)) {
		return {};
	}
	if (label_dirty) RebuildLabelBitmap();
	if (!label_bmp) return {};
	int x = actor->GetScreenX() + sprite->GetRenderOx() - label_bmp->GetWidth() / 2;
	int y = actor->GetScreenY() + sprite->GetRenderOy() - sprite->GetHeight() + ComputeSpriteHeadroom() - label_bmp->GetHeight() - 1;
	return {x, y, label_bmp->GetWidth(), label_bmp->GetHeight()};
}

void OverheadBadge::Draw(Bitmap& dst) {
	if (!actor || !sprite || actor->IsSpriteHidden() || actor->GetTransparency() == 7 || (badge_max_length <= 0 && action_frames <= 0)) return;
	if (label_dirty) RebuildLabelBitmap();
	if (!label_bmp) return;
	const Tone cur_tone = Main_Data::game_screen ? Main_Data::game_screen->GetTone() : Tone();
	const Color raw_flash = actor ? actor->GetFlashColor() : Color();
	const Color cur_flash = (raw_flash.alpha != 0) ? raw_flash : Color();
	BitmapRef bmp = label_bmp;
	if (cur_tone != Tone() || cur_flash != Color()) {
		bmp = Cache::SpriteEffect(label_bmp, label_bmp->GetRect(), false, false, cur_tone, cur_flash, label_fx_stale);
		label_fx_stale = false;
	}
	if (!bmp) return;

	float action_fade = (action_frames > 0 && action_frames < 30) ? (static_cast<float>(action_frames) / 30.0f) : 1.0f;
	int alpha = static_cast<int>(std::lround(actor->GetOpacity() * occlusion_alpha * action_fade));
	if (alpha <= 0) return;

	Rect b = GetScreenBounds();
	const int wx = std::max(Game_Map::GetTilesX(), 20) * TILE_SIZE;
	const int wy = std::max(Game_Map::GetTilesY(), 15) * TILE_SIZE;
	ForEachMapLoopOffset(Game_Map::LoopHorizontal(), Game_Map::LoopVertical(), wx, wy, true, [&](int ox, int oy) {
		dst.Blit(b.x + ox, b.y + oy, *bmp, bmp->GetRect(), Opacity(alpha));
	});
}

} // namespace Multiplayer
