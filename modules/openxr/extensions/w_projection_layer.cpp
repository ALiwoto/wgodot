// wgodot-changes::file

#include "openxr_composition_layer_extension.h"

#include "core/object/callable_mp.h"
#include "servers/rendering/rendering_server.h"

void OpenXRCompositionLayerExtension::composition_layer_set_projection_views(RID p_layer, const Transform3D &p_left, const Vector4 &p_left_fov, const Transform3D &p_right, const Vector4 &p_right_fov) {
	RenderingServer::get_singleton()->call_on_render_thread(callable_mp(this, &OpenXRCompositionLayerExtension::_composition_layer_set_projection_views_rt).bind(p_layer, p_left, p_left_fov, p_right, p_right_fov));
}

void OpenXRCompositionLayerExtension::_composition_layer_set_projection_views_rt(RID p_layer, Transform3D p_left, Vector4 p_left_fov, Transform3D p_right, Vector4 p_right_fov) {
	CompositionLayer *layer = composition_layer_owner.get_or_null(p_layer);
	ERR_FAIL_NULL(layer);
	ERR_FAIL_COND(layer->composition_layer.type != XR_TYPE_COMPOSITION_LAYER_PROJECTION);
	const Transform3D poses[2] = { p_left, p_right };
	const Vector4 fovs[2] = { p_left_fov, p_right_fov };
	for (int eye = 0; eye < 2; ++eye) {
		const Quaternion rotation = poses[eye].basis.get_rotation_quaternion();
		const Vector3 &position = poses[eye].origin;
		XrCompositionLayerProjectionView &view = layer->projection_views[eye];
		view.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
		view.pose = { { float(rotation.x), float(rotation.y), float(rotation.z), float(rotation.w) }, { float(position.x), float(position.y), float(position.z) } };
		view.fov = { float(fovs[eye].x), float(fovs[eye].y), float(fovs[eye].z), float(fovs[eye].w) };
	}
	layer->projection_views_valid = true;
}
