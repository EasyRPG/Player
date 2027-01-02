#ifndef EP_ENABLE_MULTIPLAYER

#include "multiplayer/client_session.h"

namespace Multiplayer {

ClientSession::~ClientSession() = default;

void ClientSession::Configure(NetAddress, std::string, std::string, uint32_t, bool, bool) {}
void ClientSession::SetDisplayName(std::string) {}
void ClientSession::SetClientCaps(uint32_t) {}
void ClientSession::SetPassword(std::string) {}
void ClientSession::SetReconnectToken(std::string) {}
void ClientSession::SetHostToken(std::string) {}
void ClientSession::ClearTokens() {}

void ClientSession::Connect() {
	active.store(false);
	ping_ms.store(-1);
	state.store(ConnectionState::DISCONNECTED);
	ClientEvent ev;
	ev.kind = ClientEvent::Kind::StateChanged;
	ev.state = ConnectionState::DISCONNECTED;
	ev.text = "Multiplayer networking is disabled in this build.";
	inbox.push_back(std::move(ev));
}

void ClientSession::Disconnect(bool) {
	active.store(false);
	ping_ms.store(-1);
	state.store(ConnectionState::DISCONNECTED);
	inbox.clear();
}

bool ClientSession::EnqueueSend(Opcode, std::vector<uint8_t>, bool) {
	return false;
}

void ClientSession::DrainEvents(std::vector<ClientEvent>& out_events) {
	out_events.clear();
	while (!inbox.empty()) {
		out_events.push_back(std::move(inbox.front()));
		inbox.pop_front();
	}
}

void ClientSession::RequestKeepaliveCheck() {}

} // namespace Multiplayer

#endif
