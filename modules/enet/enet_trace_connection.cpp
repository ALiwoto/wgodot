// wgodot-changes::file
#include "enet/trace.h"
#include "enet_connection.h"

#include "core/io/file_access.h"

Error ENetConnection::start_packet_trace(int p_seconds, const String &p_path, int64_t p_capture_id) {
#ifdef ENET_DIAGNOSTICS
	ERR_FAIL_NULL_V(host, ERR_UNCONFIGURED);
	ERR_FAIL_COND_V(p_seconds < 1 || p_seconds > 10, ERR_INVALID_PARAMETER);
	const Error previous = stop_packet_trace();
	ERR_FAIL_COND_V(previous != OK, previous);
	Error error;
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::WRITE, &error);
	ERR_FAIL_COND_V(file.is_null(), error);
	if (enet_trace_start(host, p_seconds, p_capture_id) != 0) {
		return ERR_OUT_OF_MEMORY;
	}
	packet_trace_path = p_path;
	// An interrupted capture leaves an explicitly unfinished header, not the
	// preceding capture's valid artifact.
	file->store_buffer(reinterpret_cast<const uint8_t *>(&host->trace->header), sizeof(ENetTraceHeader));
	return file->get_error();
#else
	return ERR_UNAVAILABLE;
#endif
}

Error ENetConnection::stop_packet_trace() {
#ifdef ENET_DIAGNOSTICS
	if (!host || !host->trace) {
		return OK;
	}
	enet_trace_stop(host);
	ENetTrace &trace = *host->trace;
	Error error;
	Ref<FileAccess> file = FileAccess::open(packet_trace_path, FileAccess::WRITE, &error);
	if (file.is_valid()) {
		file->store_buffer(reinterpret_cast<const uint8_t *>(&trace.header), sizeof(trace.header));
		file->store_buffer(reinterpret_cast<const uint8_t *>(trace.records), trace.header.records * sizeof(ENetTraceRecord));
		file->flush();
		error = file->get_error();
	}
	print_line(vformat("VR_TRANSPORT_TRACE saved=%s records=%d overflow=%d flags=%d path=%s",
			error == OK, trace.header.records, trace.header.dropped, trace.header.flags, packet_trace_path));
	enet_trace_destroy(host);
	packet_trace_path = String();
	return error;
#else
	return ERR_UNAVAILABLE;
#endif
}

void ENetConnection::_finish_expired_trace() {
#ifdef ENET_DIAGNOSTICS
	if (host && host->trace && !enet_trace_active(host->trace)) {
		const Error error = stop_packet_trace();
		ERR_FAIL_COND_MSG(error != OK, "Could not save the packet trace.");
	}
#endif
}

void ENetConnection::record_packet_trace(int p_stage, int64_t p_id, int p_result, int64_t p_time_us) {
#ifdef ENET_DIAGNOSTICS
	if (!host || !host->trace) {
		return;
	}
	ENetTraceRecord record{};
	record.event = ENET_TRACE_APP;
	record.value = p_id;
	record.detail = p_stage;
	record.result = p_result;
	record.time_ns = p_time_us > 0 ? uint64_t(p_time_us) * 1000 : 0;
	enet_trace_emit(host->trace, record);
#endif
}
