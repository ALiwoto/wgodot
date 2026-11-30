// wgodot-changes::file
#ifndef WGODOT_DOCUMENT_LIBRARY_PATH_H
#define WGODOT_DOCUMENT_LIBRARY_PATH_H

#include "core/config/project_settings.h"
#include "core/os/os.h"

// Document engines are native code, not Godot resources. Development loads them
// from the project; packages use the operating system's native library layout.
inline String document_library_path(const String &p_name) {
#ifdef WINDOWS_ENABLED
	const String filename = p_name + ".dll";
#ifdef TOOLS_ENABLED
	return ProjectSettings::get_singleton()->get_resource_path().path_join("native/documents/windows-x64").path_join(filename);
#else
	return OS::get_singleton()->get_executable_path().get_base_dir().path_join(filename);
#endif
#elif defined(ANDROID_ENABLED)
	const String filename = "lib" + p_name + ".so";
#ifdef TOOLS_ENABLED
	return ProjectSettings::get_singleton()->get_resource_path().path_join("native/documents/android-arm64").path_join(filename);
#else
	return filename;
#endif
#else
	return String();
#endif
}

#endif
