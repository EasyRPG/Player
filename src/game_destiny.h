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

#ifndef EP_GAME_DESTINY_H
#define EP_GAME_DESTINY_H

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <memory>
#include <sstream>
#include <array>
#include "bitmap.h"

#include "lcf/rpg/saveeventexecframe.h"

// Global constants
constexpr const char* DESTINY_DLL = "Destiny.dll";

class Game_Destiny;

namespace Destiny
{
	// Destiny flags
	constexpr const uint32_t DF_TRUECOLOR   = 0b0001; // Use AuroraSheets 32-bit
	constexpr const uint32_t DF_EVENTSYSTEM = 0b0010; // Event system enabled
	constexpr const uint32_t DF_HARMONY     = 0b0100; // Harmony audio interface
	constexpr const uint32_t DF_PROTECT     = 0b1000; // Unsafe functions blocked

	enum Language
	{
		DEUTSCH = 0,
		ENGLISH = 1,
	};

	struct Version
	{
		uint16_t ver_major = 0;
		uint16_t ver_minor = 0;

		Version() = default;
		Version(uint32_t version)
			: ver_major(static_cast<uint16_t>(version >> 16)),
			  ver_minor(static_cast<uint16_t>(version & 0xFFFF))
		{
		}

		std::string toString() const
		{
			std::stringstream ss;
			ss << ver_major << '.' << ver_minor;
			return ss.str();
		}

		bool operator==(const Version& other) const
		{
			return ver_major == other.ver_major && ver_minor == other.ver_minor;
		}

		bool operator!=(const Version& other) const
		{
			return !(*this == other);
		}
	};

	struct AuroraSheet {
		int width = 0;
		int height = 0;
		bool transparent = true;
		bool indexed = true;
		uint32_t version = 0;
		std::array<uint32_t, 256> palette = {};
		std::vector<uint8_t> indices;
		BitmapRef bitmap;
		BitmapRef CloneBitmapForUpdate() const;

		void Create(int w, int h, bool is_indexed, bool use_transparency);
		void InitFromBitmap(const Bitmap& src, bool is_indexed, bool use_transparency);
		void FlushPalette(int handle);
		void FillRect(int x1, int y1, int x2, int y2, uint32_t color, int handle);
		void BltRect(int dx, int dy, const AuroraSheet& src, int sx1, int sy1, int sx2, int sy2, int trans_color, int handle);
		void CopyPalette(const AuroraSheet& src, int handle);
		void SetPixel(int x, int y, uint32_t color, int handle);
		uint32_t GetPixel(int x, int y) const;
	};


	enum class ValueType
	{
		Nil,
		Bool,
		Int,
		Float,
		String
	};

	class Value
	{
	public:
		Value() : _type(ValueType::Nil) {}
		Value(bool b) : _type(ValueType::Bool), _intVal(b ? 1 : 0) {}
		Value(int i) : _type(ValueType::Int), _intVal(i) {}
		Value(int64_t i) : _type(ValueType::Int), _intVal(i) {}
		Value(double d) : _type(ValueType::Float), _floatVal(d) {}
		Value(std::string s) : _type(ValueType::String), _strVal(std::move(s)) {}
		Value(const char* s) : _type(ValueType::String), _strVal(s ? s : "") {}

		ValueType GetType() const { return _type; }
		bool IsNil() const { return _type == ValueType::Nil; }
		bool IsBool() const { return _type == ValueType::Bool; }
		bool IsInt() const { return _type == ValueType::Int; }
		bool IsFloat() const { return _type == ValueType::Float; }
		bool IsNumeric() const { return _type == ValueType::Int || _type == ValueType::Float; }
		bool IsString() const { return _type == ValueType::String; }

		bool ToBool() const;
		int64_t ToInt() const;
		double ToFloat() const;
		std::string ToString() const;

	private:
		ValueType _type = ValueType::Nil;
		int64_t _intVal = 0;
		double _floatVal = 0.0;
		std::string _strVal;
	};


	namespace MainFunctions {
		class Interpreter {
		public:
			Interpreter() = default;

			std::string MakeString(lcf::rpg::SaveEventExecFrame& frame);
			void Execute(std::string_view script, Game_Destiny& host, int calling_event_id);
			void Clear() { _variables.clear(); }

		private:
			std::unordered_map<std::string, Value> _variables;
		};
	}
};

class Game_Destiny
{
public:
	Game_Destiny();
	~Game_Destiny();

	void Load();
	void Initialize(
		uint32_t dllVersion,
		uint32_t language,
		uint32_t gameVersion,
		uint32_t extra,
		uint32_t dwordSize,
		uint32_t floatSize,
		uint32_t stringSize
	);
	void Terminate();

	bool Main(lcf::rpg::SaveEventExecFrame& frame);

	Destiny::MainFunctions::Interpreter& Interpreter()
	{
		return _interpreter;
	}

	std::vector<int>& GetDwords() { return _dwords; }
	std::vector<double>& GetFloats() { return _floats; }
	std::vector<std::string>& GetStrings() { return _strings; }

	const Destiny::Version& GetDllVersion() const { return _dllVersion; }
	const Destiny::Version& GetGameVersion() const { return _gameVersion; }
	bool IsRm2k3() const { return _rm2k3; }
	bool HasDecimalComma() const { return _decimalComma; }
	Destiny::AuroraSheet* GetSheet(int handle);
	Destiny::AuroraSheet* GetOrCreateSheet(int handle);
	void ApplySheetToTarget(int handle);
	void InvalidateSheet(int handle);

	bool HasTrueColor() const { return _trueColor != 0; }
	bool IsProtected() const { return _protect; }

private:
	Destiny::MainFunctions::Interpreter _interpreter;

	std::vector<int> _dwords;
	std::vector<double> _floats;
	std::vector<std::string> _strings;

	Destiny::Version _dllVersion;
	Destiny::Version _gameVersion;
	Destiny::Language _language = Destiny::Language::DEUTSCH;
	uint32_t _extra = 0;

	uint32_t _trueColor = 0;
	bool _decimalComma = false;
	bool _rm2k3 = false;
	bool _protect = false;

	std::unordered_map<int, Destiny::AuroraSheet> _sheets;
	void EvaluateExtraFlags();
	void CheckVersionInfo();
};

#endif // EP_GAME_DESTINY_H
