#include "window_multiplayer.h"
#include "multiplayer/ui/scene_mp_internal.h"
#include "baseui.h"
#include "cache.h"
#include "color.h"
#include "game_system.h"
#include "input.h"
#include "player.h"
#include "system.h"
#include "text.h"
#include <algorithm>
#include <string_view>

namespace {
using scene_mp_internal::PlaySe;
constexpr int kKbRows = 5;
constexpr int kKbCols = 12;
constexpr int kBtnX[3] = { 0, 98, 196 };
constexpr int kBtnW[3] = { 88, 88, 0 };

constexpr const char* kKbLayouts[2][kKbRows][kKbCols] = {
	{
		{ "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", ".", ":" },
		{ "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l" },
		{ "m", "n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x" },
		{ "y", "z", "-", "_", "/", "[", "]", ",", ";", "*", "!", "=" },
		{ "SPC", "ABC", "<", ">", "@", "#", "?", "+", "(", "BK", "ESC", "OK" },
	},
	{
		{ "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "~", "\\" },
		{ "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L" },
		{ "M", "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X" },
		{ "Y", "Z", "{", "}", "&", "%", "$", "^", "'", "\"", "(", ")" },
		{ "SPC", "abc", "<", ">", "@", "#", "?", "+", "=", "BK", "ESC", "OK" },
	}
};
} // namespace

Window_MpTextInput::Window_MpTextInput(int ix, int iy, int iwidth, int iheight, std::string title, std::string initial, size_t max_chars, size_t max_bytes, bool mask_text)
	: Window_Base(ix, iy, iwidth, iheight)
	, title(std::move(title))
{
	SetZ(Priority_Window + 50);

#if !defined(SUPPORT_KEYBOARD)
	keyboard_open = true;
	focus_area = FocusArea::KeyboardGrid;
#endif

	input_buf.max_chars = max_chars;
	// Separate max_chars (codepoints) from max_bytes (UTF-8 wire limit): 0 = max_chars * 4.
	input_buf.max_bytes = (max_bytes > 0) ? max_bytes : (max_chars * 4u);
	input_buf.mask_text = mask_text;
	input_buf.SetText(initial, *Font::Default());

	overlay_token = Input::AcquireOverlay();
	if (DisplayUi && !keyboard_open) DisplayUi->BeginImeInput();
	RepositionForKeyboard();
}

Window_MpTextInput::~Window_MpTextInput() {
	CloseOverlay();
}

void Window_MpTextInput::Cancel() {
	PlaySe(Game_System::SFX_Cancel);
	cancelled = true;
	CloseOverlay();
}

void Window_MpTextInput::CloseOverlay() {
	if (overlay_token == 0) return;
	uint32_t tok = overlay_token;
	overlay_token = 0;
	if (DisplayUi) DisplayUi->EndImeInput();
	Input::ReleaseOverlay(tok);
}

void Window_MpTextInput::RepositionForKeyboard() {
	if (keyboard_open) {
		SetY(Player::menu_offset_y + 14);
		SetHeight(194);
	} else {
		SetY(Player::menu_offset_y + 80);
		SetHeight(80);
	}
	SetContents(Bitmap::Create(width - 16, height - 16));
	dirty = true;
	ime_dirty = true;
	Refresh();
}

void Window_MpTextInput::ToggleKeyboard() {
	keyboard_open = !keyboard_open;
	if (keyboard_open) {
		focus_area = FocusArea::KeyboardGrid;
		if (DisplayUi) DisplayUi->EndImeInput();
	} else {
		if (focus_area == FocusArea::KeyboardGrid) focus_area = FocusArea::ActionBar;
		if (DisplayUi) DisplayUi->BeginImeInput();
	}
	RepositionForKeyboard();
}

void Window_MpTextInput::ActivateActionButton(int btn_idx) {
	action_idx = std::clamp(btn_idx, 0, 2);
	if (action_idx == 0) { PlaySe(Game_System::SFX_Decision); confirmed = true; }
	else if (action_idx == 1) Cancel();
	else { PlaySe(Game_System::SFX_Decision); ToggleKeyboard(); }
}

void Window_MpTextInput::ActivateKeyboardKey(int row, int col) {
	std::string_view tok = kKbLayouts[kb_upper ? 1 : 0][row][col];
	if (tok == "OK") { PlaySe(Game_System::SFX_Decision); confirmed = true; return; }
	if (tok == "ESC") { Cancel(); return; }
	if (tok == "ABC" || tok == "abc") { PlaySe(Game_System::SFX_Cursor); kb_upper = !kb_upper; dirty = true; return; }
	auto font = Font::Default();
	if (tok == "<") { input_buf.HandleOverlayKey({Input::OverlayKey::Left, false, false}, *font); PlaySe(Game_System::SFX_Cursor); }
	else if (tok == ">") { input_buf.HandleOverlayKey({Input::OverlayKey::Right, false, false}, *font); PlaySe(Game_System::SFX_Cursor); }
	else if (tok == "BK") { input_buf.HandleOverlayKey({Input::OverlayKey::Backspace, false, false}, *font); PlaySe(Game_System::SFX_Cancel); }
	else { input_buf.InsertUtf8(tok == "SPC" ? std::string_view(" ") : tok, *font); PlaySe(Game_System::SFX_Decision); }
	dirty = true;
	ime_dirty = true;
}

std::string Window_MpTextInput::GetText() const {
	return input_buf.GetText();
}

void Window_MpTextInput::SyncImeBounds() {
	ime_dirty = false;
	if (!active || keyboard_open) return;
	Multiplayer::UpdateScaledImePosition(
		GetX() + 13 + input_buf.CaretPixelOffset(),
		GetY() + 25, 16, 18, Player::screen_width, Player::screen_height);
}

void Window_MpTextInput::Refresh() {
	dirty = false;
	contents->Clear();
	auto font = Font::Default();
	auto sys = Cache::SystemOrBlack();
	const int cw = contents->GetWidth();

	Text::Draw(*contents, 0, 0, *font, *sys, 1, Multiplayer::EllipsizeUtf8(*font, title, cw));
	Color box_border = (focus_area == FocusArea::TextBox) ? Color(175, 205, 255, 240) : Color(110, 125, 150, 190);
	contents->FillRect(Rect(0, 17, cw, 20), box_border);
	contents->FillRect(Rect(1, 18, cw - 2, 18), Color(0, 0, 0, 230));
	input_buf.DrawTextArea(*contents, 5, 19, std::max(8, cw - 10), 16, *font, *sys,
		active && !confirmed && !cancelled && focus_area == FocusArea::TextBox);

	const char* btn_labels[3] = { "Done", "Cancel", keyboard_open ? "Hide Keys" : "Keys" };
	for (int i = 0; i < 3; ++i) {
		const int bw = kBtnW[i] > 0 ? kBtnW[i] : std::max(60, cw - kBtnX[i]);
		const bool sel = (focus_area == FocusArea::ActionBar && action_idx == i);
		Multiplayer::DrawHighlightedRect(*contents, Rect(kBtnX[i], 41, bw, 17), sel ? Color(55, 95, 160, 220) : Color(30, 38, 56, 200), sel ? 230 : 45);
		int tw = Text::GetSize(*font, btn_labels[i]).width;
		Text::Draw(*contents, kBtnX[i] + std::max(2, (bw - tw) / 2), 43, *font, *sys, sel ? 2 : 0, btn_labels[i]);
	}

	if (keyboard_open) {
		contents->FillRect(Rect(0, 61, cw, 1), Color(255, 255, 255, 45));
		const int cell_w = std::max(1, cw / kKbCols);
		const int cell_h = 20;
		for (int r = 0; r < kKbRows; ++r) {
			for (int c = 0; c < kKbCols; ++c) {
				std::string_view tok = kKbLayouts[kb_upper ? 1 : 0][r][c];
				const bool sel = (focus_area == FocusArea::KeyboardGrid && kb_row == r && kb_col == c);
				const int cx = c * cell_w;
				const int cy = 64 + r * cell_h;
				if (sel) contents->FillRect(Rect(cx + 1, cy + 1, cell_w - 2, cell_h - 2), Color(55, 95, 160, 225));
				else if (r == kKbRows - 1 && (c <= 3 || c >= 9)) contents->FillRect(Rect(cx + 1, cy + 1, cell_w - 2, cell_h - 2), Color(255, 255, 255, 18));
				int color = sel ? 2 : 0;
				if (!sel && tok == "OK") color = Font::ColorHeal;
				else if (!sel && tok == "ESC") color = Font::ColorCritical;
				else if (!sel && (tok == "BK" || tok == "SPC" || tok == "ABC" || tok == "abc" || tok == "<" || tok == ">")) color = 1;
				int tw = Text::GetSize(*font, tok).width;
				Text::Draw(*contents, cx + std::max(0, (cell_w - tw) / 2), cy + 4, *font, *sys, color, tok);
			}
		}
	}
}

void Window_MpTextInput::Update() {
	Window_Base::Update();
	if (!active || confirmed || cancelled) return;

	Point click_pos;
	if (Input::IsOverlayClickTriggered(click_pos)) {
		if (click_pos.x >= GetX() && click_pos.x < GetX() + GetWidth()
			&& click_pos.y >= GetY() && click_pos.y < GetY() + GetHeight()) {
			const int lx = click_pos.x - (GetX() + 8);
			const int ly = click_pos.y - (GetY() + 8);
			const int cw = contents->GetWidth();
			if (lx >= 0 && lx < cw && ly >= 17 && ly < 37) {
				focus_area = FocusArea::TextBox;
				if (DisplayUi && !keyboard_open) DisplayUi->BeginImeInput();
				dirty = true; ime_dirty = true;
			} else if (ly >= 41 && ly < 58 && lx >= 0 && lx < cw) {
				focus_area = FocusArea::ActionBar;
				ActivateActionButton((lx < kBtnX[1] - 5) ? 0 : (lx < kBtnX[2] - 5) ? 1 : 2);
				if (confirmed || cancelled) return;
			} else if (keyboard_open && lx >= 0 && lx < cw && ly >= 64 && ly < 64 + kKbRows * 20) {
				const int cell_w = std::max(1, cw / kKbCols);
				kb_row = std::clamp((ly - 64) / 20, 0, kKbRows - 1);
				kb_col = std::clamp(lx / cell_w, 0, kKbCols - 1);
				focus_area = FocusArea::KeyboardGrid;
				ActivateKeyboardKey(kb_row, kb_col);
				if (confirmed || cancelled) return;
			}
		}
	}

	std::vector<Input::OverlayKeyEvent> keys;
	Input::DrainOverlayKeys(keys);
	auto font = Font::Default();

	for (const auto& kev : keys) {
		if (kev.key == Input::OverlayKey::Escape) { Cancel(); return; }
		if (kev.key == Input::OverlayKey::Tab) { PlaySe(Game_System::SFX_Cursor); ToggleKeyboard(); continue; }
		if (kev.key == Input::OverlayKey::Return) {
			if (focus_area == FocusArea::TextBox) { PlaySe(Game_System::SFX_Decision); confirmed = true; return; }
			if (focus_area == FocusArea::ActionBar) { ActivateActionButton(action_idx); if (confirmed || cancelled) return; continue; }
			ActivateKeyboardKey(kb_row, kb_col); if (confirmed || cancelled) return; continue;
		}
		bool moved = false;
		if (kev.key == Input::OverlayKey::Up) {
			if (focus_area == FocusArea::KeyboardGrid) { if (kb_row > 0) --kb_row; else focus_area = FocusArea::ActionBar; moved = true; }
			else if (focus_area == FocusArea::ActionBar) { focus_area = FocusArea::TextBox; moved = true; }
			if (moved) { PlaySe(Game_System::SFX_Cursor); dirty = true; }
			continue;
		}
		if (kev.key == Input::OverlayKey::Down) {
			if (focus_area == FocusArea::TextBox) { focus_area = FocusArea::ActionBar; moved = true; }
			else if (focus_area == FocusArea::ActionBar && keyboard_open) { focus_area = FocusArea::KeyboardGrid; moved = true; }
			else if (focus_area == FocusArea::KeyboardGrid && kb_row + 1 < kKbRows) { ++kb_row; moved = true; }
			if (moved) { PlaySe(Game_System::SFX_Cursor); dirty = true; }
			continue;
		}
		if (focus_area == FocusArea::ActionBar && (kev.key == Input::OverlayKey::Left || kev.key == Input::OverlayKey::Right)) {
			action_idx = (action_idx + (kev.key == Input::OverlayKey::Left ? 2 : 1)) % 3; moved = true;
		} else if (focus_area == FocusArea::KeyboardGrid && (kev.key == Input::OverlayKey::Left || kev.key == Input::OverlayKey::Right)) {
			kb_col = (kb_col + (kev.key == Input::OverlayKey::Left ? kKbCols - 1 : 1)) % kKbCols; moved = true;
		}
		if (moved) { PlaySe(Game_System::SFX_Cursor); dirty = true; continue; }
		if (input_buf.HandleOverlayKey(kev, *font)) { dirty = true; ime_dirty = true; }
	}

	std::string text_in = Input::ConsumeOverlayText();
	if (!text_in.empty() && input_buf.InsertUtf8(text_in, *font)) { dirty = true; ime_dirty = true; }
	if (dirty) Refresh();
	if (ime_dirty) SyncImeBounds();
	if (active && !confirmed && !cancelled) input_buf.SyncCopyPreview();
}
