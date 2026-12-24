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

#ifndef EP_RAYCAST_MATH_H
#define EP_RAYCAST_MATH_H

#include <cmath>
#include <cstdint>
#include "compiler.h"
#include "raycast/raycast_constants.h"

namespace Raycast {

EP_ALWAYS_INLINE int64_t MakeCellKey(int x, int y) {
	return (static_cast<int64_t>(y) << 32) | static_cast<uint32_t>(x);
}

EP_ALWAYS_INLINE bool IsPow2(int v) {
	return v > 0 && (v & (v - 1)) == 0;
}

EP_ALWAYS_INLINE int FastFloor(float v) {
	return static_cast<int>(v + kTileWrapBias) - kTileWrapBiasI;
}

EP_ALWAYS_INLINE int SafeFloor(float v) {
	if (v > -kTileWrapBias && v < kTileWrapBias) {
		return FastFloor(v);
	}
	return static_cast<int>(std::floor(v));
}

EP_ALWAYS_INLINE int FloorFP16(int64_t v) {
	static_assert((-1 >> 1) == -1, "Signed right shift must be arithmetic");
	return static_cast<int>(v >> 16);
}

EP_ALWAYS_INLINE int WrapInt(int v, int size, bool pow2, int mask) {
	if (pow2) return v & mask;
	v %= size;
	return v < 0 ? v + size : v;
}

inline float NormalizeAngle(float angle) {
	angle = std::fmod(angle, kTwoPi);
	if (angle < 0.0f) {
		angle += kTwoPi;
	}
	return angle;
}

inline float ShortestAngleDelta(float from, float to) {
	float diff = std::fmod(to - from + kPi, kTwoPi);
	if (diff < 0.0f) {
		diff += kTwoPi;
	}
	return diff - kPi;
}

inline float WrapCoord(float v, int size) {
	if (size <= 0) {
		return v;
	}
	const float fsize = static_cast<float>(size);
	v = std::fmod(v, fsize);
	if (v < 0.0f) {
		v += fsize;
	}
	if (v >= fsize) {
		v = 0.0f;
	}
	return v;
}

inline float ShortestLinearDelta(float from, float to, bool loop, int size) {
	float d = to - from;
	if (loop && size > 0) {
		const float fsize = static_cast<float>(size);
		const float half = fsize * 0.5f;
		if (d > half) {
			d -= fsize;
		} else if (d < -half) {
			d += fsize;
		}
	}
	return d;
}

inline float DirectionToAngle(int dir) {
	return NormalizeAngle((dir - 1) * (kPi * 0.5f));
}

inline int AngleToDirection(float angle) {
	float deg = NormalizeAngle(angle) * kRadToDeg + 45.0f;
	return (static_cast<int>(deg / 90.0f) + 1) % 4;
}

EP_ALWAYS_INLINE int ProjectEdgeY(float horizon_y, float camera_z, float world_z, float focal_over_dist) {
	return static_cast<int>(std::ceil(horizon_y + (camera_z - world_z) * focal_over_dist - 0.5f));
}

EP_ALWAYS_INLINE float ComputeWallU(float cam_x, float cam_y, float dist,
	float ray_dir_x, float ray_dir_y, int entry_side) {
	float wall_x = (entry_side == 0) ? (cam_y + dist * ray_dir_y) : (cam_x + dist * ray_dir_x);
	wall_x -= std::floor(wall_x);
	if ((entry_side == 0 && ray_dir_x < 0.0f) || (entry_side == 1 && ray_dir_y > 0.0f)) {
		wall_x = 1.0f - wall_x;
	}
	return wall_x;
}

EP_ALWAYS_INLINE uint8_t GetHitFaceMask(int entry_side, float ray_dir_x, float ray_dir_y) {
	if (entry_side == 0) {
		return (ray_dir_x > 0.0f) ? kFaceWest : kFaceEast;
	}
	return (ray_dir_y > 0.0f) ? kFaceNorth : kFaceSouth;
}

} // namespace Raycast

#endif
