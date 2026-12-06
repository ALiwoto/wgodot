// wgodot-changes::file
#include "openxr_hand_tracking_extension.h"

void OpenXRHandTrackingExtension::update_hand_aim(HandTracker &p_hand, bool p_valid) {
	if (p_hand.aim_tracker.is_null()) {
		if (!p_valid) {
			return;
		}
		p_hand.aim_tracker.instantiate();
		const XRPositionalTracker::TrackerHand hand = p_hand.godot_tracker->get_tracker_hand();
		p_hand.aim_tracker->set_tracker_hand(hand);
		p_hand.aim_tracker->set_tracker_name(hand == XRPositionalTracker::TRACKER_HAND_LEFT
				? SNAME("/user/hand_aim/left")
				: SNAME("/user/hand_aim/right"));
		XRServer::get_singleton()->add_tracker(p_hand.aim_tracker);
	}
	// The runtime can recognize the menu gesture even when the aiming pose is
	// invalid. Do not gate menu input on AIM_VALID or on individual joint poses.
	const XrHandTrackingAimFlagsFB status = p_valid ? p_hand.aim.status : 0;
	const Ref<XRControllerTracker> &tracker = p_hand.aim_tracker;
	tracker->set_input(SNAME("menu_pressed"), bool(status & XR_HAND_TRACKING_AIM_MENU_PRESSED_BIT_FB));
	tracker->set_input(SNAME("system_gesture"), bool(status & XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB));
	tracker->set_input(SNAME("index_pinch"), bool(status & XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB));
	tracker->set_input(SNAME("index_pinch_strength"), p_valid ? p_hand.aim.pinchStrengthIndex : 0.0f);
	if (status & XR_HAND_TRACKING_AIM_VALID_BIT_FB) {
		const XrPosef &pose = p_hand.aim.aimPose;
		const Transform3D transform(
				Quaternion(pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w),
				Vector3(pose.position.x, pose.position.y, pose.position.z));
		tracker->set_pose(SNAME("aim"), transform, Vector3(), Vector3());
	} else if (tracker->has_pose(SNAME("aim"))) {
		tracker->invalidate_pose(SNAME("aim"));
	}
}
