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
#include "game_player.h"
#include "async_handler.h"
#include "game_actor.h"
#include "game_map.h"
#include "game_message.h"
#include "game_party.h"
#include "game_system.h"
#include "game_screen.h"
#include "game_pictures.h"
#include "input.h"
#include "main_data.h"
#include "options.h"
#include "player.h"
#include "util_macro.h"
#include "game_switches.h"
#include "output.h"
#include "rand.h"
#include "utils.h"
#include <lcf/reader_util.h>
#include <lcf/scope_guard.h>
#include "scene_battle.h"
#include "scene_menu.h"
#include <lcf/rpg/savetarget.h>
#include <algorithm>
#include <cmath>
#include "scene_gameover.h"
#include "cute_c2.h"

Game_Player::Game_Player(): Game_PlayerBase(Player)
{
	SetDirection(lcf::rpg::EventPage::Direction_down);
	SetMoveSpeed(4);
	SetAnimationType(lcf::rpg::EventPage::AnimType_non_continuous);
}

void Game_Player::SetSaveData(lcf::rpg::SavePartyLocation save)
{
	*data() = std::move(save);

	SanitizeData("Party");

	// RPG_RT will always reset the hero graphic on loading a save, even if
	// a move route changed the graphic.
	ResetGraphic();

	//if (true) { // TODO - PIXELMOVE
	if (Player::game_config.allow_pixel_movement.Get()) {
		real_x = (float)GetX();
		real_y = (float)GetY();
		sync_overlapping_events = true;
	} // END - PIXELMOVE
}

lcf::rpg::SavePartyLocation Game_Player::GetSaveData() const {
	return *data();
}

Drawable::Z_t Game_Player::GetScreenZ(int x_offset, int y_offset) const {
	// Player is always "same layer as hero".
	// When the Player is on the same Y-coordinate as an event the Player is always rendered first.
	// This is different to events where, when Y is the same, the highest X-coordinate is rendered first.
	// To ensure this, fake a very high X-coordinate of 65535 (all bits set)
	// See base function for full explanation of the bitmask
	return Game_Character::GetScreenZ(x_offset, y_offset) | (0xFFFFu << 16u);
}

void Game_Player::ReserveTeleport(int map_id, int x, int y, int direction, TeleportTarget::Type tt) {
	teleport_target = TeleportTarget(map_id, x, y, direction, tt);

	FileRequestAsync* request = Game_Map::RequestMap(map_id);
	request->Start();
}

void Game_Player::ReserveTeleport(const lcf::rpg::SaveTarget& target) {
	const auto* target_map_info = &Game_Map::GetMapInfo(target.map_id);

	if (target_map_info->type == lcf::rpg::TreeMap::MapType_area) {
		// Area: Obtain the map the area belongs to
		target_map_info = &Game_Map::GetParentMapInfo(*target_map_info);
	}

	ReserveTeleport(target_map_info->ID, target.map_x, target.map_y, Down, TeleportTarget::eSkillTeleport);

	if (target.switch_on) {
		Main_Data::game_switches->Set(target.switch_id, true);
		Game_Map::SetNeedRefresh(true);
	}
}

void Game_Player::PerformTeleport() {
	assert(IsPendingTeleport());
	if (!IsPendingTeleport()) {
		return;
	}

	if (teleport_target.GetMapId() <= 0) {
		Output::Error("Invalid Teleport map id! mapid={} x={} y={} d={}", teleport_target.GetMapId(),
				teleport_target.GetX(), teleport_target.GetY(), teleport_target.GetDirection());
	}

	const auto map_changed = (GetMapId() != teleport_target.GetMapId());
	MoveTo(teleport_target.GetMapId(), teleport_target.GetX(), teleport_target.GetY());

	if (teleport_target.GetDirection() >= 0) {
		SetDirection(teleport_target.GetDirection());
		UpdateFacing();
	}

	if (map_changed && teleport_target.GetType() != TeleportTarget::eAsyncQuickTeleport) {
		Main_Data::game_screen->OnMapChange();
		Main_Data::game_pictures->OnMapChange();
		Game_Map::GetInterpreter().OnMapChange();
	}

	ResetTeleportTarget();
}

void Game_Player::MoveTo(int map_id, int x, int y) {
	const auto map_changed = (GetMapId() != map_id);

	Game_Character::MoveTo(map_id, x, y);
	SetTotalEncounterRate(0);
	SetMenuCalling(false);
	step_distance_accum = 0.0f;
	tile_step_completed = false;

	//UpdateScroll(1, 0); // TODO - PIXELMOVE

	auto* vehicle = GetVehicle();
	if (vehicle) {
		// RPG_RT doesn't check the aboard flag for this one
		vehicle->MoveTo(map_id, x, y);
	}

	if (map_changed) {
		// FIXME: Assert map pre-loaded in cache.

		// pan_state does not reset when you change maps.
		data()->pan_speed = lcf::rpg::SavePartyLocation::kPanSpeedDefault;
		data()->pan_finish_x = GetDefaultPanX();
		data()->pan_finish_y = GetDefaultPanY();
		data()->pan_current_x = GetDefaultPanX();
		data()->pan_current_y = GetDefaultPanY();
		maniac_pan_current_x = static_cast<double>(GetDefaultPanX());
		maniac_pan_current_y = static_cast<double>(GetDefaultPanY());

		ResetAnimation();

		auto map = Game_Map::LoadMapFile(GetMapId());

		Game_Map::Setup(std::move(map));
		Game_Map::PlayBgm();

		// This Fixes an RPG_RT bug where the jumping flag doesn't get reset
		// if you change maps during a jump
		SetJumping(false);
	} else {
		/*
		Game_Map::SetPositionX(GetSpriteX() - GetPanX());
		Game_Map::SetPositionY(GetSpriteY() - GetPanY());
		*/

		//if (true) { // TODO - PIXELMOVE
		if (Player::game_config.allow_pixel_movement.Get()) {
			Game_Map::SetPositionX(real_x * SCREEN_TILE_SIZE - SCREEN_TILE_SIZE / 2 - GetPanX());
			Game_Map::SetPositionY(real_y * SCREEN_TILE_SIZE + SCREEN_TILE_SIZE / 2 - GetPanY());
		} else {
			Game_Map::SetPositionX(GetSpriteX() - GetPanX());
			Game_Map::SetPositionY(GetSpriteY() - GetPanY());
		} // END PIXELMOVE
	}

	ResetGraphic();
	SyncOverlappingTouchEvents();
}

bool Game_Player::MakeWay(int from_x, int from_y, int to_x, int to_y) {
	if (IsAboard()) {
		return GetVehicle()->MakeWay(from_x, from_y, to_x, to_y);
	}

	return Game_Character::MakeWay(from_x, from_y, to_x, to_y);
}

void Game_Player::MoveRouteSetSpriteGraphic(std::string sprite_name, int index) {
	auto* vh = GetVehicle();
	if (vh) {
		vh->MoveRouteSetSpriteGraphic(std::move(sprite_name), index);
	} else {
		Game_Character::MoveRouteSetSpriteGraphic(std::move(sprite_name), index);
	}
}

void Game_Player::UpdateScroll(int amount, bool was_jumping) {
	if (Player::game_config.allow_pixel_movement.Get()) {
		if (IsPanLocked()) {
			return;
		}

		const auto map_width = Game_Map::GetTilesX() * SCREEN_TILE_SIZE;
		const auto map_height = Game_Map::GetTilesY() * SCREEN_TILE_SIZE;

		int screen_offset_x = 0;
		if (Player::game_config.fake_resolution.Get()) {
			int map_width_in_pixels = Game_Map::GetTilesX() * TILE_SIZE;
			if (map_width_in_pixels < Player::screen_width) {
				screen_offset_x = ((Player::screen_width - map_width_in_pixels) / 2 / TILE_SIZE) * SCREEN_TILE_SIZE;
			}
		}
		int screen_offset_y = 0;
		if (Player::game_config.fake_resolution.Get()) {
			int map_height_in_pixels = Game_Map::GetTilesY() * TILE_SIZE;
			if (map_height_in_pixels < Player::screen_height) {
				screen_offset_y = ((Player::screen_height - map_height_in_pixels) / 2 / TILE_SIZE) * SCREEN_TILE_SIZE;
			}
		}

		int dx = static_cast<int>(real_x * SCREEN_TILE_SIZE) - SCREEN_TILE_SIZE / 2 - Game_Map::GetPositionX() - GetPanX() + screen_offset_x;
		int dy = static_cast<int>(real_y * SCREEN_TILE_SIZE) + SCREEN_TILE_SIZE / 2 - Game_Map::GetPositionY() - GetPanY() + screen_offset_y;

		if (Game_Map::LoopHorizontal()) {
			dx = Utils::PositiveModulo(dx + map_width / 2, map_width) - map_width / 2;
		}
		if (Game_Map::LoopVertical()) {
			dy = Utils::PositiveModulo(dy + map_height / 2, map_height) - map_height / 2;
		}

		Game_Map::Scroll(dx, dy);
		return;
	}

	if (IsPanLocked()) {
		return;
	}

	const auto map_width = Game_Map::GetTilesX() * SCREEN_TILE_SIZE;
	const auto map_height = Game_Map::GetTilesY() * SCREEN_TILE_SIZE;

	// When using FakeResolution mode, if the map is too small to fit the screen
	// we need to calculate the black border offset, in case of a looping map for example
	int screen_offset_x = 0;
	if (Player::game_config.fake_resolution.Get()) {
		int map_width_in_pixels = Game_Map::GetTilesX() * TILE_SIZE;
		if (map_width_in_pixels < Player::screen_width) {
			screen_offset_x = ((Player::screen_width - map_width_in_pixels) / 2 / TILE_SIZE) * SCREEN_TILE_SIZE;
		}
	}
	int screen_offset_y = 0;
	if (Player::game_config.fake_resolution.Get()) {
		int map_height_in_pixels = Game_Map::GetTilesY() * TILE_SIZE;
		if (map_height_in_pixels < Player::screen_height) {
			screen_offset_y = ((Player::screen_height - map_height_in_pixels) / 2 / TILE_SIZE) * SCREEN_TILE_SIZE;
		}
	}

	auto dx = (GetX() * SCREEN_TILE_SIZE) - Game_Map::GetPositionX() - GetPanX() + screen_offset_x;
	auto dy = (GetY() * SCREEN_TILE_SIZE) - Game_Map::GetPositionY() - GetPanY() + screen_offset_y;

	dx = Utils::PositiveModulo(dx + map_width / 2, map_width) - map_width / 2;
	dy = Utils::PositiveModulo(dy + map_height / 2, map_height) - map_height / 2;

	// If sx or sy equals zero, no scrolling is needed in the corresponding direction
	const auto sx = Utils::Signum(dx);
	const auto sy = Utils::Signum(dy);

	if (was_jumping) {
		const auto jdx = sx * std::abs(GetX() - GetBeginJumpX());
		const auto jdy = sy * std::abs(GetY() - GetBeginJumpY());

		Game_Map::Scroll(amount * jdx, amount * jdy);

		if (!IsJumping()) {
			// RPG does this to fix rounding errors?
			const auto x = SCREEN_TILE_SIZE * Utils::RoundTo<int>(Game_Map::GetPositionX() / static_cast<double>(SCREEN_TILE_SIZE));
			const auto y = SCREEN_TILE_SIZE * Utils::RoundTo<int>(Game_Map::GetPositionY() / static_cast<double>(SCREEN_TILE_SIZE));

			// RPG_RT does adjust map position, but not panorama!
			Game_Map::SetPositionX(x, false);
			Game_Map::SetPositionY(y, false);
		}
		return;
	}

	int move_sx = 0;
	int move_sy = 0;
	const auto d = GetDirection();
	if (sy < 0 && (d == Up || d == UpRight || d == UpLeft)) {
		move_sy = sy;
	}
	if (sy > 0 && (d == Down || d == DownRight || d == DownLeft)) {
		move_sy = sy;
	}
	if (sx > 0 && (d == Right || d == UpRight || d == DownRight)) {
		move_sx = sx;
	}
	if (sx < 0 && (d == Left || d == UpLeft || d == DownLeft)) {
		move_sx = sx;
	}

	Game_Map::Scroll(move_sx * amount, move_sy * amount);
}

bool Game_Player::UpdateAirship() {
	auto* vehicle = GetVehicle();

	// RPG_RT doesn't check vehicle, but we have to as we don't have another way to fetch it.
	// Also in vanilla RPG_RT it's impossible for the hero to fly without the airship.
	if (vehicle && vehicle->IsFlying()) {
		if (vehicle->AnimateAscentDescent()) {
			if (!vehicle->IsFlying()) {
				// If we landed, them disembark
				Main_Data::game_player->SetFlying(vehicle->IsFlying());
				data()->aboard = false;
				SetFacing(Down);
				data()->vehicle = 0;
				SetMoveSpeed(data()->preboard_move_speed);

				Main_Data::game_system->BgmPlay(Main_Data::game_system->GetBeforeVehicleMusic());
			}

			return true;
		}
	}
	return false;
}

void Game_Player::UpdateNextMovementAction() {
	canMove = false;

	if (UpdateAirship()) {
		return;
	}

	UpdateMoveRoute(data()->move_route_index, data()->move_route, true);

	if (Game_Map::GetInterpreter().IsRunning()) {
		SetMenuCalling(false);
		return;
	}

	if (IsPaused() || IsMoveRouteOverwritten() || Game_Message::IsMessageActive()) {
		return;
	}

	if (IsEncounterCalling()) {
		SetMenuCalling(false);
		SetEncounterCalling(false);

		BattleArgs args;
		if (Game_Map::PrepareEncounter(args)) {
			Scene::instance->SetRequestedScene(Scene_Battle::Create(std::move(args)));
			return;
		}
	}

	if (IsMenuCalling()) {
		SetMenuCalling(false);

		ResetAnimation();
		Main_Data::game_system->SePlay(Main_Data::game_system->GetSystemSE(Main_Data::game_system->SFX_Decision));
		Game_Map::GetInterpreter().RequestMainMenuScene();
		return;
	}

	CheckEventTriggerHere({ lcf::rpg::EventPage::Trigger_collision }, false);

	if (Game_Map::IsAnyEventStarting()) {
		return;
	}

	canMove = true;

	int move_dir = -1;

	if (Player::game_config.allow_pixel_movement.Get()) {
		int dx = Input::IsPressed(Input::RIGHT) - Input::IsPressed(Input::LEFT);
		int dy = Input::IsPressed(Input::DOWN) - Input::IsPressed(Input::UP);

		int dir8 = 5 + dx - dy * 3;

		switch (dir8) {
			case 2:
				move_dir = Down;
				break;
			case 4:
				move_dir = Left;
				break;
			case 6:
				move_dir = Right;
				break;
			case 8:
				move_dir = Up;
				break;
			case 1:
				move_dir = DownLeft;
				break;
			case 3:
				move_dir = DownRight;
				break;
			case 7:
				move_dir = UpLeft;
				break;
			case 9:
				move_dir = UpRight;
				break;
		}
	} else {
		switch (Input::dir4) {
			case 2:
				move_dir = Down;
				break;
			case 4:
				move_dir = Left;
				break;
			case 6:
				move_dir = Right;
				break;
			case 8:
				move_dir = Up;
				break;
		}
	}

	tile_step_completed = false;

	if (move_dir >= 0) {
		SetThrough((Player::debug_flag && Input::IsPressed(Input::DEBUG_THROUGH)) || data()->move_route_through);
		Move(move_dir);
		ResetThrough();
		if (IsStopping() && !moved_this_frame) {
			int dir = Player::game_config.allow_pixel_movement.Get() ? GetFacing() : GetDirection();
			int front_x = Game_Map::XwithDirection(GetX(), dir);
			int front_y = Game_Map::YwithDirection(GetY(), dir);
			CheckEventTriggerThere({lcf::rpg::EventPage::Trigger_touched, lcf::rpg::EventPage::Trigger_collision}, front_x, front_y, false);
		}
	}

	const bool allow_action = Player::game_config.allow_pixel_movement.Get()
		? !IsJumping()
		: IsStopping();
	if (allow_action && Input::IsTriggered(Input::DECISION)) {
		if (!GetOnOffVehicle()) {
			CheckActionEvent();
		}
		if (!moved_this_frame && IsStopping()) {
			return;
		}
	}

	if (Player::game_config.allow_pixel_movement.Get()) {
		if (!tile_step_completed) {
			return;
		}
	} else if (IsStopping()) {
		return;
	}

	Main_Data::game_party->IncSteps();
	if (Main_Data::game_party->ApplyStateDamage()) {
		Main_Data::game_screen->FlashMapStepDamage();
	}
	UpdateEncounterSteps();
}

void Game_Player::UpdateMovement(int amount) {
	const bool was_jumping = IsJumping();

	Game_Character::UpdateMovement(amount);

	UpdateScroll(amount, was_jumping);

	if (!IsMoveRouteOverwritten() && IsStopping()) {
		TriggerSet triggers = { lcf::rpg::EventPage::Trigger_touched, lcf::rpg::EventPage::Trigger_collision };
		CheckEventTriggerHere(triggers, false);
	}
}

void Game_Player::Update() {
	// PIXELMOVE: Handle the smooth, multi-frame transition for boarding/unboarding.
	if (Player::game_config.allow_pixel_movement.Get() && IsBoardingOrUnboarding()) {
		if (data()->boarding) {
			Game_Vehicle* vehicle = GetVehicle();
			if (vehicle) {
				// Move towards the vehicle's center
				SetMoveTowardTarget(vehicle->real_x, vehicle->real_y, false);
				if (!UpdateMoveTowardTarget()) {
					// Arrived at the vehicle, finalize state
					data()->boarding = false;
					data()->aboard = true;
					SetFacing(Left); // RPG_RT behavior
					SetMoveSpeed(vehicle->GetMoveSpeed());
				}
			}
		} else if (data()->unboarding) {
			if (!UpdateMoveTowardTarget()) {
				// Arrived at shore, finalize state
				data()->unboarding = false;
			}
		}
		// Call base update to handle animations, but skip player input processing
		Game_Character::Update();
		// Early return to prevent normal movement logic from running
		return;
	}

	Game_Character::Update();
	if (Player::game_config.allow_pixel_movement.Get()) {
		if (sync_overlapping_events) {
			SyncOverlappingTouchEvents();
		}
		if (!IsJumping()) {
			UpdateScroll(0, false);
			if (moved_this_frame && !IsMoveRouteOverwritten()) {
				TriggerSet triggers = { lcf::rpg::EventPage::Trigger_touched, lcf::rpg::EventPage::Trigger_collision };
				CheckEventTriggerHere(triggers, false);
			}
		}
	}
	if (IsStopping()) {
		if (!Player::game_config.allow_pixel_movement.Get()) {
			if (data()->boarding) {
				// Boarding completed
				data()->aboard = true;
				data()->boarding = false;
				// Note: RPG_RT ignores the lock_facing flag here!
				SetFacing(Left);

				auto* vehicle = GetVehicle();
				SetMoveSpeed(vehicle->GetMoveSpeed());
			}
			if (data()->unboarding) {
				// Unboarding completed
				data()->unboarding = false;
			}
		}
	}

	auto* vehicle = GetVehicle();

	if (IsAboard() && vehicle) {
		vehicle->SyncWithRider(this);
	}

	UpdatePan();

	// ESC-Menu calling
	if (Main_Data::game_system->GetAllowMenu()
			&& !Game_Message::IsMessageActive()
			&& !Game_Map::GetInterpreter().IsRunning())
	{
		if (Input::IsTriggered(Input::CANCEL)) {
			SetMenuCalling(true);
		}
	}
}

bool Game_Player::CheckActionEvent() {
	if (IsFlying()) {
		return false;
	}

	bool result = false;

	int front_x = Game_Map::XwithDirection(GetX(), GetDirection());
	int front_y = Game_Map::YwithDirection(GetY(), GetDirection());

	// Check for "Action Key" on events in front of the player (Same as Hero layer)
	result |= CheckEventTriggerThere({lcf::rpg::EventPage::Trigger_action}, front_x, front_y, true);

	// Check for "Action Key" on events the player is standing on (Above/Below Hero layers)
	result |= CheckEventTriggerHere({lcf::rpg::EventPage::Trigger_action}, true);

	// Counter tile logic
	// Counter tile loop stops only if you talk to an action event.
	bool got_action = result;
	for (int i = 0; !got_action && i < 3; ++i) {
		if (!Game_Map::IsCounter(front_x, front_y)) {
			break;
		}

		front_x = Game_Map::XwithDirection(front_x, GetDirection());
		front_y = Game_Map::YwithDirection(front_y, GetDirection());

		got_action |= CheckEventTriggerThere({lcf::rpg::EventPage::Trigger_action}, front_x, front_y, true);
	}
	result |= got_action;

	return result || got_action;
}

void Game_Player::SyncOverlappingTouchEvents() {
	overlapping_touch_events.clear();
	sync_overlapping_events = false;

	if (!Player::game_config.allow_pixel_movement.Get()) {
		return;
	}

	c2Circle self;
	c2Circle other;
	self.p = c2V(real_x, real_y);
	self.r = 0.3f;
	other.r = 0.4f;

	for (auto& ev : Game_Map::GetEvents()) {
		const auto trigger = ev.GetTrigger();
		if (!ev.IsActive()
				|| ev.GetLayer() == lcf::rpg::EventPage::Layers_same
				|| !trigger.has_value()
				|| (*trigger != lcf::rpg::EventPage::Trigger_touched
					&& *trigger != lcf::rpg::EventPage::Trigger_collision)) {
			continue;
		}
		float dx = Game_Map::RoundDxf(ev.real_x - real_x);
		float dy = Game_Map::RoundDyf(ev.real_y - real_y);
		other.p = c2V(real_x + dx, real_y + dy);
		if (c2CircletoCircle(self, other)) {
			overlapping_touch_events.push_back(ev.GetId());
		}
	}
}

bool Game_Player::CheckEventTriggerHere(TriggerSet triggers, bool triggered_by_decision_key, bool face_player) {
	if (InAirship()) {
		return false;
	}

	if (!Player::game_config.allow_pixel_movement.Get()) {
		bool result = false;
		for (auto& ev : Game_Map::GetEvents()) {
			const auto trigger = ev.GetTrigger();
			if (ev.IsActive()
				&& ev.GetX() == GetX()
				&& ev.GetY() == GetY()
				&& ev.GetLayer() != lcf::rpg::EventPage::Layers_same
				&& trigger.has_value()
				&& triggers[*trigger]) {
				SetEncounterCalling(false);
				result |= ev.ScheduleForegroundExecution(triggered_by_decision_key, face_player);
			}
		}
		return result;
	}

	if (sync_overlapping_events) {
		SyncOverlappingTouchEvents();
	}

	c2Circle self;
	c2Circle other;
	self.p = c2V(real_x, real_y);
	self.r = 0.3f;
	other.r = 0.4f;

	// Once the player moves completely off an event, allow it to trigger again on re-entry
	if (!triggered_by_decision_key) {
		overlapping_touch_events.erase(
			std::remove_if(overlapping_touch_events.begin(), overlapping_touch_events.end(),
				[&](int ev_id) {
					auto* ev = Game_Map::GetEvent(ev_id);
					if (!ev || !ev->IsActive() || ev->GetLayer() == lcf::rpg::EventPage::Layers_same) {
						return true;
					}
					float dx = Game_Map::RoundDxf(ev->real_x - real_x);
					float dy = Game_Map::RoundDyf(ev->real_y - real_y);
					other.p = c2V(real_x + dx, real_y + dy);
					return !c2CircletoCircle(self, other);
				}),
			overlapping_touch_events.end()
		);
	}

	Game_Event* best_event = nullptr;
	float best_dist_sq = std::numeric_limits<float>::max();

	for (auto& ev : Game_Map::GetEvents()) {
		const auto trigger = ev.GetTrigger();
		if (!ev.IsActive()
			|| ev.GetLayer() == lcf::rpg::EventPage::Layers_same
			|| !trigger.has_value()
			|| !triggers[*trigger]) {
			continue;
		}

		float dx = Game_Map::RoundDxf(ev.real_x - real_x);
		float dy = Game_Map::RoundDyf(ev.real_y - real_y);
		other.p = c2V(real_x + dx, real_y + dy);

		if (!c2CircletoCircle(self, other)) {
			continue;
		}

		if (!triggered_by_decision_key) {
			if (std::find(overlapping_touch_events.begin(), overlapping_touch_events.end(), ev.GetId()) != overlapping_touch_events.end()) {
				continue;
			}
		}

		float dist_sq = dx * dx + dy * dy;
		if (dist_sq < best_dist_sq) {
			best_dist_sq = dist_sq;
			best_event = &ev;
		}
	}

	if (best_event) {
		if (!triggered_by_decision_key) {
			overlapping_touch_events.push_back(best_event->GetId());
		}
		SetEncounterCalling(false);
		return best_event->ScheduleForegroundExecution(triggered_by_decision_key, face_player);
	}

	return false;
}

bool Game_Player::CheckEventTriggerThere(TriggerSet triggers, int x, int y, bool triggered_by_decision_key, bool face_player) {
	if (InAirship()) {
		return false;
	}

	if (!Player::game_config.allow_pixel_movement.Get()) {
		bool result = false;
		for (auto& ev : Game_Map::GetEvents()) {
			const auto trigger = ev.GetTrigger();
			if (ev.IsActive()
				&& ev.GetX() == x
				&& ev.GetY() == y
				&& ev.GetLayer() == lcf::rpg::EventPage::Layers_same
				&& trigger.has_value()
				&& triggers[*trigger]) {
				SetEncounterCalling(false);
				result |= ev.ScheduleForegroundExecution(triggered_by_decision_key, face_player);
			}
		}
		return result;
	}

	const int dir = GetFacing();
	const bool is_front_tile = (x == Game_Map::XwithDirection(GetX(), dir) && y == Game_Map::YwithDirection(GetY(), dir));

	Game_Event* best_event = nullptr;
	float best_dist_sq = std::numeric_limits<float>::max();

	if (is_front_tile) {
		c2AABB interaction_box;
		const float box_width_half = 0.35f;
		const float box_depth = 0.45f;
		const float offset = 0.25f;

		if (dir == Up) {
			interaction_box.min = c2V(-box_width_half, -offset - box_depth);
			interaction_box.max = c2V(box_width_half, -offset);
		} else if (dir == Down) {
			interaction_box.min = c2V(-box_width_half, offset);
			interaction_box.max = c2V(box_width_half, offset + box_depth);
		} else if (dir == Left) {
			interaction_box.min = c2V(-offset - box_depth, -box_width_half);
			interaction_box.max = c2V(-offset, box_width_half);
		} else { // Right
			interaction_box.min = c2V(offset, -box_width_half);
			interaction_box.max = c2V(offset + box_depth, box_width_half);
		}

		for (auto& ev : Game_Map::GetEvents()) {
			const auto trigger = ev.GetTrigger();
			if (!ev.IsActive() || ev.GetLayer() != lcf::rpg::EventPage::Layers_same || !trigger.has_value() || !triggers[*trigger]) {
				continue;
			}
			float dx = Game_Map::RoundDxf(ev.real_x - real_x);
			float dy = Game_Map::RoundDyf(ev.real_y - real_y);
			c2Circle event_circle;
			event_circle.p = c2V(dx, dy);
			event_circle.r = 0.4f;

			if (c2CircletoAABB(event_circle, interaction_box)) {
				float dist_sq = dx * dx + dy * dy;
				if (dist_sq < best_dist_sq) {
					best_dist_sq = dist_sq;
					best_event = &ev;
				}
			}
		}
	} else {
		for (auto& ev : Game_Map::GetEvents()) {
			const auto trigger = ev.GetTrigger();
			if (ev.IsActive()
				&& ev.GetX() == x
				&& ev.GetY() == y
				&& ev.GetLayer() == lcf::rpg::EventPage::Layers_same
				&& trigger.has_value()
				&& triggers[*trigger]) {
				best_event = &ev;
				break;
			}
		}
	}

	if (best_event) {
		SetEncounterCalling(false);
		return best_event->ScheduleForegroundExecution(triggered_by_decision_key, face_player);
	}
	return false;
}

void Game_Player::ResetGraphic() {
	auto* actor = Main_Data::game_party->GetActor(0);
	if (actor == nullptr) {
		SetSpriteGraphic("", 0);
		SetTransparency(0);
		return;
	}

	SetSpriteGraphic(ToString(actor->GetSpriteName()), actor->GetSpriteIndex());
	SetTransparency(actor->GetSpriteTransparency());

	Output::Debug("player.name: {}", GetSpriteName()); // TODO - PIXELMOVE
}

bool Game_Player::GetOnOffVehicle() {
	if (IsDirectionDiagonal(GetDirection())) {
		SetDirection(GetFacing());
	}

	return IsAboard() ? GetOffVehicle() : GetOnVehicle();
}

bool Game_Player::GetOnVehicle() {
	assert(!IsDirectionDiagonal(GetDirection()));
	assert(!IsAboard());

	auto* vehicle = Game_Map::GetVehicle(Game_Vehicle::Airship);

	if (vehicle->IsInPosition(GetX(), GetY()) && IsStopping() && vehicle->IsStopping()) {
		data()->vehicle = Game_Vehicle::Airship;
		data()->aboard = true;
		SetFacing(Left);
		data()->preboard_move_speed = GetMoveSpeed();
		SetMoveSpeed(vehicle->GetMoveSpeed());
		vehicle->StartAscent();
		Main_Data::game_player->SetFlying(vehicle->IsFlying());
	} else {
		const auto front_x = Game_Map::XwithDirection(GetX(), GetDirection());
		const auto front_y = Game_Map::YwithDirection(GetY(), GetDirection());

		vehicle = Game_Map::GetVehicle(Game_Vehicle::Ship);
		if (!vehicle->IsInPosition(front_x, front_y)) {
			vehicle = Game_Map::GetVehicle(Game_Vehicle::Boat);
			if (!vehicle->IsInPosition(front_x, front_y)) {
				return false;
			}
		}

		if (!Game_Map::CanEmbarkShip(*this, front_x, front_y)) {
			return false;
		}

		data()->vehicle = vehicle->GetVehicleType();
		data()->preboard_move_speed = GetMoveSpeed();

		// MODIFIED:
		if (Player::game_config.allow_pixel_movement.Get()) {
			// Force player to vehicle's position.
			// RPG_RT vehicles are 1x1, so we snap to the center of the vehicle's tile.
			real_x = vehicle->real_x;
			real_y = vehicle->real_y;
			SetX(static_cast<int>(round(real_x)));
			SetY(static_cast<int>(round(real_y)));

			// ADDED: Force camera update to new position instantly
			Game_Map::SetPositionX(static_cast<int>(real_x * SCREEN_TILE_SIZE) - SCREEN_TILE_SIZE / 2 - GetPanX());
			Game_Map::SetPositionY(static_cast<int>(real_y * SCREEN_TILE_SIZE) + SCREEN_TILE_SIZE / 2 - GetPanY());

			// Instant boarding: finalize state immediately instead of invoking zero-distance MoveTowardTarget
			data()->boarding = false;
			data()->aboard = true;
			SetFacing(Left);
			SetMoveSpeed(vehicle->GetMoveSpeed());
		} else {
			SetThrough(true);
			Move(GetDirection());
			ResetThrough();
			data()->boarding = true;
		}

		data()->vehicle = vehicle->GetVehicleType();
		data()->preboard_move_speed = GetMoveSpeed();
	}

	Main_Data::game_system->SetBeforeVehicleMusic(Main_Data::game_system->GetCurrentBGM());
	Main_Data::game_system->BgmPlay(vehicle->GetBGM());
	return true;
}

bool Game_Player::GetOffVehicle() {
	assert(!IsDirectionDiagonal(GetDirection()));
	assert(IsAboard());

	auto* vehicle = GetVehicle();
	if (!vehicle) {
		return false;
	}

	if (InAirship()) {
		if (vehicle->IsAscendingOrDescending()) {
			return false;
		}
		SetFacing(Left);
		vehicle->StartDescent();
		return true;
	}

	const auto front_x = Game_Map::XwithDirection(GetX(), GetDirection());
	const auto front_y = Game_Map::YwithDirection(GetY(), GetDirection());

	if (!Game_Map::CanDisembarkShip(*this, front_x, front_y)) {
		return false;
	}

	vehicle->SetDefaultDirection();
	data()->aboard = false;
	SetMoveSpeed(data()->preboard_move_speed);
	data()->unboarding = true;

	// MODIFIED:
	if (Player::game_config.allow_pixel_movement.Get()) {
		// Manually calculate target coordinate (16px = 1.0f tile unit)
		// and force position update to avoid SetThrough/Move overloading issues.
		float dest_x = real_x;
		float dest_y = real_y;

		switch (GetDirection()) {
			case Up:    dest_y -= 1.0f; break;
			case Down:  dest_y += 1.0f; break;
			case Left:  dest_x -= 1.0f; break;
			case Right: dest_x += 1.0f; break;
		}

		// Handle Map Looping for the destination
		if (Game_Map::LoopHorizontal()) {
			float width = static_cast<float>(Game_Map::GetTilesX());
			if (dest_x < 0) dest_x += width;
			else if (dest_x >= width) dest_x -= width;
		}

		if (Game_Map::LoopVertical()) {
			float height = static_cast<float>(Game_Map::GetTilesY());
			if (dest_y < 0) dest_y += height;
			else if (dest_y >= height) dest_y -= height;
		}

		// Apply Position
		real_x = dest_x;
		real_y = dest_y;
		SetX(static_cast<int>(round(real_x)));
		SetY(static_cast<int>(round(real_y)));

		// ADDED: Force camera update to new position instantly
		Game_Map::SetPositionX(real_x * SCREEN_TILE_SIZE - SCREEN_TILE_SIZE / 2 - GetPanX());
		Game_Map::SetPositionY(real_y * SCREEN_TILE_SIZE + SCREEN_TILE_SIZE / 2 - GetPanY());

		// Since we moved instantly, we are done unboarding.
		data()->unboarding = false;
	} else {
		SetThrough(true);
		Move(GetDirection());
		ResetThrough();
	}

	data()->vehicle = 0;
	Main_Data::game_system->BgmPlay(Main_Data::game_system->GetBeforeVehicleMusic());
	return true;
}

void Game_Player::ForceGetOffVehicle() {
	if (!IsAboard()) {
		return;
	}

	auto* vehicle = GetVehicle();
	vehicle->ForceLand();
	vehicle->SetDefaultDirection();

	data()->flying = false;
	data()->aboard = false;
	SetMoveSpeed(data()->preboard_move_speed);
	data()->unboarding = true;
	data()->vehicle = 0;
	Main_Data::game_system->BgmPlay(Main_Data::game_system->GetBeforeVehicleMusic());
}

bool Game_Player::InVehicle() const {
	return data()->vehicle > 0;
}

bool Game_Player::InAirship() const {
	return data()->vehicle == Game_Vehicle::Airship;
}

Game_Vehicle* Game_Player::GetVehicle() const {
	return Game_Map::GetVehicle((Game_Vehicle::Type) data()->vehicle);
}

bool Game_Player::Move(int dir) {
	if (!IsStopping()) {
		return true;
	}

	Game_Character::Move(dir);
	if (Player::game_config.allow_pixel_movement.Get()) {
		if (!moved_this_frame) {
			return false;
		}
		if (InAirship()) {
			return true;
		}
		step_distance_accum += last_move_distance;
		if (step_distance_accum < 1.0f) {
			return true;
		}
		step_distance_accum -= 1.0f;
		tile_step_completed = true;
	} else {
		if (IsStopping()) {
			return false;
		}
		if (InAirship()) {
			return true;
		}
	}

	int terrain_id = Game_Map::GetTerrainTag(GetX(), GetY());
	const auto* terrain = lcf::ReaderUtil::GetElement(lcf::Data::terrains, terrain_id);
	bool red_flash = false;

	if (terrain) {
		if (terrain->damage != 0) {
			for (auto hero : Main_Data::game_party->GetActors()) {
				if (terrain->damage < 0 || !hero->PreventsTerrainDamage()) {
					if (terrain->damage > 0) {
						red_flash = true;
					}
					if (terrain->easyrpg_damage_in_percent) {
						int value = std::max<int>(1, std::abs(hero->GetMaxHp() * terrain->damage / 100));
						hero->ChangeHp((terrain->damage > 0 ? -value : value), terrain->easyrpg_damage_can_kill);
					} else {
						hero->ChangeHp(-terrain->damage, terrain->easyrpg_damage_can_kill);
					}
				}
			}
			if (terrain->damage > 0 && terrain->easyrpg_damage_can_kill) {
				if (!Main_Data::game_party->IsAnyActive() && Main_Data::game_party->GetBattlerCount() > 0) {
					Scene::instance->SetRequestedScene(std::make_shared<Scene_Gameover>());
					return true;
				}
			}
		}
		if ((!terrain->on_damage_se || red_flash) && Player::IsRPG2k3()) {
			Main_Data::game_system->SePlay(terrain->footstep);
		}
	} else {
		Output::Warning("Player BeginMove: Invalid terrain ID {} at ({}, {})", terrain_id, GetX(), GetY());
	}

	if (red_flash) {
		Main_Data::game_screen->FlashMapStepDamage();
	}

	return true;
}

bool Game_Player::IsAboard() const {
	return data()->aboard;
}

bool Game_Player::IsBoardingOrUnboarding() const {
	return data()->boarding || data()->unboarding;
}

void Game_Player::UpdateEncounterSteps() {
	if (Player::debug_flag && Input::IsPressed(Input::DEBUG_THROUGH)) {
		return;
	}

	if (IsFlying()) {
		return;
	}

	const auto encounter_steps = Game_Map::GetEncounterSteps();

	if (encounter_steps <= 0) {
		SetTotalEncounterRate(0);
		return;
	}

	int x = GetX();
	int y = GetY();

	const auto* terrain = lcf::ReaderUtil::GetElement(lcf::Data::terrains, Game_Map::GetTerrainTag(x,y));
	if (!terrain) {
		Output::Warning("UpdateEncounterSteps: Invalid terrain at ({}, {})", x, y);
		return;
	}

	data()->total_encounter_rate += terrain->encounter_rate;

	struct Row {
		int ratio;
		float pmod;
	};

	static constexpr Row enc_table[] = {
		{ 0, 0.0625}, { 20, 0.125 }, { 40, 0.25 }, { 60, 0.5 }, { 100, 2.0 },
		{ 140, 4.0 }, { 160, 8.0 }, { 180, 16.0 }, { INT_MAX, 16.0 }
	};
	const auto ratio = GetTotalEncounterRate() / encounter_steps;

	auto& idx = last_encounter_idx;
	while (ratio >= enc_table[idx+1].ratio) {
		++idx;
	}
	const auto& row = enc_table[idx];

	const auto pmod = row.pmod;
	const auto p = (1.0f / float(encounter_steps)) * pmod * (float(terrain->encounter_rate) / 100.0f);

	if (!Rand::PercentChance(p)) {
		return;
	}

	SetTotalEncounterRate(0);
	SetEncounterCalling(true);
}

void Game_Player::SetTotalEncounterRate(int rate) {
	last_encounter_idx = 0;
	data()->total_encounter_rate = rate;
}

int Game_Player::GetDefaultPanX() {
	return static_cast<int>(std::ceil(static_cast<float>(Player::screen_width) / TILE_SIZE / 2) - 1) * SCREEN_TILE_SIZE;
}

int Game_Player::GetDefaultPanY() {
	return static_cast<int>(std::ceil(static_cast<float>(Player::screen_height) / TILE_SIZE / 2) - 1) * SCREEN_TILE_SIZE;
}

void Game_Player::LockPan() {
	data()->pan_state = lcf::rpg::SavePartyLocation::PanState_fixed;
}

void Game_Player::UnlockPan() {
	data()->pan_state = lcf::rpg::SavePartyLocation::PanState_follow;
}

void Game_Player::StartPan(int direction, int distance, int speed) {
	distance *= SCREEN_TILE_SIZE;

	if (direction == PanUp) data()->pan_finish_y += distance;
	else if (direction == PanRight) data()->pan_finish_x -= distance;
	else if (direction == PanDown) data()->pan_finish_y -= distance;
	else if (direction == PanLeft) data()->pan_finish_x += distance;

	data()->pan_speed = 2 << speed;

	if (Player::IsPatchManiac()) {
		data()->maniac_horizontal_pan_speed = data()->pan_speed;
		data()->maniac_vertical_pan_speed = data()->pan_speed;
	}
}

void Game_Player::StartPixelPan(int h, int v, int speed, bool interpolated, bool centered, bool relative) {
	if (!Player::IsPatchManiac()) {
		return;
	}

	h *= TILE_SIZE;
	v *= TILE_SIZE;

	maniac_pan_current_x = static_cast<double>(data()->pan_current_x);
	maniac_pan_current_y = static_cast<double>(data()->pan_current_y);

	int new_pan_x, new_pan_y;

	if (relative && centered) {
		int screen_width = static_cast<int>(std::ceil(static_cast<float>(Player::screen_width) / 2)) * TILE_SIZE;
		int screen_height = static_cast<int>(std::ceil(static_cast<float>(Player::screen_height) / 2)) * TILE_SIZE;
		new_pan_x = data()->pan_finish_x - (h - screen_width) * 0.5;
		new_pan_y = data()->pan_finish_y - (v - screen_height) * 0.5;
	} else if (relative) {
		new_pan_x = data()->pan_finish_x - h;
		new_pan_y = data()->pan_finish_y - v;
	} else if (centered) {
		new_pan_x = GetSpriteX() + GetDefaultPanX() - h;
		new_pan_y = GetSpriteY() + GetDefaultPanY() - v;
	} else {
		new_pan_x = GetSpriteX() - h;
		new_pan_y = GetSpriteY() - v;
	}

	double h_speed, v_speed;

	if (speed == 0) {
		h_speed = std::abs((static_cast<double>(new_pan_x) - maniac_pan_current_x));
		v_speed = std::abs((static_cast<double>(new_pan_y) - maniac_pan_current_y));
	} else if (interpolated) {
		h_speed = std::abs((static_cast<double>(new_pan_x) - maniac_pan_current_x)) / (speed + 1);
		v_speed = std::abs((static_cast<double>(new_pan_y) - maniac_pan_current_y)) / (speed + 1);
	} else {
		h_speed = std::max(static_cast<double>(speed * TILE_SIZE * 0.001), 1.0);
		v_speed = std::max(static_cast<double>(speed * TILE_SIZE * 0.001), 1.0);
	}

	data()->pan_finish_x = new_pan_x;
	data()->pan_finish_y = new_pan_y;
	data()->maniac_horizontal_pan_speed = h_speed;
	data()->maniac_vertical_pan_speed = v_speed;
}

void Game_Player::ResetPan(int speed) {
	data()->pan_finish_x = GetDefaultPanX();
	data()->pan_finish_y = GetDefaultPanY();
	data()->pan_speed = 2 << speed;

	if (Player::IsPatchManiac()) {
		data()->maniac_horizontal_pan_speed = data()->pan_speed;
		data()->maniac_vertical_pan_speed = data()->pan_speed;
	}
}

int Game_Player::GetPanWait() {
	bool is_maniac = Player::IsPatchManiac();
	const auto distance = std::max(std::abs(data()->pan_current_x - data()->pan_finish_x), std::abs(data()->pan_current_y - data()->pan_finish_y));
	const auto speed = !is_maniac ? data()->pan_speed : static_cast<int>(std::max(std::abs(data()->maniac_horizontal_pan_speed), std::abs(data()->maniac_vertical_pan_speed)));
	assert(speed > 0);
	return distance / speed + (distance % speed != 0);
}

void Game_Player::UpdatePan() {
	if (!IsPanActive()) return;

	const int step = data()->pan_speed;
	const int pan_remain_x = data()->pan_current_x - data()->pan_finish_x;
	const int pan_remain_y = data()->pan_current_y - data()->pan_finish_y;

	int dx, dy;

	if (Player::IsPatchManiac()) {
		const double step_x = data()->maniac_horizontal_pan_speed;
		const double step_y = data()->maniac_vertical_pan_speed;
		double dx2 = std::min(step_x, std::abs(static_cast<double>(pan_remain_x)));
		double dy2 = std::min(step_y, std::abs(static_cast<double>(pan_remain_y)));
		dx2 = pan_remain_x >= 0 ? dx2 : -dx2;
		dy2 = pan_remain_y >= 0 ? dy2 : -dy2;
		maniac_pan_current_x -= dx2;
		maniac_pan_current_y -= dy2;
		dx = Utils::RoundTo<double>(std::abs(maniac_pan_current_x)) == std::ceil(std::abs(maniac_pan_current_x)) ? static_cast<int>(std::floor(dx2)) : static_cast<int>(std::ceil(dx2));
		dy = Utils::RoundTo<double>(std::abs(maniac_pan_current_y)) == std::ceil(std::abs(maniac_pan_current_y)) ? static_cast<int>(std::floor(dy2)) : static_cast<int>(std::ceil(dy2));
	} else {
		dx = std::min(step, std::abs(pan_remain_x));
		dy = std::min(step, std::abs(pan_remain_y));
		dx = pan_remain_x >= 0 ? dx : -dx;
		dy = pan_remain_y >= 0 ? dy : -dy;
	}

	int screen_x = Game_Map::GetPositionX();
	int screen_y = Game_Map::GetPositionY();

	Game_Map::AddScreenX(screen_x, dx);
	Game_Map::AddScreenY(screen_y, dy);

	if (dx == 0 && dy == 0) return;

	Game_Map::Scroll(dx, dy);

	data()->pan_current_x -= dx;
	data()->pan_current_y -= dy;
}

bool Game_Player::TriggerEventAt(int x, int y, bool triggered_by_decision_key, bool face_player) {
	return CheckEventTriggerThere({ lcf::rpg::EventPage::Trigger_action }, x, y, triggered_by_decision_key, face_player);
}
