// wgodot-changes::file
#pragma once

#include "../util.h"
#include "openxr_extension_wrapper.h"
#include "servers/xr/xr_body_tracker.h"

class WOpenXRBodyTracking : public OpenXRExtensionWrapper {
	static WOpenXRBodyTracking *singleton;
	bool enabled = false;
	bool fidelity_enabled = false;
	XrSystemBodyTrackingPropertiesFB properties = { XR_TYPE_SYSTEM_BODY_TRACKING_PROPERTIES_FB };
	XrSystemPropertiesBodyTrackingFidelityMETA fidelity_properties = { XR_TYPE_SYSTEM_PROPERTIES_BODY_TRACKING_FIDELITY_META };
	XrBodyTrackingFidelityStatusMETA fidelity_status = { XR_TYPE_BODY_TRACKING_FIDELITY_STATUS_META };
	XrBodyTrackerFB handle = XR_NULL_HANDLE;
	XrBodyJointLocationFB joints[XR_BODY_JOINT_COUNT_FB] = {};
	Ref<XRBodyTracker> tracker;
	bool active = false;
	float confidence = 0;
	uint64_t retry_at_msec = 0;
	XrResult last_error = XR_SUCCESS;

	bool create_tracker();
	void publish_tracker();
	void invalidate();
	void report_error(const char *p_operation, XrResult p_result);
	EXT_PROTO_XRRESULT_FUNC3(xrCreateBodyTrackerFB, (XrSession), p_session, (const XrBodyTrackerCreateInfoFB *), p_info, (XrBodyTrackerFB *), p_tracker)
	EXT_PROTO_XRRESULT_FUNC1(xrDestroyBodyTrackerFB, (XrBodyTrackerFB), p_tracker)
	EXT_PROTO_XRRESULT_FUNC3(xrLocateBodyJointsFB, (XrBodyTrackerFB), p_tracker, (const XrBodyJointsLocateInfoFB *), p_info, (XrBodyJointLocationsFB *), p_locations)
	EXT_PROTO_XRRESULT_FUNC2(xrRequestBodyTrackingFidelityMETA, (XrBodyTrackerFB), p_tracker, (XrBodyTrackingFidelityMETA), p_fidelity)

public:
	WOpenXRBodyTracking();
	~WOpenXRBodyTracking() override;
	static WOpenXRBodyTracking *get_singleton() { return singleton; }
	HashMap<String, bool *> get_requested_extensions(XrVersion p_version) override;
	void *set_system_properties_and_get_next_pointer(void *p_next) override;
	void on_instance_created(XrInstance p_instance) override;
	void on_instance_destroyed() override;
	void on_session_destroyed() override;
	void on_state_stopping() override;
	void on_process() override;
	bool is_active() const { return active; }
	float get_confidence() const { return confidence; }
	bool is_fidelity_supported() const;
	bool request_fidelity(int p_fidelity);
	int get_fidelity() const;
	int get_joint_flags(int p_joint) const;
	Transform3D get_joint_pose(int p_joint) const;
};
