// wgodot-changes::file
#include "openxr_composition_layer_projection.h"
#include "core/object/class_db.h"

#include "../extensions/openxr_composition_layer_extension.h"
#include "scene/resources/mesh.h"

OpenXRCompositionLayerProjection::OpenXRCompositionLayerProjection() {
	if (composition_layer_extension) {
		XrCompositionLayerProjection layer = { XR_TYPE_COMPOSITION_LAYER_PROJECTION };
		composition_layer = composition_layer_extension->composition_layer_create(reinterpret_cast<XrCompositionLayerBaseHeader *>(&layer));
	}
}

void OpenXRCompositionLayerProjection::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_views", "left_pose", "left_fov", "right_pose", "right_fov"), &OpenXRCompositionLayerProjection::set_views);
}

Ref<Mesh> OpenXRCompositionLayerProjection::_create_fallback_mesh() {
	// A scene-space quad cannot represent a stereo projection layer.
	return Ref<Mesh>();
}

void OpenXRCompositionLayerProjection::set_views(const Transform3D &p_left, const Vector4 &p_left_fov, const Transform3D &p_right, const Vector4 &p_right_fov) {
	ERR_FAIL_COND(!p_left.is_finite() || !p_right.is_finite() || !p_left_fov.is_finite() || !p_right_fov.is_finite());
	ERR_FAIL_COND(p_left_fov.x >= p_left_fov.y || p_left_fov.w >= p_left_fov.z || p_right_fov.x >= p_right_fov.y || p_right_fov.w >= p_right_fov.z);
	if (composition_layer_extension) {
		composition_layer_extension->composition_layer_set_projection_views(composition_layer, p_left, p_left_fov, p_right, p_right_fov);
	}
}
