// wgodot-changes::file
#pragma once

#include "core/math/transform_3d.h"
#include "core/object/object.h"
#include "core/variant/binder_common.h"

// Native OpenXR body tracking. Joint getters use FB joint identities, raw
// reference-space metres and OpenXR location flags, without humanoid adjustments.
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
	static bool is_active();
	static float get_confidence();
	static int get_joint_flags(int p_joint);
	static Transform3D get_joint_pose(int p_joint);
};

VARIANT_ENUM_CAST(WMetaBodyTracking::Fidelity);
