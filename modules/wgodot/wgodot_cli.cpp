// wgodot-changes::file
/**************************************************************************/
/*  wgodot_cli.cpp                                                        */
/**************************************************************************/

#include "wgodot_cli.h"

#include "rendering/capture_pack.h"
#include "wgodot_debug_cli.h"
#include "wgodot_format_cli.h"
#include "wgodot_logs_cli.h"
#include "wgodot_performance_cli.h"
#include "wgodot_profiler_cli.h"
#include "wgodot_rename_cli.h"

#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/io/packet_peer.h"
#include "core/io/stream_peer_tcp.h"
#include "core/os/os.h"
#include "core/string/print_string.h"
#include "core/templates/vector.h"
#include "editor/file_system/editor_paths.h"
#include "editor/wgodot_cpp_exporter.h"
#include "editor/wgodot_project_check.h"
#include "editor/wgodot_resource_update.h"

namespace WGodotCLI {

bool waits_for_editor(const String &p_command) {
	return p_command == "run" || p_command == "check" || p_command == "import";
}

uint64_t project_operation_timeout(const Dictionary &p_request) {
	const Dictionary options = p_request.get("options", Dictionary());
	return uint64_t(CLAMP(int(options.get("timeout", PROJECT_OPERATION_TIMEOUT_MSEC / 1000)), 1, 3600)) * 1000;
}

String make_absolute_output_path(const String &p_path) {
	if (p_path.is_empty() || p_path.is_absolute_path() || p_path.begins_with("res://") || p_path.begins_with("user://")) {
		return p_path;
	}
	Ref<DirAccess> directory = DirAccess::open(OS::get_singleton()->get_cwd());
	return directory.is_valid() ? directory->get_current_dir().path_join(p_path).simplify_path() : p_path;
}

namespace {

constexpr uint64_t DISCOVERY_TIMEOUT_MSEC = 5000;
constexpr uint64_t RESPONSE_TIMEOUT_MSEC = 65000;
constexpr uint64_t EXPORT_TIMEOUT_MSEC = 300000;
constexpr int MAX_PACKET_SIZE = 4 * 1024 * 1024;

bool command_requested = false;
Vector<String> command_arguments;

struct EditorRecord {
	String file_path;
	String project_root;
	String project_key;
	String instance_id;
	String host;
	String token;
	int port = 0;
	int64_t pid = 0;
	int64_t started_at = 0;
	bool command_line = false;
};

struct EditorConnection {
	EditorRecord record;
	Ref<StreamPeerTCP> tcp;
};

String find_project_root_upwards() {
	Ref<DirAccess> dir = DirAccess::open(OS::get_singleton()->get_cwd());
	if (dir.is_null()) {
		return String();
	}

	String current_dir = dir->get_current_dir().replace_char('\\', '/').simplify_path();
	while (!current_dir.is_empty()) {
		if (FileAccess::exists(current_dir.path_join("project.godot"))) {
			return current_dir;
		}

		const String parent_dir = current_dir.get_base_dir();
		if (parent_dir == current_dir) {
			break;
		}
		current_dir = parent_dir;
	}

	return String();
}

bool load_editor_record(const String &p_path, EditorRecord &r_record) {
	Error read_error = OK;
	const String source = FileAccess::get_file_as_string(p_path, &read_error);
	if (read_error != OK) {
		return false;
	}

	JSON json;
	if (json.parse(source) != OK || json.get_data().get_type() != Variant::DICTIONARY) {
		return false;
	}

	const Dictionary data = json.get_data();
	if ((int)data.get("protocol", 0) != PROTOCOL_VERSION) {
		return false;
	}

	r_record.file_path = p_path;
	r_record.project_root = data.get("project_root", String());
	r_record.project_key = data.get("project_key", String());
	r_record.instance_id = data.get("instance_id", String());
	r_record.command_line = data.get("command_line", false);
	r_record.host = data.get("host", String());
	r_record.token = data.get("token", String());
	r_record.port = data.get("port", 0);
	r_record.pid = data.get("pid", 0);
	r_record.started_at = data.get("started_at", 0);

	return !r_record.project_key.is_empty() && !r_record.instance_id.is_empty() &&
			r_record.host == "127.0.0.1" && r_record.token.length() == 64 &&
			r_record.port > 0 && r_record.port <= 65535 && r_record.pid > 0;
}

void collect_records_from_directory(const String &p_directory, Vector<EditorRecord> &r_records) {
	if (!DirAccess::dir_exists_absolute(p_directory)) {
		return;
	}
	for (const String &file_name : DirAccess::get_files_at(p_directory)) {
		if (!file_name.ends_with(".json")) {
			continue;
		}

		EditorRecord record;
		if (!load_editor_record(p_directory.path_join(file_name), record)) {
			continue;
		}
		r_records.push_back(record);
	}
}

Vector<EditorRecord> find_editor_records(bool &r_project_was_resolved) {
	Vector<EditorRecord> records;
	const String project_root = get_current_project_root();
	r_project_was_resolved = !project_root.is_empty();

	if (r_project_was_resolved) {
		collect_records_from_directory(get_project_agents_directory(get_project_key(project_root)), records);
		return records;
	}

	const String agents_root = get_agents_root_directory();
	if (!DirAccess::dir_exists_absolute(agents_root)) {
		return records;
	}
	for (const String &project_directory : DirAccess::get_directories_at(agents_root)) {
		collect_records_from_directory(agents_root.path_join(project_directory), records);
	}
	return records;
}

bool receive_response(const Ref<StreamPeerTCP> &p_tcp, const Ref<PacketPeerStream> &p_packet, Dictionary &r_response, uint64_t p_deadline_msec) {
	while (OS::get_singleton()->get_ticks_msec() < p_deadline_msec) {
		p_tcp->poll();
		if (p_packet->get_available_packet_count() > 0) {
			const uint8_t *buffer = nullptr;
			int buffer_size = 0;
			if (p_packet->get_packet(&buffer, buffer_size) != OK || buffer_size <= 0) {
				return false;
			}

			JSON json;
			if (json.parse(String::utf8(reinterpret_cast<const char *>(buffer), buffer_size)) != OK || json.get_data().get_type() != Variant::DICTIONARY) {
				return false;
			}
			r_response = json.get_data();
			return true;
		}

		if (p_tcp->get_status() != StreamPeerTCP::STATUS_CONNECTED) {
			return false;
		}
		OS::get_singleton()->delay_usec(100);
	}
	return false;
}

bool send_request(const EditorConnection &p_connection, const Dictionary &p_request, Dictionary &r_response, uint64_t p_discovery_deadline, bool &r_sent) {
	r_sent = false;
	Ref<PacketPeerStream> packet;
	packet.instantiate();
	packet->set_input_buffer_max_size(MAX_PACKET_SIZE);
	packet->set_output_buffer_max_size(MAX_PACKET_SIZE);
	packet->set_stream_peer(p_connection.tcp);

	Dictionary authenticated_request = p_request;
	authenticated_request["token"] = p_connection.record.token;
	authenticated_request["project_key"] = p_connection.record.project_key;
	const PackedByteArray request_bytes = JSON::stringify(authenticated_request, "", true).to_utf8_buffer();
	if (packet->put_packet(request_bytes.ptr(), request_bytes.size()) != OK) {
		return false;
	}
	r_sent = true;

	const String command = p_request.get("command", String());
	const bool long_editor_operation = command == "export-cpp" || command == "move";
	const uint64_t timeout = waits_for_editor(command) ? project_operation_timeout(p_request) + 5000 : (long_editor_operation ? PROJECT_OPERATION_TIMEOUT_MSEC + 600000 + EXPORT_TIMEOUT_MSEC + 5000 : RESPONSE_TIMEOUT_MSEC);
	const uint64_t response_deadline = command == "status" ? p_discovery_deadline : OS::get_singleton()->get_ticks_msec() + timeout;
	return receive_response(p_connection.tcp, packet, r_response, response_deadline);
}

void print_cli_help() {
	print_line("Usage: godot [Godot options] --wg <command> [arguments]");
	print_line("");
	print_line("Commands:");
	print_line("  capture-pack --files <file-list> --status <status.ini>  Compress sealed native capture archives after the entire session; one absolute file path per line. Runs locally without an editor connection.");
	print_line("  export-cpp <directory> [--target client|server] [--jobs N] [--analyze-only] [--profile-memory] [--standalone] [--trace on|off|true|false] Generate native game C++; --profile-memory writes allocation/resource CSV diagnostics; --standalone uses saved files without blocking the editor.");
	print_line("  update-resources <native-module-directory> --pack <pack.pck> Update existing typed resource data and .res caches without script analysis or C++ compilation.");
	print_line("  import                            Refresh/import assets and reload changed scenes in the running editor.");
	print_line("  move <source> <destination> [...] [--dry-run] [--json]  Move project files/folders and update resource references.");
	print_line("  status [--json] [--session <id>]  Show the matching editor and running game sessions.");
	print_line("  run [--current|<scene>] [--windowed|--fullscreen] [--resolution <W>x<H>] [--audio-driver <driver>] [--fixed-fps <fps>] [--native-render-capture <directory>] [--wgodot-startup-profile] [--timeout <seconds>] [--json] [-- <user arguments>]  Run the main, current, or specified scene.");
	print_line("    run, check and import: --timeout 1..3600 seconds (default 300), including waiting for editor asset work.");
	print_line("  stop [--json]                     Stop the running game.");
	print_line("  tree [options]                    Print the running game's scene tree.");
	print_line("  ss [-o <path>] [--json]           Capture the running game viewport.");
	print_line("  observe [options]                 Capture a screenshot and scene tree together.");
	print_line("  perf [--frames <n>] [--gpu] [--timeout <seconds>] [--json] [--output <path>]  Snapshot or sample performance counters.");
	print_line("  perf start [--frames <capacity>] [--gpu] | read | stop          Continuous CPU/GPU sampling; read drains completed records.");
	print_line("  textures [--frames <n>] [--sort bytes|savings|ratio] [--limit <n>]    Inspect texture allocations and sampled 2D use.");
	print_line("    --filter <text> --unused --headroom <factor> --timeout <seconds> --json --output <path>");
	print_line("    Both accept --session <id>. Frames: 0 (snapshot) to 1800; timeout: 1..30 seconds (default 10).");
	print_line("    --unused means not observed during capture. Resize estimates require --frames; default headroom is 1.25.");
	print_line("  profile start|stop|capture|status|report|frames|clear             Control/read the editor's script profiler.");
	print_line("    start [--max-functions 512] [--native]                       Start a fresh capture until stopped.");
	print_line("    capture [--frames 120] [--timeout 10] [--max-functions 512] [--native]");
	print_line("    stop [--timeout 10]                                         Stop and wait for accumulated totals.");
	print_line("    report [--view total|frame] [--frame <n>]                     Read accumulated totals or a retained frame.");
	print_line("    report/stop/capture: --sort self|inclusive|calls|native --filter <text> --limit 30");
	print_line("    frames [--sort frame|frame_time|process|physics] [--limit 30]   Retained frames, newest or slowest first.");
	print_line("    All profile actions accept --json, --output <path>, --session <id>.");
	print_line("  click <node-path>|<x> <y>         Click a Control or viewport position.");
	print_line("  mouse <move|down|up|wheel> <node-path>|<x> <y> [--button left|right|middle] [--delta amount]");
	print_line("  type <text>                       Type text into the running game.");
	print_line("  key <key> [--down|--up]           Send a logical key event.");
	print_line("  action <name> [--down|--up]       Send an InputMap action event.");
	print_line("  get <node> <property...>           Read runtime properties.");
	print_line("  set <node> <property> <value>     Assign a runtime property.");
	print_line("  call <node> <method> [args...]    Call a runtime method.");
	print_line("    --wait-through-breakpoint       Keep waiting when the call hard-breaks.");
	print_line("    --detach                        Dispatch without waiting for a result.");
	print_line("  get_static <class.member...>      Read named-class static members.");
	print_line("  set_static <class.member> <value> Assign a named-class static member.");
	print_line("  call_static <class.method> [...]  Call a named-class static method.");
	print_line("  list <target> [options]           List node, class, script, type, or function metadata.");
	print_line("    --filter-type <type>            Filter members by declared type and inheritance.");
	print_line("    --exclude-builtin               Hide inherited native Godot members.");
	print_line("  source_info <target> [--json]     Resolve a declaration or show built-in Godot API docs.");
	print_line("  rename <target> <new-name>        Semantically rename a GDScript symbol.");
	print_line("    --at <file>:<line>:<column>     Rename the symbol at a one-based source position.");
	print_line("    --dry-run                       Validate and preview the rename without writing files.");
	print_line("  logs [options]                    Show Output and structured Debugger errors.");
	print_line("    --source <source>               Select output, debugger, or all.");
	print_line("    --level <level>                 Select standard, warning, error, or editor messages.");
	print_line("    --tail <number>                 Return the newest entries per source (default: 100).");
	print_line("    --after <sequence>              Page oldest unread Debugger entries; requires --source debugger. --tail sets page size.");
	print_line("  clear_logs [options]              Clear Output and Debugger error buffers.");
	print_line("  breakpoint|bp <action> [...]      Add, list, remove, enable, disable, or clear breakpoints.");
	print_line("    add <file>:<line> [options]     Add a logical breakpoint; several may share one line.");
	print_line("    --name <name>                   Assign a unique breakpoint name.");
	print_line("    --condition <expression>        Stop only when the expression returns true.");
	print_line("    --one-shot                      Remove this logical breakpoint after it matches.");
	print_line("    remove|enable|disable <id|name> Select a breakpoint by ID or name.");
	print_line("  debug <action> [options]          Inspect or control a hard debugger pause.");
	print_line("    Control: state, pause, continue|resume, step_into, step_over, step_out, wait.");
	print_line("    Inspect: stack, frame, locals, members, globals, vars.");
	print_line("    --frame <index>                 Select a frame for a scoped-variable command.");
	print_line("    members [nested.path]           Inspect self or a nested live Object.");
	print_line("    members --all                   Include inherited script and native properties.");
	print_line("    members --all --exclude-builtin Show all user-declared members only.");
	print_line("    members --filter-type <type>    Filter fields by declared type and inheritance.");
	print_line("    members --filter-name <text>    Filter fields by a name substring.");
	print_line("  wait [--physics] [--count <n>]    Wait for running frames or ticks.");
	print_line("  pause                             Pause process and physics phases.");
	print_line("  resume [node-path]                Resume a full pause, or only one node subtree.");
	print_line("  step [--count <number>]           Advance paused process frames.");
	print_line("  pause_physics                     Pause fixed physics ticks only.");
	print_line("  resume_physics                    Resume physics-only pausing.");
	print_line("  step_physics [--count <number>]   Advance paused physics ticks.");
	print_line("  check [--standalone]              Check GDScript and scene/resource syntax; use the editor when available, otherwise check saved files locally without importing assets.");
	print_line("    --standalone                     Check saved files directly, without editor discovery.");
	print_line("    --errors-limit <number>           Stop project checking at this many errors (default: 100).");
	print_line("    --native [--target client|server] [--jobs N] Check native source types and C++ lowering without an editor, resource generation or C++ compilation.");
	print_line("  format [paths...] [options]       Format GDScript using the running editor (--check, --diff).");
	print_line("  help                              Show this help.");
}

void print_status_human(const Dictionary &p_response) {
	print_line("WGodot editor: connected");
	print_line("Project: " + String(p_response.get("project_root", String())));
	print_line(vformat("Editor: PID %d", (int64_t)p_response.get("editor_pid", 0)));
	const String main_scene = p_response.get("main_scene", String());
	const String main_scene_script = p_response.get("main_scene_script", String());
	print_line("Main scene: " + (main_scene.is_empty() ? "<not configured>" : main_scene));
	const bool main_scene_script_known = p_response.get("main_scene_script_known", true);
	print_line("Main Scene script: " + (!main_scene_script_known ? "<not loaded>" : main_scene_script.is_empty() ? "<none>" : main_scene_script));

	const int active_sessions = p_response.get("active_sessions", 0);
	const int automatic_session = p_response.get("automatic_session", -1);
	if (active_sessions == 0) {
		print_line("Game: not running");
	} else if (automatic_session >= 0) {
		const Array sessions = p_response.get("sessions", Array());
		int64_t game_pid = 0;
		bool game_paused = false;
		bool physics_paused = false;
		for (const Variant &session_variant : sessions) {
			const Dictionary session = session_variant;
			if ((int)session.get("id", -1) == automatic_session) {
				game_pid = session.get("pid", 0);
				game_paused = session.get("game_paused", false);
				physics_paused = session.get("physics_paused", false);
				break;
			}
		}
		String game_state = "running";
		if (game_paused) {
			game_state = "paused";
		} else if (physics_paused) {
			game_state = "running, physics paused";
		}
		print_line(vformat("Game: %s (session %d, PID %d)", game_state, automatic_session, game_pid));
		if (active_sessions > 1) {
			print_line(vformat("Sessions: %d active; using the editor-selected session", active_sessions));
		}
	} else {
		print_line(vformat("Game: %d sessions are active, but none is selected", active_sessions));
	}
}

int print_status_response(const Dictionary &p_response, bool p_json_output) {
	if (p_json_output) {
		print_line(JSON::stringify(p_response, "", true));
	} else if ((bool)p_response.get("ok", false)) {
		print_status_human(p_response);
	} else {
		print_line("wgodot: " + String(p_response.get("message", "The editor rejected the request.")));
	}
	return (bool)p_response.get("ok", false) ? 0 : 4;
}

int request_editor(const Dictionary &p_request, Dictionary &r_response);

int run_status(const Vector<String> &p_arguments) {
	bool json_output = false;
	int requested_session = -1;
	for (int i = 0; i < p_arguments.size(); i++) {
		const String &argument = p_arguments[i];
		if (argument == "--json") {
			json_output = true;
		} else if (argument == "--session") {
			if (i + 1 >= p_arguments.size() || !p_arguments[i + 1].is_valid_int()) {
				print_line("wgodot: --session requires a non-negative integer session ID.");
				return 2;
			}
			requested_session = p_arguments[++i].to_int();
			if (requested_session < 0) {
				print_line("wgodot: --session requires a non-negative integer session ID.");
				return 2;
			}
		} else {
			print_line("wgodot: unknown status argument: " + argument);
			return 2;
		}
	}

	Dictionary request;
	request["protocol"] = PROTOCOL_VERSION;
	request["command"] = "status";
	if (requested_session >= 0) {
		request["session"] = requested_session;
	}

	Dictionary response;
	const int connection_result = request_editor(request, response);
	const int status_result = print_status_response(response, json_output);
	return connection_result != 0 ? connection_result : status_result;
}

int request_editor(const Dictionary &p_request, Dictionary &r_response) {
	bool project_was_resolved = false;
	const Vector<EditorRecord> records = find_editor_records(project_was_resolved);
	const uint64_t discovery_timeout = String(p_request.get("command", String())) == "check" ? 250 : DISCOVERY_TIMEOUT_MSEC;
	const uint64_t discovery_deadline = OS::get_singleton()->get_ticks_msec() + discovery_timeout;
	Vector<EditorConnection> connections;
	// Probe all recorded ports together, so stale editors share one timeout.
	for (const EditorRecord &record : records) {
		EditorConnection connection;
		connection.record = record;
		connection.tcp.instantiate();
		if (connection.tcp->connect_to_host(IPAddress(record.host), record.port) == OK) {
			connections.push_back(connection);
		}
	}
	Dictionary discovered_response;
	int live_editor_count = 0;

	while (!connections.is_empty() && OS::get_singleton()->get_ticks_msec() < discovery_deadline) {
		int newest_index = -1;
		for (int i = connections.size() - 1; i >= 0; i--) {
			connections[i].tcp->poll();
			const StreamPeerTCP::Status status = connections[i].tcp->get_status();
			if (status == StreamPeerTCP::STATUS_ERROR || status == StreamPeerTCP::STATUS_NONE) {
				connections.remove_at(i);
				if (newest_index > i) {
					newest_index--;
				}
			} else if (status == StreamPeerTCP::STATUS_CONNECTED) {
				// Export/import processes also publish an endpoint. Keep commands
				// on the interactive editor when it shares the same project.
				const EditorRecord &candidate = connections[i].record;
				if (newest_index < 0 ||
						(candidate.command_line != connections[newest_index].record.command_line ?
								!candidate.command_line :
								candidate.started_at > connections[newest_index].record.started_at)) {
					newest_index = i;
				}
			}
		}
		if (newest_index < 0) {
			OS::get_singleton()->delay_usec(100);
			continue;
		}

		Dictionary response;
		bool sent = false;
		if (send_request(connections[newest_index], p_request, response, discovery_deadline, sent)) {
			if (!(bool)response.get("ok", false) && String(response.get("error", String())) == "authentication_failed") {
				connections.remove_at(newest_index);
				continue;
			}
			if (project_was_resolved) {
				r_response = response;
				return 0;
			}
			discovered_response = response;
			live_editor_count++;
		} else if (sent) {
			// The command may still be running. Do not retry in another editor.
			r_response["ok"] = false;
			r_response["error"] = "editor_response_lost";
			r_response["message"] = vformat("The editor did not respond to '%s'. The command may still be running.", String(p_request.get("command", String())));
			return 3;
		}
		connections.remove_at(newest_index);
	}

	if (!project_was_resolved && live_editor_count == 1) {
		r_response = discovered_response;
		return 0;
	}

	r_response["ok"] = false;
	if (!project_was_resolved && live_editor_count > 1) {
		r_response["error"] = "multiple_editors";
		r_response["message"] = "No project.godot was found and more than one WGodot editor is running.";
	} else {
		r_response["error"] = "editor_not_found";
		r_response["message"] = project_was_resolved ? "No running WGodot editor was found for this project." : "No running WGodot editor was found.";
	}
	return 3;
}

struct GameCommandOptions {
	bool json_output = false;
	int session = -1;
	int max_depth = -1;
	String root;
	String output;
	PackedStringArray include_types;
	PackedStringArray exclude_types;
	PackedStringArray properties;
};

bool append_comma_separated_values(const String &p_option, const String &p_value, const String &p_description, PackedStringArray &r_values) {
	const PackedStringArray values = p_value.split(",");
	for (int i = 0; i < values.size(); i++) {
		const String value = values[i].strip_edges();
		if (value.is_empty()) {
			print_line("wgodot: " + p_option + " requires one or more comma-separated " + p_description + ".");
			return false;
		}
		r_values.push_back(value);
	}
	return true;
}

bool parse_game_command_options(const String &p_command, const Vector<String> &p_arguments, bool p_allow_tree_options, bool p_allow_output, GameCommandOptions &r_options) {
	for (int i = 0; i < p_arguments.size(); i++) {
		const String &argument = p_arguments[i];
		if (argument == "--json") {
			r_options.json_output = true;
		} else if (argument == "--session") {
			if (i + 1 >= p_arguments.size() || !p_arguments[i + 1].is_valid_int() || p_arguments[i + 1].to_int() < 0) {
				print_line("wgodot: --session requires a non-negative integer session ID.");
				return false;
			}
			r_options.session = p_arguments[++i].to_int();
		} else if (p_allow_tree_options && (argument == "--include" || argument == "--exclude")) {
			if (i + 1 >= p_arguments.size()) {
				print_line("wgodot: " + argument + " requires one or more type names.");
				return false;
			}
			PackedStringArray &types = argument == "--include" ? r_options.include_types : r_options.exclude_types;
			if (!append_comma_separated_values(argument, p_arguments[++i], "type names", types)) {
				return false;
			}
		} else if (p_allow_tree_options && argument == "--property") {
			if (i + 1 >= p_arguments.size()) {
				print_line("wgodot: --property requires one or more property names.");
				return false;
			}
			if (!append_comma_separated_values(argument, p_arguments[++i], "property names", r_options.properties)) {
				return false;
			}
		} else if (p_allow_tree_options && argument == "--depth") {
			if (i + 1 >= p_arguments.size() || !p_arguments[i + 1].is_valid_int() || p_arguments[i + 1].to_int() < 0) {
				print_line("wgodot: --depth requires a non-negative integer.");
				return false;
			}
			r_options.max_depth = p_arguments[++i].to_int();
		} else if (p_allow_tree_options && argument == "--root") {
			if (i + 1 >= p_arguments.size()) {
				print_line("wgodot: --root requires a node path.");
				return false;
			}
			r_options.root = p_arguments[++i];
		} else if (p_allow_output && (argument == "-o" || argument == "--output")) {
			if (i + 1 >= p_arguments.size()) {
				print_line("wgodot: " + argument + " requires a file path.");
				return false;
			}
			r_options.output = make_absolute_output_path(p_arguments[++i]);
		} else {
			print_line("wgodot: unknown " + p_command + " argument: " + argument);
			return false;
		}
	}
	if (p_allow_tree_options && r_options.include_types.is_empty()) {
		r_options.include_types.push_back("*");
	}
	return true;
}

void add_game_options_to_request(const GameCommandOptions &p_options, Dictionary &r_request) {
	Dictionary options;
	options["max_depth"] = p_options.max_depth;
	if (!p_options.include_types.is_empty()) {
		options["include_types"] = p_options.include_types;
	}
	if (!p_options.exclude_types.is_empty()) {
		options["exclude_types"] = p_options.exclude_types;
	}
	if (!p_options.properties.is_empty()) {
		options["properties"] = p_options.properties;
	}
	if (!p_options.root.is_empty()) {
		options["root"] = p_options.root;
	}
	if (!p_options.output.is_empty()) {
		options["output"] = p_options.output;
	}
	r_request["options"] = options;
	if (p_options.session >= 0) {
		r_request["session"] = p_options.session;
	}
}

void print_tree(const Array &p_tree) {
	for (const Variant &entry_variant : p_tree) {
		const Dictionary entry = entry_variant;
		const int depth = entry.get("depth", 0);
		String line = String("  ").repeat(depth) + String(entry.get("name", String())) + " [" + String(entry.get("type", String())) + "] " + String(entry.get("path", String()));
		const Array properties = entry.get("properties", Array());
		if (!properties.is_empty()) {
			line += ": ";
			for (int i = 0; i < properties.size(); i++) {
				const Dictionary property = properties[i];
				if (i > 0) {
					line += "; ";
				}
				line += String(property.get("name", String())) + ": " + String(property.get("value", "<missing>"));
			}
		}
		print_line(line);
	}
}

int print_command_response(const Dictionary &p_response, bool p_json_output) {
	if (p_json_output) {
		print_line(JSON::stringify(p_response, "", true));
		return (bool)p_response.get("ok", false) ? 0 : 4;
	}
	if (!(bool)p_response.get("ok", false)) {
		print_line("wgodot: " + String(p_response.get("message", "The editor rejected the request.")));
		if (String(p_response.get("command", String())) == "run") {
			const String reason = p_response.get("reason", String());
			if (!reason.is_empty()) {
				print_line("Reason: " + reason);
			}
			const Dictionary frame = p_response.get("frame", Dictionary());
			if (!frame.is_empty()) {
				print_line(vformat("Frame #%d: %s:%d @ %s", (int)frame.get("index", 0), String(frame.get("file", String())), (int)frame.get("line", 0), String(frame.get("function", String()))));
			}
			WGodotLogsCLI::print_debugger_entries(p_response);
			const String guidance = p_response.get("guidance", String());
			if (!guidance.is_empty()) {
				print_line(guidance);
			}
		}
		return 4;
	}

	const String command = p_response.get("command", String());
	if (command == "run") {
		print_line(vformat("Game started: %s (session %d, PID %d)", String(p_response.get("scene", String())), (int)p_response.get("session", -1), (int64_t)p_response.get("pid", 0)));
	} else if (command == "stop") {
		print_line((bool)p_response.get("was_running", false) ? "Game stopped." : "Game was not running.");
	} else if (command == "import") {
		const PackedStringArray scenes = p_response.get("reloaded_scenes", PackedStringArray());
		print_line(vformat("Project files refreshed and assets imported; %d changed scene(s) reloaded.", scenes.size()));
	} else if (command == "move") {
		const Array moves = p_response.get("moves", Array());
		for (const Dictionary move : moves) {
			print_line(String(move["source"]) + " -> " + String(move["destination"]));
		}
		print_line(vformat("%s %d resource(s); %d file(s) reference them.", (bool)p_response.get("dry_run", false) ? "Would move" : "Moved", (int)p_response.get("resource_count", 0), (int)p_response.get("updated_files", 0)));
	} else if (command == "tree") {
		print_tree(p_response.get("tree", Array()));
	} else if (command == "ss") {
		const Dictionary screenshot = p_response.get("screenshot", Dictionary());
		print_line(vformat("Screenshot: %s (%dx%d)", String(screenshot.get("path", String())), (int)screenshot.get("width", 0), (int)screenshot.get("height", 0)));
	} else if (command == "observe") {
		const Dictionary screenshot = p_response.get("screenshot", Dictionary());
		print_line(vformat("Screenshot: %s (%dx%d)", String(screenshot.get("path", String())), (int)screenshot.get("width", 0), (int)screenshot.get("height", 0)));
		print_tree(p_response.get("tree", Array()));
	} else if (command == "click") {
		const String target = p_response.get("target", String());
		if (String(p_response.get("mode", String())) == "method") {
			print_line("Called simulate_click(): " + target);
		} else {
			const String location = target.is_empty() ? vformat("(%s, %s)", p_response.get("x", 0.0), p_response.get("y", 0.0)) : target;
			print_line(vformat("Clicked %s with %s.", location, String(p_response.get("button", "left"))));
		}
	} else if (command == "mouse") {
		print_line(vformat("Mouse %s at (%s, %s).", p_response.get("operation", String()), p_response.get("x", 0.0), p_response.get("y", 0.0)));
	} else if (command == "type") {
		print_line(vformat("Typed %d characters.", (int)p_response.get("characters", 0)));
	} else if (command == "key") {
		print_line(vformat("Key %s: %s.", String(p_response.get("key", String())), String(p_response.get("state", String()))));
	} else if (command == "action") {
		print_line(vformat("Action %s: %s.", String(p_response.get("action", String())), String(p_response.get("state", String()))));
	} else if (command == "get" || command == "get_static") {
		const Array values = p_response.get("values", Array());
		for (const Variant &value_variant : values) {
			const Dictionary value = value_variant;
			print_line(String(value.get("property", String())) + " = " + String(value.get("value", String())));
		}
	} else if (command == "set" || command == "set_static") {
		const Dictionary result = p_response.get("result", Dictionary());
		print_line(String(p_response.get("property", String())) + " = " + String(result.get("value", String())));
	} else if (command == "call" || command == "call_static") {
		if ((bool)p_response.get("detached", false)) {
			print_line(vformat("Call dispatched (request %d).", (int64_t)p_response.get("request_id", 0)));
		} else if (!(bool)p_response.get("completed", true) && String(p_response.get("state", String())) == "breaked") {
			print_line("Call paused by a hard debugger break before completion.");
			const String reason = p_response.get("reason", String());
			if (!reason.is_empty()) {
				print_line("Reason: " + reason);
			}
			const Array matched_breakpoints = p_response.get("matched_breakpoints", Array());
			for (const Variant &match_variant : matched_breakpoints) {
				const Dictionary match = match_variant;
				const String name = match.get("name", String());
				const int id = match.get("id", 0);
				const bool one_shot_removed = match.get("one_shot_removed", false);
				const String matched = name.is_empty() ? vformat("#%d%s", id, one_shot_removed ? " (one-shot removed)" : "") : vformat("%s (#%d%s)", name, id, one_shot_removed ? ", one-shot removed" : "");
				print_line("Matched: " + matched);
				const String condition = match.get("condition", String());
				if (!condition.is_empty()) {
					print_line("Condition: " + condition);
				}
			}
			const Array condition_errors = p_response.get("breakpoint_condition_errors", Array());
			for (const Variant &error_variant : condition_errors) {
				const Dictionary condition_error = error_variant;
				const String name = condition_error.get("name", String());
				const String label = name.is_empty() ? vformat("#%d", (int)condition_error.get("id", 0)) : vformat("%s (#%d)", name, (int)condition_error.get("id", 0));
				print_line("Condition error: " + label + ": " + String(condition_error.get("error", String())));
			}
			const Dictionary frame = p_response.get("frame", Dictionary());
			if (!frame.is_empty()) {
				print_line(vformat("Frame #%d: %s:%d @ %s", (int)frame.get("index", 0), String(frame.get("file", String())), (int)frame.get("line", 0), String(frame.get("function", String()))));
			}
			print_line("The call will continue after: godot --wg debug resume");
		} else {
			const Dictionary result = p_response.get("result", Dictionary());
			print_line("Result: " + String(result.get("value", String())));
		}
	} else if (command == "list") {
		const String declaration = p_response.get("declaration", String());
		if (!declaration.is_empty()) {
			print_line(declaration);
		}
		const String location = p_response.get("location", String());
		if (!location.is_empty()) {
			print_line(location);
		}
		const Array sections = p_response.get("sections", Array());
		if (sections.is_empty() && String(p_response.get("target_kind", String())) != "function") {
			print_line("No matching members.");
		}
		for (int section_index = 0; section_index < sections.size(); section_index++) {
			const Dictionary section = sections[section_index];
			if (section_index > 0) {
				print_line("");
			}
			print_line(String(section.get("title", String())) + ":");
			const Array members = section.get("members", Array());
			for (const Variant &member_variant : members) {
				const Dictionary member = member_variant;
				print_line("- " + String(member.get("display", String())));
			}
		}
	} else if (command == "wait") {
		const String phase = p_response.get("phase", "process");
		const int count = p_response.get("count", 1);
		const String unit = phase == "physics" ? (count == 1 ? "physics tick" : "physics ticks") : (count == 1 ? "process frame" : "process frames");
		print_line(vformat("Waited for %d %s.", count, unit));
	} else if (command == "pause") {
		print_line("Game paused.");
	} else if (command == "resume") {
		const String resumed_subtree = p_response.get("resumed_subtree", String());
		if (!resumed_subtree.is_empty()) {
			print_line("Resumed node subtree while the game remains paused: " + resumed_subtree);
		} else {
			print_line((bool)p_response.get("physics_effectively_paused", false) ? "Game process resumed; physics remains paused." : "Game resumed.");
		}
	} else if (command == "pause_physics") {
		print_line("Physics paused.");
	} else if (command == "resume_physics") {
		print_line((bool)p_response.get("physics_effectively_paused", false) ? "Physics-only pause cleared; the full game pause is still active." : "Physics resumed.");
	} else if (command == "step") {
		print_line(vformat("Advanced %d process step(s).", (int)p_response.get("count", 1)));
	} else if (command == "step_physics") {
		print_line(vformat("Advanced %d physics step(s).", (int)p_response.get("count", 1)));
	}
	return 0;
}

int run_editor_command(const Dictionary &p_request, bool p_json_output) {
	Dictionary response;
	const int discovery_result = request_editor(p_request, response);
	if (discovery_result != 0) {
		if (p_json_output) {
			print_line(JSON::stringify(response, "", true));
		} else {
			print_line("wgodot: " + String(response.get("message", "No matching editor was found.")));
		}
		return discovery_result;
	}
	return print_command_response(response, p_json_output);
}

int run_check_command(const Dictionary &p_options) {
	Dictionary request;
	request["protocol"] = PROTOCOL_VERSION;
	request["command"] = "check";
	request["options"] = p_options;

	Dictionary response;
	if (!(bool)p_options.get("standalone", false)) {
		const int discovery_result = request_editor(request, response);
		if (discovery_result != 0 && String(response.get("error", String())) != "editor_not_found") {
			print_line("wgodot: " + String(response.get("message", "Editor discovery failed.")));
			return discovery_result;
		}
	}
	if (response.is_empty() || String(response.get("error", String())) == "editor_not_found") {
		print_line("wgodot-check: checking saved files locally (no editor or asset import).");
		response = WGodotProjectCheck::run_standalone(project_operation_timeout(request), p_options.get("errors_limit", 100));
	}
	if (!(bool)response.get("ok", false)) {
		print_line("wgodot: " + String(response.get("message", "Could not check the project.")));
		return 4;
	}

	const PackedStringArray output = response.get("output", PackedStringArray());
	for (const String &line : output) {
		print_line(line);
	}
	return response.get("exit_code", 1);
}

int run_game_query_command(const String &p_command, const Vector<String> &p_arguments) {
	GameCommandOptions options;
	const bool allow_tree_options = p_command == "tree" || p_command == "observe";
	const bool allow_output = p_command == "ss" || p_command == "observe";
	if (!parse_game_command_options(p_command, p_arguments, allow_tree_options, allow_output, options)) {
		return 2;
	}

	Dictionary request;
	request["protocol"] = PROTOCOL_VERSION;
	request["command"] = p_command;
	add_game_options_to_request(options, request);
	return run_editor_command(request, options.json_output);
}

struct InputCommandOptions {
	bool json_output = false;
	bool double_click = false;
	int session = -1;
	double strength = 1.0;
	double delta = 1.0;
	String button = "left";
	String state = "tap";
	Vector<String> operands;
};

bool parse_input_command_options(const String &p_command, const Vector<String> &p_arguments, InputCommandOptions &r_options) {
	for (int i = 0; i < p_arguments.size(); i++) {
		const String &argument = p_arguments[i];
		if (argument == "--json") {
			r_options.json_output = true;
		} else if (argument == "--session") {
			if (i + 1 >= p_arguments.size() || !p_arguments[i + 1].is_valid_int() || p_arguments[i + 1].to_int() < 0) {
				print_line("wgodot: --session requires a non-negative integer session ID.");
				return false;
			}
			r_options.session = p_arguments[++i].to_int();
		} else if ((p_command == "key" || p_command == "action") && (argument == "--down" || argument == "--up")) {
			if (r_options.state != "tap") {
				print_line("wgodot: specify only one of --down or --up.");
				return false;
			}
			r_options.state = argument == "--down" ? "down" : "up";
		} else if (p_command == "action" && argument == "--strength") {
			if (i + 1 >= p_arguments.size() || !p_arguments[i + 1].is_valid_float()) {
				print_line("wgodot: --strength requires a number from 0 to 1.");
				return false;
			}
			r_options.strength = p_arguments[++i].to_float();
			if (r_options.strength < 0.0 || r_options.strength > 1.0) {
				print_line("wgodot: --strength requires a number from 0 to 1.");
				return false;
			}
		} else if ((p_command == "click" || p_command == "mouse") && argument == "--button") {
			if (i + 1 >= p_arguments.size()) {
				print_line("wgodot: --button requires left, right, or middle.");
				return false;
			}
			r_options.button = p_arguments[++i].to_lower();
			if (r_options.button != "left" && r_options.button != "right" && r_options.button != "middle") {
				print_line("wgodot: --button requires left, right, or middle.");
				return false;
			}
		} else if (p_command == "mouse" && argument == "--delta") {
			if (i + 1 >= p_arguments.size() || !p_arguments[i + 1].is_valid_float()) {
				print_line("wgodot: --delta requires a nonzero number; positive scrolls down.");
				return false;
			}
			r_options.delta = p_arguments[++i].to_float();
			if (!Math::is_finite(r_options.delta) || r_options.delta == 0) {
				print_line("wgodot: --delta must be finite and nonzero.");
				return false;
			}
		} else if (p_command == "click" && argument == "--double") {
			r_options.double_click = true;
		} else if (argument.begins_with("--")) {
			print_line("wgodot: unknown " + p_command + " argument: " + argument);
			return false;
		} else {
			r_options.operands.push_back(argument);
		}
	}
	return true;
}

int run_input_command(const String &p_command, const Vector<String> &p_arguments) {
	InputCommandOptions command_options;
	if (!parse_input_command_options(p_command, p_arguments, command_options)) {
		return 2;
	}

	Dictionary options;
	if (p_command == "mouse") {
		if (command_options.operands.is_empty()) {
			print_line("wgodot: mouse requires move, down, up, or wheel and a target.");
			return 2;
		}
		const String operation = command_options.operands[0];
		if (operation != "move" && operation != "down" && operation != "up" && operation != "wheel") {
			print_line("wgodot: mouse operation must be move, down, up, or wheel.");
			return 2;
		}
		options["operation"] = operation;
		options["delta"] = command_options.delta;
		command_options.operands.remove_at(0);
	}
	if (p_command == "click" || p_command == "mouse") {
		if (command_options.operands.size() == 1) {
			options["target"] = command_options.operands[0];
		} else if (command_options.operands.size() == 2 && command_options.operands[0].is_valid_float() && command_options.operands[1].is_valid_float()) {
			options["x"] = command_options.operands[0].to_float();
			options["y"] = command_options.operands[1].to_float();
		} else {
			print_line("wgodot: " + p_command + " requires one node path or two numeric coordinates.");
			return 2;
		}
		options["button"] = command_options.button;
		options["double"] = command_options.double_click;
	} else if (p_command == "type") {
		if (command_options.operands.size() != 1) {
			print_line("wgodot: type requires one text argument; quote text containing spaces.");
			return 2;
		}
		options["text"] = command_options.operands[0];
	} else if (p_command == "key") {
		if (command_options.operands.size() != 1) {
			print_line("wgodot: key requires one key name, such as Enter or Ctrl+A.");
			return 2;
		}
		options["key"] = command_options.operands[0];
		options["state"] = command_options.state;
	} else if (p_command == "action") {
		if (command_options.operands.size() != 1 || command_options.operands[0].is_empty()) {
			print_line("wgodot: action requires one InputMap action name.");
			return 2;
		}
		options["action"] = command_options.operands[0];
		options["state"] = command_options.state;
		options["strength"] = command_options.strength;
	}

	Dictionary request;
	request["protocol"] = PROTOCOL_VERSION;
	request["command"] = p_command;
	request["options"] = options;
	if (command_options.session >= 0) {
		request["session"] = command_options.session;
	}
	return run_editor_command(request, command_options.json_output);
}

struct RuntimeCommandOptions {
	bool json_output = false;
	bool wait_through_breakpoint = false;
	bool detach = false;
	int session = -1;
	Vector<String> operands;
};

bool parse_runtime_command_options(const String &p_command, const Vector<String> &p_arguments, RuntimeCommandOptions &r_options) {
	bool options_finished = false;
	for (int i = 0; i < p_arguments.size(); i++) {
		const String &argument = p_arguments[i];
		if (!options_finished && argument == "--") {
			options_finished = true;
		} else if (!options_finished && argument == "--json") {
			r_options.json_output = true;
		} else if (!options_finished && (p_command == "call" || p_command == "call_static") && argument == "--wait-through-breakpoint") {
			r_options.wait_through_breakpoint = true;
		} else if (!options_finished && (p_command == "call" || p_command == "call_static") && argument == "--detach") {
			r_options.detach = true;
		} else if (!options_finished && argument == "--session") {
			if (i + 1 >= p_arguments.size() || !p_arguments[i + 1].is_valid_int() || p_arguments[i + 1].to_int() < 0) {
				print_line("wgodot: --session requires a non-negative integer session ID.");
				return false;
			}
			r_options.session = p_arguments[++i].to_int();
		} else if (!options_finished && argument.begins_with("--")) {
			print_line("wgodot: unknown " + p_command + " argument: " + argument);
			return false;
		} else {
			r_options.operands.push_back(argument);
		}
	}
	if (r_options.wait_through_breakpoint && r_options.detach) {
		print_line("wgodot: --wait-through-breakpoint and --detach cannot be combined.");
		return false;
	}
	return true;
}

int run_runtime_command(const String &p_command, const Vector<String> &p_arguments) {
	RuntimeCommandOptions command_options;
	if (!parse_runtime_command_options(p_command, p_arguments, command_options)) {
		return 2;
	}

	Dictionary options;
	if (p_command == "get") {
		if (command_options.operands.size() < 2) {
			print_line("wgodot: get requires a node path and at least one property path.");
			return 2;
		}
		options["target"] = command_options.operands[0];
		PackedStringArray properties;
		for (int i = 1; i < command_options.operands.size(); i++) {
			properties.push_back(command_options.operands[i]);
		}
		options["properties"] = properties;
	} else if (p_command == "set") {
		if (command_options.operands.size() != 3) {
			print_line("wgodot: set requires a node path, property path, and one value; quote values containing spaces.");
			return 2;
		}
		options["target"] = command_options.operands[0];
		options["property"] = command_options.operands[1];
		options["value"] = command_options.operands[2];
	} else if (p_command == "call") {
		if (command_options.operands.size() < 2) {
			print_line("wgodot: call requires a node path and method path.");
			return 2;
		}
		options["target"] = command_options.operands[0];
		options["method"] = command_options.operands[1];
		PackedStringArray arguments;
		for (int i = 2; i < command_options.operands.size(); i++) {
			arguments.push_back(command_options.operands[i]);
		}
		options["arguments"] = arguments;
	} else if (p_command == "get_static") {
		if (command_options.operands.is_empty()) {
			print_line("wgodot: get_static requires at least one named-class member path.");
			return 2;
		}
		PackedStringArray members;
		for (const String &operand : command_options.operands) {
			members.push_back(operand);
		}
		options["members"] = members;
	} else if (p_command == "set_static") {
		if (command_options.operands.size() != 2) {
			print_line("wgodot: set_static requires a named-class member path and one value; quote values containing spaces.");
			return 2;
		}
		options["member"] = command_options.operands[0];
		options["value"] = command_options.operands[1];
	} else if (p_command == "call_static") {
		if (command_options.operands.is_empty()) {
			print_line("wgodot: call_static requires a named-class method path.");
			return 2;
		}
		options["method"] = command_options.operands[0];
		PackedStringArray arguments;
		for (int i = 1; i < command_options.operands.size(); i++) {
			arguments.push_back(command_options.operands[i]);
		}
		options["arguments"] = arguments;
	}
	if (p_command == "call" || p_command == "call_static") {
		options["wait_through_breakpoint"] = command_options.wait_through_breakpoint;
		options["detach"] = command_options.detach;
	}

	Dictionary request;
	request["protocol"] = PROTOCOL_VERSION;
	request["command"] = p_command;
	request["options"] = options;
	if (command_options.session >= 0) {
		request["session"] = command_options.session;
	}
	return run_editor_command(request, command_options.json_output);
}

int run_list_command(const Vector<String> &p_arguments) {
	bool json_output = false;
	int session = -1;
	String target;
	String type_filter;
	PackedStringArray member_types;
	bool exclude_builtin = false;
	bool options_finished = false;

	for (int i = 0; i < p_arguments.size(); i++) {
		const String &argument = p_arguments[i];
		if (!options_finished && argument == "--") {
			options_finished = true;
		} else if (!options_finished && argument == "--json") {
			json_output = true;
		} else if (!options_finished && argument == "--session") {
			if (i + 1 >= p_arguments.size() || !p_arguments[i + 1].is_valid_int() || p_arguments[i + 1].to_int() < 0) {
				print_line("wgodot: --session requires a non-negative integer session ID.");
				return 2;
			}
			session = p_arguments[++i].to_int();
		} else if (!options_finished && argument == "--filter-type") {
			if (i + 1 >= p_arguments.size() || p_arguments[i + 1].strip_edges().is_empty()) {
				print_line("wgodot: --filter-type requires a type name.");
				return 2;
			}
			if (!type_filter.is_empty()) {
				print_line("wgodot: --filter-type may only be specified once.");
				return 2;
			}
			type_filter = p_arguments[++i].strip_edges();
		} else if (!options_finished && argument == "--exclude-builtin") {
			exclude_builtin = true;
		} else if (!options_finished && argument == "--member-type") {
			if (i + 1 >= p_arguments.size()) {
				print_line("wgodot: --member-type requires a member kind, such as func or var.");
				return 2;
			}
			const PackedStringArray kinds = p_arguments[++i].split(",");
			for (const String &kind_source : kinds) {
				const String kind = kind_source.strip_edges();
				if (kind.is_empty()) {
					print_line("wgodot: --member-type contains an empty member kind.");
					return 2;
				}
				member_types.push_back(kind);
			}
		} else if (!options_finished && argument.begins_with("--")) {
			print_line("wgodot: unknown list argument: " + argument);
			return 2;
		} else if (target.is_empty()) {
			target = argument;
		} else {
			print_line("wgodot: list requires exactly one node path, class name, script path, or nested target.");
			return 2;
		}
	}

	if (target.is_empty()) {
		print_line("wgodot: list requires a node path, class name, script path, or nested target.");
		return 2;
	}

	Dictionary options;
	options["target"] = target;
	if (!type_filter.is_empty()) {
		options["filter_type"] = type_filter;
	}
	if (!member_types.is_empty()) {
		options["member_types"] = member_types;
	}
	if (exclude_builtin) {
		options["exclude_builtin"] = true;
	}

	Dictionary request;
	request["protocol"] = PROTOCOL_VERSION;
	request["command"] = "list";
	request["options"] = options;
	if (session >= 0) {
		request["session"] = session;
	}
	return run_editor_command(request, json_output);
}

int run_wait_command(const Vector<String> &p_arguments) {
	bool json_output = false;
	bool physics = false;
	int session = -1;
	int count = 1;
	for (int i = 0; i < p_arguments.size(); i++) {
		const String &argument = p_arguments[i];
		if (argument == "--json") {
			json_output = true;
		} else if (argument == "--physics") {
			physics = true;
		} else if (argument == "--session") {
			if (i + 1 >= p_arguments.size() || !p_arguments[i + 1].is_valid_int() || p_arguments[i + 1].to_int() < 0) {
				print_line("wgodot: --session requires a non-negative integer session ID.");
				return 2;
			}
			session = p_arguments[++i].to_int();
		} else if (argument == "--count") {
			if (i + 1 >= p_arguments.size() || !p_arguments[i + 1].is_valid_int() || p_arguments[i + 1].to_int() <= 0) {
				print_line("wgodot: --count requires a positive integer.");
				return 2;
			}
			count = p_arguments[++i].to_int();
		} else {
			print_line("wgodot: unknown wait argument: " + argument);
			return 2;
		}
	}

	Dictionary options;
	options["physics"] = physics;
	options["count"] = count;
	Dictionary request;
	request["protocol"] = PROTOCOL_VERSION;
	request["command"] = "wait";
	request["options"] = options;
	if (session >= 0) {
		request["session"] = session;
	}
	return run_editor_command(request, json_output);
}

int run_pause_command(const String &p_command, const Vector<String> &p_arguments) {
	bool json_output = false;
	int session = -1;
	int count = 1;
	String target;
	const bool allow_count = p_command == "step" || p_command == "step_physics";
	const bool allow_target = p_command == "resume";
	for (int i = 0; i < p_arguments.size(); i++) {
		const String &argument = p_arguments[i];
		if (argument == "--json") {
			json_output = true;
		} else if (argument == "--session") {
			if (i + 1 >= p_arguments.size() || !p_arguments[i + 1].is_valid_int() || p_arguments[i + 1].to_int() < 0) {
				print_line("wgodot: --session requires a non-negative integer session ID.");
				return 2;
			}
			session = p_arguments[++i].to_int();
		} else if (allow_count && argument == "--count") {
			if (i + 1 >= p_arguments.size() || !p_arguments[i + 1].is_valid_int() || p_arguments[i + 1].to_int() <= 0) {
				print_line("wgodot: --count requires a positive integer.");
				return 2;
			}
			count = p_arguments[++i].to_int();
		} else if (allow_target && !argument.begins_with("-") && target.is_empty()) {
			target = argument;
		} else {
			print_line("wgodot: unknown " + p_command + " argument: " + argument);
			return 2;
		}
	}

	Dictionary options;
	if (allow_count) {
		options["count"] = count;
	}
	if (!target.is_empty()) {
		options["target"] = target;
	}
	Dictionary request;
	request["protocol"] = PROTOCOL_VERSION;
	request["command"] = p_command;
	request["options"] = options;
	if (session >= 0) {
		request["session"] = session;
	}
	return run_editor_command(request, json_output);
}

bool parse_project_timeout(const Vector<String> &p_arguments, int &r_index, Dictionary &r_options) {
	if (r_index + 1 >= p_arguments.size() || !p_arguments[r_index + 1].is_valid_int()) {
		print_line("wgodot: --timeout requires an integer from 1 to 3600 seconds.");
		return false;
	}
	const int64_t seconds = p_arguments[++r_index].to_int();
	if (seconds < 1 || seconds > 3600) {
		print_line("wgodot: --timeout must be between 1 and 3600 seconds.");
		return false;
	}
	r_options["timeout"] = seconds;
	return true;
}

int run_run_command(const Vector<String> &p_arguments) {
	bool json_output = false;
	String mode = "main";
	String scene;
	Dictionary options;
	for (int index = 0; index < p_arguments.size(); index++) {
		const String &argument = p_arguments[index];
		if (argument == "--json") {
			json_output = true;
		} else if (argument == "--timeout") {
			if (!parse_project_timeout(p_arguments, index, options)) {
				return 2;
			}
		} else if (argument == "--current") {
			if (mode != "main" || !scene.is_empty()) {
				print_line("wgodot: specify either --current or a scene path, not both.");
				return 2;
			}
			mode = "current";
		} else if (argument == "--native-render-capture") {
			if (++index >= p_arguments.size()) {
				print_line("wgodot: --native-render-capture requires an output directory.");
				return 2;
			}
			options["native_render_capture"] = p_arguments[index];
		} else if (argument == "--wgodot-startup-profile") {
			options["startup_profile"] = true;
		} else if (argument == "--audio-driver") {
			if (++index >= p_arguments.size() || p_arguments[index].is_empty() || p_arguments[index].begins_with("-")) {
				print_line("wgodot: --audio-driver requires a driver name.");
				return 2;
			}
			options["audio_driver"] = p_arguments[index];
		} else if (argument == "--windowed" || argument == "--fullscreen") {
			if (options.has("window_mode")) {
				print_line("wgodot: specify only one window mode.");
				return 2;
			}
			options["window_mode"] = argument;
		} else if (argument == "--resolution") {
			if (++index >= p_arguments.size()) {
				print_line("wgodot: --resolution requires positive WIDTHxHEIGHT dimensions.");
				return 2;
			}
			const PackedStringArray dimensions = p_arguments[index].split("x");
			if (dimensions.size() != 2 || !dimensions[0].is_valid_int() || !dimensions[1].is_valid_int() || dimensions[0].to_int() <= 0 || dimensions[1].to_int() <= 0) {
				print_line("wgodot: --resolution requires positive WIDTHxHEIGHT dimensions.");
				return 2;
			}
			options["resolution"] = p_arguments[index];
		} else if (argument == "--") {
			PackedStringArray user_arguments;
			while (++index < p_arguments.size()) {
				user_arguments.push_back(p_arguments[index]);
			}
			options["user_arguments"] = user_arguments;
			break;
		} else if (argument == "--fixed-fps") {
			if (++index >= p_arguments.size() || !p_arguments[index].is_valid_int() || p_arguments[index].to_int() < 1 || p_arguments[index].to_int() > 120) {
				print_line("wgodot: --fixed-fps requires 1..120 simulation frames per second.");
				return 2;
			}
			options["fixed_fps"] = p_arguments[index].to_int();
		} else if (!argument.begins_with("-") && scene.is_empty() && mode == "main") {
			scene = argument;
			mode = "custom";
		} else {
			print_line("wgodot: unknown run argument: " + argument);
			return 2;
		}
	}

	options["mode"] = mode;
	if (!scene.is_empty()) {
		options["scene"] = scene;
	}
	Dictionary request;
	request["protocol"] = PROTOCOL_VERSION;
	request["command"] = "run";
	request["options"] = options;
	return run_editor_command(request, json_output);
}

int run_stop_command(const Vector<String> &p_arguments) {
	bool json_output = false;
	for (const String &argument : p_arguments) {
		if (argument == "--json") {
			json_output = true;
		} else {
			print_line("wgodot: unknown stop argument: " + argument);
			return 2;
		}
	}
	Dictionary request;
	request["protocol"] = PROTOCOL_VERSION;
	request["command"] = "stop";
	return run_editor_command(request, json_output);
}

} // namespace

int request_editor_command(const Dictionary &p_request, Dictionary &r_response) {
	return request_editor(p_request, r_response);
}

bool extract_arguments(List<String> &r_arguments, String &r_project_path) {
	List<String>::Element *marker = r_arguments.find("--wg");
	if (marker == nullptr) {
		return false;
	}

	command_requested = true;
	command_arguments.clear();
	for (List<String>::Element *argument = marker->next(); argument; argument = argument->next()) {
		command_arguments.push_back(argument->get());
	}

	List<String>::Element *to_remove = marker;
	while (to_remove) {
		List<String>::Element *next = to_remove->next();
		r_arguments.erase(to_remove);
		to_remove = next;
	}

	if (r_project_path == ".") {
		const String discovered_project = find_project_root_upwards();
		if (!discovered_project.is_empty()) {
			r_project_path = discovered_project;
		}
	}

	return true;
}

bool is_command_requested() {
	return command_requested;
}

bool execute_if_requested(int &r_exit_code) {
	if (!command_requested) {
		return false;
	}

	if (command_arguments.is_empty() || command_arguments[0] == "help" || command_arguments[0] == "--help" || command_arguments[0] == "-h") {
		print_cli_help();
		r_exit_code = 0;
		return true;
	}

	const String command = command_arguments[0];
	Vector<String> arguments;
	for (int i = 1; i < command_arguments.size(); i++) {
		arguments.push_back(command_arguments[i]);
	}

	if (command == "export-cpp") {
		r_exit_code = WGodotCppExporter::run(arguments);
		return true;
	}
	if (command == "update-resources") {
		r_exit_code = WGodotResourceUpdate::run(arguments);
		return true;
	}
	if (command == "capture-pack") {
		r_exit_code = WCapturePack::run(arguments);
		return true;
	}
	if (command == "format") {
		r_exit_code = WGodotFormatCLI::run(arguments);
		return true;
	}
	if (command == "import" || command == "check") {
		if (command == "check" && arguments.has("--native")) {
			Vector<String> native_arguments;
			native_arguments.push_back(ProjectSettings::get_singleton()->globalize_path(
					ProjectSettings::get_singleton()->get_project_data_path().path_join("native_check")));
			native_arguments.push_back("--analyze-only");
			native_arguments.push_back("--standalone");
			for (const String &argument : arguments) {
				if (argument != "--native") {
					native_arguments.push_back(argument);
				}
			}
			r_exit_code = WGodotCppExporter::run(native_arguments);
			return true;
		}
		Dictionary options;
		for (int index = 0; index < arguments.size(); index++) {
			if (command == "check" && arguments[index] == "--standalone") {
				options["standalone"] = true;
				continue;
			}
			if (command == "check" && arguments[index] == "--errors-limit") {
				if (++index >= arguments.size() || !arguments[index].is_valid_int() || arguments[index].to_int() < 1 || arguments[index].to_int() > INT32_MAX) {
					print_line("wgodot: --errors-limit requires an integer between 1 and 2147483647.");
					r_exit_code = 2;
					return true;
				}
				options["errors_limit"] = arguments[index].to_int();
				continue;
			}
			if (arguments[index] != "--timeout") {
				print_line("wgodot: unknown " + command + " argument: " + arguments[index]);
				r_exit_code = 2;
				return true;
			}
			if (!parse_project_timeout(arguments, index, options)) {
				r_exit_code = 2;
				return true;
			}
		}
		if (command == "import") {
			Dictionary request;
			request["protocol"] = PROTOCOL_VERSION;
			request["command"] = "import";
			request["options"] = options;
			r_exit_code = run_editor_command(request, false);
		} else if (!ProjectSettings::get_singleton()->is_project_loaded()) {
			print_line("wgodot: no project.godot could be found.");
			r_exit_code = 3;
		} else {
			r_exit_code = run_check_command(options);
		}
		return true;
	}
	if (command == "move") {
		PackedStringArray paths;
		bool dry_run = false;
		bool json = false;
		for (const String &argument : arguments) {
			if (argument == "--dry-run") {
				dry_run = true;
			} else if (argument == "--json") {
				json = true;
			} else {
				paths.push_back(argument);
			}
		}
		if (paths.is_empty() || paths.size() % 2 != 0) {
			print_line("wgodot: move expects source/destination pairs, with optional --dry-run and --json.");
			r_exit_code = 2;
		} else {
			Dictionary options;
			options["paths"] = paths;
			options["dry_run"] = dry_run;
			Dictionary request;
			request["protocol"] = PROTOCOL_VERSION;
			request["command"] = "move";
			request["options"] = options;
			r_exit_code = run_editor_command(request, json);
		}
		return true;
	}

	if (command == "status") {
		r_exit_code = run_status(arguments);
		return true;
	}
	if (command == "run") {
		r_exit_code = run_run_command(arguments);
		return true;
	}
	if (command == "stop") {
		r_exit_code = run_stop_command(arguments);
		return true;
	}
	if (command == "tree" || command == "ss" || command == "screenshot" || command == "observe") {
		r_exit_code = run_game_query_command(command == "screenshot" ? "ss" : command, arguments);
		return true;
	}
	if (command == "click" || command == "mouse" || command == "type" || command == "key" || command == "action") {
		r_exit_code = run_input_command(command, arguments);
		return true;
	}
	if (command == "get" || command == "set" || command == "call" || command == "get_static" || command == "set_static" || command == "call_static") {
		r_exit_code = run_runtime_command(command, arguments);
		return true;
	}
	if (command == "list") {
		r_exit_code = run_list_command(arguments);
		return true;
	}
	if (command == "source_info") {
		r_exit_code = WGodotRenameCLI::run_source_info(arguments);
		return true;
	}
	if (command == "rename") {
		r_exit_code = WGodotRenameCLI::run_rename(arguments);
		return true;
	}
	if (command == "logs" || command == "clear_logs") {
		r_exit_code = WGodotLogsCLI::run(command, arguments);
		return true;
	}
	if (command == "profile") {
		r_exit_code = WGodotProfilerCLI::run(arguments);
		return true;
	}
	if (command == "perf" || command == "textures") {
		r_exit_code = WGodotPerformanceCLI::run(command, arguments);
		return true;
	}
	if (command == "breakpoint" || command == "bp") {
		r_exit_code = WGodotDebugCLI::run_breakpoint(arguments);
		return true;
	}
	if (command == "debug") {
		r_exit_code = WGodotDebugCLI::run_debug(arguments);
		return true;
	}
	if (command == "wait") {
		r_exit_code = run_wait_command(arguments);
		return true;
	}
	if (command == "pause" || command == "resume" || command == "step" || command == "pause_physics" || command == "resume_physics" || command == "step_physics") {
		r_exit_code = run_pause_command(command, arguments);
		return true;
	}

	print_line("wgodot: unknown command: " + command);
	print_cli_help();
	r_exit_code = 2;
	return true;
}

String get_current_project_root() {
	if (!ProjectSettings::get_singleton()->is_project_loaded()) {
		return String();
	}
	return ProjectSettings::get_singleton()->get_resource_path().replace_char('\\', '/').simplify_path();
}

String get_project_key(const String &p_project_root) {
	String normalized_root = p_project_root.replace_char('\\', '/').simplify_path();
#ifdef WINDOWS_ENABLED
	normalized_root = normalized_root.to_lower();
#endif
	return normalized_root.sha256_text();
}

String get_agents_root_directory() {
	ERR_FAIL_NULL_V(EditorPaths::get_singleton(), String());
	return EditorPaths::get_singleton()->get_data_dir().path_join("wgodot").path_join("agents");
}

String get_project_agents_directory(const String &p_project_key) {
	return get_agents_root_directory().path_join(p_project_key);
}

} // namespace WGodotCLI
