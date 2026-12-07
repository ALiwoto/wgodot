// wgodot-changes::file
#pragma once

#include "../util.h"
#include "openxr_extension_wrapper.h"

// Reconstruction passthrough uses the engine's existing blend-mode selection.
// Handles and submitted layer state belong to the render thread after startup.
class WOpenXRPassthrough : public OpenXRExtensionWrapper {
	bool enabled = false;
	bool requested = false;
	bool registered = false;
	XrSystemPassthroughPropertiesFB properties = { XR_TYPE_SYSTEM_PASSTHROUGH_PROPERTIES_FB };
	XrPassthroughFB handle = XR_NULL_HANDLE;
	XrCompositionLayerPassthroughFB layer = { XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB };
	bool running = false;
	bool failed = false;

	void set_running_rt(bool p_running);
	bool create_rt();
	void recover_rt(bool p_recoverable);
	void destroy_rt();
	bool check(XrResult p_result, const char *p_operation);
	EXT_PROTO_XRRESULT_FUNC3(xrCreatePassthroughFB, (XrSession), p_session, (const XrPassthroughCreateInfoFB *), p_info, (XrPassthroughFB *), p_passthrough)
	EXT_PROTO_XRRESULT_FUNC1(xrDestroyPassthroughFB, (XrPassthroughFB), p_passthrough)
	EXT_PROTO_XRRESULT_FUNC1(xrPassthroughStartFB, (XrPassthroughFB), p_passthrough)
	EXT_PROTO_XRRESULT_FUNC1(xrPassthroughPauseFB, (XrPassthroughFB), p_passthrough)
	EXT_PROTO_XRRESULT_FUNC3(xrCreatePassthroughLayerFB, (XrSession), p_session, (const XrPassthroughLayerCreateInfoFB *), p_info, (XrPassthroughLayerFB *), p_layer)
	EXT_PROTO_XRRESULT_FUNC1(xrDestroyPassthroughLayerFB, (XrPassthroughLayerFB), p_layer)
	EXT_PROTO_XRRESULT_FUNC1(xrPassthroughLayerPauseFB, (XrPassthroughLayerFB), p_layer)
	EXT_PROTO_XRRESULT_FUNC1(xrPassthroughLayerResumeFB, (XrPassthroughLayerFB), p_layer)

public:
	HashMap<String, bool *> get_requested_extensions(XrVersion p_version) override;
	void *set_system_properties_and_get_next_pointer(void *p_next) override;
	void on_instance_created(XrInstance p_instance) override;
	void on_instance_destroyed() override;
	void on_session_created(XrSession p_session) override;
	void on_session_destroyed() override;
	void on_process() override;
	bool on_event_polled(const XrEventDataBuffer &p_event) override;
	int get_composition_layer_count() override;
	XrCompositionLayerBaseHeader *get_composition_layer(int p_index) override;
	int get_composition_layer_order(int p_index) override;
};
