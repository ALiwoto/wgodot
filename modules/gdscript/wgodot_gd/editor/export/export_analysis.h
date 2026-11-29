// wgodot-changes::file

#pragma once

#include "export_project.h"

#include "modules/gdscript/gdscript_cache.h"

namespace WGodotGDScriptExportTransform {

class ExportContext;

// Owns all language-front-end state for one fixed project revision.
class ExportAnalysis {
	const ExportProject &project;
	const ExportContext &artifacts;
	HashMap<String, Ref<GDScriptParserRef>> parsers;
	HashMap<String, Ref<GDScript>> scripts;
	HashMap<StringName, String> global_classes;
	HashMap<String, StringName> external_native_bases;
	HashMap<String, HashSet<StringName>> excluded_members;
	HashMap<uint64_t, String> decoded_string_resources;
	bool strings_decoded = false;
	bool for_export = true;
	static thread_local ExportAnalysis *active;

public:
	// Bridges Godot's static cache APIs without replacing or populating the
	// editor cache. The scope never outlives the analysis operation using it.
	class Scope {
		ExportAnalysis *previous = nullptr;

	public:
		explicit Scope(ExportAnalysis &p_analysis);
		// A null scope uses real compiled scripts for resource initialization.
		explicit Scope(ExportAnalysis *p_analysis);
		~Scope();
		Scope(const Scope &) = delete;
		Scope &operator=(const Scope &) = delete;
	};

	ExportAnalysis(const ExportProject &p_project, const ExportContext &p_artifacts, bool p_for_export = true);
	~ExportAnalysis();
	ExportAnalysis(const ExportAnalysis &) = delete;
	ExportAnalysis &operator=(const ExportAnalysis &) = delete;
	static ExportAnalysis *get_active() { return active; }
	bool is_for_export() const { return for_export; }
	Vector<Ref<GDScriptParserRef>> prepare_parsers();
	void parse_scripts_parallel(int p_jobs = -1);
	void set_excluded_members(const HashMap<String, HashSet<StringName>> &p_members) { excluded_members = p_members; }
	bool is_excluded_member(const String &p_class, const StringName &p_member) const;
	const HashMap<uint64_t, String> &get_decoded_string_resources();
	bool is_global_class(const StringName &p_name) const { return global_classes.has(p_name); }
	String get_global_class_path(const StringName &p_name) const;
	StringName get_global_class_native_base(const StringName &p_name);
	String resolve_path(const String &p_path) const;
	const ExportSource *get_source(const String &p_path) const;
	Ref<GDScriptParserRef> get_parser(const String &p_path, GDScriptParserRef::Status p_status, Error &r_error);
	Ref<GDScript> get_shallow_script(const String &p_path, Error &r_error);
	Error analyze_scripts(bool p_bodies, String &r_error);
};

} // namespace WGodotGDScriptExportTransform
