#include "multiplayer/client_session.h"
#include <algorithm>
#include <iterator>

namespace Multiplayer {

ClientSession::~ClientSession() {
	Disconnect(false);
}

void ClientSession::Configure(NetAddress addr, std::string pwd, std::string name, uint32_t caps, bool no_hb, bool probe_only) {
	std::lock_guard<std::mutex> lk(config_mutex);
	target_addr = std::move(addr);
	server_password = std::move(pwd);
	display_name = std::move(name);
	client_caps = caps & ALL_CLIENT_CAPS;
	disable_keepalive = no_hb;
	probe_only_mode = probe_only;
}

void ClientSession::SetDisplayName(std::string name) {
	std::lock_guard<std::mutex> lk(config_mutex);
	display_name = std::move(name);
}

void ClientSession::SetClientCaps(uint32_t caps) {
	std::lock_guard<std::mutex> lk(config_mutex);
	client_caps = caps & ALL_CLIENT_CAPS;
}

void ClientSession::SetPassword(std::string password) {
	std::lock_guard<std::mutex> lk(config_mutex);
	server_password = std::move(password);
}

void ClientSession::SetReconnectToken(std::string token) {
	std::lock_guard<std::mutex> lk(config_mutex);
	reconnect_token = std::move(token);
}

void ClientSession::SetHostToken(std::string token) {
	std::lock_guard<std::mutex> lk(config_mutex);
	host_token = std::move(token);
}

void ClientSession::ClearTokens() {
	std::lock_guard<std::mutex> lk(config_mutex);
	reconnect_token.clear();
	host_token.clear();
}

bool ClientSession::PushOutboxLocked(std::vector<uint8_t> frame, bool reliable) {
	if (reliable) {
		if (outbox_reliable_count >= MAX_OUTBOUND_FRAMES) return false;
		outbox.push_back({std::move(frame), true});
		++outbox_reliable_count;
		return true;
	}
	if (outbox_ephemeral_count >= MAX_OUTBOUND_FRAMES) {
		auto it = std::find_if(outbox.begin(), outbox.end(), [](const OutboxItem& item) {
			return !item.reliable;
		});
		if (it != outbox.end()) {
			outbox.erase(it);
			--outbox_ephemeral_count;
		}
	}
	outbox.push_back({std::move(frame), false});
	++outbox_ephemeral_count;
	return true;
}

void ClientSession::ClearOutboxLocked() {
	outbox.clear();
	outbox_reliable_count = 0;
	outbox_ephemeral_count = 0;
}

void ClientSession::RequestKeepaliveCheck() {
	keepalive_requested.store(true);
#ifndef __EMSCRIPTEN__
	wakeup.Notify();
#endif
}

std::chrono::milliseconds ClientSession::ComputeBackoffMs(int attempt) {
	int clamped = std::clamp(attempt, 0, 6);
	int base_ms = std::min(30000, 3000 * (1 << clamped));
	int jitter = (attempt * 373) % 750;
	return std::chrono::milliseconds(base_ms + jitter);
}

void ClientSession::DrainEvents(std::vector<ClientEvent>& out_events) {
#ifdef __EMSCRIPTEN__
	WsPoll();
#endif
	out_events.clear();
	std::lock_guard<std::mutex> lk(inbox_mutex);
	out_events.reserve(inbox.size());
	while (!inbox.empty()) {
		out_events.push_back(std::move(inbox.front()));
		inbox.pop_front();
	}
}

void ClientSession::PushEvent(ClientEvent ev) {
	std::lock_guard<std::mutex> lk(inbox_mutex);
	if (inbox.size() >= MAX_INBOX_EVENTS) {
		auto is_droppable = [](const ClientEvent& e) {
			if (e.kind != ClientEvent::Kind::Frame) return false;
			auto op = e.frame.opcode;
			return op == Opcode::S2C_PLAYER_MOVE || op == Opcode::S2C_PLAYER_FACING
				|| op == Opcode::S2C_PLAYER_SE || op == Opcode::S2C_PLAYER_FLASH;
		};
		auto it = std::find_if(inbox.begin(), inbox.end(), is_droppable);
		if (it != inbox.end()) {
			inbox.erase(it);
		} else if (is_droppable(ev)) {
			return;
		}
		// Never evict lifecycle/control events (WELCOME, REJECT, LOBBY_INFO, ROOM_ENTER, PLAYER_JOIN, ROOM_READY, ERROR, RPC_RESULT).
	}
	inbox.push_back(std::move(ev));
}

void ClientSession::SetStateAndNotify(ConnectionState s, std::string notice) {
	state.store(s);
	ClientEvent ev;
	ev.kind = ClientEvent::Kind::StateChanged;
	ev.state = s;
	ev.text = std::move(notice);
	PushEvent(std::move(ev));
}

void ClientSession::PushNotice(std::string text) {
	ClientEvent ev;
	ev.kind = ClientEvent::Kind::SystemNotice;
	ev.text = std::move(text);
	PushEvent(std::move(ev));
}

std::vector<uint8_t> ClientSession::BuildHelloFrame(
	const std::string& pwd, const std::string& dname, uint32_t caps,
	const std::string& reconnect_tok, const std::string& host_tok)
{
	BinaryWriter w;
	MsgHello hello;
	hello.protocol_version = PROTOCOL_VERSION;
	hello.protocol_features = ALL_PROTOCOL_FEATURES;
	hello.password = pwd;
	hello.display_name = TruncateUtf8Bytes(dname, MAX_DISPLAY_NAME_BYTES);
	hello.client_caps = caps & ALL_CLIENT_CAPS;
	hello.reconnect_token = reconnect_tok;
	hello.host_token = host_tok;
	if (!EncodeHello(w, hello)) return {};
	return BuildFrame(Opcode::C2S_HELLO, w.Data());
}

std::vector<uint8_t> ClientSession::MakeHeartbeatFrame(
	SessionConnState& conn,
	std::chrono::steady_clock::time_point now)
{
	uint32_t seq = conn.hb_seq++;
	conn.hb_sent_times[seq] = now;
	if (conn.hb_sent_times.size() > 16) conn.hb_sent_times.erase(conn.hb_sent_times.begin());
	BinaryWriter w;
	w.WriteU32(seq);
	return BuildFrame(Opcode::C2S_HEARTBEAT, w.Data());
}

ClientSession::ControlFrameResult ClientSession::HandleControlFrame(
	const DecodedFrame& f,
	std::chrono::steady_clock::time_point rx_time,
	bool no_read_timeout,
	bool probe_only,
	SessionConnState& conn,
	std::vector<std::vector<uint8_t>>& out_immediate)
{
	if (f.opcode == Opcode::S2C_HEARTBEAT) {
		BinaryReader hr(f.payload.data(), f.payload.size());
		uint32_t seq = 0;
		if (hr.ReadU32(seq) && hr.AtEnd()) {
			auto it = conn.hb_sent_times.find(seq);
			if (it != conn.hb_sent_times.end()) {
				int sample_ms = static_cast<int>(
					std::chrono::duration_cast<std::chrono::milliseconds>(rx_time - it->second).count());
				conn.hb_sent_times.erase(conn.hb_sent_times.begin(), std::next(it));
				int prev = ping_ms.load();
				int smoothed = (prev < 0) ? sample_ms : ((prev * 3 + sample_ms) / 4);
				ping_ms.store(std::max(0, smoothed));
			}
		}
		return ControlFrameResult::Handled;
	}
	if (f.opcode == Opcode::S2C_SERVER_INFO) {
		BinaryReader r(f.payload.data(), f.payload.size());
		MsgServerInfo info;
		if (!DecodeServerInfo(r, info)) return ControlFrameResult::Fatal;
		ClientEvent ev;
		ev.kind = ClientEvent::Kind::ServerInfo;
		ev.server_info = info;
		PushEvent(std::move(ev));
		if (probe_only) {
			conn.allow_reconnect = false;
			return ControlFrameResult::Fatal;
		}
		if (info.protocol_version != PROTOCOL_VERSION) {
			conn.allow_reconnect = false;
			PushNotice("Protocol version mismatch (server v" + std::to_string(info.protocol_version)
				+ ", client v" + std::to_string(PROTOCOL_VERSION) + ")");
			return ControlFrameResult::Fatal;
		}
		if (!conn.handshake_done && !conn.sent_hello) {
			std::string pwd, dname, rtok, htok;
			uint32_t caps = 0;
			{
				std::lock_guard<std::mutex> lk(config_mutex);
				pwd = server_password;
				dname = display_name;
				caps = client_caps;
				rtok = reconnect_token;
				htok = host_token;
			}
			if (info.requires_password && pwd.empty()) {
				conn.allow_reconnect = false;
				PushNotice("Password required. Use /join <host> <password> or open Multiplayer (/mp).");
				return ControlFrameResult::Fatal;
			}
			auto hello = BuildHelloFrame(pwd, dname, caps, rtok, htok);
			if (hello.empty()) {
				conn.allow_reconnect = false;
				PushNotice("Failed to encode C2S_HELLO (invalid nickname or password encoding).");
				return ControlFrameResult::Fatal;
			}
			conn.sent_hello = true;
			out_immediate.push_back(std::move(hello));
		}
		return ControlFrameResult::Handled;
	}
	if (f.opcode == Opcode::S2C_WELCOME) {
		BinaryReader r(f.payload.data(), f.payload.size());
		MsgWelcome w;
		if (!DecodeWelcome(r, w)) return ControlFrameResult::Fatal;
		// Always honor server heartbeat_ms even if disable_keepalive turns off read-timeout disconnects.
		conn.heartbeat_ms = (w.heartbeat_ms == 0) ? 0u : std::clamp<uint32_t>(w.heartbeat_ms, 1000u, 60000u);
		if (!no_read_timeout) {
			conn.read_timeout_ms = (w.read_timeout_ms == 0) ? 0u
				: std::clamp<uint32_t>(w.read_timeout_ms, std::max<uint32_t>(conn.heartbeat_ms * 2u, 2000u), 120000u);
		} else {
			conn.read_timeout_ms = 0;
		}
		const uint32_t max_fb = (w.max_frame_bytes == 0 || w.max_frame_bytes > HARD_MAX_FRAME_BYTES)
			? HARD_MAX_FRAME_BYTES : std::max<uint32_t>(64u, w.max_frame_bytes);
		negotiated_max_frame.store(max_fb);
		conn.accum.SetMaxFrameBytes(max_fb);
		if (!w.reconnect_token.empty()) {
			std::lock_guard<std::mutex> lk(config_mutex);
			reconnect_token = w.reconnect_token;
		}
		conn.handshake_done = true;
		conn.reported_reconnect_notice = false;
		conn.reconnect_attempts = 0;
		conn.last_hb_tx = rx_time;
		if (conn.heartbeat_ms > 0) out_immediate.push_back(MakeHeartbeatFrame(conn, conn.last_hb_tx));
		SetStateAndNotify(ConnectionState::CONNECTED);
		ClientEvent ev;
		ev.kind = ClientEvent::Kind::Frame;
		ev.frame.opcode = Opcode::S2C_WELCOME;
		ev.welcome = std::move(w);
		PushEvent(std::move(ev));
		return ControlFrameResult::Handled;
	}
	if (f.opcode == Opcode::S2C_REJECT) {
		BinaryReader r(f.payload.data(), f.payload.size());
		MsgReject rej;
		if (DecodeReject(r, rej)) {
			conn.allow_reconnect = (rej.reconnect_allowed != 0);
			ClientEvent ev;
			ev.kind = ClientEvent::Kind::Rejected;
			ev.reject_reason = static_cast<RejectReason>(rej.reason_code);
			ev.text = rej.message;
			PushEvent(std::move(ev));
			PushNotice("!! " + rej.message);
		}
		return ControlFrameResult::Fatal;
	}
	return ControlFrameResult::NotControl;
}

bool ClientSession::ProcessDecodedFrames(
	std::vector<DecodedFrame>& frames,
	std::chrono::steady_clock::time_point rx_time,
	bool no_read_timeout,
	bool probe_only,
	SessionConnState& conn,
	std::vector<std::vector<uint8_t>>& out_immediate)
{
	out_immediate.clear();
	for (auto& f : frames) {
		auto ctrl = HandleControlFrame(f, rx_time, no_read_timeout, probe_only, conn, out_immediate);
		if (ctrl == ControlFrameResult::Fatal) return false;
		if (ctrl == ControlFrameResult::Handled) continue;
		ClientEvent ev;
		ev.kind = ClientEvent::Kind::Frame;
		ev.frame = std::move(f);
		PushEvent(std::move(ev));
	}
	return true;
}

void FrameAccumulator::Reset() {
	if (buffer.capacity() > 32768u) std::vector<uint8_t>().swap(buffer);
	else buffer.clear();
	read_offset = 0;
}

void FrameAccumulator::SetMaxFrameBytes(uint32_t limit) {
	if (limit == 0 || limit > HARD_MAX_FRAME_BYTES) max_frame_bytes = HARD_MAX_FRAME_BYTES;
	else if (limit < 64u) max_frame_bytes = 64u;
	else max_frame_bytes = limit;
}

FrameAccumulator::Status FrameAccumulator::Feed(
	const uint8_t* data,
	size_t len,
	std::vector<DecodedFrame>& out_frames)
{
	if (data && len > 0) buffer.insert(buffer.end(), data, data + len);

	bool got_any = false;
	while (buffer.size() - read_offset >= FRAME_HEADER_BYTES) {
		const uint8_t* hdr = buffer.data() + read_offset;
		uint32_t payload_len = 0;
		BinaryReader(hdr, 4).ReadU32(payload_len);

		if (payload_len > max_frame_bytes) return Status::ProtocolError;
		size_t total_frame = FRAME_HEADER_BYTES + static_cast<size_t>(payload_len);
		if (buffer.size() - read_offset < total_frame) break;

		DecodedFrame frame;
		frame.opcode = static_cast<Opcode>(hdr[4]);
		const uint8_t* p = hdr + FRAME_HEADER_BYTES;
		frame.payload.assign(p, p + payload_len);
		out_frames.push_back(std::move(frame));

		read_offset += total_frame;
		got_any = true;
	}

	ConsumeBufferPrefix(buffer, read_offset);
	return got_any ? Status::FrameReady : Status::NeedMore;
}

} // namespace Multiplayer
