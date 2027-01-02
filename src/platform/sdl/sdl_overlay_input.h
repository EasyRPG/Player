#ifndef EP_SDL_OVERLAY_INPUT_H
#define EP_SDL_OVERLAY_INPUT_H

#include <string>
#include <string_view>
#include <cstdint>
#include <cstdlib>
#include "input.h"
#ifdef __EMSCRIPTEN__
#  include <emscripten.h>
#endif

namespace SdlOverlay {

inline bool& IsImeComposing() {
	static bool composing = false;
	return composing;
}

inline std::string& CurrentImePreedit() {
	static std::string preedit;
	return preedit;
}

inline void SetImeEditing(std::string_view text) {
	CurrentImePreedit().assign(text);
	IsImeComposing() = !text.empty();
}

#ifdef __EMSCRIPTEN__
inline void InstallWebClipboardHooks() {
	EM_ASM({
		if (window._mpOverlayHooksInstalled) return;
		window._mpOverlayHooksInstalled = true;
		window._mpOverlayActive = false;
		window._mpCopyPreview = '';
		window._mpPendingText = '';
		window._mpLastCopy = '';

		window.addEventListener('keydown', function(e) {
			if (!window._mpOverlayActive) return;
			if (e.isComposing || e.keyCode === 229) return;
			var hasCtrl = (e.ctrlKey || e.metaKey) && !e.altKey;
			if (!hasCtrl) return;
			var k = (e.key || '').toLowerCase();
			if (k === 'v') { e.stopPropagation(); return; }
			if (k === 'c' || k === 'x') {
				e.stopPropagation();
				var txt = window._mpCopyPreview || '';
				window._mpLastCopy = txt;
				if (!txt) return;
				if (navigator.clipboard && navigator.clipboard.writeText) {
					navigator.clipboard.writeText(txt).catch(function() {});
				}
			}
		}, true);

		window.addEventListener('copy', function(e) {
			if (!window._mpOverlayActive || !window._mpCopyPreview || !e.clipboardData) return;
			e.clipboardData.setData('text/plain', window._mpCopyPreview);
			window._mpLastCopy = window._mpCopyPreview;
			e.preventDefault();
		}, true);

		window.addEventListener('cut', function(e) {
			if (!window._mpOverlayActive || !window._mpCopyPreview || !e.clipboardData) return;
			e.clipboardData.setData('text/plain', window._mpCopyPreview);
			window._mpLastCopy = window._mpCopyPreview;
			e.preventDefault();
		}, true);

		window.addEventListener('paste', function(e) {
			if (!window._mpOverlayActive) return;
			var cd = e.clipboardData || window.clipboardData;
			if (!cd) return;
			var txt = cd.getData('text/plain');
			if (txt) {
				var cur = (window._mpPendingText || '') + txt;
				// Cap before WASM _malloc allocation.
				if (cur.length > 4096) cur = cur.slice(0, 4096);
				window._mpPendingText = cur;
				e.preventDefault();
			}
		}, true);
	});
}

inline void SetWebOverlayActive(bool active) {
	InstallWebClipboardHooks();
	IsImeComposing() = false;
	EM_ASM({
		window._mpOverlayActive = !!$0;
		if (!$0) {
			window._mpCopyPreview = '';
			window._mpPendingText = '';
		}
	}, active ? 1 : 0);
}

inline void SetWebCopyPreview(const std::string& text) {
	InstallWebClipboardHooks();
	EM_ASM({ window._mpCopyPreview = UTF8ToString($0); }, text.c_str());
}

inline void OnTextInput(std::string_view) {}

inline void FlushWebTextInput(std::string& pending_text_input) {
	InstallWebClipboardHooks();
	char* pasted = reinterpret_cast<char*>(EM_ASM_PTR({
		if (!window._mpPendingText) return 0;
		var s = window._mpPendingText;
		window._mpPendingText = '';
		if (s.length > 4096) s = s.slice(0, 4096);
		var len = lengthBytesUTF8(s) + 1;
		var ptr = _malloc(len);
		if (ptr) stringToUTF8(s, ptr, len);
		return ptr;
	}));
	if (pasted) {
		pending_text_input += pasted;
		std::free(pasted);
	}
}
#else
inline void SetWebOverlayActive(bool) {}
inline void SetWebCopyPreview(const std::string&) {}
inline void OnTextInput(std::string_view) {}
inline void FlushWebTextInput(std::string&) {}
#endif

inline std::string ReadClipboard() {
#ifdef __EMSCRIPTEN__
	return {};
#else
	char* txt = SDL_GetClipboardText();
	if (!txt) return {};
	std::string out(txt);
	SDL_free(txt);
	if (out.size() > 4096u) out.resize(4096u);
	return out;
#endif
}

inline void WriteClipboard(const std::string& text) {
#ifdef __EMSCRIPTEN__
	InstallWebClipboardHooks();
	EM_ASM({
		var s = UTF8ToString($0);
		window._mpLastCopy = s;
		if (navigator.clipboard && navigator.clipboard.writeText) {
			navigator.clipboard.writeText(s).catch(function() {});
		}
	}, text.c_str());
#else
	SDL_SetClipboardText(text.c_str());
#endif
}

inline bool HandleKeyDown(SDL_Keycode sym, uint16_t mod, bool repeat) {
	// Do not swallow Enter/Esc/Backspace/Arrows while IME composition popup is open.
	if (IsImeComposing()) return false;
#if SDL_MAJOR_VERSION >= 3
	const bool shift = (mod & SDL_KMOD_SHIFT) != 0;
	const bool ctrl = (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
	const bool alt = (mod & SDL_KMOD_ALT) != 0;
	constexpr SDL_Keycode kKeyA = SDLK_A, kKeyC = SDLK_C, kKeyV = SDLK_V, kKeyX = SDLK_X, kKeyE = SDLK_E;
#else
	const bool shift = (mod & KMOD_SHIFT) != 0;
	const bool ctrl = (mod & (KMOD_CTRL | KMOD_GUI)) != 0;
	const bool alt = (mod & KMOD_ALT) != 0;
	constexpr SDL_Keycode kKeyA = SDLK_a, kKeyC = SDLK_c, kKeyV = SDLK_v, kKeyX = SDLK_x, kKeyE = SDLK_e;
#endif
	// Guard shortcuts with !alt so European AltGr typing (e.g. AltGr+E -> €) works.
	if (ctrl && !alt) {
		if (sym == SDLK_LEFT) { Input::PushOverlayKey({Input::OverlayKey::WordLeft, shift, repeat}); return true; }
		if (sym == SDLK_RIGHT) { Input::PushOverlayKey({Input::OverlayKey::WordRight, shift, repeat}); return true; }
		if (sym == SDLK_BACKSPACE) { Input::PushOverlayKey({Input::OverlayKey::WordBackspace, false, repeat}); return true; }
		if (sym == SDLK_DELETE) { Input::PushOverlayKey({Input::OverlayKey::WordDelete, false, repeat}); return true; }
		if (sym == kKeyA && !repeat) { Input::PushOverlayKey({Input::OverlayKey::SelectAll, false, false}); return true; }
		if (sym == kKeyC && !repeat) { Input::PushOverlayKey({Input::OverlayKey::Copy, false, false}); return true; }
		if (sym == kKeyX && !repeat) { Input::PushOverlayKey({Input::OverlayKey::Cut, false, false}); return true; }
		if (sym == kKeyV && !repeat) { Input::PushOverlayKey({Input::OverlayKey::Paste, false, false}); return true; }
		if (sym == kKeyE && !repeat) { Input::PushOverlayKey({Input::OverlayKey::ToggleEmoji, false, false}); return true; }
	}
#ifdef __EMSCRIPTEN__
	// Insert Space directly in event order rather than appending at end of frame buffer.
	if (sym == SDLK_SPACE && !ctrl && !alt) {
		Input::PushOverlayKey({Input::OverlayKey::Right, false, false});
		return false;
	}
#endif
	struct KeyMap { SDL_Keycode sym; Input::OverlayKey okey; bool allow_rep; };
	static constexpr KeyMap kMap[] = {
		{SDLK_LEFT, Input::OverlayKey::Left, true}, {SDLK_RIGHT, Input::OverlayKey::Right, true},
		{SDLK_UP, Input::OverlayKey::Up, true}, {SDLK_DOWN, Input::OverlayKey::Down, true},
		{SDLK_PAGEUP, Input::OverlayKey::PageUp, true}, {SDLK_PAGEDOWN, Input::OverlayKey::PageDown, true},
		{SDLK_HOME, Input::OverlayKey::Home, true}, {SDLK_END, Input::OverlayKey::End, true},
		{SDLK_BACKSPACE, Input::OverlayKey::Backspace, true}, {SDLK_DELETE, Input::OverlayKey::Delete, true},
		{SDLK_RETURN, Input::OverlayKey::Return, false}, {SDLK_KP_ENTER, Input::OverlayKey::Return, false},
		{SDLK_ESCAPE, Input::OverlayKey::Escape, false}, {SDLK_AC_BACK, Input::OverlayKey::Escape, false},
		{SDLK_TAB, Input::OverlayKey::Tab, false},
	};
	for (const auto& m : kMap) {
		if (sym == m.sym && (m.allow_rep || !repeat)) {
			Input::PushOverlayKey({m.okey, shift, m.allow_rep ? repeat : false});
			return true;
		}
	}
	return false;
}

} // namespace SdlOverlay

#endif
