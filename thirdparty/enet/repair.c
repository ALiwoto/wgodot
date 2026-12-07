/* wgodot-changes::file */
#include <string.h>
#define ENET_BUILDING_LIB 1
#include "enet/repair.h"
#include "enet/trace.h"
#include "enet/utility.h"

static void xor_bytes(enet_uint8 *destination, const enet_uint8 *source, size_t length)
{
    size_t index;
    for (index = 0; index < length; ++index)
        destination[index] ^= source[index];
}

static int append_fragment(ENetList *fragments, ENetPacket *packet, const ENetProtocol *command,
    enet_uint32 number, enet_uint32 wireOffset, enet_uint32 bufferOffset, enet_uint16 length)
{
    ENetOutgoingCommand *fragment = (ENetOutgoingCommand *)enet_malloc(sizeof(ENetOutgoingCommand));
    if (!fragment)
        return -1;
    fragment->packet = packet;
    fragment->fragmentOffset = bufferOffset;
    fragment->fragmentLength = length;
    fragment->command = *command;
    fragment->command.sendFragment.fragmentNumber = ENET_HOST_TO_NET_32(number);
    fragment->command.sendFragment.fragmentOffset = ENET_HOST_TO_NET_32(wireOffset);
    fragment->command.sendFragment.dataLength = ENET_HOST_TO_NET_16(length);
    enet_list_insert(enet_list_end(fragments), fragment);
    return 0;
}

int enet_peer_send_repair(ENetPeer *peer, enet_uint8 channel, ENetPacket *packet, size_t fragmentLength)
{
    enet_uint32 count = (enet_uint32)((packet->dataLength + fragmentLength - 1) / fragmentLength);
    enet_uint32 groups = (count + ENET_REPAIR_GROUP_SIZE - 1) / ENET_REPAIR_GROUP_SIZE;
    enet_uint32 index;
    ENetProtocol command = {0};
    ENetPacket *parity;
    ENetList fragments;
    if (count > ENET_PROTOCOL_MAXIMUM_FRAGMENT_COUNT)
        return -1;
    parity = enet_packet_create(NULL, groups * fragmentLength, 0);
    if (!parity)
        return -1;
    memset(parity->data, 0, parity->dataLength);
    enet_list_clear(&fragments);
    command.header.command = ENET_PROTOCOL_COMMAND_SEND_REPAIR_FRAGMENT;
    command.header.channelID = channel;
    command.sendFragment.startSequenceNumber = ENET_HOST_TO_NET_16(peer->channels[channel].outgoingUnreliableSequenceNumber + 1);
    command.sendFragment.fragmentCount = ENET_HOST_TO_NET_32(count);
    command.sendFragment.totalLength = ENET_HOST_TO_NET_32(packet->dataLength);
    for (index = 0; index < count; ++index)
    {
        enet_uint32 offset = (enet_uint32)(index * fragmentLength);
        enet_uint16 length = (enet_uint16)ENET_MIN(fragmentLength, packet->dataLength - offset);
        enet_uint32 group = index / ENET_REPAIR_GROUP_SIZE;
        xor_bytes(parity->data + group * fragmentLength, packet->data + offset, length);
        if (append_fragment(&fragments, packet, &command, index, offset, offset, length) < 0)
            goto failure;
        if ((index + 1) % ENET_REPAIR_GROUP_SIZE == 0 || index + 1 == count)
        {
            if (append_fragment(&fragments, parity, &command, ENET_REPAIR_PARITY_BIT | group,
                (enet_uint32)(group * ENET_REPAIR_GROUP_SIZE * fragmentLength),
                (enet_uint32)(group * fragmentLength), (enet_uint16)fragmentLength) < 0)
                goto failure;
        }
    }
    packet->referenceCount += count;
    parity->referenceCount = groups;
    while (!enet_list_empty(&fragments))
    {
        ENetOutgoingCommand *fragment = (ENetOutgoingCommand *)enet_list_remove(enet_list_begin(&fragments));
        enet_peer_setup_outgoing_command(peer, fragment);
    }
    return 0;

failure:
    while (!enet_list_empty(&fragments))
        enet_free(enet_list_remove(enet_list_begin(&fragments)));
    enet_packet_destroy(parity);
    return -1;
}

enet_uint32 enet_repair_fragment_size(const ENetProtocol *command)
{
    enet_uint32 number = ENET_NET_TO_HOST_32(command->sendFragment.fragmentNumber);
    enet_uint32 count = ENET_NET_TO_HOST_32(command->sendFragment.fragmentCount);
    enet_uint32 offset = ENET_NET_TO_HOST_32(command->sendFragment.fragmentOffset);
    enet_uint32 total = ENET_NET_TO_HOST_32(command->sendFragment.totalLength);
    enet_uint32 length = ENET_NET_TO_HOST_16(command->sendFragment.dataLength);
    int parity = (number & ENET_REPAIR_PARITY_BIT) != 0;
    enet_uint32 index = number & ~ENET_REPAIR_PARITY_BIT;
    enet_uint32 size = parity || index == 0 ? length : offset / index;
    if (!size || size > ENET_PROTOCOL_MAXIMUM_MTU || count < 2 ||
        count > ENET_PROTOCOL_MAXIMUM_FRAGMENT_COUNT || !total ||
        (total - 1) / size + 1 != count)
        return 0;
    if (parity)
    {
        if (index >= (count + ENET_REPAIR_GROUP_SIZE - 1) / ENET_REPAIR_GROUP_SIZE ||
            offset != index * ENET_REPAIR_GROUP_SIZE * size)
            return 0;
    }
    else if (index >= count || offset != index * size || offset >= total ||
        length != ENET_MIN(size, total - offset))
        return 0;
    return size;
}

static int has_fragment(const ENetIncomingCommand *incoming, enet_uint32 index)
{
    return (incoming->fragments[index / 32] & (1u << (index % 32))) != 0;
}

static void mark_fragment(ENetIncomingCommand *incoming, enet_uint32 index)
{
    incoming->fragments[index / 32] |= 1u << (index % 32);
    --incoming->fragmentsRemaining;
}

int enet_repair_receive(ENetPeer *peer, ENetIncomingCommand *incoming, const ENetProtocol *command, enet_uint32 size)
{
    enet_uint32 number = ENET_NET_TO_HOST_32(command->sendFragment.fragmentNumber);
    enet_uint32 index = number & ~ENET_REPAIR_PARITY_BIT;
    int parity = (number & ENET_REPAIR_PARITY_BIT) != 0;
    enet_uint32 group = parity ? index : index / ENET_REPAIR_GROUP_SIZE;
    enet_uint32 begin = group * ENET_REPAIR_GROUP_SIZE;
    enet_uint32 end = ENET_MIN(begin + ENET_REPAIR_GROUP_SIZE, incoming->fragmentCount);
    enet_uint32 missing = 0, missingIndex = 0, cursor;
    const enet_uint8 *payload = (const enet_uint8 *)command + sizeof(ENetProtocolSendFragment);
    enet_uint8 *repair;
    if (incoming->repairFragmentLength && incoming->repairFragmentLength != size)
        return -1;
    incoming->repairFragmentLength = size;
    if (parity)
    {
        if (!incoming->repairData)
        {
            size_t groups = (incoming->fragmentCount + ENET_REPAIR_GROUP_SIZE - 1) / ENET_REPAIR_GROUP_SIZE;
            size_t allocation = groups * (size + 1);
            if (peer->totalWaitingData > peer->host->maximumWaitingData ||
                allocation > peer->host->maximumWaitingData - peer->totalWaitingData)
                return 0;
            incoming->repairData = (enet_uint8 *)enet_malloc(allocation);
            if (!incoming->repairData)
            {
                ENET_TRACE(enet_trace_command(peer->host, ENET_TRACE_REJECT, peer, command,
                    allocation, ENET_TRACE_ALLOCATION, 0));
                return 0;
            }
            memset(incoming->repairData, 0, allocation);
            incoming->repairLength = allocation;
            peer->totalWaitingData += allocation;
        }
        repair = incoming->repairData + group * (size + 1);
        if (!repair[0])
        {
            memcpy(repair + 1, payload, size);
            repair[0] = 1;
        }
    }
    else if (!has_fragment(incoming, index))
    {
        memcpy(incoming->packet->data + index * size, payload, ENET_NET_TO_HOST_16(command->sendFragment.dataLength));
        mark_fragment(incoming, index);
        ENET_TRACE(enet_trace_command(peer->host, ENET_TRACE_FRAGMENT, peer, command,
            incoming->fragmentsRemaining, 0, 0));
    }
    if (!incoming->repairData)
        return incoming->fragmentsRemaining == 0;
    repair = incoming->repairData + group * (size + 1);
    if (!repair[0])
        return incoming->fragmentsRemaining == 0;
    for (cursor = begin; cursor < end; ++cursor)
    {
        if (!has_fragment(incoming, cursor))
        {
            missingIndex = cursor;
            ++missing;
        }
    }
    if (missing == 1)
    {
        enet_uint8 *destination = incoming->packet->data + missingIndex * size;
        size_t length = ENET_MIN(size, incoming->packet->dataLength - missingIndex * size);
        memcpy(destination, repair + 1, length);
        for (cursor = begin; cursor < end; ++cursor)
        {
            if (cursor != missingIndex)
                xor_bytes(destination, incoming->packet->data + cursor * size,
                    ENET_MIN(length, incoming->packet->dataLength - cursor * size));
        }
        mark_fragment(incoming, missingIndex);
#ifdef ENET_DIAGNOSTICS
        ++peer->host->totalRecoveredFragments;
        ENetProtocol recovered = *command;
        recovered.sendFragment.fragmentNumber = ENET_HOST_TO_NET_32(missingIndex);
        enet_trace_command(peer->host, ENET_TRACE_RECOVER, peer, &recovered,
            incoming->fragmentsRemaining, 0, 0);
#endif
    }
    return incoming->fragmentsRemaining == 0;
}

void enet_repair_release(ENetPeer *peer, ENetIncomingCommand *incoming)
{
    if (incoming->repairData)
    {
        peer->totalWaitingData -= incoming->repairLength;
        enet_free(incoming->repairData);
    }
}
