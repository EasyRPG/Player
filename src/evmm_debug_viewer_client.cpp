#ifdef HAVE_EVMM_DEBUG_VIEWER

#include "evmm_debug_viewer_client.h"

#include <windows.h>

#include <limits>
#include <memory>
#include <mutex>
#include <string>

// ≪ Section Index ≫
// Pipe Connection
// Packet Sending

namespace {

	// ≪ Pipe Connection ≫

	constexpr wchar_t PIPE_NAME[] = LR"(\\.\pipe\EasyRPG_EVMM_Debug)";
	constexpr DWORD PIPE_BUSY_WAIT_MS = 50;

	std::mutex pipe_mutex;
	std::unique_ptr<void, decltype(&CloseHandle)> pipe_handle{nullptr, &CloseHandle};

	HANDLE OpenViewerPipe() {
		return CreateFileW(PIPE_NAME, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
	}

	bool ConnectToViewer() {
		if (pipe_handle) {
			return true;
		}

		HANDLE handle = OpenViewerPipe();

		// A busy pipe may be between connections | wait briefly and retry once

		if (handle == INVALID_HANDLE_VALUE && GetLastError() == ERROR_PIPE_BUSY &&
			WaitNamedPipeW(PIPE_NAME, PIPE_BUSY_WAIT_MS)) {
			handle = OpenViewerPipe();
		}
		if (handle == INVALID_HANDLE_VALUE) {
			return false;
		}

		pipe_handle.reset(handle);
		return true;
	}

} // namespace

namespace EvmmDebugViewer {

	// ≪ Packet Sending ≫

	void Send(const char* category, const char* message) {
		if (!category || !message) {
			return;
		}

		std::lock_guard<std::mutex> lock(pipe_mutex);
		if (!ConnectToViewer()) {
			return;
		}

		// Wire format = category, tab, message, newline

		std::string packet;
		packet += category;
		packet += '\t';
		packet += message;
		packet += '\n';

		if (packet.size() > (std::numeric_limits<DWORD>::max)()) {
			return;
		}

		const auto size = static_cast<DWORD>(packet.size());
		DWORD written = 0;
		if (!WriteFile(pipe_handle.get(), packet.data(), size, &written, nullptr) || written != size) {

			// A failed or partial write closes the pipe | the next send reconnects

			pipe_handle.reset();
		}
	}

} // namespace EvmmDebugViewer

#endif
