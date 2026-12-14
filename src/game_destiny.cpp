/*
 * This file is part of EasyRPG Player.
 *
 * EasyRPG Player is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * EasyRPG Player is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with EasyRPG Player. If not, see <http://www.gnu.org/licenses/>.
 */

#include "game_destiny.h"
#include "filefinder.h"
#include "directory_tree.h"
#include "output.h"
#include "player.h"
#include "main_data.h"
#include "game_variables.h"
#include "game_switches.h"
#include "game_map.h"
#include "game_event.h"
#include "game_player.h"
#include "game_pictures.h"
#include "game_runtime_patches.h"
#include "game_system.h"
#include "game_interpreter.h"
#include "scene.h"
#include "scene_save.h"
#include "cache.h"
#include "bitmap.h"
#include "sprite_picture.h"
#include "input.h"
#include "rand.h"
#include "utils.h"

#include "image_bmp.h"
#include <png.h>
#include <zlib.h>

#include <lcf/reader_util.h>
#include <fmt/format.h>
#include <cmath>
#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <cstring>

#ifndef EMSCRIPTEN
#  include "exe_reader.h"
#endif

using lcf::ToString;
using lcf::rpg::EventCommand;
using lcf::rpg::SaveEventExecFrame;

namespace {
	uint32_t ColorToColorRef(Color c) {
		return static_cast<uint32_t>(c.red)
			| (static_cast<uint32_t>(c.green) << 8)
			| (static_cast<uint32_t>(c.blue) << 16);
	}

	Color ColorRefToColor(uint32_t cref, uint8_t alpha = 255) {
		return Color(
			static_cast<uint8_t>(cref & 0xFF),
			static_cast<uint8_t>((cref >> 8) & 0xFF),
			static_cast<uint8_t>((cref >> 16) & 0xFF),
			alpha
		);
	}

	bool WildcardMatch(std::string_view pattern, std::string_view text) {
		size_t p = 0;
		size_t t = 0;
		size_t star_p = std::string_view::npos;
		size_t star_t = 0;

		while (t < text.size()) {
			if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
				++p;
				++t;
			} else if (p < pattern.size() && pattern[p] == '*') {
				star_p = p++;
				star_t = t;
			} else if (star_p != std::string_view::npos) {
				p = star_p + 1;
				t = ++star_t;
			} else {
				return false;
			}
		}

		while (p < pattern.size() && pattern[p] == '*') {
			++p;
		}
		return p == pattern.size();
	}

	bool LoadIndexedImage(Filesystem_Stream::InputStream& stream, bool transparent, Destiny::AuroraSheet& sheet) {
		if (!stream) {
			return false;
		}
		std::vector<uint8_t> data = Utils::ReadStream(stream);
		if (data.size() < 8) {
			return false;
		}

		// XYZ format
		if (std::memcmp(data.data(), "XYZ1", 4) == 0) {
			uint16_t w = static_cast<uint16_t>(data[4] | (data[5] << 8));
			uint16_t h = static_cast<uint16_t>(data[6] | (data[7] << 8));
			uLongf dst_size = 768 + static_cast<uLongf>(w) * h;
			std::vector<uint8_t> dst_buf(dst_size);
			if (uncompress(dst_buf.data(), &dst_size, data.data() + 8, static_cast<uLongf>(data.size() - 8)) != Z_OK) {
				return false;
			}
			sheet.Create(w, h, true, transparent);
			for (int i = 0; i < 256; ++i) {
				uint8_t r = dst_buf[i * 3 + 0];
				uint8_t g = dst_buf[i * 3 + 1];
				uint8_t b = dst_buf[i * 3 + 2];
				sheet.palette[i] = static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8) | (static_cast<uint32_t>(b) << 16);
			}
			std::memcpy(sheet.indices.data(), dst_buf.data() + 768, static_cast<size_t>(w) * h);
			return true;
		}

		// BMP format (8-bit indexed)
		if (data.size() >= 64 && std::memcmp(data.data(), "BM", 2) == 0) {
			const uint8_t* ptr = data.data() + 10;
			const uint8_t* end = data.data() + data.size();
			uint32_t bits_offset = static_cast<uint32_t>(ptr[0] | (ptr[1] << 8) | (ptr[2] << 16) | (ptr[3] << 24));
			ptr += 4;
			auto hdr = ImageBMP::ParseHeader(ptr, end);
			if (hdr.depth == 8 && hdr.planes == 1 && hdr.compression == 0) {
				bool vflip = hdr.h > 0;
				int h = vflip ? hdr.h : -hdr.h;
				int w = hdr.w;
				const uint8_t* pal = ptr;
				sheet.Create(w, h, true, transparent);
				for (int i = 0; i < hdr.num_colors && i < 256; ++i) {
					const uint8_t* p = pal + i * hdr.palette_size;
					sheet.palette[i] = static_cast<uint32_t>(p[2]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[0]) << 16);
				}
				int padding = (-w) & 3;
				const uint8_t* src_pixels = data.data() + bits_offset;
				for (int y = 0; y < h; ++y) {
					const uint8_t* src_row = src_pixels + (vflip ? h - 1 - y : y) * (w + padding);
					if (src_row + w <= end) {
						std::memcpy(sheet.indices.data() + static_cast<size_t>(y) * w, src_row, w);
					}
				}
				return true;
			}
			return false;
		}

		// PNG format (8-bit paletted)
		if (data.size() >= 8 && std::memcmp(data.data() + 1, "PNG", 3) == 0) {
			png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
			if (!png_ptr) {
				return false;
			}
			png_infop info_ptr = png_create_info_struct(png_ptr);
			if (!info_ptr) {
				png_destroy_read_struct(&png_ptr, nullptr, nullptr);
				return false;
			}
			if (setjmp(png_jmpbuf(png_ptr))) {
				png_destroy_read_struct(&png_ptr, &info_ptr, nullptr);
				return false;
			}

			struct MemReader {
				const uint8_t* ptr;
				size_t rem;
			} reader{ data.data(), data.size() };

			png_set_read_fn(png_ptr, &reader, [](png_structp p, png_bytep out, png_size_t len) {
				auto* r = static_cast<MemReader*>(png_get_io_ptr(p));
				size_t n = std::min(r->rem, static_cast<size_t>(len));
				std::memcpy(out, r->ptr, n);
				r->ptr += n;
				r->rem -= n;
			});

			png_read_info(png_ptr, info_ptr);
			png_uint_32 w = 0;
			png_uint_32 h = 0;
			int bit_depth = 0;
			int color_type = 0;
			png_get_IHDR(png_ptr, info_ptr, &w, &h, &bit_depth, &color_type, nullptr, nullptr, nullptr);

			if (color_type != PNG_COLOR_TYPE_PALETTE) {
				png_destroy_read_struct(&png_ptr, &info_ptr, nullptr);
				return false;
			}

			png_set_packing(png_ptr);
			png_read_update_info(png_ptr, info_ptr);

			png_colorp pal = nullptr;
			int num_pal = 0;
			if (!png_get_valid(png_ptr, info_ptr, PNG_INFO_PLTE) || !png_get_PLTE(png_ptr, info_ptr, &pal, &num_pal)) {
				png_destroy_read_struct(&png_ptr, &info_ptr, nullptr);
				return false;
			}

			sheet.Create(static_cast<int>(w), static_cast<int>(h), true, transparent);
			for (int i = 0; i < num_pal && i < 256; ++i) {
				sheet.palette[i] = static_cast<uint32_t>(pal[i].red)
					| (static_cast<uint32_t>(pal[i].green) << 8)
					| (static_cast<uint32_t>(pal[i].blue) << 16);
			}

			for (png_uint_32 y = 0; y < h; ++y) {
				png_read_row(png_ptr, sheet.indices.data() + static_cast<size_t>(y) * w, nullptr);
			}

			png_read_end(png_ptr, nullptr);
			png_destroy_read_struct(&png_ptr, &info_ptr, nullptr);
			return true;
		}

		return false;
	}

	uint8_t FindOrAddPaletteColor(Destiny::AuroraSheet& sheet, uint32_t cref, int& used_colors) {
		for (int i = 1; i < used_colors; ++i) {
			if (sheet.palette[i] == cref) {
				return static_cast<uint8_t>(i);
			}
		}
		if (used_colors < 256) {
			sheet.palette[used_colors] = cref;
			return static_cast<uint8_t>(used_colors++);
		}
		// Fallback: nearest RGB match in palette[1..255]
		int best_idx = 1;
		int best_dist = INT_MAX;
		int r1 = cref & 0xFF;
		int g1 = (cref >> 8) & 0xFF;
		int b1 = (cref >> 16) & 0xFF;
		for (int i = 1; i < 256; ++i) {
			int r2 = sheet.palette[i] & 0xFF;
			int g2 = (sheet.palette[i] >> 8) & 0xFF;
			int b2 = (sheet.palette[i] >> 16) & 0xFF;
			int dist = (r1 - r2) * (r1 - r2) + (g1 - g2) * (g1 - g2) + (b1 - b2) * (b1 - b2);
			if (dist < best_dist) {
				best_dist = dist;
				best_idx = i;
			}
		}
		return static_cast<uint8_t>(best_idx);
	}

	Game_Character* ResolveCharacterFromHandle(int handle) {
		if (handle < 10000) {
			return nullptr;
		}
		int event_id = handle - 10000;
		if (event_id == 10001 || event_id == 0) {
			return Main_Data::game_player.get();
		}
		return Game_Map::GetEvent(event_id);
	}
}

// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=
//				Value & AuroraSheet Implementations
// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=

namespace Destiny {

void AuroraSheet::Create(int w, int h, bool is_indexed, bool use_transparency) {
	width = std::max(1, w);
	height = std::max(1, h);
	indexed = is_indexed;
	transparent = use_transparency;
	palette.fill(0);
	if (indexed) {
		indices.assign(static_cast<size_t>(width) * height, 0);
	} else {
		indices.clear();
	}
	bitmap = Bitmap::Create(width, height, transparent);
	bitmap->Clear();
	bitmap->SetId(fmt::format("AuroraSheet:create:{}", ++version));
}

void AuroraSheet::InitFromBitmap(const Bitmap& src, bool is_indexed, bool use_transparency) {
	width = src.GetWidth();
	height = src.GetHeight();
	indexed = is_indexed;
	transparent = use_transparency;
	palette.fill(0);

	bitmap = Bitmap::Create(width, height, transparent);
	bitmap->Clear();
	bitmap->BlitFast(0, 0, src, src.GetRect(), Opacity::Opaque());
	bitmap->SetId(fmt::format("AuroraSheet:init:{}", ++version));

	if (!indexed) {
		indices.clear();
		return;
	}

	indices.assign(static_cast<size_t>(width) * height, 0);
	int used_colors = 1; // Index 0 reserved for transparent color
	for (int y = 0; y < height; ++y) {
		for (int x = 0; x < width; ++x) {
			Color c = src.GetColorAt(x, y);
			if (transparent && c.alpha == 0) {
				indices[static_cast<size_t>(y) * width + x] = 0;
			} else {
				uint32_t cref = ColorToColorRef(c);
				indices[static_cast<size_t>(y) * width + x] = FindOrAddPaletteColor(*this, cref, used_colors);
			}
		}
	}
}

BitmapRef AuroraSheet::CloneBitmapForUpdate() const {
	BitmapRef next = Bitmap::Create(width, height, transparent);
	next->Clear();
	if (bitmap) {
		next->BlitFast(0, 0, *bitmap, bitmap->GetRect(), Opacity::Opaque());
	}
	return next;
}

void AuroraSheet::FlushPalette(int handle) {
	if (!indexed || width <= 0 || height <= 0) {
		return;
	}

	bitmap = Bitmap::Create(width, height, transparent);
	bitmap->SetId(fmt::format("AuroraSheet:{}:v{}", handle, ++version));

	uint8_t* dst = static_cast<uint8_t*>(bitmap->pixels());
	int pitch = bitmap->pitch();
	const auto& fmt = Bitmap::pixel_format;

	for (int y = 0; y < height; ++y) {
		uint32_t* row = reinterpret_cast<uint32_t*>(dst + y * pitch);
		for (int x = 0; x < width; ++x) {
			uint8_t idx = indices[static_cast<size_t>(y) * width + x];
			if (transparent && idx == 0) {
				row[x] = 0;
			} else {
				uint32_t cref = palette[idx];
				row[x] = fmt.rgba_to_uint32_t(
					static_cast<uint8_t>(cref & 0xFF),
					static_cast<uint8_t>((cref >> 8) & 0xFF),
					static_cast<uint8_t>((cref >> 16) & 0xFF),
					255
				);
			}
		}
	}
}

void AuroraSheet::FillRect(int x1, int y1, int x2, int y2, uint32_t color, int handle) {
	int rx1 = std::max(0, std::min(x1, x2));
	int ry1 = std::max(0, std::min(y1, y2));
	int rx2 = std::min(width, std::max(x1, x2));
	int ry2 = std::min(height, std::max(y1, y2));
	if (rx1 >= rx2 || ry1 >= ry2) {
		return;
	}

	if (indexed) {
		uint8_t idx = static_cast<uint8_t>(color & 0xFF);
		for (int y = ry1; y < ry2; ++y) {
			std::fill(
				indices.begin() + static_cast<size_t>(y) * width + rx1,
				indices.begin() + static_cast<size_t>(y) * width + rx2,
				idx
			);
		}
		FlushPalette(handle);
	} else {
		if (!bitmap) {
			return;
		}
		BitmapRef next = CloneBitmapForUpdate();
		Rect r(rx1, ry1, rx2 - rx1, ry2 - ry1);
		if (transparent && color == 0) {
			next->ClearRect(r);
		} else {
			next->FillRect(r, ColorRefToColor(color, 255));
		}
		next->SetId(fmt::format("AuroraSheet:{}:v{}", handle, ++version));
		bitmap = std::move(next);
	}
}

void AuroraSheet::BltRect(int dx, int dy, const AuroraSheet& src, int sx1, int sy1, int sx2, int sy2, int trans_color, int handle) {
	int sw = sx2 - sx1;
	int sh = sy2 - sy1;
	if (sw <= 0 || sh <= 0 || !src.bitmap) {
		return;
	}

	if (indexed && src.indexed) {
		for (int y = 0; y < sh; ++y) {
			int sy = sy1 + y;
			int ty = dy + y;
			if (sy < 0 || sy >= src.height || ty < 0 || ty >= height) {
				continue;
			}
			for (int x = 0; x < sw; ++x) {
				int sx = sx1 + x;
				int tx = dx + x;
				if (sx < 0 || sx >= src.width || tx < 0 || tx >= width) {
					continue;
				}
				uint8_t idx = src.indices[static_cast<size_t>(sy) * src.width + sx];
				if (trans_color >= 0 && idx == static_cast<uint8_t>(trans_color & 0xFF)) {
					continue;
				}
				indices[static_cast<size_t>(ty) * width + tx] = idx;
			}
		}
		FlushPalette(handle);
	} else if (bitmap) {
		BitmapRef next = CloneBitmapForUpdate();
		Rect src_rect(sx1, sy1, sw, sh);
		if (trans_color >= 0) {
			next->Blit(dx, dy, *src.bitmap, src_rect, Opacity::Opaque());
		} else {
			next->BlitFast(dx, dy, *src.bitmap, src_rect, Opacity::Opaque());
		}
		next->SetId(fmt::format("AuroraSheet:{}:v{}", handle, ++version));
		bitmap = std::move(next);
	}
}

void AuroraSheet::CopyPalette(const AuroraSheet& src, int handle) {
	palette = src.palette;
	FlushPalette(handle);
}

void AuroraSheet::SetPixel(int x, int y, uint32_t color, int handle) {
	if (x < 0 || x >= width || y < 0 || y >= height) {
		return;
	}
	if (indexed) {
		indices[static_cast<size_t>(y) * width + x] = static_cast<uint8_t>(color & 0xFF);
		FlushPalette(handle);
	} else if (bitmap) {
		BitmapRef next = CloneBitmapForUpdate();
		next->FillRect(Rect(x, y, 1, 1), ColorRefToColor(color, 255));
		next->SetId(fmt::format("AuroraSheet:{}:v{}", handle, ++version));
		bitmap = std::move(next);
	}
}

uint32_t AuroraSheet::GetPixel(int x, int y) const {
	if (x < 0 || x >= width || y < 0 || y >= height) {
		return 0;
	}
	if (indexed) {
		return indices[static_cast<size_t>(y) * width + x];
	}
	if (bitmap) {
		return ColorToColorRef(bitmap->GetColorAt(x, y));
	}
	return 0;
}

bool Value::ToBool() const {
	switch (_type) {
		case ValueType::Bool:
		case ValueType::Int:
			return _intVal != 0;
		case ValueType::Float:
			return _floatVal != 0.0;
		case ValueType::String:
			return !_strVal.empty() && _strVal != "0" && _strVal != "false";
		case ValueType::Nil:
		default:
			return false;
	}
}

int64_t Value::ToInt() const {
	switch (_type) {
		case ValueType::Bool:
		case ValueType::Int:
			return _intVal;
		case ValueType::Float:
			return static_cast<int64_t>(_floatVal);
		case ValueType::String: {
			try {
				return std::stoll(_strVal, nullptr, 0);
			} catch (...) {
				return 0;
			}
		}
		case ValueType::Nil:
		default:
			return 0;
	}
}

double Value::ToFloat() const {
	switch (_type) {
		case ValueType::Bool:
		case ValueType::Int:
			return static_cast<double>(_intVal);
		case ValueType::Float:
			return _floatVal;
		case ValueType::String: {
			try {
				return std::stod(_strVal);
			} catch (...) {
				return 0.0;
			}
		}
		case ValueType::Nil:
		default:
			return 0.0;
	}
}

std::string Value::ToString() const {
	switch (_type) {
		case ValueType::Bool:
			return _intVal ? "1" : "0";
		case ValueType::Int:
			return std::to_string(_intVal);
		case ValueType::Float: {
			std::string s = std::to_string(_floatVal);
			s.erase(s.find_last_not_of('0') + 1, std::string::npos);
			if (!s.empty() && s.back() == '.') {
				s.pop_back();
			}
			return s;
		}
		case ValueType::String:
			return _strVal;
		case ValueType::Nil:
		default:
			return "";
	}
}

} // namespace Destiny

// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=
//				DestinyScript Tokenizer & Execution Engine
// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=

namespace {
	enum class TokenType {
		Eof,
		Number,
		String,
		Identifier,

		Semicolon,
		Comma,
		Dot,
		Question,
		Colon,
		OpenParen,
		CloseParen,
		OpenBracket,
		CloseBracket,
		OpenBrace,
		CloseBrace,

		Assign,
		PlusAssign,
		MinusAssign,
		MultiplyAssign,
		DivideAssign,
		ModuloAssign,
		BitAndAssign,
		BitOrAssign,
		BitXorAssign,
		ShiftLeftAssign,
		ShiftRightAssign,
		ConcatAssign,

		Equal,
		NotEqual,
		EqualType,
		NotEqualType,
		Less,
		LessEqual,
		Greater,
		GreaterEqual,

		Plus,
		Minus,
		Multiply,
		Divide,
		Modulo,
		BitAnd,
		BitOr,
		BitXor,
		BitNot,
		ShiftLeft,
		ShiftRight,
		ShiftRightLogical,
		Concat,

		LogicalAnd,
		LogicalOr,
		LogicalNot,
		Increment,
		Decrement,

		KwIf,
		KwElse,
		KwEndIf,
		KwWhile,
		KwEndWhile,
		KwDo,
		KwLoop,
		KwUntil,
		KwFor,
		KwNext,
		KwBreak,
		KwContinue,
		KwReturn,
		KwVar,
		KwTrue,
		KwFalse,
		KwNull
	};

	struct Token {
		TokenType type = TokenType::Eof;
		Destiny::Value val;
		std::string text;
	};

	class Lexer {
	public:
		explicit Lexer(std::string_view src) : _src(src) {}

		std::vector<Token> Tokenize() {
			std::vector<Token> tokens;
			while (true) {
				Token t = Next();
				tokens.push_back(t);
				if (t.type == TokenType::Eof) {
					break;
				}
			}
			return tokens;
		}

	private:
		std::string_view _src;
		size_t _pos = 0;

		void SkipWhitespace() {
			while (_pos < _src.size()) {
				char c = _src[_pos];
				if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == 0x0B) {
					++_pos;
					continue;
				}
				if (c == '/' && _pos + 1 < _src.size()) {
					if (_src[_pos + 1] == '/') {
						_pos += 2;
						while (_pos < _src.size() && _src[_pos] != '\n') {
							++_pos;
						}
						continue;
					}
					if (_src[_pos + 1] == '*') {
						_pos += 2;
						while (_pos + 1 < _src.size() && !(_src[_pos] == '*' && _src[_pos + 1] == '/')) {
							++_pos;
						}
						if (_pos + 1 < _src.size()) {
							_pos += 2;
						} else {
							_pos = _src.size();
						}
						continue;
					}
				}
				break;
			}
		}

		Token Next() {
			SkipWhitespace();
			if (_pos >= _src.size()) {
				return { TokenType::Eof, {}, "" };
			}

			char c = _src[_pos];

			if (std::isdigit(static_cast<unsigned char>(c)) ||
				(c == '.' && _pos + 1 < _src.size() && std::isdigit(static_cast<unsigned char>(_src[_pos + 1])))) {
				return LexNumber();
			}

			if (c == '"') {
				return LexString();
			}

			if (c == '<' && _pos + 2 < _src.size() && _src[_pos + 1] == '<' && _src[_pos + 2] == '<') {
				return LexHereDoc();
			}

			if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
				return LexIdentifier();
			}

			return LexOperator();
		}

		Token LexNumber() {
			size_t start = _pos;
			if (_src[_pos] == '0' && _pos + 1 < _src.size()) {
				char next = std::tolower(static_cast<unsigned char>(_src[_pos + 1]));
				if (next == 'x') {
					_pos += 2;
					while (_pos < _src.size() && std::isxdigit(static_cast<unsigned char>(_src[_pos]))) {
						++_pos;
					}
					int64_t v = std::strtoll(std::string(_src.substr(start, _pos - start)).c_str(), nullptr, 16);
					return { TokenType::Number, Destiny::Value(v), std::string(_src.substr(start, _pos - start)) };
				}
				if (next == 'b') {
					_pos += 2;
					while (_pos < _src.size() && (_src[_pos] == '0' || _src[_pos] == '1')) {
						++_pos;
					}
					int64_t v = std::strtoll(std::string(_src.substr(start + 2, _pos - start - 2)).c_str(), nullptr, 2);
					return { TokenType::Number, Destiny::Value(v), std::string(_src.substr(start, _pos - start)) };
				}
				if (next == 'o') {
					_pos += 2;
					while (_pos < _src.size() && _src[_pos] >= '0' && _src[_pos] <= '7') {
						++_pos;
					}
					int64_t v = std::strtoll(std::string(_src.substr(start + 2, _pos - start - 2)).c_str(), nullptr, 8);
					return { TokenType::Number, Destiny::Value(v), std::string(_src.substr(start, _pos - start)) };
				}
			}

			bool is_float = false;
			while (_pos < _src.size() && (std::isdigit(static_cast<unsigned char>(_src[_pos])) || _src[_pos] == '.')) {
				if (_src[_pos] == '.') {
					if (is_float) {
						break;
					}
					is_float = true;
				}
				++_pos;
			}

			std::string num_str(_src.substr(start, _pos - start));
			if (is_float) {
				return { TokenType::Number, Destiny::Value(std::strtod(num_str.c_str(), nullptr)), num_str };
			}
			return { TokenType::Number, Destiny::Value(std::strtoll(num_str.c_str(), nullptr, 10)), num_str };
		}

		Token LexString() {
			++_pos; // Skip opening quote
			std::string str;
			while (_pos < _src.size()) {
				if (_src[_pos] == '"') {
					if (_pos + 1 < _src.size() && _src[_pos + 1] == '"') {
						str += '"';
						_pos += 2;
						continue;
					}
					++_pos;
					break;
				}
				str += _src[_pos++];
			}
			return { TokenType::String, Destiny::Value(std::move(str)), "" };
		}

		Token LexHereDoc() {
			_pos += 3;
			while (_pos < _src.size() && (_src[_pos] == ' ' || _src[_pos] == '\t')) {
				++_pos;
			}
			size_t tag_start = _pos;
			while (_pos < _src.size() && (std::isalnum(static_cast<unsigned char>(_src[_pos])) || _src[_pos] == '_')) {
				++_pos;
			}
			std::string tag(_src.substr(tag_start, _pos - tag_start));
			while (_pos < _src.size() && _src[_pos] != '\n') {
				++_pos;
			}
			if (_pos < _src.size()) {
				++_pos;
			}

			size_t content_start = _pos;
			std::string end_marker = "\n" + tag;
			size_t found = _src.substr(_pos).find(end_marker);
			if (found != std::string_view::npos) {
				std::string content(_src.substr(content_start, found));
				if (!content.empty() && content.back() == '\r') {
					content.pop_back();
				}
				_pos += found + end_marker.size();
				while (_pos < _src.size() && _src[_pos] != '\n') {
					++_pos;
				}
				if (_pos < _src.size()) {
					++_pos;
				}
				return { TokenType::String, Destiny::Value(std::move(content)), "" };
			}

			std::string content(_src.substr(content_start));
			_pos = _src.size();
			return { TokenType::String, Destiny::Value(std::move(content)), "" };
		}

		Token LexIdentifier() {
			size_t start = _pos;
			while (_pos < _src.size() && (std::isalnum(static_cast<unsigned char>(_src[_pos])) || _src[_pos] == '_')) {
				++_pos;
			}
			std::string id(_src.substr(start, _pos - start));
			std::string lower_id = Utils::LowerCase(id);

			if (lower_id == "if") return { TokenType::KwIf, {}, lower_id };
			if (lower_id == "else") return { TokenType::KwElse, {}, lower_id };
			if (lower_id == "endif") return { TokenType::KwEndIf, {}, lower_id };
			if (lower_id == "while") return { TokenType::KwWhile, {}, lower_id };
			if (lower_id == "endwhile") return { TokenType::KwEndWhile, {}, lower_id };
			if (lower_id == "do") return { TokenType::KwDo, {}, lower_id };
			if (lower_id == "loop") return { TokenType::KwLoop, {}, lower_id };
			if (lower_id == "until") return { TokenType::KwUntil, {}, lower_id };
			if (lower_id == "for") return { TokenType::KwFor, {}, lower_id };
			if (lower_id == "next") return { TokenType::KwNext, {}, lower_id };
			if (lower_id == "break") return { TokenType::KwBreak, {}, lower_id };
			if (lower_id == "continue") return { TokenType::KwContinue, {}, lower_id };
			if (lower_id == "return") return { TokenType::KwReturn, {}, lower_id };
			if (lower_id == "var") return { TokenType::KwVar, {}, lower_id };
			if (lower_id == "true") return { TokenType::KwTrue, Destiny::Value(true), lower_id };
			if (lower_id == "false") return { TokenType::KwFalse, Destiny::Value(false), lower_id };
			if (lower_id == "null") return { TokenType::KwNull, Destiny::Value(), lower_id };

			return { TokenType::Identifier, {}, lower_id };
		}

		Token LexOperator() {
			char c = _src[_pos++];
			auto match = [&](char expected) -> bool {
				if (_pos < _src.size() && _src[_pos] == expected) {
					++_pos;
					return true;
				}
				return false;
			};

			switch (c) {
				case ';': return { TokenType::Semicolon, {}, ";" };
				case ',': return { TokenType::Comma, {}, "," };
				case '?': return { TokenType::Question, {}, "?" };
				case ':': return { TokenType::Colon, {}, ":" };
				case '(': return { TokenType::OpenParen, {}, "(" };
				case ')': return { TokenType::CloseParen, {}, ")" };
				case '[': return { TokenType::OpenBracket, {}, "[" };
				case ']': return { TokenType::CloseBracket, {}, "]" };
				case '{': return { TokenType::OpenBrace, {}, "{" };
				case '}': return { TokenType::CloseBrace, {}, "}" };
				case '~': return { TokenType::BitNot, {}, "~" };

				case '.':
					if (match('.')) {
						if (match('=')) {
							return { TokenType::ConcatAssign, {}, "..=" };
						}
						return { TokenType::Concat, {}, ".." };
					}
					return { TokenType::Dot, {}, "." };

				case '+':
					if (match('+')) return { TokenType::Increment, {}, "++" };
					if (match('=')) return { TokenType::PlusAssign, {}, "+=" };
					return { TokenType::Plus, {}, "+" };
				case '-':
					if (match('-')) return { TokenType::Decrement, {}, "--" };
					if (match('=')) return { TokenType::MinusAssign, {}, "-=" };
					return { TokenType::Minus, {}, "-" };
				case '*':
					if (match('=')) return { TokenType::MultiplyAssign, {}, "*=" };
					return { TokenType::Multiply, {}, "*" };
				case '/':
					if (match('=')) return { TokenType::DivideAssign, {}, "/=" };
					return { TokenType::Divide, {}, "/" };
				case '%':
					if (match('=')) return { TokenType::ModuloAssign, {}, "%=" };
					return { TokenType::Modulo, {}, "%" };
				case '^':
					if (match('=')) return { TokenType::BitXorAssign, {}, "^=" };
					return { TokenType::BitXor, {}, "^" };
				case '&':
					if (match('&')) return { TokenType::LogicalAnd, {}, "&&" };
					if (match('=')) return { TokenType::BitAndAssign, {}, "&=" };
					return { TokenType::BitAnd, {}, "&" };
				case '|':
					if (match('|')) return { TokenType::LogicalOr, {}, "||" };
					if (match('=')) return { TokenType::BitOrAssign, {}, "|=" };
					return { TokenType::BitOr, {}, "|" };
				case '=':
					if (match('=')) {
						if (match('=')) return { TokenType::EqualType, {}, "===" };
						return { TokenType::Equal, {}, "==" };
					}
					return { TokenType::Assign, {}, "=" };
				case '!':
					if (match('=')) {
						if (match('=')) return { TokenType::NotEqualType, {}, "!==" };
						return { TokenType::NotEqual, {}, "!=" };
					}
					return { TokenType::LogicalNot, {}, "!" };
				case '<':
					if (match('<')) {
						if (match('=')) return { TokenType::ShiftLeftAssign, {}, "<<=" };
						return { TokenType::ShiftLeft, {}, "<<" };
					}
					if (match('=')) return { TokenType::LessEqual, {}, "<=" };
					return { TokenType::Less, {}, "<" };
				case '>':
					if (match('>')) {
						if (match('>')) {
							return { TokenType::ShiftRightLogical, {}, ">>>" };
						}
						if (match('=')) return { TokenType::ShiftRightAssign, {}, ">>=" };
						return { TokenType::ShiftRight, {}, ">>" };
					}
					if (match('=')) return { TokenType::GreaterEqual, {}, ">=" };
					return { TokenType::Greater, {}, ">" };
				default:
					return { TokenType::Eof, {}, "" };
			}
		}
	};

	// Directory search handle context for FindFirst / FindNext compatibility
	struct DirectorySearchState {
		std::vector<std::string> matches;
		size_t current_index = 0;
	};
	static std::unordered_map<int, DirectorySearchState> s_active_searches;
	static int s_next_search_handle = 1;
	static int s_last_search_handle = 0;

	enum class ExecFlow {
		Normal,
		Break,
		Continue,
		Return
	};

	class InterpreterContext {
	public:
		InterpreterContext(const std::vector<Token>& tokens, Game_Destiny& host, std::unordered_map<std::string, Destiny::Value>& vars, int calling_event_id)
			: _tokens(tokens), _host(host), _vars(vars), _calling_event_id(calling_event_id) {}

		void Run() {
			while (_pc < _tokens.size() && _tokens[_pc].type != TokenType::Eof) {
				ExecuteStatement();
				if (_flow != ExecFlow::Normal) {
					_flow = ExecFlow::Normal;
				}
			}
		}

	private:
		const std::vector<Token>& _tokens;
		Game_Destiny& _host;
		std::unordered_map<std::string, Destiny::Value>& _vars;
		int _calling_event_id = 0;
		size_t _pc = 0;
		ExecFlow _flow = ExecFlow::Normal;
		int _step_count = 0;
		static constexpr int MAX_STEPS = 500000;

		struct LValue {
			enum class Kind { None, Variable, RmVariable, RmSwitch, Dword, Float, String, AuroraPalette, PictureProp };
			Kind kind = Kind::None;
			std::string name;
			int index = 0;
			int handle = 0;
		};

		const Token& Peek(size_t offset = 0) const {
			size_t idx = _pc + offset;
			if (idx >= _tokens.size()) {
				return _tokens.back(); // Eof
			}
			return _tokens[idx];
		}

		const Token& Advance() {
			if (_pc < _tokens.size()) {
				return _tokens[_pc++];
			}
			return _tokens.back();
		}

		bool Match(TokenType type) {
			if (Peek().type == type) {
				Advance();
				return true;
			}
			return false;
		}

		void CheckLimits() {
			if (++_step_count > MAX_STEPS) {
				_flow = ExecFlow::Break;
				_pc = _tokens.size();
				Output::Warning("[Destiny]: Script exceeded maximum execution steps limit");
			}
		}

		int ResolveThisEventId() const {
			if (_calling_event_id > 0) {
				return _calling_event_id;
			}
			int id = Game_Interpreter::GetForegroundInterpreter().GetThisEventId();
			return id > 0 ? id : 10001;
		}

		int ResolveAuroraHandle(const std::string& obj) const {
			std::string base = obj;
			if (EndsWith(base, ".palette")) {
				base.resize(base.size() - 8);
			}
			if (EndsWith(base, ".aurorasheet")) {
				base.resize(base.size() - 12);
			}

			if (base.rfind("event_", 0) == 0) {
				int id = std::atoi(base.c_str() + 6);
				if (id == 0) {
					id = ResolveThisEventId();
				}
				return 10000 + id;
			}
			if (base.rfind("picture_", 0) == 0) {
				return std::atoi(base.c_str() + 8);
			}
			return 0;
		}

		void SkipExpressionTokens(TokenType stop_token) {
			int paren_depth = 0;
			int bracket_depth = 0;
			while (_pc < _tokens.size() && Peek().type != TokenType::Eof) {
				TokenType t = Peek().type;
				if (paren_depth == 0 && bracket_depth == 0 && t == stop_token) {
					return;
				}
				if (t == TokenType::OpenParen) {
					++paren_depth;
				} else if (t == TokenType::CloseParen && paren_depth > 0) {
					--paren_depth;
				} else if (t == TokenType::OpenBracket) {
					++bracket_depth;
				} else if (t == TokenType::CloseBracket && bracket_depth > 0) {
					--bracket_depth;
				}
				Advance();
			}
		}

		void SkipUntilBlockEnd(TokenType end_token1, TokenType end_token2 = TokenType::Eof) {
			if (end_token1 == TokenType::CloseBrace) {
				int brace_depth = 1;
				while (_pc < _tokens.size() && Peek().type != TokenType::Eof) {
					TokenType t = Peek().type;
					if (t == TokenType::OpenBrace) {
						++brace_depth;
					} else if (t == TokenType::CloseBrace) {
						if (--brace_depth == 0) {
							Advance();
							return;
						}
					}
					Advance();
				}
				return;
			}

			std::vector<TokenType> stack;
			stack.push_back(end_token1);
			(void)end_token2;

			while (_pc < _tokens.size() && Peek().type != TokenType::Eof) {
				TokenType t = Peek().type;

				if (t == TokenType::KwIf || t == TokenType::KwFor || t == TokenType::KwWhile) {
					TokenType closer = (t == TokenType::KwIf) ? TokenType::KwEndIf
						: (t == TokenType::KwFor) ? TokenType::KwNext
						: TokenType::KwEndWhile;

					if (t == TokenType::KwWhile && stack.back() == TokenType::KwDo) {
						stack.pop_back();
						Advance();
						if (Match(TokenType::OpenParen)) {
							SkipExpressionTokens(TokenType::CloseParen);
							Match(TokenType::CloseParen);
						}
						if (stack.empty()) {
							Match(TokenType::Semicolon);
							return;
						}
						continue;
					}

					Advance();
					if (Match(TokenType::OpenParen)) {
						SkipExpressionTokens(TokenType::CloseParen);
						Match(TokenType::CloseParen);
					}
					if (Match(TokenType::OpenBrace)) {
						stack.push_back(TokenType::CloseBrace);
					} else {
						stack.push_back(closer);
					}
					continue;
				}

				if (t == TokenType::KwDo) {
					Advance();
					if (Match(TokenType::OpenBrace)) {
						stack.push_back(TokenType::CloseBrace);
					} else {
						stack.push_back(TokenType::KwDo);
					}
					continue;
				}

				if (t == TokenType::OpenBrace) {
					stack.push_back(TokenType::CloseBrace);
					Advance();
					continue;
				}

				TokenType expected = stack.back();
				bool matches = (t == expected)
					|| (expected == TokenType::KwEndWhile && t == TokenType::KwLoop)
					|| (expected == TokenType::KwDo && (t == TokenType::KwLoop || t == TokenType::KwUntil));

				if (matches) {
					stack.pop_back();
					Advance();
					if (t == TokenType::KwUntil) {
						if (Match(TokenType::OpenParen)) {
							SkipExpressionTokens(TokenType::CloseParen);
							Match(TokenType::CloseParen);
						}
					} else if (t == TokenType::KwLoop && (Match(TokenType::KwWhile) || Match(TokenType::KwUntil))) {
						if (Match(TokenType::OpenParen)) {
							SkipExpressionTokens(TokenType::CloseParen);
							Match(TokenType::CloseParen);
						}
					}
					if (stack.empty()) {
						Match(TokenType::Semicolon);
						return;
					}
					continue;
				}

				Advance();
			}
		}

		void ExecuteStatement() {
			CheckLimits();
			if (_flow != ExecFlow::Normal || _pc >= _tokens.size()) {
				return;
			}

			if (Match(TokenType::Semicolon)) {
				return;
			}

			if (Peek().type == TokenType::KwEndIf || Peek().type == TokenType::KwNext ||
				Peek().type == TokenType::KwEndWhile || Peek().type == TokenType::KwLoop ||
				Peek().type == TokenType::CloseBrace) {
				Advance();
				Match(TokenType::Semicolon);
				return;
			}

			if (Match(TokenType::OpenBrace)) {
				while (_pc < _tokens.size() && Peek().type != TokenType::CloseBrace && Peek().type != TokenType::Eof) {
					ExecuteStatement();
					if (_flow != ExecFlow::Normal) {
						break;
					}
				}
				Match(TokenType::CloseBrace);
				return;
			}

			if (Match(TokenType::KwIf)) {
				ExecuteIf();
				return;
			}

			if (Match(TokenType::KwFor)) {
				ExecuteFor();
				return;
			}

			if (Match(TokenType::KwWhile)) {
				ExecuteWhile();
				return;
			}

			if (Match(TokenType::KwDo)) {
				ExecuteDoWhile();
				return;
			}

			if (Match(TokenType::KwBreak)) {
				_flow = ExecFlow::Break;
				Match(TokenType::Semicolon);
				return;
			}

			if (Match(TokenType::KwContinue)) {
				_flow = ExecFlow::Continue;
				Match(TokenType::Semicolon);
				return;
			}

			if (Match(TokenType::KwReturn)) {
				if (Peek().type != TokenType::Semicolon && Peek().type != TokenType::Eof) {
					EvaluateExpression();
				}
				_flow = ExecFlow::Return;
				Match(TokenType::Semicolon);
				return;
			}

			if (Match(TokenType::KwVar)) {
				std::string name = Advance().text;
				Destiny::Value val;
				if (Match(TokenType::Assign)) {
					val = EvaluateExpression();
				}
				_vars[name] = val;
				Match(TokenType::Semicolon);
				return;
			}

			EvaluateExpression();
			Match(TokenType::Semicolon);
		}

		void ExecuteIf() {
			Match(TokenType::OpenParen);
			Destiny::Value cond = EvaluateExpression();
			Match(TokenType::CloseParen);

			bool is_braced = Match(TokenType::OpenBrace);

			if (cond.ToBool()) {
				if (is_braced) {
					while (_pc < _tokens.size() && Peek().type != TokenType::CloseBrace && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (_flow != ExecFlow::Normal) {
							break;
						}
					}
					if (_flow != ExecFlow::Normal) {
						SkipUntilBlockEnd(TokenType::CloseBrace);
					} else {
						Match(TokenType::CloseBrace);
					}

					while (Match(TokenType::KwElse)) {
						if (Match(TokenType::KwIf)) {
							Match(TokenType::OpenParen);
							SkipExpressionTokens(TokenType::CloseParen);
							Match(TokenType::CloseParen);
							if (Match(TokenType::OpenBrace)) {
								SkipUntilBlockEnd(TokenType::CloseBrace);
							} else {
								SkipUntilBlockEnd(TokenType::KwEndIf);
								break;
							}
						} else if (Match(TokenType::OpenBrace)) {
							SkipUntilBlockEnd(TokenType::CloseBrace);
							break;
						} else {
							SkipUntilBlockEnd(TokenType::KwEndIf);
							break;
						}
					}
				} else {
					while (_pc < _tokens.size() && Peek().type != TokenType::KwEndIf &&
						   Peek().type != TokenType::KwElse && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (_flow != ExecFlow::Normal) {
							break;
						}
					}
					if (_flow != ExecFlow::Normal) {
						SkipUntilBlockEnd(TokenType::KwEndIf);
					} else if (Match(TokenType::KwElse)) {
						SkipUntilBlockEnd(TokenType::KwEndIf);
					} else {
						Match(TokenType::KwEndIf);
						Match(TokenType::Semicolon);
					}
				}
			} else {
				if (is_braced) {
					SkipUntilBlockEnd(TokenType::CloseBrace);
					if (!Match(TokenType::KwElse)) {
						return;
					}
					if (Match(TokenType::KwIf)) {
						ExecuteIf();
						return;
					}
					if (Match(TokenType::OpenBrace)) {
						while (_pc < _tokens.size() && Peek().type != TokenType::CloseBrace && Peek().type != TokenType::Eof) {
							ExecuteStatement();
							if (_flow != ExecFlow::Normal) {
								break;
							}
						}
						if (_flow != ExecFlow::Normal) {
							SkipUntilBlockEnd(TokenType::CloseBrace);
						} else {
							Match(TokenType::CloseBrace);
						}
					} else {
						while (_pc < _tokens.size() && Peek().type != TokenType::KwEndIf && Peek().type != TokenType::Eof) {
							ExecuteStatement();
							if (_flow != ExecFlow::Normal) {
								break;
							}
						}
						if (_flow != ExecFlow::Normal) {
							SkipUntilBlockEnd(TokenType::KwEndIf);
						} else {
							Match(TokenType::KwEndIf);
							Match(TokenType::Semicolon);
						}
					}
				} else {
					int depth = 1;
					bool found_else = false;
					while (_pc < _tokens.size() && Peek().type != TokenType::Eof) {
						TokenType t = Peek().type;
						if (t == TokenType::KwIf) {
							Advance();
							if (Match(TokenType::OpenParen)) {
								SkipExpressionTokens(TokenType::CloseParen);
								Match(TokenType::CloseParen);
							}
							if (Match(TokenType::OpenBrace)) {
								SkipUntilBlockEnd(TokenType::CloseBrace);
							} else {
								++depth;
							}
							continue;
						}
						if (t == TokenType::KwElse && depth == 1) {
							Advance();
							found_else = true;
							break;
						}
						if (t == TokenType::KwEndIf) {
							if (--depth == 0) {
								Advance();
								Match(TokenType::Semicolon);
								return;
							}
						}
						Advance();
					}
					if (!found_else) {
						return;
					}

					while (_pc < _tokens.size() && Peek().type != TokenType::KwEndIf && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (_flow != ExecFlow::Normal) {
							break;
						}
					}
					if (_flow != ExecFlow::Normal) {
						SkipUntilBlockEnd(TokenType::KwEndIf);
					} else {
						Match(TokenType::KwEndIf);
						Match(TokenType::Semicolon);
					}
				}
			}
		}

		void ExecuteFor() {
			Match(TokenType::OpenParen);
			if (Peek().type != TokenType::Semicolon) {
				if (Match(TokenType::KwVar)) {
					std::string name = Advance().text;
					Destiny::Value val;
					if (Match(TokenType::Assign)) {
						val = EvaluateExpression();
					}
					_vars[name] = val;
				} else {
					EvaluateExpression();
				}
			}
			Match(TokenType::Semicolon);

			size_t cond_pc = _pc;
			SkipExpressionTokens(TokenType::Semicolon);
			Match(TokenType::Semicolon);

			size_t step_pc = _pc;
			if (Peek().type != TokenType::CloseParen) {
				SkipExpressionTokens(TokenType::CloseParen);
			}
			Match(TokenType::CloseParen);

			bool is_braced = Match(TokenType::OpenBrace);
			size_t body_start_pc = _pc;

			while (true) {
				CheckLimits();
				if (_flow == ExecFlow::Break || _flow == ExecFlow::Return) {
					_flow = ExecFlow::Normal;
					break;
				}

				_pc = cond_pc;
				Destiny::Value cond = EvaluateExpression();
				if (!cond.ToBool()) {
					break;
				}

				_pc = body_start_pc;
				if (is_braced) {
					while (_pc < _tokens.size() && Peek().type != TokenType::CloseBrace && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (_flow != ExecFlow::Normal) {
							break;
						}
					}
				} else {
					while (_pc < _tokens.size() && Peek().type != TokenType::KwNext && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (_flow != ExecFlow::Normal) {
							break;
						}
					}
				}

				if (_flow == ExecFlow::Break) {
					_flow = ExecFlow::Normal;
					break;
				}
				if (_flow == ExecFlow::Return) {
					break;
				}
				_flow = ExecFlow::Normal;

				_pc = step_pc;
				if (Peek().type != TokenType::CloseParen) {
					EvaluateExpression();
				}
			}

			_pc = body_start_pc;
			if (is_braced) {
				SkipUntilBlockEnd(TokenType::CloseBrace);
			} else {
				SkipUntilBlockEnd(TokenType::KwNext);
			}
		}

		void ExecuteWhile() {
			Match(TokenType::OpenParen);
			size_t cond_pc = _pc;
			SkipExpressionTokens(TokenType::CloseParen);
			Match(TokenType::CloseParen);

			bool is_braced = Match(TokenType::OpenBrace);
			size_t body_start_pc = _pc;

			while (true) {
				CheckLimits();
				if (_flow == ExecFlow::Break || _flow == ExecFlow::Return) {
					_flow = ExecFlow::Normal;
					break;
				}

				_pc = cond_pc;
				Destiny::Value cond = EvaluateExpression();
				if (!cond.ToBool()) {
					break;
				}

				_pc = body_start_pc;
				if (is_braced) {
					while (_pc < _tokens.size() && Peek().type != TokenType::CloseBrace && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (_flow != ExecFlow::Normal) {
							break;
						}
					}
				} else {
					while (_pc < _tokens.size() && Peek().type != TokenType::KwEndWhile &&
						   Peek().type != TokenType::KwLoop && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (_flow != ExecFlow::Normal) {
							break;
						}
					}
				}

				if (_flow == ExecFlow::Break) {
					_flow = ExecFlow::Normal;
					break;
				}
				if (_flow == ExecFlow::Return) {
					break;
				}
				_flow = ExecFlow::Normal;
			}

			_pc = body_start_pc;
			if (is_braced) {
				SkipUntilBlockEnd(TokenType::CloseBrace);
			} else {
				SkipUntilBlockEnd(TokenType::KwEndWhile, TokenType::KwLoop);
			}
		}

		void ExecuteDoWhile() {
			bool is_braced = Match(TokenType::OpenBrace);
			size_t body_start_pc = _pc;

			while (true) {
				CheckLimits();
				_pc = body_start_pc;

				if (is_braced) {
					while (_pc < _tokens.size() && Peek().type != TokenType::CloseBrace && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (_flow != ExecFlow::Normal) {
							break;
						}
					}
					if (_flow != ExecFlow::Normal) {
						SkipUntilBlockEnd(TokenType::CloseBrace);
					} else {
						Match(TokenType::CloseBrace);
					}
				} else {
					while (_pc < _tokens.size() && Peek().type != TokenType::KwWhile &&
						   Peek().type != TokenType::KwUntil && Peek().type != TokenType::KwLoop && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (_flow != ExecFlow::Normal) {
							break;
						}
					}
				}

				if (_flow == ExecFlow::Break) {
					_flow = ExecFlow::Normal;
					if (!is_braced) {
						while (_pc < _tokens.size() && Peek().type != TokenType::KwWhile &&
							   Peek().type != TokenType::KwUntil && Peek().type != TokenType::KwLoop && Peek().type != TokenType::Eof) {
							Advance();
						}
					}
					if (Match(TokenType::KwLoop) || Match(TokenType::KwWhile) || Match(TokenType::KwUntil)) {
						if (Match(TokenType::OpenParen)) {
							SkipExpressionTokens(TokenType::CloseParen);
							Match(TokenType::CloseParen);
						}
						Match(TokenType::Semicolon);
					}
					break;
				}
				if (_flow == ExecFlow::Return) {
					break;
				}
				_flow = ExecFlow::Normal;

				bool has_loop = Match(TokenType::KwLoop);
				bool is_until = Match(TokenType::KwUntil);
				bool is_while = !is_until && Match(TokenType::KwWhile);
				if (!is_until && !is_while) {
					if (has_loop) {
						Match(TokenType::Semicolon);
						continue;
					}
					break;
				}

				Match(TokenType::OpenParen);
				Destiny::Value cond = EvaluateExpression();
				Match(TokenType::CloseParen);
				Match(TokenType::Semicolon);

				bool keep_running = is_until ? !cond.ToBool() : cond.ToBool();
				if (!keep_running) {
					break;
				}
			}
		}

		Destiny::Value EvaluateExpression() {
			return ParseAssignment();
		}

		Destiny::Value ParseAssignment() {
			LValue lval;
			Destiny::Value left = ParseTernary(&lval);

			TokenType op = Peek().type;
			if (op == TokenType::Assign || op == TokenType::PlusAssign || op == TokenType::MinusAssign ||
				op == TokenType::MultiplyAssign || op == TokenType::DivideAssign || op == TokenType::ModuloAssign ||
				op == TokenType::BitAndAssign || op == TokenType::BitOrAssign || op == TokenType::BitXorAssign ||
				op == TokenType::ShiftLeftAssign || op == TokenType::ShiftRightAssign || op == TokenType::ConcatAssign) {
				Advance();
				Destiny::Value right = ParseAssignment();
				Destiny::Value result;

				switch (op) {
					case TokenType::Assign:
						result = right;
						break;
					case TokenType::ConcatAssign:
						result = Destiny::Value(left.ToString() + right.ToString());
						break;
					case TokenType::PlusAssign:
						if (left.IsString() || right.IsString()) {
							result = Destiny::Value(left.ToString() + right.ToString());
						} else if (left.IsFloat() || right.IsFloat()) {
							result = Destiny::Value(left.ToFloat() + right.ToFloat());
						} else {
							result = Destiny::Value(left.ToInt() + right.ToInt());
						}
						break;
					case TokenType::MinusAssign:
						result = (left.IsFloat() || right.IsFloat()) ? Destiny::Value(left.ToFloat() - right.ToFloat()) : Destiny::Value(left.ToInt() - right.ToInt());
						break;
					case TokenType::MultiplyAssign:
						result = (left.IsFloat() || right.IsFloat()) ? Destiny::Value(left.ToFloat() * right.ToFloat()) : Destiny::Value(left.ToInt() * right.ToInt());
						break;
					case TokenType::DivideAssign: {
						double r = right.ToFloat();
						result = Destiny::Value(r != 0.0 ? left.ToFloat() / r : 0.0);
						break;
					}
					case TokenType::ModuloAssign: {
						int64_t r = right.ToInt();
						result = Destiny::Value(r != 0 ? left.ToInt() % r : 0);
						break;
					}
					case TokenType::BitAndAssign:
						result = Destiny::Value(left.ToInt() & right.ToInt());
						break;
					case TokenType::BitOrAssign:
						result = Destiny::Value(left.ToInt() | right.ToInt());
						break;
					case TokenType::BitXorAssign:
						result = Destiny::Value(left.ToInt() ^ right.ToInt());
						break;
					case TokenType::ShiftLeftAssign:
						result = Destiny::Value(left.ToInt() << (right.ToInt() & 31));
						break;
					case TokenType::ShiftRightAssign:
						result = Destiny::Value(left.ToInt() >> (right.ToInt() & 31));
						break;
					default:
						break;
				}

				AssignLValue(lval, result);
				return result;
			}

			return left;
		}

		void AssignLValue(const LValue& lval, const Destiny::Value& val) {
			switch (lval.kind) {
				case LValue::Kind::Variable:
					_vars[lval.name] = val;
					break;
				case LValue::Kind::RmVariable:
					if (lval.index > 0) {
						Main_Data::game_variables->Set(lval.index, static_cast<int>(val.ToInt()));
						Game_Map::SetNeedRefreshForVarChange(lval.index);
						RuntimePatches::OnVariableChanged(lval.index);
					}
					break;
				case LValue::Kind::RmSwitch:
					if (lval.index > 0) {
						Main_Data::game_switches->Set(lval.index, val.ToBool());
						Game_Map::SetNeedRefreshForSwitchChange(lval.index);
					}
					break;
				case LValue::Kind::Dword:
					if (lval.index >= 0) {
						auto& d = _host.GetDwords();
						if (static_cast<size_t>(lval.index) >= d.size()) {
							d.resize(lval.index + 1, 0);
						}
						d[lval.index] = static_cast<int>(val.ToInt());
					}
					break;
				case LValue::Kind::Float:
					if (lval.index >= 0) {
						auto& f = _host.GetFloats();
						if (static_cast<size_t>(lval.index) >= f.size()) {
							f.resize(lval.index + 1, 0.0);
						}
						f[lval.index] = val.ToFloat();
					}
					break;
				case LValue::Kind::String:
					if (lval.index >= 0) {
						auto& s = _host.GetStrings();
						if (static_cast<size_t>(lval.index) >= s.size()) {
							s.resize(lval.index + 1);
						}
						s[lval.index] = val.ToString();
					}
					break;
				case LValue::Kind::AuroraPalette:
					if (auto* sheet = _host.GetOrCreateSheet(lval.handle)) {
						sheet->palette[lval.index & 0xFF] = static_cast<uint32_t>(val.ToInt());
					}
					break;
				case LValue::Kind::PictureProp:
					if (lval.handle > 0) {
						auto& pic = Main_Data::game_pictures->GetPicture(lval.handle);
						if (lval.name == "x") {
							pic.data.current_x = val.ToFloat();
							pic.data.finish_x = pic.data.current_x;
							pic.data.start_x = pic.data.current_x;
						} else if (lval.name == "y") {
							pic.data.current_y = val.ToFloat();
							pic.data.finish_y = pic.data.current_y;
							pic.data.start_y = pic.data.current_y;
						} else if (lval.name == "magnify" || lval.name == "zoom") {
							pic.data.current_magnify = val.ToFloat();
							pic.data.finish_magnify = pic.data.current_magnify;
							pic.data.maniac_current_magnify_height = pic.data.current_magnify;
							pic.data.maniac_finish_magnify_height = pic.data.current_magnify;
						} else if (lval.name == "transparency" || lval.name == "toptrans") {
							pic.data.current_top_trans = val.ToFloat();
							pic.data.finish_top_trans = pic.data.current_top_trans;
							pic.data.current_bot_trans = pic.data.current_top_trans;
							pic.data.finish_bot_trans = pic.data.current_top_trans;
						} else if (lval.name == "red") {
							pic.data.current_red = val.ToFloat();
							pic.data.finish_red = pic.data.current_red;
						} else if (lval.name == "green") {
							pic.data.current_green = val.ToFloat();
							pic.data.finish_green = pic.data.current_green;
						} else if (lval.name == "blue") {
							pic.data.current_blue = val.ToFloat();
							pic.data.finish_blue = pic.data.current_blue;
						} else if (lval.name == "saturation") {
							pic.data.current_sat = val.ToFloat();
							pic.data.finish_sat = pic.data.current_sat;
						} else if (lval.name == "angle" || lval.name == "rotation") {
							pic.data.current_rotation = val.ToFloat();
						}
					}
					break;
				default:
					break;
			}
		}

		Destiny::Value ParseTernary(LValue* out_lval = nullptr) {
			Destiny::Value cond = ParseLogicalOr(out_lval);
			if (Match(TokenType::Question)) {
				Destiny::Value true_val = EvaluateExpression();
				Match(TokenType::Colon);
				Destiny::Value false_val = EvaluateExpression();
				if (out_lval) {
					*out_lval = LValue();
				}
				return cond.ToBool() ? true_val : false_val;
			}
			return cond;
		}

		Destiny::Value ParseLogicalOr(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseLogicalAnd(out_lval);
			while (Match(TokenType::LogicalOr)) {
				Destiny::Value right = ParseLogicalAnd(nullptr);
				left = Destiny::Value(left.ToBool() || right.ToBool());
				if (out_lval) {
					*out_lval = LValue();
				}
			}
			return left;
		}

		Destiny::Value ParseLogicalAnd(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseBitOr(out_lval);
			while (Match(TokenType::LogicalAnd)) {
				Destiny::Value right = ParseBitOr(nullptr);
				left = Destiny::Value(left.ToBool() && right.ToBool());
				if (out_lval) {
					*out_lval = LValue();
				}
			}
			return left;
		}

		Destiny::Value ParseBitOr(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseBitXor(out_lval);
			while (Match(TokenType::BitOr)) {
				Destiny::Value right = ParseBitXor(nullptr);
				left = Destiny::Value(left.ToInt() | right.ToInt());
				if (out_lval) {
					*out_lval = LValue();
				}
			}
			return left;
		}

		Destiny::Value ParseBitXor(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseBitAnd(out_lval);
			while (Match(TokenType::BitXor)) {
				Destiny::Value right = ParseBitAnd(nullptr);
				left = Destiny::Value(left.ToInt() ^ right.ToInt());
				if (out_lval) {
					*out_lval = LValue();
				}
			}
			return left;
		}

		Destiny::Value ParseBitAnd(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseEquality(out_lval);
			while (Match(TokenType::BitAnd)) {
				Destiny::Value right = ParseEquality(nullptr);
				left = Destiny::Value(left.ToInt() & right.ToInt());
				if (out_lval) {
					*out_lval = LValue();
				}
			}
			return left;
		}

		Destiny::Value ParseEquality(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseRelational(out_lval);
			while (true) {
				if (Match(TokenType::Equal) || Match(TokenType::EqualType)) {
					Destiny::Value right = ParseRelational(nullptr);
					if (left.IsString() || right.IsString()) {
						left = Destiny::Value(left.ToString() == right.ToString());
					} else if (left.IsFloat() || right.IsFloat()) {
						left = Destiny::Value(left.ToFloat() == right.ToFloat());
					} else {
						left = Destiny::Value(left.ToInt() == right.ToInt());
					}
					if (out_lval) {
						*out_lval = LValue();
					}
				} else if (Match(TokenType::NotEqual) || Match(TokenType::NotEqualType)) {
					Destiny::Value right = ParseRelational(nullptr);
					if (left.IsString() || right.IsString()) {
						left = Destiny::Value(left.ToString() != right.ToString());
					} else if (left.IsFloat() || right.IsFloat()) {
						left = Destiny::Value(left.ToFloat() != right.ToFloat());
					} else {
						left = Destiny::Value(left.ToInt() != right.ToInt());
					}
					if (out_lval) {
						*out_lval = LValue();
					}
				} else {
					break;
				}
			}
			return left;
		}

		Destiny::Value ParseRelational(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseShift(out_lval);
			while (true) {
				if (Match(TokenType::Less)) {
					Destiny::Value right = ParseShift(nullptr);
					left = (left.IsFloat() || right.IsFloat()) ? Destiny::Value(left.ToFloat() < right.ToFloat()) : Destiny::Value(left.ToInt() < right.ToInt());
					if (out_lval) *out_lval = LValue();
				} else if (Match(TokenType::LessEqual)) {
					Destiny::Value right = ParseShift(nullptr);
					left = (left.IsFloat() || right.IsFloat()) ? Destiny::Value(left.ToFloat() <= right.ToFloat()) : Destiny::Value(left.ToInt() <= right.ToInt());
					if (out_lval) *out_lval = LValue();
				} else if (Match(TokenType::Greater)) {
					Destiny::Value right = ParseShift(nullptr);
					left = (left.IsFloat() || right.IsFloat()) ? Destiny::Value(left.ToFloat() > right.ToFloat()) : Destiny::Value(left.ToInt() > right.ToInt());
					if (out_lval) *out_lval = LValue();
				} else if (Match(TokenType::GreaterEqual)) {
					Destiny::Value right = ParseShift(nullptr);
					left = (left.IsFloat() || right.IsFloat()) ? Destiny::Value(left.ToFloat() >= right.ToFloat()) : Destiny::Value(left.ToInt() >= right.ToInt());
					if (out_lval) *out_lval = LValue();
				} else {
					break;
				}
			}
			return left;
		}

		Destiny::Value ParseShift(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseConcat(out_lval);
			while (true) {
				if (Match(TokenType::ShiftLeft)) {
					Destiny::Value right = ParseConcat(nullptr);
					left = Destiny::Value(left.ToInt() << (right.ToInt() & 31));
					if (out_lval) *out_lval = LValue();
				} else if (Match(TokenType::ShiftRight)) {
					Destiny::Value right = ParseConcat(nullptr);
					left = Destiny::Value(left.ToInt() >> (right.ToInt() & 31));
					if (out_lval) *out_lval = LValue();
				} else if (Match(TokenType::ShiftRightLogical)) {
					Destiny::Value right = ParseConcat(nullptr);
					uint32_t u = static_cast<uint32_t>(left.ToInt());
					left = Destiny::Value(static_cast<int64_t>(u >> (right.ToInt() & 31)));
					if (out_lval) *out_lval = LValue();
				} else {
					break;
				}
			}
			return left;
		}

		Destiny::Value ParseConcat(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseAdditive(out_lval);
			while (Match(TokenType::Concat)) {
				Destiny::Value right = ParseAdditive(nullptr);
				left = Destiny::Value(left.ToString() + right.ToString());
				if (out_lval) {
					*out_lval = LValue();
				}
			}
			return left;
		}

		Destiny::Value ParseAdditive(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseMultiplicative(out_lval);
			while (true) {
				if (Match(TokenType::Plus)) {
					Destiny::Value right = ParseMultiplicative(nullptr);
					if (left.IsString() || right.IsString()) {
						left = Destiny::Value(left.ToString() + right.ToString());
					} else if (left.IsFloat() || right.IsFloat()) {
						left = Destiny::Value(left.ToFloat() + right.ToFloat());
					} else {
						left = Destiny::Value(left.ToInt() + right.ToInt());
					}
					if (out_lval) *out_lval = LValue();
				} else if (Match(TokenType::Minus)) {
					Destiny::Value right = ParseMultiplicative(nullptr);
					if (left.IsFloat() || right.IsFloat()) {
						left = Destiny::Value(left.ToFloat() - right.ToFloat());
					} else {
						left = Destiny::Value(left.ToInt() - right.ToInt());
					}
					if (out_lval) *out_lval = LValue();
				} else {
					break;
				}
			}
			return left;
		}

		Destiny::Value ParseMultiplicative(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseUnary(out_lval);
			while (true) {
				if (Match(TokenType::Multiply)) {
					Destiny::Value right = ParseUnary(nullptr);
					left = (left.IsFloat() || right.IsFloat()) ? Destiny::Value(left.ToFloat() * right.ToFloat()) : Destiny::Value(left.ToInt() * right.ToInt());
					if (out_lval) *out_lval = LValue();
				} else if (Match(TokenType::Divide)) {
					Destiny::Value right = ParseUnary(nullptr);
					double r = right.ToFloat();
					left = Destiny::Value(r != 0.0 ? left.ToFloat() / r : 0.0);
					if (out_lval) *out_lval = LValue();
				} else if (Match(TokenType::Modulo)) {
					Destiny::Value right = ParseUnary(nullptr);
					int64_t r = right.ToInt();
					left = Destiny::Value(r != 0 ? left.ToInt() % r : 0);
					if (out_lval) *out_lval = LValue();
				} else {
					break;
				}
			}
			return left;
		}

		Destiny::Value ParseUnary(LValue* out_lval = nullptr) {
			if (Match(TokenType::LogicalNot)) {
				Destiny::Value v = ParseUnary(nullptr);
				if (out_lval) *out_lval = LValue();
				return Destiny::Value(!v.ToBool());
			}
			if (Match(TokenType::BitNot)) {
				Destiny::Value v = ParseUnary(nullptr);
				if (out_lval) *out_lval = LValue();
				return Destiny::Value(~v.ToInt());
			}
			if (Match(TokenType::Minus)) {
				Destiny::Value v = ParseUnary(nullptr);
				if (out_lval) *out_lval = LValue();
				return v.IsFloat() ? Destiny::Value(-v.ToFloat()) : Destiny::Value(-v.ToInt());
			}
			if (Match(TokenType::Plus)) {
				return ParseUnary(out_lval);
			}
			if (Match(TokenType::Increment)) {
				LValue target;
				Destiny::Value v = ParsePostfix(&target);
				Destiny::Value res = v.IsFloat() ? Destiny::Value(v.ToFloat() + 1.0) : Destiny::Value(v.ToInt() + 1);
				AssignLValue(target, res);
				if (out_lval) *out_lval = target;
				return res;
			}
			if (Match(TokenType::Decrement)) {
				LValue target;
				Destiny::Value v = ParsePostfix(&target);
				Destiny::Value res = v.IsFloat() ? Destiny::Value(v.ToFloat() - 1.0) : Destiny::Value(v.ToInt() - 1);
				AssignLValue(target, res);
				if (out_lval) *out_lval = target;
				return res;
			}

			return ParsePostfix(out_lval);
		}

		Destiny::Value ParsePostfix(LValue* out_lval = nullptr) {
			LValue current_lval;
			Destiny::Value expr = ParsePrimary(&current_lval);

			while (true) {
				if (Match(TokenType::Increment)) {
					Destiny::Value old_val = expr;
					Destiny::Value next_val = expr.IsFloat() ? Destiny::Value(expr.ToFloat() + 1.0) : Destiny::Value(expr.ToInt() + 1);
					AssignLValue(current_lval, next_val);
					expr = old_val;
					current_lval = LValue();
				} else if (Match(TokenType::Decrement)) {
					Destiny::Value old_val = expr;
					Destiny::Value next_val = expr.IsFloat() ? Destiny::Value(expr.ToFloat() - 1.0) : Destiny::Value(expr.ToInt() - 1);
					AssignLValue(current_lval, next_val);
					expr = old_val;
					current_lval = LValue();
				} else if (Match(TokenType::OpenBracket)) {
					Destiny::Value idx_val = EvaluateExpression();
					Match(TokenType::CloseBracket);
					int idx = static_cast<int>(idx_val.ToInt());

					std::string arr_name = current_lval.name;
					current_lval = LValue();

					if (arr_name == "v") {
						current_lval.kind = LValue::Kind::RmVariable;
						current_lval.index = idx;
						expr = Destiny::Value(idx > 0 ? Main_Data::game_variables->Get(idx) : 0);
					} else if (arr_name == "s") {
						current_lval.kind = LValue::Kind::RmSwitch;
						current_lval.index = idx;
						expr = Destiny::Value(idx > 0 ? Main_Data::game_switches->Get(idx) : false);
					} else if (arr_name == "d") {
						current_lval.kind = LValue::Kind::Dword;
						current_lval.index = idx;
						const auto& d = _host.GetDwords();
						expr = (idx >= 0 && static_cast<size_t>(idx) < d.size()) ? Destiny::Value(d[idx]) : Destiny::Value(0);
					} else if (arr_name == "f") {
						current_lval.kind = LValue::Kind::Float;
						current_lval.index = idx;
						const auto& f = _host.GetFloats();
						expr = (idx >= 0 && static_cast<size_t>(idx) < f.size()) ? Destiny::Value(f[idx]) : Destiny::Value(0.0);
					} else if (arr_name == "a") {
						current_lval.kind = LValue::Kind::String;
						current_lval.index = idx;
						const auto& s = _host.GetStrings();
						expr = (idx >= 0 && static_cast<size_t>(idx) < s.size()) ? Destiny::Value(s[idx]) : Destiny::Value("");
					} else if (arr_name == "mapevent") {
						const auto& events = Game_Map::GetEvents();
						int actual_id = 0;
						if (idx >= 0 && static_cast<size_t>(idx) < events.size()) {
							actual_id = events[idx].GetId();
						}
						current_lval.name = "event_" + std::to_string(actual_id);
						expr = Destiny::Value(actual_id);
					} else if (arr_name == "event") {
						current_lval.name = "event_" + std::to_string(idx);
						expr = Destiny::Value(idx);
					} else if (arr_name == "picture") {
						current_lval.name = "picture_" + std::to_string(idx);
						expr = Destiny::Value(idx);
					} else if (EndsWith(arr_name, ".palette")) {
						int handle = ResolveAuroraHandle(arr_name);
						auto* sheet = _host.GetOrCreateSheet(handle);
						int p_idx = idx & 0xFF;
						current_lval.kind = LValue::Kind::AuroraPalette;
						current_lval.handle = handle;
						current_lval.index = p_idx;
						expr = sheet ? Destiny::Value(static_cast<int64_t>(sheet->palette[p_idx])) : Destiny::Value(0);
					} else {
						expr = Destiny::Value();
					}
				} else if (Match(TokenType::Dot)) {
					std::string member = Advance().text;

					if (Match(TokenType::OpenParen)) {
						std::vector<Destiny::Value> args;
						if (Peek().type != TokenType::CloseParen) {
							do {
								args.push_back(EvaluateExpression());
							} while (Match(TokenType::Comma));
						}
						Match(TokenType::CloseParen);
						expr = CallMethod(current_lval.name, member, args);
						current_lval.kind = LValue::Kind::None;
						current_lval.name = current_lval.name + "." + member;
					} else {
						LValue prop_lval;
						expr = GetProperty(current_lval.name, member, &prop_lval);
						std::string next_name = current_lval.name + "." + member;
						current_lval = prop_lval;
						current_lval.name = prop_lval.kind == LValue::Kind::PictureProp ? prop_lval.name : next_name;
					}
				} else {
					break;
				}
			}

			if (out_lval) {
				*out_lval = current_lval;
			}
			return expr;
		}

		Destiny::Value ParsePrimary(LValue* out_lval) {
			if (Match(TokenType::KwTrue)) return Destiny::Value(true);
			if (Match(TokenType::KwFalse)) return Destiny::Value(false);
			if (Match(TokenType::KwNull)) return Destiny::Value();

			if (Peek().type == TokenType::Number) {
				return Advance().val;
			}

			if (Peek().type == TokenType::String) {
				return Advance().val;
			}

			if (Peek().type == TokenType::Identifier) {
				std::string name = Advance().text;

				if (out_lval) {
					out_lval->kind = LValue::Kind::Variable;
					out_lval->name = name;
				}

				if (name == "true") return Destiny::Value(true);
				if (name == "false") return Destiny::Value(false);
				if (name == "hero") {
					if (out_lval) {
						out_lval->name = "event_10001";
					}
					return Destiny::Value(10001);
				}
				if (name == "this") {
					int id = ResolveThisEventId();
					if (out_lval) {
						out_lval->name = "event_" + std::to_string(id);
					}
					return Destiny::Value(id);
				}

				if (name == "deg") return Destiny::Value(1);
				if (name == "rad") return Destiny::Value(2);
				if (name == "grad") return Destiny::Value(3);
				if (name == "rpg") return Destiny::Value(4);

				// Virtual Keys (ASCII matching)
				if (name.size() == 4 && name.rfind("vk_", 0) == 0 && std::isdigit(static_cast<unsigned char>(name[3]))) {
					return Destiny::Value(static_cast<int64_t>(name[3]));
				}
				if (name.size() == 4 && name.rfind("vk_", 0) == 0 && std::isalpha(static_cast<unsigned char>(name[3]))) {
					return Destiny::Value(static_cast<int64_t>(std::toupper(static_cast<unsigned char>(name[3]))));
				}
				if (name == "vk_lbutton") return Destiny::Value(1);
				if (name == "vk_rbutton") return Destiny::Value(2);
				if (name == "vk_mbutton") return Destiny::Value(4);
				if (name == "vk_back") return Destiny::Value(8);
				if (name == "vk_tab") return Destiny::Value(9);
				if (name == "vk_return") return Destiny::Value(13);
				if (name == "vk_shift") return Destiny::Value(16);
				if (name == "vk_control") return Destiny::Value(17);
				if (name == "vk_menu") return Destiny::Value(18);
				if (name == "vk_escape") return Destiny::Value(27);
				if (name == "vk_space") return Destiny::Value(32);
				if (name == "vk_left") return Destiny::Value(37);
				if (name == "vk_up") return Destiny::Value(38);
				if (name == "vk_right") return Destiny::Value(39);
				if (name == "vk_down") return Destiny::Value(40);

				auto it = _vars.find(name);
				if (it != _vars.end()) {
					return it->second;
				}

				return Destiny::Value();
			}

			if (Match(TokenType::OpenParen)) {
				Destiny::Value v = EvaluateExpression();
				Match(TokenType::CloseParen);
				return v;
			}

			Advance();
			return Destiny::Value();
		}

		Destiny::Value GetProperty(const std::string& obj, const std::string& member, LValue* out_prop_lval = nullptr) {
			if (obj == "destiny") {
				if (member == "versionmajor") return Destiny::Value(_host.GetDllVersion().ver_major);
				if (member == "versionminor") return Destiny::Value(_host.GetDllVersion().ver_minor);
			}
			if (obj == "d") {
				if (member == "count" || member == "length") return Destiny::Value(static_cast<int64_t>(_host.GetDwords().size()));
			}
			if (obj == "f") {
				if (member == "count" || member == "length") return Destiny::Value(static_cast<int64_t>(_host.GetFloats().size()));
			}
			if (obj == "a") {
				if (member == "count" || member == "length") return Destiny::Value(static_cast<int64_t>(_host.GetStrings().size()));
			}
			if (obj == "mapevent") {
				if (member == "count") {
					const auto& events = Game_Map::GetEvents();
					return Destiny::Value(static_cast<int64_t>(events.size()));
				}
			}
			if (obj == "mouse") {
				Point pos = Input::GetMousePosition();
				if (member == "x") return Destiny::Value(pos.x);
				if (member == "y") return Destiny::Value(pos.y);
				if (member == "left") return Destiny::Value(Input::IsRawKeyPressed(Input::Keys::MOUSE_LEFT));
				if (member == "right") return Destiny::Value(Input::IsRawKeyPressed(Input::Keys::MOUSE_RIGHT));
				if (member == "middle") return Destiny::Value(Input::IsRawKeyPressed(Input::Keys::MOUSE_MIDDLE));
			}

			if (obj.rfind("event_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 6);
				if (id == 0) {
					id = ResolveThisEventId();
				}

				if (member == "id") {
					return Destiny::Value(id);
				}
				if (member == "aurorasheet") {
					return Destiny::Value(10000 + id);
				}

				Game_Character* ch = ResolveCharacterFromHandle(10000 + id);
				if (ch) {
					if (member == "charframe") return Destiny::Value(ch->GetSpriteIndex());
					if (member == "x") return Destiny::Value(ch->GetX());
					if (member == "y") return Destiny::Value(ch->GetY());
					if (member == "screenx") return Destiny::Value(ch->GetScreenX());
					if (member == "screeny") return Destiny::Value(ch->GetScreenY());
					if (member == "direction") return Destiny::Value(ch->GetDirection());
					if (member == "facing") return Destiny::Value(ch->GetFacing());
					if (member == "speed" || member == "movespeed") return Destiny::Value(ch->GetMoveSpeed());
					if (member == "transparency") return Destiny::Value(ch->GetTransparency());
				}
			}

			if (obj.rfind("picture_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 8);
				if (member == "aurorasheet") {
					return Destiny::Value(id);
				}

				if (id > 0) {
					if (out_prop_lval) {
						out_prop_lval->kind = LValue::Kind::PictureProp;
						out_prop_lval->handle = id;
						out_prop_lval->name = member;
					}
					if (auto* pic = Main_Data::game_pictures->GetPicturePtr(id)) {
						if (member == "x") return Destiny::Value(pic->data.current_x);
						if (member == "y") return Destiny::Value(pic->data.current_y);
						if (member == "magnify" || member == "zoom") return Destiny::Value(pic->data.current_magnify);
						if (member == "transparency" || member == "toptrans") return Destiny::Value(pic->data.current_top_trans);
						if (member == "red") return Destiny::Value(pic->data.current_red);
						if (member == "green") return Destiny::Value(pic->data.current_green);
						if (member == "blue") return Destiny::Value(pic->data.current_blue);
						if (member == "saturation") return Destiny::Value(pic->data.current_sat);
						if (member == "angle" || member == "rotation") return Destiny::Value(pic->data.current_rotation);
						if (member == "exists" || member == "visible") return Destiny::Value(pic->Exists());
					}
				}
			}

			if (EndsWith(obj, ".aurorasheet")) {
				int handle = ResolveAuroraHandle(obj);
				if (member == "handle") {
					return Destiny::Value(handle);
				}
				if (auto* sheet = _host.GetOrCreateSheet(handle)) {
					if (member == "width") return Destiny::Value(sheet->width);
					if (member == "height") return Destiny::Value(sheet->height);
					if (member == "transparent") return Destiny::Value(sheet->transparent);
				}
			}

			if (obj == "math" && member == "pi") {
				return Destiny::Value(3.14159265358979323846);
			}

			return Destiny::Value();
		}

		Destiny::Value CallMethod(const std::string& obj, const std::string& method, const std::vector<Destiny::Value>& args) {
			if (obj == "debug" && method == "write") {
				std::string msg;
				for (size_t i = 0; i < args.size(); ++i) {
					if (i > 0) {
						msg += " ";
					}
					msg += args[i].ToString();
				}
				Output::Debug("[Destiny Debug]: {}", msg);
				return Destiny::Value();
			}

			// Containers ReAlloc / Resize / Count
			if (obj == "d") {
				if (method == "count" || method == "length") return Destiny::Value(static_cast<int64_t>(_host.GetDwords().size()));
				if ((method == "realloc" || method == "resize") && !args.empty()) {
					int64_t sz = std::max<int64_t>(0, args[0].ToInt());
					_host.GetDwords().resize(static_cast<size_t>(sz), 0);
					return Destiny::Value();
				}
			}
			if (obj == "f") {
				if (method == "count" || method == "length") return Destiny::Value(static_cast<int64_t>(_host.GetFloats().size()));
				if ((method == "realloc" || method == "resize") && !args.empty()) {
					int64_t sz = std::max<int64_t>(0, args[0].ToInt());
					_host.GetFloats().resize(static_cast<size_t>(sz), 0.0);
					return Destiny::Value();
				}
			}
			if (obj == "a") {
				if (method == "count" || method == "length") return Destiny::Value(static_cast<int64_t>(_host.GetStrings().size()));
				if ((method == "realloc" || method == "resize") && !args.empty()) {
					int64_t sz = std::max<int64_t>(0, args[0].ToInt());
					_host.GetStrings().resize(static_cast<size_t>(sz));
					return Destiny::Value();
				}
			}

			// String helpers
			if (obj == "string") {
				if (method == "length" && !args.empty()) {
					return Destiny::Value(static_cast<int64_t>(args[0].ToString().size()));
				}
				if (method == "ord" && args.size() >= 2) {
					std::string str = args[0].ToString();
					size_t idx = static_cast<size_t>(args[1].ToInt());
					if (idx < str.size()) {
						return Destiny::Value(static_cast<int64_t>(static_cast<unsigned char>(str[idx])));
					}
					return Destiny::Value(0);
				}
				if ((method == "substr" || method == "sub") && args.size() >= 3) {
					std::string str = args[0].ToString();
					size_t start = static_cast<size_t>(args[1].ToInt());
					size_t len = static_cast<size_t>(args[2].ToInt());
					if (start < str.size()) {
						return Destiny::Value(str.substr(start, len));
					}
					return Destiny::Value("");
				}
				if (method == "lower" && !args.empty()) return Destiny::Value(Utils::LowerCase(args[0].ToString()));
				if (method == "upper" && !args.empty()) return Destiny::Value(Utils::UpperCase(args[0].ToString()));
			}

			// Convert helpers
			if (obj == "convert") {
				if ((method == "dword" || method == "int") && !args.empty()) return Destiny::Value(args[0].ToInt());
				if (method == "float" && !args.empty()) return Destiny::Value(args[0].ToFloat());
				if (method == "string" && !args.empty()) return Destiny::Value(args[0].ToString());
			}

			// Keyboard input helpers
			if (obj == "keyboard") {
				if ((method == "ispressed" || method == "keydown" || method == "getasynckeystate") && !args.empty()) {
					int vk = static_cast<int>(args[0].ToInt());
					if (vk == 1) return Destiny::Value(Input::IsRawKeyPressed(Input::Keys::MOUSE_LEFT));
					if (vk == 2) return Destiny::Value(Input::IsRawKeyPressed(Input::Keys::MOUSE_RIGHT));
					if (vk == 4) return Destiny::Value(Input::IsRawKeyPressed(Input::Keys::MOUSE_MIDDLE));
					auto key = RuntimePatches::VirtualKeys::VirtualKeyToInputKey(vk);
					return Destiny::Value(key != Input::Keys::NONE && Input::IsRawKeyPressed(key));
				}
			}

			// Directory helpers with stateful FindFirst / FindNext / FindClose
			if (obj == "directory") {
				if (method == "findfirst" && !args.empty()) {
					std::string norm = FileFinder::MakeCanonical(Utils::ReplaceAll(args[0].ToString(), "\\", "/"), 1);
					auto [dir, pattern] = FileFinder::GetPathAndFilename(norm);
					std::string pattern_key = lcf::ReaderUtil::Normalize(pattern);

					std::vector<std::string> matches;
					if (auto* entries = FileFinder::Game().ListDirectory(dir)) {
						for (const auto& entry : *entries) {
							if (entry.second.type != DirectoryTree::FileType::Regular) {
								continue;
							}
							if (pattern_key.empty() || pattern_key == "*.*" || pattern_key == "*"
								|| WildcardMatch(pattern_key, entry.first)) {
								matches.push_back(FileFinder::MakePath(dir, entry.second.name));
							}
						}
					}

					int handle = s_next_search_handle++;
					s_active_searches[handle] = DirectorySearchState{ std::move(matches), 0 };
					s_last_search_handle = handle;

					const auto& found = s_active_searches[handle].matches;
					return Destiny::Value(!found.empty() ? found[0] : "");
				}
				if (method == "findnext") {
					int handle = args.empty() ? s_last_search_handle : static_cast<int>(args[0].ToInt());
					auto it = s_active_searches.find(handle);
					if (it == s_active_searches.end() && handle == 0) {
						it = s_active_searches.find(s_last_search_handle);
					}
					if (it != s_active_searches.end()) {
						auto& state = it->second;
						if (state.current_index + 1 < state.matches.size()) {
							return Destiny::Value(state.matches[++state.current_index]);
						}
					}
					return Destiny::Value("");
				}
				if (method == "findclose") {
					int handle = args.empty() ? s_last_search_handle : static_cast<int>(args[0].ToInt());
					s_active_searches.erase(handle);
					return Destiny::Value();
				}
				if (method == "findcloseall") {
					s_active_searches.clear();
					s_last_search_handle = 0;
					return Destiny::Value();
				}
			}

			// Picture object methods
			if (obj.rfind("picture_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 8);
				if (method == "erase" && id > 0) {
					_host.InvalidateSheet(id);
					Main_Data::game_pictures->Erase(id);
					return Destiny::Value();
				}
			}

			// Command helpers
			if (obj == "command") {
				if (method == "showpicture" && args.size() >= 7) {
					int id = static_cast<int>(args[0].ToInt());
					Game_Pictures::ShowParams params = {};
					params.name = args[1].ToString();
					params.position_x = static_cast<int>(args[2].ToInt());
					params.position_y = static_cast<int>(args[3].ToInt());
					params.fixed_to_map = args[4].ToBool();
					params.magnify_width = static_cast<int>(args[5].ToInt());
					params.magnify_height = params.magnify_width;
					params.top_trans = static_cast<int>(args[6].ToInt());
					params.bottom_trans = params.top_trans;
					params.red = 100;
					params.green = 100;
					params.blue = 100;
					params.saturation = 100;
					params.use_transparent_color = true;

					if (id > 0) {
						_host.InvalidateSheet(id);
						Main_Data::game_pictures->Show(id, params);
					}
					return Destiny::Value();
				}
				if (method == "erasepicture" && !args.empty()) {
					int id = static_cast<int>(args[0].ToInt());
					if (id > 0) {
						_host.InvalidateSheet(id);
						Main_Data::game_pictures->Erase(id);
					}
					return Destiny::Value();
				}
			}

			// AuroraSheet drawing commands and runtime bitmap operations
			if (EndsWith(obj, ".aurorasheet")) {
				int dst_handle = ResolveAuroraHandle(obj);
				if (dst_handle <= 0) {
					return Destiny::Value();
				}

				if (method == "create" && args.size() >= 2) {
					auto* sheet = _host.GetOrCreateSheet(dst_handle);
					if (!sheet) {
						return Destiny::Value();
					}
					int w = static_cast<int>(args[0].ToInt());
					int h = static_cast<int>(args[1].ToInt());
					bool use_transp = args.size() >= 3 ? args[2].ToBool() : true;
					sheet->Create(w, h, !_host.HasTrueColor(), use_transp);
					_host.ApplySheetToTarget(dst_handle);
					return Destiny::Value();
				}

				auto* dst_sheet = _host.GetOrCreateSheet(dst_handle);
				if (!dst_sheet) {
					return Destiny::Value();
				}

				if (method == "flushpalette") {
					dst_sheet->FlushPalette(dst_handle);
					_host.ApplySheetToTarget(dst_handle);
					return Destiny::Value();
				}

				if (method == "fillrect" && args.size() >= 4) {
					int x1 = static_cast<int>(args[0].ToInt());
					int y1 = static_cast<int>(args[1].ToInt());
					int x2 = static_cast<int>(args[2].ToInt());
					int y2 = static_cast<int>(args[3].ToInt());
					uint32_t color = args.size() >= 5 ? static_cast<uint32_t>(args[4].ToInt()) : 0;
					dst_sheet->FillRect(x1, y1, x2, y2, color, dst_handle);
					_host.ApplySheetToTarget(dst_handle);
					return Destiny::Value();
				}

				if (method == "bltrect" && args.size() >= 7) {
					int dx = static_cast<int>(args[0].ToInt());
					int dy = static_cast<int>(args[1].ToInt());
					int src_handle = static_cast<int>(args[2].ToInt());
					int sx1 = static_cast<int>(args[3].ToInt());
					int sy1 = static_cast<int>(args[4].ToInt());
					int sx2 = static_cast<int>(args[5].ToInt());
					int sy2 = static_cast<int>(args[6].ToInt());
					int trans_color = args.size() >= 8 ? static_cast<int>(args[7].ToInt()) : 0;

					if (auto* src_sheet = _host.GetOrCreateSheet(src_handle)) {
						dst_sheet->BltRect(dx, dy, *src_sheet, sx1, sy1, sx2, sy2, trans_color, dst_handle);
						_host.ApplySheetToTarget(dst_handle);
					} else {
						Output::Debug("[Destiny] BltRect: Failed to get source sheet {}", src_handle);
					}
					return Destiny::Value();
				}

				if (method == "copypalette" && !args.empty()) {
					int src_handle = static_cast<int>(args[0].ToInt());
					if (auto* src_sheet = _host.GetOrCreateSheet(src_handle)) {
						dst_sheet->CopyPalette(*src_sheet, dst_handle);
						_host.ApplySheetToTarget(dst_handle);
					}
					return Destiny::Value();
				}

				if (method == "setpixel" && args.size() >= 3) {
					int x = static_cast<int>(args[0].ToInt());
					int y = static_cast<int>(args[1].ToInt());
					uint32_t color = static_cast<uint32_t>(args[2].ToInt());
					dst_sheet->SetPixel(x, y, color, dst_handle);
					_host.ApplySheetToTarget(dst_handle);
					return Destiny::Value();
				}

				if (method == "getpixel" && args.size() >= 2) {
					int x = static_cast<int>(args[0].ToInt());
					int y = static_cast<int>(args[1].ToInt());
					return Destiny::Value(static_cast<int64_t>(dst_sheet->GetPixel(x, y)));
				}
			}

			// Game helpers
			if (obj == "game") {
				if (method == "quit") {
					if (Scene::Find(Scene::GameBrowser)) {
						Scene::PopUntil(Scene::GameBrowser);
					} else {
						Player::exit_flag = true;
					}
					return Destiny::Value();
				}
				if (method == "save" && !args.empty()) {
					int slot = static_cast<int>(args[0].ToInt());
					if (slot > 0) {
						Scene_Save::Save(FileFinder::Save(), slot);
					}
					return Destiny::Value();
				}
				if (method == "load" && !args.empty()) {
					int slot = static_cast<int>(args[0].ToInt());
					if (slot > 0) {
						auto savefs = FileFinder::Save();
						std::string filename = Scene_Save::GetSaveFilename(savefs, slot);
						if (savefs.Exists(filename)) {
							Player::LoadSavegame(filename, slot);
						}
					}
					return Destiny::Value();
				}
			}

			// Math helpers
			if (obj == "math") {
				auto to_radians = [](double angle, int fmt) -> double {
					switch (fmt) {
						case 1: return angle * (3.14159265358979323846 / 180.0); // DEG
						case 2: return angle;                                     // RAD
						case 3: return angle * (3.14159265358979323846 / 200.0); // GRAD
						case 4: return angle * (3.14159265358979323846 / 128.0); // RPG
						default: return angle * (3.14159265358979323846 / 180.0);
					}
				};

				int fmt = args.size() > 1 ? static_cast<int>(args[1].ToInt()) : 1;

				if (method == "sin" && !args.empty()) return Destiny::Value(std::sin(to_radians(args[0].ToFloat(), fmt)));
				if (method == "cos" && !args.empty()) return Destiny::Value(std::cos(to_radians(args[0].ToFloat(), fmt)));
				if (method == "tan" && !args.empty()) return Destiny::Value(std::tan(to_radians(args[0].ToFloat(), fmt)));
				if (method == "sqrt" && !args.empty()) return Destiny::Value(std::sqrt(std::max(0.0, args[0].ToFloat())));
				if (method == "abs" && !args.empty()) return args[0].IsFloat() ? Destiny::Value(std::fabs(args[0].ToFloat())) : Destiny::Value(std::abs(args[0].ToInt()));
				if (method == "floor" && !args.empty()) return Destiny::Value(std::floor(args[0].ToFloat()));
				if (method == "ceil" && !args.empty()) return Destiny::Value(std::ceil(args[0].ToFloat()));
				if (method == "round" && !args.empty()) return Destiny::Value(std::round(args[0].ToFloat()));
				if (method == "min" && args.size() >= 2) {
					return (args[0].IsFloat() || args[1].IsFloat()) ? Destiny::Value(std::min(args[0].ToFloat(), args[1].ToFloat())) : Destiny::Value(std::min(args[0].ToInt(), args[1].ToInt()));
				}
				if (method == "max" && args.size() >= 2) {
					return (args[0].IsFloat() || args[1].IsFloat()) ? Destiny::Value(std::max(args[0].ToFloat(), args[1].ToFloat())) : Destiny::Value(std::max(args[0].ToInt(), args[1].ToInt()));
				}
				if (method == "pow" && args.size() >= 2) return Destiny::Value(std::pow(args[0].ToFloat(), args[1].ToFloat()));
				if ((method == "rnd" || method == "random") && !args.empty()) {
					if (args.size() == 1) {
						int32_t max_val = static_cast<int32_t>(args[0].ToInt());
						return Destiny::Value(max_val > 0 ? static_cast<int64_t>(Rand::GetRandomNumber(0, max_val - 1)) : 0);
					}
					int32_t min_val = static_cast<int32_t>(args[0].ToInt());
					int32_t max_val = static_cast<int32_t>(args[1].ToInt());
					if (max_val < min_val) {
						std::swap(min_val, max_val);
					}
					return Destiny::Value(static_cast<int64_t>(Rand::GetRandomNumber(min_val, max_val)));
				}
			}

			return Destiny::Value();
		}
	};
}

// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=
//				Game_Destiny Implementation
// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=

Game_Destiny::Game_Destiny() {
	_dllVersion = {};
	_gameVersion = {};
	_language = Destiny::Language::DEUTSCH;
	_extra = 0U;
	_trueColor = 0U;
	_decimalComma = false;
	_rm2k3 = false;
	_protect = false;
}

Game_Destiny::~Game_Destiny() {
	Terminate();
}

void Game_Destiny::Load() {
	if (!FileFinder::Game().Exists(DESTINY_DLL)) {
		return;
	}

	uint32_t dll_version = 0x20000;
	uint32_t language = Destiny::Language::ENGLISH;
	uint32_t game_version = Player::IsRPG2k3() ? 0x20030109 : 0x20000107;
	uint32_t extra = 0x01;
	uint32_t dword_size = 50000;
	uint32_t float_size = 50000;
	uint32_t string_size = 50000;

#ifndef EMSCRIPTEN
	Filesystem_Stream::InputStream exe = FileFinder::Game().OpenFile(EXE_NAME);
	if (exe) {
		exe.seekg(0x00030689, std::ios_base::beg);
		if (exe.good()) {
			uint32_t read_string = 0, read_float = 0, read_dword = 0, read_extra = 0, read_game_ver = 0, read_lang = 0, read_dll_ver = 0;
			exe.read(reinterpret_cast<char*>(&read_string), sizeof(uint32_t));
			exe.seekg(1, std::ios_base::cur);
			exe.read(reinterpret_cast<char*>(&read_float), sizeof(uint32_t));
			exe.seekg(1, std::ios_base::cur);
			exe.read(reinterpret_cast<char*>(&read_dword), sizeof(uint32_t));
			exe.seekg(1, std::ios_base::cur);
			exe.read(reinterpret_cast<char*>(&read_extra), sizeof(uint32_t));
			exe.seekg(1, std::ios_base::cur);
			exe.read(reinterpret_cast<char*>(&read_game_ver), sizeof(uint32_t));
			exe.seekg(1, std::ios_base::cur);
			exe.read(reinterpret_cast<char*>(&read_lang), sizeof(uint32_t));
			exe.seekg(1, std::ios_base::cur);
			exe.read(reinterpret_cast<char*>(&read_dll_ver), sizeof(uint32_t));

			uint32_t major = read_game_ver >> 16;
			if (exe.good() && (major == 0x2000 || major == 0x2003)) {
				string_size = read_string;
				float_size = read_float;
				dword_size = read_dword;
				extra = read_extra;
				game_version = read_game_ver;
				language = read_lang;
				dll_version = read_dll_ver;
			}
		}
	}
#endif

	Initialize(dll_version, language, game_version, extra, dword_size, float_size, string_size);
}

void Game_Destiny::Initialize(
	uint32_t dllVersion,
	uint32_t language,
	uint32_t gameVersion,
	uint32_t extra,
	uint32_t dwordSize,
	uint32_t floatSize,
	uint32_t stringSize
) {
	_dllVersion = Destiny::Version(dllVersion ? dllVersion : 0x20000);
	_gameVersion = Destiny::Version(gameVersion ? gameVersion : (Player::IsRPG2k3() ? 0x20030109 : 0x20000107));
	_language = (language <= 1)
		? static_cast<Destiny::Language>(language)
		: Destiny::Language::ENGLISH;
	_extra = extra;
	_decimalComma = (_language == Destiny::Language::DEUTSCH);

	EvaluateExtraFlags();
	CheckVersionInfo();

	dwordSize = std::clamp(dwordSize, 50000u, 10000000u);
	floatSize = std::clamp(floatSize, 50000u, 10000000u);
	stringSize = std::clamp(stringSize, 50000u, 10000000u);

	_dwords.assign(dwordSize, 0);
	_floats.assign(floatSize, 0.0);
	_strings.assign(stringSize, std::string());

	Output::Debug("[Destiny] Initialized");
	Output::Debug("[Destiny] Language: {}", _decimalComma ? "Deutsch" : "English");
	Output::Debug("[Destiny] DLL Version: {}", _dllVersion.toString());
	Output::Debug("[Destiny] Dwords: {}", dwordSize);
	Output::Debug("[Destiny] Floats: {}", floatSize);
	Output::Debug("[Destiny] Strings: {}", stringSize);
	Output::Debug("[Destiny] RPG Maker version: {}", _rm2k3 ? 2003 : 2000);
}

void Game_Destiny::Terminate() {
	_dwords.clear();
	_floats.clear();
	_strings.clear();
	_sheets.clear();
	_interpreter.Clear();
	s_active_searches.clear();
	s_last_search_handle = 0;
}

bool Game_Destiny::Main(SaveEventExecFrame& frame) {
	std::string script = _interpreter.MakeString(frame);
	if (!script.empty()) {
		Output::Debug("[Destiny] Running DestinyScript:\n{}", script);
		_interpreter.Execute(script, *this, frame.event_id);
	}
	return true;
}

Destiny::AuroraSheet* Game_Destiny::GetSheet(int handle) {
	auto it = _sheets.find(handle);
	return it != _sheets.end() ? &it->second : nullptr;
}

Destiny::AuroraSheet* Game_Destiny::GetOrCreateSheet(int handle) {
	if (auto* existing = GetSheet(handle)) {
		return existing;
	}

	if (handle <= 0) {
		return nullptr;
	}

	Destiny::AuroraSheet sheet;
	bool is_indexed = !HasTrueColor();

	if (handle >= 10000) {
		Game_Character* ch = ResolveCharacterFromHandle(handle);
		if (!ch || ch->GetSpriteName().empty()) {
			Output::Debug("[Destiny] GetOrCreateSheet({}): character missing or has no charset", handle);
			return nullptr;
		}
		bool loaded = false;
		if (is_indexed) {
			auto is = FileFinder::OpenImage("CharSet", ch->GetSpriteName());
			loaded = LoadIndexedImage(is, true, sheet);
			if (loaded) {
				sheet.FlushPalette(handle);
			}
		}
		if (!loaded) {
			BitmapRef src = Cache::Charset(ch->GetSpriteName());
			if (!src) {
				return nullptr;
			}
			sheet.InitFromBitmap(*src, is_indexed, true);
		}
	} else {
		auto* pic = Main_Data::game_pictures->GetPicturePtr(handle);
		if (pic) {
			bool transp = pic->data.use_transparent_color;
			bool loaded = false;
			if (is_indexed && !pic->data.name.empty() && pic->data.name != "<AuroraSheet>") {
				auto is = FileFinder::OpenImage("Picture", pic->data.name);
				loaded = LoadIndexedImage(is, transp, sheet);
				if (loaded) {
					sheet.FlushPalette(handle);
				}
			}
			if (!loaded) {
				BitmapRef src;
				if (pic->sprite && pic->sprite->GetBitmap()) {
					src = pic->sprite->GetBitmap();
				} else if (!pic->data.name.empty() && pic->data.name != "<AuroraSheet>") {
					src = Cache::Picture(pic->data.name, transp);
				}
				if (src) {
					sheet.InitFromBitmap(*src, is_indexed, transp);
				}
			}
		}
	}

	auto [it, inserted] = _sheets.emplace(handle, std::move(sheet));
	return &it->second;
}

void Game_Destiny::ApplySheetToTarget(int handle) {
	auto* sheet = GetSheet(handle);
	if (!sheet || !sheet->bitmap) {
		return;
	}

	if (handle >= 10000) {
		if (Game_Character* ch = ResolveCharacterFromHandle(handle)) {
			ch->SetAuroraBitmap(sheet->bitmap);
		}
	} else if (handle > 0) {
		Main_Data::game_pictures->GetPicture(handle).AttachAuroraSheet(sheet->bitmap);
	}
}

void Game_Destiny::InvalidateSheet(int handle) {
	_sheets.erase(handle);
}

void Game_Destiny::EvaluateExtraFlags() {
	_trueColor = (_extra & Destiny::DF_TRUECOLOR) << 9;
	_protect = (_extra & Destiny::DF_PROTECT) != 0;
}

void Game_Destiny::CheckVersionInfo() {
	uint32_t game_version_major = _gameVersion.ver_major;
	if (game_version_major != 0x2000 && game_version_major != 0x2003) {
		_gameVersion = Destiny::Version(Player::IsRPG2k3() ? 0x20030109 : 0x20000107);
	}
	_rm2k3 = (_gameVersion.ver_major == 0x2003);
}

// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=
//			MainFunctions::Interpreter
// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=

namespace Destiny::MainFunctions {
	std::string Interpreter::MakeString(SaveEventExecFrame& frame) {
		int32_t& current = frame.current_command;
		const std::vector<EventCommand>& cmd_list = frame.commands;
		auto it = cmd_list.begin() + current++;

		std::string first_line = ToString(it->string);
		std::string code;
		if (!first_line.empty() && first_line[0] == '$') {
			code = first_line.substr(1);
		} else {
			code = first_line;
		}
		++it;

		while (it != cmd_list.cend() && it->code == static_cast<int32_t>(EventCommand::Code::Comment_2)) {
			code += "\r\n";
			code += ToString(it->string);
			++current;
			++it;
		}

		return code;
	}

	void Interpreter::Execute(std::string_view script, Game_Destiny& host, int calling_event_id) {
		Lexer lexer(script);
		std::vector<Token> tokens = lexer.Tokenize();
		InterpreterContext context(tokens, host, _variables, calling_event_id);
		context.Run();
	}
}
