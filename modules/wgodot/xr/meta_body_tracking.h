// wgodot-changes::file
#pragma once

#include "core/object/object.h"
#include "core/variant/binder_common.h"

// Typed access to the optional OpenXR Vendors plugin's body tracking controls.
class WMetaBodyTracking : public Object {
	GDCLASS(WMetaBodyTracking, Object);

protected:
	static void _bind_methods();

public:
	enum Fidelity {
		FIDELITY_UNKNOWN = 0,
		FIDELITY_LOW = 1,
		FIDELITY_HIGH = 2,
	};

	static bool is_fidelity_supported();
	static bool request_fidelity(Fidelity p_fidelity);
	static Fidelity get_fidelity();
};

VARIANT_ENUM_CAST(WMetaBodyTracking::Fidelity);
