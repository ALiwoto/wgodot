// wgodot-changes::file
#include "register_types.h"

#include "core/object/class_db.h"
#include "modules/wgodot/documents/epub_document.h"
#include "modules/wgodot/documents/pdf_document.h"
#include "modules/wgodot/platform_storage.h"
#ifndef XR_DISABLED
#include "modules/wgodot/xr/meta_body_tracking.h"
#endif

void initialize_wgodot_runtime_module(ModuleInitializationLevel p_level) {
	// These Object/RefCounted APIs must exist before native game classes register
	// their typed fields at the SCENE initialization level.
	if (p_level == MODULE_INITIALIZATION_LEVEL_CORE) {
		GDREGISTER_CLASS(WPDFDocument);
		GDREGISTER_CLASS(WEPUBDocument);
		GDREGISTER_CLASS(WPlatformStorage);
#ifndef XR_DISABLED
		GDREGISTER_ABSTRACT_CLASS(WMetaBodyTracking);
#endif
	}
}

void uninitialize_wgodot_runtime_module(ModuleInitializationLevel p_level) {
}
