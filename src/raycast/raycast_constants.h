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

#ifndef EP_RAYCAST_CONSTANTS_H
#define EP_RAYCAST_CONSTANTS_H

#include <array>
#include <cstdint>
#include "options.h"

namespace Raycast {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

constexpr int kMinFovDeg = 15;
constexpr int kMaxFovDeg = 150;
constexpr float kMinPitchDeg = -70.0f;
constexpr float kMaxPitchDeg = 70.0f;

constexpr float kZScaleFactor = 0.5f;
constexpr float kFlightElevationMult = 0.6f;
constexpr float kJumpHeightScale = 1.0f / 4.0f;

constexpr float kThirdPersonCamZBoost = 0.15f;
constexpr float kThirdPersonWallMargin = 0.25f;
constexpr float kThirdPersonSideRayOffset = 0.25f;
constexpr float kThirdPersonMinHeroDepth = 0.50f;
constexpr float kThirdPersonHeroDepthBias = 0.25f;

constexpr std::array<float, 6> kFreeMoveSpeeds = {
	0.03f, 0.04f, 0.055f, 0.07f, 0.09f, 0.12f
};
constexpr std::array<float, 6> kFreeTurnSpeeds = {
	0.025f, 0.035f, 0.045f, 0.055f, 0.065f, 0.08f
};

constexpr int kLegacyWallTerrainIdx = 1;
constexpr int kLegacySkipTerrainIdx = 2;

constexpr int kTileShift = 4;
constexpr int kTileMask = TILE_SIZE - 1;
constexpr float kTileSizeF = static_cast<float>(TILE_SIZE);
constexpr float kCharSpriteHeightF = static_cast<float>(TILE_SIZE * 2);
constexpr float kTileWrapBias = 16384.0f;
constexpr int kTileWrapBiasI = 16384;

constexpr uint8_t kFaceNorth = 1 << 0;
constexpr uint8_t kFaceSouth = 1 << 1;
constexpr uint8_t kFaceEast = 1 << 2;
constexpr uint8_t kFaceWest = 1 << 3;
constexpr uint8_t kFaceAll = 0x0F;

static_assert((TILE_SIZE & (TILE_SIZE - 1)) == 0, "TILE_SIZE must be a power of 2");
static_assert((1 << kTileShift) == TILE_SIZE, "kTileShift must match TILE_SIZE");

} // namespace Raycast

#endif
