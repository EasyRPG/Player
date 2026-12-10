#ifndef EP_ACHIEVEMENT_MANAGER_H
#define EP_ACHIEVEMENT_MANAGER_H

#include <vector>

#include "achievement.h"

// ≪ Section Index ≫
// Runtime & Project
// Gameplay Indicators
// Unlocks & Catalog
// Legacy Notifications
// Debug Reset

namespace AchievementManager {

	// ≪ Runtime & Project ≫

	void Initialize();
	void LoadDevSetForProject();

	// Evaluate local rcheevos rules against the EVMM | once per logical frame

	void DoFrame();

	// ≪ Gameplay Indicators ≫

	void DrawChallengeIndicators(Bitmap& surface);
	void DrawMeasuredIndicators(Bitmap& surface);

	// ≪ Unlocks & Catalog ≫

	// Direct unlock | true on first unlock

	bool Unlock(int achievement_id);
	bool IsUnlocked(int achievement_id);

	const std::vector<AchievementDefinition>& GetAll();
	std::vector<const AchievementDefinition*> GetLocked();
	std::vector<const AchievementDefinition*> GetUnlocked();

	// ≪ Legacy Notifications ≫

	// Legacy hooks | unlocks are evaluated through the EVMM

	void OnSwitchChanged(int switch_id, bool old_value, bool new_value);
	void OnVariableChanged(int variable_id, int old_value, int new_value);

	// ≪ Debug Reset ≫

	// Clear session unlocks and indicators | reset rcheevos

	void ResetForTesting();

} // namespace AchievementManager

#endif
