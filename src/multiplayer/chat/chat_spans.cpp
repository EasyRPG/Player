#include "multiplayer/chat/chat_internal.h"
#include "cache.h"
#include "game_message.h"
#include "multiplayer/text_input_buffer.h"

namespace Multiplayer {
using namespace chat_internal;

namespace chat_internal {

struct WrapAtom {
	ChatSpan span;
	int w = 0;
	bool is_space = false;
	bool is_newline = false;
};

static Color HighContrastTagColor(int idx) {
	// High-contrast RGB palette for dark chat panels regardless of System graphic skin.
	static constexpr Color kCols[] = {
		Color(242, 245, 250, 255), // 0 white
		Color(138, 180, 248, 255), // 1 blue
		Color(255, 213, 128, 255), // 2 amber
		Color(180, 192, 210, 255), // 3 muted
		Color(129, 218, 148, 255), // 4 green
		Color(242, 139, 130, 255), // 5 critical/red
		Color(206, 147, 255, 255), // 6 violet
		Color(125, 224, 232, 255), // 7 cyan
	};
	if (idx >= 0 && idx < 8) return kCols[idx];
	return kCols[0];
}

std::vector<WrapAtom> AtomizeSpans(const Font& font, const std::vector<ChatSpan>& spans, int icon_w) {
	const int space_w = Text::GetSize(font, " ").width;
	std::vector<WrapAtom> atoms;
	for (const auto& sp : spans) {
		if (sp.kind == ChatSpan::Kind::Color) {
			WrapAtom a; a.span = sp; atoms.push_back(std::move(a));
		} else if (sp.kind == ChatSpan::Kind::MpIcon) {
			WrapAtom a; a.span = sp; a.w = icon_w; atoms.push_back(std::move(a));
		} else {
			const char* p = sp.text.data();
			const char* end = p + sp.text.size();
			while (p < end) {
				if (*p == '\n') { WrapAtom a; a.is_newline = true; atoms.push_back(std::move(a)); ++p; continue; }
				if (*p == ' ') { WrapAtom a; a.span.kind = ChatSpan::Kind::Text; a.span.text = " "; a.w = space_w; a.is_space = true; atoms.push_back(std::move(a)); ++p; continue; }
				auto nxt = Utils::UTF8Next(p, end);
				if (nxt.next == p) break;
				std::string_view ch(p, static_cast<size_t>(nxt.next - p));
				WrapAtom a; a.span.kind = ChatSpan::Kind::Text; a.w = Text::GetSize(font, ch).width; a.span.text.assign(ch);
				atoms.push_back(std::move(a));
				p = nxt.next;
			}
		}
	}
	return atoms;
}

std::vector<std::vector<ChatSpan>> WrapChatSpansImpl(
	const Font& font, const std::vector<ChatSpan>& spans,
	int first_max_width, int next_max_width, int icon_w, int base_color)
{
	std::vector<std::vector<ChatSpan>> lines;
	std::vector<ChatSpan> cur_line;
	int cur_w = 0;
	int cur_color = base_color;
	int limit = std::max(icon_w, first_max_width);
	const int next_limit = std::max(icon_w, next_max_width);

	auto push_line = [&]() {
		if (!cur_line.empty() && cur_line.back().kind == ChatSpan::Kind::Text && !cur_line.back().text.empty() && cur_line.back().text.back() == ' ') {
			cur_line.back().text.pop_back();
		}
		lines.push_back(std::move(cur_line));
		cur_line.clear();
		cur_w = 0;
		limit = next_limit;
		if (cur_color != base_color) {
			ChatSpan c; c.kind = ChatSpan::Kind::Color; c.color = cur_color; cur_line.push_back(std::move(c));
		}
	};
	auto append_text = [&](std::string_view sv) {
		if (sv.empty()) return;
		if (!cur_line.empty() && cur_line.back().kind == ChatSpan::Kind::Text) cur_line.back().text.append(sv);
		else { ChatSpan sp; sp.kind = ChatSpan::Kind::Text; sp.text.assign(sv); cur_line.push_back(std::move(sp)); }
	};

	auto atoms = AtomizeSpans(font, spans, icon_w);
	size_t idx = 0;
	while (idx < atoms.size()) {
		if (atoms[idx].is_newline) { push_line(); ++idx; continue; }
		if (atoms[idx].span.kind == ChatSpan::Kind::Color) { cur_color = atoms[idx].span.color; cur_line.push_back(atoms[idx].span); ++idx; continue; }
		if (atoms[idx].is_space) {
			if (cur_w > 0 && cur_w + atoms[idx].w <= limit) { append_text(" "); cur_w += atoms[idx].w; }
			else if (cur_w > 0) push_line();
			++idx;
			continue;
		}
		size_t wend = idx;
		int word_w = 0;
		while (wend < atoms.size() && !atoms[wend].is_space && !atoms[wend].is_newline) { word_w += atoms[wend].w; ++wend; }
		if (cur_w > 0 && cur_w + word_w > limit) push_line();
		else if (lines.empty() && cur_w == 0 && word_w > limit && word_w <= next_limit) push_line();

		for (size_t k = idx; k < wend; ++k) {
			if (atoms[k].span.kind == ChatSpan::Kind::Color) { cur_color = atoms[k].span.color; cur_line.push_back(atoms[k].span); continue; }
			if (word_w > limit && cur_w > 0 && cur_w + atoms[k].w > limit) push_line();
			if (atoms[k].span.kind == ChatSpan::Kind::MpIcon) cur_line.push_back(atoms[k].span);
			else append_text(atoms[k].span.text);
			cur_w += atoms[k].w;
		}
		idx = wend;
	}
	if (!cur_line.empty() || lines.empty()) lines.push_back(std::move(cur_line));
	return lines;
}

int DrawChatSpansLine(
	Bitmap& dst, int x, int y, int line_h, const Font& font,
	const Bitmap& sys, const std::vector<ChatSpan>& line, Color default_rgba)
{
	int cur_x = x;
	Color cur_rgba = default_rgba;
	int text_y = y + (line_h - font.GetSize('A').height) / 2;

	for (const auto& sp : line) {
		if (sp.kind == ChatSpan::Kind::Color) {
			cur_rgba = HighContrastTagColor(sp.color);
		} else if (sp.kind == ChatSpan::Kind::MpIcon) {
			cur_x += DrawMpIcon(dst, cur_x, y, line_h, sys, sp.col, sp.row);
		} else if (!sp.text.empty()) {
			cur_x += DrawShadowedText(dst, cur_x, text_y, font, cur_rgba, sp.text);
		}
	}
	return cur_x - x;
}

std::vector<ChatSpan> ParseChatSpans(std::string_view text, bool allow_color_tags, bool allow_status_icons) {
	std::vector<ChatSpan> out;
	std::string acc;
	auto flush_text = [&]() {
		if (!acc.empty()) { ChatSpan sp; sp.kind = ChatSpan::Kind::Text; sp.text = std::move(acc); out.push_back(std::move(sp)); acc.clear(); }
	};

	BitmapRef sheet = Cache::MpExfont();
	const int max_cols = sheet ? std::max(1, sheet->GetWidth() / kMpExFontCellSize) : kMpExFontDefaultCols;
	const int max_rows = sheet ? std::max(1, sheet->GetHeight() / kMpExFontCellSize) : kMpExFontDefaultRows;

	const size_t n = text.size();
	size_t i = 0;
	while (i < n) {
		char c = text[i];
		if (allow_color_tags && c == '\\' && i + 1 < n && (text[i + 1] == 'c' || text[i + 1] == 'C')) {
			auto pr = Game_Message::ParseColor(text.data() + i, text.data() + n, '\\', false, 0, false);
			if (pr.next > text.data() + i && pr.value >= 0 && pr.value <= 19) {
				flush_text();
				ChatSpan sp; sp.kind = ChatSpan::Kind::Color; sp.color = pr.value; out.push_back(std::move(sp));
				i = static_cast<size_t>(pr.next - text.data());
				continue;
			}
		}
		if (c == ':') {
			size_t close = text.find(':', i + 1);
			if (close != std::string_view::npos && close > i + 1 && (close - i - 1) <= 24) {
				std::string_view token = text.substr(i + 1, close - i - 1);
				int col = 0, row = 0;
				bool matched = false;
				if (const auto* emoji = FindMpEmoji(token)) {
					col = emoji->col; row = emoji->row; matched = true;
				} else if (ParseMpCoord(token, col, row)) {
					// Block row-0 UI status icons for players/hosts; reject out-of-bounds sheet coordinates.
					matched = (col >= 0 && col < max_cols && row >= 0 && row < max_rows) && (row != 0 || allow_status_icons);
				}
				if (matched) {
					flush_text();
					ChatSpan sp; sp.kind = ChatSpan::Kind::MpIcon; sp.col = col; sp.row = row; out.push_back(std::move(sp));
					i = close + 1;
					continue;
				}
			}
			acc.push_back(':');
			++i;
			continue;
		}
		acc.push_back(c);
		++i;
	}
	flush_text();
	return out;
}

std::vector<ChatSpan> EllipsizeChatSpans(
	const Font& font, const std::vector<ChatSpan>& spans, int max_width, int icon_w)
{
	if (MeasureSpansWidth(font, spans, icon_w) <= max_width) return spans;
	const std::string suffix = "...";
	const int budget = std::max(0, max_width - Text::GetSize(font, suffix).width);
	int used = 0;
	std::vector<ChatSpan> out;
	for (const auto& sp : spans) {
		if (sp.kind == ChatSpan::Kind::Color) { out.push_back(sp); continue; }
		if (sp.kind == ChatSpan::Kind::MpIcon) {
			if (used + icon_w > budget) break;
			out.push_back(sp); used += icon_w; continue;
		}
		std::string acc;
		const bool fit_all = AppendUtf8FittingWidth(font, sp.text, budget, used, acc);
		if (!acc.empty()) out.push_back({ChatSpan::Kind::Text, std::move(acc)});
		if (!fit_all) { out.push_back({ChatSpan::Kind::Text, suffix}); return out; }
	}
	out.push_back({ChatSpan::Kind::Text, suffix});
	return out;
}

} // namespace chat_internal
} // namespace Multiplayer
