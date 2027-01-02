#ifndef EP_MULTIPLAYER_REMOTE_ACTOR_H
#define EP_MULTIPLAYER_REMOTE_ACTOR_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <lcf/rpg/savepartylocation.h>
#include "drawable.h"
#include "game_character.h"
#include "multiplayer/protocol.h"
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "drawable_list.h"
#include "drawable_mgr.h"
#include "scene.h"
#include "memory_management.h"
#include "multiplayer/mp_sync_helpers.h"
#include "multiplayer/overhead_badge.h"
class BattleAnimationMap;
class Bitmap;
class Sprite_Character;

namespace Multiplayer {

class RemoteActor : public Game_CharacterDataStorage<lcf::rpg::SavePartyLocation> {
public:
	using Game_Character::Update;
	using Game_Character::SetMaxStopCountForStep;

	explicit RemoteActor(uint32_t id)
		: Game_CharacterDataStorage<lcf::rpg::SavePartyLocation>(RemotePlayer)
		, actor_id(id)
	{
		SetDirection(lcf::rpg::EventPage::Direction_down);
		SetFacing(lcf::rpg::EventPage::Direction_down);
		SetMoveSpeed(4);
		SetAnimationType(lcf::rpg::EventPage::AnimType_non_continuous);
		SetThrough(true);
		SetLayer(lcf::rpg::EventPage::Layers_same);
	}

	bool IsSpawnedVisible() const { return spawned_visible; }
	void SetSpawnedVisible(bool v) { spawned_visible = v; }

	float GetFadeAlpha() const { return fade_alpha; }
	void SetFadeAlpha(float alpha) { fade_alpha = std::clamp(alpha, 0.0f, 1.0f); }
	void StepFade(float delta) { SetFadeAlpha(fade_alpha + delta); }

	uint8_t GetVehicleType() const { return vehicle_type; }
	int GetAltitude() const { return altitude; }

	void ApplyVisualState(const ActorVisualState& s) {
		ActorVisualState clean = s;
		SanitizeActorVisualState(clean);
		SetTransparency(clean.transparency);
		SetSpriteHidden(clean.IsHidden());
		SetAnimPaused(clean.IsAnimPaused());
		// SetAnimationType calls SetFacingLocked(IsDirectionFixedAnimationType(anim_type)),
		// so lock_facing MUST be applied afterward to avoid clobbering it back to false.
		SetAnimationType(static_cast<lcf::rpg::EventPage::AnimType>(clean.anim_type));
		SetFacingLocked(clean.IsFacingLocked());
		SetMoveFrequency(clean.move_frequency);
		SetLayer(clean.layer);
		vehicle_type = clean.vehicle_type;
		altitude = clean.altitude;
		SetFlying(vehicle_type == 3 && altitude > 0);
	}

	void SetRepeatingFlash(int32_t r, int32_t g, int32_t b, int32_t power, int frames) {
		has_repeating_flash = true;
		repeating_flash = {r, g, b, power, static_cast<uint16_t>(std::clamp(frames, 0, static_cast<int>(MAX_FLASH_FRAMES)))};
	}
	void ClearRepeatingFlash() { has_repeating_flash = false; }
	bool HasRepeatingFlash() const { return has_repeating_flash; }
	int GetRepeatingFlashFrames() const { return repeating_flash.frames; }
	void TickRepeatingFlash() {
		if (has_repeating_flash) {
			Flash(repeating_flash.r, repeating_flash.g, repeating_flash.b,
			      repeating_flash.power, repeating_flash.frames);
		}
	}

	int GetOpacity() const override {
		if (!spawned_visible || fade_alpha <= 0.0f) {
			return 0;
		}
		return static_cast<int>(std::lround(Game_Character::GetOpacity() * fade_alpha));
	}

	int GetScreenY(bool apply_jump = true) const override {
		return Game_Character::GetScreenY(apply_jump) - altitude;
	}

	Drawable::Z_t GetScreenZ(int x_offset, int y_offset) const override {
		return Game_Character::GetScreenZ(x_offset, y_offset) + (actor_id & 0x0FFFu);
	}

	void UpdateNextMovementAction() override {}

	void UpdateAnimation() override {
		if (vehicle_type == 3) {
			if (!IsJumping() && IsFlying()) {
				const auto limit = GetStopCount() ? 16 : 12;
				IncAnimCount();
				if (GetAnimCount() >= limit) {
					IncAnimFrame();
				}
			} else {
				ResetAnimation();
			}
			return;
		}
		Game_Character::UpdateAnimation();
	}

	void UpdateMovement(int amount) override {
		int rem = GetRemainingStep() - amount;
		if (rem <= 0) {
			SetRemainingStep(0);
			SetJumping(false);
		} else {
			SetRemainingStep(rem);
		}
		SetStopCount(0);
	}

private:
	uint32_t actor_id = 0;
	bool spawned_visible = false;
	float fade_alpha = 0.0f;
	uint8_t vehicle_type = 0;
	int altitude = 0;
	bool has_repeating_flash = false;
	FlashParams repeating_flash;
};


struct LocalDrawableListGuard {
	DrawableList* prev = nullptr;
	std::optional<DrawableList> fallback;
	bool active = false;

	static DrawableList* MapDrawableList() {
		auto s = Scene::Find(Scene::Map);
		return s ? &s->GetDrawableList() : nullptr;
	}

	LocalDrawableListGuard() : LocalDrawableListGuard(MapDrawableList()) {}
	explicit LocalDrawableListGuard(DrawableList* target) {
		prev = DrawableMgr::GetLocalListPtr();
		if (!target && !prev) {
			fallback.emplace();
			target = &*fallback;
		}
		if (target && target != prev) {
			DrawableMgr::SetLocalList(target);
			active = true;
		}
	}
	~LocalDrawableListGuard() {
		if (active) DrawableMgr::SetLocalList(prev);
	}
	LocalDrawableListGuard(const LocalDrawableListGuard&) = delete;
	LocalDrawableListGuard& operator=(const LocalDrawableListGuard&) = delete;
};

class RemoteAirshipShadow final : public Drawable {
public:
	RemoteAirshipShadow(const RemoteActor* actor, int x_offset = 0, int y_offset = 0);
	void Draw(Bitmap& dst) override;
	void Update();

private:
	const RemoteActor* actor = nullptr;
	int x_offset = 0;
	int y_offset = 0;
};

struct RemotePlayerEntry {
	uint32_t player_id = 0;
	std::string name;
	std::deque<StepCommand> step_queue;
	std::unique_ptr<RemoteActor> actor;
	std::unique_ptr<Sprite_Character> sprite;
	std::vector<std::unique_ptr<Sprite_Character>> clone_sprites;
	std::vector<std::unique_ptr<RemoteAirshipShadow>> airship_shadows;
	std::unique_ptr<OverheadBadge> badge;
	std::unique_ptr<BattleAnimationMap> battle_animation;
	bool fading_in = false;

	RemotePlayerEntry() = default;
	RemotePlayerEntry(RemotePlayerEntry&&) noexcept = default;
	RemotePlayerEntry& operator=(RemotePlayerEntry&&) noexcept = default;
	~RemotePlayerEntry();

	void DetachDrawables(DrawableList* list = LocalDrawableListGuard::MapDrawableList());
};

} // namespace Multiplayer

#endif
