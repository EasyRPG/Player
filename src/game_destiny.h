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
#include <optional>
#include <unordered_set>
#include "bitmap.h"
#include "baseui.h"
#include "game_screen.h"

#include "lcf/rpg/saveeventexecframe.h"

// Global constants
constexpr const char* DESTINY_DLL = "Destiny.dll";

class Game_Destiny;

namespace Destiny
{
	// Destiny extra flags
	constexpr uint32_t DF_TRUECOLOR   = 0x0001; // Use AuroraSheets 32-bit target
	constexpr uint32_t DF_EVENTSYSTEM = 0x0002; // Event system enabled
	constexpr uint32_t DF_HARMONY     = 0x0004; // Harmony audio interface
	constexpr uint32_t DF_PROTECT     = 0x0008; // Unsafe functions blocked

	// Reserved special event handles
	constexpr int HERO_HANDLE     = 10001;
	constexpr int BOAT_HANDLE     = 10002;
	constexpr int SHIP_HANDLE     = 10003;
	constexpr int AIRSHIP_HANDLE  = 10004;
	constexpr int THIS_HANDLE     = 10005;
	constexpr int FACESET_HANDLE  = 100000;

	// Total official error codes (0..68)
	constexpr int MAX_ERROR_COUNT = 69;

	// Error constants
	constexpr int ERROR_UNKNOWN                   = 0;
	constexpr int ERROR_SYNTAX                    = 1;
	constexpr int ERROR_NOVALUE                   = 2;
	constexpr int ERROR_UNKNOWNNAME               = 3;
	constexpr int ERROR_CONVERT                   = 4;
	constexpr int ERROR_READONLY                  = 5;
	constexpr int ERROR_ARRAYBOUND                = 6;
	constexpr int ERROR_RANGE                     = 7;
	constexpr int ERROR_MEMORY                    = 8;
	constexpr int ERROR_VALUE                     = 9;
	constexpr int ERROR_BINARYFLOAT               = 10;
	constexpr int ERROR_CALCSWITCH                = 11;
	constexpr int ERROR_CALCSTRING                = 12;
	constexpr int ERROR_FLOATERROR                = 13;
	constexpr int ERROR_FLOATLENGTH               = 14;
	constexpr int ERROR_DIVISIONBYZERO            = 15;
	constexpr int ERROR_STRINGFORMAT              = 16;
	constexpr int ERROR_STRINGRANGE               = 17;
	constexpr int ERROR_PICTURE                   = 18;
	constexpr int ERROR_PIXELRANGE                = 19;
	constexpr int ERROR_SAMEPICTURE               = 20;
	constexpr int ERROR_PALETTERANGE              = 21;
	constexpr int ERROR_SOCKETSTARTUP             = 22;
	constexpr int ERROR_NOFREESOCKET              = 23;
	constexpr int ERROR_CANTCREATESOCKET          = 24;
	constexpr int ERROR_SOCKETSTILLOPEN           = 25;
	constexpr int ERROR_SOCKETNOTOPEN             = 26;
	constexpr int ERROR_CANTCONNECT               = 27;
	constexpr int ERROR_SOCKETTYPE                = 28;
	constexpr int ERROR_SOCKETERROR               = 29;
	constexpr int ERROR_OOB                       = 30;
	constexpr int ERROR_STRINGTOOLONG             = 31;
	constexpr int ERROR_NOFREEFILEHANDLE          = 32;
	constexpr int ERROR_CANTRESOLVEPATH           = 33;
	constexpr int ERROR_NOPERMISSION              = 34;
	constexpr int ERROR_CANTOPENFILE              = 35;
	constexpr int ERROR_FILENOTOPEN               = 36;
	constexpr int ERROR_CANTACCESSFILE            = 37;
	constexpr int ERROR_CANTCREATEDIR             = 38;
	constexpr int ERROR_CANTREMOVEDIR             = 39;
	constexpr int ERROR_CANTRENAMEFILE            = 40;
	constexpr int ERROR_CANTCOPYFILE              = 41;
	constexpr int ERROR_CANTDELETEFILE            = 42;
	constexpr int ERROR_CANTREADATTRIBUTES        = 43;
	constexpr int ERROR_CANTWRITEATTRIBUTES       = 44;
	constexpr int ERROR_SEARCHSTILLOPEN           = 45;
	constexpr int ERROR_CANTSTARTSEARCH           = 46;
	constexpr int ERROR_NOSEARCHSTARTED           = 47;
	constexpr int ERROR_PROTECTED                 = 48;
	constexpr int ERROR_CANTEXECUTEFILE           = 49;
	constexpr int ERROR_NOTENOUGHPARAMETERS       = 50;
	constexpr int ERROR_NOTCOMPARABLE             = 51;
	constexpr int ERROR_INVALIDSIGN               = 52;
	constexpr int ERROR_SETNOTALLOWEDHERE         = 53;
	constexpr int ERROR_MISSINGENDIF              = 54;
	constexpr int ERROR_MISSINGLOOP               = 55;
	constexpr int ERROR_MISSINGCONDITION          = 56;
	constexpr int ERROR_MISSINGNEXT               = 57;
	constexpr int ERROR_MISSINGCASE               = 58;
	constexpr int ERROR_MISSINGENDSWITCH          = 59;
	constexpr int ERROR_BREAKNOTALLOWEDHERE       = 60;
	constexpr int ERROR_CONTINUENOTALLOWEDHERE    = 61;
	constexpr int ERROR_INVALIDHANDLE             = 62;
	constexpr int ERROR_OPERATOREXPECTED          = 63;
	constexpr int ERROR_CANTACCESSSAVESLOT        = 64;
	constexpr int ERROR_EXCEPTION                 = 65;
	constexpr int ERROR_INVALIDLOOPOPERATIONLEVEL = 66;
	constexpr int ERROR_CONTINUEDOESNTPOINTTOLOOP = 67;
	constexpr int ERROR_WRONGGAMEVERSION          = 68;

	// Socket states
	constexpr int STATE_ERROR      = -1;
	constexpr int STATE_CLOSED     =  0;
	constexpr int STATE_CONNECTED  =  1;
	constexpr int STATE_LISTENING  =  2;
	constexpr int STATE_CLOSING    =  3;
	constexpr int STATE_CONNECTING =  4;

	// Socket types
	constexpr int SOCKET_DESTINY   = 0;
	constexpr int SOCKET_RAW       = 1;
	constexpr int NEXT_FREE_SOCKET = -1;

	// File access flags
	constexpr int FILE_READ   = 1;
	constexpr int FILE_WRITE  = 2;
	constexpr int FILE_APPEND = 6; // FILE_WRITE | 4

	// Data type constants
	constexpr int TYPE_VARIABLE = 1;
	constexpr int TYPE_SWITCH   = 2;
	constexpr int TYPE_BOOL     = 2;
	constexpr int TYPE_DWORD    = 3;
	constexpr int TYPE_DOUBLE   = 4;
	constexpr int TYPE_FLOAT    = 4;
	constexpr int TYPE_STRING   = 5;
	constexpr int TYPE_BYTE     = 6;
	constexpr int TYPE_WORD     = 7;

	// Key event flags
	constexpr int KEYSTATE_DOWN = 0;
	constexpr int KEYSTATE_UP   = 2;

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

	struct Socket
	{
		int hSocket = -1;
		int type = 0;
		std::vector<uint8_t> buffer;
		std::vector<uint8_t> send_buffer;
	};

	struct SocketMeta
	{
		int state = STATE_CLOSED;
		int mode = SOCKET_DESTINY;
		bool non_blocking = false;
		std::string local_ip = "127.0.0.1";
		std::string local_host = "localhost";
		int local_port = 0;
		std::string remote_ip;
		std::string remote_host;
		int remote_port = 0;
		bool closed_remotely = false;
	};

	struct FileState
	{
		std::string filename;
		std::vector<uint8_t> buffer;
		size_t pointer = 0;
		bool is_open = false;
		bool can_read = false;
		bool can_write = false;
		bool dirty = false;
	};

	struct DirectorySearchState
	{
		std::vector<std::string> matches;
		size_t current_index = 0;
	};

	struct PictureActionState
	{
		int action = 0;
		int strength = 0;
		int value = 0;
	};

	struct ErrorItem
	{
		const char* title_de = nullptr;
		const char* title_en = nullptr;
		const char* message_de = nullptr;
		const char* message_en = nullptr;
	};

	struct AuroraSheet
	{
		int width = 0;
		int height = 0;
		bool transparent = true;
		bool indexed = true; // Always true in DestinyPatch
		bool has_palette = false;
		bool dirty = false;
		uint32_t version = 0;
		std::array<uint32_t, 256> palette = {};
		std::vector<uint8_t> indices;
		BitmapRef bitmap;

		BitmapRef CloneBitmapForUpdate() const;
		void Create(int w, int h, bool is_indexed, bool use_transparency, bool alloc_bitmap = true);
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
		int16_t ToWord() const { return static_cast<int16_t>(ToInt()); }
		uint8_t ToByte() const { return static_cast<uint8_t>(ToInt() & 0xFF); }
		double ToFloat() const;
		std::string ToString() const;
		const std::string& GetStrRef() const { return _strVal; }

	private:
		ValueType _type = ValueType::Nil;
		int64_t _intVal = 0;
		double _floatVal = 0.0;
		std::string _strVal;
	};

	struct PausedControlFrame
	{
		enum class Kind
		{
			If,
			For,
			While,
			Do,
			Switch
		};
		Kind kind = Kind::If;
		size_t cond_pc = 0;
		size_t step_pc = 0;
		size_t body_start_pc = 0;
		bool is_braced = false;
		bool in_else = false;
		bool is_until = false;
		bool is_head_do = false;
	};

	struct PausedScriptState
	{
		size_t pc = 0;
		int open_breaks = 0;
		int open_continues = 0;
		int wait_frames = 0;
		std::vector<PausedControlFrame> frames;
		std::unordered_map<std::string, Value> local_vars;
	};

	namespace MainFunctions
	{
		class Interpreter
		{
		public:
			Interpreter() = default;

			std::string MakeString(lcf::rpg::SaveEventExecFrame& frame);
			bool Execute(std::string_view script, Game_Destiny& host, int calling_event_id, int script_key = 0);
			Value Evaluate(std::string_view expr, Game_Destiny& host, int calling_event_id);
			void Clear() { _variables.clear(); }

		private:
			std::unordered_map<std::string, Value> _variables;
		};
	}

	std::string ResolveDestinyTokens(std::string_view text, int calling_event_id = 0);
} // namespace Destiny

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
	void Update();

	bool Main(lcf::rpg::SaveEventExecFrame& frame);
	Destiny::Value EvaluateExpression(std::string_view expr, int calling_event_id = 0);

	Destiny::MainFunctions::Interpreter& Interpreter()
	{
		return _interpreter;
	}

	// 1-based safe accessors for script containers
	int GetDword(int idx);
	void SetDword(int idx, int val);
	double GetFloat(int idx);
	void SetFloat(int idx, double val);
	std::string GetStringVal(int idx);
	void SetStringVal(int idx, std::string val);

	std::vector<int>& GetDwords() { return _dwords; }
	std::vector<double>& GetFloats() { return _floats; }
	std::vector<std::string>& GetStrings() { return _strings; }
	std::vector<Destiny::Socket>& GetSockets() { return _sockets; }

	const Destiny::Version& GetDllVersion() const { return _dllVersion; }
	const Destiny::Version& GetGameVersion() const { return _gameVersion; }
	bool IsRm2k3() const { return _rm2k3; }

	// Language and decimal comma
	int EffectiveLanguage() const;
	bool EffectiveDecimalComma() const;
	void SetLanguage(int lang);
	void SetDecimalComma(bool comma);
	bool HasDecimalComma() const { return _decimalComma; }

	// Sheet management
	Destiny::AuroraSheet* GetSheet(int handle);
	Destiny::AuroraSheet* GetOrCreateSheet(int handle);
	Destiny::AuroraSheet& EmplaceSheet(int handle);
	void MarkSheetDirty(int handle);
	void FlushDirtySheets();
	void ApplySheetToTarget(int handle);
	void InvalidateSheet(int handle);
	void RefreshMapDrawing();

	bool HasTrueColor() const { return _trueColor != 0; }
	bool IsProtected() const { return _protect; }

	// Error management
	void RecordError(int code);
	int GetLastError() const { return _last_error; }
	void ClearLastError() { _last_error = 0; }
	void SetErrorsDisabled(bool d) { _errors_disabled = d; }
	bool IsErrorsDisabled() const { return _errors_disabled; }
	void SetResumeOnError(bool r) { _errors_resume = r; }
	bool IsResumeOnError() const { return _errors_resume; }
	bool IsHalted() const { return !_errors_resume && _last_error != 0; }

	std::string GetErrorTitle(int code) const;
	std::string GetErrorMessage(int code) const;
	bool IsErrorEnabled(int code) const;
	void SetErrorEnabled(int code, bool en);
	void EnableAllErrors();
	void DisableAllErrors();

	// File I/O state
	Destiny::FileState* GetFile(int idx);
	bool FlushFile(Destiny::FileState& fs);
	void CloseAllFiles();

	// Networking state
	Destiny::Socket* EnsureClientSlot(int idx);
	Destiny::SocketMeta& GetClientMeta(int idx);
	Destiny::SocketMeta& GetServerMeta() { return _server_meta; }
	int GetServerSocket() const { return _server_socket; }
	void SetServerSocket(int s) { _server_socket = s; }
	void PumpClientSocket(int idx);
	void CloseClientSocket(int idx);
	void CloseAllSockets();

	// Directory search state
	int CreateSearch(std::vector<std::string> matches);
	Destiny::DirectorySearchState* GetSearch(int handle);
	void CloseSearch(int handle);
	void CloseAllSearches();
	int GetLastSearchHandle() const { return _last_search_handle; }
	void SetLastSearchHandle(int h) { _last_search_handle = h; }
	int GetSearchDepth() const { return static_cast<int>(_active_searches.size()); }
	int GetDirAttribute(const std::string& path);
	void SetDirAttribute(const std::string& path, int attr);

	// Picture action state
	Destiny::PictureActionState& GetPictureAction(int id);
	void ErasePictureAction(int id);

	// Keyboard input state
	int PollTriggeredVirtualKey();
	int GetLastKeyPressed() const { return _last_key_pressed; }

	// Yield and Pause; support (keyed per map/common event)
	bool HasPausedScript(int script_key) const
	{
		return _paused_scripts.find(script_key) != _paused_scripts.end();
	}
	Destiny::PausedScriptState* GetPausedScript(int script_key)
	{
		auto it = _paused_scripts.find(script_key);
		return it != _paused_scripts.end() ? &it->second : nullptr;
	}
	void SetPausedScript(int script_key, Destiny::PausedScriptState state)
	{
		_paused_scripts[script_key] = std::move(state);
	}
	void ClearPausedScript(int script_key)
	{
		_paused_scripts.erase(script_key);
	}

	// Debugger Output buffer
	const std::string& GetDebuggerOutput() const { return _debugger_output; }
	void SetDebuggerOutput(std::string text) { _debugger_output = std::move(text); }
	void AppendDebuggerOutput(std::string_view text)
	{
		_debugger_output.append(text);
		_debugger_output.append("\r\n");
	}
	void ClearDebuggerOutput() { _debugger_output.clear(); }

private:
	Destiny::MainFunctions::Interpreter _interpreter;

	// 1-based arrays: index 0 unused dummy so indices 1..count match directly
	std::vector<int> _dwords;
	std::vector<double> _floats;
	std::vector<std::string> _strings;
	std::vector<Destiny::Socket> _sockets;

	Destiny::Version _dllVersion;
	Destiny::Version _gameVersion;
	Destiny::Language _language = Destiny::Language::DEUTSCH;
	uint32_t _extra = 0;

	uint32_t _trueColor = 0;
	bool _decimalComma = false;
	bool _rm2k3 = false;
	bool _protect = false;

	std::optional<int> _language_override;
	std::optional<bool> _decimal_comma_override;

	// AuroraSheet storage
	std::unordered_map<int, Destiny::AuroraSheet> _sheets;
	std::unordered_set<int> _dirty_sheets;

	// File I/O handles (0..31+)
	std::unordered_map<int, Destiny::FileState> _open_files;

	// Sockets and networking metadata
	int _server_socket = -1;
	Destiny::SocketMeta _server_meta;
	std::unordered_map<int, Destiny::SocketMeta> _client_metas;

	// Directory searches
	std::unordered_map<int, Destiny::DirectorySearchState> _active_searches;
	std::unordered_map<std::string, int> _dir_attributes;
	int _next_search_handle = 1;
	int _last_search_handle = 0;

	// Picture action tracking
	std::unordered_map<int, Destiny::PictureActionState> _picture_actions;

	// Keyboard input state
	std::array<bool, 256> _prev_key_state = {};
	int _last_key_pressed = 0;

	// Error management
	bool _errors_disabled = false;
	bool _errors_resume = false;
	int _last_error = 0;
	std::array<bool, Destiny::MAX_ERROR_COUNT> _error_bitmap;

	// Pause; execution state per event/common-event key
	std::unordered_map<int, Destiny::PausedScriptState> _paused_scripts;

	// Debugger Output buffer
	std::string _debugger_output;

	void EvaluateExtraFlags();
	void CheckVersionInfo();
};

#endif // EP_GAME_DESTINY_H
