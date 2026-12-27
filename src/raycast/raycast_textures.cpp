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

#include "raycast_view.h"

#include <algorithm>
#include <cmath>
#include "async_handler.h"
#include "cache.h"
#include "filefinder.h"
#include "game_event.h"
#include "game_map.h"
#include "options.h"
#include "player.h"
#include "raycast/raycast_constants.h"
#include "raycast/raycast_math.h"
#include "scene_map.h"
#include "utils.h"

namespace {

bool IsBitmapFullyOpaque(const Bitmap& bmp) {
	if (bmp.bpp() != 4) return false;
	const int w = bmp.GetWidth();
	const int h = bmp.GetHeight();
	const int stride = bmp.pitch() / static_cast<int>(sizeof(uint32_t));
	const auto* px = static_cast<const uint32_t*>(bmp.pixels());
	const uint32_t alpha_mask = 0xFFu << Bitmap::pixel_format.a.shift;
	for (int y = 0; y < h; ++y) {
		const uint32_t* row = px + y * stride;
		for (int x = 0; x < w; ++x) {
			if ((row[x] & alpha_mask) != alpha_mask) {
				return false;
			}
		}
	}
	return true;
}

std::string StripImageExt(std::string_view file_name) {
	std::string result(file_name);
	const std::string lower = Utils::LowerCase(result);
	for (std::string_view ext : FileFinder::IMG_TYPES) {
		if (lower.size() > ext.size() && lower.compare(lower.size() - ext.size(), ext.size(), ext) == 0) {
			result.erase(result.size() - ext.size());
			break;
		}
	}
	return result;
}

} // namespace

RaycastView::CachedTile RaycastView::MakeCachedTile(BitmapRef tex) {
	CachedTile ct;
	if (tex && tex->bpp() == 4) {
		ct.px = static_cast<const uint32_t*>(tex->pixels());
		ct.stride = tex->pitch() / static_cast<int>(sizeof(uint32_t));
		ct.opaque = IsBitmapFullyOpaque(*tex);
		ct.tex = std::move(tex);
	}
	return ct;
}

void RaycastView::BindCachedTile(const CachedTile* ct, const uint32_t*& out_px, int& out_stride, bool& out_opaque, bool empty_opaque) {
	if (ct && ct->px) {
		out_px = ct->px;
		out_stride = ct->stride;
		out_opaque = ct->opaque;
	} else {
		out_px = nullptr;
		out_stride = 0;
		out_opaque = empty_opaque;
	}
}

void RaycastView::EnsureSurface() {
	const int w = Player::screen_width;
	const int h = Player::screen_height;
	if (!surface || surface->GetWidth() != w || surface->GetHeight() != h) {
		surface = Bitmap::Create(w, h, true);
		col_spans.assign(w * kMaxColSpans, {});
		col_span_counts.assign(w, 0);
		inv_denom_table.assign(h, 0.0f);
	}
}

void RaycastView::InvalidateTileCaches() {
	floor_wall_cache.clear();
	upper_cache.clear();
	chipset_lower_cache.clear();
	chipset_upper_cache.clear();
	for (auto& rule : composite_rules) {
		rule.texture.reset();
		for (auto& av : rule.angle_variants) {
			av.texture.reset();
		}
	}
	if (boundary_source == BoundarySource::LowerTileIdx || boundary_source == BoundarySource::MapTile) {
		boundary_dirty = true;
	}
	textures_dirty = true;
}

void RaycastView::RefreshCellTextures(Scene_Map& scene, bool anim_c_changed, bool anim_ab_changed) {
	const bool full_refresh = textures_dirty;
	const bool swaps_active = !tile_swaps.empty();

	for (int y = 0; y < map_h; ++y) {
		for (int x = 0; x < map_w; ++x) {
			CellData& cell = cells[y * map_w + x];

			const bool is_ab = !swaps_active && cell.lower_idx >= 0 && cell.lower_idx < 3;
			const bool is_c = !swaps_active && cell.lower_idx >= 3 && cell.lower_idx < 6;
			const bool update_lower = full_refresh || (is_ab && anim_ab_changed) || (is_c && anim_c_changed);

			if (update_lower) {
				const CachedTile* ltile = swaps_active
					? GetChipsetLowerTexture(GetLowerTileIndex(x, y, cached_lower_subs))
					: GetTileTexture(scene, x, y, 0);
				BindCachedTile(ltile, cell.lower_px, cell.lower_stride, cell.lower_opaque, false);

				if (cell.side_tile_idx < 0) {
					cell.side_px = cell.lower_px;
					cell.side_stride = cell.lower_stride;
					cell.side_opaque = cell.lower_opaque;
				}
			}

			if (!full_refresh) continue;

			if (cell.side_tile_idx >= 0) {
				const CachedTile* stile = GetChipsetLowerTexture(cell.side_tile_idx);
				if (stile && stile->px) {
					BindCachedTile(stile, cell.side_px, cell.side_stride, cell.side_opaque, false);
				} else {
					cell.side_px = cell.lower_px;
					cell.side_stride = cell.lower_stride;
					cell.side_opaque = cell.lower_opaque;
				}
			}

			const bool needs_upper_tex = cell.upper_idx > 0 &&
				(cell.has_extrude || cell.has_ceiling || cell.has_wall_hang || cell.has_floor_flat);
			const CachedTile* utile = needs_upper_tex ? GetTileTexture(scene, x, y, 1) : nullptr;
			BindCachedTile(utile, cell.upper_px, cell.upper_stride, cell.upper_opaque, !needs_upper_tex);

			if (cell.has_extrude) {
				cell.solid_top = cell.upper_opaque ? std::max(cell.floor_h, cell.extrude_top) : cell.floor_h;
			} else {
				cell.solid_top = cell.floor_h;
			}
		}
	}
	textures_dirty = false;
}

void RaycastView::RefreshBoundaryTexture(Scene_Map& scene) {
	boundary_tex.reset();
	boundary_px = nullptr;
	boundary_w = 0;
	boundary_h = 0;
	boundary_stride = 0;

	switch (boundary_source) {
	case BoundarySource::None:
		boundary_dirty = false;
		return;
	case BoundarySource::LowerTileIdx: {
		const CachedTile* ct = GetChipsetLowerTexture(boundary_tile_idx);
		boundary_tex = ct ? ct->tex : nullptr;
		boundary_dirty = (boundary_tex == nullptr);
		break;
	}
	case BoundarySource::MapTile: {
		const CachedTile* ct = GetTileTexture(scene, boundary_map_x, boundary_map_y, 0);
		if (ct && ct->tex) {
			const CachedTile* uct = (default_upper_mode == UpperTileMode::FloorFlat)
				? GetTileTexture(scene, boundary_map_x, boundary_map_y, 1)
				: nullptr;
			if (uct && uct->tex) {
				BitmapRef combined = Bitmap::Create(*ct->tex, ct->tex->GetRect(), true);
				combined->Blit(0, 0, *uct->tex, uct->tex->GetRect(), Opacity::Opaque());
				boundary_tex = std::move(combined);
			} else {
				boundary_tex = ct->tex;
			}
		} else {
			boundary_tex = nullptr;
		}
		boundary_dirty = (boundary_tex == nullptr);
		break;
	}
	case BoundarySource::ImageFile: {
		boundary_tex = LoadAssetBitmap(boundary_image_name, "Picture", boundary_image_transparent);
		const AssetKey key{ boundary_image_name, "Picture", boundary_image_transparent };
		boundary_dirty = (boundary_tex == nullptr &&
			custom_bitmap_cache.find(key) == custom_bitmap_cache.end());
		break;
	}
	}

	if (boundary_tex && boundary_tex->bpp() == 4) {
		boundary_px = static_cast<const uint32_t*>(boundary_tex->pixels());
		boundary_w = boundary_tex->GetWidth();
		boundary_h = boundary_tex->GetHeight();
		boundary_stride = boundary_tex->pitch() / static_cast<int>(sizeof(uint32_t));
	}
}

void RaycastView::RefreshWallEvents(Scene_Map& scene, uint32_t frames, int cam_dir) {
	wall_events.clear();
	const int total = std::max(0, map_w * map_h);
	if (static_cast<int>(wall_event_grid.size()) != total) {
		wall_event_grid.assign(total, -1);
	} else {
		std::fill(wall_event_grid.begin(), wall_event_grid.end(), -1);
	}

	if (total == 0) return;

	auto assign_we_tex = [](WallEvent& we, BitmapRef tex, int sx, int sy, int w, int h, bool allow_opaque, uint8_t opacity) {
		we.texture = std::move(tex);
		we.src_x = sx;
		we.src_y = sy;
		we.w = w;
		we.h = h;
		we.opacity = opacity;
		we.px = static_cast<const uint32_t*>(we.texture->pixels());
		we.stride = we.texture->pitch() / static_cast<int>(sizeof(uint32_t));
		we.opaque = allow_opaque && (opacity == 255) && IsBitmapFullyOpaque(*we.texture);
	};

	const bool loop_h = Game_Map::LoopHorizontal();
	const bool loop_v = Game_Map::LoopVertical();
	for (auto& ev : Game_Map::GetEvents()) {
		if (!ev.IsActive() || !ev.GetActivePage()) continue;
		WallEventKind kind;
		const auto name = ev.GetName();
		if (name == "[WALL]") kind = WallEventKind::SolidTile;
		else if (name == "[WALL_D]") kind = WallEventKind::Door;
		else if (name == "[WALL_S]") kind = WallEventKind::SolidSprite;
		else continue;

		const int ex = loop_h ? Game_Map::RoundX(ev.GetX()) : ev.GetX();
		const int ey = loop_v ? Game_Map::RoundY(ev.GetY()) : ev.GetY();
		if (ex < 0 || ex >= map_w || ey < 0 || ey >= map_h) continue;

		WallEvent we;
		we.x = ex;
		we.y = ey;
		we.event_id = ev.GetId();
		we.kind = kind;
		we.is_solid = (kind == WallEventKind::Door) ? !ev.GetThrough() : true;

		if (const SpriteOverride* ov = FindEventSpriteOverride(we.event_id)) {
			we.has_override = true;
			if (ov->has_world_height) {
				we.world_height = ov->world_height;
			}
			if (ov->visible) {
				ResolvedSprite rs;
				if (ResolveSpriteOverride(*ov, ev.GetFacing(), ev.GetAnimFrame(), frames, rs)) {
					assign_we_tex(we, std::move(rs.texture), rs.src_x, rs.src_y, rs.src_w, rs.src_h, !ov->transparent, rs.opacity);
				}
			}
		} else {
			if (BitmapRef tex = scene.GetEventSprite(we.event_id, cam_dir, false); tex && tex->bpp() == 4) {
				const int tw = tex->GetWidth();
				const int th = tex->GetHeight();
				assign_we_tex(we, std::move(tex), 0, 0, tw, th, true, 255);
			}
		}

		const int idx = static_cast<int>(wall_events.size());
		wall_events.push_back(std::move(we));
		wall_event_grid[ey * map_w + ex] = idx;
	}
}

const RaycastView::CachedTile* RaycastView::GetTileTexture(Scene_Map& scene, int x, int y, int layer) {
	if (!IsValidCell(x, y)) return nullptr;
	const int rx = WrapCellX(x);
	const int ry = WrapCellY(y);
	const uint32_t key = scene.GetTileCacheKey(rx, ry, layer);
	if (key == 0) return nullptr;

	auto& cache = (layer == 0) ? floor_wall_cache : upper_cache;
	auto it = cache.find(key);
	if (it != cache.end()) return &it->second;

	CachedTile ct = MakeCachedTile(scene.RenderTile(rx, ry, layer));
	auto [ins, _] = cache.emplace(key, std::move(ct));
	return &ins->second;
}

const RaycastView::CachedTile* RaycastView::ExtractChipsetTile(int col, int row, std::unordered_map<int, CachedTile>& cache, int key) {
	const auto name = Game_Map::GetChipsetName();
	if (name.empty()) return nullptr;
	if (!AsyncHandler::RequestFile("ChipSet", name)->IsReady()) return nullptr;
	BitmapRef chipset = Cache::Chipset(name);
	if (!chipset || chipset->bpp() != 4) return nullptr;

	const Rect src_rect(col * TILE_SIZE, row * TILE_SIZE, TILE_SIZE, TILE_SIZE);
	if (src_rect.x + src_rect.width > chipset->GetWidth() || src_rect.y + src_rect.height > chipset->GetHeight()) return nullptr;

	BitmapRef dst = Bitmap::Create(TILE_SIZE, TILE_SIZE, true);
	dst->Clear();
	if (cached_tone != Tone()) {
		dst->ToneBlit(0, 0, *chipset, src_rect, cached_tone, Opacity::Opaque());
	} else {
		dst->BlitFast(0, 0, *chipset, src_rect, Opacity::Opaque());
	}

	auto [ins, _] = cache.emplace(key, MakeCachedTile(std::move(dst)));
	return &ins->second;
}

const RaycastView::CachedTile* RaycastView::GetChipsetLowerTexture(int lower_idx) {
	if (lower_idx < 0 || lower_idx >= 162) return nullptr;
	if (auto it = chipset_lower_cache.find(lower_idx); it != chipset_lower_cache.end()) return &it->second;

	int col = 0, row = 0;
	if (lower_idx >= 18) {
		const int id = lower_idx - 18;
		if (id < 96) { col = 12 + id % 6; row = id / 6; }
		else { col = 18 + (id - 96) % 6; row = (id - 96) / 6; }
	} else if (lower_idx >= 6) {
		const int block = lower_idx - 6;
		if (block < 4) { col = (block % 2) * 3; row = 8 + (block / 2) * 4; }
		else { col = 6 + (block % 2) * 3; row = ((block - 4) / 2) * 4; }
	} else if (lower_idx >= 3) {
		col = 3 + (lower_idx - 3);
		row = 4;
	} else {
		col = (lower_idx == 1) ? 3 : 0;
		row = (lower_idx == 2) ? 4 : 0;
	}

	return ExtractChipsetTile(col, row, chipset_lower_cache, lower_idx);
}

const RaycastView::CachedTile* RaycastView::GetChipsetUpperTexture(int upper_idx) {
	if (upper_idx <= 0 || upper_idx >= 144) return nullptr;
	if (auto it = chipset_upper_cache.find(upper_idx); it != chipset_upper_cache.end()) return &it->second;

	int col = 0, row = 0;
	if (upper_idx < 48) { col = 18 + upper_idx % 6; row = 8 + upper_idx / 6; }
	else { col = 24 + (upper_idx - 48) % 6; row = (upper_idx - 48) / 6; }

	return ExtractChipsetTile(col, row, chipset_upper_cache, upper_idx);
}

BitmapRef RaycastView::StitchCompositeBitmap(const std::vector<int>& tiles, int cols, int rows, int rotate_deg) {
	if (cols <= 0 || rows <= 0 || static_cast<int>(tiles.size()) < cols * rows) {
		return nullptr;
	}
	const auto chipset_name = Game_Map::GetChipsetName();
	if (chipset_name.empty()) return nullptr;
	if (!AsyncHandler::RequestFile("ChipSet", chipset_name)->IsReady()) return nullptr;

	BitmapRef chipset = Cache::Chipset(chipset_name);
	if (!chipset || chipset->bpp() != 4) return nullptr;

	const int src_w = cols * TILE_SIZE;
	const int src_h = rows * TILE_SIZE;
	BitmapRef stitched = Bitmap::Create(src_w, src_h, true);
	stitched->Clear();

	for (int r = 0; r < rows; ++r) {
		for (int c = 0; c < cols; ++c) {
			const int tile_idx = tiles[r * cols + c];
			if (tile_idx <= 0) continue;
			const CachedTile* ct = GetChipsetUpperTexture(tile_idx);
			if (!ct || !ct->tex) continue;
			stitched->BlitFast(c * TILE_SIZE, r * TILE_SIZE, *ct->tex, ct->tex->GetRect(), Opacity::Opaque());
		}
	}

	const int rot = ((rotate_deg % 360) + 360) % 360;
	if (rot == 0) {
		return stitched;
	}

	const int dst_w = (rot == 90 || rot == 270) ? src_h : src_w;
	const int dst_h = (rot == 90 || rot == 270) ? src_w : src_h;
	BitmapRef rotated = Bitmap::Create(dst_w, dst_h, true);
	rotated->Clear();

	const int s_stride = stitched->pitch() / static_cast<int>(sizeof(uint32_t));
	const int d_stride = rotated->pitch() / static_cast<int>(sizeof(uint32_t));
	const auto* s_px = static_cast<const uint32_t*>(stitched->pixels());
	auto* d_px = static_cast<uint32_t*>(rotated->pixels());

	for (int y = 0; y < src_h; ++y) {
		for (int x = 0; x < src_w; ++x) {
			int dx = x;
			int dy = y;
			if (rot == 90) {
				dx = src_h - 1 - y;
				dy = x;
			} else if (rot == 180) {
				dx = src_w - 1 - x;
				dy = src_h - 1 - y;
			} else if (rot == 270) {
				dx = y;
				dy = src_w - 1 - x;
			}
			d_px[dy * d_stride + dx] = s_px[y * s_stride + x];
		}
	}

	return rotated;
}

BitmapRef RaycastView::GetCompositeTexture(size_t rule_idx) {
	if (rule_idx >= composite_rules.size()) return nullptr;
	CompositeRule& rule = composite_rules[rule_idx];
	if (rule.texture) return rule.texture;

	rule.texture = StitchCompositeBitmap(rule.tiles, rule.cols, rule.rows, rule.rotate_deg);
	return rule.texture;
}

BitmapRef RaycastView::GetCompositeAngleTexture(size_t rule_idx, int angle_idx) {
	if (rule_idx >= composite_rules.size()) return nullptr;
	CompositeRule& rule = composite_rules[rule_idx];
	if (angle_idx < 0 || angle_idx >= static_cast<int>(rule.angle_variants.size())) {
		return GetCompositeTexture(rule_idx);
	}

	CompositeAngleVariant& av = rule.angle_variants[angle_idx];
	if (!av.visible) return nullptr;

	if (!av.tiles.empty()) {
		if (!av.texture) {
			av.texture = StitchCompositeBitmap(av.tiles, av.cols, av.rows, av.rotate_deg);
		}
		return av.texture;
	}

	if (av.rotate_deg != rule.rotate_deg) {
		if (!av.texture) {
			av.texture = StitchCompositeBitmap(rule.tiles, rule.cols, rule.rows, av.rotate_deg);
		}
		return av.texture;
	}

	return GetCompositeTexture(rule_idx);
}

BitmapRef RaycastView::LoadAssetBitmap(const std::string& path, const char* default_folder, bool transparent) {
	if (path.empty()) return nullptr;

	const AssetKey key{ path, default_folder ? std::string(default_folder) : std::string(), transparent };
	if (auto it = custom_bitmap_cache.find(key); it != custom_bitmap_cache.end()) {
		return it->second;
	}

	const bool has_slash = (path.find('/') != std::string::npos || path.find('\\') != std::string::npos);
	const std::string stripped = StripImageExt(path);
	if (stripped.empty()) {
		custom_bitmap_cache.emplace(key, nullptr);
		return nullptr;
	}

	BitmapRef bmp;
	if (has_slash) {
		FileRequestAsync* req = AsyncHandler::RequestFile(stripped);
		req->SetGraphicFile(true);
		req->Start();
		if (!req->IsReady()) return nullptr;
		bmp = Cache::DynRpgAsset(stripped, transparent);
	} else {
		const bool in_default = !FileFinder::FindImage(default_folder, stripped).empty();
		const bool in_root = !in_default && !FileFinder::FindImage(".", stripped).empty();
		if (in_root) {
			FileRequestAsync* req = AsyncHandler::RequestFile(".", stripped);
			req->SetGraphicFile(true);
			req->Start();
			if (!req->IsReady()) return nullptr;
			bmp = Cache::DynRpgAsset(stripped, transparent);
		} else {
			FileRequestAsync* req = AsyncHandler::RequestFile(default_folder, stripped);
			req->SetGraphicFile(true);
			req->Start();
			if (!req->IsReady()) return nullptr;

			const std::string_view folder(default_folder);
			if (folder == "Panorama") bmp = Cache::Panorama(stripped);
			else if (folder == "CharSet") bmp = Cache::Charset(stripped);
			else bmp = Cache::Picture(stripped, transparent);
		}
	}

	custom_bitmap_cache.emplace(key, bmp);
	return bmp;
}

BitmapRef RaycastView::GetBackgroundBitmap(bool& out_is_map_parallax) {
	if (!bg_image_name.empty()) {
		out_is_map_parallax = false;
		return LoadAssetBitmap(bg_image_name, "Panorama", false);
	}
	if (!use_map_parallax) {
		out_is_map_parallax = false;
		return nullptr;
	}

	out_is_map_parallax = true;
	const std::string pan_name = Game_Map::Parallax::GetName();
	if (pan_name.empty()) return nullptr;

	FileRequestAsync* req = AsyncHandler::RequestFile("Panorama", pan_name);
	req->SetGraphicFile(true);
	if (!req->IsReady()) return nullptr;
	return Cache::Panorama(pan_name);
}

const RaycastView::SpriteOverride* RaycastView::FindEventSpriteOverride(int event_id) const {
	if (auto it = event_overrides.find(event_id); it != event_overrides.end()) {
		return &it->second;
	}
	for (const auto& [tag, ov] : sprite_overrides) {
		if (ov.event_id == event_id) {
			return &ov;
		}
	}
	return nullptr;
}

bool RaycastView::ResolveSpriteOverride(const SpriteOverride& ov, int facing, int anim_frame,
	uint32_t frames, ResolvedSprite& out) {
	BitmapRef bmp = LoadAssetBitmap(ov.filename, "Picture", ov.transparent);
	if (!bmp || bmp->bpp() != 4) return false;

	const int bw = bmp->GetWidth();
	const int bh = bmp->GetHeight();
	const int cols = std::max(1, ov.angles);
	const int rows = std::max(1, ov.frames);

	const int fw = (ov.frame_width > 0) ? ov.frame_width : std::max(1, bw / cols);
	const int fh = (ov.frame_height > 0) ? ov.frame_height : std::max(1, bh / rows);

	int angle_idx = 0;
	if (cols > 1) {
		const float ev_angle = ov.follow_facing ? Raycast::DirectionToAngle(facing) : 0.0f;
		const float diff = ov.reverse_angles ? (cam_angle - ev_angle) : (ev_angle - cam_angle);
		const float rel = Raycast::NormalizeAngle(diff + ov.angle_offset_deg * Raycast::kDegToRad);
		angle_idx = static_cast<int>(std::floor((rel / Raycast::kTwoPi) * static_cast<float>(cols) + 0.5f)) % cols;
	}

	int frame_idx = 0;
	if (rows > 1) {
		if (ov.anim_speed > 0) {
			frame_idx = static_cast<int>((frames / static_cast<uint32_t>(ov.anim_speed)) % static_cast<uint32_t>(rows));
		} else {
			int af = anim_frame;
			if (rows == 3 && af >= lcf::rpg::EventPage::Frame_middle2) {
				af = lcf::rpg::EventPage::Frame_middle;
			}
			frame_idx = Utils::Clamp(af, 0, rows - 1);
		}
	}

	const int sx = angle_idx * fw;
	const int sy = frame_idx * fh;
	if (sx >= bw || sy >= bh) return false;

	out.texture = std::move(bmp);
	out.src_x = sx;
	out.src_y = sy;
	out.src_w = std::min(fw, bw - sx);
	out.src_h = std::min(fh, bh - sy);
	out.opacity = static_cast<uint8_t>(Utils::Clamp(ov.opacity, 0, 255));
	return out.src_w > 0 && out.src_h > 0;
}
