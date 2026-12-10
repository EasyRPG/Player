#include "retroachievements_game.h"

#include "output.h"

extern "C" {
#include <rc_client.h>
}

// ≪ Section Index ≫
// Game Load State
// Game Load Callback
// Load by Known Hash
// Official EasyRPG Identification
// Reset & Game Info

namespace RetroAchievementsGame {
	namespace {
		// ≪ Game Load State ≫

		bool load_pending = false;
		bool game_loaded = false;

		std::uint32_t game_id = 0;
		std::uint32_t console_id = 0;

		std::string game_title;
		std::string game_hash;
		std::string game_path;
		std::string last_error;

		void ClearLoadedGameData() {
			game_loaded = false;

			game_id = 0;
			console_id = 0;

			game_title.clear();
			game_hash.clear();
		}

		// ≪ Game Load Callback ≫

		void RC_CCONV GameLoadCallback(int result, const char* error_message, rc_client_t* client, void*) {
			load_pending = false;

			if (result != RC_OK) {
				ClearLoadedGameData();

				last_error = error_message ? error_message : "RetroAchievements game load failed.";

				Output::Warning("RetroAchievements game load failed: {}", last_error);

				return;
			}

			const rc_client_game_t* game = rc_client_get_game_info(client);

			if (!game || game->id == 0) {
				ClearLoadedGameData();

				last_error = "RetroAchievements returned no valid Game ID.";

				Output::Warning("RetroAchievements game load completed "
				                "without a valid Game ID.");

				return;
			}

			game_loaded = true;

			game_id = game->id;

			console_id = game->console_id;

			game_title = game->title ? game->title : "";

			game_hash = game->hash ? game->hash : "";

			last_error.clear();

			Output::Debug("RetroAchievements game loaded | "
			              "GameID={} | ConsoleID={} | Hash={}",
			    game_id, console_id, game_hash);
		}
	} // namespace

	// ≪ Load by Known Hash ≫

	bool BeginLoadFromHash(rc_client_t* client, const std::string& hash) {
		if (!client) {
			last_error = "RetroAchievements client is unavailable.";

			return false;
		}

		if (hash.empty()) {
			last_error = "Game hash is empty.";

			return false;
		}

		if (load_pending) {
			last_error = "A RetroAchievements game load is already pending.";

			return false;
		}

		// RA hashes use 32 characters

		if (hash.size() != 32) {
			last_error = "Invalid RetroAchievements game hash length.";

			return false;
		}

		ClearLoadedGameData();

		game_hash = hash;

		last_error.clear();

		load_pending = true;

		Output::Debug("Loading RetroAchievements game from hash: {}", hash);

		rc_client_begin_load_game(client, hash.c_str(), GameLoadCallback, nullptr);

		return true;
	}

	// ≪ Official EasyRPG Identification ≫
	// Need platform ID, hash and rcheevos support

	namespace {
		// 0 = platform ID unassigned

		constexpr std::uint32_t EASYRPG_CONSOLE_ID = 0;
	} // namespace

	bool BeginIdentifyAndLoad(rc_client_t* client, const std::string& requested_game_path) {
		if (!client) {
			last_error = "RetroAchievements client is unavailable.";

			return false;
		}

		if (requested_game_path.empty()) {
			last_error = "Game path is empty.";

			return false;
		}

		if (load_pending) {
			last_error = "A RetroAchievements game load is already pending.";

			return false;
		}

		game_path = requested_game_path;

#ifdef RC_CLIENT_SUPPORTS_HASH
		if (EASYRPG_CONSOLE_ID != 0) {
			ClearLoadedGameData();

			last_error.clear();

			load_pending = true;

			Output::Debug("Identifying RetroAchievements game.");

			rc_client_begin_identify_and_load_game(
			    client, EASYRPG_CONSOLE_ID, game_path.c_str(), nullptr, 0, GameLoadCallback, nullptr);

			return true;
		}
#endif

		last_error = "EasyRPG game identification is not configured yet.";

		Output::Debug("RetroAchievements game identification prepared, "
		              "but EasyRPG Console ID / hashing is not configured.");

		return false;
	}

	// ≪ Reset & Game Info ≫

	void Reset() {
		load_pending = false;

		ClearLoadedGameData();

		game_path.clear();
		last_error.clear();
	}

	bool IsLoadPending() {
		return load_pending;
	}

	bool IsLoaded() {
		return game_loaded;
	}

	std::uint32_t GetGameId() {
		return game_id;
	}

	std::uint32_t GetConsoleId() {
		return console_id;
	}

	const std::string& GetGameTitle() {
		return game_title;
	}

	const std::string& GetGameHash() {
		return game_hash;
	}

	const std::string& GetGamePath() {
		return game_path;
	}

	const std::string& GetLastError() {
		return last_error;
	}
} // namespace RetroAchievementsGame
