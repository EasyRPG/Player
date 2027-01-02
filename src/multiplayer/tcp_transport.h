#ifndef EP_MULTIPLAYER_TCP_TRANSPORT_H
#define EP_MULTIPLAYER_TCP_TRANSPORT_H

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>
#include "multiplayer/net_address.h"
#include "multiplayer/protocol.h"

#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
using NativeSocket = SOCKET;
constexpr NativeSocket INVALID_NATIVE_SOCKET = INVALID_SOCKET;
#else
using NativeSocket = int;
constexpr NativeSocket INVALID_NATIVE_SOCKET = -1;
#endif

namespace Multiplayer {

void InitSocketSubsystem();
void CloseSocket(NativeSocket sock);
void ShutdownSocket(NativeSocket sock);
bool SetSocketNonBlocking(NativeSocket sock, bool non_blocking);
bool SetSocketNoDelay(NativeSocket sock);
int LastSocketError();
std::string FormatSocketError(int err);
bool IsWouldBlock(int err);
bool IsInterrupted(int err);

struct PollItem {
	NativeSocket fd = INVALID_NATIVE_SOCKET;
	bool want_read = false;
	bool want_write = false;
	bool rev_read = false;
	bool rev_write = false;
	bool rev_err = false;
};

int PollSockets(PollItem* items, size_t count, int timeout_ms);
int RecvSocket(NativeSocket sock, uint8_t* buf, size_t len);
bool FlushOutboundQueue(NativeSocket sock, std::deque<std::vector<uint8_t>>& queue, bool coalesce = false);

// Cancel-aware getaddrinfo + per-address connect slice + SO_ERROR reporting.
NativeSocket ConnectTcpWithTimeout(
	const NetAddress& addr,
	std::chrono::milliseconds timeout,
	const std::atomic<bool>& cancel_flag,
	std::string& err_out);

struct DecodedFrame {
	Opcode opcode;
	std::vector<uint8_t> payload;
};

class FrameAccumulator {
public:
	enum class Status {
		NeedMore,
		FrameReady,
		ProtocolError,
	};

	void Reset();
	void SetMaxFrameBytes(uint32_t limit);
	uint32_t GetMaxFrameBytes() const { return max_frame_bytes; }
	Status Feed(const uint8_t* data, size_t len, std::vector<DecodedFrame>& out_frames);

private:
	uint32_t max_frame_bytes = HARD_MAX_FRAME_BYTES;
	std::vector<uint8_t> buffer;
	size_t read_offset = 0;
};

class WakeupSignal {
public:
	WakeupSignal() = default;
	~WakeupSignal();
	WakeupSignal(const WakeupSignal&) = delete;
	WakeupSignal& operator=(const WakeupSignal&) = delete;

	bool Init();
	void Close();
	void Notify();
	void Drain();
	NativeSocket WaitSocket() const { return r_fd; }
	bool IsValid() const { return r_fd != INVALID_NATIVE_SOCKET; }

private:
	NativeSocket r_fd = INVALID_NATIVE_SOCKET;
	NativeSocket w_fd = INVALID_NATIVE_SOCKET;
};

} // namespace Multiplayer

#endif
