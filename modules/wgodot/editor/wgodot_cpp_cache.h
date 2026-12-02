// wgodot-changes::file
#pragma once

#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"
#include "core/variant/variant.h"

// Export-time dependency and artifact cache. Never serialized into the game.
// Entries describe generator inputs/contributions, not a second copy of C++.
class WGodotCppCache {
	bool checking_scripts = false;
	String cache_file;
	String directory;
	String identity;
	Dictionary named_types;
	bool types_changed = false;
	PackedStringArray inventory;
	Dictionary previous;
	Dictionary old_inputs;
	Dictionary old_units;
	Dictionary old_outputs;
	Dictionary inputs;
	Dictionary units;
	HashMap<String, String> digests;
	HashSet<String> inspected;
	HashMap<String, bool> valid_outputs;
	HashMap<String, PackedStringArray> prepared_dependencies;
	int jobs = 1;
	HashSet<String> changed;
	HashSet<String> changed_resources;
	bool dependencies_dirty = true;
	bool compatible = false;
	bool resource_dependencies_compatible = false;
	Error scan(const String &p_directory);
	void update_changes();
	void prepare_dependencies();

public:
	Error open(const String &p_directory, const String &p_target, bool p_trace, int p_jobs, bool p_checking_scripts = false);
	bool is_checking_scripts() const { return checking_scripts; }
	const PackedStringArray &get_inventory() const { return inventory; }
	bool up_to_date();
	void track(const String &p_path);
	void set_dependencies(const String &p_path, const PackedStringArray &p_dependencies);
	void set_resource_signature(const String &p_path, const String &p_signature, const PackedStringArray &p_dependencies);
	String digest(const String &p_path);
	Dictionary reuse(const String &p_key, const String &p_context);
	void record(const String &p_key, const String &p_context, const PackedStringArray &p_inputs, const Dictionary &p_payload);
	bool output_matches(const String &p_name, const String &p_digest);
	Error commit(const HashMap<String, String> &p_files, int p_class_count);
	int class_count() const { return previous.get("class_count", 0); }
};
