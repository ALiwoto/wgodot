/* wgodot-changes::file */
#ifndef ENET_REPAIR_H
#define ENET_REPAIR_H

#include "enet/enet.h"

/* One parity fragment repairs one missing data fragment in each group. */
#define ENET_REPAIR_GROUP_SIZE 8u
#define ENET_REPAIR_PARITY_BIT 0x80000000u

int enet_peer_send_repair(ENetPeer *peer, enet_uint8 channel, ENetPacket *packet, size_t fragmentLength);
enet_uint32 enet_repair_fragment_size(const ENetProtocol *command);
int enet_repair_receive(ENetPeer *peer, ENetIncomingCommand *incoming, const ENetProtocol *command, enet_uint32 fragmentLength);
void enet_repair_release(ENetPeer *peer, ENetIncomingCommand *incoming);

#endif
