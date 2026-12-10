#ifndef EP_ACHIEVEMENT_POPUP_H
#define EP_ACHIEVEMENT_POPUP_H

#include <cstdint>
#include <string>
#include "memory_management.h"

namespace AchievementPopup {

	struct PopupData {

		std::uint32_t achievement_id = 0;

		std::string title;
		std::string description;
		std::string badge_name;

		bool hardcore = false;
		bool official = false;
		BitmapRef badge;
	};


	void Show(
		const PopupData& popup
	);

	void Update();

	void Draw();

	void Reset();

	bool IsVisible();

} // namespace AchievementPopup

#endif
