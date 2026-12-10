#ifndef EP_ACHIEVEMENT_H
#define EP_ACHIEVEMENT_H

#include <string>

#include "memory_management.h"

// ≪ Section Index ≫
// Legacy Trigger Types
// Achievement Definition

// ≪ Legacy Trigger Types ≫

enum class AchievementTriggerType {
	SwitchOn,
	VariableEqual,
	VariableAtLeast,
	VariableAtMost,
	Manual
};

// ≪ Achievement Definition ≫

struct AchievementDefinition {
	int id = 0;
	std::string name;
	std::string description;
	std::string image;

	// Campos legados | ID = switch ou variável | valor = alvo da comparação numérica

	AchievementTriggerType trigger_type = AchievementTriggerType::Manual;
	int trigger_id = 0;
	int trigger_value = 0;

	BitmapRef badge;
	int points = 0;

	std::string DisplayTitle() const {
		return name + " (" + std::to_string(points) + ")";
	}
};

#endif
