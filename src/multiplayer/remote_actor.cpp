#include "multiplayer/remote_actor.h"
#include "battle_animation.h"
#include "bitmap.h"
#include "cache.h"
#include "sprite_character.h"
#include <algorithm>
#include <cmath>

namespace Multiplayer {

RemoteAirshipShadow::RemoteAirshipShadow(const RemoteActor* actor, int x_offset, int y_offset)
	: Drawable(Priority_EventsFlying - 1)
	, actor(actor), x_offset(x_offset), y_offset(y_offset)
{
	DrawableMgr::Register(this);
}

void RemoteAirshipShadow::Update() {
	if (!actor || actor->GetVehicleType() != 3 || actor->GetAltitude() <= 0 || actor->IsSpriteHidden()) {
		SetVisible(false);
		return;
	}
	SetVisible(true);
	SetZ(actor->GetScreenZ(x_offset, y_offset) - 1);
}

void RemoteAirshipShadow::Draw(Bitmap& dst) {
	if (!actor || !IsVisible()) return;
	BitmapRef system = Cache::System();
	if (!system) return;
	const int alt = actor->GetAltitude();
	const double alt_ratio = std::clamp(static_cast<double>(alt) / TILE_SIZE, 0.0, 1.0);
	const int alpha = static_cast<int>(std::lround(0.26 * 255.0 * alt_ratio * actor->GetFadeAlpha()));
	if (alpha <= 0) return;

	const int dx = actor->GetScreenX() + x_offset + GetRenderOx() - TILE_SIZE / 2;
	const int dy = actor->GetScreenY(false) + y_offset + GetRenderOy() + alt - TILE_SIZE;
	const Opacity op(alpha);
	const int sx = (actor->GetAnimFrame() & 1) ? 144 : 128;
	dst.Blit(dx, dy, *system, Rect(sx, 32, 16, 16), op);
}

RemotePlayerEntry::~RemotePlayerEntry() {
	DetachDrawables();
}

void RemotePlayerEntry::DetachDrawables(DrawableList* list) {
	LocalDrawableListGuard guard(list);
	battle_animation.reset();
	badge.reset();
	airship_shadows.clear();
	clone_sprites.clear();
	sprite.reset();
}

} // namespace Multiplayer
