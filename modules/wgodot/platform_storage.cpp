// wgodot-changes::file
#include "platform_storage.h"

#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/object/class_db.h"
#include "core/os/os.h"

#ifdef WINDOWS_ENABLED
#include <windows.h>
#include <wincrypt.h>
#endif

#ifdef ANDROID_ENABLED
#include "platform/android/java_godot_wrapper.h"
#include "platform/android/jni_utils.h"
#include "platform/android/os_android.h"
#include "platform/android/thread_jandroid.h"

namespace {
struct AndroidStorage {
	JNIEnv *env = get_jni_env();
	jobject activity = nullptr;
	jclass type = nullptr;
	bool frame = false;

	AndroidStorage() {
		if (!env || env->PushLocalFrame(24) != JNI_OK) {
			return;
		}
		frame = true;
		activity = static_cast<OS_Android *>(OS::get_singleton())->get_godot_java()->get_activity();
		if (!activity || env->ExceptionCheck()) {
			return;
		}
		jclass activity_type = env->GetObjectClass(activity);
		jmethodID get_loader = env->GetMethodID(activity_type, "getClassLoader", "()Ljava/lang/ClassLoader;");
		jobject loader = env->CallObjectMethod(activity, get_loader);
		if (!loader || env->ExceptionCheck()) {
			return;
		}
		jclass loader_type = env->GetObjectClass(loader);
		jmethodID load = env->GetMethodID(loader_type, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
		type = static_cast<jclass>(env->CallObjectMethod(loader, load, env->NewStringUTF("org.godotengine.godot.io.WPlatformStorage")));
	}

	bool check(String &r_error) {
		if (env && env->ExceptionCheck()) {
			jthrowable exception = env->ExceptionOccurred();
			env->ExceptionClear();
			jmethodID message = env->GetMethodID(env->GetObjectClass(exception), "getMessage", "()Ljava/lang/String;");
			jstring text = static_cast<jstring>(env->CallObjectMethod(exception, message));
			r_error = text ? jstring_to_string(text, env) : String("Android storage failed.");
			if (env->ExceptionCheck()) {
				env->ExceptionClear();
				r_error = "Android storage failed.";
			}
			return false;
		}
		if (!frame || !activity || !type) {
			r_error = "Android storage is unavailable.";
			return false;
		}
		return true;
	}

	jstring string(const String &p_text) {
		Char16String text = p_text.utf16();
		return env->NewString(reinterpret_cast<const jchar *>(text.get_data()), text.length());
	}

	jbyteArray bytes(const Vector<uint8_t> &p_bytes) {
		jbyteArray result = env->NewByteArray(p_bytes.size());
		if (result) {
			env->SetByteArrayRegion(result, 0, p_bytes.size(), reinterpret_cast<const jbyte *>(p_bytes.ptr()));
		}
		return result;
	}

	~AndroidStorage() {
		if (frame) {
			env->PopLocalFrame(nullptr);
		}
	}
};
} // namespace
#endif

Vector<uint8_t> WPlatformStorage::_protect(const Vector<uint8_t> &p_data, const String &p_key, bool p_encrypt) {
	error_message = String();
	Vector<uint8_t> result;
#ifdef WINDOWS_ENABLED
	CharString key = p_key.utf8();
	DATA_BLOB input = { DWORD(p_data.size()), const_cast<BYTE *>(p_data.ptr()) };
	DATA_BLOB entropy = { DWORD(key.length()), reinterpret_cast<BYTE *>(key.ptrw()) };
	DATA_BLOB output = {};
	BOOL success = p_encrypt ? CryptProtectData(&input, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output) : CryptUnprotectData(&input, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output);
	if (!success) {
		error_message = vformat("Windows could not %s saved settings (error %d).", p_encrypt ? "protect" : "decrypt", GetLastError());
		return result;
	}
	result.resize(output.cbData);
	memcpy(result.ptrw(), output.pbData, output.cbData);
	SecureZeroMemory(output.pbData, output.cbData);
	LocalFree(output.pbData);
#elif defined(ANDROID_ENABLED)
	AndroidStorage call;
	if (!call.check(error_message)) {
		return result;
	}
	jmethodID method = call.env->GetStaticMethodID(call.type, p_encrypt ? "protect" : "unprotect", "(Landroid/content/Context;Ljava/lang/String;[B)[B");
	if (!call.check(error_message)) {
		return result;
	}
	jstring key = call.string(p_key);
	jbyteArray input = call.bytes(p_data);
	if (!call.check(error_message)) {
		return result;
	}
	jbyteArray output = static_cast<jbyteArray>(call.env->CallStaticObjectMethod(call.type, method, call.activity, key, input));
	if (call.check(error_message) && output) {
		result.resize(call.env->GetArrayLength(output));
		call.env->GetByteArrayRegion(output, 0, result.size(), reinterpret_cast<jbyte *>(result.ptrw()));
		if (!call.check(error_message)) {
			result.clear();
		}
	}
#else
	error_message = "Protected settings are not supported on this platform yet.";
#endif
	return result;
}

Vector<uint8_t> WPlatformStorage::protect_data(const Vector<uint8_t> &p_data, const String &p_key) {
	return _protect(p_data, p_key, true);
}

Vector<uint8_t> WPlatformStorage::unprotect_data(const Vector<uint8_t> &p_data, const String &p_key) {
	return _protect(p_data, p_key, false);
}

String WPlatformStorage::save_picture(const String &p_filename, const Vector<uint8_t> &p_data) {
	error_message = String();
	if (p_filename != p_filename.get_file() || p_filename.is_empty()) {
		error_message = "A picture filename must not contain a directory.";
		return String();
	}
#ifdef ANDROID_ENABLED
	AndroidStorage call;
	if (!call.check(error_message)) {
		return String();
	}
	jmethodID method = call.env->GetStaticMethodID(call.type, "savePicture", "(Landroid/content/Context;Ljava/lang/String;[B)Ljava/lang/String;");
	if (!call.check(error_message)) {
		return String();
	}
	jstring name = call.string(p_filename);
	jbyteArray bytes = call.bytes(p_data);
	if (!call.check(error_message)) {
		return String();
	}
	jstring output = static_cast<jstring>(call.env->CallStaticObjectMethod(call.type, method, call.activity, name, bytes));
	return call.check(error_message) && output ? jstring_to_string(output, call.env) : String();
#else
	String directory = OS::get_singleton()->get_system_dir(OS::SYSTEM_DIR_PICTURES).path_join("VRLibrary");
	Error error = DirAccess::make_dir_recursive_absolute(directory);
	if (error != OK) {
		error_message = vformat("Could not create the pictures directory: %s.", error_names[error]);
		return String();
	}
	String path = directory.path_join(p_filename);
	Ref<FileAccess> file = FileAccess::open(path, FileAccess::WRITE, &error);
	if (file.is_null()) {
		error_message = vformat("Could not save the picture: %s.", error_names[error]);
		return String();
	}
	file->store_buffer(p_data);
	file->flush();
	if (file->get_error() != OK) {
		error_message = vformat("Could not write the picture: %s.", error_names[file->get_error()]);
		return String();
	}
	return path;
#endif
}

String WPlatformStorage::get_document_name(const String &p_path) {
	error_message = String();
#ifdef ANDROID_ENABLED
	if (p_path.begins_with("content://")) {
		AndroidStorage call;
		if (!call.check(error_message)) {
			return String();
		}
		jmethodID method = call.env->GetStaticMethodID(call.type, "documentName", "(Landroid/content/Context;Ljava/lang/String;)Ljava/lang/String;");
		if (!call.check(error_message)) {
			return String();
		}
		jstring path = call.string(p_path);
		jstring output = static_cast<jstring>(call.env->CallStaticObjectMethod(call.type, method, call.activity, path));
		return call.check(error_message) && output ? jstring_to_string(output, call.env) : String();
	}
#endif
	return p_path.get_file();
}

void WPlatformStorage::_bind_methods() {
	ClassDB::bind_method(D_METHOD("protect_data", "data", "key"), &WPlatformStorage::protect_data);
	ClassDB::bind_method(D_METHOD("unprotect_data", "data", "key"), &WPlatformStorage::unprotect_data);
	ClassDB::bind_method(D_METHOD("save_picture", "filename", "data"), &WPlatformStorage::save_picture);
	ClassDB::bind_method(D_METHOD("get_document_name", "path"), &WPlatformStorage::get_document_name);
	ClassDB::bind_method(D_METHOD("get_error_message"), &WPlatformStorage::get_error_message);
}
