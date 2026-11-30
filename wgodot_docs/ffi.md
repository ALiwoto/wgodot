# Typed foreign-function calls

Deferred proposal; do not implement until explicitly requested. Keep the current
document bindings in the engine for now.

## Goal and development workflow

Let project GDScript call an existing native library's C ABI directly. The same
declarations must work in interpreted GDScript and gd2cpp, with strict types.

The Android editor must support development on Quest with scripts and existing
ARM64 libraries alone. No generated project adapter DLL/SO, handwritten C++ glue,
or per-project native compilation may be required for interpreted execution.
Compile the generic FFI backend into WGodot once. Ordinary script/declaration edits
then use that installed editor. gd2cpp remains an explicit native build step.

## Proposed language boundary

Illustrative syntax, not an implemented or finalized grammar:

```gdscript
@native_library("pdfium")
@static_class
class_name PDFium

@extern("FPDF_GetPageCount")
static func get_page_count(document: PDFDocumentHandle) -> int32
```

Library/symbol identities and function signatures are declaration-time constants.
Opaque handles have distinct types; do not represent them as interchangeable
integers or Godot Objects. Native declarations must match the library's published
ABI: symbol lookup cannot infer parameter types from a DLL/SO.

Extend the existing scalar-type system with the required signed/unsigned widths
and platform C types (`size_t`, `long`, etc.). Preserve consistent VM/native
semantics, including full-range unsigned values. Support typed pointers, nullable
handles, C struct layout/alignment, strings, input/output buffers and callbacks.
An ordinary GDScript object/record is not automatically a C-layout struct.

## Execution

- **GDScript:** analyze the declaration, resolve the symbol and prepare its ABI
  call description once. A VM native-call operation uses the cached function
  address and call description. The generic backend handles target CPU registers,
  stack placement and return values; no project code generation or compiler.
- **gd2cpp:** emit exact typed C++ calls through cached library function pointers
  (or linked symbols where explicitly configured). No interpreter FFI dispatch.
- No GDExtension, ClassDB method dispatch or reflection-based argument discovery.
  Avoid per-call symbol/name lookups. Keep library-specific names and behavior
  out of the compiler and engine runtime.
- Preserve WResPath/resource-ID processing. Native library discovery/packaging is
  an OS-loading concern, separate from Godot resource identity.

A generic FFI implementation such as [libffi](https://sourceware.org/libffi/) is a
candidate, not an approved dependency. Select/review its source under the project's
dependency rules before adoption. Do not replace it with generated per-project
adapters: that rejects the required headset workflow.

## Lifetime and thread contracts

Specify owned versus borrowed handles/buffers, allocator/free pairing, retained
arguments, constness and invalidation. Keep native libraries loaded while their
objects or callbacks remain alive. Pin/retain backing storage where required;
do not allow a native pointer to outlive its script buffer.

Callbacks need concrete signatures, stable lifetime and explicit thread rules.
Support the synchronous callbacks required by the migration example; do not
silently enter the VM from arbitrary native threads. Check ABI/platform support
and missing symbols at binding initialization. Unsupported signatures fail clearly.

Begin with C ABIs. Arbitrary C++ class layouts, exceptions and compiler-specific
ABIs are not implicitly supported; a library may need a separately supplied C ABI.

## Migration example

`modules/wgodot/documents/` is a future migration target, especially
`pdf_document.cpp` and `epub_document.cpp`. Move library declarations and document
behavior into the consuming project's GDScript once FFI supports their needs.
Keep current bindings until equivalent behavior works in both execution modes.

Concrete requirements include PDFium's file-access struct/read callback, serialized
PDFium calls, opaque document/page/bitmap handles, platform-sized C integers and
MuPDF's borrowed pixel buffer, which expires on subsequent rendering. Preserve
page rendering, metadata and night colors. The existing PDFium and MuPDF binaries
remain the rendering engines; FFI does not reimplement them.
