// wgodot-changes::file
#pragma once

#include "openxr_composition_layer.h"

// Stereo images in a side-by-side SubViewport, using the original render poses
// for runtime reprojection. Shares the existing composition-layer swapchain,
// visibility, ordering and session lifecycle; never creates a second XR session.
class OpenXRCompositionLayerProjection : public OpenXRCompositionLayer {
	GDCLASS(OpenXRCompositionLayerProjection, OpenXRCompositionLayer);

protected:
	static void _bind_methods();
	virtual Ref<Mesh> _create_fallback_mesh() override;
	virtual XrStructureType _get_openxr_type() const override { return XR_TYPE_COMPOSITION_LAYER_PROJECTION; }

public:
	void set_diagnostics(bool p_enabled);
	void set_diagnostic_frame(int64_t p_frame);
	PackedInt64Array take_diagnostics();
	// Poses are in OpenXR reference space, in metres. FOV components are left,
	// right, up, down angles in radians. Set these with the corresponding image.
	void set_views(const Transform3D &p_left, const Vector4 &p_left_fov, const Transform3D &p_right, const Vector4 &p_right_fov);
	OpenXRCompositionLayerProjection();
};
