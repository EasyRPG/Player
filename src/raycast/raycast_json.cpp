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
#include <array>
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

bool ReadOptFloat(const nlohmann::ordered_json& arr, size_t idx, float& out) {
	if (idx < arr.size() && arr[idx].is_number()) {
		out = static_cast<float>(arr[idx].get<double>());
		return true;
	}
	return false;
}

bool ReadOptInt(const nlohmann::ordered_json& arr, size_t idx, int& out) {
	if (idx < arr.size() && arr[idx].is_number()) {
		out = arr[idx].get<int>();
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
	if (!val.is_array()) {
		return Raycast::kFaceAll;
	}
	uint8_t mask = 0;
	for (const auto& item : val) {
		if (!item.is_string()) continue;
		const std::string s = Utils::LowerCase(item.get<std::string>());
		if (s == "north") mask |= Raycast::kFaceNorth;
		else if (s == "south") mask |= Raycast::kFaceSouth;
		else if (s == "east") mask |= Raycast::kFaceEast;
		else if (s == "west") mask |= Raycast::kFaceWest;
	}
	return mask ? mask : Raycast::kFaceAll;
}

RaycastView::UpperTileMode ParseUpperTileMode(std::string_view s) {
	const std::string lower = Utils::LowerCase(s);
	if (lower == "billboard") return RaycastView::UpperTileMode::Billboard;
	if (lower == "extrude") return RaycastView::UpperTileMode::Extrude;
	if (lower == "ceiling") return RaycastView::UpperTileMode::Ceiling;
	if (lower == "wall_decal") return RaycastView::UpperTileMode::WallHang;
	if (lower == "floor_decal") return RaycastView::UpperTileMode::FloorFlat;
	if (lower == "skip") return RaycastView::UpperTileMode::Skip;
	return RaycastView::UpperTileMode::Auto;
}

bool ParseTileGrid2D(const nlohmann::ordered_json& arr, std::vector<int>& out_tiles, int& out_cols, int& out_rows) {
	if (!arr.is_array() || arr.empty()) return false;
	std::vector<std::vector<int>> grid;
	int max_cols = 0;
	bool has_visible_tile = false;

	for (const auto& row : arr) {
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

	if (grid.empty() || max_cols <= 0 || !has_visible_tile) return false;

	out_rows = static_cast<int>(grid.size());
	out_cols = max_cols;
	out_tiles.assign(out_rows * out_cols, -1);
	for (int r = 0; r < out_rows; ++r) {
		for (int c = 0; c < static_cast<int>(grid[r].size()); ++c) {
			out_tiles[r * out_cols + c] = grid[r][c];
		}
	}
	return true;
}

template <typename T, typename ParseFn>
void ParseSparse4Angles(const nlohmann::ordered_json& angles_val, bool mirror_sides,
	const T& default_val, ParseFn&& parse_entry, std::vector<T>& out) {
	out.clear();
	if (angles_val.is_array()) {
		if (angles_val.size() == 2) {
			T fb = default_val;
			T sd = default_val;
			bool has_sd = false;
			bool sd_mirror = false;
			if (!angles_val[0].is_null()) {
				bool dummy = false;
				parse_entry(angles_val[0], fb, dummy);
			}
			if (!angles_val[1].is_null()) {
				has_sd = parse_entry(angles_val[1], sd, sd_mirror);
			}
			out.resize(4, default_val);
			out[0] = fb;
			out[2] = fb;
			out[1] = has_sd ? sd : fb;
			out[3] = has_sd ? sd : fb;
			if (has_sd && sd_mirror) out[3].flip_x = !out[3].flip_x;
			return;
		}
		out.resize(angles_val.size(), default_val);
		for (size_t i = 0; i < angles_val.size(); ++i) {
			bool dummy = false;
			if (!angles_val[i].is_null()) {
				parse_entry(angles_val[i], out[i], dummy);
			}
		}
		return;
	}

	if (!angles_val.is_object()) return;

	std::array<T, 4> slots;
	slots.fill(default_val);
	T sides_val = default_val;
	bool has_sides = false;
	bool sides_mirror = false;

	auto parse_slot = [&](const char* k1, const char* k2, int idx) {
		auto it = angles_val.find(k1);
		if (it == angles_val.end() && k2) it = angles_val.find(k2);
		if (it != angles_val.end() && !it->is_null()) {
			bool dummy = false;
			parse_entry(*it, slots[idx], dummy);
		}
	};

	parse_slot("front", "north", 0);
	parse_slot("right", "east", 1);
	parse_slot("back", "south", 2);
	parse_slot("left", "west", 3);

	if (auto sit = angles_val.find("sides"); sit != angles_val.end() && !sit->is_null()) {
		has_sides = parse_entry(*sit, sides_val, sides_mirror);
	}

	if (has_sides) {
		if (!slots[1].defined) {
			slots[1] = sides_val;
			slots[1].defined = true;
		}
		if (!slots[3].defined) {
			slots[3] = sides_val;
			slots[3].defined = true;
			if (sides_mirror) slots[3].flip_x = !slots[3].flip_x;
		}
	}

	if (slots[1].defined && !slots[3].defined) {
		slots[3] = slots[1];
		if (mirror_sides) slots[3].flip_x = !slots[3].flip_x;
	} else if (slots[3].defined && !slots[1].defined) {
		slots[1] = slots[3];
		if (mirror_sides) slots[1].flip_x = !slots[1].flip_x;
	}

	if (!slots[0].defined) slots[0] = default_val;
	if (!slots[2].defined) slots[2] = slots[0];
	if (!slots[1].defined) slots[1] = default_val;
	if (!slots[3].defined) slots[3] = default_val;

	out.assign(slots.begin(), slots.end());
}

RaycastView::UpperTileRule ParseUpperTileRuleJson(const nlohmann::ordered_json& v, int default_tile = -1) {
	RaycastView::UpperTileRule rule;
	std::string mode_str;
	if (ParseJsonString(v, "mode", mode_str)) {
		rule.mode = ParseUpperTileMode(mode_str);
	}
	ParseJsonFloat(v, "elevation", rule.z);
	ParseJsonBool(v, "elevation_relative", rule.z_relative);
	if (ParseJsonFloat(v, "height", rule.height)) {
		rule.has_height = true;
		rule.height = std::max(0.05f, rule.height);
	}
	if (auto oit = v.find("offset"); oit != v.end() && oit->is_array()) {
		ReadOptFloat(*oit, 0, rule.shift_x);
		ReadOptFloat(*oit, 1, rule.shift_y);
	}
	ParseJsonFloat(v, "depth_bias", rule.depth_bias);
	ParseJsonBool(v, "square", rule.square_tile);
	ParseJsonBool(v, "repeat", rule.repeat);
	if (auto fit = v.find("faces"); fit != v.end()) {
		rule.face_mask = ParseFaceMask(*fit);
	}

	if (auto layit = v.find("layers"); layit != v.end() && layit->is_array()) {
		for (const auto& entry : *layit) {
			if (!entry.is_object()) continue;
			RaycastView::StackedBillboard sb;
			if (!ParseJsonInt(entry, "tile", sb.tile) || sb.tile <= 0) continue;
			ParseJsonFloat(entry, "elevation", sb.z);
			if (ParseJsonFloat(entry, "height", sb.height)) {
				sb.has_height = true;
				sb.height = std::max(0.05f, sb.height);
			}
			if (auto loit = entry.find("offset"); loit != entry.end() && loit->is_array()) {
				ReadOptFloat(*loit, 0, sb.shift_x);
				ReadOptFloat(*loit, 1, sb.shift_y);
			}
			ParseJsonFloat(entry, "depth_bias", sb.depth_bias);
			rule.stack.push_back(sb);
		}
	}

	ParseJsonFloat(v, "angle_offset", rule.angle_offset_deg);
	std::string angle_src;
	if (ParseJsonString(v, "angle_source", angle_src)) {
		rule.angle_relative_to_cam = (Utils::LowerCase(angle_src) == "relative");
	}
	bool mirror_sides = true;
	ParseJsonBool(v, "mirror_sides", mirror_sides);

	if (auto ait = v.find("angles"); ait != v.end() && !ait->is_null()) {
		RaycastView::TileAngleVariant base_av;
		base_av.tile = default_tile;

		auto parse_tile_av = [](const nlohmann::ordered_json& j, RaycastView::TileAngleVariant& av, bool& out_mirror) -> bool {
			if (j.is_number()) {
				av.defined = true;
				av.tile = j.get<int>();
				return true;
			}
			if (j.is_string()) {
				av.defined = true;
				if (Utils::LowerCase(j.get<std::string>()) == "skip") {
					av.visible = false;
				}
				return true;
			}
			if (!j.is_object()) return false;

			av.defined = true;
			bool skip = false;
			if (ParseJsonBool(j, "skip", skip) && skip) av.visible = false;
			ParseJsonBool(j, "visible", av.visible);
			ParseJsonInt(j, "tile", av.tile);
			if (ParseJsonFloat(j, "elevation", av.z)) av.has_z = true;
			if (ParseJsonBool(j, "elevation_relative", av.z_relative)) av.has_z_relative = true;
			if (ParseJsonFloat(j, "height", av.height)) {
				av.has_height = true;
				av.height = std::max(0.05f, av.height);
			}
			if (auto scit = j.find("scale"); scit != j.end() && scit->is_array()) {
				if (ReadOptFloat(*scit, 0, av.scale_x)) av.scale_x = std::max(0.05f, av.scale_x);
				if (ReadOptFloat(*scit, 1, av.scale_y)) av.scale_y = std::max(0.05f, av.scale_y);
			}
			if (auto oit = j.find("offset"); oit != j.end() && oit->is_array()) {
				ReadOptFloat(*oit, 0, av.shift_x);
				ReadOptFloat(*oit, 1, av.shift_y);
				av.has_shift = true;
			}
			if (ParseJsonFloat(j, "depth_bias", av.depth_bias)) av.has_depth_bias = true;
			if (ParseJsonBool(j, "square", av.square_tile)) av.has_square_tile = true;
			ParseJsonBool(j, "flip_x", av.flip_x);
			ParseJsonBool(j, "flip_y", av.flip_y);
			ParseJsonBool(j, "mirror", out_mirror);
			int op = 255;
			if (ParseJsonInt(j, "opacity", op)) {
				av.opacity = static_cast<uint8_t>(Utils::Clamp(op, 0, 255));
			}
			return true;
		};

		ParseSparse4Angles(*ait, mirror_sides, base_av, parse_tile_av, rule.angle_variants);
		for (const auto& av : rule.angle_variants) {
			if (av.has_shift && (av.shift_x != 0.0f || av.shift_y != 0.0f)) {
				rule.has_any_shift = true;
				break;
			}
		}
	}

	return rule;
}

void AlignAngleVariantsToPlacedTile(std::vector<RaycastView::TileAngleVariant>& variants, int placed_tile) {
	const int n = static_cast<int>(variants.size());
	if (n <= 1 || placed_tile <= 0) {
		return;
	}
	int match = -1;
	for (int i = 0; i < n; ++i) {
		const auto& av = variants[i];
		if (av.visible && av.tile == placed_tile) {
			if (!av.flip_x && !av.flip_y) {
				match = i;
				break;
			}
			if (match < 0) {
				match = i;
			}
		}
	}
	if (match > 0) {
		std::rotate(variants.begin(), variants.begin() + match, variants.end());
	}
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

	bool do_reset = false;
	if (ParseJsonBool(root, "reset", do_reset) && do_reset) {
		ResetConfig();
	}

	ParseJsonBool(root, "enabled", enabled);
	if (!enabled) {
		return true;
	}

	// Player (movement, collision body, visibility)
	if (auto plit = root.find("player"); plit != root.end() && plit->is_object()) {
		const auto& pl = *plit;
		ParseJsonBool(pl, "visible", player_visible);
		float ph = hero_height;
		if (ParseJsonFloat(pl, "height", ph)) {
			SetPlayerHeight(ph);
		}
		std::string move_mode;
		if (ParseJsonString(pl, "move_mode", move_mode)) {
			const std::string s = Utils::LowerCase(move_mode);
			if (s == "free") SetMoveType(kMoveTypeFree);
			else if (s == "vanilla") SetMoveType(kMoveTypeVanilla);
			else if (s == "disabled") SetMoveType(kMoveTypeDisabled);
			else if (s == "grid") SetMoveType(kMoveTypeGrid);
		}
		float pr = player_radius;
		if (ParseJsonFloat(pl, "radius", pr)) {
			SetPlayerRadius(pr);
		}
		float step_h = max_step_height;
		if (ParseJsonFloat(pl, "max_step_height", step_h)) {
			SetMaxStepHeight(step_h);
		}
		ParseJsonBool(pl, "free_facing", free_facing);
	}

	// Target (parsed before camera so camera.position/rotation apply to the active target mode)
	if (auto tit = root.find("target"); tit != root.end() && tit->is_object()) {
		const auto& tgt = *tit;
		std::string mode_str;
		if (ParseJsonString(tgt, "mode", mode_str)) {
			const std::string m = Utils::LowerCase(mode_str);
			if (m == "player") SetTargetMode(TargetMode::Player);
			else if (m == "point") SetTargetMode(TargetMode::Point);
			else if (m == "none") SetTargetMode(TargetMode::None);
		}
		if (auto pit = tgt.find("position"); pit != tgt.end() && pit->is_array()) {
			ReadOptFloat(*pit, 0, point_x);
			ReadOptFloat(*pit, 1, point_z); // Y -> elevation
			ReadOptFloat(*pit, 2, point_y); // Z -> north/south
		}
		ParseJsonBool(tgt, "elevation_relative", point_z_relative);
	}

	// Camera:
	// - target.mode == "player": position [right, up, forward] relative to player (negative Z = behind), rotation [pitch, orbit_yaw]
	// - target.mode == "point":  position [right, up, forward] relative to target.position, rotation [pitch, orbit_yaw]
	// - target.mode == "none":   position [x, y=elevation, z=north/south] in world space, rotation [pitch, world_yaw]
	if (auto cit = root.find("camera"); cit != root.end() && cit->is_object()) {
		const auto& cam = *cit;

		float* pos_x = &follow_off_x;
		float* pos_y = &follow_off_y;
		float* pos_z = &follow_off_z;
		bool* z_rel = &follow_z_relative;
		if (target_mode == TargetMode::Point) {
			pos_x = &point_off_x;
			pos_y = &point_off_y;
			pos_z = &point_off_z;
			z_rel = &point_cam_z_relative;
		} else if (target_mode == TargetMode::None) {
			pos_x = &free_x;
			pos_y = &free_y;
			pos_z = &free_z;
			z_rel = &free_z_relative;
		}

		if (auto pit = cam.find("position"); pit != cam.end() && pit->is_array()) {
			ReadOptFloat(*pit, 0, *pos_x);
			ReadOptFloat(*pit, 1, *pos_z); // Y -> up / elevation
			ReadOptFloat(*pit, 2, *pos_y); // Z -> forward / north-south
		}
		ParseJsonBool(cam, "elevation_relative", *z_rel);

		if (auto rit = cam.find("rotation"); rit != cam.end() && rit->is_array()) {
			float pitch_deg = 0.0f;
			if (ReadOptFloat(*rit, 0, pitch_deg)) {
				SetCameraPitch(pitch_deg);
			}
			float yaw_deg = 0.0f;
			if (ReadOptFloat(*rit, 1, yaw_deg)) {
				SetCameraAngle(yaw_deg);
			}
		}

		int fov_deg = 0;
		if (ParseJsonInt(cam, "fov", fov_deg)) {
			SetFov(fov_deg);
		}
		float clip_far = 0.0f;
		if (ParseJsonFloat(cam, "clip_far", clip_far)) {
			SetMaxRayDistance(clip_far);
		}

		if (auto fsit = cam.find("focal_scale"); fsit != cam.end() && fsit->is_array()) {
			float fx = focal_scale_x, fy = focal_scale_y;
			const bool got_x = ReadOptFloat(*fsit, 0, fx);
			const bool got_y = ReadOptFloat(*fsit, 1, fy);
			if (got_x || got_y) {
				SetFocalScale(fx, fy);
			}
		}
		ParseJsonFloat(cam, "horizon_offset", horizon_offset_px);
		ParseJsonInt(cam, "horizon_scanline", horizon_scanline);

		if (auto dit = cam.find("delta"); dit != cam.end() && dit->is_object()) {
			if (auto mvit = dit->find("move"); mvit != dit->end() && mvit->is_array()) {
				float move_dist = 0.0f;
				float move_angle = 0.0f;
				if (ReadOptFloat(*mvit, 0, move_dist)) {
					if (ReadOptFloat(*mvit, 1, move_angle)) {
						MoveCamera(move_dist, move_angle);
					} else {
						MoveCameraForward(move_dist);
					}
				}
			}
			float yaw_delta = 0.0f;
			if (ParseJsonFloat(*dit, "rotate", yaw_delta)) {
				RotateCameraBy(yaw_delta);
			}
		}
	}

	// Environment (sky, fog, side shading)
	if (auto eit = root.find("environment"); eit != root.end() && eit->is_object()) {
		const auto& env = *eit;
		if (auto skyit = env.find("sky"); skyit != env.end()) {
			if (skyit->is_null()) {
				ClearBackgroundImage();
				SetBackgroundEnabled(false);
			} else if (skyit->is_object()) {
				const auto& sky = *skyit;
				ParseJsonBool(sky, "enabled", bg_enabled);
				std::string sky_mode_str;
				if (ParseJsonString(sky, "mode", sky_mode_str)) {
					const std::string s = Utils::LowerCase(sky_mode_str);
					if (s == "perspective") sky_mode = kSkyModePerspective;
					else if (s == "flat") sky_mode = kSkyModeFlat;
				}
				if (ParseJsonFloat(sky, "height", sky_height)) {
					sky_height = std::max(0.5f, sky_height);
				}
				std::string tex;
				if (ParseJsonString(sky, "texture", tex)) {
					if (tex.empty()) ClearBackgroundImage();
					else SetBackgroundImage(tex);
				}
				ParseJsonColor(sky, bg_color, true);
			}
		}

		if (auto fit = env.find("fog"); fit != env.end() && fit->is_object()) {
			ParseJsonBool(*fit, "enabled", fog_enabled);
			ParseJsonColor(*fit, fog_color, false);
			if (auto rit = fit->find("range"); rit != fit->end() && rit->is_array()) {
				float fs = fog_start, fe = fog_end;
				const bool got_s = ReadOptFloat(*rit, 0, fs);
				const bool got_e = ReadOptFloat(*rit, 1, fe);
				if (got_s || got_e) {
					SetFogRange(fs, fe);
				}
			}
		}

		float side = static_cast<float>(side_shade_256) / 256.0f;
		if (ParseJsonFloat(env, "side_shade", side)) {
			SetSideShade(side);
		}
	}

	// World (wrapping, boundary, tile swaps, heightmap, tiles, collections, composites)
	if (auto wit = root.find("world"); wit != root.end() && wit->is_object()) {
		const auto& world = *wit;

		std::string wrap_str;
		if (ParseJsonString(world, "wrapping", wrap_str)) {
			const std::string s = Utils::LowerCase(wrap_str);
			if (s == "wrap") wrap_mode = WrapMode::Wrap;
			else if (s == "clamp") wrap_mode = WrapMode::Clamp;
			else if (s == "auto") wrap_mode = WrapMode::Auto;
		}

		bool leg = legacy_terrain_rules;
		if (ParseJsonBool(world, "legacy_terrain_rules", leg)) {
			SetLegacyTerrainRules(leg);
		}

		std::string default_umode;
		if (ParseJsonString(world, "default_upper_mode", default_umode)) {
			SetDefaultUpperTileMode(ParseUpperTileMode(default_umode));
		}

		if (auto bdit = world.find("boundary"); bdit != world.end()) {
			if (bdit->is_null()) {
				ClearBoundaryTexture();
				ClearBoundaryHeight();
			} else if (bdit->is_object()) {
				const auto& bd = *bdit;
				int btile = -1;
				int bx = 0, bz = 0;
				std::string bimg;
				bool btrans = false;
				ParseJsonBool(bd, "transparent", btrans);
				if (ParseJsonString(bd, "texture", bimg)) {
					if (bimg.empty()) ClearBoundaryTexture();
					else SetBoundaryImage(bimg, btrans);
				} else if (ParseJsonInt(bd, "tile", btile) && btile >= 0) {
					SetBoundaryTile(btile);
				} else if (auto mtit = bd.find("map_tile"); mtit != bd.end() && mtit->is_array()) {
					if (ReadOptInt(*mtit, 0, bx) && ReadOptInt(*mtit, 1, bz)) {
						SetBoundaryMapTile(bx, bz);
					}
				}
				if (auto hit = bd.find("height"); hit != bd.end()) {
					if (hit->is_null()) ClearBoundaryHeight();
					else if (hit->is_number()) SetBoundaryHeight(static_cast<float>(hit->get<double>()));
				}
			}
		}

		if (auto tsit = world.find("tile_swaps"); tsit != world.end()) {
			if (tsit->is_null()) {
				ClearTileSwaps();
			} else if (tsit->is_object()) {
				for (const auto& [k, v] : tsit->items()) {
					if (v.is_number()) {
						SwapTile(std::atoi(k.c_str()), v.get<int>());
					}
				}
			}
		}

		if (auto tit = world.find("terrain_heights"); tit != world.end()) {
			if (tit->is_null()) {
				terrain_heights.clear();
				cells_dirty = true;
			} else if (tit->is_object()) {
				for (const auto& [k, v] : tit->items()) {
					if (v.is_number()) {
						const int tag_id = std::atoi(k.c_str());
						if (tag_id > 0) {
							terrain_heights[tag_id] = static_cast<float>(v.get<double>());
						}
					}
				}
				cells_dirty = true;
			}
		}

		if (auto hit = world.find("heightmap"); hit != world.end()) {
			if (hit->is_null()) {
				tile_overrides.clear();
				heightmap_grid.clear();
				has_heightmap_grid = false;
				cells_dirty = true;
			} else if (hit->is_object()) {
				const auto& hm = *hit;
				bool clear_hm = false;
				if (ParseJsonBool(hm, "clear", clear_hm) && clear_hm) {
					tile_overrides.clear();
					heightmap_grid.clear();
					has_heightmap_grid = false;
				}
				ParseJsonFloat(hm, "default", default_height);

				if (auto oit = hm.find("origin"); oit != hm.end() && oit->is_array()) {
					ReadOptInt(*oit, 0, heightmap_grid_ox);
					ReadOptInt(*oit, 1, heightmap_grid_oy);
				}

				if (auto git = hm.find("grid"); git != hm.end() && git->is_array()) {
					heightmap_grid.clear();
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

				if (auto rlist = hm.find("regions"); rlist != hm.end() && rlist->is_array()) {
					for (const auto& r : *rlist) {
						if (!r.is_object()) continue;
						int rx = 0, rz = 0, rw = 1, rd = 1;
						auto pit = r.find("position");
						if (pit == r.end() || !pit->is_array() || !ReadOptInt(*pit, 0, rx) || !ReadOptInt(*pit, 1, rz)) {
							continue;
						}
						if (auto sit = r.find("size"); sit != r.end() && sit->is_array()) {
							ReadOptInt(*sit, 0, rw);
							ReadOptInt(*sit, 1, rd);
						}
						rw = std::max(1, rw);
						rd = std::max(1, rd);

						HeightOverride ov;
						if (ParseJsonFloat(r, "height", ov.height)) {
							ov.has_height = true;
						}
						ParseJsonInt(r, "side_tile", ov.side_tile);
						ParseJsonBool(r, "skip", ov.skip_wall);

						for (int dz = 0; dz < rd; ++dz) {
							for (int dx = 0; dx < rw; ++dx) {
								tile_overrides[Raycast::MakeCellKey(rx + dx, rz + dz)] = ov;
							}
						}
					}
				}
				cells_dirty = true;
			}
		}

		auto parse_tile_collections = [&](const nlohmann::ordered_json& col_val) {
			if (col_val.is_null()) {
				upper_tile_rules.clear();
				cells_dirty = true;
				return;
			}
			if (!col_val.is_array()) return;

			for (const auto& entry : col_val) {
				if (!entry.is_object()) continue;

				if (auto cyit = entry.find("cycle"); cyit != entry.end() && cyit->is_array() && !cyit->empty()) {
					std::vector<int> cycle;
					for (const auto& idv : *cyit) {
						if (idv.is_number()) cycle.push_back(idv.get<int>());
					}
					const int n = static_cast<int>(cycle.size());
					if (n > 0) {
						UpperTileRule base_rule = ParseUpperTileRuleJson(entry);
						for (int i = 0; i < n; ++i) {
							const int tile_idx = cycle[i];
							if (tile_idx <= 0) continue;
							UpperTileRule r = base_rule;
							r.angle_variants.clear();
							r.angle_variants.reserve(n);
							for (int k = 0; k < n; ++k) {
								TileAngleVariant av;
								av.defined = true;
								av.tile = cycle[(i + k) % n];
								r.angle_variants.push_back(av);
							}
							upper_tile_rules[tile_idx] = std::move(r);
						}
					}
					continue;
				}

				if (auto tlist = entry.find("tiles"); tlist != entry.end() && tlist->is_array()) {
					for (const auto& idv : *tlist) {
						if (!idv.is_number()) continue;
						const int tile_idx = idv.get<int>();
						if (tile_idx <= 0) continue;
						UpperTileRule r = ParseUpperTileRuleJson(entry, tile_idx);
						AlignAngleVariantsToPlacedTile(r.angle_variants, tile_idx);
						upper_tile_rules[tile_idx] = std::move(r);
					}
				}
			}
			cells_dirty = true;
		};

		auto tilesit = world.find("tiles");
		if (tilesit != world.end() && tilesit->is_object()) {
			const auto& tiles = *tilesit;

			if (auto lit = tiles.find("lower"); lit != tiles.end()) {
				if (lit->is_null()) {
					lower_tile_rules.clear();
					cells_dirty = true;
				} else if (lit->is_object()) {
					for (const auto& [k, v] : lit->items()) {
						const int tile_idx = std::atoi(k.c_str());
						if (tile_idx < 0 || !v.is_object()) continue;
						LowerTileRule rule;
						if (ParseJsonFloat(v, "height", rule.height)) {
							rule.has_height = true;
						}
						ParseJsonInt(v, "side_tile", rule.side_tile);
						ParseJsonBool(v, "skip", rule.skip_wall);
						lower_tile_rules[tile_idx] = rule;
					}
					cells_dirty = true;
				}
			}

			if (auto uit = tiles.find("upper"); uit != tiles.end() && uit->is_null()) {
				upper_tile_rules.clear();
				cells_dirty = true;
			}
		}

		if (auto tcit = world.find("tile_collections"); tcit != world.end()) {
			parse_tile_collections(*tcit);
		}
		if (tilesit != world.end() && tilesit->is_object()) {
			if (auto tcit = tilesit->find("collections"); tcit != tilesit->end()) {
				parse_tile_collections(*tcit);
			}
			if (auto uit = tilesit->find("upper"); uit != tilesit->end() && uit->is_object()) {
				for (const auto& [k, v] : uit->items()) {
					const int tile_idx = std::atoi(k.c_str());
					if (tile_idx <= 0 || !v.is_object()) continue;
					upper_tile_rules[tile_idx] = ParseUpperTileRuleJson(v, tile_idx);
				}
				cells_dirty = true;
			}
		}

		if (auto cmpit = world.find("composites"); cmpit != world.end()) {
			if (cmpit->is_null()) {
				composite_rules.clear();
				cells_dirty = true;
			} else if (cmpit->is_array()) {
				composite_rules.clear();
				for (const auto& entry : *cmpit) {
					if (!entry.is_object()) continue;
					auto tit = entry.find("tiles");
					if (tit == entry.end()) continue;

					CompositeRule rule;
					if (!ParseTileGrid2D(*tit, rule.tiles, rule.cols, rule.rows)) continue;

					rule.height = static_cast<float>(rule.rows);
					ParseJsonFloat(entry, "elevation", rule.z);
					ParseJsonBool(entry, "elevation_relative", rule.z_relative);
					if (ParseJsonFloat(entry, "height", rule.height)) {
						rule.has_height = true;
						rule.height = std::max(0.05f, rule.height);
					}
					if (auto oit = entry.find("offset"); oit != entry.end() && oit->is_array()) {
						ReadOptFloat(*oit, 0, rule.shift_x);
						ReadOptFloat(*oit, 1, rule.shift_y);
					}
					ParseJsonFloat(entry, "depth_bias", rule.depth_bias);

					std::string anchor;
					if (ParseJsonString(entry, "anchor", anchor)) {
						rule.anchor_bottom = (Utils::LowerCase(anchor) != "center");
					}

					ParseJsonBool(entry, "flip_x", rule.flip_x);
					ParseJsonBool(entry, "flip_y", rule.flip_y);
					ParseJsonInt(entry, "rotate", rule.rotate_deg);
					if (auto scit = entry.find("scale"); scit != entry.end() && scit->is_array()) {
						if (ReadOptFloat(*scit, 0, rule.scale_x)) rule.scale_x = std::max(0.05f, rule.scale_x);
						if (ReadOptFloat(*scit, 1, rule.scale_y)) rule.scale_y = std::max(0.05f, rule.scale_y);
					}
					int cop = 255;
					if (ParseJsonInt(entry, "opacity", cop)) {
						rule.opacity = static_cast<uint8_t>(Utils::Clamp(cop, 0, 255));
					}

					ParseJsonFloat(entry, "angle_offset", rule.angle_offset_deg);
					std::string angle_src;
					if (ParseJsonString(entry, "angle_source", angle_src)) {
						rule.angle_relative_to_cam = (Utils::LowerCase(angle_src) == "relative");
					}
					bool mirror_sides = true;
					ParseJsonBool(entry, "mirror_sides", mirror_sides);

					if (auto ait = entry.find("angles"); ait != entry.end() && !ait->is_null()) {
						CompositeAngleVariant base_av;
						base_av.flip_x = rule.flip_x;
						base_av.flip_y = rule.flip_y;
						base_av.rotate_deg = rule.rotate_deg;
						base_av.scale_x = rule.scale_x;
						base_av.scale_y = rule.scale_y;
						base_av.opacity = rule.opacity;

						auto parse_comp_av = [](const nlohmann::ordered_json& j, CompositeAngleVariant& av, bool& out_mirror) -> bool {
							if (j.is_string()) {
								av.defined = true;
								if (Utils::LowerCase(j.get<std::string>()) == "skip") {
									av.visible = false;
								}
								return true;
							}
							if (!j.is_object()) return false;

							av.defined = true;
							bool skip = false;
							if (ParseJsonBool(j, "skip", skip) && skip) av.visible = false;
							ParseJsonBool(j, "visible", av.visible);

							if (auto gt = j.find("tiles"); gt != j.end()) {
								ParseTileGrid2D(*gt, av.tiles, av.cols, av.rows);
							}
							if (ParseJsonFloat(j, "elevation", av.z)) av.has_z = true;
							if (ParseJsonBool(j, "elevation_relative", av.z_relative)) av.has_z_relative = true;
							if (ParseJsonFloat(j, "height", av.height)) {
								av.has_height = true;
								av.height = std::max(0.05f, av.height);
							}
							if (auto scit = j.find("scale"); scit != j.end() && scit->is_array()) {
								if (ReadOptFloat(*scit, 0, av.scale_x)) av.scale_x = std::max(0.05f, av.scale_x);
								if (ReadOptFloat(*scit, 1, av.scale_y)) av.scale_y = std::max(0.05f, av.scale_y);
							}
							if (auto oit = j.find("offset"); oit != j.end() && oit->is_array()) {
								ReadOptFloat(*oit, 0, av.shift_x);
								ReadOptFloat(*oit, 1, av.shift_y);
								av.has_shift = true;
							}
							if (ParseJsonFloat(j, "depth_bias", av.depth_bias)) av.has_depth_bias = true;
							ParseJsonBool(j, "flip_x", av.flip_x);
							ParseJsonBool(j, "flip_y", av.flip_y);
							ParseJsonInt(j, "rotate", av.rotate_deg);
							ParseJsonBool(j, "mirror", out_mirror);
							int op = 255;
							if (ParseJsonInt(j, "opacity", op)) {
								av.opacity = static_cast<uint8_t>(Utils::Clamp(op, 0, 255));
							}
							return true;
						};

						ParseSparse4Angles(*ait, mirror_sides, base_av, parse_comp_av, rule.angle_variants);
					}

					composite_rules.push_back(std::move(rule));
				}
				cells_dirty = true;
			}
		}
	}

	// Sprites / billboards
	if (auto sit = root.find("sprites"); sit != root.end()) {
		if (sit->is_null()) {
			ClearSpriteOverrides();
			ClearHeroSpriteOverride();
			event_overrides.clear();
		} else if (sit->is_object()) {
			const auto& sprites = *sit;
			bool clear_sprites = false;
			if (ParseJsonBool(sprites, "clear", clear_sprites) && clear_sprites) {
				ClearSpriteOverrides();
				ClearHeroSpriteOverride();
				event_overrides.clear();
			}
			ParseJsonBool(sprites, "pixel_match", sprite_pixel_match);
			if (ParseJsonFloat(sprites, "event_height", event_height)) {
				event_height = std::max(0.05f, event_height);
			}
			if (auto scit = sprites.find("scale"); scit != sprites.end() && scit->is_array()) {
				float sx = sprite_scale_x, sy = sprite_scale_y;
				const bool got_x = ReadOptFloat(*scit, 0, sx);
				const bool got_y = ReadOptFloat(*scit, 1, sy);
				if (got_x || got_y) {
					SetSpriteScale(sx, sy);
				}
			}
			if (auto woit = sprites.find("world_offset"); woit != sprites.end() && woit->is_array()) {
				ReadOptFloat(*woit, 0, global_obj_off_x);
				ReadOptFloat(*woit, 1, global_obj_off_y);
			}

			if (auto eit = sprites.find("entities"); eit != sprites.end() && eit->is_array()) {
				for (const auto& entry : *eit) {
					if (!entry.is_object()) continue;

					std::string tag;
					const bool has_tag = ParseJsonString(entry, "tag", tag) && !tag.empty();
					int ev_id = -1;
					const bool has_ev_id = ParseJsonInt(entry, "event_id", ev_id);

					bool remove_entry = false;
					if (ParseJsonBool(entry, "remove", remove_entry) && remove_entry) {
						if (has_tag) {
							RemoveSpriteOverride(tag);
						} else if (has_ev_id) {
							RemoveEventSpriteOverride(ev_id);
						}
						continue;
					}

					bool reset_entry = false;
					ParseJsonBool(entry, "reset", reset_entry);

					SpriteOverride ov;
					if (!reset_entry) {
						if (has_tag) {
							if (auto existing = sprite_overrides.find(tag); existing != sprite_overrides.end()) {
								ov = existing->second;
							}
						} else if (has_ev_id) {
							if (ev_id == 0 && has_hero_override) {
								ov = hero_override;
							} else if (ev_id > 0) {
								if (auto existing = event_overrides.find(ev_id); existing != event_overrides.end()) {
									ov = existing->second;
								}
							}
						}
					}
					if (has_ev_id) {
						ov.event_id = ev_id;
					}

					ParseJsonBool(entry, "visible", ov.visible);
					ParseJsonString(entry, "texture", ov.filename);
					ParseJsonBool(entry, "transparent", ov.transparent);
					if (ParseJsonInt(entry, "opacity", ov.opacity)) {
						ov.opacity = Utils::Clamp(ov.opacity, 0, 255);
					}
					ParseJsonBool(entry, "square", ov.square_tile);

					if (auto pit = entry.find("position"); pit != entry.end() && pit->is_array()) {
						const bool got_x = ReadOptFloat(*pit, 0, ov.world_x);
						ReadOptFloat(*pit, 1, ov.z);          // Y -> elevation
						const bool got_z = ReadOptFloat(*pit, 2, ov.world_y); // Z -> north/south
						if (got_x || got_z) {
							ov.has_world_pos = true;
						}
					}
					ParseJsonBool(entry, "elevation_relative", ov.z_relative);

					if (auto dit = entry.find("position_delta"); dit != entry.end() && dit->is_array()) {
						float dx = 0.0f, dy = 0.0f, dz = 0.0f;
						const bool got_x = ReadOptFloat(*dit, 0, dx);
						ReadOptFloat(*dit, 1, dy); // Y delta -> elevation
						const bool got_z = ReadOptFloat(*dit, 2, dz); // Z delta -> north/south
						if (got_x || got_z) {
							ov.world_x += dx;
							ov.world_y += dz;
							ov.has_world_pos = true;
						}
						ov.z += dy;
					}

					if (auto oit = entry.find("offset"); oit != entry.end() && oit->is_array()) {
						ReadOptFloat(*oit, 0, ov.shift_x);
						ReadOptFloat(*oit, 1, ov.shift_y);
					}
					if (auto soit = entry.find("screen_offset"); soit != entry.end() && soit->is_array()) {
						ReadOptFloat(*soit, 0, ov.off_x);
						ReadOptFloat(*soit, 1, ov.off_y);
					}
					if (ParseJsonFloat(entry, "height", ov.world_height)) {
						ov.has_world_height = true;
						ov.world_height = std::max(0.05f, ov.world_height);
					}
					if (auto scit = entry.find("scale"); scit != entry.end() && scit->is_array()) {
						if (ReadOptFloat(*scit, 0, ov.scale_x)) ov.scale_x = std::max(0.05f, ov.scale_x);
						if (ReadOptFloat(*scit, 1, ov.scale_y)) ov.scale_y = std::max(0.05f, ov.scale_y);
					}
					ParseJsonFloat(entry, "depth_bias", ov.depth_bias);

					if (auto sheetit = entry.find("sheet"); sheetit != entry.end() && sheetit->is_object()) {
						const auto& sheet = *sheetit;
						if (auto fsit = sheet.find("frame_size"); fsit != sheet.end() && fsit->is_array()) {
							ReadOptInt(*fsit, 0, ov.frame_width);
							ReadOptInt(*fsit, 1, ov.frame_height);
						}
						ParseJsonInt(sheet, "angles", ov.angles);
						ParseJsonInt(sheet, "frames", ov.frames);
						ParseJsonInt(sheet, "anim_speed", ov.anim_speed);
						ParseJsonBool(sheet, "follow_facing", ov.follow_facing);
						ParseJsonBool(sheet, "reverse_angles", ov.reverse_angles);
						ParseJsonFloat(sheet, "angle_offset", ov.angle_offset_deg);
					}

					ov.angles = std::max(1, ov.angles);
					ov.frames = std::max(1, ov.frames);

					if (has_tag) {
						SetSpriteOverride(std::move(tag), std::move(ov));
					} else if (ov.event_id == 0) {
						SetHeroSpriteOverride(std::move(ov));
					} else if (ov.event_id > 0) {
						SetEventSpriteOverride(ov.event_id, std::move(ov));
					}
				}
			}
		}
	}

	return true;
}
#endif
