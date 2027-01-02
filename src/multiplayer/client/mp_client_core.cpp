// Progressive scaffold: session lifecycle, lobby RPCs, and custom event bus follow.
#include "multiplayer/mp_client.h"

Multiplayer::ClientManager& MP() {
	static Multiplayer::ClientManager instance;
	return instance;
}

namespace Multiplayer {

ClientManager::~ClientManager() = default;

void CustomEventBus::ResetRoom() {
	channel_queues.clear();
	channel_lru.clear();
	room_kv.clear();
	pending_kv.clear();
}

void CustomEventBus::ClearPendingKV() {
	pending_kv.clear();
}

// TODO(client): implement lobby management, typed RPCs, policy clamping, and /cmd handling.

} // namespace Multiplayer
