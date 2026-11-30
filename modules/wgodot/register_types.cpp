// wgodot-changes::file
/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/

#include "register_types.h"
#ifndef _3D_DISABLED
#include "animation/bone_lag_modifier_3d.h"
#include "rendering/planar_reflection_3d.h"
#endif
#include "animation/affine_skeleton_2d.h"
#include "animation/animation_tracks.h"
#include "animation/gradient_noise_1d.h"
#include "animation/skinned_mesh_2d.h"
#include "codecs/animation_codec.h"
#include "codecs/audio_interactive_codec.h"
#include "codecs/curve_codec.h"
#include "codecs/image_codec.h"
#include "codecs/native_fields.h"
#include "codecs/shader_material_codec.h"
#include "codecs/resource_load_measurement.h"
#include "documents/epub_document.h"
#include "documents/pdf_document.h"
#include "platform_storage.h"
#include "object_metadata.h"
#include "math/scalar_math.h"
#include "xr/meta_body_tracking.h"
#include "core/object/class_db.h"

#include "wgodot_game_bridge.h"
#include "wgodot_pause_controller.h"
#include "wgodot_preloads.h"
#include "wgodot_wait_controller.h"


#include "modules/modules_enabled.gen.h"
#ifdef MODULE_GDSCRIPT_ENABLED
#include "serialization/serializable.h"

#include "core/object/wgodot_interface_registry.h"
#endif

#ifdef TOOLS_ENABLED
#include "core/object/class_db.h"
#include "editor/resource_reload.h"
#include "wgodot_particle_snapshot.h"
#include "rendering/render_capture.h"
#include "rendering/scene_snapshot.h"
#include "rendering/scene_traversal.h"
#include "rendering/live_scene_probe.h"
#include "rendering/capture_paths.h"
#include "rendering/particle_replay_inputs.h"
#include "rendering/render_stepper.h"
#include "audio/audio_stepper.h"
#include "editor/editor_node.h"
#include "editor/export/editor_export.h"
#include "editor/plugins/editor_plugin.h"
#include "editor/wgodot_cli_editor_plugin.h"
#include "editor/wgodot_native_export_plugin.h"

static void _native_export_editor_init() {
	Ref<WGodotNativeExportPlugin> plugin;
	plugin.instantiate();
	EditorExport::get_singleton()->add_export_plugin(plugin);
}
#endif

void initialize_wgodot_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(AffineBone2D);
		GDREGISTER_CLASS(GradientNoise1D);
		GDREGISTER_CLASS(AffineSkeleton2D);
		GDREGISTER_CLASS(Skin2D);
		GDREGISTER_CLASS(SkinnedMesh2D);
		GDREGISTER_CLASS(WAnimation);
		GDREGISTER_CLASS(WAnimationTracks);
		GDREGISTER_CLASS(WAnimationPose);
		GDREGISTER_CLASS(WPDFDocument);
		GDREGISTER_CLASS(WEPUBDocument);
		GDREGISTER_CLASS(WPlatformStorage);
#ifndef _3D_DISABLED
		GDREGISTER_CLASS(BoneLagSimulationState);
		GDREGISTER_CLASS(BoneLagModifier3D);
		GDREGISTER_CLASS(PlanarReflection3D);
#endif
		register_animation_codec();
		register_audio_interactive_codec();
		register_curve_codec();
		register_image_codec();
		register_native_resource_fields();
		register_shader_material_codec();
#if defined(TOOLS_ENABLED) && defined(DEBUG_ENABLED)
		GDREGISTER_CLASS(WResourceLoadMeasurement);
#endif
		GDREGISTER_ABSTRACT_CLASS(ObjectMetadata);
		GDREGISTER_ABSTRACT_CLASS(WScalarMath);
		GDREGISTER_ABSTRACT_CLASS(WMetaBodyTracking);
#ifdef TOOLS_ENABLED
		GDREGISTER_CLASS(WGPUParticleSnapshot);
		GDREGISTER_ABSTRACT_CLASS(WResourceReload);
		GDREGISTER_CLASS(WSceneSnapshot);
		GDREGISTER_CLASS(WSceneTraversal);
		GDREGISTER_CLASS(WLiveSceneProbe);
		GDREGISTER_CLASS(WCapturePaths);
		GDREGISTER_CLASS(WRenderCapture);
#ifdef MODULE_PARTICLE_EFFECTS_ENABLED
		GDREGISTER_CLASS(WParticleReplayInputs);
#endif
		GDREGISTER_CLASS(WRenderStepper);
		GDREGISTER_CLASS(WAudioStepper);
#endif
		WGodotPreloads::initialize();
#ifdef MODULE_GDSCRIPT_ENABLED
		WGDREGISTER_INTERFACE(JsonSerializable, "RefCounted", "modules/wgodot/serialization/serializable.h");
		WGDREGISTER_INTERFACE(BinarySerializable, "RefCounted", "modules/wgodot/serialization/serializable.h");
		WGDREGISTER_INTERFACE(ProtobufSerializable, "RefCounted", "modules/wgodot/serialization/serializable.h");
#endif
		WGodotPauseController::initialize();
		WGodotWaitController::initialize();
		WGodotGameBridge::initialize();
	}
#ifdef TOOLS_ENABLED
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		EditorPlugins::add_by_type<WGodotCLIEditorPlugin>();
		EditorNode::add_init_callback(_native_export_editor_init);
	}
#endif
}

void uninitialize_wgodot_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		unregister_shader_material_codec();
		unregister_curve_codec();
		unregister_image_codec();
		unregister_native_resource_fields();
		unregister_animation_codec();
		unregister_audio_interactive_codec();
		WGodotPreloads::deinitialize();
		WGodotGameBridge::deinitialize();
		WGodotWaitController::deinitialize();
		WGodotPauseController::deinitialize();
	}
}
