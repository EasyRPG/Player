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
#include "dynrpg_darkness.h"

#include <algorithm>
#include <map>
#include <memory>
#include <sstream>
#include <string>

#include "async_handler.h"
#include "bitmap.h"
#include "cache.h"
#include "drawable.h"
#include "drawable_mgr.h"
#include "game_battle.h"
#include "game_map.h"
#include "game_pictures.h"
#include "game_variables.h"
#include "main_data.h"
#include "player.h"
#include "sprite_picture.h"
#include "utils.h"

namespace {

constexpr int darkness_pic_id = 50;

struct Light {
	bool fixed = false;
	int x = 0;
	int y = 0;
	int width = 128;
	int height = 128;
};

class DarknessOverlay final : public Drawable {
public:
	DarknessOverlay();
	~DarknessOverlay() override = default;

	void Update();
	void Draw(Bitmap& dst) override;

	void EnsureTextures();
	void CutLight8Bit(int x, int y, int srcx, int srcy, int wi, int hi);

	std::map<std::string, Light> lights;

private:
	void OnBlackReady(FileRequestResult* result);
	void OnLightReady(FileRequestResult* result);

	BitmapRef black_src_bmp;
	BitmapRef light_bmp;
	BitmapRef black_bmp;
	BitmapRef toned_bmp;

	FileRequestBinding black_request_id;
	FileRequestBinding light_request_id;
	bool textures_requested = false;
};

std::unique_ptr<DarknessOverlay> overlay;

DarknessOverlay::DarknessOverlay() :
	Drawable(Priority_PictureOld + darkness_pic_id, Drawable::Flags::Shared)
{
	DrawableMgr::Register(this);
}

void DarknessOverlay::EnsureTextures() {
	if (textures_requested) {
		return;
	}
	textures_requested = true;

	FileRequestAsync* black_req = AsyncHandler::RequestFile("Picture", "black");
	black_req->SetGraphicFile(true);
	black_request_id = black_req->Bind(&DarknessOverlay::OnBlackReady, this);
	black_req->Start();

	FileRequestAsync* light_req = AsyncHandler::RequestFile("Picture", "lightB");
	light_req->SetGraphicFile(true);
	light_request_id = light_req->Bind(&DarknessOverlay::OnLightReady, this);
	light_req->Start();
}

void DarknessOverlay::OnBlackReady(FileRequestResult* result) {
	black_src_bmp = Cache::Picture(result->file, true);
}

void DarknessOverlay::OnLightReady(FileRequestResult* result) {
	light_bmp = Cache::Picture(result->file, true);
}

void DarknessOverlay::CutLight8Bit(int x, int y, int srcx, int srcy, int wi, int hi) {
	// Original DynRPG lightB.png has palette index 1 at the outer corners
	// (skipped via maskColor = 1), index 0 inside the circle (cutout),
	// and optional non-mask indices for inner glow tinting.
	const Color corner = light_bmp->GetColorAt(0, 0);

	uint32_t* dst_pixels = reinterpret_cast<uint32_t*>(black_bmp->pixels());
	const uint32_t* src_pixels = reinterpret_cast<const uint32_t*>(light_bmp->pixels());
	const int dst_stride = black_bmp->pitch() / sizeof(uint32_t);
	const int src_stride = light_bmp->pitch() / sizeof(uint32_t);

	for (int row = 0; row < hi; ++row) {
		uint32_t* drow = dst_pixels + (y + row) * dst_stride + x;
		const uint32_t* srow = src_pixels + (srcy + row) * src_stride + srcx;

		for (int col = 0; col < wi; ++col) {
			uint8_t r, g, b, a;
			Bitmap::pixel_format.uint32_to_rgba(srow[col], r, g, b, a);

			if (a == 0) {
				// Palette index 0 -> cut transparent hole in black_bmp
				drow[col] = 0;
			} else if (r != corner.red || g != corner.green || b != corner.blue) {
				// Non-mask color inside the circle -> copy glow pixel
				drow[col] = srow[col];
			}
		}
	}
}

void DarknessOverlay::Update() {
	const Game_Pictures::Picture* pic = Main_Data::game_pictures->GetPicturePtr(darkness_pic_id);
	if (!pic || !pic->Exists() || !pic->sprite) {
		return;
	}

	EnsureTextures();
	SetZ(pic->sprite->GetZ() + 1);
}

void DarknessOverlay::Draw(Bitmap& dst) {
	const Game_Pictures::Picture* pic = Main_Data::game_pictures->GetPicturePtr(darkness_pic_id);
	if (!pic || !pic->Exists() || !pic->sprite) {
		return;
	}

	if (Game_Battle::IsBattleRunning() ? !pic->IsOnBattle() : !pic->IsOnMap()) {
		return;
	}

	EnsureTextures();
	if (!light_bmp) {
		return;
	}

	const int w = dst.GetWidth();
	const int h = dst.GetHeight();

	if (!black_bmp || black_bmp->GetWidth() != w || black_bmp->GetHeight() != h) {
		black_bmp = Bitmap::Create(w, h, true);
		toned_bmp = Bitmap::Create(w, h, true);
	}

	// Reset the overlay canvas each frame
	if (black_src_bmp) {
		black_bmp->TiledBlit(0, 0, black_src_bmp->GetRect(), *black_src_bmp, black_bmp->GetRect(), Opacity::Opaque(), Bitmap::BlendMode::NormalWithoutAlpha);
	} else {
		black_bmp->Fill(Color(0, 0, 0, 255));
	}

	const int cam_x = Game_Map::GetDisplayX() / TILE_SIZE;
	const int cam_y = Game_Map::GetDisplayY() / TILE_SIZE;
	const int light_w = light_bmp->GetWidth();
	const int light_h = light_bmp->GetHeight();
	const Color corner = light_bmp->GetColorAt(0, 0);
	const bool is_alpha_mask = (corner.alpha == 0);

	for (const auto& [tag, l] : lights) {
		int x = 0;
		int y = 0;

		if (l.fixed) {
			x = l.x - cam_x;
			y = l.y - cam_y;
		} else {
			x = Main_Data::game_variables->Get(l.x) - (light_w / 2);
			y = Main_Data::game_variables->Get(l.y) - (light_h / 2 + 16);
		}

		if (Player::game_config.fake_resolution.Get()) {
			x += Player::menu_offset_x;
			y += Player::menu_offset_y;
		}

		int srcx = 0;
		int srcy = 0;
		int wi = light_w;
		int hi = light_h;

		if (x < 0) {
			srcx -= x;
			wi += x;
			x = 0;
		}
		if (x + wi > w) {
			wi = w - x;
		}
		if (y < 0) {
			srcy -= y;
			hi += y;
			y = 0;
		}
		if (y + hi > h) {
			hi = h - y;
		}

		if (wi <= 0 || hi <= 0) {
			continue;
		}

		if (is_alpha_mask) {
			// Modern 32-bit PNG where outer corners are alpha=0 and circle has alpha>0
			black_bmp->Blit(x, y, *light_bmp, Rect(srcx, srcy, wi, hi), Opacity::Opaque(), Bitmap::BlendMode::DstOut);
		} else {
			// Legacy 8-bit indexed lightB.png with mask color at outer corners
			CutLight8Bit(x, y, srcx, srcy, wi, hi);
		}
	}

	// Distance-based darkness fade and red tint around tile (66, 22)
	int xval = Main_Data::game_variables->Get(41) - 66;
	int yval = Main_Data::game_variables->Get(42) - 22;
	xval = Utils::Clamp((xval * xval + yval * yval) * 4, 64, 255);

	// Convert DynRPG ColorControl red (255 - xval, 100 = neutral) to EasyRPG Tone (128 = neutral)
	int red_tone = Utils::Clamp((255 - xval) * 128 / 100, 0, 255);
	Tone tone(red_tone, 128, 128, 128);

	if (tone != Tone()) {
		toned_bmp->Clear();
		toned_bmp->ToneBlit(0, 0, *black_bmp, black_bmp->GetRect(), tone, Opacity::Opaque());
		dst.Blit(0, 0, *toned_bmp, toned_bmp->GetRect(), Opacity(xval));
	} else {
		dst.Blit(0, 0, *black_bmp, black_bmp->GetRect(), Opacity(xval));
	}
}

} // namespace

DynRpg::Darkness::Darkness(Game_DynRpg& instance) :
	DynRpgPlugin("Darkness", instance)
{
	overlay = std::make_unique<DarknessOverlay>();
}

DynRpg::Darkness::~Darkness() {
	overlay.reset();
}

bool DynRpg::Darkness::Invoke(std::string_view func, dyn_arg_list args, bool&, Game_Interpreter*) {
	if (func == "new_light") {
		bool okay = false;
		std::string tag;
		int x = 0;
		int y = 0;
		int fixed = 0;

		std::tie(tag, x, y, fixed) = DynRpg::ParseArgs<std::string, int, int, int>("new_light", args, &okay);
		if (!okay) {
			return true;
		}

		Light item;
		item.fixed = (fixed != 0);
		item.x = x;
		item.y = y;

		if (args.size() >= 6) {
			auto [w, h] = DynRpg::ParseArgs<int, int>("new_light", args.subspan(4), &okay);
			if (okay) {
				item.width = w;
				item.height = h;
			}
		}

		overlay->lights[tag] = item;
		return true;
	}

	return false;
}

void DynRpg::Darkness::Update() {
	if (overlay) {
		overlay->Update();
	}
}

void DynRpg::Darkness::Load(const std::vector<uint8_t>& in_buffer) {
	if (!overlay) {
		return;
	}

	overlay->lights.clear();

	std::string str(reinterpret_cast<const char*>(in_buffer.data()), in_buffer.size());
	std::stringstream ss(str);
	std::string line;

	while (Utils::ReadLine(ss, line)) {
		if (line.empty()) {
			continue;
		}

		auto tokens = Utils::Tokenize(line, [](char32_t c) { return c == ','; });
		if (tokens.size() < 4) {
			continue;
		}

		Light item;
		item.x = atoi(tokens[1].c_str());
		item.y = atoi(tokens[2].c_str());
		item.fixed = (atoi(tokens[3].c_str()) != 0);
		if (tokens.size() >= 6) {
			item.width = atoi(tokens[4].c_str());
			item.height = atoi(tokens[5].c_str());
		}
		overlay->lights[tokens[0]] = item;
	}
}

std::vector<uint8_t> DynRpg::Darkness::Save() {
	std::vector<uint8_t> save_data;
	if (!overlay) {
		return save_data;
	}

	std::stringstream ss;
	for (const auto& [tag, l] : overlay->lights) {
		ss << tag << "," << l.x << "," << l.y << "," << (l.fixed ? 1 : 0)
		   << "," << l.width << "," << l.height << "\n";
	}

	std::string s = ss.str();
	save_data.assign(s.begin(), s.end());
	return save_data;
}
