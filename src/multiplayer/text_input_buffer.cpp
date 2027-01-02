#include "multiplayer/text_input_buffer.h"
#include "cache.h"
#include "multiplayer/mp_exfont_data.h"

namespace Multiplayer {

namespace {
bool IsWordChar(char32_t c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c >= 0x80u;
}

bool IsDisallowedChar(char32_t ch) {
	if (ch < 0x20u || ch == 0x7Fu) return true;
	if (ch >= 0x80u && ch <= 0x9Fu) return true;
	if ((ch >= 0x200Bu && ch <= 0x200Fu) || ch == 0xFEFFu) return true;
	if (ch == 0x2028u || ch == 0x2029u) return true;
	if ((ch >= 0x202Au && ch <= 0x202Eu) || (ch >= 0x2066u && ch <= 0x2069u)) return true;
	return (ch & 0xFFFFF800u) == 0xD800u || ch > 0x10FFFFu;
}

size_t FindWordLeft(const std::u32string& s, size_t pos) {
	while (pos > 0 && !IsWordChar(s[pos - 1])) --pos;
	while (pos > 0 && IsWordChar(s[pos - 1])) --pos;
	return pos;
}

size_t FindWordRight(const std::u32string& s, size_t pos) {
	while (pos < s.size() && !IsWordChar(s[pos])) ++pos;
	while (pos < s.size() && IsWordChar(s[pos])) ++pos;
	return pos;
}
} // namespace

int DrawMpIcon(Bitmap& dst, int x, int y, int line_h, const Bitmap& sys, int col, int row) {
	BitmapRef sheet = Cache::MpExfont();
	if (sheet) {
		int max_cols = std::max(1, sheet->GetWidth() / kMpExFontCellSize);
		int max_rows = std::max(1, sheet->GetHeight() / kMpExFontCellSize);
		col = std::clamp(col, 0, max_cols - 1);
		row = std::clamp(row, 0, max_rows - 1);
	}
	int iy = y + (line_h - kMpExFontCellSize) / 2;
	char32_t packed = static_cast<char32_t>(0x10000u | (row << 8) | col);
	return Font::mp_exfont->Render(dst, x, iy, sys, Font::ColorDefault, packed).x;
}

void TextInputBuffer::RecomputeWidths(const Font& font) {
	prefix_widths.clear();
	prefix_widths.reserve(text_u32.size() + 1);
	prefix_widths.push_back(0);
	if (mask_text) {
		const int star_w = font.GetSize('*').width;
		for (size_t i = 1; i <= text_u32.size(); ++i) prefix_widths.push_back(static_cast<int>(i) * star_w);
	} else if (font.CanShape()) {
		auto shaped = font.Shape(text_u32);
		if (shaped.size() == text_u32.size()) {
			int total = 0;
			for (const auto& ch : shaped) {
				total += ch.offset.x + font.GetSize(ch).width;
				prefix_widths.push_back(total);
			}
		} else {
			for (size_t i = 1; i <= text_u32.size(); ++i) {
				prefix_widths.push_back(Text::GetSize(font, Utils::EncodeUTF(text_u32.substr(0, i))).width);
			}
		}
	} else {
		int total = 0;
		for (char32_t c : text_u32) {
			total += font.GetSize(c).width;
			prefix_widths.push_back(total);
		}
	}
	if (cursor_pos > text_u32.size()) cursor_pos = text_u32.size();
	if (select_anchor > text_u32.size()) select_anchor = text_u32.size();
}

bool TextInputBuffer::InsertUtf8(std::string_view utf8, const Font& font) {
	if (utf8.empty()) return false;
	DeleteSelection();
	size_t room_left = (text_u32.size() < max_chars) ? (max_chars - text_u32.size()) : 0;
	size_t cur_bytes = 0;
	if (max_bytes > 0) {
		for (char32_t c : text_u32) cur_bytes += Utf8CodepointBytes(c);
	}
	size_t byte_budget = (max_bytes > 0) ? ((cur_bytes < max_bytes) ? (max_bytes - cur_bytes) : 0) : static_cast<size_t>(-1);
	if (room_left == 0 || byte_budget == 0) {
		RecomputeWidths(font);
		return false;
	}
	std::u32string incoming;
	incoming.reserve(std::min(room_left, utf8.size()));
	size_t used_bytes = 0;
	const char* it = utf8.data();
	const char* end = it + utf8.size();
	while (it < end && incoming.size() < room_left) {
		auto nxt = Utils::UTF8Next(it, end);
		if (nxt.next == it) break;
		it = nxt.next;
		if (IsDisallowedChar(nxt.ch)) continue;
		size_t cb = Utf8CodepointBytes(nxt.ch);
		if (used_bytes + cb > byte_budget) break;
		used_bytes += cb;
		incoming.push_back(nxt.ch);
	}
	if (incoming.empty()) {
		RecomputeWidths(font);
		return false;
	}
	text_u32.insert(cursor_pos, incoming);
	cursor_pos += incoming.size();
	select_anchor = cursor_pos;
	RecomputeWidths(font);
	return true;
}

bool TextInputBuffer::HandleOverlayKey(const Input::OverlayKeyEvent& kev, const Font& font) {
	auto move_with_shift = [&](size_t target) {
		if (kev.shift && !selection_active) {
			select_anchor = cursor_pos;
			selection_active = true;
		} else if (!kev.shift) {
			selection_active = false;
		}
		cursor_pos = target;
		if (!kev.shift) select_anchor = cursor_pos;
	};
	switch (kev.key) {
		case Input::OverlayKey::SelectAll:
			if (!text_u32.empty()) {
				select_anchor = 0;
				cursor_pos = text_u32.size();
				selection_active = true;
			}
			return true;
		case Input::OverlayKey::WordLeft:
			move_with_shift(FindWordLeft(text_u32, cursor_pos));
			return true;
		case Input::OverlayKey::WordRight:
			move_with_shift(FindWordRight(text_u32, cursor_pos));
			return true;
		case Input::OverlayKey::Left:
			if (!kev.shift && selection_active) move_with_shift(std::min(cursor_pos, select_anchor));
			else move_with_shift(cursor_pos > 0 ? cursor_pos - 1 : 0);
			return true;
		case Input::OverlayKey::Right:
			if (!kev.shift && selection_active) move_with_shift(std::max(cursor_pos, select_anchor));
			else move_with_shift(cursor_pos < text_u32.size() ? cursor_pos + 1 : text_u32.size());
			return true;
		case Input::OverlayKey::Home:
			move_with_shift(0);
			return true;
		case Input::OverlayKey::End:
			move_with_shift(text_u32.size());
			return true;
		case Input::OverlayKey::WordBackspace:
			if (selection_active) DeleteSelection();
			else if (cursor_pos > 0) {
				size_t target = FindWordLeft(text_u32, cursor_pos);
				text_u32.erase(target, cursor_pos - target);
				cursor_pos = select_anchor = target;
			}
			RecomputeWidths(font);
			return true;
		case Input::OverlayKey::WordDelete:
			if (selection_active) DeleteSelection();
			else if (cursor_pos < text_u32.size()) {
				size_t target = FindWordRight(text_u32, cursor_pos);
				text_u32.erase(cursor_pos, target - cursor_pos);
			}
			RecomputeWidths(font);
			return true;
		case Input::OverlayKey::Backspace:
			if (selection_active) DeleteSelection();
			else if (cursor_pos > 0) {
				text_u32.erase(cursor_pos - 1, 1);
				select_anchor = --cursor_pos;
			}
			RecomputeWidths(font);
			return true;
		case Input::OverlayKey::Delete:
			if (selection_active) DeleteSelection();
			else if (cursor_pos < text_u32.size()) text_u32.erase(cursor_pos, 1);
			RecomputeWidths(font);
			return true;
		case Input::OverlayKey::Copy:
			// Never copy masked passwords to the OS clipboard.
			if (!mask_text && DisplayUi && !text_u32.empty()) {
				size_t a = selection_active ? std::min(cursor_pos, select_anchor) : 0;
				size_t b = selection_active ? std::max(cursor_pos, select_anchor) : text_u32.size();
				DisplayUi->WriteClipboard(Utils::EncodeUTF(text_u32.substr(a, b - a)));
			}
			return true;
		case Input::OverlayKey::Cut:
			if (!mask_text && DisplayUi && !text_u32.empty()) {
				size_t a = selection_active ? std::min(cursor_pos, select_anchor) : 0;
				size_t b = selection_active ? std::max(cursor_pos, select_anchor) : text_u32.size();
				DisplayUi->WriteClipboard(Utils::EncodeUTF(text_u32.substr(a, b - a)));
				if (selection_active) DeleteSelection();
				else { text_u32.clear(); cursor_pos = select_anchor = 0; }
				RecomputeWidths(font);
			}
			return true;
		case Input::OverlayKey::Paste:
			if (DisplayUi) {
				std::string clip = DisplayUi->ReadClipboard();
				if (clip.size() > 4096u) clip = TruncateUtf8Bytes(clip, 4096u);
				InsertUtf8(clip, font);
			}
			return true;
		default:
			return false;
	}
}

void TextInputBuffer::DrawTextArea(
	Bitmap& dst, int area_x, int area_y, int area_w, int area_h,
	const Font& font, const Bitmap& sys, bool show_caret,
	std::string_view placeholder, bool hardcoded_colors)
{
	if (area_w <= 0 || area_h <= 0) return;
	int ty = area_y + (area_h - font.GetSize('A').height) / 2;

	if (text_u32.empty() && ime_preedit.empty()) {
		pan_x = 0;
		if (!placeholder.empty()) {
			int px = area_x + (show_caret ? 3 : 0);
			if (hardcoded_colors) DrawShadowedText(dst, px, ty, font, Color(127, 139, 158, 255), placeholder, Color(0, 0, 0, 185));
			else Text::Draw(dst, px, ty, font, sys, Font::ColorDisabled, placeholder);
		}
		if (show_caret) dst.FillRect(Rect(area_x, area_y + 3, 1, std::max(1, area_h - 6)), Color(255, 255, 255, 255));
		return;
	}

	int caret_px = (cursor_pos < prefix_widths.size()) ? prefix_widths[cursor_pos] : 0;
	int preedit_w = (!ime_preedit.empty() && !mask_text) ? Text::GetSize(font, ime_preedit).width : 0;
	if (caret_px + preedit_w - pan_x > area_w - 2) pan_x = caret_px + preedit_w - (area_w - 2);
	else if (caret_px - pan_x < 0) pan_x = caret_px;

	int full_text_w = std::max(1, (!prefix_widths.empty() ? prefix_widths.back() : 0) + preedit_w + 4);
	if (!scratch_strip || scratch_strip->GetWidth() < full_text_w || scratch_strip->GetHeight() != area_h) {
		scratch_strip = Bitmap::Create(std::max(full_text_w, 64), area_h, true);
	}
	scratch_strip->Clear();

	if (selection_active && cursor_pos != select_anchor) {
		size_t a = std::min(cursor_pos, select_anchor);
		size_t b = std::max(cursor_pos, select_anchor);
		int sx0 = prefix_widths[a], sx1 = prefix_widths[b];
		if (sx1 > sx0) scratch_strip->FillRect(Rect(sx0, 2, sx1 - sx0, std::max(1, area_h - 4)), Color(120, 175, 255, 110));
	}

	int tty = (area_h - font.GetSize('A').height) / 2;
	std::string left_s = mask_text ? std::string(cursor_pos, '*') : Utils::EncodeUTF(text_u32.substr(0, cursor_pos));
	std::string right_s = mask_text ? std::string(text_u32.size() - cursor_pos, '*') : Utils::EncodeUTF(text_u32.substr(cursor_pos));
	std::string vis = left_s + (mask_text ? std::string() : ime_preedit) + right_s;
	if (hardcoded_colors) DrawShadowedText(*scratch_strip, 0, tty, font, Color(236, 239, 244, 255), vis);
	else Text::Draw(*scratch_strip, 0, tty, font, sys, Font::ColorDefault, vis);

	if (preedit_w > 0) {
		scratch_strip->FillRect(Rect(caret_px, area_h - 3, preedit_w, 1), Color(255, 213, 128, 255));
	}

	int src_x = std::clamp(pan_x, 0, std::max(0, full_text_w - 1));
	int copy_w = std::min(area_w, full_text_w - src_x);
	if (copy_w > 0) dst.Blit(area_x, area_y, *scratch_strip, Rect(src_x, 0, copy_w, area_h), Opacity::Opaque());

	if (show_caret) {
		int cx = std::clamp(area_x + caret_px + preedit_w - pan_x, area_x, area_x + area_w - 1);
		dst.FillRect(Rect(cx, area_y + 3, 1, std::max(1, area_h - 6)), Color(255, 255, 255, 255));
	}
}

bool AppendUtf8FittingWidth(const Font& font, std::string_view text, int budget, int& used, std::string& out) {
	const char* p = text.data();
	const char* end = p + text.size();
	while (p < end) {
		auto nxt = Utils::UTF8Next(p, end);
		if (nxt.next == p) break;
		std::string_view ch(p, static_cast<size_t>(nxt.next - p));
		int cw = Text::GetSize(font, ch).width;
		if (used + cw > budget) return false;
		out.append(ch);
		used += cw;
		p = nxt.next;
	}
	return true;
}

std::string EllipsizeUtf8(const Font& font, std::string_view text, int max_width) {
	if (max_width <= 0 || text.empty()) return {};
	if (Text::GetSize(font, text).width <= max_width) return std::string(text);
	static constexpr std::string_view kSuffix = "...";
	const int budget = std::max(0, max_width - Text::GetSize(font, kSuffix).width);
	int used = 0;
	std::string out;
	AppendUtf8FittingWidth(font, text, budget, used, out);
	out.append(kSuffix);
	return out;
}

} // namespace Multiplayer
