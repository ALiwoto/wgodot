// wgodot-changes::file
#include "w_passthrough.h"

#include "../openxr_api.h"
#include "core/object/callable_mp.h"
#include "servers/rendering/rendering_server.h"

HashMap<String, bool *> WOpenXRPassthrough::get_requested_extensions(XrVersion p_version) {
	HashMap<String, bool *> extensions;
	extensions[XR_FB_PASSTHROUGH_EXTENSION_NAME] = &enabled;
	return extensions;
}

void *WOpenXRPassthrough::set_system_properties_and_get_next_pointer(void *p_next) {
	if (!enabled) {
		return p_next;
	}
	properties.next = p_next;
	return &properties;
}

void WOpenXRPassthrough::on_instance_created(XrInstance p_instance) {
	if (!enabled) {
		return;
	}
	EXT_INIT_XR_FUNC(xrCreatePassthroughFB);
	EXT_INIT_XR_FUNC(xrDestroyPassthroughFB);
	EXT_INIT_XR_FUNC(xrPassthroughStartFB);
	EXT_INIT_XR_FUNC(xrPassthroughPauseFB);
	EXT_INIT_XR_FUNC(xrCreatePassthroughLayerFB);
	EXT_INIT_XR_FUNC(xrDestroyPassthroughLayerFB);
	EXT_INIT_XR_FUNC(xrPassthroughLayerPauseFB);
	EXT_INIT_XR_FUNC(xrPassthroughLayerResumeFB);
}

void WOpenXRPassthrough::on_instance_destroyed() {
	enabled = false;
	properties.supportsPassthrough = XR_FALSE;
	xrCreatePassthroughFB_ptr = nullptr;
	xrDestroyPassthroughFB_ptr = nullptr;
	xrPassthroughStartFB_ptr = nullptr;
	xrPassthroughPauseFB_ptr = nullptr;
	xrCreatePassthroughLayerFB_ptr = nullptr;
	xrDestroyPassthroughLayerFB_ptr = nullptr;
	xrPassthroughLayerPauseFB_ptr = nullptr;
	xrPassthroughLayerResumeFB_ptr = nullptr;
}

bool WOpenXRPassthrough::check(XrResult p_result, const char *p_operation) {
	if (XR_SUCCEEDED(p_result)) {
		return true;
	}
	ERR_PRINT(vformat("OpenXR passthrough: %s failed: %s", p_operation, OpenXRAPI::get_singleton()->get_error_string(p_result)));
	return false;
}

void WOpenXRPassthrough::on_session_created(XrSession p_session) {
	if (!enabled || !properties.supportsPassthrough || !xrCreatePassthroughFB_ptr || !xrDestroyPassthroughFB_ptr ||
			!xrPassthroughStartFB_ptr || !xrPassthroughPauseFB_ptr || !xrCreatePassthroughLayerFB_ptr ||
			!xrDestroyPassthroughLayerFB_ptr || !xrPassthroughLayerPauseFB_ptr || !xrPassthroughLayerResumeFB_ptr) {
		return;
	}
	OpenXRAPI *api = OpenXRAPI::get_singleton();
	if (api->is_environment_blend_mode_alpha_blend_supported() != OpenXRAPI::OPENXR_ALPHA_BLEND_MODE_SUPPORT_NONE) {
		return;
	}
	// Session creation/destruction runs with rendering stopped. During normal
	// frames, only render-thread commands below access handles and running.
	if (!create_rt()) {
		return;
	}
	requested = false;
	registered = true;
	api->register_composition_layer_provider(this);
	api->set_emulate_environment_blend_mode_alpha_blend(true);
}

bool WOpenXRPassthrough::create_rt() {
	const XrSession session = OpenXRAPI::get_singleton()->get_session();
	const XrPassthroughCreateInfoFB info = { XR_TYPE_PASSTHROUGH_CREATE_INFO_FB, nullptr, 0 };
	if (!check(xrCreatePassthroughFB(session, &info, &handle), "create feature")) {
		return false;
	}
	const XrPassthroughLayerCreateInfoFB layer_info = {
		XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB, nullptr, handle, 0, XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB
	};
	if (!check(xrCreatePassthroughLayerFB(session, &layer_info, &layer.layerHandle), "create layer")) {
		destroy_rt();
		return false;
	}
	failed = false;
	return true;
}

void WOpenXRPassthrough::recover_rt(bool p_recoverable) {
	const bool resume = running;
	destroy_rt();
	failed = true;
	if (p_recoverable && create_rt()) {
		set_running_rt(resume);
	}
}

void WOpenXRPassthrough::on_process() {
	if (!registered) {
		return;
	}
	const bool desired = OpenXRAPI::get_singleton()->get_environment_blend_mode() == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND;
	if (desired != requested) {
		requested = desired;
		RenderingServer::get_singleton()->call_on_render_thread(callable_mp(this, &WOpenXRPassthrough::set_running_rt).bind(desired));
	}
}

void WOpenXRPassthrough::set_running_rt(bool p_running) {
	if (handle == XR_NULL_HANDLE || layer.layerHandle == XR_NULL_HANDLE || failed || running == p_running) {
		return;
	}
	if (p_running) {
		if (!check(xrPassthroughStartFB(handle), "start feature") ||
				!check(xrPassthroughLayerResumeFB(layer.layerHandle), "resume layer")) {
			failed = true;
			check(xrPassthroughPauseFB(handle), "pause after failure");
			return;
		}
	} else {
		check(xrPassthroughLayerPauseFB(layer.layerHandle), "pause layer");
		check(xrPassthroughPauseFB(handle), "pause feature");
	}
	running = p_running;
}

void WOpenXRPassthrough::destroy_rt() {
	running = false;
	if (layer.layerHandle != XR_NULL_HANDLE) {
		check(xrDestroyPassthroughLayerFB(layer.layerHandle), "destroy layer");
		layer.layerHandle = XR_NULL_HANDLE;
	}
	if (handle != XR_NULL_HANDLE) {
		check(xrDestroyPassthroughFB(handle), "destroy feature");
		handle = XR_NULL_HANDLE;
	}
}

void WOpenXRPassthrough::on_session_destroyed() {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs->is_on_render_thread()) {
		destroy_rt();
	} else {
		rs->call_on_render_thread(callable_mp(this, &WOpenXRPassthrough::destroy_rt));
		rs->sync();
	}
	if (registered) {
		OpenXRAPI::get_singleton()->unregister_composition_layer_provider(this);
		OpenXRAPI::get_singleton()->set_emulate_environment_blend_mode_alpha_blend(false);
		registered = false;
	}
	requested = false;
}

bool WOpenXRPassthrough::on_event_polled(const XrEventDataBuffer &p_event) {
	if (!registered || p_event.type != XR_TYPE_EVENT_DATA_PASSTHROUGH_STATE_CHANGED_FB) {
		return false;
	}
	const auto &event = reinterpret_cast<const XrEventDataPassthroughStateChangedFB &>(p_event);
	if (event.flags & (XR_PASSTHROUGH_STATE_CHANGED_REINIT_REQUIRED_BIT_FB | XR_PASSTHROUGH_STATE_CHANGED_NON_RECOVERABLE_ERROR_BIT_FB)) {
		const bool recoverable = !(event.flags & XR_PASSTHROUGH_STATE_CHANGED_NON_RECOVERABLE_ERROR_BIT_FB);
		if (recoverable) {
			WARN_PRINT("OpenXR requested passthrough reinitialization; recreating its layer in the current session.");
		} else {
			ERR_PRINT("OpenXR passthrough reported an unrecoverable failure; restart the app to restore passthrough.");
		}
		RenderingServer::get_singleton()->call_on_render_thread(callable_mp(this, &WOpenXRPassthrough::recover_rt).bind(recoverable));
	} else if (event.flags & XR_PASSTHROUGH_STATE_CHANGED_RECOVERABLE_ERROR_BIT_FB) {
		WARN_PRINT("OpenXR passthrough temporarily unavailable; waiting for runtime recovery.");
	} else if (event.flags & XR_PASSTHROUGH_STATE_CHANGED_RESTORED_ERROR_BIT_FB) {
		print_line("OpenXR passthrough restored.");
	}
	return true;
}

int WOpenXRPassthrough::get_composition_layer_count() {
	return running ? 1 : 0;
}

XrCompositionLayerBaseHeader *WOpenXRPassthrough::get_composition_layer(int p_index) {
	ERR_FAIL_COND_V(p_index != 0 || !running, nullptr);
	return reinterpret_cast<XrCompositionLayerBaseHeader *>(&layer);
}

int WOpenXRPassthrough::get_composition_layer_order(int p_index) {
	return -100;
}
