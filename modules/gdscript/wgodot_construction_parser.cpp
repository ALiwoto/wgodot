// wgodot-changes::file
#include "gdscript_parser.h"

bool GDScriptParser::wgodot_is_construction_completion_gap(CompletionType p_type) const {
	if (p_type != COMPLETION_WGODOT_CONSTRUCTION_FIELD && p_type != COMPLETION_WGODOT_CONSTRUCTION_VALUE) {
		return false;
	}
	const int line = tokenizer->get_cursor_line();
	const int column = tokenizer->get_cursor_column();
	const bool after_previous = line > previous.end_line || (line == previous.end_line && column >= previous.end_column);
	const bool before_current = line < current.start_line || (line == current.start_line && column <= current.start_column);
#ifdef TOOLS_ENABLED
	if (tokenizer->get_comments().has(line)) {
		return false;
	}
#endif
	return after_previous && before_current;
}

GDScriptParser::ExpressionNode *GDScriptParser::wgodot_parse_field_initializers(ExpressionNode *p_previous_operand, bool p_can_assign) {
	LocalVector<CallNode::FieldInitializer> fields;
	// Keep incomplete fields available to completion even when the call cannot be parsed yet.
	CallNode *completion = for_completion ? alloc_recovery_node<CallNode>() : nullptr;
	if (completion) {
		completion->callee = p_previous_operand;
	}
	while (true) {
		// A comma finishes the current line; offer the next field on a new line,
		// or once the user deliberately starts typing another field name.
		if (previous.type == GDScriptTokenizer::Token::COMMA && previous.end_line == tokenizer->get_cursor_line()) {
			make_completion_context(COMPLETION_NONE, nullptr);
		} else {
			make_completion_context(COMPLETION_WGODOT_CONSTRUCTION_FIELD, completion);
		}
		if (check(GDScriptTokenizer::Token::BRACE_CLOSE) || is_at_end()) {
			break;
		}
		if (!consume(GDScriptTokenizer::Token::IDENTIFIER, "Expected a field name in the construction initializer.")) {
			break;
		}
		CallNode::FieldInitializer field;
		field.name = parse_identifier();
		if (completion) {
			completion->wgodot_field_initializers.push_back(field);
		}
		make_completion_context(COMPLETION_WGODOT_CONSTRUCTION_FIELD, completion, fields.size());
		if (!consume(GDScriptTokenizer::Token::COLON, "Expected ':' after the field name.")) {
			break;
		}
		make_completion_context(COMPLETION_WGODOT_CONSTRUCTION_VALUE, completion, fields.size());
		field.value = parse_expression(false);
		if (completion) {
			completion->wgodot_field_initializers[fields.size()].value = field.value;
			// Preserve normal member, call-argument and nested-initializer completion.
			if (field.value && completion_context.type == COMPLETION_IDENTIFIER && completion_context.node == field.value) {
				override_completion_context(field.value, COMPLETION_WGODOT_CONSTRUCTION_VALUE, completion, fields.size());
			}
		}
		if (!field.value) {
			push_error("Expected a field initialization expression.");
			if (!for_completion) {
				break;
			}
			field.value = alloc_recovery_node<LiteralNode>();
		}
		fields.push_back(field);
		if (!match(GDScriptTokenizer::Token::COMMA)) {
			break;
		}
	}
	pop_multiline();
	if (!consume(GDScriptTokenizer::Token::BRACE_CLOSE, "Expected '}' after field initializers.") ||
			!consume(GDScriptTokenizer::Token::PERIOD, "Field initializers must be followed by '.new(...)'.") ||
			!consume(GDScriptTokenizer::Token::IDENTIFIER, "Expected 'new' after field initializers.")) {
		return nullptr;
	}
	IdentifierNode *method = parse_identifier();
	if (method->name != SNAME("new")) {
		push_error("Field initializers must be followed by '.new(...)'.", method);
		return nullptr;
	}
	SubscriptNode *callee = alloc_node<SubscriptNode>();
	callee->base = p_previous_operand;
	callee->attribute = method;
	callee->is_attribute = true;
	reset_extents(callee, p_previous_operand);
	complete_extents(callee);
	push_multiline(true);
	if (!consume(GDScriptTokenizer::Token::PARENTHESIS_OPEN, "Expected '(' after 'new'.")) {
		pop_multiline();
		return nullptr;
	}
	ExpressionNode *expression = parse_call(callee, p_can_assign);
	if (expression) {
		CallNode *call = static_cast<CallNode *>(expression);
		call->wgodot_has_field_initializers = true;
		call->wgodot_field_initializers = fields;
	}
	return expression;
}
