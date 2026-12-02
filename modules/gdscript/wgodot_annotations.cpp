// wgodot-changes::file
/**************************************************************************/
/*  wgodot_annotations.cpp                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/

#include "gdscript_parser.h"

void GDScriptParser::register_wgodot_annotations() {
	register_annotation(MethodInfo("@value"), AnnotationInfo::VARIABLE | AnnotationInfo::STATEMENT | AnnotationInfo::PARAMETER | AnnotationInfo::TYPE_USAGE, &GDScriptParser::wgodot_value_annotation);
	register_annotation(MethodInfo("@record"), AnnotationInfo::CLASS, &GDScriptParser::wgodot_record_annotation);
	register_annotation(MethodInfo("@editor_only"), AnnotationInfo::SCRIPT | AnnotationInfo::CLASS_LEVEL | AnnotationInfo::ENUM, &GDScriptParser::wgodot_noop_annotation);
	register_annotation(MethodInfo("@export_reflection"), AnnotationInfo::CLASS_LEVEL | AnnotationInfo::ENUM, &GDScriptParser::wgodot_export_reflection_annotation);
	register_annotation(MethodInfo("@override"), AnnotationInfo::FUNCTION, &GDScriptParser::wgodot_override_annotation);
	register_annotation(MethodInfo("@private"), AnnotationInfo::CLASS_LEVEL, &GDScriptParser::wgodot_private_annotation);
	register_annotation(MethodInfo("@protected"), AnnotationInfo::CLASS_LEVEL, &GDScriptParser::wgodot_protected_annotation);
	register_annotation(MethodInfo("@readonly"), AnnotationInfo::VARIABLE | AnnotationInfo::STATEMENT | AnnotationInfo::FUNCTION, &GDScriptParser::wgodot_readonly_annotation);
	register_annotation(MethodInfo("@immutable"), AnnotationInfo::VARIABLE | AnnotationInfo::STATEMENT | AnnotationInfo::PARAMETER | AnnotationInfo::TYPE_USAGE, &GDScriptParser::wgodot_immutable_annotation);
	register_annotation(MethodInfo("@data_class"), AnnotationInfo::CLASS, &GDScriptParser::wgodot_data_class_annotation);
	register_annotation(MethodInfo("@immutable_return"), AnnotationInfo::FUNCTION, &GDScriptParser::wgodot_immutable_result_annotation);
	register_annotation(MethodInfo("@immutable_clone"), AnnotationInfo::FUNCTION, &GDScriptParser::wgodot_immutable_result_annotation);
	register_annotation(MethodInfo("@static_class"), AnnotationInfo::CLASS, &GDScriptParser::wgodot_static_class_annotation);
	register_annotation(MethodInfo("@no_mangle"), AnnotationInfo::CONSTANT | AnnotationInfo::STATEMENT | AnnotationInfo::ENUM, &GDScriptParser::wgodot_no_mangle_annotation);
	register_annotation(MethodInfo("@no_string_mangle"), AnnotationInfo::SCRIPT | AnnotationInfo::CLASS | AnnotationInfo::FUNCTION, &GDScriptParser::wgodot_no_string_mangle_annotation);
	register_annotation(MethodInfo("@partial"), AnnotationInfo::SCRIPT, &GDScriptParser::wgodot_noop_annotation);
	register_annotation(MethodInfo("@PbFieldId", PropertyInfo(Variant::INT, "id")), AnnotationInfo::VARIABLE, &GDScriptParser::wgodot_noop_annotation);
	register_annotation(MethodInfo("@PbEncoding", PropertyInfo(Variant::STRING, "encoding")), AnnotationInfo::VARIABLE, &GDScriptParser::wgodot_noop_annotation);
	register_annotation(MethodInfo("@PbKeyEncoding", PropertyInfo(Variant::STRING, "encoding")), AnnotationInfo::VARIABLE, &GDScriptParser::wgodot_noop_annotation);
	register_annotation(MethodInfo("@PbValueEncoding", PropertyInfo(Variant::STRING, "encoding")), AnnotationInfo::VARIABLE, &GDScriptParser::wgodot_noop_annotation);
	register_annotation(MethodInfo("@PbPacked", PropertyInfo(Variant::BOOL, "packed")), AnnotationInfo::VARIABLE, &GDScriptParser::wgodot_noop_annotation);
	register_annotation(MethodInfo("@PbOneof", PropertyInfo(Variant::STRING, "group")), AnnotationInfo::VARIABLE, &GDScriptParser::wgodot_noop_annotation);
	register_annotation(MethodInfo("@BinaryFieldOrder", PropertyInfo(Variant::INT, "order")), AnnotationInfo::VARIABLE, &GDScriptParser::wgodot_noop_annotation);
	register_annotation(MethodInfo("@BinaryFieldType", PropertyInfo(Variant::STRING, "type")), AnnotationInfo::VARIABLE, &GDScriptParser::wgodot_noop_annotation);
	register_annotation(MethodInfo("@BinaryOptions", PropertyInfo(Variant::STRING, "endian"), PropertyInfo(Variant::BOOL, "strict")), AnnotationInfo::SCRIPT | AnnotationInfo::CLASS, &GDScriptParser::wgodot_noop_annotation);
	register_annotation(MethodInfo("@JsonPropertyName", PropertyInfo(Variant::STRING, "name")), AnnotationInfo::VARIABLE, &GDScriptParser::wgodot_noop_annotation);
	register_annotation(MethodInfo("@JsonEncoding", PropertyInfo(Variant::STRING, "encoding")), AnnotationInfo::VARIABLE, &GDScriptParser::wgodot_noop_annotation);
}

bool GDScriptParser::wgodot_export_reflection_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	if (!p_target || p_target->wgodot_export_reflection) {
		push_error("@export_reflection must be applied once to a class member.", p_annotation);
		return false;
	}
	p_target->wgodot_export_reflection = true;
	return true;
}

bool GDScriptParser::wgodot_noop_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	(void)p_annotation;
	(void)p_target;
	(void)p_class;
	return true;
}

bool GDScriptParser::wgodot_override_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	(void)p_class;

	if (p_target == nullptr || p_target->type != Node::FUNCTION) {
		push_error(R"("@override" annotation can only be applied to functions.)", p_annotation);
		return false;
	}

	FunctionNode *function = static_cast<FunctionNode *>(p_target);
	if (function->is_static) {
		push_error(R"("@override" annotation cannot be applied to static functions.)", p_annotation);
		return false;
	}
	if (function->wgodot_override) {
		push_error(R"("@override" annotation can only be used once per function.)", p_annotation);
		return false;
	}

	function->wgodot_override = true;
	return true;
}

bool GDScriptParser::wgodot_private_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	(void)p_class;

	if (p_target == nullptr) {
		push_error(R"("@private" annotation can only be applied to class-level members.)", p_annotation);
		return false;
	}

	switch (p_target->type) {
		case Node::CLASS: {
			ClassNode *class_node = static_cast<ClassNode *>(p_target);
			if (class_node->wgodot_protected) {
				push_error(R"("@private" annotation cannot be used with "@protected".)", p_annotation);
				return false;
			}
			if (class_node->wgodot_private) {
				push_error(R"("@private" annotation can only be used once per class.)", p_annotation);
				return false;
			}
			class_node->wgodot_private = true;
			return true;
		}
		case Node::CONSTANT: {
			ConstantNode *constant = static_cast<ConstantNode *>(p_target);
			if (constant->wgodot_protected) {
				push_error(R"("@private" annotation cannot be used with "@protected".)", p_annotation);
				return false;
			}
			if (constant->wgodot_private) {
				push_error(R"("@private" annotation can only be used once per constant.)", p_annotation);
				return false;
			}
			constant->wgodot_private = true;
			return true;
		}
		case Node::FUNCTION: {
			FunctionNode *function = static_cast<FunctionNode *>(p_target);
			if (function->wgodot_protected) {
				push_error(R"("@private" annotation cannot be used with "@protected".)", p_annotation);
				return false;
			}
			if (function->wgodot_private) {
				push_error(R"("@private" annotation can only be used once per function.)", p_annotation);
				return false;
			}
			function->wgodot_private = true;
			return true;
		}
		case Node::SIGNAL: {
			SignalNode *signal = static_cast<SignalNode *>(p_target);
			if (signal->wgodot_protected) {
				push_error(R"("@private" annotation cannot be used with "@protected".)", p_annotation);
				return false;
			}
			if (signal->wgodot_private) {
				push_error(R"("@private" annotation can only be used once per signal.)", p_annotation);
				return false;
			}
			signal->wgodot_private = true;
			return true;
		}
		case Node::VARIABLE: {
			VariableNode *variable = static_cast<VariableNode *>(p_target);
			if (variable->wgodot_protected) {
				push_error(R"("@private" annotation cannot be used with "@protected".)", p_annotation);
				return false;
			}
			if (variable->wgodot_private) {
				push_error(R"("@private" annotation can only be used once per variable.)", p_annotation);
				return false;
			}
			variable->wgodot_private = true;
			return true;
		}
		default:
			push_error(R"("@private" annotation can only be applied to class-level members.)", p_annotation);
			return false;
	}
}

bool GDScriptParser::wgodot_protected_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	(void)p_class;

	if (p_target == nullptr) {
		push_error(R"("@protected" annotation can only be applied to class-level members.)", p_annotation);
		return false;
	}

	switch (p_target->type) {
		case Node::CLASS: {
			ClassNode *class_node = static_cast<ClassNode *>(p_target);
			if (class_node->wgodot_private) {
				push_error(R"("@protected" annotation cannot be used with "@private".)", p_annotation);
				return false;
			}
			if (class_node->wgodot_protected) {
				push_error(R"("@protected" annotation can only be used once per class.)", p_annotation);
				return false;
			}
			class_node->wgodot_protected = true;
			return true;
		}
		case Node::CONSTANT: {
			ConstantNode *constant = static_cast<ConstantNode *>(p_target);
			if (constant->wgodot_private) {
				push_error(R"("@protected" annotation cannot be used with "@private".)", p_annotation);
				return false;
			}
			if (constant->wgodot_protected) {
				push_error(R"("@protected" annotation can only be used once per constant.)", p_annotation);
				return false;
			}
			constant->wgodot_protected = true;
			return true;
		}
		case Node::FUNCTION: {
			FunctionNode *function = static_cast<FunctionNode *>(p_target);
			if (function->wgodot_private) {
				push_error(R"("@protected" annotation cannot be used with "@private".)", p_annotation);
				return false;
			}
			if (function->wgodot_protected) {
				push_error(R"("@protected" annotation can only be used once per function.)", p_annotation);
				return false;
			}
			function->wgodot_protected = true;
			return true;
		}
		case Node::SIGNAL: {
			SignalNode *signal = static_cast<SignalNode *>(p_target);
			if (signal->wgodot_private) {
				push_error(R"("@protected" annotation cannot be used with "@private".)", p_annotation);
				return false;
			}
			if (signal->wgodot_protected) {
				push_error(R"("@protected" annotation can only be used once per signal.)", p_annotation);
				return false;
			}
			signal->wgodot_protected = true;
			return true;
		}
		case Node::VARIABLE: {
			VariableNode *variable = static_cast<VariableNode *>(p_target);
			if (variable->wgodot_private) {
				push_error(R"("@protected" annotation cannot be used with "@private".)", p_annotation);
				return false;
			}
			if (variable->wgodot_protected) {
				push_error(R"("@protected" annotation can only be used once per variable.)", p_annotation);
				return false;
			}
			variable->wgodot_protected = true;
			return true;
		}
		default:
			push_error(R"("@protected" annotation can only be applied to class-level members.)", p_annotation);
			return false;
	}
}

bool GDScriptParser::wgodot_readonly_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	(void)p_class;
	if (p_target && p_target->type == Node::FUNCTION) {
		FunctionNode *function = static_cast<FunctionNode *>(p_target);
		if (function->is_static) {
			push_error("@readonly cannot be applied to a static method: static methods have no self to protect.", p_annotation);
			return false;
		}
		if (function->wgodot_readonly) {
			push_error("@readonly can only be applied once to a method.", p_annotation);
			return false;
		}
		function->wgodot_readonly = true;
		return true;
	}

	if (p_target == nullptr || p_target->type != Node::VARIABLE) {
		push_error(R"("@readonly" annotation can only be applied to variables or instance methods.)", p_annotation);
		return false;
	}

	VariableNode *variable = static_cast<VariableNode *>(p_target);
	if (variable->wgodot_readonly) {
		push_error(R"("@readonly" annotation can only be used once per variable.)", p_annotation);
		return false;
	}

	variable->wgodot_readonly = true;
	return true;
}

bool GDScriptParser::wgodot_immutable_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	bool *qualified = nullptr;
	if (p_target && (p_target->type == Node::VARIABLE || p_target->type == Node::PARAMETER)) {
		qualified = &static_cast<AssignableNode *>(p_target)->wgodot_immutable;
	} else if (p_target && p_target->type == Node::TYPE) {
		qualified = &static_cast<TypeNode *>(p_target)->wgodot_immutable;
	}
	if (!qualified || *qualified) {
		push_error("@immutable must be applied once to a variable, parameter or type usage.", p_annotation);
		return false;
	}
	*qualified = true;
	return true;
}

bool GDScriptParser::wgodot_data_class_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	if (!p_target || p_target->type != Node::CLASS) {
		push_error("@data_class requires a class.", p_annotation);
		return false;
	}
	ClassNode *target = static_cast<ClassNode *>(p_target);
	if (target->wgodot_data_class) {
		push_error("@data_class can only be applied once to a class.", p_annotation);
		return false;
	}
	target->wgodot_data_class = true;
	return true;
}

bool GDScriptParser::wgodot_immutable_result_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	if (!p_target || p_target->type != Node::FUNCTION) {
		push_error("An immutable result contract requires a function.", p_annotation);
		return false;
	}
	FunctionNode *function = static_cast<FunctionNode *>(p_target);
	if (function->wgodot_immutable_return || function->wgodot_immutable_clone) {
		push_error("Use exactly one immutable result contract on a function.", p_annotation);
		return false;
	}
	function->wgodot_immutable_clone = p_annotation->name == SNAME("@immutable_clone");
	function->wgodot_immutable_return = !function->wgodot_immutable_clone;
	return true;
}

bool GDScriptParser::wgodot_static_class_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	(void)p_class;

	if (p_target == nullptr || p_target->type != Node::CLASS) {
		push_error(R"("@static_class" annotation can only be applied to classes.)", p_annotation);
		return false;
	}

	ClassNode *class_node = static_cast<ClassNode *>(p_target);
	if (class_node->wgodot_static_class) {
		push_error(R"("@static_class" annotation can only be used once per class.)", p_annotation);
		return false;
	}

	class_node->wgodot_static_class = true;
	return true;
}

bool GDScriptParser::wgodot_no_mangle_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	(void)p_class;

	if (p_target == nullptr) {
		push_error(R"("@no_mangle" annotation can only be applied to constants and enums.)", p_annotation);
		return false;
	}

	switch (p_target->type) {
		case Node::CONSTANT: {
			ConstantNode *constant = static_cast<ConstantNode *>(p_target);
			if (constant->wgodot_no_mangle) {
				push_error(R"("@no_mangle" annotation can only be used once per constant.)", p_annotation);
				return false;
			}
			constant->wgodot_no_mangle = true;
			return true;
		}
		case Node::ENUM: {
			EnumNode *enum_node = static_cast<EnumNode *>(p_target);
			if (enum_node->wgodot_no_mangle) {
				push_error(R"("@no_mangle" annotation can only be used once per enum.)", p_annotation);
				return false;
			}
			enum_node->wgodot_no_mangle = true;
			return true;
		}
		default:
			push_error(R"("@no_mangle" annotation can only be applied to constants and enums.)", p_annotation);
			return false;
	}
}

bool GDScriptParser::wgodot_no_string_mangle_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	(void)p_class;

	if (p_target == nullptr) {
		push_error(R"("@no_string_mangle" annotation can only be applied to a script, class, or function.)", p_annotation);
		return false;
	}

	switch (p_target->type) {
		case Node::CLASS: {
			ClassNode *class_node = static_cast<ClassNode *>(p_target);
			if (class_node->wgodot_no_string_mangle) {
				push_error(R"("@no_string_mangle" annotation can only be used once per class.)", p_annotation);
				return false;
			}
			class_node->wgodot_no_string_mangle = true;
			return true;
		}
		case Node::FUNCTION: {
			FunctionNode *function = static_cast<FunctionNode *>(p_target);
			if (function->wgodot_no_string_mangle) {
				push_error(R"("@no_string_mangle" annotation can only be used once per function.)", p_annotation);
				return false;
			}
			function->wgodot_no_string_mangle = true;
			return true;
		}
		default:
			push_error(R"("@no_string_mangle" annotation can only be applied to a script, class, or function.)", p_annotation);
			return false;
	}
}

bool GDScriptParser::wgodot_value_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	bool *qualified = nullptr;
	if (p_target && (p_target->type == Node::VARIABLE || p_target->type == Node::PARAMETER)) {
		qualified = &static_cast<AssignableNode *>(p_target)->wgodot_value;
	} else if (p_target && p_target->type == Node::TYPE) {
		qualified = &static_cast<TypeNode *>(p_target)->wgodot_value;
	}
	if (!qualified || *qualified) {
		push_error("@value must be applied once to a container variable, parameter or type usage.", p_annotation);
		return false;
	}
	*qualified = true;
	return true;
}

bool GDScriptParser::wgodot_record_annotation(AnnotationNode *p_annotation, Node *p_target, ClassNode *p_class) {
	if (!p_target || p_target->type != Node::CLASS || static_cast<ClassNode *>(p_target)->wgodot_record) {
		push_error("@record must be applied once to a class declaration.", p_annotation);
		return false;
	}
	ClassNode *target = static_cast<ClassNode *>(p_target);
	target->wgodot_record = true;
	target->wgodot_data_class = true;
	return true;
}
