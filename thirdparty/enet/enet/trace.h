/* wgodot-changes::file */
/* Bounded, opt-in transport trace. All calls belong to the host's service thread. */
#ifndef ENET_TRACE_H
#define ENET_TRACE_H
#include <stdint.h>
#include "enet.h"

enum ENetTraceEvent {
    ENET_TRACE_QUEUE = 1,
    ENET_TRACE_SELECT = 2,
    ENET_TRACE_PACING = 3,
    ENET_TRACE_THROTTLE_DROP = 4,
    ENET_TRACE_SEND_BEGIN = 5,
    ENET_TRACE_SEND_END = 6,
    ENET_TRACE_SEND_COMMAND = 7,
    ENET_TRACE_HOOK_ENTER = 8,
    ENET_TRACE_HOOK_FORWARD = 9,
    ENET_TRACE_HOOK_RETURN = 10,
    ENET_TRACE_SOCKET_RECEIVE = 11,
    ENET_TRACE_RECEIVE_COMMAND = 12,
    ENET_TRACE_REJECT = 13,
    ENET_TRACE_FRAGMENT = 14,
    ENET_TRACE_DUPLICATE = 15,
    ENET_TRACE_INCOMPLETE = 16,
    ENET_TRACE_DELIVER = 17,
    ENET_TRACE_PAYLOAD = 18,
    ENET_TRACE_RELEASE = 19,
    ENET_TRACE_SERVICE_BEGIN = 20,
    ENET_TRACE_SERVICE_END = 21,
    ENET_TRACE_WAIT_BEGIN = 22,
    ENET_TRACE_WAIT_END = 23,
    ENET_TRACE_APP = 24,
    ENET_TRACE_REPAIR = 25,
    ENET_TRACE_RECV_CALL_BEGIN = 26,
    ENET_TRACE_RECV_CALL_END = 27,
    ENET_TRACE_RECOVER = 28
};

/* Stable IDs, not source line numbers. Zero means success/no rejection. */
enum ENetTraceReason {
    ENET_TRACE_SHORT_HEADER = 1,
    ENET_TRACE_PEER = 2,
    ENET_TRACE_SESSION = 3,
    ENET_TRACE_COMPRESSION = 4,
    ENET_TRACE_CHECKSUM = 5,
    ENET_TRACE_COMMAND_SIZE = 6,
    ENET_TRACE_COMMAND_HANDLER = 7,
    ENET_TRACE_CHANNEL_STATE = 8,
    ENET_TRACE_DATA_LENGTH = 9,
    ENET_TRACE_WINDOW = 10,
    ENET_TRACE_STALE = 11,
    ENET_TRACE_FRAGMENT_LAYOUT = 12,
    ENET_TRACE_FRAME_MISMATCH = 13,
    ENET_TRACE_QUEUE_REJECTED = 14,
    ENET_TRACE_SUPERSEDED = 15,
    ENET_TRACE_DISCONNECT = 16,
    ENET_TRACE_WAITING_BUDGET = 17,
    ENET_TRACE_ALLOCATION = 18
};

/* Little-endian on the supported Windows/Android targets; exactly 64 bytes.
   PAYLOAD replaces peer..aux with the packet's first 40 bytes (zero-padded).
   Fingerprints sample the first 64 and last 16 bytes, not a payload checksum. */
typedef struct _ENetTraceRecord {
    uint64_t time_ns;
    uint64_t value;
    uint32_t event, datagram, peer, command, reliable, sequence;
    uint32_t fragment, count, length;
    int32_t result;
    uint32_t detail, aux;
} ENetTraceRecord;

typedef struct _ENetTraceHeader {
    char magic[8];
    uint32_t record_size, header_size;
    uint64_t start_ns, end_ns, records, dropped;
    uint32_t seconds, flags;
    uint64_t wall_ns, capture_id;
} ENetTraceHeader;

typedef struct _ENetTrace {
    ENetTraceHeader header;
    ENetTraceRecord *records;
    uint64_t until_ns;
    uint32_t capacity, datagram;
} ENetTrace;

#ifdef __cplusplus
extern "C" {
#endif
#ifdef ENET_DIAGNOSTICS
uint64_t enet_trace_clock_ns(void);
uint64_t enet_trace_wall_ns(void);
void enet_socket_set_trace(ENetSocket socket, ENetTrace *trace);
int enet_trace_start(ENetHost *host, unsigned seconds, uint64_t capture_id);
void enet_trace_stop(ENetHost *host);
void enet_trace_destroy(ENetHost *host);
int enet_trace_active(ENetTrace *trace);
void enet_trace_emit(ENetTrace *trace, ENetTraceRecord record);
void enet_trace_mark(ENetHost *host, unsigned event, uint64_t value, unsigned detail, int result);
void enet_trace_command(ENetHost *host, unsigned event, const ENetPeer *peer,
        const ENetProtocol *command, uint64_t value, unsigned detail, int wire_order);
void enet_trace_packet(ENetHost *host, unsigned event, const ENetPacket *packet, unsigned detail);
void enet_trace_datagram(ENetTrace *trace, unsigned event, const ENetBuffer *buffers,
        size_t count, int result, unsigned error);
#define ENET_TRACE(call) do { call; } while (0)
#else
#define ENET_TRACE(call) do {} while (0)
#endif
#ifdef __cplusplus
}
#endif
#endif
