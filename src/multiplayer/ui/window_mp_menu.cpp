// Progressive scaffold: sidebar, button bar, and full multiplayer menu views follow.
#include "window_multiplayer.h"
#include "multiplayer/ui/scene_mp_internal.h"

using namespace scene_mp_internal;

Window_MpSidebar::Window_MpSidebar(int ix, int iy, int iwidth, int iheight)
	: Window_Selectable(ix, iy, iwidth, iheight)
{
	column_max = 1;
	item_max = 4;
	index = 0;
	SetOy(0);
	SetContents(Bitmap::Create(width - 16, item_max * menu_item_height));
}

// TODO(ui): implement server list, game room browser, rules editor, and options windows.
