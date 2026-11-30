// wgodot-changes::file
#include "pdf_document.h"
#include "library_path.h"

#include "core/config/project_settings.h"
#include "core/object/class_db.h"
#include "core/os/mutex.h"
#include "core/os/os.h"

#include <climits>

namespace {

// Signatures from PDFium public/fpdfview.h and fpdf_progressive.h (branch 8179).
// No PDFium call, including initialization and destruction, may overlap another.
#ifdef WINDOWS_ENABLED
#define PDF_CALL __stdcall
#else
#define PDF_CALL
#endif

struct PDFColorScheme {
	unsigned long path_fill;
	unsigned long path_stroke;
	unsigned long text_fill;
	unsigned long text_stroke;
};

struct PDFPause {
	int version = 1;
	int (*need_to_pause)(PDFPause *) = [](PDFPause *) { return 0; };
	void *user = nullptr;
};

struct PDFPageSize {
	float width;
	float height;
};

struct PDFiumAPI {
	Mutex mutex;
	void *library = nullptr;
	String path;
	int users = 0;
	void (PDF_CALL *init)() = nullptr;
	void (PDF_CALL *destroy)() = nullptr;
	void *(PDF_CALL *load_document)(void *, const char *) = nullptr;
	void (PDF_CALL *close_document)(void *) = nullptr;
	unsigned long (PDF_CALL *last_error)() = nullptr;
	int (PDF_CALL *count_pages)(void *) = nullptr;
	int (PDF_CALL *page_size)(void *, int, PDFPageSize *) = nullptr;
	unsigned long (PDF_CALL *metadata)(void *, const char *, void *, unsigned long) = nullptr;
	void *(PDF_CALL *load_page)(void *, int) = nullptr;
	void (PDF_CALL *close_page)(void *) = nullptr;
	float (PDF_CALL *page_width)(void *) = nullptr;
	float (PDF_CALL *page_height)(void *) = nullptr;
	void *(PDF_CALL *create_bitmap)(int, int, int, void *, int) = nullptr;
	void (PDF_CALL *destroy_bitmap)(void *) = nullptr;
	int (PDF_CALL *fill_bitmap)(void *, int, int, int, int, unsigned long) = nullptr;
	void (PDF_CALL *render)(void *, void *, int, int, int, int, int, int) = nullptr;
	int (PDF_CALL *render_colors)(void *, void *, int, int, int, int, int, int, const PDFColorScheme *, PDFPause *) = nullptr;
	int (PDF_CALL *render_continue)(void *, PDFPause *) = nullptr;
	void (PDF_CALL *render_close)(void *) = nullptr;

	template <typename T>
	bool bind(const char *p_name, T &r_function, String &r_error) {
		void *symbol = nullptr;
		if (OS::get_singleton()->get_dynamic_library_symbol_handle(library, p_name, symbol, true) != OK) {
			r_error = vformat("PDFium is missing the required function %s.", p_name);
			return false;
		}
		r_function = reinterpret_cast<T>(symbol);
		return true;
	}

	Error acquire(const String &p_path, String &r_error) {
		if (users > 0) {
			if (path != p_path) {
				r_error = "All open PDF documents must use the same PDFium library.";
				return ERR_ALREADY_IN_USE;
			}
			users++;
			return OK;
		}
		Error error = OS::get_singleton()->open_dynamic_library(p_path, library);
		if (error != OK) {
			r_error = vformat("Could not load PDFium from %s (%s).", p_path, error_names[error]);
			return error;
		}
		bool bound = bind("FPDF_InitLibrary", init, r_error) &&
				bind("FPDF_DestroyLibrary", destroy, r_error) &&
				bind("FPDF_LoadCustomDocument", load_document, r_error) &&
				bind("FPDF_CloseDocument", close_document, r_error) &&
				bind("FPDF_GetLastError", last_error, r_error) &&
				bind("FPDF_GetPageCount", count_pages, r_error) &&
				bind("FPDF_GetPageSizeByIndexF", page_size, r_error) &&
				bind("FPDF_GetMetaText", metadata, r_error) &&
				bind("FPDF_LoadPage", load_page, r_error) &&
				bind("FPDF_ClosePage", close_page, r_error) &&
				bind("FPDF_GetPageWidthF", page_width, r_error) &&
				bind("FPDF_GetPageHeightF", page_height, r_error) &&
				bind("FPDFBitmap_CreateEx", create_bitmap, r_error) &&
				bind("FPDFBitmap_Destroy", destroy_bitmap, r_error) &&
				bind("FPDFBitmap_FillRect", fill_bitmap, r_error) &&
				bind("FPDF_RenderPageBitmap", render, r_error) &&
				bind("FPDF_RenderPageBitmapWithColorScheme_Start", render_colors, r_error) &&
				bind("FPDF_RenderPage_Continue", render_continue, r_error) &&
				bind("FPDF_RenderPage_Close", render_close, r_error);
		if (!bound) {
			OS::get_singleton()->close_dynamic_library(library);
			library = nullptr;
			return ERR_METHOD_NOT_FOUND;
		}
		init();
		path = p_path;
		users = 1;
		return OK;
	}

	void release() {
		if (--users == 0) {
			destroy();
			OS::get_singleton()->close_dynamic_library(library);
			library = nullptr;
			path = String();
		}
	}
};

PDFiumAPI pdfium;

} // namespace

int WPDFDocument::_read(void *p_user, unsigned long p_offset, unsigned char *p_buffer, unsigned long p_size) {
	FileAccess *source = static_cast<FileAccess *>(p_user);
	source->seek(p_offset);
	return source->get_buffer(p_buffer, p_size) == p_size;
}

Error WPDFDocument::open(const String &p_path, const String &p_library_path) {
	MutexLock lock(pdfium.mutex);
	_close_locked();
	error_message = String();
	Error error = OK;
	file = FileAccess::open(p_path, FileAccess::READ, &error);
	if (file.is_null()) {
		error_message = vformat("Could not open PDF: %s.", error_names[error]);
		return error;
	}
	if (file->get_length() == 0 || file->get_length() > ULONG_MAX) {
		error_message = "The PDF is empty or exceeds this platform's PDFium file-size limit.";
		_close_locked();
		return ERR_FILE_CANT_READ;
	}
	String library_path = p_library_path.is_empty() ? document_library_path("pdfium") : ProjectSettings::get_singleton()->globalize_path(p_library_path);
	error = pdfium.acquire(library_path, error_message);
	if (error != OK) {
		_close_locked();
		return error;
	}
	owns_library = true;
	access.length = (unsigned long)file->get_length();
	access.read = _read;
	access.user = file.ptr();
	document = pdfium.load_document(&access, nullptr);
	if (!document) {
		unsigned long code = pdfium.last_error();
		error_message = code == 4 ? "This PDF requires a password." : vformat("PDFium could not open this document (error %d).", code);
		_close_locked();
		return code == 4 ? ERR_UNAUTHORIZED : ERR_FILE_CORRUPT;
	}
	page_count = pdfium.count_pages(document);
	if (page_count <= 0) {
		error_message = "This PDF contains no readable pages.";
		_close_locked();
		return ERR_FILE_CORRUPT;
	}
	page_sizes.resize(page_count);
	for (int index = 0; index < page_count; index++) {
		PDFPageSize size = {};
		if (!pdfium.page_size(document, index, &size) ||
				!Math::is_finite(size.width) || !Math::is_finite(size.height) || size.width <= 0 || size.height <= 0) {
			error_message = vformat("PDF page %d has invalid dimensions.", index + 1);
			_close_locked();
			return ERR_FILE_CORRUPT;
		}
		page_sizes.write[index] = Vector2(size.width, size.height);
	}
	unsigned long title_bytes = pdfium.metadata(document, "Title", nullptr, 0);
	if (title_bytes >= 2 && title_bytes <= INT_MAX && title_bytes % 2 == 0) {
		Vector<char16_t> text;
		text.resize(title_bytes / 2);
		if (pdfium.metadata(document, "Title", text.ptrw(), title_bytes) == title_bytes) {
			title = String::utf16(text.ptr(), text.size() - 1);
		}
	}
	return OK;
}

Ref<Image> WPDFDocument::render_page(int p_index, int p_width, bool p_night_mode) {
	MutexLock lock(pdfium.mutex);
	error_message = String();
	if (!document || p_index < 0 || p_index >= page_count || p_width < 1 || p_width > 16384) {
		error_message = "PDF rendering requires an open document, a valid page and a width of 1-16384 pixels.";
		return Ref<Image>();
	}
	void *page = pdfium.load_page(document, p_index);
	if (!page) {
		error_message = vformat("PDFium could not load page %d (error %d).", p_index + 1, pdfium.last_error());
		return Ref<Image>();
	}
	double width = pdfium.page_width(page);
	double height = pdfium.page_height(page);
	double pixel_height = Math::ceil(height * p_width / width);
	if (!Math::is_finite(width) || !Math::is_finite(height) || width <= 0 || height <= 0 ||
			!Math::is_finite(pixel_height) || pixel_height < 1 || pixel_height > 16384 || pixel_height * p_width > 32000000) {
		pdfium.close_page(page);
		error_message = "The PDF page dimensions are invalid or exceed the 32-megapixel rendering limit.";
		return Ref<Image>();
	}
	int rows = (int)pixel_height;
	Vector<uint8_t> pixels;
	if (pixels.resize(int64_t(p_width) * rows * 4) != OK) {
		pdfium.close_page(page);
		error_message = "Could not allocate the PDF page bitmap.";
		return Ref<Image>();
	}
	// BGRA bitmap + FPDF_REVERSE_BYTE_ORDER produces Godot's RGBA8 directly.
	void *bitmap = pdfium.create_bitmap(p_width, rows, 4, pixels.ptrw(), p_width * 4);
	if (!bitmap) {
		pdfium.close_page(page);
		error_message = "PDFium could not create the page bitmap.";
		return Ref<Image>();
	}
	pdfium.fill_bitmap(bitmap, 0, 0, p_width, rows, p_night_mode ? 0xff000000UL : 0xffffffffUL);
	bool rendered = true;
	if (p_night_mode) {
		// PDFium recolors paths/text at draw time and retains image colors.
		const PDFColorScheme scheme = { 0xff000000UL, 0xffffffffUL, 0xffffffffUL, 0xffffffffUL };
		PDFPause pause;
		int status = pdfium.render_colors(bitmap, page, 0, 0, p_width, rows, 0, 0x01 | 0x10, &scheme, &pause);
		while (status == 1) { // FPDF_RENDER_TOBECONTINUED
			status = pdfium.render_continue(page, &pause);
		}
		rendered = status == 2; // FPDF_RENDER_DONE
		pdfium.render_close(page);
	} else {
		pdfium.render(bitmap, page, 0, 0, p_width, rows, 0, 0x01 | 0x10);
	}
	pdfium.destroy_bitmap(bitmap);
	pdfium.close_page(page);
	if (!rendered) {
		error_message = "PDFium could not render this page in night mode.";
		return Ref<Image>();
	}
	return Image::create_from_data(p_width, rows, false, Image::FORMAT_RGBA8, pixels);
}

void WPDFDocument::_close_locked() {
	if (document) {
		pdfium.close_document(document);
		document = nullptr;
	}
	file.unref();
	access = FileAccessBridge();
	page_count = 0;
	page_sizes.clear();
	title = String();
	if (owns_library) {
		pdfium.release();
		owns_library = false;
	}
}

void WPDFDocument::close() {
	MutexLock lock(pdfium.mutex);
	_close_locked();
}

int WPDFDocument::get_page_count() const {
	MutexLock lock(pdfium.mutex);
	return page_count;
}

Vector<Vector2> WPDFDocument::get_page_sizes() const {
	MutexLock lock(pdfium.mutex);
	return page_sizes;
}

String WPDFDocument::get_error_message() const {
	MutexLock lock(pdfium.mutex);
	return error_message;
}

String WPDFDocument::get_title() const {
	MutexLock lock(pdfium.mutex);
	return title;
}

WPDFDocument::~WPDFDocument() {
	close();
}

void WPDFDocument::_bind_methods() {
	ClassDB::bind_method(D_METHOD("open", "path", "library_path"), &WPDFDocument::open, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("render_page", "index", "width", "night_mode"), &WPDFDocument::render_page, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_page_count"), &WPDFDocument::get_page_count);
	ClassDB::bind_method(D_METHOD("get_page_sizes"), &WPDFDocument::get_page_sizes);
	ClassDB::bind_method(D_METHOD("get_title"), &WPDFDocument::get_title);
	ClassDB::bind_method(D_METHOD("get_error_message"), &WPDFDocument::get_error_message);
	ClassDB::bind_method(D_METHOD("close"), &WPDFDocument::close);
}
