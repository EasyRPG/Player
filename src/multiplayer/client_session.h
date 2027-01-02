#ifndef EP_MULTIPLAYER_CLIENT_SESSION_H
#define EP_MULTIPLAYER_CLIENT_SESSION_H

#include <atomic>
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#if defined(EP_ENABLE_MULTIPLAYER) && !defined(__EMSCRIPTEN__)
#  include <thread>
#endif
#include <vector>
#include "multiplayer/net_address.h"
#include "multiplayer/protocol.h"
#include "multiplayer/tcp_transport.h"
#ifdef __EMSCRIPTEN__
#  include <emscripten/websocket.h>
#endif

namespace Multiplayer {

enum class ConnectionState {
	DISCONNECTED,
	CONNECTING,
	HANDSHAKING,
	CONNECTED,
	RECONNECT_WAIT,
};

struct ClientEvent {
	enum class Kind {
		StateChanged,
		Frame,
		SystemNotice,
		ServerInfo,
		Rejected,
	};
	Kind kind = Kind::Frame;
	ConnectionState state = ConnectionState::DISCONNECTED;
	DecodedFrame frame;
	MsgServerInfo server_info;
	MsgWelcome welcome;
	RejectReason reject_reason = static_cast<RejectReason>(0);
	std::string text;
};

class ClientSession {
public:
	static constexpr size_t MAX_INBOX_EVENTS = 2048;
	static constexpr int MAX_AUTO_RECONNECTS = 8;

	ClientSession() = default;
	~ClientSession();

	ClientSession(const ClientSession&) = delete;
	ClientSession& operator=(const ClientSession&) = delete;

	void Configure(NetAddress addr, std::string server_password, std::string display_name, uint32_t client_caps, bool disable_keepalive, bool probe_only = false);
	void SetDisplayName(std::string display_name);
	void SetClientCaps(uint32_t caps);
	void SetPassword(std::string password);
	void SetReconnectToken(std::string token);
	void SetHostToken(std::string token);
	void ClearTokens();
	uint32_t GetNegotiatedMaxFrameBytes() const { return negotiated_max_frame.load(); }

	void Connect();
	void Disconnect(bool flush_reliable = false);

	bool IsActive() const { return active.load(); }
	ConnectionState GetState() const { return state.load(); }
	int GetPingMs() const { return ping_ms.load(); }

	bool EnqueueSend(Opcode op, std::vector<uint8_t> payload, bool reliable = true);
	void DrainEvents(std::vector<ClientEvent>& out_events);
	void RequestKeepaliveCheck();

private:
	enum class ControlFrameResult { NotControl, Handled, Fatal };

	struct SessionConnState {
		FrameAccumulator accum;
		std::map<uint32_t, std::chrono::steady_clock::time_point> hb_sent_times;
		uint32_t hb_seq = 1;
		uint32_t heartbeat_ms = DEFAULT_HEARTBEAT_MS;
		uint32_t read_timeout_ms = DEFAULT_READ_TIMEOUT_MS;
		bool sent_hello = false;
		bool handshake_done = false;
		bool allow_reconnect = true;
		bool reported_reconnect_notice = false;
		int reconnect_attempts = 0;
		std::chrono::steady_clock::time_point last_rx{};
		std::chrono::steady_clock::time_point last_hb_tx{};
	};

	static std::chrono::milliseconds ComputeBackoffMs(int attempt);
	void PushEvent(ClientEvent ev);
	void SetStateAndNotify(ConnectionState s, std::string notice = {});
	static std::vector<uint8_t> MakeHeartbeatFrame(SessionConnState& conn, std::chrono::steady_clock::time_point now);
	static std::vector<uint8_t> BuildHelloFrame(
		const std::string& pwd, const std::string& dname, uint32_t caps,
		const std::string& reconnect_tok, const std::string& host_tok);
	void PushNotice(std::string text);
	ControlFrameResult HandleControlFrame(
		const DecodedFrame& f,
		std::chrono::steady_clock::time_point rx_time,
		bool no_read_timeout,
		bool probe_only,
		SessionConnState& conn,
		std::vector<std::vector<uint8_t>>& out_immediate);
	bool ProcessDecodedFrames(
		std::vector<DecodedFrame>& frames,
		std::chrono::steady_clock::time_point rx_time,
		bool no_read_timeout,
		bool probe_only,
		SessionConnState& conn,
		std::vector<std::vector<uint8_t>>& out_immediate);
#ifdef EP_ENABLE_MULTIPLAYER
#  ifdef __EMSCRIPTEN__
	void WsStartAttempt();
	void WsCloseSocket();
	void WsResetConnState();
	void WsHandleDisconnect(std::string notice);
	void WsFlushQueued();
	void WsPoll();
	static EM_BOOL OnWsOpen(int eventType, const EmscriptenWebSocketOpenEvent* ev, void* userData);
	static EM_BOOL OnWsMessage(int eventType, const EmscriptenWebSocketMessageEvent* ev, void* userData);
	static EM_BOOL OnWsError(int eventType, const EmscriptenWebSocketErrorEvent* ev, void* userData);
	static EM_BOOL OnWsClose(int eventType, const EmscriptenWebSocketCloseEvent* ev, void* userData);
#  else
	void IoLoop();
	bool FlushOutbox(NativeSocket sock, std::deque<std::vector<uint8_t>>& pending_writes, bool handshake_done);
	void WaitWithWakeup(std::chrono::milliseconds duration);
#  endif
#endif

	std::atomic<bool> active{false};
	std::atomic<bool> stop_requested{false};
	std::atomic<bool> flush_on_stop{false};
	std::atomic<bool> keepalive_requested{false};
	std::atomic<ConnectionState> state{ConnectionState::DISCONNECTED};
	std::atomic<int> ping_ms{-1};
	std::atomic<uint32_t> negotiated_max_frame{HARD_MAX_FRAME_BYTES};

	mutable std::mutex config_mutex;
	NetAddress target_addr;
	std::string server_password;
	std::string display_name;
	std::string reconnect_token;
	std::string host_token;
	uint32_t client_caps = 0;
	bool disable_keepalive = false;
	bool probe_only_mode = false;

	struct OutboxItem {
		std::vector<uint8_t> frame;
		bool reliable = true;
	};
	bool PushOutboxLocked(std::vector<uint8_t> frame, bool reliable);
	void ClearOutboxLocked();

	std::mutex outbox_mutex;
	std::deque<OutboxItem> outbox;
	size_t outbox_reliable_count = 0;
	size_t outbox_ephemeral_count = 0;

	std::mutex inbox_mutex;
	std::deque<ClientEvent> inbox;

#ifdef EP_ENABLE_MULTIPLAYER
#  ifdef __EMSCRIPTEN__
	EMSCRIPTEN_WEBSOCKET_T ws_handle = 0;
	bool ws_waiting_reconnect = false;
	std::chrono::steady_clock::time_point ws_connect_started{};
	std::chrono::steady_clock::time_point ws_reconnect_at{};
	std::string ws_last_url;
	SessionConnState ws_conn;
#  else
	WakeupSignal wakeup;
	std::thread io_thread;
#  endif
#endif
};

} // namespace Multiplayer

#endif
