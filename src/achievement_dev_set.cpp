#include "achievement_dev_set.h"
#include "bitmap.h"
#include "filefinder.h"
#include "output.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <sstream>
#include <utility>

namespace AchievementDevSet {
	namespace {
		BitmapRef LoadBadge(int id) {
			const auto filename = std::to_string(id) + ".png";
			auto file = FileFinder::Game().OpenFile(filename);
			if (!file) {
				return {};
			}

			// Check PNG dimensions before allocating pixel data
			constexpr unsigned char expected_header[] = {
				0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A,
				0, 0, 0, 13, 'I', 'H', 'D', 'R',
				0, 0, 0, 64, 0, 0, 0, 64
			};
			char header[sizeof(expected_header)];
			if (!file.read(header, sizeof(header)) || std::memcmp(header, expected_header, sizeof(header)) != 0) {
				Output::Warning("Ignoring achievement badge {} | Expected a 64x64 PNG", filename);
				return {};
			}

			file.seekg(0);
			return Bitmap::Create(std::move(file), true, Bitmap::Flag_ReadOnly);
		}
	}

	std::vector<AchievementDefinition> Load(rc_runtime_t& runtime) {
		constexpr const char* filename = "achievements-dev.tsv";
		auto input = FileFinder::Game().OpenFile(filename);
		if (!input) {
			return {};
		}

		std::vector<AchievementDefinition> achievements;
		std::string line;
		int line_number = 0;
		while (std::getline(input, line)) {
			++line_number;
			if (line_number == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) {
				line.erase(0, 3);
			}
			if (!line.empty() && line.back() == '\r') {
				line.pop_back();
			}
			if (line.empty() || line.front() == '#' ||
				line == "id\ttitle\tdescription\trule\tpoints" ||
				line == "id\ttitle\tdescription\trule" ||
				line == "id\ttitulo\tdescricao\tregra") {
				continue;
			}

			std::istringstream row(line);
			AchievementDefinition achievement;
			std::string id_text;
			std::string condition;
			if (!std::getline(row, id_text, '\t') ||
				!std::getline(row, achievement.name, '\t') || achievement.name.empty() ||
				!std::getline(row, achievement.description, '\t') ||
				!std::getline(row, condition, '\t') || condition.empty() || condition.find('\0') != std::string::npos) {
				Output::Warning("{}:{}: expected id, title, description, rule and optional points", filename, line_number);
				continue;
			}

			const auto id_end = id_text.data() + id_text.size();
			const auto parsed = std::from_chars(id_text.data(), id_end, achievement.id);
			if (parsed.ec != std::errc{} || parsed.ptr != id_end || achievement.id <= 0) {
				Output::Warning("{}:{}: achievement ID must be a positive integer", filename, line_number);
				continue;
			}

			std::string points_text;
			if (std::getline(row, points_text) && !points_text.empty()) {
				const auto points_end = points_text.data() + points_text.size();
				const auto points = std::from_chars(points_text.data(), points_end, achievement.points);
				if (points.ec != std::errc{} || points.ptr != points_end || achievement.points < 0) {
					Output::Warning("{}:{}: points must be a non-negative integer", filename, line_number);
					continue;
				}
			}

			const int id = achievement.id;
			if (std::any_of(achievements.begin(), achievements.end(),
				[id](const AchievementDefinition& entry) { return entry.id == id; })) {
				Output::Warning("{}:{}: duplicate achievement ID {}", filename, line_number, id);
				continue;
			}

			const int result = rc_runtime_activate_achievement(&runtime, id, condition.c_str(), nullptr, 0);
			if (result != RC_OK) {
				Output::Warning("{}:{}: invalid condition for achievement {} ({})",
					filename, line_number, id, rc_error_str(result));
				continue;
			}

			achievement.badge = LoadBadge(id);
			achievements.push_back(std::move(achievement));
			Output::Debug("{}:{}: activated achievement {} | {}", filename, line_number, id, condition);
		}
		if (input.bad()) {
			Output::Warning("Could not finish reading {}", filename);
		}
		Output::Debug("{}: loaded {} test achievements", filename, achievements.size());
		return achievements;
	}
}
