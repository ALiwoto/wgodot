// wgodot-changes::file
#pragma once
#include "core/variant/variant.h"

// Bounded diagnostic records only; no engine/session/rendering ownership.
class OpenXRFrameTrace {
public:
	static void enable(bool p_enabled);
	static void source(int64_t p_frame);
	static void event(int p_stage, int64_t p_result);
	static PackedInt64Array take();
};

#ifdef OPENXR_STREAM_DIAGNOSTICS
#define XR_STREAM_TRACE(stage, result) OpenXRFrameTrace::event(stage, result)
#else
#define XR_STREAM_TRACE(stage, result) \
	do { \
	} while (0)
#endif
