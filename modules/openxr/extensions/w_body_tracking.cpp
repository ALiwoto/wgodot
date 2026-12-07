// wgodot-changes::file
/**************************************************************************/
/*  openxr_fb_body_tracking_extension_wrapper.cpp                         */
/**************************************************************************/
/*                       This file is part of:                            */
/*                              GODOT XR                                  */
/*                      https://godotengine.org                           */
/**************************************************************************/
/* Copyright (c) 2022-present Godot XR contributors (see CONTRIBUTORS.md) */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "w_body_tracking.h"

#include "../openxr_api.h"
#include "core/os/os.h"
#include "servers/xr/xr_server.h"

#ifdef ANDROID_ENABLED
#include "platform/android/java_godot_wrapper.h"
#include "platform/android/os_android.h"
#endif

// Humanoid basis mapping adapted from Godot XR 5.1.0. Raw FB poses stay separate.
/// Joint mapping table entry
struct JointMapEntry {
	/// Joint in Godot XRBodyTracker
	XRBodyTracker::Joint xr_joint;

	/// Joint in OpenXR XrBodyJointFB or XrFullBodyJointMETA
	int fb_joint;

	/// Joint rotation
	Quaternion rotation;
};

/// Joint mapping table
static const JointMapEntry joint_table[] = {
	// Root joint
	{ XRBodyTracker::JOINT_ROOT, XR_BODY_JOINT_ROOT_FB, Quaternion(0.0, 0.0, 0.0, 1.0) },

	// Upper body joints
	{ XRBodyTracker::JOINT_HIPS, XR_BODY_JOINT_HIPS_FB, Quaternion(-0.5, 0.5, 0.5, 0.5) },
	{ XRBodyTracker::JOINT_SPINE, XR_BODY_JOINT_SPINE_LOWER_FB, Quaternion(-0.5, 0.5, 0.5, 0.5) },
	{ XRBodyTracker::JOINT_CHEST, XR_BODY_JOINT_SPINE_UPPER_FB, Quaternion(-0.5, 0.5, 0.5, 0.5) },
	{ XRBodyTracker::JOINT_UPPER_CHEST, XR_BODY_JOINT_CHEST_FB, Quaternion(-0.5, 0.5, 0.5, 0.5) },
	{ XRBodyTracker::JOINT_NECK, XR_BODY_JOINT_NECK_FB, Quaternion(-0.5, 0.5, 0.5, 0.5) },
	{ XRBodyTracker::JOINT_HEAD, XR_BODY_JOINT_HEAD_FB, Quaternion(-0.5, 0.5, 0.5, 0.5) },
	{ XRBodyTracker::JOINT_LEFT_SHOULDER, XR_BODY_JOINT_LEFT_SHOULDER_FB, Quaternion(0.0, 0.0, 0.7071067811865475244, 0.7071067811865475244) },
	{ XRBodyTracker::JOINT_LEFT_UPPER_ARM, XR_BODY_JOINT_LEFT_ARM_UPPER_FB, Quaternion(-0.7071067811865475244, 0.7071067811865475244, 0.0, 0.0) },
	{ XRBodyTracker::JOINT_LEFT_LOWER_ARM, XR_BODY_JOINT_LEFT_ARM_LOWER_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_RIGHT_SHOULDER, XR_BODY_JOINT_RIGHT_SHOULDER_FB, Quaternion(0.7071067811865475244, 0.7071067811865475244, 0.0, 0.0) },
	{ XRBodyTracker::JOINT_RIGHT_UPPER_ARM, XR_BODY_JOINT_RIGHT_ARM_UPPER_FB, Quaternion(0.0, 0.0, -0.7071067811865475244, 0.7071067811865475244) },
	{ XRBodyTracker::JOINT_RIGHT_LOWER_ARM, XR_BODY_JOINT_RIGHT_ARM_LOWER_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },

	// Left hand joints
	{ XRBodyTracker::JOINT_LEFT_HAND, XR_BODY_JOINT_LEFT_HAND_WRIST_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_PALM, XR_BODY_JOINT_LEFT_HAND_PALM_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_WRIST, XR_BODY_JOINT_LEFT_HAND_WRIST_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_THUMB_METACARPAL, XR_BODY_JOINT_LEFT_HAND_THUMB_METACARPAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_THUMB_PHALANX_PROXIMAL, XR_BODY_JOINT_LEFT_HAND_THUMB_PROXIMAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_THUMB_PHALANX_DISTAL, XR_BODY_JOINT_LEFT_HAND_THUMB_DISTAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_THUMB_TIP, XR_BODY_JOINT_LEFT_HAND_THUMB_TIP_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_INDEX_FINGER_METACARPAL, XR_BODY_JOINT_LEFT_HAND_INDEX_METACARPAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_INDEX_FINGER_PHALANX_PROXIMAL, XR_BODY_JOINT_LEFT_HAND_INDEX_PROXIMAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_INDEX_FINGER_PHALANX_INTERMEDIATE, XR_BODY_JOINT_LEFT_HAND_INDEX_INTERMEDIATE_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_INDEX_FINGER_PHALANX_DISTAL, XR_BODY_JOINT_LEFT_HAND_INDEX_DISTAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_INDEX_FINGER_TIP, XR_BODY_JOINT_LEFT_HAND_INDEX_TIP_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_MIDDLE_FINGER_METACARPAL, XR_BODY_JOINT_LEFT_HAND_MIDDLE_METACARPAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_MIDDLE_FINGER_PHALANX_PROXIMAL, XR_BODY_JOINT_LEFT_HAND_MIDDLE_PROXIMAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_MIDDLE_FINGER_PHALANX_INTERMEDIATE, XR_BODY_JOINT_LEFT_HAND_MIDDLE_INTERMEDIATE_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_MIDDLE_FINGER_PHALANX_DISTAL, XR_BODY_JOINT_LEFT_HAND_MIDDLE_DISTAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_MIDDLE_FINGER_TIP, XR_BODY_JOINT_LEFT_HAND_MIDDLE_TIP_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_RING_FINGER_METACARPAL, XR_BODY_JOINT_LEFT_HAND_RING_METACARPAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_RING_FINGER_PHALANX_PROXIMAL, XR_BODY_JOINT_LEFT_HAND_RING_PROXIMAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_RING_FINGER_PHALANX_INTERMEDIATE, XR_BODY_JOINT_LEFT_HAND_RING_INTERMEDIATE_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_RING_FINGER_PHALANX_DISTAL, XR_BODY_JOINT_LEFT_HAND_RING_DISTAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_RING_FINGER_TIP, XR_BODY_JOINT_LEFT_HAND_RING_TIP_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_PINKY_FINGER_METACARPAL, XR_BODY_JOINT_LEFT_HAND_LITTLE_METACARPAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_PINKY_FINGER_PHALANX_PROXIMAL, XR_BODY_JOINT_LEFT_HAND_LITTLE_PROXIMAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_PINKY_FINGER_PHALANX_INTERMEDIATE, XR_BODY_JOINT_LEFT_HAND_LITTLE_INTERMEDIATE_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_PINKY_FINGER_PHALANX_DISTAL, XR_BODY_JOINT_LEFT_HAND_LITTLE_DISTAL_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },
	{ XRBodyTracker::JOINT_LEFT_PINKY_FINGER_TIP, XR_BODY_JOINT_LEFT_HAND_LITTLE_TIP_FB, Quaternion(0.5, -0.5, -0.5, -0.5) },

	// Right hand joints
	{ XRBodyTracker::JOINT_RIGHT_HAND, XR_BODY_JOINT_RIGHT_HAND_WRIST_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_PALM, XR_BODY_JOINT_RIGHT_HAND_PALM_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_WRIST, XR_BODY_JOINT_RIGHT_HAND_WRIST_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_THUMB_METACARPAL, XR_BODY_JOINT_RIGHT_HAND_THUMB_METACARPAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_THUMB_PHALANX_PROXIMAL, XR_BODY_JOINT_RIGHT_HAND_THUMB_PROXIMAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_THUMB_PHALANX_DISTAL, XR_BODY_JOINT_RIGHT_HAND_THUMB_DISTAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_THUMB_TIP, XR_BODY_JOINT_RIGHT_HAND_THUMB_TIP_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_INDEX_FINGER_METACARPAL, XR_BODY_JOINT_RIGHT_HAND_INDEX_METACARPAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_INDEX_FINGER_PHALANX_PROXIMAL, XR_BODY_JOINT_RIGHT_HAND_INDEX_PROXIMAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_INDEX_FINGER_PHALANX_INTERMEDIATE, XR_BODY_JOINT_RIGHT_HAND_INDEX_INTERMEDIATE_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_INDEX_FINGER_PHALANX_DISTAL, XR_BODY_JOINT_RIGHT_HAND_INDEX_DISTAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_INDEX_FINGER_TIP, XR_BODY_JOINT_RIGHT_HAND_INDEX_TIP_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_MIDDLE_FINGER_METACARPAL, XR_BODY_JOINT_RIGHT_HAND_MIDDLE_METACARPAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_MIDDLE_FINGER_PHALANX_PROXIMAL, XR_BODY_JOINT_RIGHT_HAND_MIDDLE_PROXIMAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_MIDDLE_FINGER_PHALANX_INTERMEDIATE, XR_BODY_JOINT_RIGHT_HAND_MIDDLE_INTERMEDIATE_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_MIDDLE_FINGER_PHALANX_DISTAL, XR_BODY_JOINT_RIGHT_HAND_MIDDLE_DISTAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_MIDDLE_FINGER_TIP, XR_BODY_JOINT_RIGHT_HAND_MIDDLE_TIP_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_RING_FINGER_METACARPAL, XR_BODY_JOINT_RIGHT_HAND_RING_METACARPAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_RING_FINGER_PHALANX_PROXIMAL, XR_BODY_JOINT_RIGHT_HAND_RING_PROXIMAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_RING_FINGER_PHALANX_INTERMEDIATE, XR_BODY_JOINT_RIGHT_HAND_RING_INTERMEDIATE_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_RING_FINGER_PHALANX_DISTAL, XR_BODY_JOINT_RIGHT_HAND_RING_DISTAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_RING_FINGER_TIP, XR_BODY_JOINT_RIGHT_HAND_RING_TIP_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_PINKY_FINGER_METACARPAL, XR_BODY_JOINT_RIGHT_HAND_LITTLE_METACARPAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_PINKY_FINGER_PHALANX_PROXIMAL, XR_BODY_JOINT_RIGHT_HAND_LITTLE_PROXIMAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_PINKY_FINGER_PHALANX_INTERMEDIATE, XR_BODY_JOINT_RIGHT_HAND_LITTLE_INTERMEDIATE_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_PINKY_FINGER_PHALANX_DISTAL, XR_BODY_JOINT_RIGHT_HAND_LITTLE_DISTAL_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },
	{ XRBodyTracker::JOINT_RIGHT_PINKY_FINGER_TIP, XR_BODY_JOINT_RIGHT_HAND_LITTLE_TIP_FB, Quaternion(0.5, 0.5, -0.5, 0.5) },

};


WOpenXRBodyTracking *WOpenXRBodyTracking::singleton = nullptr;

WOpenXRBodyTracking::WOpenXRBodyTracking() {
	singleton = this;
}

WOpenXRBodyTracking::~WOpenXRBodyTracking() {
	singleton = nullptr;
}

HashMap<String, bool *> WOpenXRBodyTracking::get_requested_extensions(XrVersion p_version) {
	HashMap<String, bool *> extensions;
	extensions[XR_FB_BODY_TRACKING_EXTENSION_NAME] = &enabled;
	extensions[XR_META_BODY_TRACKING_FIDELITY_EXTENSION_NAME] = &fidelity_enabled;
	return extensions;
}

void *WOpenXRBodyTracking::set_system_properties_and_get_next_pointer(void *p_next) {
	if (enabled) {
		properties.next = p_next;
		p_next = &properties;
	}
	if (fidelity_enabled) {
		fidelity_properties.next = p_next;
		p_next = &fidelity_properties;
	}
	return p_next;
}

void WOpenXRBodyTracking::on_instance_created(XrInstance p_instance) {
	if (enabled) {
		EXT_INIT_XR_FUNC(xrCreateBodyTrackerFB);
		EXT_INIT_XR_FUNC(xrDestroyBodyTrackerFB);
		EXT_INIT_XR_FUNC(xrLocateBodyJointsFB);
	}
	if (fidelity_enabled) {
		EXT_INIT_XR_FUNC(xrRequestBodyTrackingFidelityMETA);
	}
}

void WOpenXRBodyTracking::on_instance_destroyed() {
	enabled = false;
	fidelity_enabled = false;
	properties.supportsBodyTracking = XR_FALSE;
	fidelity_properties.supportsBodyTrackingFidelity = XR_FALSE;
	xrCreateBodyTrackerFB_ptr = nullptr;
	xrDestroyBodyTrackerFB_ptr = nullptr;
	xrLocateBodyJointsFB_ptr = nullptr;
	xrRequestBodyTrackingFidelityMETA_ptr = nullptr;
}

void WOpenXRBodyTracking::report_error(const char *p_operation, XrResult p_result) {
	if (p_result != last_error) {
		ERR_PRINT(vformat("OpenXR body tracking: %s failed: %s", p_operation, OpenXRAPI::get_singleton()->get_error_string(p_result)));
		last_error = p_result;
	}
}

bool WOpenXRBodyTracking::create_tracker() {
	const uint64_t now = OS::get_singleton()->get_ticks_msec();
	if (now < retry_at_msec) {
		return false;
	}
	retry_at_msec = now + 1000;
#ifdef ANDROID_ENABLED
	// Permission may be granted after the XR session has already started.
	// Check only while waiting for a handle, never in the tracking hot path.
	// HorizonOS can classify BODY_TRACKING as a normal install-time permission;
	// OS.get_granted_permissions intentionally returns dangerous permissions only.
	if (!OS_Android::get_singleton()->get_godot_java()->is_permission_granted("com.oculus.permission.BODY_TRACKING")) {
		return false;
	}
#endif
	const XrBodyTrackerCreateInfoFB info = { XR_TYPE_BODY_TRACKER_CREATE_INFO_FB, nullptr, XR_BODY_JOINT_SET_DEFAULT_FB };
	const XrResult result = xrCreateBodyTrackerFB(OpenXRAPI::get_singleton()->get_session(), &info, &handle);
	if (XR_FAILED(result)) {
		report_error("create tracker", result);
		return false;
	}
	tracker.instantiate();
	tracker->set_tracker_name("/user/body_tracker");
	tracker->set_body_flags(XRBodyTracker::BODY_FLAG_UPPER_BODY_SUPPORTED | XRBodyTracker::BODY_FLAG_HANDS_SUPPORTED);
	XRServer::get_singleton()->add_tracker(tracker);
	last_error = XR_SUCCESS;
	return true;
}

void WOpenXRBodyTracking::invalidate() {
	active = false;
	confidence = 0;
	if (tracker.is_valid()) {
		tracker->set_has_tracking_data(false);
		tracker->invalidate_pose("default");
	}
}

void WOpenXRBodyTracking::on_state_stopping() {
	invalidate();
}

void WOpenXRBodyTracking::on_session_destroyed() {
	invalidate();
	if (handle != XR_NULL_HANDLE) {
		const XrResult result = xrDestroyBodyTrackerFB(handle);
		if (XR_FAILED(result)) {
			report_error("destroy tracker", result);
		}
		handle = XR_NULL_HANDLE;
	}
	if (tracker.is_valid()) {
		XRServer::get_singleton()->remove_tracker(tracker);
		tracker.unref();
	}
	retry_at_msec = 0;
	fidelity_status.fidelity = XR_BODY_TRACKING_FIDELITY_MAX_ENUM_META;
}

void WOpenXRBodyTracking::on_process() {
	if (!enabled || !properties.supportsBodyTracking || !xrCreateBodyTrackerFB_ptr || !xrDestroyBodyTrackerFB_ptr || !xrLocateBodyJointsFB_ptr) {
		return;
	}
	OpenXRAPI *api = OpenXRAPI::get_singleton();
	const XrTime time = api->get_predicted_display_time();
	if (time <= 0 || api->get_session() == XR_NULL_HANDLE || api->get_play_space() == XR_NULL_HANDLE) {
		return;
	}
	if (handle == XR_NULL_HANDLE && !create_tracker()) {
		return;
	}
	const XrBodyJointsLocateInfoFB info = { XR_TYPE_BODY_JOINTS_LOCATE_INFO_FB, nullptr, api->get_play_space(), time };
	XrBodyJointLocationsFB locations = { XR_TYPE_BODY_JOINT_LOCATIONS_FB };
	locations.next = is_fidelity_supported() ? &fidelity_status : nullptr;
	locations.jointCount = XR_BODY_JOINT_COUNT_FB;
	locations.jointLocations = joints;
	const XrResult result = xrLocateBodyJointsFB(handle, &info, &locations);
	if (XR_FAILED(result)) {
		invalidate();
		report_error("locate joints", result);
		return;
	}
	last_error = XR_SUCCESS;
	active = locations.isActive;
	confidence = active ? locations.confidence : 0;
	if (!active) {
		invalidate();
		return;
	}
	publish_tracker();
}

void WOpenXRBodyTracking::publish_tracker() {
	tracker->set_has_tracking_data(true);
	for (const JointMapEntry &entry : joint_table) {
		const XrBodyJointLocationFB &joint = joints[entry.fb_joint];
		const int raw_flags = int(joint.locationFlags);
		const int flags = (raw_flags & 9) | ((raw_flags & 2) << 1) | ((raw_flags & 4) >> 1);
		Transform3D pose = get_joint_pose(entry.fb_joint);
		if (raw_flags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) {
			pose.basis *= Basis(entry.rotation);
		}
		tracker->set_joint_flags(entry.xr_joint, BitField<XRBodyTracker::JointFlags>(flags));
		tracker->set_joint_transform(entry.xr_joint, pose);
	}
	// Humanoid avatars use a level root facing with the hips. Raw joint getters
	// below remain untouched; streaming does not need to undo these adjustments.
	const Transform3D hips = tracker->get_joint_transform(XRBodyTracker::JOINT_HIPS);
	Vector3 root_x = hips.basis.get_column(0).slide(Vector3(0, 1, 0));
	if (root_x.length_squared() > CMP_EPSILON &&
			(joints[XR_BODY_JOINT_HIPS_FB].locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
		root_x.normalize();
		Transform3D root(Basis(root_x, Vector3(0, 1, 0), root_x.cross(Vector3(0, 1, 0))), get_joint_pose(XR_BODY_JOINT_ROOT_FB).origin);
		tracker->set_joint_transform(XRBodyTracker::JOINT_ROOT, root);
		tracker->set_pose("default", root, Vector3(), Vector3(), confidence >= 0.5f ? XRPose::XR_TRACKING_CONFIDENCE_HIGH : XRPose::XR_TRACKING_CONFIDENCE_LOW);
	} else {
		tracker->invalidate_pose("default");
	}
	const Vector3 shoulder_offset = tracker->get_joint_transform(XRBodyTracker::JOINT_UPPER_CHEST).basis.get_column(2) * -0.07;
	for (const XRBodyTracker::Joint joint : { XRBodyTracker::JOINT_LEFT_SHOULDER, XRBodyTracker::JOINT_RIGHT_SHOULDER }) {
		Transform3D pose = tracker->get_joint_transform(joint);
		pose.origin += shoulder_offset;
		tracker->set_joint_transform(joint, pose);
	}
}

bool WOpenXRBodyTracking::is_fidelity_supported() const {
	return enabled && fidelity_enabled && fidelity_properties.supportsBodyTrackingFidelity && xrRequestBodyTrackingFidelityMETA_ptr;
}

bool WOpenXRBodyTracking::request_fidelity(int p_fidelity) {
	ERR_FAIL_COND_V(p_fidelity != XR_BODY_TRACKING_FIDELITY_LOW_META && p_fidelity != XR_BODY_TRACKING_FIDELITY_HIGH_META, false);
	if (!is_fidelity_supported() || handle == XR_NULL_HANDLE) {
		return false;
	}
	const XrResult result = xrRequestBodyTrackingFidelityMETA(handle, XrBodyTrackingFidelityMETA(p_fidelity));
	if (XR_FAILED(result)) {
		report_error("request fidelity", result);
		return false;
	}
	return true;
}

int WOpenXRBodyTracking::get_fidelity() const {
	return active && is_fidelity_supported() && fidelity_status.fidelity != XR_BODY_TRACKING_FIDELITY_MAX_ENUM_META ? int(fidelity_status.fidelity) : 0;
}

int WOpenXRBodyTracking::get_joint_flags(int p_joint) const {
	ERR_FAIL_INDEX_V(p_joint, XR_BODY_JOINT_COUNT_FB, 0);
	return active ? int(joints[p_joint].locationFlags) : 0;
}

Transform3D WOpenXRBodyTracking::get_joint_pose(int p_joint) const {
	ERR_FAIL_INDEX_V(p_joint, XR_BODY_JOINT_COUNT_FB, Transform3D());
	Transform3D result;
	if (active) {
		const XrBodyJointLocationFB &joint = joints[p_joint];
		if (joint.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) {
			const XrQuaternionf &rotation = joint.pose.orientation;
			result.basis = Basis(Quaternion(rotation.x, rotation.y, rotation.z, rotation.w));
		}
		if (joint.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) {
			const XrVector3f &position = joint.pose.position;
			result.origin = Vector3(position.x, position.y, position.z);
		}
	}
	return result;
}
