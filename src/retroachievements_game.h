#ifndef EP_RETROACHIEVEMENTS_GAME_H
#define EP_RETROACHIEVEMENTS_GAME_H

#include <cstdint>
#include <string>

struct rc_client_t;

namespace RetroAchievementsGame {

	/*
	 * Starts the normal game-identification pipeline.
	 *
	 * At the moment this will remain unavailable until
	 * the canonical EasyRPG / RPG Maker hashing method
	 * and Console ID are defined.
	 */
	bool BeginIdentifyAndLoad(
		rc_client_t* client,
		const std::string& game_path
	);


	/*
	 * Loads a game when a valid RetroAchievements
	 * hash is already known.
	 *
	 * This path is already usable independently of
	 * the future EasyRPG hashing implementation.
	 */
	bool BeginLoadFromHash(
		rc_client_t* client,
		const std::string& hash
	);


	/*
	 * Clears locally cached game information.
	 */
	void Reset();


	bool IsLoadPending();
	bool IsLoaded();


	std::uint32_t GetGameId();
	std::uint32_t GetConsoleId();

	const std::string& GetGameTitle();
	const std::string& GetGameHash();
	const std::string& GetGamePath();
	const std::string& GetLastError();

} // namespace RetroAchievementsGame

#endif
