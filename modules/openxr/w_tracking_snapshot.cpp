// wgodot-changes::file
#include "openxr_api.h"
#include "openxr_interface.h"

// These are the existing main-thread snapshot values used by process(). No
// extra xrLocateViews call, alternate clock or renderer reference transform.
int64_t OpenXRInterface::get_tracking_time_ns() const {
	return openxr_api && openxr_api->is_running() ? openxr_api->get_predicted_display_time() : 0;
}

int64_t OpenXRInterface::get_head_location_flags() const {
	return openxr_api && openxr_api->is_running() ? openxr_api->get_head_location_flags() : 0;
}

Vector4 OpenXRAPI::get_view_fov(uint32_t p_view) const {
	ERR_FAIL_UNSIGNED_INDEX_V(p_view, view_fovs.size(), Vector4());
	const XrFovf &fov = view_fovs[p_view];
	return Vector4(fov.angleLeft, fov.angleRight, fov.angleUp, fov.angleDown);
}

Vector4 OpenXRInterface::get_view_fov(int p_view) const {
	ERR_FAIL_COND_V(!openxr_api || !openxr_api->is_running() || p_view < 0, Vector4());
	return openxr_api->get_view_fov(p_view);
}

Transform3D OpenXRInterface::get_view_offset(int p_view) const {
	ERR_FAIL_COND_V(!openxr_api || !openxr_api->is_running() || p_view < 0, Transform3D());
	Transform3D offset;
	// Raw head-local metres, without the scene's reference transform/world scale.
	openxr_api->get_view_offset(p_view, offset);
	return offset;
}
