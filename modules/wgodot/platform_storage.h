// wgodot-changes::file
#ifndef WGODOT_PLATFORM_STORAGE_H
#define WGODOT_PLATFORM_STORAGE_H

#include "core/object/ref_counted.h"

// Each instance is owned by one caller/thread. Data protection uses the current
// Windows account or the Android app's keystore; keys never enter GDScript.
class WPlatformStorage : public RefCounted {
	GDCLASS(WPlatformStorage, RefCounted);
	String error_message;
	Vector<uint8_t> _protect(const Vector<uint8_t> &p_data, const String &p_key, bool p_encrypt);

protected:
	static void _bind_methods();

public:
	Vector<uint8_t> protect_data(const Vector<uint8_t> &p_data, const String &p_key);
	Vector<uint8_t> unprotect_data(const Vector<uint8_t> &p_data, const String &p_key);
	String save_picture(const String &p_filename, const Vector<uint8_t> &p_data);
	String get_document_name(const String &p_path);
	String get_error_message() const { return error_message; }
};

#endif
