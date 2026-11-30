// wgodot-changes::file
#ifndef WGODOT_PDF_DOCUMENT_H
#define WGODOT_PDF_DOCUMENT_H

#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/object/ref_counted.h"

class WPDFDocument : public RefCounted {
	GDCLASS(WPDFDocument, RefCounted);

	// PDFium's public FPDF_FILEACCESS ABI. Kept alive with the document.
	struct FileAccessBridge {
		unsigned long length = 0;
		int (*read)(void *, unsigned long, unsigned char *, unsigned long) = nullptr;
		void *user = nullptr;
	} access;
	Ref<FileAccess> file;
	void *document = nullptr;
	bool owns_library = false;
	int page_count = 0;
	Vector<Vector2> page_sizes;
	String title;
	String error_message;

	static int _read(void *p_user, unsigned long p_offset, unsigned char *p_buffer, unsigned long p_size);
	void _close_locked();

protected:
	static void _bind_methods();

public:
	Error open(const String &p_path, const String &p_library_path = String());
	Ref<Image> render_page(int p_index, int p_width, bool p_night_mode = false);
	int get_page_count() const;
	Vector<Vector2> get_page_sizes() const;
	String get_title() const;
	String get_error_message() const;
	void close();
	~WPDFDocument();
};

#endif
