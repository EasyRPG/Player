#ifndef EP_MULTIPLAYER_OVERHEAD_BADGE_H
#define EP_MULTIPLAYER_OVERHEAD_BADGE_H

#include <cstdint>
#include <string>
#include "async_handler.h"
#include "drawable.h"
#include "memory_management.h"
#include "rect.h"

class Bitmap;
class Sprite_Character;

namespace Multiplayer {

class RemoteActor;

enum class BadgeFont : int {
	Font1 = 0,
	Font2 = 1,
	ChatFont = 2,
};

class OverheadBadge : public Drawable {
public:
	OverheadBadge(std::string label, const RemoteActor* actor, const Sprite_Character* sprite);

	void Draw(Bitmap& dst) override;

	void SetLabel(std::string label);
	void SetActionText(std::string action, int frames = 240);
	void SetSystemGraphic(std::string sys_name);
	void SetOccluded(bool v) { occluded = v; }
	void MarkLabelDirty() { label_dirty = true; }
	void SetBadgeAppearance(BadgeFont font, int max_length);

	void TickEffects(Drawable::Z_t actor_z);
	Rect GetScreenBounds();

private:
	void RebuildLabelBitmap();
	void OnSystemReady(FileRequestResult* result, std::string requested_name);
	int ComputeSpriteHeadroom() const;

	std::string label_text;
	std::string action_text;
	int action_frames = 0;
	std::string system_graphic;
	const RemoteActor* actor = nullptr;
	const Sprite_Character* sprite = nullptr;

	BitmapRef label_bmp;
	FileRequestBinding sys_req;

	bool occluded = false;
	float occlusion_alpha = 1.0f;
	bool label_dirty = true;
	bool label_fx_stale = true;
	BadgeFont badge_font = BadgeFont::ChatFont;
	int badge_max_length = 12;
	mutable int last_valid_headroom = 0;
	mutable std::string last_headroom_charset;
	mutable int last_headroom_index = -1;
};

void ClearBadgeCharsetCache();

} // namespace Multiplayer

#endif
