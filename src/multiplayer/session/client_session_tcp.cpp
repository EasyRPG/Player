#ifndef __EMSCRIPTEN__

#include "multiplayer/client_session.h"
#include <algorithm>
#include <cstring>

namespace Multiplayer {

void ClientSession::Connect() {
	Disconnect(false);

	wakeup.Init();
	flush_on_stop.store(false);
	keepalive_requested.store(false);
	stop_requested.store(false);
	active.store(true);
	ping_ms.store(-1);
	negotiated_max_frame.store(HARD_MAX_FRAME_BYTES);
	io_thread = std::thread(&ClientSession::IoLoop, this);
}

void ClientSession::Disconnect(bool flush_reliable) {
	flush_on_stop.store(flush_reliable);
	active.store(false);
	stop_requested.store(true);
	wakeup.Notify();
	if (io_thread.joinable()) io_thread.join();
	wakeup.Close();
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
	ping_ms.store(-1);
	state.store(ConnectionState::DISCONNECTED);
}

bool ClientSession::EnqueueSend(Opcode op, std::vector<uint8_t> payload, bool reliable) {
	if (!active.load()) return false;
	auto frame = BuildFrame(op, payload, negotiated_max_frame.load());
	if (frame.empty()) return false;
	{
		std::lock_guard<std::mutex> lk(outbox_mutex);
		if (!PushOutboxLocked(std::move(frame), reliable)) return false;
	}
	wakeup.Notify();
	return true;
}

void ClientSession::WaitWithWakeup(std::chrono::milliseconds duration) {
	auto deadline = std::chrono::steady_clock::now() + duration;
	while (!stop_requested.load() && active.load()) {
		auto now = std::chrono::steady_clock::now();
		if (now >= deadline) break;
		int wait_ms = static_cast<int>(std::min<int64_t>(
			250, std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count()));
		if (wakeup.IsValid()) {
			PollItem pfd{wakeup.WaitSocket(), true, false};
			int pr = PollSockets(&pfd, 1, std::max(1, wait_ms));
			if (pr > 0 && pfd.rev_read) wakeup.Drain();
		} else {
			std::this_thread::sleep_for(std::chrono::milliseconds(std::min(wait_ms, 50)));
		}
	}
}

bool ClientSession::FlushOutbox(NativeSocket sock, std::deque<std::vector<uint8_t>>& pending_writes, bool handshake_done) {
	{
		std::lock_guard<std::mutex> lk(outbox_mutex);
		// Hold app frames until S2C_WELCOME so pre-handshake packets never get dropped or sent early.
		if (handshake_done) {
			// Single FIFO drain preserves strict causal order across ACTOR_STATE, FACING, SPEED, MOVE, JUMP.
			while (!outbox.empty() && pending_writes.size() < MAX_OUTBOUND_FRAMES * 2) {
				OutboxItem item = std::move(outbox.front());
				outbox.pop_front();
				if (item.reliable) --outbox_reliable_count;
				else --outbox_ephemeral_count;
				pending_writes.push_back(std::move(item.frame));
			}
		}
	}
	return FlushOutboundQueue(sock, pending_writes, true);
}

void ClientSession::IoLoop() {
	using clock = std::chrono::steady_clock;
	bool reported_reconnect_notice = false;
	int attempts = 0;

	while (!stop_requested.load() && active.load()) {
		NetAddress addr;
		bool no_hb = false;
		bool probe_only = false;
		{
			std::lock_guard<std::mutex> lk(config_mutex);
			addr = target_addr;
			no_hb = disable_keepalive;
			probe_only = probe_only_mode;
		}

		if (addr.has_scheme) {
			active.store(false);
			SetStateAndNotify(ConnectionState::DISCONNECTED, "ws(s):// and http(s):// URLs are only supported in Web builds; use host:port.");
			break;
		}

		ping_ms.store(-1);
		SetStateAndNotify(ConnectionState::CONNECTING);
		std::string conn_err;
		NativeSocket sock = ConnectTcpWithTimeout(addr, std::chrono::milliseconds(6000), stop_requested, conn_err);
		if (stop_requested.load() || !active.load()) {
			if (sock != INVALID_NATIVE_SOCKET) CloseSocket(sock);
			break;
		}

		if (sock == INVALID_NATIVE_SOCKET) {
			if (probe_only) {
				active.store(false);
				SetStateAndNotify(ConnectionState::DISCONNECTED, conn_err);
				break;
			}
			if (attempts >= MAX_AUTO_RECONNECTS) {
				active.store(false);
				SetStateAndNotify(ConnectionState::DISCONNECTED, "Stopped reconnecting after repeated failures: " + conn_err);
				break;
			}
			SetStateAndNotify(ConnectionState::RECONNECT_WAIT, reported_reconnect_notice ? std::string() : conn_err);
			reported_reconnect_notice = true;
			WaitWithWakeup(ComputeBackoffMs(attempts++));
			continue;
		}

		SetStateAndNotify(ConnectionState::HANDSHAKING);
		std::deque<std::vector<uint8_t>> pending_writes;
		pending_writes.push_back(BuildFrame(Opcode::C2S_SERVER_PROBE, {}));

		SessionConnState conn;
		conn.heartbeat_ms = DEFAULT_HEARTBEAT_MS;
		conn.read_timeout_ms = no_hb ? 0 : DEFAULT_READ_TIMEOUT_MS;
		conn.reported_reconnect_notice = reported_reconnect_notice;
		conn.reconnect_attempts = attempts;
		auto connect_started = clock::now();
		conn.last_rx = connect_started;
		conn.last_hb_tx = connect_started;
		bool checked_first_bytes = false;

		uint8_t rx_buf[4096];
		while (!stop_requested.load() && active.load()) {
			auto now = clock::now();

			if (!conn.handshake_done && now - connect_started >= std::chrono::seconds(30)) {
				PushNotice("Handshake timed out");
				break;
			}
			if (conn.handshake_done && conn.heartbeat_ms > 0 &&
				(keepalive_requested.exchange(false) || now - conn.last_hb_tx >= std::chrono::milliseconds(conn.heartbeat_ms))) {
				pending_writes.push_back(MakeHeartbeatFrame(conn, now));
				conn.last_hb_tx = now;
			}

			if (!FlushOutbox(sock, pending_writes, conn.handshake_done)) break;

			if (conn.read_timeout_ms > 0 && now - conn.last_rx >= std::chrono::milliseconds(conn.read_timeout_ms)) {
				PushNotice("Connection timed out");
				break;
			}

			bool want_write = !pending_writes.empty();
			if (conn.handshake_done && !want_write) {
				std::lock_guard<std::mutex> lk(outbox_mutex);
				want_write = !outbox.empty();
			}
			PollItem pfds[2] = {{sock, true, want_write}, {wakeup.WaitSocket(), true, false}};
			const size_t nfds = wakeup.IsValid() ? 2u : 1u;
			int pr = PollSockets(pfds, nfds, 250);
			if (pr < 0) {
				if (IsInterrupted(LastSocketError())) continue;
				break;
			}
			if (nfds == 2 && pfds[1].rev_read) wakeup.Drain();
			if (pr == 0) continue;

			// ALWAYS drain rev_read BEFORE checking rev_err so S2C_REJECT arriving with POLLHUP is read.
			if (pfds[0].rev_read) {
				int n = RecvSocket(sock, rx_buf, sizeof(rx_buf));
				if (n <= 0) {
					if (n < 0 && IsWouldBlock(LastSocketError())) continue;
					break;
				}
				if (!checked_first_bytes) {
					checked_first_bytes = true;
					if (n >= 5 && std::memcmp(rx_buf, "HTTP/", 5) == 0) {
						conn.allow_reconnect = false;
						PushNotice("Endpoint responded with HTTP instead of EasyRPG binary TCP.");
						break;
					}
					if (rx_buf[0] == 0x15) {
						conn.allow_reconnect = false;
						PushNotice("Endpoint responded with TLS alert (use Web build for wss:// or plaintext TCP port).");
						break;
					}
				}

				conn.last_rx = clock::now();
				std::vector<DecodedFrame> frames;
				if (conn.accum.Feed(rx_buf, static_cast<size_t>(n), frames) == FrameAccumulator::Status::ProtocolError) {
					conn.allow_reconnect = false;
					PushNotice("Protocol error: oversized frame");
					break;
				}

				std::vector<std::vector<uint8_t>> immediate;
				const bool ok = ProcessDecodedFrames(frames, conn.last_rx, no_hb, probe_only, conn, immediate);
				for (auto& im : immediate) pending_writes.push_back(std::move(im));
				reported_reconnect_notice = conn.reported_reconnect_notice;
				attempts = conn.reconnect_attempts;
				if (!ok) break;
			}
			if (pfds[0].rev_err) break;
		}

		// Brief reliable flush on graceful Disconnect(true) so leave frames reach the relay.
		if (flush_on_stop.load() && conn.handshake_done) {
			std::lock_guard<std::mutex> lk(outbox_mutex);
			while (!outbox.empty()) {
				OutboxItem item = std::move(outbox.front());
				outbox.pop_front();
				if (item.reliable) {
					--outbox_reliable_count;
					pending_writes.push_back(std::move(item.frame));
				} else {
					--outbox_ephemeral_count;
				}
			}
			FlushOutboundQueue(sock, pending_writes, true);
		}

		ShutdownSocket(sock);
		CloseSocket(sock);
		ping_ms.store(-1);

		if (probe_only || !conn.allow_reconnect) {
			active.store(false);
			SetStateAndNotify(ConnectionState::DISCONNECTED);
			break;
		}
		if (stop_requested.load() || !active.load()) {
			SetStateAndNotify(ConnectionState::DISCONNECTED);
			break;
		}
		if (attempts >= MAX_AUTO_RECONNECTS) {
			active.store(false);
			SetStateAndNotify(ConnectionState::DISCONNECTED, "Stopped reconnecting after repeated failures.");
			break;
		}

		SetStateAndNotify(ConnectionState::RECONNECT_WAIT);
		WaitWithWakeup(ComputeBackoffMs(attempts++));
	}
}

} // namespace Multiplayer

#endif // __EMSCRIPTEN__
