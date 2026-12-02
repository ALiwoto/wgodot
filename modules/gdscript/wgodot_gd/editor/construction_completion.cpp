// wgodot-changes::file

#include "construction_completion.h"

#include "modules/gdscript/gdscript_analyzer.h"

namespace {
using Parser = GDScriptParser;

bool can_access_field(const Parser::CompletionContext &p_context, const Parser::ClassNode *p_owner, const Parser::VariableNode *p_field) {
	if (p_field->wgodot_private && p_context.current_class != p_owner) {
		return false;
	}
	if (p_field->wgodot_protected) {
		for (const Parser::ClassNode *scope = p_context.current_class; scope; scope = scope->base_type.class_type) {
			if (scope == p_owner) {
				return true;
			}
		}
		return false;
	}
	return true;
}

String source_path(const Parser::ExpressionNode *p_expression) {
	if (!p_expression) {
		return String();
	}
	switch (p_expression->type) {
		case Parser::Node::SELF:
			return "self";
		case Parser::Node::IDENTIFIER:
			return static_cast<const Parser::IdentifierNode *>(p_expression)->name;
		case Parser::Node::SUBSCRIPT: {
			const auto *attribute = static_cast<const Parser::SubscriptNode *>(p_expression);
			if (attribute->is_attribute && attribute->attribute) {
				String base = source_path(attribute->base);
				if (!base.is_empty()) {
					return base + "." + attribute->attribute->name;
				}
			}
		} break;
		default:
			break;
	}
	// Do not suggest re-evaluating calls, indexes or other potentially effectful expressions.
	return String();
}

bool completes_field(const String &p_code) {
	const int cursor = p_code.find_char(char32_t(0xFFFF));
	if (cursor < 0) {
		return false;
	}
	for (int i = cursor + 1; i < p_code.length(); i++) {
		const char32_t character = p_code[i];
		if (character == ' ' || character == '\t') {
			continue;
		}
		// Don't duplicate an existing comma or terminate an expression being edited.
		return character == '\r' || character == '\n' || character == '}' || character == '#';
	}
	return true;
}

bool suggest_source(const Parser::CompletionContext &p_context, WGodotGDScriptEditor::ResolveCompletionType p_resolve_type, const Parser::ExpressionNode *p_source, const StringName &p_field, bool p_complete_field, HashMap<String, EditorLanguage::CompletionOption> &r_options) {
	String path = source_path(p_source);
	Parser::DataType type;
	if (path.is_empty() || !p_resolve_type(p_context, p_source, type) || type.is_meta_type) {
		return false;
	}
	for (const Parser::ClassNode *owner = type.class_type; owner; owner = owner->base_type.class_type) {
		if (!owner->has_member(p_field)) {
			continue;
		}
		const auto &member = owner->get_member(p_field);
		if (member.type != Parser::ClassNode::Member::VARIABLE || member.variable->is_static || !can_access_field(p_context, owner, member.variable)) {
			return false;
		}
		// A negative location ranks this resolved copy expression before local names.
		EditorLanguage::CompletionOption option(path + "." + p_field, EditorLanguage::CompletionKind::MEMBER_VARIABLE, -1);
		if (p_complete_field) {
			option.insert_text += ",";
		}
		r_options.insert(option.display, option);
		return true;
	}
	return false;
}
} // namespace

void WGodotGDScriptEditor::complete_construction(const Parser::CompletionContext &p_context, const String &p_code, ResolveCompletionType p_resolve_type, HashMap<String, EditorLanguage::CompletionOption> &r_options) {
	const auto *construction = static_cast<const Parser::CallNode *>(p_context.node);
	if (!construction) {
		return;
	}
	const auto &fields = construction->wgodot_field_initializers;
	if (p_context.type == Parser::COMPLETION_WGODOT_CONSTRUCTION_FIELD) {
		Parser::DataType type;
		if (!p_resolve_type(p_context, construction->callee, type) || type.kind != Parser::DataType::CLASS || !type.is_meta_type) {
			return;
		}
		HashSet<StringName> excluded;
		for (uint32_t i = 0; i < fields.size(); i++) {
			if (int(i) != p_context.current_argument) {
				excluded.insert(fields[i].name->name);
			}
		}
		int depth = 0;
		for (const Parser::ClassNode *owner = type.class_type; owner; owner = owner->base_type.class_type, depth++) {
			for (const auto &member : owner->members) {
				StringName name = member.get_name();
				if (excluded.has(name)) {
					continue;
				}
				excluded.insert(name);
				if (member.type != Parser::ClassNode::Member::VARIABLE || member.variable->is_static || member.variable->property != Parser::VariableNode::PROP_NONE || !can_access_field(p_context, owner, member.variable)) {
					continue;
				}
				EditorLanguage::CompletionOption option(name, EditorLanguage::CompletionKind::MEMBER_VARIABLE, depth);
				option.insert_text += ": ";
				r_options.insert(option.display, option);
			}
		}
		return;
	}
	if (p_context.current_argument < 0 || uint32_t(p_context.current_argument) >= fields.size()) {
		return;
	}
	const StringName field_name = fields[p_context.current_argument].name->name;
	const bool complete_field = completes_field(p_code);
	for (int i = p_context.current_argument - 1; i >= 0; i--) {
		const auto *value = fields[i].value;
		if (!value || value->type != Parser::Node::SUBSCRIPT) {
			continue;
		}
		const auto *attribute = static_cast<const Parser::SubscriptNode *>(value);
		if (attribute->is_attribute && attribute->attribute && attribute->attribute->name == fields[i].name->name && suggest_source(p_context, p_resolve_type, attribute->base, field_name, complete_field, r_options)) {
			return;
		}
	}
	if (p_context.current_class && (!p_context.current_function || !p_context.current_function->is_static)) {
		Parser::SelfNode self;
		self.current_class = p_context.current_class;
		self.type_constraint = GDScriptAnalyzer::type_from_metatype(p_context.current_class->self_type);
		suggest_source(p_context, p_resolve_type, &self, field_name, complete_field, r_options);
	}
}
