// wgodot-changes::file
#include "enet_connection.h"

#include <cstring>

Error ENetConnection::set_socket_buffer_sizes(int p_receive_bytes, int p_send_bytes) {
	ERR_FAIL_NULL_V(host, ERR_UNCONFIGURED);
	ERR_FAIL_COND_V(p_receive_bytes <= 0 || p_send_bytes <= 0, ERR_INVALID_PARAMETER);
	if (enet_socket_set_option(host->socket, ENET_SOCKOPT_RCVBUF, p_receive_bytes) != 0 ||
			enet_socket_set_option(host->socket, ENET_SOCKOPT_SNDBUF, p_send_bytes) != 0) {
		return FAILED;
	}
	return OK;
}

int ENetConnection::get_socket_buffer_size(bool p_receive) const {
	ERR_FAIL_NULL_V(host, -1);
	int bytes = 0;
	return enet_socket_get_option(host->socket, p_receive ? ENET_SOCKOPT_RCVBUF : ENET_SOCKOPT_SNDBUF, &bytes) == 0 ? bytes : -1;
}

ENetConnection::EventType ENetConnection::poll_event(const Ref<ENetConnectionEvent> &p_event) {
	ERR_FAIL_COND_V(p_event.is_null(), EVENT_ERROR);
	p_event->peer.unref();
	p_event->packet.clear();
	p_event->channel = 0;
	p_event->data = 0;
	p_event->flags = 0;
	Event event;
	EventType result = service(0, event);
	p_event->peer = event.peer;
	p_event->channel = event.channel_id;
	p_event->data = event.data;
	if (event.packet) {
		p_event->flags = event.packet->flags;
		p_event->packet.resize(event.packet->dataLength);
		if (event.packet->dataLength) {
			memcpy(p_event->packet.ptrw(), event.packet->data, event.packet->dataLength);
		}
		enet_packet_destroy(event.packet);
	}
	return result;
}

Error ENetConnection::set_packet_limits(int p_mtu, int p_max_packet_size, int p_max_waiting_data) {
	ERR_FAIL_NULL_V(host, ERR_UNCONFIGURED);
	// Set limits after create_host, before accepting or connecting any peers.
	for (size_t i = 0; i < host->peerCount; i++) {
		if (host->peers[i].state != ENET_PEER_STATE_DISCONNECTED) {
			return ERR_ALREADY_IN_USE;
		}
	}
	if (p_mtu < ENET_PROTOCOL_MINIMUM_MTU || p_mtu > ENET_PROTOCOL_MAXIMUM_MTU ||
			p_max_packet_size < 1 || p_max_waiting_data < p_max_packet_size) {
		return ERR_INVALID_PARAMETER;
	}
	const int overhead = sizeof(ENetProtocolHeader) + sizeof(ENetProtocolSendFragment) + (host->checksum ? sizeof(enet_uint32) : 0);
	const int64_t fragment_bytes = p_mtu - overhead;
	if (((int64_t)p_max_packet_size + fragment_bytes - 1) / fragment_bytes > ENET_PROTOCOL_MAXIMUM_FRAGMENT_COUNT) {
		return ERR_INVALID_PARAMETER;
	}
	host->mtu = p_mtu;
	host->maximumPacketSize = p_max_packet_size;
	host->maximumWaitingData = p_max_waiting_data;
	return OK;
}
