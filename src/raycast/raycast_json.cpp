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
#include <cstdlib>
#include <vector>
#include "output.h"
#include "raycast/raycast_constants.h"
#include "raycast/raycast_math.h"
#include "utils.h"

#ifdef HAVE_NLOHMANN_JSON
#include "json_helper.h"
#include <nlohmann/json.hpp>

namespace {

bool ParseJsonFloat(const nlohmann::ordered_json& obj, const char* key, float& out) {
	auto it = obj.find(key);
	if (it != obj.end() && it->is_number()) {
		out = static_cast<float>(it->get<double>());
		return true;
	}
	return false;
}

bool ParseJsonInt(const nlohmann::ordered_json& obj, const char* key, int& out) {
	auto it = obj.find(key);
	if (it != obj.end() && it->is_number()) {
		out = it->get<int>();
		return true;
	}
	return false;
}

bool ParseJsonBool(const nlohmann::ordered_json& obj, const char* key, bool& out) {
	auto it = obj.find(key);
	if (it != obj.end() && it->is_boolean()) {
		out = it->get<bool>();
		return true;
	}
	return false;
}

bool ParseJsonString(const nlohmann::ordered_json& obj, const char* key, std::string& out) {
	auto it = obj.find(key);
	if (it != obj.end() && it->is_string()) {
		out = it->get<std::string>();
		return true;
	}
	return false;
}

void ParseJsonColor(const nlohmann::ordered_json& obj, Color& out, bool read_alpha) {
	auto col = obj.find("color");
	if (col == obj.end() || !col->is_array() || col->size() < 3) {
		return;
	}
	const uint8_t r = static_cast<uint8_t>(Utils::Clamp((*col)[0].get<int>(), 0, 255));
	const uint8_t g = static_cast<uint8_t>(Utils::Clamp((*col)[1].get<int>(), 0, 255));
	const uint8_t b = static_cast<uint8_t>(Utils::Clamp((*col)[2].get<int>(), 0, 255));
	const uint8_t a = (read_alpha && col->size() >= 4)
		? static_cast<uint8_t>(Utils::Clamp((*col)[3].get<int>(), 0, 255))
		: 255;
	out = Color(r, g, b, a);
}

uint8_t ParseFaceMask(const nlohmann::ordered_json& val) {
	if (val.is_string()) {
		const std::string s = Utils::LowerCase(val.get<std::string>());
		if (s == "north" || s == "n") return Raycast::kFaceNorth;
		if (s == "south" || s == "s") return Raycast::kFaceSouth;
		if (s == "east" || s == "e") return Raycast::kFaceEast;
		if (s == "west" || s == "w") return Raycast::kFaceWest;
		return Raycast::kFaceAll;
	}
	if (val.is_array()) {
		uint8_t mask = 0;
		for (const auto& item : val) {
			if (item.is_string()) {
				mask |= ParseFaceMask(item);
			}
		}
		return mask ? mask : Raycast::kFaceAll;
	}
	return Raycast::kFaceAll;
}

RaycastView::UpperTileMode ParseUpperTileMode(std::string_view s) {
	const std::string lower = Utils::LowerCase(s);
	if (lower == "billboard") return RaycastView::UpperTileMode::Billboard;
	if (lower == "extrude" || lower == "wall") return RaycastView::UpperTileMode::Extrude;
	if (lower == "ceiling" || lower == "roof") return RaycastView::UpperTileMode::Ceiling;
	if (lower == "wall_hang" || lower == "hang" || lower == "decal" || lower == "wall_overlay") {
		return RaycastView::UpperTileMode::WallHang;
	}
	if (lower == "floor_flat" || lower == "flat" || lower == "floor" || lower == "carpet") {
		return RaycastView::UpperTileMode::FloorFlat;
	}
	if (lower == "skip" || lower == "none") return RaycastView::UpperTileMode::Skip;
	return RaycastView::UpperTileMode::Auto;
}

} // namespace
#endif // HAVE_NLOHMANN_JSON

bool RaycastView::ApplyJsonConfig(std::string_view json_str) {
#ifdef HAVE_NLOHMANN_JSON
	auto parsed = Json_Helper::Parse(json_str);
	if (!parsed || !parsed->is_object()) {
		Output::Warning("RaycastView: Invalid JSON config");
		return false;
	}
	return ApplyJsonConfig(&(*parsed));
#else
	(void)json_str;
	Output::Warning("RaycastView: JSON support is not compiled in");
	return false;
#endif
}

#ifdef HAVE_NLOHMANN_JSON
bool RaycastView::ApplyJsonConfig(const void* ordered_json_ptr) {
	if (!ordered_json_ptr) {
		return false;
	}
	const auto& root = *static_cast<const nlohmann::ordered_json*>(ordered_json_ptr);
	if (!root.is_object()) {
		return false;
	}

	if (auto it = root.find("sky_mode"); it != root.end()) {
		if (it->is_string()) {
			const std::string s = Utils::LowerCase(it->get<std::string>());
			if (s == "perspective") sky_mode = kSkyModePerspective;
			else if (s == "flat") sky_mode = kSkyModeFlat;
		} else if (it->is_number()) {
			SetSkyMode(it->get<int>());
		}
	}

	if (ParseJsonFloat(root, "sky_height", sky_height)) {
		sky_height = std::max(0.5f, sky_height);
	}

	float step_h = max_step_height;
	if (ParseJsonFloat(root, "max_step_height", step_h)) SetMaxStepHeight(step_h);
	float pr = player_radius;
	if (ParseJsonFloat(root, "player_radius", pr)) SetPlayerRadius(pr);
	bool leg = legacy_terrain_rules;
	if (ParseJsonBool(root, "legacy_terrain_rules", leg)) SetLegacyTerrainRules(leg);

	std::string default_umode;
	if (ParseJsonString(root, "default_upper_mode", default_umode) || ParseJsonString(root, "upper_mode", default_umode)) {
		SetDefaultUpperTileMode(ParseUpperTileMode(default_umode));
	}

	if (auto sh = root.find("shading"); sh != root.end() && sh->is_object()) {
		float side = static_cast<float>(side_shade_256) / 256.0f;
		if (ParseJsonFloat(*sh, "side", side)) SetSideShade(side);
	}

	if (auto fit = root.find("fog"); fit != root.end() && fit->is_object()) {
		ParseJsonBool(*fit, "enabled", fog_enabled);
		ParseJsonColor(*fit, fog_color, false);
		float fs = fog_start, fe = fog_end;
		const bool got_s = ParseJsonFloat(*fit, "start", fs);
		const bool got_e = ParseJsonFloat(*fit, "end", fe);
		if (got_s || got_e) SetFogRange(fs, fe);
	}

	if (auto it = root.find("wrapping"); it != root.end()) {
		if (it->is_boolean()) {
			wrap_mode = it->get<bool>() ? WrapMode::Wrap : WrapMode::Clamp;
		} else if (it->is_string()) {
			const std::string s = Utils::LowerCase(it->get<std::string>());
			if (s == "wrap" || s == "true") wrap_mode = WrapMode::Wrap;
			else if (s == "clamp" || s == "false") wrap_mode = WrapMode::Clamp;
			else wrap_mode = WrapMode::Auto;
		}
	}

	ParseJsonBool(root, "bg_enabled", bg_enabled);

	if (auto bit = root.find("background"); bit != root.end() && bit->is_object()) {
		ParseJsonBool(*bit, "enabled", bg_enabled);
		std::string img;
		if (ParseJsonString(*bit, "image", img)) {
			if (img.empty()) ClearBackgroundImage();
			else SetBackgroundImage(img);
		}
		ParseJsonColor(*bit, bg_color, true);
	}

	if (auto bdit = root.find("boundary"); bdit != root.end() && bdit->is_object()) {
		int btile = -1;
		int bx = 0, by = 0;
		std::string bimg;
		bool btrans = false;
		ParseJsonBool(*bdit, "transparent", btrans);
		if (ParseJsonString(*bdit, "image", bimg)) {
			if (bimg.empty()) ClearBoundaryTexture();
			else SetBoundaryImage(bimg, btrans);
		} else if (ParseJsonInt(*bdit, "tile", btile) && btile >= 0) {
			SetBoundaryTile(btile);
		} else if (ParseJsonInt(*bdit, "x", bx) && ParseJsonInt(*bdit, "y", by)) {
			SetBoundaryMapTile(bx, by);
		}
		float bh = 0.0f;
		if (ParseJsonFloat(*bdit, "height", bh)) {
			SetBoundaryHeight(bh);
		}
	}

	float max_d = 0.0f;
	if (ParseJsonFloat(root, "max_dist", max_d)) {
		SetMaxRayDistance(max_d);
	}

	if (auto m7 = root.find("mode7"); m7 != root.end() && m7->is_object()) {
		float space_z = 90.0f;
		float horizon = 25.0f;
		int horscan = 50;
		float sx = 260.0f;
		float sy = 260.0f;
		float ro = 100.0f;
		ParseJsonFloat(*m7, "space_z", space_z);
		ParseJsonFloat(*m7, "horizon", horizon);
		ParseJsonInt(*m7, "horscan", horscan);
		ParseJsonFloat(*m7, "scale_x", sx);
		ParseJsonFloat(*m7, "scale_y", sy);
		ParseJsonFloat(*m7, "rot_off", ro);
		SetMode7Projection(space_z, horizon, horscan, sx, sy, ro);
	}

	if (auto sit = root.find("sprites"); sit != root.end() && sit->is_object()) {
		ParseJsonBool(*sit, "pixel_match", sprite_pixel_match);
		if (ParseJsonFloat(*sit, "hero_height", hero_height)) {
			hero_height = std::max(0.05f, hero_height);
		}
		if (ParseJsonFloat(*sit, "event_height", event_height)) {
			event_height = std::max(0.05f, event_height);
		}
		float sx = sprite_scale_x, sy = sprite_scale_y;
		if (ParseJsonFloat(*sit, "scale_x", sx) || ParseJsonFloat(*sit, "scale_y", sy)) {
			SetSpriteScale(sx, sy);
		}
		if (auto oit = sit->find("overrides"); oit != sit->end() && oit->is_array()) {
			for (const auto& entry : *oit) {
				if (!entry.is_object()) continue;
				SpriteOverride ov;
				ParseJsonInt(entry, "event_id", ov.event_id);
				ParseJsonString(entry, "file", ov.filename);
				ParseJsonInt(entry, "width", ov.frame_width);
				ParseJsonInt(entry, "height", ov.frame_height);
				ParseJsonInt(entry, "angles", ov.angles);
				ParseJsonInt(entry, "frames", ov.frames);
				ParseJsonInt(entry, "anim_speed", ov.anim_speed);
				ParseJsonBool(entry, "follow_facing", ov.follow_facing);
				ParseJsonBool(entry, "reverse_angles", ov.reverse_angles);
				ParseJsonFloat(entry, "angle_offset", ov.angle_offset_deg);
				if (ParseJsonFloat(entry, "x", ov.world_x) && ParseJsonFloat(entry, "y", ov.world_y)) {
					ov.has_world_pos = true;
				}
				ParseJsonFloat(entry, "shift_x", ov.shift_x);
				ParseJsonFloat(entry, "shift_y", ov.shift_y);
				ParseJsonFloat(entry, "z", ov.z);
				ParseJsonBool(entry, "z_relative", ov.z_relative);
				if (ParseJsonFloat(entry, "world_height", ov.world_height)) {
					ov.has_world_height = true;
					ov.world_height = std::max(0.05f, ov.world_height);
				}
				if (ParseJsonFloat(entry, "scale_x", ov.scale_x)) {
					ov.scale_x = std::max(0.05f, ov.scale_x);
				}
				if (ParseJsonFloat(entry, "scale_y", ov.scale_y)) {
					ov.scale_y = std::max(0.05f, ov.scale_y);
				}
				ParseJsonFloat(entry, "off_x", ov.off_x);
				ParseJsonFloat(entry, "off_y", ov.off_y);
				ParseJsonFloat(entry, "depth_bias", ov.depth_bias);
				if (ParseJsonInt(entry, "opacity", ov.opacity)) {
					ov.opacity = Utils::Clamp(ov.opacity, 0, 255);
				}
				ParseJsonBool(entry, "transparent", ov.transparent);
				ParseJsonBool(entry, "square_tile", ov.square_tile);
				ParseJsonBool(entry, "visible", ov.visible);

				ov.angles = std::max(1, ov.angles);
				ov.frames = std::max(1, ov.frames);

				std::string tag;
				if (ParseJsonString(entry, "tag", tag) && !tag.empty()) {
					SetSpriteOverride(std::move(tag), std::move(ov));
				} else if (ov.event_id == 0) {
					SetHeroSpriteOverride(std::move(ov));
				} else if (ov.event_id > 0) {
					SetEventSpriteOverride(ov.event_id, std::move(ov));
				}
			}
		}
	}

	if (auto cit = root.find("camera"); cit != root.end() && cit->is_object()) {
		const auto& cam = *cit;
		if (auto mit = cam.find("mode"); mit != cam.end() && mit->is_string()) {
			const std::string m = Utils::LowerCase(mit->get<std::string>());
			camera_mode = (m == "manual" || m == "free") ? CameraMode::Manual : CameraMode::FollowPlayer;
		}
		bool cam_flying = false;
		if (ParseJsonBool(cam, "flying", cam_flying)) {
			SetCameraFlying(cam_flying);
		}
		ParseJsonFloat(cam, "x", manual_x);
		ParseJsonFloat(cam, "y", manual_y);
		ParseJsonFloat(cam, "z", manual_z);
		ParseJsonBool(cam, "z_relative", manual_z_relative);
		ParseJsonFloat(cam, "eye_height", eye_height);
		eye_height = std::max(0.05f, eye_height);

		float angle_deg = 0.0f;
		if (ParseJsonFloat(cam, "angle", angle_deg)) {
			SetCameraAngle(angle_deg);
		}
		float orbit_deg = 0.0f;
		if (ParseJsonFloat(cam, "orbit_angle", orbit_deg)) {
			SetCameraOrbit(orbit_deg);
		}
		ParseJsonBool(cam, "free_facing", free_facing);
		float pitch_deg = 0.0f;
		if (ParseJsonFloat(cam, "pitch", pitch_deg)) {
			SetCameraPitch(pitch_deg);
		}
		int fov_deg = 0;
		if (ParseJsonInt(cam, "fov", fov_deg)) {
			SetFov(fov_deg);
		}
		ParseJsonFloat(cam, "horizon_offset", horizon_offset_px);
		ParseJsonInt(cam, "horscan", horizon_scanline);
		float fx = focal_scale_x, fy = focal_scale_y;
		if (ParseJsonFloat(cam, "scale_x", fx) || ParseJsonFloat(cam, "scale_y", fy)) {
			SetFocalScale(fx, fy);
		}
		ParseJsonFloat(cam, "obj_off_x", global_obj_off_x);
		ParseJsonFloat(cam, "obj_off_y", global_obj_off_y);

		ParseJsonBool(cam, "third_person", third_person);
		float dist = third_person_dist;
		if (ParseJsonFloat(cam, "dist", dist)) {
			SetCameraDistance(dist);
		}
		float ro = 0.0f;
		if (ParseJsonFloat(cam, "rot_offset", ro)) {
			SetRotationalOffset(ro);
		}
	}

	if (auto tit = root.find("terrain_heights"); tit != root.end() && tit->is_object()) {
		for (auto& [k, v] : tit->items()) {
			if (v.is_number()) {
				const int tag_id = std::atoi(k.c_str());
				if (tag_id > 0) {
					terrain_heights[tag_id] = static_cast<float>(v.get<double>());
				}
			}
		}
		cells_dirty = true;
	}

	if (auto lit = root.find("lower_tiles"); lit != root.end() && lit->is_object()) {
		for (auto& [k, v] : lit->items()) {
			const int tile_idx = std::atoi(k.c_str());
			if (tile_idx < 0) continue;
			LowerTileRule rule;
			if (v.is_number()) {
				rule.has_height = true;
				rule.height = static_cast<float>(v.get<double>());
			} else if (v.is_object()) {
				if (ParseJsonFloat(v, "height", rule.height)) {
					rule.has_height = true;
				}
				ParseJsonInt(v, "side_tile", rule.side_tile);
				ParseJsonBool(v, "skip", rule.skip_wall);
			} else {
				continue;
			}
			lower_tile_rules[tile_idx] = rule;
		}
		cells_dirty = true;
	}

	if (auto uit = root.find("upper_tiles"); uit != root.end() && uit->is_object()) {
		for (auto& [k, v] : uit->items()) {
			const int tile_idx = std::atoi(k.c_str());
			if (tile_idx <= 0) continue;
			UpperTileRule rule;
			if (v.is_string()) {
				rule.mode = ParseUpperTileMode(v.get<std::string>());
			} else if (v.is_object()) {
				if (auto mit = v.find("mode"); mit != v.end() && mit->is_string()) {
					rule.mode = ParseUpperTileMode(mit->get<std::string>());
				}
				ParseJsonFloat(v, "z", rule.z);
				ParseJsonBool(v, "z_relative", rule.z_relative);
				if (ParseJsonFloat(v, "height", rule.height)) {
					rule.has_height = true;
					rule.height = std::max(0.05f, rule.height);
				}
				ParseJsonFloat(v, "shift_x", rule.shift_x);
				ParseJsonFloat(v, "shift_y", rule.shift_y);
				ParseJsonFloat(v, "depth_bias", rule.depth_bias);
				ParseJsonBool(v, "square_tile", rule.square_tile);
				ParseJsonBool(v, "repeat", rule.repeat);
				if (auto fit = v.find("face"); fit != v.end()) {
					rule.face_mask = ParseFaceMask(*fit);
				}

				if (auto sit = v.find("stack"); sit != v.end() && sit->is_array()) {
					for (const auto& entry : *sit) {
						if (!entry.is_object()) continue;
						StackedBillboard sb;
						if (!ParseJsonInt(entry, "tile", sb.tile) || sb.tile <= 0) continue;
						ParseJsonFloat(entry, "z", sb.z);
						if (ParseJsonFloat(entry, "height", sb.height)) {
							sb.has_height = true;
							sb.height = std::max(0.05f, sb.height);
						}
						ParseJsonFloat(entry, "shift_x", sb.shift_x);
						ParseJsonFloat(entry, "shift_y", sb.shift_y);
						ParseJsonFloat(entry, "depth_bias", sb.depth_bias);
						rule.stack.push_back(sb);
					}
				}
			} else {
				continue;
			}
			upper_tile_rules[tile_idx] = rule;
		}
		cells_dirty = true;
	}

	if (auto cmpit = root.find("composites"); cmpit != root.end() && cmpit->is_array()) {
		composite_rules.clear();
		for (const auto& entry : *cmpit) {
			if (!entry.is_object()) continue;
			auto tit = entry.find("tiles");
			if (tit == entry.end() || !tit->is_array() || tit->empty()) continue;

			CompositeRule rule;
			std::vector<std::vector<int>> grid;
			int max_cols = 0;
			bool has_visible_tile = false;

			for (const auto& row : *tit) {
				if (!row.is_array()) continue;
				std::vector<int> rvals;
				rvals.reserve(row.size());
				for (const auto& cell : row) {
					int tid = cell.is_number() ? cell.get<int>() : -1;
					if (tid > 0) has_visible_tile = true;
					rvals.push_back(tid);
				}
				max_cols = std::max(max_cols, static_cast<int>(rvals.size()));
				grid.push_back(std::move(rvals));
			}

			if (grid.empty() || max_cols <= 0 || !has_visible_tile) continue;

			rule.rows = static_cast<int>(grid.size());
			rule.cols = max_cols;
			rule.tiles.assign(rule.rows * rule.cols, -1);
			for (int r = 0; r < rule.rows; ++r) {
				for (int c = 0; c < static_cast<int>(grid[r].size()); ++c) {
					rule.tiles[r * rule.cols + c] = grid[r][c];
				}
			}

			rule.height = static_cast<float>(rule.rows);
			ParseJsonFloat(entry, "z", rule.z);
			ParseJsonBool(entry, "z_relative", rule.z_relative);
			if (ParseJsonFloat(entry, "height", rule.height)) {
				rule.has_height = true;
				rule.height = std::max(0.05f, rule.height);
			}
			ParseJsonFloat(entry, "shift_x", rule.shift_x);
			ParseJsonFloat(entry, "shift_y", rule.shift_y);
			ParseJsonFloat(entry, "depth_bias", rule.depth_bias);

			if (auto ait = entry.find("anchor"); ait != entry.end() && ait->is_string()) {
				const std::string a = Utils::LowerCase(ait->get<std::string>());
				rule.anchor_bottom = (a != "center");
			}

			composite_rules.push_back(std::move(rule));
		}
		cells_dirty = true;
	}

	if (auto hit = root.find("heightmap"); hit != root.end() && hit->is_object()) {
		const auto& hm = *hit;
		if (auto clr = hm.find("clear"); clr != hm.end() && clr->is_boolean() && clr->get<bool>()) {
			tile_overrides.clear();
			heightmap_grid.clear();
			has_heightmap_grid = false;
		}
		ParseJsonFloat(hm, "default", default_height);

		if (auto git = hm.find("grid"); git != hm.end() && git->is_array()) {
			heightmap_grid.clear();
			ParseJsonInt(hm, "x", heightmap_grid_ox);
			ParseJsonInt(hm, "y", heightmap_grid_oy);
			for (const auto& row : *git) {
				if (!row.is_array()) continue;
				std::vector<float> rvals;
				rvals.reserve(row.size());
				for (const auto& cell : row) {
					rvals.push_back(cell.is_number() ? static_cast<float>(cell.get<double>()) : default_height);
				}
				heightmap_grid.push_back(std::move(rvals));
			}
			has_heightmap_grid = !heightmap_grid.empty();
		}

		if (auto tlist = hm.find("tiles"); tlist != hm.end() && tlist->is_array()) {
			for (const auto& t : *tlist) {
				if (!t.is_object()) continue;
				int tx = 0, ty = 0, tw = 1, td = 1;
				if (!ParseJsonInt(t, "x", tx) || !ParseJsonInt(t, "y", ty)) continue;
				ParseJsonInt(t, "w", tw);
				ParseJsonInt(t, "d", td);
				tw = std::max(1, tw);
				td = std::max(1, td);

				HeightOverride ov;
				if (ParseJsonFloat(t, "h", ov.height) || ParseJsonFloat(t, "height", ov.height)) {
					ov.has_height = true;
				}
				ParseJsonInt(t, "side_tile", ov.side_tile);
				ParseJsonBool(t, "skip", ov.skip_wall);

				for (int dy = 0; dy < td; ++dy) {
					for (int dx = 0; dx < tw; ++dx) {
						tile_overrides[Raycast::MakeCellKey(tx + dx, ty + dy)] = ov;
					}
				}
			}
		}
		cells_dirty = true;
	}

	return true;
}
#endif
