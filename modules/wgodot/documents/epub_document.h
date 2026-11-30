// wgodot-changes::file
#ifndef WGODOT_EPUB_DOCUMENT_H
#define WGODOT_EPUB_DOCUMENT_H

#include "core/io/image.h"
#include "core/object/ref_counted.h"
#include "core/os/mutex.h"

class WEPUBDocument : public RefCounted {
	GDCLASS(WEPUBDocument, RefCounted);

	mutable Mutex mutex;
	Vector<uint8_t> bytes;
	void *reader = nullptr;
	bool owns_library = false;
	int page_count = 0;
	String error_message;
	void _close_locked();
	Error _layout_locked(float p_width, float p_height, float p_font_size);

protected:
	static void _bind_methods();

public:
	Error open(const String &p_path, const String &p_library_path = String(), float p_width = 432.0f, float p_height = 648.0f, float p_font_size = 16.0f);
	Error layout(float p_width, float p_height, float p_font_size);
	Ref<Image> render_page(int p_index, int p_width, bool p_night_mode = false);
	int get_page_count() const;
	String get_error_message() const;
	void close();
	~WEPUBDocument();
};

#endif
