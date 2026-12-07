// wgodot-changes::file
#include "w_meta_body_tracking.h"

#include "core/object/class_db.h"
#include "modules/modules_enabled.gen.h"
#ifdef MODULE_OPENXR_ENABLED
#include "modules/openxr/extensions/w_body_tracking.h"
#endif

bool WMetaBodyTracking::is_fidelity_supported() {
#ifdef MODULE_OPENXR_ENABLED
	const auto *provider = WOpenXRBodyTracking::get_singleton();
	return provider && provider->is_fidelity_supported();
#else
	return false;
#endif
}

bool WMetaBodyTracking::request_fidelity(Fidelity p_fidelity) {
	ERR_FAIL_COND_V(p_fidelity != FIDELITY_LOW && p_fidelity != FIDELITY_HIGH, false);
#ifdef MODULE_OPENXR_ENABLED
	auto *provider = WOpenXRBodyTracking::get_singleton();
	return provider && provider->request_fidelity(p_fidelity);
#else
	return false;
#endif
}

WMetaBodyTracking::Fidelity WMetaBodyTracking::get_fidelity() {
#ifdef MODULE_OPENXR_ENABLED
	const auto *provider = WOpenXRBodyTracking::get_singleton();
	return provider ? Fidelity(provider->get_fidelity()) : FIDELITY_UNKNOWN;
#else
	return FIDELITY_UNKNOWN;
#endif
}

bool WMetaBodyTracking::is_active() {
#ifdef MODULE_OPENXR_ENABLED
	const auto *provider = WOpenXRBodyTracking::get_singleton();
	return provider && provider->is_active();
#else
	return false;
#endif
}

float WMetaBodyTracking::get_confidence() {
#ifdef MODULE_OPENXR_ENABLED
	const auto *provider = WOpenXRBodyTracking::get_singleton();
	return provider ? provider->get_confidence() : 0;
#else
	return 0;
#endif
}

int WMetaBodyTracking::get_joint_flags(int p_joint) {
#ifdef MODULE_OPENXR_ENABLED
	const auto *provider = WOpenXRBodyTracking::get_singleton();
	return provider ? provider->get_joint_flags(p_joint) : 0;
#else
	return 0;
#endif
}

Transform3D WMetaBodyTracking::get_joint_pose(int p_joint) {
#ifdef MODULE_OPENXR_ENABLED
	const auto *provider = WOpenXRBodyTracking::get_singleton();
	return provider ? provider->get_joint_pose(p_joint) : Transform3D();
#else
	return Transform3D();
#endif
}

void WMetaBodyTracking::_bind_methods() {
	ClassDB::bind_static_method("WMetaBodyTracking", D_METHOD("is_fidelity_supported"), &WMetaBodyTracking::is_fidelity_supported);
	ClassDB::bind_static_method("WMetaBodyTracking", D_METHOD("request_fidelity", "fidelity"), &WMetaBodyTracking::request_fidelity);
	ClassDB::bind_static_method("WMetaBodyTracking", D_METHOD("get_fidelity"), &WMetaBodyTracking::get_fidelity);
	ClassDB::bind_static_method("WMetaBodyTracking", D_METHOD("is_active"), &WMetaBodyTracking::is_active);
	ClassDB::bind_static_method("WMetaBodyTracking", D_METHOD("get_confidence"), &WMetaBodyTracking::get_confidence);
	ClassDB::bind_static_method("WMetaBodyTracking", D_METHOD("get_joint_flags", "joint"), &WMetaBodyTracking::get_joint_flags);
	ClassDB::bind_static_method("WMetaBodyTracking", D_METHOD("get_joint_pose", "joint"), &WMetaBodyTracking::get_joint_pose);
	BIND_ENUM_CONSTANT(FIDELITY_UNKNOWN);
	BIND_ENUM_CONSTANT(FIDELITY_LOW);
	BIND_ENUM_CONSTANT(FIDELITY_HIGH);
}
