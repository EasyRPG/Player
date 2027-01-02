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

#ifndef EP_PICTURE_SPRITE_H
#define EP_PICTURE_SPRITE_H

#include "sprite.h"

class Bitmap;

/**
 * Sprite picture class.
 */
class Sprite_Picture : public Sprite {
public:
	/**
	 * Constructor.
	 *
	 * @param pic_id the picture id
	 */
	Sprite_Picture(int pic_id, Drawable::Flags flags = Drawable::Flags::Default);

	/**
	 * Synchronize the Picture state with the Sprite state.
	 * Called by Draw automatically. Use this when an event command requires
	 * the current state of a Picture without waiting for a repaint.
	 *
	 * @return true when the sprite will draw something, false when e.g. not used on the current map
	 */
	struct VisualState {
		int x = 0;
		int y = 0;
		double zoom_x = 1.0;
		double zoom_y = 1.0;
		int top_trans = 0;
		int bottom_trans = 0;
		int red = 100;
		int green = 100;
		int blue = 100;
		int saturation = 100;
		int effect_mode = 0;
		double rotation = 0.0;
		int waver = 0;
		int waver_depth = 0;
		bool flip_x = false;
		bool flip_y = false;
		int blend_mode = 0;
		bool affected_by_tint = false;
		bool affected_by_flash = false;
		bool affected_by_shake = false;
		bool fixed_to_map = false;
	};

	static Rect CalcSpritesheetRect(int img_w, int img_h, int cols, int rows, int frame);
	static bool HasBottomTransFeature();
	static bool ApplyVisualState(Sprite& sprite, const VisualState& vs);
	bool RefreshPictureState();

	void Draw(Bitmap& dst) override;

	void OnPictureShow();

	/** @return Width of a single spritesheet frame or the entire width if the picture has no spritesheet */
	int GetFrameWidth() const;

	/** @return Height of a single spritesheet frame or the entire width if the picture has no spritesheet */
	int GetFrameHeight() const;

	int GetPictureId() const;

	void SetPictureId(int pic_id);

private:
	int last_spritesheet_frame = -1;
	int pic_id = 0;
	const bool feature_spritesheet = false;
	const bool feature_priority_layers = false;
	const bool feature_bottom_trans = false;
};

inline int Sprite_Picture::GetPictureId() const {
	return pic_id;
}

inline void Sprite_Picture::SetPictureId(int pic_id) {
	this->pic_id = pic_id;
	OnPictureShow();
}

#endif
