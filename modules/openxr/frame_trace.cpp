// wgodot-changes::file
#include "frame_trace.h"

#include "core/os/mutex.h"
#include "core/os/os.h"

#include <atomic>

#ifdef OPENXR_STREAM_DIAGNOSTICS
namespace {
Mutex trace_mutex;
std::atomic_bool enabled = false;
PackedInt64Array records;
int used = 0;
int dropped = 0;
int64_t source_frame = 0;
} //namespace
#endif

void OpenXRFrameTrace::enable(bool p_enabled) {
#ifdef OPENXR_STREAM_DIAGNOSTICS
	MutexLock lock(trace_mutex);
	enabled.store(false, std::memory_order_relaxed);
	records.resize(p_enabled ? 8192 : 0);
	used = dropped = 0;
	source_frame = 0;
	enabled.store(p_enabled, std::memory_order_release);
#endif
}

void OpenXRFrameTrace::source(int64_t p_frame) {
#ifdef OPENXR_STREAM_DIAGNOSTICS
	if (!enabled.load(std::memory_order_acquire)) {
		return;
	}
	MutexLock lock(trace_mutex);
	source_frame = p_frame;
#endif
}

void OpenXRFrameTrace::event(int p_stage, int64_t p_result) {
#ifdef OPENXR_STREAM_DIAGNOSTICS
	if (!enabled.load(std::memory_order_acquire)) {
		return;
	}
	const uint64_t now = OS::get_singleton()->get_ticks_usec();
	MutexLock lock(trace_mutex);
	if (!enabled.load(std::memory_order_relaxed)) {
		return;
	}
	if (used + 4 > records.size()) {
		++dropped;
		return;
	}
	int64_t *data = records.ptrw() + used;
	data[0] = now;
	data[1] = p_stage;
	data[2] = source_frame;
	data[3] = p_result;
	used += 4;
#endif
}

PackedInt64Array OpenXRFrameTrace::take() {
#ifdef OPENXR_STREAM_DIAGNOSTICS
	MutexLock lock(trace_mutex);
	PackedInt64Array result = records.slice(0, used);
	used = 0;
	if (dropped) {
		result.push_back(OS::get_singleton()->get_ticks_usec());
		result.push_back(199);
		result.push_back(0);
		result.push_back(dropped);
		dropped = 0;
	}
	return result;
#else
	return PackedInt64Array();
#endif
}
