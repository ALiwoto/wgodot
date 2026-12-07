/* wgodot-changes::file */
#include "enet/trace.h"
#include <string.h>
#include "enet/utility.h"

#ifdef ENET_DIAGNOSTICS
typedef char ENetTraceRecordSize[(sizeof(ENetTraceRecord) == 64) ? 1 : -1];
typedef char ENetTraceHeaderSize[(sizeof(ENetTraceHeader) == 72) ? 1 : -1];

int enet_trace_start(ENetHost *host, unsigned seconds, uint64_t capture_id)
{
    ENetTrace *trace;
    if (!seconds || seconds > 10)
        return -1;
    enet_trace_destroy(host);
    trace = (ENetTrace *) enet_malloc(sizeof(ENetTrace));
    if (!trace)
        return -1;
    memset(trace, 0, sizeof(*trace));
    trace->capacity = 1024 * 1024; /* 64 MiB, allocated only during capture. */
    trace->records = (ENetTraceRecord *) enet_malloc(trace->capacity * sizeof(ENetTraceRecord));
    if (!trace->records)
    {
        enet_free(trace);
        return -1;
    }
    memset(trace->records, 0, trace->capacity * sizeof(ENetTraceRecord));
    trace->header.flags = host->checksum ? 1 : 0;
    memcpy(trace->header.magic, "ENTRACE1", 8);
    trace->header.record_size = sizeof(ENetTraceRecord);
    trace->header.header_size = sizeof(ENetTraceHeader);
    trace->header.start_ns = enet_trace_clock_ns();
    trace->header.wall_ns = enet_trace_wall_ns();
    trace->header.seconds = seconds;
    trace->header.capture_id = capture_id;
    trace->until_ns = trace->header.start_ns + (uint64_t) seconds * 1000000000;
    host->trace = trace;
    enet_socket_set_trace(host->socket, trace);
    return 0;
}

int enet_trace_active(ENetTrace *trace)
{
    return trace && trace->until_ns && enet_trace_clock_ns() < trace->until_ns;
}

void enet_trace_stop(ENetHost *host)
{
    if (!host->trace)
        return;
    host->trace->header.end_ns = ENET_MIN(enet_trace_clock_ns(), host->trace->until_ns);
    host->trace->until_ns = 0;
    enet_socket_set_trace(host->socket, NULL);
}

void enet_trace_destroy(ENetHost *host)
{
    if (!host->trace)
        return;
    enet_trace_stop(host);
    enet_free(host->trace->records);
    enet_free(host->trace);
    host->trace = NULL;
}

void enet_trace_emit(ENetTrace *trace, ENetTraceRecord record)
{
    uint64_t now;
    if (!trace || !trace->until_ns)
        return;
    now = record.time_ns ? record.time_ns : enet_trace_clock_ns();
    if (now >= trace->until_ns)
        return;
    if (trace->header.records == trace->capacity)
    {
        ++trace->header.dropped;
        return;
    }
    record.time_ns = now;
    record.datagram = trace->datagram;
    trace->records[trace->header.records++] = record;
}

void enet_trace_mark(ENetHost *host, unsigned event, uint64_t value, unsigned detail, int result)
{
    ENetTraceRecord record = {0};
    if (!host->trace)
        return;
    record.event = event;
    record.value = value;
    record.detail = detail;
    record.result = result;
    enet_trace_emit(host->trace, record);
}

static void trace_command(ENetTrace *trace, unsigned event, const ENetPeer *peer,
        const ENetProtocol *command, uint64_t value, unsigned detail, int wire_order)
{
    ENetTraceRecord record = {0};
    unsigned kind;
    if (!trace)
        return;
    kind = command->header.command & ENET_PROTOCOL_COMMAND_MASK;
    record.event = event;
    record.value = value;
    record.detail = detail;
    record.peer = peer ? peer->incomingPeerID : 0xffff;
    record.command = command->header.command | ((uint32_t)command->header.channelID << 8);
    record.reliable = wire_order ? ENET_NET_TO_HOST_16(command->header.reliableSequenceNumber) : command->header.reliableSequenceNumber;
    if (kind == ENET_PROTOCOL_COMMAND_SEND_FRAGMENT || kind == ENET_PROTOCOL_COMMAND_SEND_UNRELIABLE_FRAGMENT || kind == ENET_PROTOCOL_COMMAND_SEND_REPAIR_FRAGMENT)
    {
        record.sequence = ENET_NET_TO_HOST_16(command->sendFragment.startSequenceNumber);
        record.fragment = ENET_NET_TO_HOST_32(command->sendFragment.fragmentNumber);
        record.count = ENET_NET_TO_HOST_32(command->sendFragment.fragmentCount);
        record.length = ENET_NET_TO_HOST_16(command->sendFragment.dataLength);
        record.aux = ENET_NET_TO_HOST_32(command->sendFragment.fragmentOffset);
    }
    else if (kind == ENET_PROTOCOL_COMMAND_SEND_UNRELIABLE)
    {
        record.sequence = ENET_NET_TO_HOST_16(command->sendUnreliable.unreliableSequenceNumber);
        record.length = ENET_NET_TO_HOST_16(command->sendUnreliable.dataLength);
    }
    enet_trace_emit(trace, record);
}

void enet_trace_command(ENetHost *host, unsigned event, const ENetPeer *peer,
        const ENetProtocol *command, uint64_t value, unsigned detail, int wire_order)
{
    trace_command(host->trace, event, peer, command, value, detail, wire_order);
}

void enet_trace_packet(ENetHost *host, unsigned event, const ENetPacket *packet, unsigned detail)
{
    ENetTraceRecord record = {0};
    if (!packet || !enet_trace_active(host->trace))
        return;
    record.event = event;
    record.value = (uintptr_t)packet;
    record.length = (uint32_t)packet->dataLength;
    record.detail = detail;
    record.aux = packet->flags;
    enet_trace_emit(host->trace, record);
    record.event = ENET_TRACE_PAYLOAD;
    memset(&record.peer, 0, 40);
    memcpy(&record.peer, packet->data, ENET_MIN(packet->dataLength, 40));
    enet_trace_emit(host->trace, record);
}

void enet_trace_datagram(ENetTrace *trace, unsigned event, const ENetBuffer *buffers,
        size_t count, int result, unsigned error)
{
    ENetTraceRecord record = {0};
    uint8_t data[ENET_PROTOCOL_MAXIMUM_MTU];
    uint64_t fingerprint = UINT64_C(14695981039346656037);
    size_t length = 0, i;
    if (!enet_trace_active(trace))
        return;
    for (i = 0; i < count; ++i)
    {
        if (buffers[i].dataLength > sizeof(data) - length)
            return;
        memcpy(data + length, buffers[i].data, buffers[i].dataLength);
        length += buffers[i].dataLength;
    }
    for (i = 0; i < length; ++i)
    {
        if (i == 64 && length > 80)
            i = length - 16;
        fingerprint = (fingerprint ^ data[i]) * UINT64_C(1099511628211);
    }
    if (event == ENET_TRACE_SEND_BEGIN || event == ENET_TRACE_SOCKET_RECEIVE)
        ++trace->datagram;
    record.event = event;
    record.value = fingerprint;
    record.length = (uint32_t)length;
    record.result = result;
    record.detail = error;
    record.aux = (uint32_t)count;
    enet_trace_emit(trace, record);
    /* Map the bytes passed to the OS back to individual queued commands.
       Do not interpret compressed/encrypted payloads as ENet command headers. */
    if (event == ENET_TRACE_SEND_BEGIN && length >= 2)
    {
        uint16_t header;
        size_t offset;
        memcpy(&header, data, 2);
        header = ENET_NET_TO_HOST_16(header);
        if ((header & ENET_PROTOCOL_HEADER_FLAG_COMPRESSED) || (trace->header.flags & 1))
            return;
        offset = header & ENET_PROTOCOL_HEADER_FLAG_SENT_TIME ? 4 : 2;
        while (offset + sizeof(ENetProtocolCommandHeader) <= length)
        {
            ENetProtocol command;
            unsigned kind = data[offset] & ENET_PROTOCOL_COMMAND_MASK;
            size_t command_size = kind < ENET_PROTOCOL_COMMAND_COUNT ? enet_protocol_command_size(data[offset]) : 0;
            size_t payload = 0;
            if (!command_size || command_size > sizeof(command) || command_size > length - offset)
                break;
            memset(&command, 0, sizeof(command));
            memcpy(&command, data + offset, command_size);
            trace_command(trace, ENET_TRACE_SEND_COMMAND, NULL, &command, fingerprint, 0, 1);
            if (kind == ENET_PROTOCOL_COMMAND_SEND_RELIABLE)
                payload = ENET_NET_TO_HOST_16(command.sendReliable.dataLength);
            else if (kind == ENET_PROTOCOL_COMMAND_SEND_UNRELIABLE || kind == ENET_PROTOCOL_COMMAND_SEND_UNSEQUENCED)
                payload = ENET_NET_TO_HOST_16(command.sendUnreliable.dataLength);
            else if (kind == ENET_PROTOCOL_COMMAND_SEND_FRAGMENT || kind == ENET_PROTOCOL_COMMAND_SEND_UNRELIABLE_FRAGMENT || kind == ENET_PROTOCOL_COMMAND_SEND_REPAIR_FRAGMENT)
                payload = ENET_NET_TO_HOST_16(command.sendFragment.dataLength);
            offset += command_size + payload;
        }
    }
}
#endif
