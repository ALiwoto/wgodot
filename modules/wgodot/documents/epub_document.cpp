// wgodot-changes::file
#include "epub_document.h"
#include "library_path.h"

#include "core/config/project_settings.h"
#include "core/io/file_access.h"
#include "core/object/class_db.h"
#include "core/os/os.h"

namespace {

// C ABI exported by RZS220sys/MuPDF's reader/mupdf_reader.h.
struct EPUBBitmap {
	const unsigned char *pixels;
	int width;
	int height;
	int stride;
};

struct MuPDFReaderAPI {
	Mutex mutex;
	void *library = nullptr;
	String path;
	int users = 0;
	void *(*create)() = nullptr;
	void (*destroy)(void *) = nullptr;
	const char *(*error)(const void *) = nullptr;
	int (*open_epub)(void *, const unsigned char *, size_t) = nullptr;
	int (*layout)(void *, float, float, float) = nullptr;
	int (*count_pages)(void *) = nullptr;
	void (*set_night_mode)(void *, int) = nullptr;
	int (*render)(void *, int, int, EPUBBitmap *) = nullptr;

	template <typename T>
	bool bind(const char *p_name, T &r_function, String &r_error) {
		void *symbol = nullptr;
		if (OS::get_singleton()->get_dynamic_library_symbol_handle(library, p_name, symbol, true) != OK) {
			r_error = vformat("The MuPDF reader library is missing %s.", p_name);
			return false;
		}
		r_function = reinterpret_cast<T>(symbol);
		return true;
	}

	Error acquire(const String &p_path, String &r_error) {
		MutexLock lock(mutex);
		if (users > 0) {
			if (path != p_path) {
				r_error = "All open EPUB documents must use the same MuPDF reader library.";
				return ERR_ALREADY_IN_USE;
			}
			users++;
			return OK;
		}
		Error result = OS::get_singleton()->open_dynamic_library(p_path, library);
		if (result != OK) {
			r_error = vformat("Could not load the MuPDF reader from %s (%s).", p_path, error_names[result]);
			return result;
		}
		bool bound = bind("mr_create", create, r_error) && bind("mr_destroy", destroy, r_error) &&
				bind("mr_error", error, r_error) && bind("mr_open_epub", open_epub, r_error) &&
				bind("mr_layout", layout, r_error) && bind("mr_page_count", count_pages, r_error) &&
				bind("mr_set_night_mode", set_night_mode, r_error) &&
				bind("mr_render", render, r_error);
		if (!bound) {
			OS::get_singleton()->close_dynamic_library(library);
			library = nullptr;
			return ERR_METHOD_NOT_FOUND;
		}
		path = p_path;
		users = 1;
		return OK;
	}

	void release() {
		MutexLock lock(mutex);
		if (--users == 0) {
			OS::get_singleton()->close_dynamic_library(library);
			library = nullptr;
			path = String();
		}
	}
};

MuPDFReaderAPI mupdf;

} // namespace

Error WEPUBDocument::open(const String &p_path, const String &p_library_path, float p_width, float p_height, float p_font_size) {
	MutexLock lock(mutex);
	_close_locked();
	error_message = String();
	Error error = OK;
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ, &error);
	if (file.is_null()) {
		error_message = vformat("Could not open EPUB: %s.", error_names[error]);
		return error;
	}
	uint64_t length = file->get_length();
	if (length == 0 || length > INT32_MAX) {
		error_message = "The EPUB is empty or exceeds the 2 GiB input limit.";
		return ERR_FILE_CANT_READ;
	}
	bytes = file->get_buffer(length);
	if ((uint64_t)bytes.size() != length) {
		error_message = "Could not read the entire EPUB.";
		_close_locked();
		return ERR_FILE_CANT_READ;
	}
	String library_path = p_library_path.is_empty() ? document_library_path("mupdf_reader") : ProjectSettings::get_singleton()->globalize_path(p_library_path);
	error = mupdf.acquire(library_path, error_message);
	if (error != OK) {
		_close_locked();
		return error;
	}
	owns_library = true;
	reader = mupdf.create();
	if (!reader) {
		error_message = "MuPDF could not allocate a reader context.";
		_close_locked();
		return ERR_OUT_OF_MEMORY;
	}
	// The wrapper borrows this buffer. Close its document before releasing bytes.
	if (!mupdf.open_epub(reader, bytes.ptr(), bytes.size())) {
		error_message = String::utf8(mupdf.error(reader));
		_close_locked();
		return ERR_FILE_CORRUPT;
	}
	error = _layout_locked(p_width, p_height, p_font_size);
	if (error != OK) {
		_close_locked();
	}
	return error;
}

Error WEPUBDocument::_layout_locked(float p_width, float p_height, float p_font_size) {
	page_count = 0;
	if (!reader) {
		error_message = "Open an EPUB before changing its layout.";
		return ERR_UNCONFIGURED;
	}
	if (!mupdf.layout(reader, p_width, p_height, p_font_size)) {
		error_message = String::utf8(mupdf.error(reader));
		return FAILED;
	}
	page_count = mupdf.count_pages(reader);
	if (page_count <= 0) {
		error_message = page_count < 0 ? String::utf8(mupdf.error(reader)) : "The EPUB contains no readable pages.";
		page_count = 0;
		return ERR_FILE_CORRUPT;
	}
	return OK;
}

Error WEPUBDocument::layout(float p_width, float p_height, float p_font_size) {
	MutexLock lock(mutex);
	error_message = String();
	return _layout_locked(p_width, p_height, p_font_size);
}

Ref<Image> WEPUBDocument::render_page(int p_index, int p_width, bool p_night_mode) {
	MutexLock lock(mutex);
	error_message = String();
	if (!reader || p_index < 0 || p_index >= page_count) {
		error_message = "EPUB rendering requires an open document and a valid page.";
		return Ref<Image>();
	}
	EPUBBitmap bitmap = {};
	mupdf.set_night_mode(reader, p_night_mode);
	if (!mupdf.render(reader, p_index, p_width, &bitmap)) {
		error_message = String::utf8(mupdf.error(reader));
		return Ref<Image>();
	}
	// The native bitmap expires on the next render. The Image owns its copy.
	Vector<uint8_t> pixels;
	int64_t row_bytes = int64_t(bitmap.width) * 3;
	if (pixels.resize(row_bytes * bitmap.height) != OK) {
		error_message = "Could not allocate the EPUB page image.";
		return Ref<Image>();
	}
	uint8_t *destination = pixels.ptrw();
	for (int row = 0; row < bitmap.height; row++) {
		memcpy(destination + row * row_bytes, bitmap.pixels + int64_t(row) * bitmap.stride, row_bytes);
	}
	return Image::create_from_data(bitmap.width, bitmap.height, false, Image::FORMAT_RGB8, pixels);
}

void WEPUBDocument::_close_locked() {
	if (reader) {
		mupdf.destroy(reader);
		reader = nullptr;
	}
	bytes.clear();
	page_count = 0;
	if (owns_library) {
		mupdf.release();
		owns_library = false;
	}
}

void WEPUBDocument::close() {
	MutexLock lock(mutex);
	_close_locked();
}

int WEPUBDocument::get_page_count() const {
	MutexLock lock(mutex);
	return page_count;
}

String WEPUBDocument::get_error_message() const {
	MutexLock lock(mutex);
	return error_message;
}

WEPUBDocument::~WEPUBDocument() {
	close();
}

void WEPUBDocument::_bind_methods() {
	ClassDB::bind_method(D_METHOD("open", "path", "library_path", "width", "height", "font_size"), &WEPUBDocument::open, DEFVAL(String()), DEFVAL(432.0f), DEFVAL(648.0f), DEFVAL(16.0f));
	ClassDB::bind_method(D_METHOD("layout", "width", "height", "font_size"), &WEPUBDocument::layout);
	ClassDB::bind_method(D_METHOD("render_page", "index", "width", "night_mode"), &WEPUBDocument::render_page, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_page_count"), &WEPUBDocument::get_page_count);
	ClassDB::bind_method(D_METHOD("get_error_message"), &WEPUBDocument::get_error_message);
	ClassDB::bind_method(D_METHOD("close"), &WEPUBDocument::close);
}
