// wgodot-changes::file

#pragma once

#ifdef TOOLS_ENABLED
#include "core/object/editor_language.h"

#include "modules/gdscript/gdscript_parser.h"

namespace WGodotGDScriptEditor {
using ResolveCompletionType = bool (*)(const GDScriptParser::CompletionContext &, const GDScriptParser::ExpressionNode *, GDScriptParser::DataType &);

void complete_construction(const GDScriptParser::CompletionContext &p_context, const String &p_code, ResolveCompletionType p_resolve_type, HashMap<String, EditorLanguage::CompletionOption> &r_options);
} // namespace WGodotGDScriptEditor
#endif
