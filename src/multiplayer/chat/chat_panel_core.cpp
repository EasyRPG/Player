// Progressive scaffold: chat panel input loop, toasts, and overlay service follow.
#include "multiplayer/chat/chat_internal.h"
#include "drawable_mgr.h"
#include "input.h"

namespace Multiplayer {

ChatPanelDrawable::ChatPanelDrawable()
	: Drawable(Priority_Overlay - 21, Drawable::Flags::Global)
{
	DrawableMgr::Register(this);
	composer.max_chars = MAX_COMPOSER_CHARS;
}

ChatPanelDrawable::~ChatPanelDrawable() {
	if (overlay_token != 0) Input::ReleaseOverlay(overlay_token);
}

// TODO(chat): implement history/toast management, autocomplete, and overlay input dispatch.

} // namespace Multiplayer

Multiplayer::ChatOverlayService& ChatOverlay() {
	static Multiplayer::ChatOverlayService instance;
	return instance;
}
