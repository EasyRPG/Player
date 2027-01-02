#ifdef __EMSCRIPTEN__

#include "multiplayer/client_session.h"
#include "output.h"
#include <emscripten.h>

namespace Multiplayer {

static bool WsSendBinary(EMSCRIPTEN_WEBSOCKET_T sock, const std::vector<uint8_t>& frame) {
	if (frame.empty()) return true;
	EMSCRIPTEN_RESULT rc = emscripten_websocket_send_binary(
		sock, const_cast<uint8_t*>(frame.data()), static_cast<uint32_t>(frame.size()));
	return rc == EMSCRIPTEN_RESULT_SUCCESS;
}

static void InstallVisibilityHook(ClientSession* self) {
	EM_ASM({
		if (window._mpVisHookInstalled) return;
		window._mpVisHookInstalled = true;
		document.addEventListener('visibilitychange', function() {
			if (!document.hidden && window._mpVisPtr) {
				try { Module._mpOnVisibilityReturn(window._mpVisPtr); } catch (_) {}
			}
		});
	});
	EM_ASM({ window._mpVisPtr = $0; }, self);
}

extern "C" EMSCRIPTEN_KEEPALIVE void mpOnVisibilityReturn(void* ptr) {
	if (ptr) static_cast<ClientSession*>(ptr)->RequestKeepaliveCheck();
}

void ClientSession::Connect() {
	Disconnect(false);
	InstallVisibilityHook(this);
	flush_on_stop.store(false);
	keepalive_requested.store(false);
	stop_requested.store(false);
	active.store(true);
	ping_ms.store(-1);
	negotiated_max_frame.store(HARD_MAX_FRAME_BYTES);
	ws_conn.reported_reconnect_notice = false;
	ws_conn.reconnect_attempts = 0;
	ws_waiting_reconnect = false;
	WsStartAttempt();
}

void ClientSession::WsResetConnState() {
	WsCloseSocket();
	ws_conn.sent_hello = false;
	ws_conn.handshake_done = false;
	ws_conn.hb_sent_times.clear();
	ws_conn.accum.Reset();
	ping_ms.store(-1);
}

void ClientSession::Disconnect(bool flush_reliable) {
	if (flush_reliable && ws_handle > 0 && ws_conn.handshake_done) {
		WsFlushQueued();
	}
	active.store(false);
	stop_requested.store(true);
	ws_waiting_reconnect = false;
	WsResetConnState();
	{
		std::lock_guard<std::mutex> lk(outbox_mutex);
		ClearOutboxLocked();
	}
	{
		std::lock_guard<std::mutex> lk(inbox_mutex);
		std::deque<ClientEvent> kept;
		for (auto& ev : inbox) {
			if (ev.kind == ClientEvent::Kind::SystemNotice || ev.kind == ClientEvent::Kind::Rejected) {
				kept.push_back(std::move(ev));
			}
		}
		inbox.swap(kept);
	}
	state.store(ConnectionState::DISCONNECTED);
}

void ClientSession::WsFlushQueued() {
	if (ws_handle <= 0 || !ws_conn.handshake_done) return;
	std::lock_guard<std::mutex> lk(outbox_mutex);
	while (!outbox.empty()) {
		if (!WsSendBinary(ws_handle, outbox.front().frame)) break;
		if (outbox.front().reliable) --outbox_reliable_count;
		else --outbox_ephemeral_count;
		outbox.pop_front();
	}
}

bool ClientSession::EnqueueSend(Opcode op, std::vector<uint8_t> payload, bool reliable) {
	if (!active.load()) return false;
	auto frame = BuildFrame(op, payload, negotiated_max_frame.load());
	if (frame.empty()) return false;
	if (ws_handle > 0 && ws_conn.handshake_done) {
		return WsSendBinary(ws_handle, frame);
	}
	std::lock_guard<std::mutex> lk(outbox_mutex);
	return PushOutboxLocked(std::move(frame), reliable);
}

void ClientSession::WsCloseSocket() {
	if (ws_handle > 0) {
		EMSCRIPTEN_WEBSOCKET_T s = ws_handle;
		ws_handle = 0;
		emscripten_websocket_close(s, 1000, "");
		emscripten_websocket_delete(s);
	}
}

void ClientSession::WsStartAttempt() {
	if (!emscripten_websocket_is_supported()) {
		PushNotice("WebSockets are not supported in this browser");
		active.store(false);
		SetStateAndNotify(ConnectionState::DISCONNECTED);
		return;
	}

	WsCloseSocket();
	ws_conn.accum.Reset();
	ws_conn.accum.SetMaxFrameBytes(HARD_MAX_FRAME_BYTES);
	ws_conn.hb_sent_times.clear();
	ws_conn.sent_hello = false;
	ws_conn.handshake_done = false;
	ws_conn.allow_reconnect = true;
	ws_waiting_reconnect = false;
	ws_conn.heartbeat_ms = DEFAULT_HEARTBEAT_MS;
	ws_conn.read_timeout_ms = disable_keepalive ? 0 : DEFAULT_READ_TIMEOUT_MS;
	ws_connect_started = std::chrono::steady_clock::now();
	ws_conn.last_rx = ws_connect_started;
	ws_conn.last_hb_tx = ws_connect_started;
	ping_ms.store(-1);

	SetStateAndNotify(ConnectionState::CONNECTING);

	const bool page_https = EM_ASM_INT({
		return (typeof location !== 'undefined' && location.protocol === 'https:') ? 1 : 0;
	}) != 0;
	const bool is_local = IsPrivateOrLocalHost(target_addr.host);
	// Default scheme-less public hosts to wss:// even on http:// dev pages.
	const bool use_wss = target_addr.has_scheme
		? target_addr.use_tls
		: (!is_local);
	if (page_https && !use_wss && !is_local) {
		PushNotice("Warning: browsers block plaintext ws:// from https:// pages (use wss://).");
	}
	std::string host_part = (target_addr.is_ipv6_literal || target_addr.host.find(':') != std::string::npos)
		? ("[" + target_addr.host + "]")
		: target_addr.host;
	const uint16_t effective_port = (!target_addr.has_scheme && !target_addr.has_explicit_port)
		? (use_wss ? 443 : target_addr.port)
		: target_addr.port;
	const bool is_default_port = (!use_wss && effective_port == 80) || (use_wss && effective_port == 443);
	std::string url = (use_wss ? "wss://" : "ws://") + host_part
		+ (is_default_port ? std::string() : (":" + std::to_string(effective_port)))
		+ target_addr.path;
	ws_last_url = url;
	Output::Debug("[MP][WS] Connecting to {}", url);

	EmscriptenWebSocketCreateAttributes attrs;
	emscripten_websocket_init_create_attributes(&attrs);
	attrs.url = url.c_str();
	attrs.protocols = nullptr;
	attrs.createOnMainThread = EM_TRUE;

	ws_handle = emscripten_websocket_new(&attrs);
	if (ws_handle <= 0) {
		EMSCRIPTEN_WEBSOCKET_T err_code = ws_handle;
		ws_handle = 0;
		WsHandleDisconnect("Failed to create WebSocket (" + url + ", err=" + std::to_string(err_code) + ")");
		return;
	}

	emscripten_websocket_set_onopen_callback(ws_handle, this, &ClientSession::OnWsOpen);
	emscripten_websocket_set_onmessage_callback(ws_handle, this, &ClientSession::OnWsMessage);
	emscripten_websocket_set_onerror_callback(ws_handle, this, &ClientSession::OnWsError);
	emscripten_websocket_set_onclose_callback(ws_handle, this, &ClientSession::OnWsClose);
}

void ClientSession::WsHandleDisconnect(std::string notice) {
	WsResetConnState();

	if (probe_only_mode || !ws_conn.allow_reconnect) {
		active.store(false);
		ws_waiting_reconnect = false;
		SetStateAndNotify(ConnectionState::DISCONNECTED, probe_only_mode ? std::move(notice) : std::string());
		return;
	}
	if (stop_requested.load() || !active.load()) {
		ws_waiting_reconnect = false;
		SetStateAndNotify(ConnectionState::DISCONNECTED);
		return;
	}
	if (ws_conn.reconnect_attempts >= MAX_AUTO_RECONNECTS) {
		active.store(false);
		ws_waiting_reconnect = false;
		SetStateAndNotify(ConnectionState::DISCONNECTED, "Stopped reconnecting after repeated failures.");
		return;
	}

	ws_waiting_reconnect = true;
	ws_reconnect_at = std::chrono::steady_clock::now() + ComputeBackoffMs(ws_conn.reconnect_attempts++);
	SetStateAndNotify(ConnectionState::RECONNECT_WAIT, ws_conn.reported_reconnect_notice ? std::string() : std::move(notice));
	ws_conn.reported_reconnect_notice = true;
}

EM_BOOL ClientSession::OnWsOpen(int, const EmscriptenWebSocketOpenEvent* ev, void* userData) {
	auto* self = static_cast<ClientSession*>(userData);
	if (!self || !self->active.load() || ev->socket != self->ws_handle) return EM_TRUE;
	self->ws_conn.last_rx = std::chrono::steady_clock::now();
	self->SetStateAndNotify(ConnectionState::HANDSHAKING);
	WsSendBinary(self->ws_handle, BuildFrame(Opcode::C2S_SERVER_PROBE, {}));
	return EM_TRUE;
}

EM_BOOL ClientSession::OnWsMessage(int, const EmscriptenWebSocketMessageEvent* ev, void* userData) {
	auto* self = static_cast<ClientSession*>(userData);
	if (!self || !self->active.load() || ev->socket != self->ws_handle) return EM_TRUE;
	if (ev->isText || !ev->data || ev->numBytes == 0) return EM_TRUE;

	auto now = std::chrono::steady_clock::now();
	self->ws_conn.last_rx = now;

	std::vector<DecodedFrame> frames;
	if (self->ws_conn.accum.Feed(ev->data, static_cast<size_t>(ev->numBytes), frames) == FrameAccumulator::Status::ProtocolError) {
		self->ws_conn.allow_reconnect = false;
		self->PushNotice("Protocol error: oversized frame");
		self->WsHandleDisconnect({});
		return EM_TRUE;
	}

	const bool was_done = self->ws_conn.handshake_done;
	std::vector<std::vector<uint8_t>> immediate;
	const bool ok = self->ProcessDecodedFrames(frames, now, self->disable_keepalive, self->probe_only_mode, self->ws_conn, immediate);
	if (self->ws_handle > 0) {
		for (auto& im : immediate) WsSendBinary(self->ws_handle, im);
		if (!was_done && self->ws_conn.handshake_done) self->WsFlushQueued();
	}
	if (!ok) self->WsHandleDisconnect({});
	return EM_TRUE;
}

EM_BOOL ClientSession::OnWsError(int, const EmscriptenWebSocketErrorEvent* ev, void* userData) {
	auto* self = static_cast<ClientSession*>(userData);
	if (!self || !ev || ev->socket != self->ws_handle) return EM_TRUE;
	Output::Warning("[MP][WS] Socket error on {}", self->ws_last_url);
	return EM_TRUE;
}

EM_BOOL ClientSession::OnWsClose(int, const EmscriptenWebSocketCloseEvent* ev, void* userData) {
	auto* self = static_cast<ClientSession*>(userData);
	if (!self || ev->socket != self->ws_handle) return EM_TRUE;
	self->ws_handle = 0;
	emscripten_websocket_delete(ev->socket);
	// 1001 = Going Away (relay restart) => reconnect with backoff; 1008 / 4000..4999 => stop.
	if (ev->code == 1008 || (ev->code >= 4000 && ev->code <= 4999)) {
		self->ws_conn.allow_reconnect = false;
	}
	std::string msg;
	if (ev->reason[0]) {
		msg = std::string(ev->reason) + " (code " + std::to_string(ev->code) + ")";
	} else {
		msg = "WS closed (" + self->ws_last_url + ", code " + std::to_string(ev->code) + ")";
	}
	self->WsHandleDisconnect(std::move(msg));
	return EM_TRUE;
}

void ClientSession::WsPoll() {
	if (stop_requested.load() || !active.load()) return;

	auto now = std::chrono::steady_clock::now();
	if (ws_waiting_reconnect) {
		if (now >= ws_reconnect_at) WsStartAttempt();
		return;
	}
	if (ws_handle <= 0) return;

	if (!ws_conn.handshake_done) {
		if (now - ws_connect_started >= std::chrono::seconds(30)) WsHandleDisconnect("Connection timed out");
		return;
	}

	if (ws_conn.heartbeat_ms > 0 &&
		(keepalive_requested.exchange(false) || now - ws_conn.last_hb_tx >= std::chrono::milliseconds(ws_conn.heartbeat_ms))) {
		WsSendBinary(ws_handle, MakeHeartbeatFrame(ws_conn, now));
		ws_conn.last_hb_tx = now;
	}

	if (ws_conn.read_timeout_ms > 0 && now - ws_conn.last_rx >= std::chrono::milliseconds(ws_conn.read_timeout_ms)) {
		PushNotice("Connection timed out");
		WsHandleDisconnect({});
	}
}

} // namespace Multiplayer

#endif // __EMSCRIPTEN__
