// wgodot-changes::file
#pragma once

#include "wgodot_export_target.h"

#include "core/templates/hash_map.h"
#include "core/templates/vector.h"
#include "core/variant/dictionary.h"

#include "modules/gdscript/gdscript_cache.h"
#include "modules/gdscript/gdscript_parser.h"
#include "modules/gdscript/wgodot_gd/editor/export/export_analysis.h"
#include "modules/gdscript/wgodot_gd/editor/export/export_context.h"

// Editor-only semantic input for native export. Parser references own all AST nodes.
class WGodotCppCache;
class WGodotCppProject {
	friend class WGodotCppEmitter;
	friend class WGodotCppSignatures;

public:
	struct Preload {
		String path;
		String type;
		bool asynchronous = false;
	};
	struct Class {
		String script_path;
		String cpp_name;
		GDScriptParser::ClassNode *node = nullptr;
	};

private:
	int jobs = -1;
	WGodotExportTarget target;
	WGodotGDScriptExportTransform::ExportProject export_project;
	WGodotGDScriptExportTransform::ExportContext export_context;
	WGodotGDScriptExportTransform::ExportAnalysis *export_analysis = nullptr;
	Vector<Ref<GDScriptParserRef>> parsers;
	Vector<Class> classes;
	HashMap<const GDScriptParser::ClassNode *, int> class_indices;
	HashMap<StringName, int> named_classes;
	Vector<String> resource_dependencies;
	Vector<Preload> preloads;
	Vector<String> diagnostics;
	Vector<String> warnings;
	HashMap<String, HashSet<StringName>> editor_members;

	Error prepare_sources(const Vector<String> &p_scripts);
	Error prepare_editor_only();
	void collect_classes(const String &p_script_path, GDScriptParser::ClassNode *p_class);

public:
	WGodotCppProject() = default;
	~WGodotCppProject();
	WGodotCppProject(const WGodotCppProject &) = delete;
	WGodotCppProject &operator=(const WGodotCppProject &) = delete;

	Error analyze(const PackedStringArray &p_inventory, const String &p_target = "client", int p_jobs = -1);
	static Error refresh_script_classes(const PackedStringArray &p_paths);
	const WGodotExportTarget &get_target() const { return target; }
	bool is_editor_member(const GDScriptParser::ClassNode *p_class, const StringName &p_member) const;
	const Vector<Class> &get_classes() const { return classes; }
	const Vector<Preload> &get_preloads() const { return preloads; }
	const Class *find_class(const GDScriptParser::ClassNode *p_node) const;
	const Class *find_named_class(const StringName &p_name) const;
	GDScriptParser *find_parser(const String &p_script_path) const;
	GDScriptAnalyzer *find_analyzer(const String &p_script_path) const;
	const Vector<String> &get_diagnostics() const { return diagnostics; }
	const Vector<String> &get_warnings() const { return warnings; }
	Dictionary describe() const;
	void cache_dependencies(WGodotCppCache &p_cache) const;
};
