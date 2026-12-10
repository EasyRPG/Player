#include "scene_achievements.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>
#include "achievement_manager.h"
#include "bitmap.h"
#include "cache.h"
#include "filefinder.h"
#include "font.h"
#include "game_message.h"
#include "game_system.h"
#include "input.h"
#include "main_data.h"
#include "player.h"
#include "utils.h"
#include "window_base.h"
#include "window_command.h"

// ≪ Section Index ≫
// Text Layout
// Achievement List
// Scene Navigation

// ≪ Text Layout ≫

namespace {
	constexpr int row_padding = 12;
	constexpr int badge_width = 64;
	constexpr int badge_x = 4;
	constexpr int text_x = 76;
	constexpr int description_gap = 4;
	constexpr int min_line_height = 16;

	using TextLines = std::vector<std::string>;

	TextLines WrapText(std::string_view text, int width, const Font& font) {
		TextLines lines;
		if (text.empty()) {
			return lines;
		}

		const auto append_line = [&](std::string_view line) {
			if (Text::GetSize(font, line).width <= width) {
				lines.emplace_back(line);
				return;
			}

			// Split words wider than the column at glyph boundaries

			const char* start = line.data();
			const char* end = start + line.size();
			while (start != end) {
				const char* split = Utils::TextNext(start, end, 0).next;
				while (split != end) {
					const char* next = Utils::TextNext(split, end, 0).next;
					const auto length = static_cast<std::size_t>(next - start);
					if (Text::GetSize(font, std::string_view(start, length)).width > width) {
						break;
					}
					split = next;
				}
				lines.emplace_back(start, split);
				start = split;
			}
		};

		for (;;) {
			const auto newline = text.find('\n');
			if (Game_Message::WordWrap(text.substr(0, newline), width, append_line, font) == 0) {
				lines.emplace_back();
			}
			if (newline == std::string_view::npos) {
				break;
			}
			text.remove_prefix(newline + 1);
		}
		return lines;
	}

	int DrawLines(Bitmap& bitmap, const TextLines& lines, int y, int line_height, int color) {
		for (const auto& line : lines) {
			bitmap.TextDraw(text_x, y, color, line);
			y += line_height;
		}
		return y;
	}

	BitmapRef LoadAchievementIcon(const AchievementDefinition& achievement) {
		if (achievement.badge) {
			return achievement.badge;
		}
		if (achievement.image.empty() || FileFinder::FindImage("Picture", achievement.image).empty()) {
			return {};
		}
		return Cache::Picture(achievement.image, true);
	}

	void PlaySystemSound(Game_System::sys_sfx sound) {
		auto& system = *Main_Data::game_system;
		system.SePlay(system.GetSystemSE(sound));
	}
}

// ≪ Achievement List ≫

class Window_AchievementList final : public Window_Base {
public:
	using Window_Base::Window_Base;

	void SetAchievements(const std::vector<const AchievementDefinition*>& achievements, bool locked) {
		struct Row {
			TextLines title;
			TextLines description;
		};

		const auto font = GetFont() ? GetFont() : Font::Default();
		const int content_width = GetWidth() - 2 * GetBorderX();
		const int text_width = content_width - text_x - 4;
		const int line_height = std::max(min_line_height, Text::GetSize(*font, "Ag").height + 2);

		std::vector<Row> rows;
		rows.reserve(achievements.size());
		offsets.assign(1, 0);
		for (const auto* achievement : achievements) {
			auto& row = rows.emplace_back(Row{
				WrapText(achievement->DisplayTitle(), text_width, *font),
				WrapText(achievement->description, text_width, *font)
			});
			const int line_count = static_cast<int>(row.title.size() + row.description.size());
			const int text_height = line_count * line_height + (row.description.empty() ? 0 : description_gap);
			offsets.push_back(offsets.back() + 2 * row_padding + std::max(badge_width, text_height));
		}

		const int content_height = std::max(ViewportHeight(), offsets.back());
		SetContents(Bitmap::Create(content_width, content_height));
		const auto bitmap = GetContents();
		bitmap->Clear();
		index = -1;
		ScrollTo(0);

		if (achievements.empty()) {
			bitmap->TextDraw(0, 0, 1, locked ? "Locked" : "Unlocked");
			bitmap->TextDraw(0, 24, Font::ColorDefault,
				locked ? "No locked achievements." : "No unlocked achievements yet.");
			return;
		}

		for (std::size_t i = 0; i < rows.size(); ++i) {
			const int content_y = offsets[i] + row_padding;
			if (const auto icon = LoadAchievementIcon(*achievements[i])) {
				const Rect source(0, 0, std::min(badge_width, icon->GetWidth()), std::min(badge_width, icon->GetHeight()));
				if (locked) {
					constexpr Tone grayscale(128, 128, 128, 0);
					bitmap->ToneBlit(badge_x, content_y, *icon, source, grayscale, Opacity::Opaque());
				} else {
					bitmap->Blit(badge_x, content_y, *icon, source, Opacity::Opaque());
				}
			}

			const int title_end = DrawLines(*bitmap, rows[i].title, content_y, line_height, 1);
			DrawLines(*bitmap, rows[i].description, title_end + description_gap, line_height, Font::ColorDefault);
		}
	}

	void SetIndex(int new_index) {
		index = new_index;
		ScrollTo(index < 0 ? GetOy() : offsets[index]);
	}

	void Update() override {
		Window_Base::Update();
		if (!GetActive() || index < 0) {
			return;
		}

		const bool next = Input::IsTriggered(Input::DOWN) || Input::IsTriggered(Input::SCROLL_DOWN);
		const bool prev = Input::IsTriggered(Input::UP) || Input::IsTriggered(Input::SCROLL_UP);
		if (next || Input::IsRepeated(Input::DOWN)) {
			Move(1, next);
		} else if (prev || Input::IsRepeated(Input::UP)) {
			Move(-1, prev);
		} else if (Input::IsRepeated(Input::PAGE_DOWN)) {
			MovePage(1);
		} else if (Input::IsRepeated(Input::PAGE_UP)) {
			MovePage(-1);
		}
	}

private:
	int ViewportHeight() const {
		return GetHeight() - 2 * GetBorderY();
	}

	int MaxScroll() const {
		return std::max(0, offsets.back() - ViewportHeight());
	}

	void ScrollTo(int position) {
		SetOy(std::clamp(position, 0, MaxScroll()));
		SetUpArrow(GetOy() > 0);
		SetDownArrow(GetOy() < MaxScroll());

		if (index < 0) {
			SetCursorRect(Rect());
			return;
		}

		const int top = std::max(0, offsets[index] - GetOy());
		const int bottom = std::min(ViewportHeight(), offsets[index + 1] - GetOy());
		SetCursorRect(Rect(-4, top, GetWidth() - 2 * GetBorderX() + 8, std::max(0, bottom - top)));
	}

	void Move(int direction, bool wrap) {
		const int top = offsets[index];
		const int bottom = offsets[index + 1];
		const int view = ViewportHeight();

		// Read a tall entry before moving to its neighbor

		if (bottom - top > view) {
			const int edge = direction > 0 ? bottom - view : top;
			if ((edge - GetOy()) * direction > 0) {
				const int stride = min_line_height * direction;
				ScrollTo(direction > 0 ? std::min(edge, GetOy() + stride) : std::max(edge, GetOy() + stride));
				return;
			}
		}

		const int count = static_cast<int>(offsets.size()) - 1;
		const int next = index + direction;
		if (!wrap && (next < 0 || next >= count)) {
			return;
		}
		const int selected = (next + count) % count;
		if (selected == index) {
			return;
		}

		index = selected;
		const int selected_top = offsets[index];
		const int selected_bottom = offsets[index + 1];
		if (selected_bottom - selected_top > view) {
			ScrollTo(direction > 0 ? selected_top : selected_bottom - view);
		} else {
			ScrollTo(std::clamp(GetOy(), selected_bottom - view, selected_top));
		}
		PlaySystemSound(Game_System::SFX_Cursor);
	}

	void MovePage(int direction) {
		const int position = std::clamp(GetOy() + direction * ViewportHeight(), 0, MaxScroll());
		if (position != GetOy()) {
			const auto first = std::upper_bound(offsets.begin(), offsets.end(), position);
			index = static_cast<int>(first - offsets.begin()) - 1;
			ScrollTo(position);
			PlaySystemSound(Game_System::SFX_Cursor);
		}
	}

	std::vector<int> offsets{0};
	int index = -1;
};

// ≪ Scene Navigation ≫

Scene_Achievements::Scene_Achievements() {
	type = Scene::Achievements;
}

Scene_Achievements::~Scene_Achievements() = default;

void Scene_Achievements::Start() {
	AchievementManager::Initialize();
	RefreshAchievementLists();

	constexpr int category_width = 70;
	category_window = std::make_unique<Window_Command>(std::vector<std::string>{"Unlocked", "Locked"}, category_width);
	category_window->SetX(Player::menu_offset_x);
	category_window->SetY(Player::menu_offset_y);
	category_window->SetHeight(MENU_HEIGHT);
	category_window->SetIndex(0);
	category_window->SetActive(true);

	achievement_window = std::make_unique<Window_AchievementList>(
		Player::menu_offset_x + category_width, Player::menu_offset_y, MENU_WIDTH - category_width, MENU_HEIGHT
	);
	selecting_achievement = false;
	last_category = category_window->GetIndex();
	RefreshAchievementWindow();
}

void Scene_Achievements::RefreshAchievementLists() {
	unlocked_achievements = AchievementManager::GetUnlocked();
	locked_achievements = AchievementManager::GetLocked();
}

const std::vector<const AchievementDefinition*>& Scene_Achievements::GetCurrentAchievements() const {
	return category_window->GetIndex() == 0 ? unlocked_achievements : locked_achievements;
}

void Scene_Achievements::RefreshAchievementWindow() {
	achievement_window->SetActive(false);
	achievement_window->SetAchievements(GetCurrentAchievements(), category_window->GetIndex() == 1);
}

void Scene_Achievements::EnterAchievementSelection() {
	if (GetCurrentAchievements().empty()) {
		PlaySystemSound(Game_System::SFX_Buzzer);
		return;
	}

	category_window->SetActive(false);
	achievement_window->SetActive(true);
	achievement_window->SetIndex(0);
	selecting_achievement = true;
}

void Scene_Achievements::LeaveAchievementSelection() {
	achievement_window->SetActive(false);
	achievement_window->SetIndex(-1);
	category_window->SetActive(true);
	selecting_achievement = false;
}

void Scene_Achievements::vUpdate() {
	if (selecting_achievement) {
		achievement_window->Update();
		if (Input::IsTriggered(Input::CANCEL)) {
			PlaySystemSound(Game_System::SFX_Cancel);
			LeaveAchievementSelection();
		}
		return;
	}

	category_window->Update();
	achievement_window->Update();

	const int category = category_window->GetIndex();
	if (category != last_category) {
		last_category = category;
		RefreshAchievementLists();
		RefreshAchievementWindow();
	}

	if (Input::IsTriggered(Input::DECISION)) {
		EnterAchievementSelection();
		return;
	}

	if (Input::IsTriggered(Input::CANCEL)) {
		PlaySystemSound(Game_System::SFX_Cancel);
		Scene::Pop();
	}
}
