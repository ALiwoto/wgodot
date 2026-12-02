// wgodot-changes::file
#include "wgodot_cpp_project.h"

#include "wgodot_cpp_ast.h"
#include "wgodot_cpp_cache.h"
#include "wgodot_cpp_memory_profile.h"

#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/object/class_db.h"
#include "core/object/script_language.h"
#include "core/string/string_builder.h"
#include "core/templates/hash_set.h"
#include "editor/editor_node.h"

#include "modules/gdscript/gdscript.h"
#include "modules/gdscript/gdscript_linter.h"
#include "modules/gdscript/wgodot_gd/editor/export/export_pass_no_export.h"
#include "modules/gdscript/wgodot_gd/partial_classes.h"

namespace {
class ResourceDependencies : public WGodotCppAstVisitor {
	bool visit(const GDScriptParser::Node *p_node) override {
		if (p_node->type == GDScriptParser::Node::PRELOAD) {
			const auto *preload = static_cast<const GDScriptParser::PreloadNode *>(p_node);
			if (preload->resource.is_valid() && !Object::cast_to<Script>(preload->resource.ptr())) {
				const String path = preload->resource->get_path();
				if (auto *existing = paths.getptr(path)) {
					existing->asynchronous &= preload->wgodot_async;
				} else {
					paths.insert(path, { path, preload->resource->get_class(), preload->wgodot_async });
				}
			}
		}
		return true;
	}

public:
	HashMap<String, WGodotCppProject::Preload> paths;
};

// Data-only scripts cannot execute their ordinary methods during resource
// loading. Their fields/defaults determine factories; runtime method bodies do
// not. Scripts with constructors, hooks, accessors or computed defaults retain
// full dependency invalidation because loading can execute that code.
class ResourceLayout : public WGodotCppAstVisitor {
	using Parser = GDScriptParser;
	HashSet<int> method_lines;
	HashSet<String> dependencies;

	void type_dependencies(const Parser::DataType &p_type) {
		if (!p_type.script_path.is_empty()) {
			dependencies.insert(p_type.script_path);
		}
		for (int i = 0; i < p_type.get_container_element_type_count(); ++i) {
			type_dependencies(p_type.get_container_element_type(i));
		}
	}

	static bool constant_default(const Parser::ExpressionNode *p_value) {
		if (!p_value || p_value->is_constant) {
			return true;
		}
		// Mutable containers are fresh values, not constant expressions, even
		// when every element is literal. Their construction cannot call scripts.
		if (p_value->type == Parser::Node::ARRAY) {
			for (const auto *element : static_cast<const Parser::ArrayNode *>(p_value)->elements) {
				if (!constant_default(element)) {
					return false;
				}
			}
			return true;
		}
		if (p_value->type == Parser::Node::DICTIONARY) {
			for (const auto &element : static_cast<const Parser::DictionaryNode *>(p_value)->elements) {
				if (!constant_default(element.key) || !constant_default(element.value)) {
					return false;
				}
			}
			return true;
		}
		if (p_value->type == Parser::Node::CALL) {
			const auto *call = static_cast<const Parser::CallNode *>(p_value);
			// Builtin constructor calls are resolved directly by name; their
			// callee identifier does not receive a metatype from the analyzer.
			if (call->get_callee_type() != Parser::Node::IDENTIFIER || call->is_super ||
					Parser::get_builtin_type(call->function_name) == Variant::VARIANT_MAX || !call->wgodot_field_initializers.is_empty()) {
				return false;
			}
			for (const auto *argument : call->arguments) {
				if (!constant_default(argument)) {
					return false;
				}
			}
			return true;
		}
		return false;
	}

	bool visit(const Parser::Node *p_node) override {
		if (p_node->type == Parser::Node::CLASS) {
			const auto *type = static_cast<const Parser::ClassNode *>(p_node);
			// Scene factories bind node methods with typed function pointers and
			// defaults. Keep their full interface/code dependencies conservative.
			if (ClassDB::is_parent_class(type->base_type.native_type, SNAME("Node"))) {
				return false;
			}
			type_dependencies(type->base_type);
			ResourceLayout parent;
			if (type->base_type.kind == Parser::DataType::CLASS && !parent.walk(type->base_type.class_type)) {
				return false;
			}
			for (const auto &member : type->members) {
				if (member.type == Parser::ClassNode::Member::ENUM_VALUE && !walk(member.enum_value.custom_value)) {
					return false;
				}
				if (member.type == Parser::ClassNode::Member::FUNCTION) {
					const StringName &name = member.function->identifier->name;
					const auto &special = GDScriptLanguage::get_singleton()->strings;
					MethodInfo native_method;
					if (name == special._init || name == special._static_init || member.function->wgodot_override ||
							(ClassDB::get_method_info(type->base_type.native_type, name, &native_method) && (native_method.flags & METHOD_FLAG_VIRTUAL))) {
						return false;
					}
				}
			}
		} else if (p_node->type == Parser::Node::FUNCTION) {
			const auto *method = static_cast<const Parser::FunctionNode *>(p_node);
			for (int line = method->start_line; line <= method->end_line; ++line) {
				method_lines.insert(line);
			}
			return true; // Runtime method signatures/bodies do not construct data.
		} else if (p_node->type == Parser::Node::VARIABLE) {
			const auto *variable = static_cast<const Parser::VariableNode *>(p_node);
			if (variable->property != Parser::VariableNode::PROP_NONE ||
					!constant_default(variable->initializer)) {
				return false;
			}
			type_dependencies(variable->type_constraint);
		} else if (p_node->type == Parser::Node::CONSTANT) {
			type_dependencies(static_cast<const Parser::ConstantNode *>(p_node)->type_constraint);
		} else if (p_node->type == Parser::Node::ENUM) {
			for (const auto &value : static_cast<const Parser::EnumNode *>(p_node)->values) {
				if (!walk(value.custom_value)) {
					return false;
				}
			}
		} else if (p_node->type == Parser::Node::ANNOTATION) {
			for (const auto *argument : static_cast<const Parser::AnnotationNode *>(p_node)->arguments) {
				if (!walk(argument)) {
					return false;
				}
			}
		} else if (p_node->is_expression()) {
			type_dependencies(static_cast<const Parser::ExpressionNode *>(p_node)->type_constraint);
			if (p_node->type == Parser::Node::PRELOAD) {
				const auto *preload = static_cast<const Parser::PreloadNode *>(p_node);
				if (preload->resource.is_valid()) {
					dependencies.insert(preload->resource->get_path());
				}
			}
		}
		for (const auto *annotation : p_node->annotations) {
			if (!walk(annotation)) {
				return false;
			}
		}
		return true;
	}

	bool descend(const Parser::Node *p_node) override {
		return p_node->type != Parser::Node::FUNCTION;
	}

public:
	PackedStringArray get_dependencies(const String &p_source) const {
		PackedStringArray result;
		for (const String &path : dependencies) {
			if (path != p_source) {
				result.push_back(path);
			}
		}
		result.sort();
		return result;
	}

	String signature(const String &p_source) const {
		const PackedStringArray lines = p_source.split("\n");
		StringBuilder layout;
		for (int line = 0; line < lines.size(); ++line) {
			if (!method_lines.has(line + 1) && !lines[line].strip_edges().is_empty()) {
				layout += lines[line] + "\n";
			}
		}
		return layout.as_string().sha256_text();
	}
};
} // namespace

WGodotCppProject::~WGodotCppProject() {
	if (export_analysis) {
		memdelete(export_analysis);
	}
}

Error WGodotCppProject::refresh_script_classes(const PackedStringArray &p_paths) {
	if (EditorNode::get_singleton()) {
		return OK; // Editor commands already refresh the filesystem before export.
	}
	LocalVector<StringName> names;
	ScriptServer::get_global_class_list(names);
	for (const StringName &name : names) {
		if (ScriptServer::get_global_class_language(name) == SNAME("GDScript")) {
			ScriptServer::remove_global_class(name);
		}
	}
	GDScriptLanguage *language = GDScriptLanguage::get_singleton();
	for (const String &path : p_paths) {
		if (path.get_extension() != "gd") {
			continue;
		}
		String base;
		bool abstract = false;
		bool tool = false;
		const String name = language->get_global_class_name(path, &base, nullptr, &abstract, &tool);
		if (name.is_empty()) {
			continue;
		}
		ERR_FAIL_COND_V_MSG(ScriptServer::is_global_class(name), ERR_ALREADY_EXISTS,
				"Duplicate global script class '" + name + "' in " + path);
		ScriptServer::add_global_class(name, base, SNAME("GDScript"), path, abstract, tool);
	}
	return OK;
}

Error WGodotCppProject::prepare_sources(const Vector<String> &p_scripts) {
	using namespace WGodotGDScriptExportTransform;

	HashSet<String> paths;
	HashSet<String> exported;
	for (const String &path : p_scripts) {
		paths.insert(path);
		if (target.includes(path)) {
			exported.insert(path);
		}
	}
	ExportProject original;
	String error_text;
	// Shared scenes can reference scripts in presentation subtrees that are
	// removed later. Keep their source available while loading the scene, but
	// only transform and compile scripts belonging to the selected target.
	Error error = original.capture(exported, paths, error_text);
	if (error != OK) {
		diagnostics.push_back(error_text);
		return error;
	}

	NoExportPass no_export;
	ExportPassOutput output(export_context);
	WGodotCppMemoryProfile::sample("no-export-begin");
	{
		ExportAnalysis analysis(original, export_context);
		const ExportAnalysisInput input{ { original, export_context }, analysis };
		error = no_export.analyze(input, error_text);
		if (error == OK) {
			error = no_export.transform(input, output, error_text);
		}
	}
	WGodotCppMemoryProfile::sample("no-export-complete");
	if (error == OK) {
		error = original.apply(output.edits, no_export.get_name(), export_project, error_text);
	}
	if (error != OK) {
		diagnostics.push_back("no_export: " + error_text);
		return error;
	}
	WGodotCppMemoryProfile::sample("editor-only-begin");
	error = prepare_editor_only();
	WGodotCppMemoryProfile::sample("editor-only-complete");
	if (error != OK) {
		return error;
	}
	export_analysis = memnew(ExportAnalysis(export_project, export_context));
	export_analysis->set_excluded_members(editor_members);
	export_analysis->parse_scripts_parallel(jobs);
	WGodotCppMemoryProfile::sample("parallel-parse-complete");
	return OK;
}

void WGodotCppProject::collect_classes(const String &p_script_path, GDScriptParser::ClassNode *p_class) {
	Class entry;
	entry.script_path = p_script_path;
	entry.cpp_name = "Game_" + (p_script_path + "::" + p_class->fqcn).sha256_text().substr(0, 16);
	entry.node = p_class;
	class_indices.insert(p_class, classes.size());
	named_classes.insert(p_class->fqcn, classes.size());
	classes.push_back(entry);
	for (const GDScriptParser::ClassNode::Member &member : p_class->members) {
		if (member.type == GDScriptParser::ClassNode::Member::CLASS) {
			collect_classes(p_script_path, member.m_class);
		}
	}
}

Error WGodotCppProject::analyze(const PackedStringArray &p_inventory, const String &p_target, int p_jobs) {
	jobs = p_jobs;
	ERR_FAIL_COND_V(!ProjectSettings::get_singleton()->is_project_loaded(), ERR_UNCONFIGURED);
	classes.clear();
	class_indices.clear();
	named_classes.clear();
	resource_dependencies.clear();
	preloads.clear();
	diagnostics.clear();
	warnings.clear();
	editor_members.clear();
	String target_error;
	Error target_result = target.load(p_target, target_error);
	if (target_result != OK) {
		diagnostics.push_back(target_error);
		return target_result;
	}
	parsers.clear();
	if (export_analysis) {
		memdelete(export_analysis);
		export_analysis = nullptr;
	}
	if (!GLOBAL_GET("wgodot/gdscript/strict_type_checking")) {
		diagnostics.push_back("Native export requires strict type checking. Enable 'wgodot/gdscript/strict_type_checking' in Project Settings.");
		return ERR_UNCONFIGURED;
	}
	if (!GLOBAL_GET("wgodot/gdscript/strict_signal_callable_checking")) {
		diagnostics.push_back("Native export requires strict signal/callable checking. Enable 'wgodot/gdscript/strict_signal_callable_checking' in Project Settings.");
		return ERR_UNCONFIGURED;
	}
	Vector<String> scripts;
	for (const String &path : p_inventory) {
		if (path.get_extension() == "gd") {
			scripts.push_back(path);
		} else if (path.get_extension() == "import") {
			String message;
			const Error error = target.read_import(path.get_basename(), message);
			if (error != OK) {
				diagnostics.push_back(message);
				return error;
			}
		}
	}
	Error error = prepare_sources(scripts);
	if (error != OK) {
		return error;
	}
	WGodotGDScriptExportTransform::ExportAnalysis::Scope scope(*export_analysis);
	ResourceDependencies dependencies;
	for (const String &path : scripts) {
		if (!target.includes(path) || !export_project.get_source(path)) {
			continue;
		}
		WGodotCppMemoryProfile::sample("script-begin", path);
		Ref<GDScriptParserRef> parser = export_analysis->get_parser(path, GDScriptParserRef::FULLY_SOLVED, error);
		WGodotCppMemoryProfile::sample("script-analyzed", path);
		if (parser.is_valid()) {
			parsers.push_back(parser);
#ifdef DEBUG_ENABLED
			GDScriptParser &tree = *parser->get_parser();
			if (error == OK) {
				GDScriptLinter linter(tree);
				error = linter.lint();
			}
			for (const GDScriptWarning &warning : tree.get_warnings()) {
				const auto location = tree.wgodot_source_location(warning.start_line);
				warnings.push_back(vformat("%s:%d: warning (%s): %s", location.path, location.line,
						GDScriptWarning::get_name_from_code(warning.code), warning.get_message()));
			}
#endif
		}
		if (error != OK) {
			if (parser.is_valid()) {
				for (const GDScriptParser::ParserError &parse_error : parser->get_parser()->get_errors()) {
					const auto location = parser->get_parser()->wgodot_source_location(parse_error.start_line);
					diagnostics.push_back(vformat("%s:%d:%d: %s", location.path, location.line, parse_error.start_column, parse_error.message));
				}
			}
			diagnostics.push_back(vformat("Cannot analyze %s for %s: %s. Dependencies must be shared or owned by this target.", path, target.get_name(), error_names[error]));
			continue;
		}
		collect_classes(path, parser->get_parser()->get_tree());
		if (!dependencies.walk(parser->get_parser()->get_tree())) {
			diagnostics.push_back("Native export encountered an unsupported syntax tree node in " + path);
		}
	}
	for (const auto &dependency : dependencies.paths) {
		if (!target.includes(dependency.key)) {
			diagnostics.push_back(target.dependency_error(dependency.key));
			continue;
		}
		resource_dependencies.push_back(dependency.key);
	}
	resource_dependencies.sort();
	for (const String &path : resource_dependencies) {
		preloads.push_back(dependencies.paths[path]);
	}
	return diagnostics.is_empty() ? OK : ERR_PARSE_ERROR;
}

const WGodotCppProject::Class *WGodotCppProject::find_named_class(const StringName &p_name) const {
	const int *index = named_classes.getptr(p_name);
	return index ? &classes[*index] : nullptr;
}

const WGodotCppProject::Class *WGodotCppProject::find_class(const GDScriptParser::ClassNode *p_node) const {
	const int *index = class_indices.getptr(p_node);
	return index ? &classes[*index] : nullptr;
}

void WGodotCppProject::cache_dependencies(WGodotCppCache &p_cache) const {
	for (const auto &parser : parsers) {
		const Vector<String> parts = WGodotPartialClasses::paths(parser->get_path());
		PackedStringArray paths;
		for (const String &part : parts) {
			if (part != parser->get_path()) {
				paths.push_back(part);
			}
		}
		for (const auto &dependency : parser->get_parser()->get_depended_parsers()) {
			paths.push_back(dependency.key);
		}
		ResourceDependencies resources;
		resources.walk(parser->get_parser()->get_tree());
		for (const auto &resource : resources.paths) {
			paths.push_back(resource.key);
		}
		paths.sort();
		p_cache.set_dependencies(parser->get_path(), paths);
		for (const String &part : parts) {
			if (part != parser->get_path()) {
				// A resource may reference any fragment. Its code dependencies
				// belong to the entire class, including constructors in other parts.
				PackedStringArray dependencies;
				dependencies.push_back(parser->get_path());
				p_cache.set_dependencies(part, dependencies);
			}
		}
		if (p_cache.is_checking_scripts()) {
			continue;
		}
		ResourceLayout layout;
		const auto *source = export_project.get_source(parser->get_path());
		if (source && layout.walk(parser->get_parser()->get_tree())) {
			// ExportSource and the AST share the composed source/line numbers.
			// Compute once, then share the construction signature across aliases.
			const String signature = layout.signature(source->get_text());
			const PackedStringArray dependencies = layout.get_dependencies(parser->get_path());
			p_cache.set_resource_signature(parser->get_path(), signature, dependencies);
			for (const String &part : parts) {
				if (part != parser->get_path()) {
					p_cache.set_resource_signature(part, signature, dependencies);
				}
			}
		}
	}
}

GDScriptParser *WGodotCppProject::find_parser(const String &p_script_path) const {
	for (const auto &parser : parsers) {
		if (parser->get_path() == p_script_path) {
			return parser->get_parser();
		}
	}
	return nullptr;
}

GDScriptAnalyzer *WGodotCppProject::find_analyzer(const String &p_script_path) const {
	for (const auto &parser : parsers) {
		if (parser->get_path() == p_script_path) {
			return parser->get_analyzer();
		}
	}
	return nullptr;
}

Dictionary WGodotCppProject::describe() const {
	Dictionary result;
	result["format"] = 1;
	result["target"] = target.get_name();
	result["script_count"] = parsers.size();
	result["resource_dependencies"] = resource_dependencies;
	Array preload_list;
	for (const Preload &preload : preloads) {
		Dictionary entry;
		entry["path"] = preload.path;
		entry["type"] = preload.type;
		entry["async"] = preload.asynchronous;
		preload_list.push_back(entry);
	}
	result["preloads"] = preload_list;
	result["diagnostics"] = diagnostics;
	result["warnings"] = warnings;
	result["warning_count"] = warnings.size();
	Array class_list;
	for (const Class &entry : classes) {
		Dictionary description;
		description["source"] = entry.script_path;
		description["name"] = entry.node->fqcn;
		description["cpp_name"] = entry.cpp_name;
		description["base"] = entry.node->base_type.to_string();
		description["interface"] = entry.node->wgodot_is_interface;
		Array members;
		for (const GDScriptParser::ClassNode::Member &member : entry.node->members) {
			Dictionary item;
			item["name"] = member.get_name();
			item["kind"] = int(member.type);
			if (member.type == GDScriptParser::ClassNode::Member::FUNCTION) {
				item["return_type"] = member.function->return_type_constraint.to_string();
				item["async"] = member.function->is_coroutine;
				item["static"] = member.function->is_static;
				Array parameters;
				for (const GDScriptParser::ParameterNode *parameter : member.function->parameters) {
					Dictionary argument;
					argument["name"] = parameter->identifier->name;
					argument["type"] = parameter->type_constraint.to_string();
					parameters.push_back(argument);
				}
				item["parameters"] = parameters;
			} else if (member.type == GDScriptParser::ClassNode::Member::VARIABLE) {
				item["type"] = member.variable->type_constraint.to_string();
				item["static"] = member.variable->is_static;
				item["onready"] = member.variable->onready;
				item["exported"] = member.variable->exported;
			}
			members.push_back(item);
		}
		description["members"] = members;
		class_list.push_back(description);
	}
	result["classes"] = class_list;
	return result;
}
