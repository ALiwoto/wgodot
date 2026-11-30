// wgodot-changes::file
#include "meta_body_tracking.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "core/object/method_bind.h"

namespace {
Object *get_provider() {
	Engine *engine = Engine::get_singleton();
	const StringName name = SNAME("OpenXRFbBodyTrackingExtension");
	return engine->has_singleton(name) ? engine->get_singleton_object(name) : nullptr;
}

const MethodBind *get_vendor_method(Object *p_provider, const StringName &p_name, Variant::Type p_return_type, int p_argument_count) {
	if (!p_provider) {
		return nullptr;
	}
	const MethodBind *method = ClassDB::get_method(p_provider->get_class_name(), p_name);
	// The plugin is an external ABI. Validate its signature before typed ptrcall.
	ERR_FAIL_COND_V_MSG(!method || method->get_argument_count() != p_argument_count || method->get_return_info().type != p_return_type,
			nullptr, "Incompatible OpenXR Vendors body tracking method: " + p_name);
	if (p_argument_count == 1) {
		ERR_FAIL_COND_V_MSG(method->get_argument_type(0) != Variant::INT, nullptr, "Body tracking fidelity must be an integer enum.");
	}
	return method;
}
} // namespace

bool WMetaBodyTracking::is_fidelity_supported() {
	Object *provider = get_provider();
	const MethodBind *method = get_vendor_method(provider, SNAME("is_body_tracking_fidelity_supported"), Variant::BOOL, 0);
	bool supported = false;
	if (method) {
		method->ptrcall(provider, nullptr, &supported);
	}
	return supported;
}

bool WMetaBodyTracking::request_fidelity(Fidelity p_fidelity) {
	ERR_FAIL_COND_V(p_fidelity != FIDELITY_LOW && p_fidelity != FIDELITY_HIGH, false);
	if (!is_fidelity_supported()) {
		return false;
	}
	Object *provider = get_provider();
	const MethodBind *method = get_vendor_method(provider, SNAME("request_body_tracking_fidelity"), Variant::NIL, 1);
	if (!method) {
		return false;
	}
	const int64_t fidelity = p_fidelity;
	const void *arguments[] = { &fidelity };
	method->ptrcall(provider, arguments, nullptr);
	return true;
}

WMetaBodyTracking::Fidelity WMetaBodyTracking::get_fidelity() {
	if (!is_fidelity_supported()) {
		return FIDELITY_UNKNOWN;
	}
	Object *provider = get_provider();
	const MethodBind *method = get_vendor_method(provider, SNAME("get_body_tracking_fidelity_status"), Variant::INT, 0);
	int64_t fidelity = FIDELITY_UNKNOWN;
	if (method) {
		method->ptrcall(provider, nullptr, &fidelity);
	}
	ERR_FAIL_COND_V(fidelity < FIDELITY_UNKNOWN || fidelity > FIDELITY_HIGH, FIDELITY_UNKNOWN);
	return static_cast<Fidelity>(fidelity);
}

void WMetaBodyTracking::_bind_methods() {
	ClassDB::bind_static_method("WMetaBodyTracking", D_METHOD("is_fidelity_supported"), &WMetaBodyTracking::is_fidelity_supported);
	ClassDB::bind_static_method("WMetaBodyTracking", D_METHOD("request_fidelity", "fidelity"), &WMetaBodyTracking::request_fidelity);
	ClassDB::bind_static_method("WMetaBodyTracking", D_METHOD("get_fidelity"), &WMetaBodyTracking::get_fidelity);
	BIND_ENUM_CONSTANT(FIDELITY_UNKNOWN);
	BIND_ENUM_CONSTANT(FIDELITY_LOW);
	BIND_ENUM_CONSTANT(FIDELITY_HIGH);
}
