#ifndef EP_MULTIPLAYER_TEXT_INPUT_BUFFER_H
#define EP_MULTIPLAYER_TEXT_INPUT_BUFFER_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include "baseui.h"
#include "bitmap.h"
#include "color.h"
#include "font.h"
#include "input.h"
#include "multiplayer/protocol.h"
#include "rect.h"
#include "text.h"
#include "utils.h"

namespace Multiplayer {

inline void DrawRectOutline(Bitmap& dst, Rect r, Color col) {
	if (r.width <= 0 || r.height <= 0) return;
	dst.FillRect(Rect(r.x, r.y, r.width, 1), col);
	dst.FillRect(Rect(r.x, r.y + r.height - 1, r.width, 1), col);
	dst.FillRect(Rect(r.x, r.y, 1, r.height), col);
	dst.FillRect(Rect(r.x + r.width - 1, r.y, 1, r.height), col);
}

inline void DrawHighlightedRect(Bitmap& dst, Rect r, Color bg, uint8_t top_alpha = 36) {
	dst.FillRect(r, bg);
	dst.FillRect(Rect(r.x, r.y, r.width, 1), Color(255, 255, 255, top_alpha));
}

inline int DrawShadowedText(
	Bitmap& dst, int x, int y, const Font& font, Color col,
	std::string_view text, Color shadow = Color(0, 0, 0, 195))
{
	if (text.empty()) return 0;
	Text::Draw(dst, x + 2, y + 3, font, shadow, text);
	Text::Draw(dst, x + 1, y + 2, font, col, text);
	return Text::GetSize(font, text).width;
}

inline void UpdateScaledImePosition(int x, int y, int w, int h, int screen_w, int screen_h) {
	if (!DisplayUi) return;
	Rect metrics = DisplayUi->GetWindowMetrics();
	if (screen_w <= 0 || screen_h <= 0 || metrics.width <= 0 || metrics.height <= 0) return;
	// Preserve aspect-ratio letterboxing offset when mapping logical screen coords to window pixels.
	float sx = static_cast<float>(metrics.width) / static_cast<float>(screen_w);
	float sy = static_cast<float>(metrics.height) / static_cast<float>(screen_h);
	float scale = std::min(sx, sy);
	int vp_w = static_cast<int>(screen_w * scale);
	int vp_h = static_cast<int>(screen_h * scale);
	int off_x = (metrics.width - vp_w) / 2;
	int off_y = (metrics.height - vp_h) / 2;
	DisplayUi->UpdateImePosition(off_x + static_cast<int>(x * scale), off_y + static_cast<int>(y * scale),
		std::max(1, static_cast<int>(w * scale)), std::max(1, static_cast<int>(h * scale)));
}

struct TextInputBuffer {
	std::u32string text_u32;
	std::vector<int> prefix_widths{0};
	size_t cursor_pos = 0;
	size_t select_anchor = 0;
	bool selection_active = false;
	int pan_x = 0;
	size_t max_chars = 240;
	size_t max_bytes = 0;
	bool mask_text = false;
	std::string ime_preedit;
	BitmapRef scratch_strip;

	void RecomputeWidths(const Font& font);

	void SetText(std::string_view utf8, const Font& font) {
		text_u32.clear();
		cursor_pos = 0;
		select_anchor = 0;
		selection_active = false;
		pan_x = 0;
		ime_preedit.clear();
		if (utf8.empty()) RecomputeWidths(font);
		else InsertUtf8(utf8, font);
	}

	std::string GetText() const { return Utils::EncodeUTF(text_u32); }

	void SyncCopyPreview() const {
		if (!DisplayUi) return;
		if (mask_text || text_u32.empty()) {
			DisplayUi->SetOverlayCopyPreview({});
			return;
		}
		size_t a = selection_active ? std::min(cursor_pos, select_anchor) : 0;
		size_t b = selection_active ? std::max(cursor_pos, select_anchor) : text_u32.size();
		DisplayUi->SetOverlayCopyPreview(Utils::EncodeUTF(text_u32.substr(a, b - a)));
	}

	void DeleteSelection() {
		if (!selection_active) return;
		size_t a = std::min(cursor_pos, select_anchor);
		size_t b = std::max(cursor_pos, select_anchor);
		text_u32.erase(a, b - a);
		cursor_pos = a;
		select_anchor = a;
		selection_active = false;
	}

	bool InsertUtf8(std::string_view utf8, const Font& font);
	bool HandleOverlayKey(const Input::OverlayKeyEvent& kev, const Font& font);

	int CaretPixelOffset() const {
		return ((cursor_pos < prefix_widths.size()) ? prefix_widths[cursor_pos] : 0) - pan_x;
	}

	void DrawTextArea(
		Bitmap& dst, int area_x, int area_y, int area_w, int area_h,
		const Font& font, const Bitmap& sys, bool show_caret,
		std::string_view placeholder = {}, bool hardcoded_colors = false);
};

inline bool IsCustomChatFont() {
	auto chat_f = Font::ChatFont();
	return chat_f != Font::DefaultBitmapFont(false) && chat_f != Font::DefaultBitmapFont(true);
}

int DrawMpIcon(Bitmap& dst, int x, int y, int line_h, const Bitmap& sys, int col, int row);
inline int DrawMpIcon(Bitmap& dst, int x, int y, int line_h, const Bitmap& sys, int packed_icon) {
	if (packed_icon < 0) return 0;
	return DrawMpIcon(dst, x, y, line_h, sys, packed_icon & 0xFF, (packed_icon >> 8) & 0xFF);
}
bool AppendUtf8FittingWidth(const Font& font, std::string_view text, int budget, int& used, std::string& out);
std::string EllipsizeUtf8(const Font& font, std::string_view text, int max_width);

} // namespace Multiplayer

#endif
