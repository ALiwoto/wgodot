// wgodot-changes::file
#include "openxr_api.h"
#include "openxr_interface.h"
#include "core/os/thread.h"

// These are the existing main-thread snapshot values used by process(). No
// extra xrLocateViews call, alternate clock or renderer reference transform.
int64_t OpenXRInterface::get_tracking_time_ns() const {
	return openxr_api && openxr_api->is_running() ? openxr_api->get_predicted_display_time() : 0;
}

int64_t OpenXRInterface::get_head_location_flags() const {
	return openxr_api && openxr_api->is_running() ? openxr_api->get_head_location_flags() : 0;
}

Error OpenXRInterface::locate_head(int64_t p_time_ns, const Ref<XRPose> &p_pose) const {
	// Session/reference-space changes are processed on the main thread. Keep
	// this optional query there as well, without changing the normal XR snapshot.
	ERR_FAIL_COND_V(!Thread::is_main_thread(), ERR_UNAUTHORIZED);
	ERR_FAIL_COND_V(p_pose.is_null(), ERR_INVALID_PARAMETER);
	p_pose->set_has_tracking_data(false);
	p_pose->set_tracking_confidence(XRPose::XR_TRACKING_CONFIDENCE_NONE);
	ERR_FAIL_COND_V(p_time_ns <= 0, ERR_INVALID_PARAMETER);
	if (!openxr_api || !openxr_api->is_running()) {
		return ERR_UNCONFIGURED;
	}
	return openxr_api->locate_head(p_time_ns, p_pose);
}

Error OpenXRAPI::locate_head(int64_t p_time_ns, const Ref<XRPose> &p_pose) {
	XrSpaceVelocity velocity{ XR_TYPE_SPACE_VELOCITY };
	XrSpaceLocation location{ XR_TYPE_SPACE_LOCATION, &velocity };
	const XrResult result = xrLocateSpace(view_space, play_space, p_time_ns, &location);
	if (result != head_query_result) {
		head_query_result = result;
		if (XR_FAILED(result)) {
			xr_result(result, "Failed to locate head at requested time");
		}
	}
	if (XR_FAILED(result)) {
		return FAILED;
	}
	const XrSpaceLocationFlags valid = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
	if ((location.locationFlags & valid) != valid) {
		return ERR_UNAVAILABLE;
	}
	Transform3D transform;
	const XRPose::TrackingConfidence confidence = transform_from_location(location, transform);
	Vector3 linear_velocity;
	Vector3 angular_velocity;
	parse_velocities(velocity, linear_velocity, angular_velocity);
	p_pose->set_transform(transform);
	p_pose->set_linear_velocity(linear_velocity);
	p_pose->set_angular_velocity(angular_velocity);
	p_pose->set_tracking_confidence(confidence);
	p_pose->set_has_tracking_data(true);
	return OK;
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
