// wgodot-changes::file
#include "wgodot_cpp_emitter.h"
#include "wgodot_cpp_names.h"

#include "core/variant/wgodot_text_arguments.h"

#include "modules/gdscript/gdscript_utility_functions.h"
#include "modules/gdscript/wgodot_gd/enum_queries.h"

using Parser = GDScriptParser;
using namespace WGodotCppNames;

String WGodotCppEmitter::variant_type(Variant::Type p_type) const {
	return "Variant::Type(" + itos(p_type) + ")";
}

WGodotCppEmitter::Value WGodotCppEmitter::builtin_call(const Parser::CallNode *p_call) {
	const auto *subscript = static_cast<const Parser::SubscriptNode *>(p_call->callee);
	const auto *base = subscript->base;
	auto base_type = expression_type(base);
	if (const auto *enumeration = WGodotGDScriptEnumQueries::membership_type(p_call)) {
		const Vector<int64_t> values = WGodotGDScriptEnumQueries::unique_values(*enumeration);
		Value argument = lower(p_call->arguments[0]);
		Value result;
		result.effects = argument.effects;
		// A getter or function argument must run once even when two comparisons use it.
		argument.borrowed = false;
		materialize(argument, result.setup);
		const String value = convert_value(argument, "int64_t");
		result.cpp_type = "bool";
		if (values.is_empty()) {
			result.code = "false";
		} else if (values.size() == 1) {
			result.code = value + " == " + literal(values[0], p_call);
		} else if (WGodotGDScriptEnumQueries::is_contiguous(values)) {
			result.code = value + " >= " + literal(values[0], p_call) + " && " + value + " <= " + literal(values[values.size() - 1], p_call);
		} else {
			result.code = "([&]() -> bool { switch (" + value + ") {\n";
			for (int64_t member : values) {
				result.code += "case " + literal(member, p_call) + ":\n";
			}
			result.code += "return true;\ndefault: return false;\n} }())";
		}
		return result;
	}
	// The analyzer resolves a builtin class name locally for static calls; it
	// intentionally leaves the receiver IdentifierNode's datatype unresolved.
	if (base->type == Parser::Node::IDENTIFIER) {
		const StringName name = static_cast<const Parser::IdentifierNode *>(base)->name;
		const Variant::Type builtin = Parser::get_builtin_type(name);
		if (builtin < Variant::VARIANT_MAX) {
			base_type.kind = Parser::DataType::BUILTIN;
			base_type.builtin_type = builtin;
			base_type.is_meta_type = true;
		}
	}
	if (base_type.kind != Parser::DataType::BUILTIN || !Variant::has_builtin_method(base_type.builtin_type, p_call->function_name)) {
		unsupported(p_call, "builtin call " + String(p_call->function_name));
		return String();
	}
	if (base_type.wgodot_value && !base_type.is_meta_type && !expression_overrides.has(base) &&
			!Variant::is_builtin_method_static(base_type.builtin_type, p_call->function_name) &&
			!Variant::is_builtin_method_const(base_type.builtin_type, p_call->function_name)) {
		const bool local = base->type == Parser::Node::IDENTIFIER && local_source(static_cast<const Parser::IdentifierNode *>(base));
		if (!local) {
			return value_container_call(p_call);
		}
	}
	if (!base_type.is_meta_type && (base_type.builtin_type == Variant::CALLABLE || base_type.builtin_type == Variant::SIGNAL)) {
		return callback_call(p_call);
	}
	if (is_warray(base_type) && !base_type.is_meta_type) {
		return warray_call(p_call);
	}
	if (is_wdictionary(base_type) && !base_type.is_meta_type) {
		return wdictionary_call(p_call);
	}
	if (is_packed(base_type) && !base_type.is_meta_type) {
		return packed_call(p_call);
	}
	bool named_format = false;
	if ((base_type.builtin_type == Variant::STRING || base_type.builtin_type == Variant::STRING_NAME) && p_call->function_name == SNAME("format") && !p_call->arguments.is_empty()) {
		const auto values_type = expression_type(p_call->arguments[0]);
		named_format = is_wdictionary(values_type) &&
				values_type.get_container_element_type(0).kind == Parser::DataType::BUILTIN && values_type.get_container_element_type(0).builtin_type == Variant::STRING &&
				values_type.get_container_element_type(1).kind == Parser::DataType::BUILTIN && values_type.get_container_element_type(1).builtin_type == Variant::STRING;
	}
	if (!validate_builtin_arguments(base_type.builtin_type, p_call->function_name, p_call)) {
		return String();
	}
	// The ordinary WArray join and named formatter have explicit container
	// contracts; other builtin methods can use their generated native mapping.
	const bool array_join = base_type.builtin_type == Variant::STRING && p_call->function_name == SNAME("join") && p_call->arguments.size() == 1 && is_warray(expression_type(p_call->arguments[0]));
	Value native_result;
	if (!named_format && !array_join && native_builtin_call(p_call, base_type, native_result)) {
		return native_result;
	}
	class_call_headers.insert("modules/wgodot/native/wgodot_native_values.h");
	Vector<Value> operands;
	for (uint32_t i = 0; i < p_call->arguments.size(); i++) {
		const auto *source = p_call->arguments[i];
		const auto source_type = expression_type(source);
		const bool string_join = base_type.builtin_type == Variant::STRING && p_call->function_name == SNAME("join") && is_warray(source_type) && source_type.get_container_element_type(0).builtin_type == Variant::STRING;
		const Variant::Type target = int(i) < Variant::get_builtin_method_argument_count(base_type.builtin_type, p_call->function_name) ? Variant::get_builtin_method_argument_type(base_type.builtin_type, p_call->function_name, i) : Variant::NIL;
		operands.push_back(string_join || (named_format && i == 0) ? lower(source) : lower_engine_argument(source, target));
	}
	const bool is_static = Variant::is_builtin_method_static(base_type.builtin_type, p_call->function_name);
	operands.push_back(is_static && base_type.is_meta_type ? Value(type(base_type, base) + "()", type(base_type, base)) : lower(base));
	Value result = sequence(operands);
	Vector<String> arguments;
	for (uint32_t i = 0; i < p_call->arguments.size(); i++) {
		arguments.push_back(operands[i].code);
	}
	const String receiver = "(" + operands[operands.size() - 1].code + ")";
	if (named_format) {
		class_call_headers.insert("modules/wgodot/native/wgodot_native_string_format.h");
		result.code = "WGodotNative::format_named(" + receiver + ", " + String(", ").join(arguments) + ")";
		result.cpp_type = "String";
		result.effects = true;
		return result;
	}
	if (array_join) {
		result.code = receiver + ".join(" + arguments[0] + ".native())";
		result.effects = true;
		return result;
	}
	// Shared containers mutate their existing storage. Signal methods operate on
	// the owning Object. Only non-shared values need to be assigned back.
	const bool write_back = !Variant::is_builtin_method_const(base_type.builtin_type, p_call->function_name) && !Variant::is_type_shared(base_type.builtin_type) && base_type.builtin_type != Variant::SIGNAL;
	const bool array_result = is_warray(expression_type(p_call));
	const bool dictionary_snapshot = array_result && base_type.builtin_type == Variant::DICTIONARY && (p_call->function_name == SNAME("keys") || p_call->function_name == SNAME("values"));
	if (array_result && !dictionary_snapshot) {
		unsupported(p_call, "builtin Array result from " + String(p_call->function_name) + "; this API needs an explicit WArray result handler");
		return String();
	}
	result.code = (dictionary_snapshot ? "WGodotNative::copy_array<" + type(p_call->type_constraint, p_call) + ">(" : "") + "WGodotNative::builtin_call<" + (dictionary_snapshot ? "Array" : type(p_call->type_constraint, p_call)) + ", " + (write_back ? "true" : "false") + ">(" + receiver + ", SNAME(" + quoted(p_call->function_name) + ")";
	for (const String &argument : arguments) {
		result.code += ", " + argument;
	}
	result.code += dictionary_snapshot ? "))" : ")";
	result.effects = true;
	return result;
}

WGodotCppEmitter::Value WGodotCppEmitter::global_call(const Parser::CallNode *p_call) {
	StringName name = p_call->function_name;
	if (GDScriptUtilityFunctions::wgodot_is_branch_hint(name)) {
		Value result = lower_converted(p_call->arguments[0], p_call->type_constraint);
		// Parenthesize the operand for the MSVC identity macro; GNU's builtin
		// returns long, so retain the GDScript bool result explicitly.
		result.code = "bool(" + String(name) + "((" + result.code + ")))";
		class_call_headers.insert("core/typedefs.h");
		return result;
	}
	class_call_headers.insert("modules/wgodot/native/wgodot_native_values.h");
	if (is_packed(p_call->type_constraint) && Parser::get_builtin_type(name) == p_call->type_constraint.builtin_type) {
		if (p_call->arguments.is_empty()) {
			const String result_type = type(p_call->type_constraint, p_call);
			return Value(result_type + "()", result_type);
		}
		if (p_call->arguments.size() == 1) {
			return packed_array(p_call->arguments[0], p_call->type_constraint);
		}
	}

	if (name == SNAME("len") && p_call->arguments.size() == 1 && (is_warray(expression_type(p_call->arguments[0])) || is_wdictionary(expression_type(p_call->arguments[0])))) {
		return "(" + expression(p_call->arguments[0]) + ").size()";
	}
	if (Parser::get_builtin_type(name) == Variant::DICTIONARY && is_wdictionary(expression_type(p_call))) {
		if (p_call->arguments.is_empty()) {
			return Value(type(expression_type(p_call), p_call) + "()", type(expression_type(p_call), p_call));
		}
		if (p_call->arguments.size() == 1) {
			return lower_converted(p_call->arguments[0], expression_type(p_call));
		}
		unsupported(p_call, "WDictionary construction with runtime type metadata");
		return Value();
	}
	if (is_warray(expression_type(p_call)) && Parser::get_builtin_type(name) == Variant::ARRAY) {
		if (p_call->arguments.is_empty()) {
			return type(p_call->type_constraint, p_call) + "()";
		}
		if (p_call->arguments.size() == 1) {
			const auto *source = p_call->arguments[0];
			const auto source_type = expression_type(source);
			if (is_packed(source_type)) {
				Value result = lower(source);
				result.code = "WGodotNative::copy_vector<" + type(expression_type(p_call), p_call) + ">(" + convert_value(result, Variant::get_type_name(source_type.builtin_type)) + ")";
				result.cpp_type = type(expression_type(p_call), p_call);
				result.borrowed = false;
				result.effects = true;
				return result;
			}
			return converted(p_call->arguments[0], p_call->type_constraint);
		}
	}
	if ((name == SNAME("Callable") || name == SNAME("Signal")) && p_call->arguments.is_empty()) {
		return type(p_call->type_constraint, p_call) + "()";
	}
	const String *text_utility = WGodotText::find_utility(name);
	const Variant::Type builtin = Parser::get_builtin_type(name);
	const bool scalar_conversion = p_call->arguments.size() == 1 &&
			(builtin == Variant::BOOL || builtin == Variant::INT || builtin == Variant::FLOAT ||
					builtin == Variant::STRING || builtin == Variant::STRING_NAME || builtin == Variant::NODE_PATH);
	Vector<Value> operands;
	for (uint32_t i = 0; i < p_call->arguments.size(); i++) {
		const auto *argument = p_call->arguments[i];
		Value dictionary_value;
		if (scalar_conversion && try_lower_dictionary_get(argument, dictionary_value)) {
			operands.push_back(dictionary_value);
		} else if (text_utility && is_warray(expression_type(argument))) {
			if (native_only(expression_type(argument).get_container_element_type(0))) {
				unsupported(argument, "text formatting for this native-only WArray element type; a TextFormat specialization is required");
				return Value();
			}
			operands.push_back(lower(argument));
		} else {
			operands.push_back(lower_engine_argument(argument, Variant::NIL));
		}
	}
	Value result = sequence(operands);
	Vector<String> arguments;
	for (const Value &operand : operands) {
		arguments.push_back(operand.code);
	}
	const String joined = String(", ").join(arguments);
	if (text_utility) {
		class_call_headers.insert("core/variant/variant_utility.h");
		class_call_headers.insert("modules/wgodot/native/wgodot_native_text.h");
		result.code = *text_utility + "(WGodotNative::text_arguments(" + joined + "))";
		result.effects = true;
		return result;
	}
	if (builtin < Variant::VARIANT_MAX) {
		Vector<Parser::DataType> argument_types;
		bool dynamic = false;
		for (uint32_t i = 0; i < p_call->arguments.size(); i++) {
			argument_types.push_back(expression_type(p_call->arguments[i]));
			dynamic |= operands[i].cpp_type == "Variant";
		}
		result.code = dynamic ? String() : native_constructor(builtin, argument_types, arguments);
		if (result.code.is_empty()) {
			result.code = "WGodotNative::construct<" + type(p_call->type_constraint, p_call) + ", " + variant_type(builtin) + ">(" + joined + ")";
		}
		if (p_call->type_constraint.wgodot_scalar != WGodotScalar::NONE) {
			result.code = "WGodotNative::convert<" + type(p_call->type_constraint, p_call) + ">(" + result.code + ")";
		}
	} else if (Variant::has_utility_function(name)) {
		result.code = native_utility(p_call, operands);
		if (result.code.is_empty()) {
			result.code = "WGodotNative::utility<" + type(p_call->type_constraint, p_call) + ">(SNAME(" + quoted(name) + ")" + (arguments.is_empty() ? "" : ", " + joined) + ")";
		}
	} else if (name == SNAME("len") && arguments.size() == 1) {
		result.code = "WGodotNative::length(" + arguments[0] + ")";
	} else if (name == SNAME("load") && arguments.size() == 1) {
		const auto *path = p_call->arguments[0];
		if (path->is_constant && path->reduced && String(path->reduced_value).get_extension() == "gd") {
			unsupported(p_call, "loading a script as a resource in a native game");
			return String();
		}
		class_call_headers.insert("core/io/resource_loader.h");
		class_call_headers.insert("core/io/wgodot_resource_paths.h");
		const String resource_path = expression_type(path).wgodot_resource_path ? "WGodotResourcePaths::to_path(" + arguments[0] + ")" : arguments[0];
		result.code = "WGodotNative::convert<" + type(p_call->type_constraint, p_call) + ">(::ResourceLoader::load(" + resource_path + "))";
	} else {
		unsupported(p_call, "global call " + String(name));
		return Value();
	}
	result.effects = true;
	return result;
}
