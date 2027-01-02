#include "game_config.h"
#include <lcf/inireader.h>
#include <ostream>

#define EP_MP_CFG_VISIT(type, field, ...) fn(c.field);
#define EP_MP_CFG_IMPL(StructName, Section, FieldMacro) \
	void StructName::FromIni(const lcf::INIReader& ini) { \
		auto& c = *this; \
		auto fn = [&](auto& p) { p.FromIni(ini); }; \
		FieldMacro(EP_MP_CFG_VISIT, Section) \
	} \
	void StructName::ToIni(std::ostream& os) const { \
		os << "[" Section "]\n"; \
		const auto& c = *this; \
		auto fn = [&](const auto& p) { p.ToIni(os); }; \
		FieldMacro(EP_MP_CFG_VISIT, Section) \
		os << "\n"; \
	}

EP_MP_CFG_IMPL(Game_ConfigMultiplayer, "EasyRPG_Multiplayer", EP_MP_CONFIG_FIELDS)
