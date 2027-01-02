/*
 * This file is part of EasyRPG Player.
 *
 * EasyRPG Player is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * EasyRPG Player is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with EasyRPG Player. If not, see <http://www.gnu.org/licenses/>.
 */

// Headers
#include "input.h"
#include <deque>
#include "game_config.h"
#include "input_buttons.h"
#include "input_source.h"
#include "output.h"
#include "player.h"
#include "system.h"
#include "baseui.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <utility>
#include <cassert>

namespace Input {
	/**
	 * Start repeat time (in frames) a key has
	 * to be maintained pressed before being
	 * repeated for fist time.
	 */
	constexpr int start_repeat_time = 23;

	/**
	 * Repeat time (in frames) a key has to be
	 * maintained pressed after the start repeat time
	 * has passed for being repeated again.
	 */
	constexpr int repeat_time = 4;

	std::array<int, BUTTON_COUNT> press_time;
	std::bitset<BUTTON_COUNT> triggered, repeated, released;
	Input::KeyStatus raw_triggered, raw_pressed, raw_released;
	int dir4;
	int dir8;
	std::unique_ptr<Source> source;

	bool wait_input = false;
	bool overlay_active = false;
	bool overlay_clicked = false;
	uint32_t next_overlay_token = 1;
	std::vector<uint32_t> overlay_stack;
	Input::KeyStatus raw_prev;
	std::bitset<BUTTON_COUNT> overlay_non_typing_triggered;
	std::deque<OverlayKeyEvent> overlay_keys;

	void ClearNonSystemButtonStates() {
		raw_pressed.reset(); raw_triggered.reset(); raw_released.reset();
		for (unsigned i = 0; i < BUTTON_COUNT; ++i) {
			if (!IsSystemButton(static_cast<InputButton>(i))) {
				press_time[i] = 0;
				triggered[i] = repeated[i] = released[i] = false;
			}
		}
		dir4 = Direction::NONE; dir8 = Direction::NONE;
	}

	bool IsKeyboardTextKey(Input::Keys::InputKey k) {
		namespace K = Input::Keys;
		switch (k) {
			case K::A: case K::B: case K::C: case K::D: case K::E: case K::F: case K::G:
			case K::H: case K::I: case K::J: case K::K: case K::L: case K::M: case K::N:
			case K::O: case K::P: case K::Q: case K::R: case K::S: case K::T: case K::U:
			case K::V: case K::W: case K::X: case K::Y: case K::Z:
			case K::N0: case K::N1: case K::N2: case K::N3: case K::N4:
			case K::N5: case K::N6: case K::N7: case K::N8: case K::N9:
			case K::KP0: case K::KP1: case K::KP2: case K::KP3: case K::KP4:
			case K::KP5: case K::KP6: case K::KP7: case K::KP8: case K::KP9:
			case K::KP_ADD: case K::KP_SUBTRACT: case K::KP_MULTIPLY:
			case K::KP_DIVIDE: case K::KP_PERIOD:
			case K::PERIOD: case K::APOSTROPH: case K::SEMICOLON:
			case K::LEFT_BRACKET: case K::RIGHT_BRACKET: case K::SPACE:
			case K::COMMA: case K::SLASH: case K::BACKSLASH:
				return true;
			default:
				return false;
		}
	}

	bool IsSdlHandledOverlayKey(Input::Keys::InputKey k) {
		if (IsKeyboardTextKey(k)) return true;
		namespace K = Input::Keys;
		switch (k) {
			case K::RETURN: case K::ESCAPE: case K::AC_BACK:
			case K::HOME: case K::ENDS: case K::BACKSPACE: case K::DEL: case K::TAB:
			case K::UP: case K::DOWN: case K::LEFT: case K::RIGHT:
			case K::PGUP: case K::PGDN:
			case K::LSHIFT: case K::RSHIFT:
			case K::LCTRL: case K::RCTRL:
			case K::LALT: case K::RALT:
			case K::F1: case K::F2: case K::F3: case K::F4:
			case K::F5: case K::F6: case K::F7: case K::F8:
			case K::F9: case K::F10: case K::F11: case K::F12:
#if defined(USE_MOUSE) && defined(SUPPORT_MOUSE)
			case K::MOUSE_LEFT: case K::MOUSE_RIGHT: case K::MOUSE_MIDDLE:
			case K::MOUSE_SCROLLUP: case K::MOUSE_SCROLLDOWN:
#endif
				return true;
			default:
				return false;
		}
	}
}

bool Input::IsWaitingInput() { return wait_input; }
void Input::WaitInput(bool v) { wait_input = v; }

void Input::Init(
	Game_ConfigInput cfg,
	const std::string& replay_from_path,
	const std::string& record_to_path
) {
	std::fill(press_time.begin(), press_time.end(), 0);
	triggered.reset();
	repeated.reset();
	released.reset();
	raw_triggered.reset();
	raw_pressed.reset();
	raw_released.reset();

	DirectionMappingArray directions = {
		{ Direction::DOWN, DOWN },
		{ Direction::LEFT, LEFT },
		{ Direction::RIGHT, RIGHT },
		{ Direction::UP, UP }
	};

	cfg.Hide();
	Input::GetSupportedConfig(cfg);

	source = Source::Create(cfg, std::move(directions), replay_from_path);
	source->InitRecording(record_to_path);

	ResetMask();
}

static void UpdateButton(int i, bool pressed) {
	using namespace Input;

	if (pressed) {
		released[i] = false;
		press_time[i] += 1;
	} else {
		released[i] = press_time[i] > 0;
		press_time[i] = 0;
	}

	if (press_time[i] > 0) {
		triggered[i] = press_time[i] == 1;
		repeated[i] = press_time[i] == 1 || (press_time[i] >= start_repeat_time && press_time[i] % repeat_time == 0);
	} else {
		triggered[i] = false;
		repeated[i] = false;
	}
}

void Input::Update() {
	wait_input = false; // clear each frame

	source->Update();
	auto& pressed_buttons = source->GetPressedButtons();

	// Check button states
	for (unsigned i = 0; i < BUTTON_COUNT; ++i) {
		bool pressed = pressed_buttons[i];
		UpdateButton(i, pressed);
	}

	auto& directions = source->GetDirectionMappings();

	// Press time for directional buttons, the less they have been pressed, the higher their priority will be
	int dirpress[Direction::NUM_DIRECTIONS] = {};

	// Get max pressed time for each directional button
	for (auto& dm: directions) {
		if (dirpress[dm.first] < press_time[dm.second]) {
			dirpress[dm.first] = press_time[dm.second];
		};
	}

	// Calculate diagonal directions pressed time by dir4 combinations
	dirpress[Direction::DOWNLEFT] += (dirpress[Direction::DOWN] > 0 && dirpress[Direction::LEFT] > 0) ? dirpress[Direction::DOWN] + dirpress[Direction::LEFT] : 0;
	dirpress[Direction::DOWNRIGHT] += (dirpress[Direction::DOWN] > 0 && dirpress[Direction::RIGHT] > 0) ? dirpress[Direction::DOWN] + dirpress[Direction::RIGHT] : 0;
	dirpress[Direction::UPLEFT] += (dirpress[Direction::UP] > 0 && dirpress[Direction::LEFT] > 0) ? dirpress[Direction::UP] + dirpress[Direction::LEFT] : 0;
	dirpress[Direction::UPRIGHT] += (dirpress[Direction::UP] > 0 && dirpress[Direction::RIGHT] > 0) ? dirpress[Direction::UP] + dirpress[Direction::RIGHT] : 0;

	dir4 = Direction::NONE;
	dir8 = Direction::NONE;

	// Check if no opposed keys are being pressed at the same time
	if (!(dirpress[Direction::DOWN] > 0 && dirpress[Direction::UP] > 0) && !(dirpress[Direction::LEFT] > 0 && dirpress[Direction::RIGHT] > 0)) {

		// Get dir4 by the with lowest press time (besides 0 frames)
		int min_press_time = 0;
		for (int i = 2; i <= 8; i += 2) {
			if (dirpress[i] > 0) {
				if (min_press_time == 0 || dirpress[i] < min_press_time) {
					dir4 = i;
					min_press_time = dirpress[i];
				}
			}
		}

		// Dir8 will be at least equal to Dir4
		dir8 = dir4;

		// Check diagonal directions (There is a priority order)
		if		(dirpress[Direction::UPRIGHT] > 0)	dir8 = Direction::UPRIGHT;
		else if (dirpress[Direction::UPLEFT] > 0)	dir8 = Direction::UPLEFT;
		else if (dirpress[Direction::DOWNRIGHT] > 0)	dir8 = Direction::DOWNRIGHT;
		else if (dirpress[Direction::DOWNLEFT] > 0)	dir8 = Direction::DOWNLEFT;
	}

	// Determine pressed & released keys from raw keystate
	const auto& raw_pressed_now = source->GetPressedKeys();
	for (unsigned i = 0; i < Input::Keys::KEYS_COUNT; ++i) {
		raw_triggered[i] = raw_pressed_now[i] && !raw_prev[i];
		raw_released[i] = !raw_pressed_now[i] && raw_prev[i];
	}
	raw_prev = raw_pressed_now;
	raw_pressed = raw_prev;
	if (overlay_active) {
		if (source) {
			struct MapRule { InputButton btn; OverlayKey okey; bool allow_repeat; };
			static constexpr MapRule kOverlayMap[] = {
				{ CANCEL, OverlayKey::Escape, false },
				{ DECISION, OverlayKey::Return, false },
				{ SHIFT, OverlayKey::Tab, false },
				{ UP, OverlayKey::Up, true },
				{ DOWN, OverlayKey::Down, true },
				{ LEFT, OverlayKey::Left, true },
				{ RIGHT, OverlayKey::Right, true },
				{ PAGE_UP, OverlayKey::PageUp, true },
				{ PAGE_DOWN, OverlayKey::PageDown, true },
			};
			uint16_t pushed_mask = 0;
			for (const auto& bm : source->GetButtonMappings()) {
				const Keys::InputKey k = bm.second;
				if (IsSdlHandledOverlayKey(k)) continue;
#if defined(USE_TOUCH) && defined(SUPPORT_TOUCH)
				if (k == Keys::ONE_FINGER || k == Keys::THREE_FINGERS) continue;
#endif
				const bool trig = raw_triggered[k];
				const bool rep = repeated[bm.first] && raw_pressed[k];
				for (size_t ri = 0; ri < sizeof(kOverlayMap) / sizeof(kOverlayMap[0]); ++ri) {
					const auto& r = kOverlayMap[ri];
					if (bm.first != r.btn) continue;
					const uint16_t bit = static_cast<uint16_t>(1u << ri);
					if (!(pushed_mask & bit) && (trig || (r.allow_repeat && rep))) {
						PushOverlayKey({r.okey, false, !trig});
						pushed_mask |= bit;
					}
					break;
				}
			}
		}
		overlay_clicked = false;
#if defined(USE_MOUSE) && defined(SUPPORT_MOUSE)
		if (raw_triggered[Keys::MOUSE_LEFT]) overlay_clicked = true;
#endif
#if defined(USE_TOUCH) && defined(SUPPORT_TOUCH)
		if (raw_triggered[Keys::ONE_FINGER]) overlay_clicked = true;
#endif
		overlay_non_typing_triggered.reset();
		if (source) {
			for (const auto& bm : source->GetButtonMappings()) {
				if (!IsSystemButton(bm.first) && raw_triggered[bm.second] && !IsKeyboardTextKey(bm.second))
					overlay_non_typing_triggered[bm.first] = true;
			}
		}
		ClearNonSystemButtonStates();
	}
}

void Input::UpdateSystem() {
	source->UpdateSystem();
	auto& pressed_buttons = source->GetPressedButtons();

	// Check button states
	for (unsigned i = 0; i < BUTTON_COUNT; ++i) {
		if (IsSystemButton(static_cast<InputButton>(i))) {
			bool pressed = pressed_buttons[i];
			UpdateButton(i, pressed);
		}
	}
}

void Input::ResetKeys() {
	triggered.reset();
	repeated.reset();
	released.reset();
	for (unsigned i = 0; i < BUTTON_COUNT; i++) {
		press_time[i] = 0;
	}
	dir4 = Direction::NONE;
	dir8 = Direction::NONE;

	// TODO: we want Input to be agnostic to where the button
	// presses are coming from, and if there's a UI at all.
	// Move this into the callers?
	if (DisplayUi) {
		DisplayUi->GetKeyStates().reset();
	}
}

void Input::ResetTriggerKeys() {
	triggered.reset();
}

void Input::ResetNonSystemKeys() {
	auto buttons = source->GetButtonMappings();
	auto& key_states = DisplayUi->GetKeyStates();

	for (auto& bm: buttons) {
		if (IsSystemButton(bm.first)) {
			continue;
		}

		triggered[bm.first] = false;
		repeated[bm.first] = false;
		released[bm.first] = false;
		press_time[bm.first] = 0;
		key_states[bm.second] = false;
	}

	dir4 = Direction::NONE;
	dir8 = Direction::NONE;
}

void Input::ResetDefaultMapping(Input::InputButton button) {
	auto def_mappings = GetDefaultButtonMappings();
	auto& mappings = Input::GetInputSource()->GetButtonMappings();

	mappings.RemoveAll(button);

	for (auto ki = def_mappings.LowerBound(button); ki != def_mappings.end() && ki->first == button;++ki) {
		mappings.Add(*ki);
	}
}

void Input::ResetAllMappings() {
	auto& mappings = Input::GetInputSource()->GetButtonMappings();
	mappings = GetDefaultButtonMappings();
}

bool Input::IsPressed(InputButton button) {
	assert(!IsSystemButton(button));
	WaitInput(true);
	return press_time[button] > 0;
}

bool Input::IsTriggered(InputButton button) {
	assert(!IsSystemButton(button));
	WaitInput(true);
	return triggered[button];
}

bool Input::IsRepeated(InputButton button) {
	assert(!IsSystemButton(button));
	WaitInput(true);
	return repeated[button];
}

bool Input::IsReleased(InputButton button) {
	assert(!IsSystemButton(button));
	WaitInput(false);
	return released[button];
}

bool Input::IsSystemPressed(InputButton button) {
	assert(IsSystemButton(button));
	return press_time[button] > 0;
}

bool Input::IsSystemTriggered(InputButton button) {
	assert(IsSystemButton(button));
	return triggered[button];
}

bool Input::IsSystemRepeated(InputButton button) {
	assert(IsSystemButton(button));
	return repeated[button];
}

bool Input::IsSystemReleased(InputButton button) {
	assert(IsSystemButton(button));
	return released[button];
}

bool Input::IsAnyPressed() {
	WaitInput(true);
	return std::find_if(press_time.begin(), press_time.end(),
						[](int t) {return t > 0;}) != press_time.end();
}

bool Input::IsAnyTriggered() {
	WaitInput(true);
	return triggered.any();
}

bool Input::IsAnyRepeated() {
	WaitInput(true);
	return repeated.any();
}

bool Input::IsAnyReleased() {
	WaitInput(false);
	return released.any();
}

std::vector<Input::InputButton> Input::GetAllPressed() {
	WaitInput(true);
	std::vector<InputButton> vector;
	for (unsigned i = 0; i < BUTTON_COUNT; i++) {
		if (press_time[i] > 0)
			vector.push_back((InputButton)i);
	}
	return vector;
}

std::vector<Input::InputButton> Input::GetAllTriggered() {
	WaitInput(true);
	std::vector<InputButton> vector;
	for (unsigned i = 0; i < BUTTON_COUNT; i++) {
		if (triggered[i])
			vector.push_back((InputButton)i);
	}
	return vector;
}

std::vector<Input::InputButton> Input::GetAllRepeated() {
	WaitInput(true);
	std::vector<InputButton> vector;
	for (unsigned i = 0; i < BUTTON_COUNT; i++) {
		if (repeated[i])
			vector.push_back((InputButton)i);
	}
	return vector;
}

std::vector<Input::InputButton> Input::GetAllReleased() {
	WaitInput(false);
	std::vector<InputButton> vector;
	for (unsigned i = 0; i < BUTTON_COUNT; i++) {
		if (released[i])
			vector.push_back((InputButton)i);
	}
	return vector;
}

bool Input::IsRawKeyPressed(Input::Keys::InputKey key) {
	return raw_pressed[key];
}

bool Input::IsRawKeyTriggered(Input::Keys::InputKey key) {
	return raw_triggered[key];
}

bool Input::IsRawKeyReleased(Input::Keys::InputKey key) {
	return raw_released[key];
}

const Input::KeyStatus& Input::GetAllRawPressed() {
	return raw_pressed;
}

const Input::KeyStatus& Input::GetAllRawTriggered() {
	return raw_triggered;
}

const Input::KeyStatus& Input::GetAllRawReleased() {
	return raw_released;
}

Point Input::GetMousePosition() {
	return source->GetMousePosition();
}

void Input::AddRecordingData(Input::RecordingData type, std::string_view data) {
	assert(source);
	source->AddRecordingData(type, data);
}

bool Input::IsRecording() {
	assert(source);
	return source->IsRecording();
}

Input::Source *Input::GetInputSource() {
	assert(source);
	return source.get();
}

Input::KeyStatus Input::GetMask() {
	assert(source);
	return source->GetMask();
}

void Input::SetMask(Input::KeyStatus new_mask) {
	auto& old_mask = source->GetMask();
	old_mask = new_mask;
}

void Input::ResetMask() {
	assert(source);
	SetMask(source->GetMask());
}

void Input::SimulateButtonPress(Input::InputButton button) {
	switch (button) {
		case Input::UP:
		case Input::DOWN:
		case Input::LEFT:
		case Input::RIGHT:
		{
			// Directional movement has its own input handling
			// These buttons need to be simulated on a lower level,
			// or else those movement actions will be overwritten
			auto& cfg = source->GetConfig();
			for (auto& bm : cfg.buttons) {
				if (bm.first == button) {
					source->SimulateKeyPress(bm.second);
					break;
				}
			}
			break;
		}
		default:
			break;
	}
	UpdateButton(button, true);
}

uint32_t Input::AcquireOverlay() {
	uint32_t tok = next_overlay_token++;
	if (next_overlay_token == 0) next_overlay_token = 1;
	const bool was_active = !overlay_stack.empty();
	overlay_stack.push_back(tok);
	if (!was_active) SetOverlayActive(true);
	return tok;
}

void Input::ReleaseOverlay(uint32_t token) {
	if (token == 0) return;
	auto it = std::find(overlay_stack.begin(), overlay_stack.end(), token);
	if (it != overlay_stack.end()) overlay_stack.erase(it);
	if (overlay_stack.empty() && overlay_active) SetOverlayActive(false);
}

void Input::SetOverlayActive(bool active) {
	overlay_active = active;
	overlay_keys.clear();
	if (DisplayUi) {
		DisplayUi->SetOverlayClipboardActive(active);
		DisplayUi->DrainTextInput();
	}
	overlay_clicked = false;
	overlay_non_typing_triggered.reset();
	if (active) {
		ClearNonSystemButtonStates();
	} else {
		ResetKeys();
		raw_pressed = raw_prev;
	}
}

bool Input::IsOverlayActive() {
	return overlay_active;
}

void Input::PushOverlayKey(OverlayKeyEvent ev) {
	if (!overlay_active) return;
	if (overlay_keys.size() < 128) {
		overlay_keys.push_back(ev);
	}
}

void Input::DrainOverlayKeys(std::vector<OverlayKeyEvent>& out) {
	out.clear();
	if (!overlay_active) {
		overlay_keys.clear();
		return;
	}
	out.assign(overlay_keys.begin(), overlay_keys.end());
	overlay_keys.clear();
}

std::string Input::ConsumeOverlayText() {
	if (!overlay_active || !DisplayUi) return {};
	return DisplayUi->DrainTextInput();
}

bool Input::IsNonTypingButtonTriggered(InputButton button) {
	assert(!IsSystemButton(button));
	if (overlay_active) return overlay_non_typing_triggered[button];
	if (!triggered[button]) return false;
	WaitInput(true);
	return true;
}

bool Input::IsOverlayClickTriggered(Point& out_pos) {
	if (!overlay_active || !overlay_clicked) return false;
	out_pos = GetMousePosition();
	return true;
}
