#ifndef EP_SCENE_ACHIEVEMENTS_H
#define EP_SCENE_ACHIEVEMENTS_H

#include <memory>
#include <vector>

#include "achievement.h"
#include "scene.h"

class Window_Command;
class Window_AchievementList;

class Scene_Achievements : public Scene {
public:
	Scene_Achievements();
	~Scene_Achievements() override;
	void Start() override;

protected:
	void vUpdate() override;

private:
	void RefreshAchievementLists();
	void RefreshAchievementWindow();
	void EnterAchievementSelection();
	void LeaveAchievementSelection();

	const std::vector<const AchievementDefinition*>& GetCurrentAchievements() const;

	std::unique_ptr<Window_Command> category_window;
	std::unique_ptr<Window_AchievementList> achievement_window;

	std::vector<const AchievementDefinition*> unlocked_achievements;
	std::vector<const AchievementDefinition*> locked_achievements;

	int last_category = -1;
	bool selecting_achievement = false;
};

#endif
