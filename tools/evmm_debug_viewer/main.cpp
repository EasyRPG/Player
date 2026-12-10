#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <deque>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

// ≪ Section Index ≫
// Viewer State
// Log Display
// Packet Queue
// Named Pipe
// Window Controls
// Application Entry Point

namespace {

	// ≪ Viewer State ≫

	constexpr INT_PTR ID_CATEGORY = 1001;
	constexpr INT_PTR ID_LOG = 1002;
	constexpr UINT WM_EVMM_LOG = WM_APP + 1;
	constexpr wchar_t PIPE_NAME[] = LR"(\\.\pipe\EasyRPG_EVMM_Debug)";
	constexpr wchar_t WINDOW_CLASS[] = L"EasyRPG_EVMM_Debug_Viewer";

	constexpr int MAX_LOG_CHARS = 500000;
	constexpr int LOG_TRIM_CHARS = 100000;
	constexpr int TRIM_SEARCH_CHARS = 1024;
	constexpr std::size_t MAX_PACKET_BYTES = 65536;
	constexpr std::size_t MAX_QUEUED_PACKETS = 1024;
	constexpr std::size_t MAX_QUEUED_CHARS = 500000;
	static_assert(MAX_PACKET_BYTES <= MAX_QUEUED_CHARS);

	constexpr std::wstring_view categories[] = {
		L"ALL",
		L"RUN",
		L"RUN LOAD",
		L"PLAYTIME",
		L"PLAYER STEPS",
		L"SCENE",
		L"ITEM",
		L"MAP",
		L"SWITCH",
		L"VARIABLE",
		L"PLAYER POSITION",
		L"PLAYER DIRECTION",
		L"PARTY",
		L"PARTY VITALS",
		L"ACTOR HP",
		L"ACTOR SKILL",
		L"ACTOR SP",
		L"ACTOR MAX HP",
		L"ACTOR MAX SP",
		L"ACTOR LEVEL",
		L"ACTOR EXP",
		L"ACTOR EQUIPMENT",
		L"EVENT START",
		L"EVENT PAGE",
		L"EVENT FINISH",
		L"COMMON EVENT",
		L"GOLD",
		L"BATTLE ACTIVE",
		L"BATTLE FINISH",
		L"BATTLE STATE",
		L"BATTLE ACTION",
		L"BATTLE TURN",
		L"CURRENT TROOP",
		L"TROOP ENCOUNTER",
		L"ENEMY COUNT",
		L"ENEMY HP",
		L"ENEMY SP",
		L"ENEMY ALIVE",
		L"BATTLE RESULT",
		L"BATTLE FINISH TURNS"
	};

	struct DebugPacket {
		std::wstring category;
		std::wstring message;

		std::size_t CharCount() const {
			return category.size() + message.size();
		}
	};

	HWND category_combo = nullptr;
	HWND log_box = nullptr;

	HANDLE stop_event = nullptr;
	HANDLE io_event = nullptr;
	HANDLE pipe_thread = nullptr;

	std::mutex queue_mutex;
	std::deque<DebugPacket> queued_packets;
	std::size_t queued_chars = 0;
	std::size_t dropped_packets = 0;

	// ≪ Log Display ≫

	std::size_t FindTrimPosition(std::wstring_view text, std::size_t minimum) {
		const auto search = text.substr(0, minimum + TRIM_SEARCH_CHARS);
		const auto block = search.find(L"\r\n\r\n", minimum);
		if (block != std::wstring_view::npos) {
			return block + 4;
		}
		const auto line = search.find(L"\r\n", minimum);
		if (line != std::wstring_view::npos) {
			return line + 2;
		}

		// Keep CRLF and UTF-16 surrogate pairs intact

		if (minimum < text.size() && (text[minimum] == L'\n' ||
			(text[minimum] >= 0xDC00 && text[minimum] <= 0xDFFF))) {
			++minimum;
		}
		return minimum;
	}

	void AppendLog(std::wstring text) {
		if (text.empty()) {
			return;
		}

		if (text.size() > MAX_LOG_CHARS) {
			text.erase(0, FindTrimPosition(text, text.size() - MAX_LOG_CHARS));
		}

		int length = GetWindowTextLengthW(log_box);
		const int overflow = length + static_cast<int>(text.size()) - MAX_LOG_CHARS;
		if (overflow > 0) {
			const int minimum = std::min(length, std::max(overflow, LOG_TRIM_CHARS));
			std::wstring prefix(static_cast<std::size_t>(std::min(length, minimum + TRIM_SEARCH_CHARS) + 1), L'\0');
			const int copied = GetWindowTextW(log_box, prefix.data(), static_cast<int>(prefix.size()));
			prefix.resize(static_cast<std::size_t>(copied));

			const auto trim = FindTrimPosition(prefix, static_cast<std::size_t>(minimum));
			SendMessageW(log_box, EM_SETSEL, 0, static_cast<LPARAM>(trim));
			SendMessageW(log_box, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L""));
			length = GetWindowTextLengthW(log_box);
		}

		SendMessageW(log_box, EM_SETSEL, length, length);
		SendMessageW(log_box, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(text.c_str()));
		SendMessageW(log_box, EM_SCROLLCARET, 0, 0);
	}

	std::wstring_view GetSelectedCategory() {
		const auto index = SendMessageW(category_combo, CB_GETCURSEL, 0, 0);
		if (index < 0 || static_cast<std::size_t>(index) >= std::size(categories)) {
			return categories[0];
		}
		return categories[index];
	}

	void AppendPacketText(std::wstring& log, const DebugPacket& packet) {
		if (packet.message == L"__EVMM_SECTION_BEGIN__") {
			log += L"==================== ";
			log += packet.category;
			log += L" ====================\r\n";
		} else if (packet.message == L"__EVMM_SECTION_END__") {
			log += L"------------------------------------------------------------\r\n\r\n";
		} else {
			log += packet.message;
			log += L"\r\n";
		}
	}

	// ≪ Packet Queue ≫

	std::wstring Utf8ToWide(std::string_view text) {
		if (text.empty()) {
			return {};
		}

		const auto length = static_cast<int>(text.size());
		const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), length, nullptr, 0);
		if (size == 0) {
			return {};
		}

		std::wstring result(static_cast<std::size_t>(size), L'\0');
		const int converted = MultiByteToWideChar(CP_UTF8, 0, text.data(), length, result.data(), size);
		result.resize(static_cast<std::size_t>(converted));
		return result;
	}

	void QueuePacket(HWND window, std::string_view text) {
		const auto separator = text.find('\t');
		if (separator == std::string_view::npos || text.find('\0') != std::string_view::npos) {
			return;
		}

		auto message = text.substr(separator + 1);
		const auto trailing = message.find_last_not_of("\r\n");
		message = message.substr(0, trailing == std::string_view::npos ? 0 : trailing + 1);
		DebugPacket packet{Utf8ToWide(text.substr(0, separator)), Utf8ToWide(message)};

		const auto chars = packet.CharCount();
		std::lock_guard<std::mutex> lock(queue_mutex);

		// One notification per pending batch | keep the newest packets under load

		if (queued_packets.empty() && !PostMessageW(window, WM_EVMM_LOG, 0, 0)) {
			return;
		}
		while (queued_packets.size() >= MAX_QUEUED_PACKETS || queued_chars + chars > MAX_QUEUED_CHARS) {
			queued_chars -= queued_packets.front().CharCount();
			queued_packets.pop_front();
			++dropped_packets;
		}
		queued_chars += chars;
		queued_packets.push_back(std::move(packet));
	}

	void DisplayQueuedPackets() {
		std::deque<DebugPacket> batch;
		std::size_t dropped = 0;
		{
			std::lock_guard<std::mutex> lock(queue_mutex);
			batch.swap(queued_packets);
			queued_chars = 0;
			dropped = std::exchange(dropped_packets, 0);
		}

		const auto selected = GetSelectedCategory();
		std::wstring log;
		if (dropped != 0) {
			log = L"[Viewer] Skipped " + std::to_wstring(dropped) + L" packets while catching up\r\n";
		}
		for (const auto& packet : batch) {
			if (selected == categories[0] || selected == std::wstring_view(packet.category)) {
				AppendPacketText(log, packet);
			}
		}
		AppendLog(std::move(log));
	}

	// ≪ Named Pipe ≫

	bool WaitForPipeOperation(HANDLE pipe, OVERLAPPED& operation, DWORD& transferred) {
		const HANDLE events[] = {stop_event, io_event};
		if (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
			return GetOverlappedResult(pipe, &operation, &transferred, FALSE) != FALSE;
		}

		// Drain cancellation before releasing the operation and its buffer

		CancelIoEx(pipe, &operation);
		GetOverlappedResult(pipe, &operation, &transferred, TRUE);
		return false;
	}

	bool ConnectPipe(HANDLE pipe) {
		OVERLAPPED operation{};
		operation.hEvent = io_event;
		ResetEvent(io_event);
		if (ConnectNamedPipe(pipe, &operation)) {
			return true;
		}

		const DWORD error = GetLastError();
		DWORD transferred = 0;
		return error == ERROR_PIPE_CONNECTED ||
			(error == ERROR_IO_PENDING && WaitForPipeOperation(pipe, operation, transferred));
	}

	void ReadPackets(HANDLE pipe, HWND window) {
		std::array<char, 4096> buffer;
		std::string pending;
		bool discard_packet = false;

		while (WaitForSingleObject(stop_event, 0) == WAIT_TIMEOUT) {
			OVERLAPPED operation{};
			operation.hEvent = io_event;
			ResetEvent(io_event);

			DWORD transferred = 0;
			if (!ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), &transferred, &operation)) {
				if (GetLastError() != ERROR_IO_PENDING || !WaitForPipeOperation(pipe, operation, transferred)) {
					break;
				}
			}
			if (transferred == 0) {
				break;
			}

			// Wire format = category, tab, message, newline | discard oversized records

			std::string_view chunk(buffer.data(), transferred);
			while (!chunk.empty()) {
				const auto newline = chunk.find('\n');
				const auto part = chunk.substr(0, newline);
				if (part.size() > MAX_PACKET_BYTES - pending.size()) {
					discard_packet = true;
					pending.clear();
				}
				if (!discard_packet) {
					pending += part;
				}
				if (newline == std::string_view::npos) {
					break;
				}

				if (!discard_packet) {
					QueuePacket(window, pending);
				}
				pending.clear();
				discard_packet = false;
				chunk.remove_prefix(newline + 1);
			}
		}

		// Accept the final packet on disconnect even without a newline

		if (!pending.empty() && WaitForSingleObject(stop_event, 0) == WAIT_TIMEOUT) {
			QueuePacket(window, pending);
		}
	}

	DWORD WINAPI PipeThread(LPVOID parameter) {
		const HWND window = static_cast<HWND>(parameter);
		while (WaitForSingleObject(stop_event, 0) == WAIT_TIMEOUT) {
			const HANDLE pipe = CreateNamedPipeW(PIPE_NAME, PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED,
				PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
				65536, 65536, 0, nullptr);
			if (pipe == INVALID_HANDLE_VALUE) {
				WaitForSingleObject(stop_event, 1000);
				continue;
			}

			if (ConnectPipe(pipe)) {
				ReadPackets(pipe, window);
				DisconnectNamedPipe(pipe);
			}
			CloseHandle(pipe);
		}
		return 0;
	}

	void StopPipeReader() {
		if (pipe_thread) {
			SetEvent(stop_event);
			WaitForSingleObject(pipe_thread, INFINITE);
			CloseHandle(pipe_thread);
			pipe_thread = nullptr;
		}
		if (io_event) {
			CloseHandle(io_event);
			io_event = nullptr;
		}
		if (stop_event) {
			CloseHandle(stop_event);
			stop_event = nullptr;
		}
	}

	bool StartPipeReader(HWND window) {
		stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		io_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		if (stop_event && io_event) {
			pipe_thread = CreateThread(nullptr, 0, PipeThread, window, 0, nullptr);
			if (pipe_thread) {
				return true;
			}
		}
		StopPipeReader();
		return false;
	}

	// ≪ Window Controls ≫

	bool CreateControls(HWND window) {
		const HWND label = CreateWindowExW(0, L"STATIC", L"Category:", WS_CHILD | WS_VISIBLE,
			10, 14, 65, 20, window, nullptr, nullptr, nullptr);
		category_combo = CreateWindowExW(0, L"COMBOBOX", nullptr, WS_CHILD | WS_VISIBLE | WS_VSCROLL | CBS_DROPDOWNLIST,
			80, 10, 400, 300, window, reinterpret_cast<HMENU>(ID_CATEGORY), nullptr, nullptr);
		log_box = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"Waiting for EasyRPG Player...\r\n",
			WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
			10, 50, 600, 400, window, reinterpret_cast<HMENU>(ID_LOG), nullptr, nullptr);
		if (!label || !category_combo || !log_box) {
			return false;
		}

		const auto font = reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT));
		const HWND controls[] = {label, category_combo, log_box};
		for (HWND control : controls) {
			SendMessageW(control, WM_SETFONT, font, TRUE);
		}
		for (auto category : categories) {
			if (SendMessageW(category_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(category.data())) < 0) {
				return false;
			}
		}
		SendMessageW(category_combo, CB_SETCURSEL, 0, 0);
		SendMessageW(log_box, EM_SETLIMITTEXT, MAX_LOG_CHARS, 0);
		return true;
	}

	void ResizeControls(HWND window) {
		RECT client{};
		GetClientRect(window, &client);

		const int width = client.right - client.left;
		const int height = client.bottom - client.top;
		constexpr int margin = 10;
		constexpr int label_width = 70;
		constexpr int combo_height = 300;
		constexpr int top_height = 28;

		MoveWindow(category_combo, margin + label_width, margin,
			std::max(0, width - 3 * margin - label_width), combo_height, TRUE);
		MoveWindow(log_box, margin, margin + top_height + 8,
			std::max(0, width - 2 * margin), std::max(0, height - top_height - 3 * margin), TRUE);
	}

	LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
		switch (message) {
		case WM_CREATE:
			if (!CreateControls(window)) {
				return -1;
			}
			if (!StartPipeReader(window)) {
				SetWindowTextW(log_box, L"Could not start the EVMM pipe reader.\r\n");
			}
			return 0;
		case WM_EVMM_LOG:
			DisplayQueuedPackets();
			return 0;
		case WM_SIZE:
			ResizeControls(window);
			return 0;
		case WM_DESTROY:
			StopPipeReader();
			PostQuitMessage(0);
			return 0;
		default:
			return DefWindowProcW(window, message, wparam, lparam);
		}
	}

} // namespace

// ≪ Application Entry Point ≫

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command) {
	WNDCLASSW window_class{};
	window_class.lpfnWndProc = WindowProc;
	window_class.hInstance = instance;
	window_class.lpszClassName = WINDOW_CLASS;
	window_class.hCursor = LoadCursor(nullptr, IDC_ARROW);
	window_class.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
	if (!RegisterClassW(&window_class)) {
		return 1;
	}

	const HWND window = CreateWindowExW(0, WINDOW_CLASS, L"EasyRPG EVMM Debug Viewer",
		WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 760, 520, nullptr, nullptr, instance, nullptr);
	if (!window) {
		return 1;
	}

	ShowWindow(window, show_command);
	UpdateWindow(window);

	MSG message{};
	BOOL result;
	while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
		TranslateMessage(&message);
		DispatchMessageW(&message);
	}
	if (result == -1) {
		DestroyWindow(window);
		return 1;
	}
	return static_cast<int>(message.wParam);
}
