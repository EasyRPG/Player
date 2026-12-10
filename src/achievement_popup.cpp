#include "achievement_popup.h"
#include <memory>
#include "bitmap.h"
#include "font.h"
#include "output.h"
#include "window_base.h"

// ≪ Section Index ≫
// Popup State
// Popup Window
// Animation
// Popup Controls

namespace AchievementPopup {
	namespace {

		// ≪ Popup State ≫

		constexpr int POPUP_WIDTH = 304;
		constexpr int POPUP_HEIGHT = 64;
		constexpr int BADGE_SIZE = 40;
		constexpr int POPUP_VISIBLE_X = 8;
		constexpr int POPUP_Y = 8;
		constexpr int POPUP_HIDDEN_X = -POPUP_WIDTH;

		// Durations in game frames | display = 3 seconds at 60 FPS

		constexpr int SLIDE_IN_FRAMES = 20;
		constexpr int DISPLAY_FRAMES = 180;
		constexpr int SLIDE_OUT_FRAMES = 20;

		enum class PopupState {
			Hidden,
			SlidingIn,
			Visible,
			SlidingOut
		};

		PopupData current_popup;
		std::unique_ptr<Window_Base> popup_window;
		PopupState popup_state = PopupState::Hidden;
		int animation_frame = 0;

		// ≪ Popup Window ≫

		void CreatePopupWindow() {
			const auto& badge = current_popup.badge;
			popup_window = std::make_unique<Window_Base>(POPUP_HIDDEN_X, POPUP_Y, POPUP_WIDTH, POPUP_HEIGHT);
			popup_window->SetContents(Bitmap::Create(POPUP_WIDTH - 16, POPUP_HEIGHT - 16));
			popup_window->SetActive(false);

			const auto contents = popup_window->GetContents();
			contents->Clear();

			int text_x = 4;
			if (badge) {
				const int badge_y = (contents->GetHeight() - BADGE_SIZE) / 2;
				contents->StretchBlit(Rect(4, badge_y, BADGE_SIZE, BADGE_SIZE),
					*badge, badge->GetRect(), Opacity::Opaque());
				text_x += BADGE_SIZE + 8;
			}

			contents->TextDraw(text_x, 2, Font::ColorDefault, "Achievement Unlocked:");
			contents->TextDraw(text_x, 22, 1, current_popup.title);
		}

		void DestroyPopup() {
			popup_window.reset();
			current_popup = PopupData{};
			popup_state = PopupState::Hidden;
			animation_frame = 0;
		}

		// ≪ Animation ≫

		int Interpolate(int start, int end, int frame, int total_frames) {
			if (total_frames <= 0) {
				return end;
			}
			if (frame <= 0) {
				return start;
			}
			if (frame >= total_frames) {
				return end;
			}

			return start + ((end - start) * frame) / total_frames;
		}

	} // namespace

	void Update() {
		if (!popup_window) {
			return;
		}

		popup_window->Update();

		switch (popup_state) {
		case PopupState::SlidingIn: {
			++animation_frame;
			const int x = Interpolate(POPUP_HIDDEN_X, POPUP_VISIBLE_X, animation_frame, SLIDE_IN_FRAMES);
			popup_window->SetX(x);

			if (animation_frame >= SLIDE_IN_FRAMES) {
				popup_window->SetX(POPUP_VISIBLE_X);
				popup_state = PopupState::Visible;
				animation_frame = 0;
			}
			break;
		}

		case PopupState::Visible: {
			++animation_frame;
			if (animation_frame >= DISPLAY_FRAMES) {
				popup_state = PopupState::SlidingOut;
				animation_frame = 0;
			}
			break;
		}

		case PopupState::SlidingOut: {
			++animation_frame;
			const int x = Interpolate(POPUP_VISIBLE_X, POPUP_HIDDEN_X, animation_frame, SLIDE_OUT_FRAMES);
			popup_window->SetX(x);

			if (animation_frame >= SLIDE_OUT_FRAMES) {
				DestroyPopup();
			}
			break;
		}

		case PopupState::Hidden:
		default:
			break;
		}
	}

	// ≪ Popup Controls ≫

	void Show(const PopupData& popup) {
		current_popup = popup;
		CreatePopupWindow();
		popup_state = PopupState::SlidingIn;
		animation_frame = 0;

		Output::Debug(
			"Achievement popup shown: ID={} | {}",
			current_popup.achievement_id,
			current_popup.title
		);
	}

	void Draw() {

		// Window_Base draws through the Drawable system

	}

	void Reset() {
		DestroyPopup();
	}

	bool IsVisible() {
		return popup_window != nullptr;
	}

} // namespace AchievementPopup
