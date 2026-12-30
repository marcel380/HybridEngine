/**************************************************************************/
/*  hybrid_playtest_tools.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_playtest_tools.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/input/input.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/json.h"
#include "core/io/resource_saver.h"
#include "core/io/zip_io.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/os/time.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/control.h"
#include "scene/gui/label.h"
#include "scene/main/node.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/main/window.h"
#include "scene/resources/packed_scene.h"
#include "scene/resources/texture.h"
#include "servers/display/display_server.h"
#include "servers/rendering/rendering_server.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"
#endif

// ======================== HybridPlaytestSession (P041, P042, P046, P050) ========================

HybridPlaytestSession::HybridPlaytestSession() {
	if (!singleton) {
		singleton = this;
	}
}

HybridPlaytestSession::~HybridPlaytestSession() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

Error HybridPlaytestSession::save_play_here_transform(const Transform3D &p_transform, const String &p_scene_path) {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(play_here_file) : play_here_file;
	DirAccess::make_dir_recursive_absolute(abs.get_base_dir());

	Vector3 pos = p_transform.origin;
	Vector3 rot = p_transform.basis.get_euler();

	Dictionary doc;
	doc["valid"] = true;
	doc["scene_path"] = p_scene_path;
	doc["pos"] = Array({ double(pos.x), double(pos.y), double(pos.z) });
	doc["rot"] = Array({ double(rot.x), double(rot.y), double(rot.z) });
	doc["timestamp"] = Time::get_singleton() ? int64_t(Time::get_singleton()->get_unix_time_from_system()) : int64_t(0);

	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);
	f->store_string(JSON::stringify(doc, "\t"));
	f->flush();
	return OK;
}

bool HybridPlaytestSession::has_play_here_transform() const {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(play_here_file) : play_here_file;
	return FileAccess::exists(abs);
}

Dictionary HybridPlaytestSession::consume_play_here_transform() {
	Dictionary out;
	out["valid"] = false;
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(play_here_file) : play_here_file;
	if (!FileAccess::exists(abs)) {
		return out;
	}
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::READ);
	if (f.is_null()) {
		return out;
	}
	Variant parsed = JSON::parse_string(f->get_as_text());
	f.unref();
	DirAccess::remove_absolute(abs);

	if (parsed.get_type() != Variant::DICTIONARY) {
		return out;
	}
	Dictionary doc = parsed;
	Array pa = doc.get("pos", Array());
	Array ra = doc.get("rot", Array());
	Vector3 pos = (pa.size() == 3) ? Vector3(real_t(double(pa[0])), real_t(double(pa[1])), real_t(double(pa[2]))) : Vector3();
	Vector3 rot = (ra.size() == 3) ? Vector3(real_t(double(ra[0])), real_t(double(ra[1])), real_t(double(ra[2]))) : Vector3();

	out["valid"] = bool(doc.get("valid", false));
	out["scene_path"] = String(doc.get("scene_path", String()));
	out["position"] = pos;
	out["rotation"] = rot;
	out["transform"] = Transform3D(Basis::from_euler(rot), pos);
	return out;
}

bool HybridPlaytestSession::apply_play_here_to_player(Node *p_player) {
#ifndef _3D_DISABLED
	Node3D *n3 = Object::cast_to<Node3D>(p_player);
	if (!n3 || !has_play_here_transform()) {
		return false;
	}
	Dictionary data = consume_play_here_transform();
	if (!bool(data.get("valid", false))) {
		return false;
	}
	Transform3D xf = data["transform"];
	if (n3->is_inside_tree()) {
		n3->set_global_transform(xf);
	} else {
		n3->set_transform(xf);
	}
	emit_signal(SNAME("play_here_applied"), p_player, xf);
	return true;
#else
	(void)p_player;
	return false;
#endif
}

bool HybridPlaytestSession::record_live_override(Node *p_target, const StringName &p_property, const Variant &p_value) {
	ERR_FAIL_NULL_V(p_target, false);
	ERR_FAIL_COND_V(p_property == StringName(), false);

	p_target->set(p_property, p_value);

	String npath = p_target->is_inside_tree() ? String(p_target->get_path()) : String(p_target->get_name());
	String spath = p_target->get_scene_file_path();
	if (spath.is_empty() && p_target->get_owner()) {
		spath = p_target->get_owner()->get_scene_file_path();
	}

	String rpath;
	if (p_value.get_type() == Variant::OBJECT) {
		if (Resource *res = Object::cast_to<Resource>(p_value.get_validated_object())) {
			rpath = res->get_path();
		}
	}

	for (uint32_t i = 0; i < live_overrides.size(); i++) {
		if (live_overrides[i].node_path == npath && live_overrides[i].property == p_property) {
			live_overrides[i].value = p_value;
			live_overrides[i].scene_file_path = spath;
			live_overrides[i].resource_path = rpath;
			emit_signal(SNAME("live_override_recorded"), npath, p_property, p_value);
			return true;
		}
	}

	LiveOverride ov;
	ov.node_path = npath;
	ov.scene_file_path = spath;
	ov.resource_path = rpath;
	ov.property = p_property;
	ov.value = p_value;
	live_overrides.push_back(ov);
	emit_signal(SNAME("live_override_recorded"), npath, p_property, p_value);
	return true;
}

Array HybridPlaytestSession::get_live_overrides() const {
	Array out;
	for (uint32_t i = 0; i < live_overrides.size(); i++) {
		Dictionary d;
		d["node_path"] = live_overrides[i].node_path;
		d["scene_file_path"] = live_overrides[i].scene_file_path;
		d["resource_path"] = live_overrides[i].resource_path;
		d["property"] = String(live_overrides[i].property);
		d["value"] = live_overrides[i].value;
		out.push_back(d);
	}
	return out;
}

void HybridPlaytestSession::clear_live_overrides() {
	live_overrides.clear();
}

Dictionary HybridPlaytestSession::save_live_overrides_to_disk(Node *p_scene_root) {
	Dictionary out;
	PackedStringArray saved_files;
	int applied = 0;

	Node *root = p_scene_root;
	if (!root && SceneTree::get_singleton()) {
		root = SceneTree::get_singleton()->get_current_scene();
	}

	// Save any dirty external .tres resources referenced by overrides.
	for (uint32_t i = 0; i < live_overrides.size(); i++) {
		const LiveOverride &ov = live_overrides[i];
		if (!ov.resource_path.is_empty() && ov.value.get_type() == Variant::OBJECT) {
			Ref<Resource> res = ov.value;
			if (res.is_valid() && ResourceSaver::save(res, ov.resource_path) == OK) {
				if (!saved_files.has(ov.resource_path)) {
					saved_files.push_back(ov.resource_path);
				}
				applied++;
			}
		}
	}

	// Persist active scene root back to its .tscn file if it has a scene_file_path.
	if (root && !root->get_scene_file_path().is_empty()) {
		String spath = root->get_scene_file_path();
		Ref<PackedScene> packed;
		packed.instantiate();
		if (packed->pack(root) == OK) {
			if (ResourceSaver::save(packed, spath) == OK) {
				if (!saved_files.has(spath)) {
					saved_files.push_back(spath);
				}
				applied += int(live_overrides.size());
			}
		}
	}

	out["ok"] = !saved_files.is_empty();
	out["saved_files"] = saved_files;
	out["applied_count"] = applied;
	out["override_count"] = int(live_overrides.size());
	return out;
}

Dictionary HybridPlaytestSession::get_resolution_presets() {
	Dictionary presets;
	presets["1080p"] = Vector2i(1920, 1080);
	presets["720p"] = Vector2i(1280, 720);
	presets["steam_deck"] = Vector2i(1280, 800);
	presets["ultrawide"] = Vector2i(2560, 1080);
	return presets;
}

Dictionary HybridPlaytestSession::apply_resolution_preset(const String &p_preset_name, Window *p_window) {
	Dictionary presets = get_resolution_presets();
	String key = p_preset_name.strip_edges().to_lower();
	Dictionary out;
	out["ok"] = false;
	if (!presets.has(key)) {
		out["error"] = "Unknown resolution preset: " + p_preset_name;
		return out;
	}
	Vector2i sz = presets[key];
	active_resolution_preset = key;

	Window *win = p_window;
	if (!win && SceneTree::get_singleton()) {
		win = SceneTree::get_singleton()->get_root();
	}
	if (win) {
		win->set_content_scale_size(sz);
		if (DisplayServer::get_singleton() && DisplayServer::get_singleton()->get_name() != "headless") {
			win->set_size(sz);
		}
	}

	out["ok"] = true;
	out["preset"] = key;
	out["size"] = sz;
	out["aspect_ratio"] = double(sz.x) / double(MAX(1, sz.y));
	emit_signal(SNAME("resolution_preset_applied"), key, sz);
	return out;
}

Dictionary HybridPlaytestSession::apply_hardware_budget(int p_max_fps, float p_resolution_scale, double p_vram_warning_mb, Window *p_window) {
	Window *win = p_window;
	if (!win && SceneTree::get_singleton()) {
		win = SceneTree::get_singleton()->get_root();
	}

	if (!budget_sim_active) {
		saved_orig_max_fps = Engine::get_singleton() ? Engine::get_singleton()->get_max_fps() : 0;
		saved_orig_res_scale = win ? win->get_scaling_3d_scale() : 1.0f;
		if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridMemoryBudget")) {
			if (Object *mb = Engine::get_singleton()->get_singleton_object("HybridMemoryBudget")) {
				saved_orig_vram_warn_mb = double(mb->get(SNAME("vram_warning_mb")));
			}
		}
		budget_sim_active = true;
	}

	simulated_max_fps = CLAMP(p_max_fps, 0, 240);
	simulated_res_scale = CLAMP(p_resolution_scale, 0.25f, 1.0f);
	simulated_vram_warn_mb = CLAMP(p_vram_warning_mb, 1024.0, 16384.0);

	if (Engine::get_singleton()) {
		Engine::get_singleton()->set_max_fps(simulated_max_fps);
	}
	if (win) {
		win->set_scaling_3d_scale(simulated_res_scale);
	}
	if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridMemoryBudget")) {
		if (Object *mb = Engine::get_singleton()->get_singleton_object("HybridMemoryBudget")) {
			mb->set(SNAME("vram_warning_mb"), simulated_vram_warn_mb);
		}
	}

	Dictionary st = get_hardware_budget_state();
	emit_signal(SNAME("hardware_budget_changed"), st);
	return st;
}

void HybridPlaytestSession::reset_hardware_budget(Window *p_window) {
	if (!budget_sim_active) {
		return;
	}
	Window *win = p_window;
	if (!win && SceneTree::get_singleton()) {
		win = SceneTree::get_singleton()->get_root();
	}
	if (Engine::get_singleton()) {
		Engine::get_singleton()->set_max_fps(saved_orig_max_fps);
	}
	if (win) {
		win->set_scaling_3d_scale(saved_orig_res_scale);
	}
	if (Engine::get_singleton() && Engine::get_singleton()->has_singleton("HybridMemoryBudget")) {
		if (Object *mb = Engine::get_singleton()->get_singleton_object("HybridMemoryBudget")) {
			mb->set(SNAME("vram_warning_mb"), saved_orig_vram_warn_mb);
		}
	}
	budget_sim_active = false;
	simulated_max_fps = saved_orig_max_fps;
	simulated_res_scale = saved_orig_res_scale;
	simulated_vram_warn_mb = saved_orig_vram_warn_mb;
}

Dictionary HybridPlaytestSession::get_hardware_budget_state() const {
	Dictionary d;
	d["active"] = budget_sim_active;
	d["max_fps"] = simulated_max_fps;
	d["resolution_scale"] = simulated_res_scale;
	d["vram_warning_mb"] = simulated_vram_warn_mb;
	return d;
}

void HybridPlaytestSession::_bind_methods() {
	ClassDB::bind_method(D_METHOD("save_play_here_transform", "transform", "scene_path"), &HybridPlaytestSession::save_play_here_transform, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("has_play_here_transform"), &HybridPlaytestSession::has_play_here_transform);
	ClassDB::bind_method(D_METHOD("consume_play_here_transform"), &HybridPlaytestSession::consume_play_here_transform);
	ClassDB::bind_method(D_METHOD("apply_play_here_to_player", "player"), &HybridPlaytestSession::apply_play_here_to_player);

	ClassDB::bind_method(D_METHOD("record_live_override", "target", "property", "value"), &HybridPlaytestSession::record_live_override);
	ClassDB::bind_method(D_METHOD("get_live_overrides"), &HybridPlaytestSession::get_live_overrides);
	ClassDB::bind_method(D_METHOD("clear_live_overrides"), &HybridPlaytestSession::clear_live_overrides);
	ClassDB::bind_method(D_METHOD("save_live_overrides_to_disk", "scene_root"), &HybridPlaytestSession::save_live_overrides_to_disk, DEFVAL(Variant()));

	ClassDB::bind_static_method("HybridPlaytestSession", D_METHOD("get_resolution_presets"), &HybridPlaytestSession::get_resolution_presets);
	ClassDB::bind_method(D_METHOD("apply_resolution_preset", "preset_name", "window"), &HybridPlaytestSession::apply_resolution_preset, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("get_active_resolution_preset"), &HybridPlaytestSession::get_active_resolution_preset);

	ClassDB::bind_method(D_METHOD("apply_hardware_budget", "max_fps", "resolution_scale", "vram_warning_mb", "window"), &HybridPlaytestSession::apply_hardware_budget, DEFVAL(1.0f), DEFVAL(4096.0), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("reset_hardware_budget", "window"), &HybridPlaytestSession::reset_hardware_budget, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("get_hardware_budget_state"), &HybridPlaytestSession::get_hardware_budget_state);

	ADD_SIGNAL(MethodInfo("play_here_applied", PropertyInfo(Variant::OBJECT, "player"), PropertyInfo(Variant::TRANSFORM3D, "transform")));
	ADD_SIGNAL(MethodInfo("live_override_recorded", PropertyInfo(Variant::STRING, "node_path"), PropertyInfo(Variant::STRING_NAME, "property"), PropertyInfo(Variant::NIL, "value")));
	ADD_SIGNAL(MethodInfo("resolution_preset_applied", PropertyInfo(Variant::STRING, "preset"), PropertyInfo(Variant::VECTOR2I, "size")));
	ADD_SIGNAL(MethodInfo("hardware_budget_changed", PropertyInfo(Variant::DICTIONARY, "state")));
}

// ======================== HybridBugReporter (P045) ========================

void HybridBugReporter::push_log_line(const String &p_line) {
	if (recent_logs.size() >= MAX_LOG_LINES) {
		recent_logs.remove_at(0);
	}
	recent_logs.push_back(p_line);
}

PackedStringArray HybridBugReporter::get_recent_logs() {
	PackedStringArray out;
	for (int i = 0; i < recent_logs.size(); i++) {
		out.push_back(recent_logs[i]);
	}
	return out;
}

void HybridBugReporter::clear_logs() {
	recent_logs.clear();
}

static bool _zip_add_bytes(zipFile p_zf, const String &p_entry_name, const uint8_t *p_data, uint32_t p_size) {
	zip_fileinfo zi = {};
	CharString name_utf8 = p_entry_name.utf8();
	if (zipOpenNewFileInZip(p_zf, name_utf8.get_data(), &zi, nullptr, 0, nullptr, 0, nullptr, Z_DEFLATED, Z_DEFAULT_COMPRESSION) != ZIP_OK) {
		return false;
	}
	bool ok = true;
	if (p_size > 0 && zipWriteInFileInZip(p_zf, p_data, p_size) < 0) {
		ok = false;
	}
	if (zipCloseFileInZip(p_zf) != ZIP_OK) {
		ok = false;
	}
	return ok;
}

Dictionary HybridBugReporter::create_bug_report(const String &p_summary, Node *p_player, Viewport *p_viewport, const Dictionary &p_extra_state, const String &p_output_dir) {
	Dictionary out;
	out["ok"] = false;

	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_output_dir) : p_output_dir;
	DirAccess::make_dir_recursive_absolute(abs_dir);
	int64_t ts = Time::get_singleton() ? int64_t(Time::get_singleton()->get_unix_time_from_system()) : int64_t(0);
	String zip_path = abs_dir.path_join(vformat("bug_report_%d.zip", ts));

	// 1. Capture screenshot PNG bytes (real viewport image when available, fallback diagnostic PNG in headless mode).
	Ref<Image> img;
	bool is_headless = DisplayServer::get_singleton() && DisplayServer::get_singleton()->get_name() == "headless";
	if (p_viewport && !is_headless) {
		Ref<ViewportTexture> vtex = p_viewport->get_texture();
		if (vtex.is_valid()) {
			img = vtex->get_image();
		}
	}
	if (img.is_null() || img->is_empty()) {
		img = Image::create_empty(16, 16, false, Image::FORMAT_RGBA8);
		img->fill(Color(0.12f, 0.16f, 0.22f, 1.0f));
	}
	Vector<uint8_t> png_bytes = img->save_png_to_buffer();

	// 2. Build JSON report with player transform, FPS/VRAM/RAM metrics, and state dump.
	Dictionary report;
	report["engine_version"] = "4.0.0";
	report["timestamp"] = ts;
	report["summary"] = p_summary;
	report["fps"] = Engine::get_singleton() ? Engine::get_singleton()->get_frames_per_second() : 0.0;

	if (RenderingServer *rs = RenderingServer::get_singleton()) {
		report["gpu"] = rs->get_video_adapter_name();
		report["vram_used_mb"] = double(rs->get_rendering_info(RSE::RENDERING_INFO_VIDEO_MEM_USED)) / (1024.0 * 1024.0);
		report["draw_calls"] = int64_t(rs->get_rendering_info(RSE::RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME));
	}
	if (OS::get_singleton()) {
		Dictionary mem = OS::get_singleton()->get_memory_info();
		report["ram_free_mb"] = double(int64_t(mem.get("free", int64_t(0)))) / (1024.0 * 1024.0);
		report["os"] = OS::get_singleton()->get_name();
	}

#ifndef _3D_DISABLED
	if (Node3D *p3 = Object::cast_to<Node3D>(p_player)) {
		Transform3D xf = p3->is_inside_tree() ? p3->get_global_transform() : p3->get_transform();
		Dictionary pd;
		pd["position"] = xf.origin;
		pd["rotation_deg"] = xf.basis.get_euler() * (180.0f / float(Math::PI));
		report["player"] = pd;
	}
#else
	(void)p_player;
#endif
	report["state"] = p_extra_state;
	report["log_count"] = recent_logs.size();

	CharString json_utf8 = JSON::stringify(report, "\t").utf8();

	// 3. Build logs.txt (last 200 log entries).
	String logs_joined;
	for (int i = 0; i < recent_logs.size(); i++) {
		logs_joined += recent_logs[i] + "\n";
	}
	CharString logs_utf8 = logs_joined.utf8();

	// 4. Write ZIP archive via built-in minizip + Godot zip_io.
	Ref<FileAccess> fa;
	zlib_filefunc_def io = zipio_create_io(&fa);
	zipFile zf = zipOpen2(zip_path.utf8().get_data(), APPEND_STATUS_CREATE, nullptr, &io);
	ERR_FAIL_NULL_V(zf, out);

	bool ok_png = _zip_add_bytes(zf, "screenshot.png", png_bytes.ptr(), uint32_t(png_bytes.size()));
	bool ok_json = _zip_add_bytes(zf, "report.json", reinterpret_cast<const uint8_t *>(json_utf8.get_data()), uint32_t(json_utf8.length()));
	bool ok_logs = _zip_add_bytes(zf, "logs.txt", reinterpret_cast<const uint8_t *>(logs_utf8.get_data()), uint32_t(logs_utf8.length()));
	int close_res = zipClose(zf, nullptr);

	int64_t fsize = 0;
	if (Ref<FileAccess> rf = FileAccess::open(zip_path, FileAccess::READ); rf.is_valid()) {
		fsize = int64_t(rf->get_length());
	}

	out["ok"] = (ok_png && ok_json && ok_logs && close_res == ZIP_OK && fsize > 0);
	out["zip_path"] = zip_path;
	out["size_bytes"] = fsize;
	out["files"] = PackedStringArray({ "screenshot.png", "report.json", "logs.txt" });
	return out;
}

void HybridBugReporter::_bind_methods() {
	ClassDB::bind_static_method("HybridBugReporter", D_METHOD("push_log_line", "line"), &HybridBugReporter::push_log_line);
	ClassDB::bind_static_method("HybridBugReporter", D_METHOD("get_recent_logs"), &HybridBugReporter::get_recent_logs);
	ClassDB::bind_static_method("HybridBugReporter", D_METHOD("clear_logs"), &HybridBugReporter::clear_logs);
	ClassDB::bind_static_method("HybridBugReporter", D_METHOD("create_bug_report", "summary", "player", "viewport", "extra_state", "output_dir"), &HybridBugReporter::create_bug_report, DEFVAL(String()), DEFVAL(Variant()), DEFVAL(Variant()), DEFVAL(Dictionary()), DEFVAL("user://bug_reports"));
}

// ======================== HybridChunkDebugOverlay (P047) ========================

HybridChunkDebugOverlay::HybridChunkDebugOverlay() {
	set_layer(105);
}

void HybridChunkDebugOverlay::set_world_streamer(Node *p_streamer) {
	streamer_id = p_streamer ? p_streamer->get_instance_id() : ObjectID();
	refresh();
}

Node *HybridChunkDebugOverlay::get_world_streamer() const {
	return Object::cast_to<Node>(ObjectDB::get_instance(streamer_id));
}

void HybridChunkDebugOverlay::set_overlay_enabled(bool p_enabled) {
	overlay_enabled = p_enabled;
	if (bg_panel) {
		bg_panel->set_visible(overlay_enabled);
	}
	if (overlay_enabled) {
		refresh();
	}
}

void HybridChunkDebugOverlay::toggle() {
	set_overlay_enabled(!overlay_enabled);
}

void HybridChunkDebugOverlay::set_grid_radius(int p_radius) {
	grid_radius = CLAMP(p_radius, 1, 12);
	refresh();
}

void HybridChunkDebugOverlay::set_chunk_state_override(const Vector3i &p_coord, int p_state) {
	manual_states[Vector2i(p_coord.x, p_coord.z)] = CLAMP(p_state, int(STATE_UNLOADED), int(STATE_HIBERNATED));
	if (overlay_enabled) {
		_rebuild_grid();
	}
}

void HybridChunkDebugOverlay::clear_chunk_state_overrides() {
	manual_states.clear();
	if (overlay_enabled) {
		_rebuild_grid();
	}
}

Dictionary HybridChunkDebugOverlay::get_chunk_summary() const {
	int loaded = 0;
	int prefetch = 0;
	int unloading = 0;
	int hibernated = 0;

	if (Node *st = get_world_streamer()) {
		if (st->has_method(SNAME("get_loaded_chunks"))) {
			TypedArray<Vector3i> lc = st->call(SNAME("get_loaded_chunks"));
			loaded += lc.size();
		}
		if (st->has_method(SNAME("get_loading_chunks"))) {
			TypedArray<Vector3i> pc = st->call(SNAME("get_loading_chunks"));
			prefetch += pc.size();
		}
		if (st->has_method(SNAME("get_hibernated_body_count"))) {
			hibernated += int(st->call(SNAME("get_hibernated_body_count")));
		}
	}
	for (const KeyValue<Vector2i, int> &kv : manual_states) {
		if (kv.value == STATE_LOADED) {
			loaded++;
		} else if (kv.value == STATE_PREFETCH) {
			prefetch++;
		} else if (kv.value == STATE_UNLOADING) {
			unloading++;
		} else if (kv.value == STATE_HIBERNATED) {
			hibernated++;
		}
	}

	Dictionary d;
	d["loaded"] = loaded;
	d["prefetch"] = prefetch;
	d["unloading"] = unloading;
	d["hibernated"] = hibernated;
	d["enabled"] = overlay_enabled;
	return d;
}

void HybridChunkDebugOverlay::_ensure_ui() {
	if (bg_panel || !is_inside_tree()) {
		return;
	}
	int span = (grid_radius * 2 + 1) * (cell_px + 2) + 20;
	bg_panel = memnew(ColorRect);
	bg_panel->set_name("_ChunkOverlayPanel");
	bg_panel->set_position(Vector2(12, 196));
	bg_panel->set_size(Vector2(float(MAX(220, span)), float(span + 28)));
	bg_panel->set_color(Color(0.04f, 0.05f, 0.08f, 0.80f));
	bg_panel->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	bg_panel->set_visible(overlay_enabled);
	add_child(bg_panel);

	header_label = memnew(Label);
	header_label->set_position(Vector2(8, 4));
	header_label->set_text("Chunks: L=0 P=0 U=0 H=0");
	header_label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	bg_panel->add_child(header_label);

	grid_container = memnew(Control);
	grid_container->set_position(Vector2(10, 28));
	grid_container->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	bg_panel->add_child(grid_container);
}

void HybridChunkDebugOverlay::_rebuild_grid() {
	if (!grid_container || !header_label) {
		return;
	}
	while (grid_container->get_child_count() > 0) {
		Node *ch = grid_container->get_child(0);
		grid_container->remove_child(ch);
		memdelete(ch);
	}

	HashMap<Vector2i, int> cells(manual_states);
	if (Node *st = get_world_streamer()) {
		if (st->has_method(SNAME("get_loaded_chunks"))) {
			TypedArray<Vector3i> lc = st->call(SNAME("get_loaded_chunks"));
			for (int i = 0; i < lc.size(); i++) {
				Vector3i c = lc[i];
				cells[Vector2i(c.x, c.z)] = STATE_LOADED;
			}
		}
		if (st->has_method(SNAME("get_loading_chunks"))) {
			TypedArray<Vector3i> pc = st->call(SNAME("get_loading_chunks"));
			for (int i = 0; i < pc.size(); i++) {
				Vector3i c = pc[i];
				cells[Vector2i(c.x, c.z)] = STATE_PREFETCH;
			}
		}
	}

	int stride = cell_px + 2;
	for (int gz = -grid_radius; gz <= grid_radius; gz++) {
		for (int gx = -grid_radius; gx <= grid_radius; gx++) {
			int st = STATE_UNLOADED;
			if (const int *found = cells.getptr(Vector2i(gx, gz))) {
				st = *found;
			}
			Color col(0.18f, 0.20f, 0.24f, 0.65f);
			if (st == STATE_LOADED) {
				col = Color(0.18f, 0.78f, 0.34f, 0.90f); // Green: Loaded
			} else if (st == STATE_PREFETCH) {
				col = Color(0.95f, 0.72f, 0.16f, 0.90f); // Amber: Prefetch/Loading
			} else if (st == STATE_UNLOADING) {
				col = Color(0.88f, 0.24f, 0.24f, 0.90f); // Red: Unloading
			} else if (st == STATE_HIBERNATED) {
				col = Color(0.22f, 0.68f, 0.94f, 0.90f); // Cyan: Hibernated
			}
			ColorRect *cell = memnew(ColorRect);
			cell->set_position(Vector2(float((gx + grid_radius) * stride), float((gz + grid_radius) * stride)));
			cell->set_size(Vector2(float(cell_px), float(cell_px)));
			cell->set_color(col);
			cell->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
			grid_container->add_child(cell);
		}
	}

	Dictionary sum = get_chunk_summary();
	header_label->set_text(vformat("Chunks: L=%d P=%d U=%d H=%d",
			int(sum["loaded"]), int(sum["prefetch"]), int(sum["unloading"]), int(sum["hibernated"])));
}

void HybridChunkDebugOverlay::refresh() {
	if (is_inside_tree()) {
		_ensure_ui();
		if (overlay_enabled) {
			_rebuild_grid();
		}
	}
}

void HybridChunkDebugOverlay::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_ui();
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (!overlay_enabled) {
				return;
			}
			refresh_accum += get_process_delta_time();
			if (refresh_accum >= 0.25) {
				refresh_accum = 0.0;
				_rebuild_grid();
			}
		} break;
	}
}

void HybridChunkDebugOverlay::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_world_streamer", "streamer"), &HybridChunkDebugOverlay::set_world_streamer);
	ClassDB::bind_method(D_METHOD("get_world_streamer"), &HybridChunkDebugOverlay::get_world_streamer);
	ClassDB::bind_method(D_METHOD("set_overlay_enabled", "enabled"), &HybridChunkDebugOverlay::set_overlay_enabled);
	ClassDB::bind_method(D_METHOD("is_overlay_enabled"), &HybridChunkDebugOverlay::is_overlay_enabled);
	ClassDB::bind_method(D_METHOD("toggle"), &HybridChunkDebugOverlay::toggle);
	ClassDB::bind_method(D_METHOD("set_grid_radius", "radius"), &HybridChunkDebugOverlay::set_grid_radius);
	ClassDB::bind_method(D_METHOD("get_grid_radius"), &HybridChunkDebugOverlay::get_grid_radius);
	ClassDB::bind_method(D_METHOD("set_chunk_state_override", "coord", "state"), &HybridChunkDebugOverlay::set_chunk_state_override);
	ClassDB::bind_method(D_METHOD("clear_chunk_state_overrides"), &HybridChunkDebugOverlay::clear_chunk_state_overrides);
	ClassDB::bind_method(D_METHOD("get_chunk_summary"), &HybridChunkDebugOverlay::get_chunk_summary);
	ClassDB::bind_method(D_METHOD("refresh"), &HybridChunkDebugOverlay::refresh);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "overlay_enabled"), "set_overlay_enabled", "is_overlay_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "grid_radius", PROPERTY_HINT_RANGE, "1,12,1"), "set_grid_radius", "get_grid_radius");

	BIND_ENUM_CONSTANT(STATE_UNLOADED);
	BIND_ENUM_CONSTANT(STATE_PREFETCH);
	BIND_ENUM_CONSTANT(STATE_LOADED);
	BIND_ENUM_CONSTANT(STATE_UNLOADING);
	BIND_ENUM_CONSTANT(STATE_HIBERNATED);
}

// ======================== HybridInputMacro (P048) ========================

void HybridInputMacro::start_recording() {
	entries.clear();
	playing = false;
	recording = true;
	record_start_usec = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;
}

void HybridInputMacro::stop_recording() {
	recording = false;
}

bool HybridInputMacro::record_event(const Ref<InputEvent> &p_event, double p_time_offset_sec) {
	if (!recording || p_event.is_null()) {
		return false;
	}
	MacroEntry e;
	if (p_time_offset_sec >= 0.0) {
		e.time_sec = p_time_offset_sec;
	} else {
		uint64_t now = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : record_start_usec;
		e.time_sec = double((now >= record_start_usec) ? (now - record_start_usec) : 0) / 1000000.0;
	}

	if (const InputEventKey *ek = Object::cast_to<InputEventKey>(p_event.ptr())) {
		e.type = "key";
		e.physical_keycode = int(ek->get_physical_keycode());
		e.keycode = int(ek->get_keycode());
		e.pressed = ek->is_pressed();
		e.echo = ek->is_echo();
	} else if (const InputEventMouseButton *mb = Object::cast_to<InputEventMouseButton>(p_event.ptr())) {
		e.type = "mouse_button";
		e.button_index = int(mb->get_button_index());
		e.pressed = mb->is_pressed();
		e.position = mb->get_position();
	} else if (const InputEventMouseMotion *mm = Object::cast_to<InputEventMouseMotion>(p_event.ptr())) {
		e.type = "mouse_motion";
		e.position = mm->get_position();
		e.relative = mm->get_relative();
	} else if (const InputEventAction *act = Object::cast_to<InputEventAction>(p_event.ptr())) {
		e.type = "action";
		e.action_name = String(act->get_action());
		e.pressed = act->is_pressed();
		e.strength = act->get_strength();
	} else {
		return false;
	}

	entries.push_back(e);
	return true;
}

void HybridInputMacro::clear() {
	entries.clear();
	recording = false;
	playing = false;
	playback_cursor_sec = 0.0;
	playback_index = 0;
}

double HybridInputMacro::get_duration_sec() const {
	return entries.is_empty() ? 0.0 : entries[entries.size() - 1].time_sec;
}

Error HybridInputMacro::save_to_json(const String &p_path) const {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	DirAccess::make_dir_recursive_absolute(abs.get_base_dir());

	Array arr;
	for (uint32_t i = 0; i < entries.size(); i++) {
		const MacroEntry &e = entries[i];
		Dictionary d;
		d["t"] = e.time_sec;
		d["type"] = e.type;
		d["physical_keycode"] = e.physical_keycode;
		d["keycode"] = e.keycode;
		d["button_index"] = e.button_index;
		d["pressed"] = e.pressed;
		d["echo"] = e.echo;
		d["pos"] = Array({ double(e.position.x), double(e.position.y) });
		d["rel"] = Array({ double(e.relative.x), double(e.relative.y) });
		d["action"] = e.action_name;
		d["strength"] = e.strength;
		arr.push_back(d);
	}
	Dictionary doc;
	doc["format"] = "hybrid_input_macro_v1";
	doc["events"] = arr;

	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);
	f->store_string(JSON::stringify(doc, "\t"));
	f->flush();
	return OK;
}

Error HybridInputMacro::load_from_json(const String &p_path) {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::READ);
	ERR_FAIL_COND_V(f.is_null(), ERR_FILE_NOT_FOUND);

	Variant parsed = JSON::parse_string(f->get_as_text());
	if (parsed.get_type() != Variant::DICTIONARY) {
		return ERR_PARSE_ERROR;
	}
	Dictionary doc = parsed;
	Array arr = doc.get("events", Array());
	entries.clear();
	for (int i = 0; i < arr.size(); i++) {
		if (arr[i].get_type() != Variant::DICTIONARY) {
			continue;
		}
		Dictionary d = arr[i];
		MacroEntry e;
		e.time_sec = double(d.get("t", 0.0));
		e.type = String(d.get("type", ""));
		e.physical_keycode = int(d.get("physical_keycode", 0));
		e.keycode = int(d.get("keycode", 0));
		e.button_index = int(d.get("button_index", 0));
		e.pressed = bool(d.get("pressed", false));
		e.echo = bool(d.get("echo", false));
		Array pa = d.get("pos", Array());
		if (pa.size() == 2) {
			e.position = Vector2(float(double(pa[0])), float(double(pa[1])));
		}
		Array ra = d.get("rel", Array());
		if (ra.size() == 2) {
			e.relative = Vector2(float(double(ra[0])), float(double(ra[1])));
		}
		e.action_name = String(d.get("action", ""));
		e.strength = float(double(d.get("strength", 1.0)));
		entries.push_back(e);
	}
	return OK;
}

Ref<InputEvent> HybridInputMacro::_entry_to_event(const MacroEntry &p_e) {
	if (p_e.type == "key") {
		Ref<InputEventKey> ev;
		ev.instantiate();
		ev->set_physical_keycode(Key(p_e.physical_keycode));
		ev->set_keycode(Key(p_e.keycode));
		ev->set_pressed(p_e.pressed);
		ev->set_echo(p_e.echo);
		return ev;
	}
	if (p_e.type == "mouse_button") {
		Ref<InputEventMouseButton> ev;
		ev.instantiate();
		ev->set_button_index(MouseButton(p_e.button_index));
		ev->set_pressed(p_e.pressed);
		ev->set_position(p_e.position);
		return ev;
	}
	if (p_e.type == "mouse_motion") {
		Ref<InputEventMouseMotion> ev;
		ev.instantiate();
		ev->set_position(p_e.position);
		ev->set_relative(p_e.relative);
		return ev;
	}
	if (p_e.type == "action") {
		Ref<InputEventAction> ev;
		ev.instantiate();
		ev->set_action(StringName(p_e.action_name));
		ev->set_pressed(p_e.pressed);
		ev->set_strength(p_e.strength);
		return ev;
	}
	return Ref<InputEvent>();
}

void HybridInputMacro::start_playback() {
	recording = false;
	playback_cursor_sec = 0.0;
	playback_index = 0;
	playing = !entries.is_empty();
}

void HybridInputMacro::stop_playback() {
	playing = false;
}

TypedArray<InputEvent> HybridInputMacro::step_playback(double p_delta_sec, bool p_dispatch_to_input) {
	TypedArray<InputEvent> fired;
	if (!playing) {
		return fired;
	}
	playback_cursor_sec += MAX(0.0, p_delta_sec);
	while (playback_index < entries.size() && entries[playback_index].time_sec <= playback_cursor_sec) {
		Ref<InputEvent> ev = _entry_to_event(entries[playback_index]);
		playback_index++;
		if (ev.is_valid()) {
			if (p_dispatch_to_input && Input::get_singleton()) {
				Input::get_singleton()->parse_input_event(ev);
			}
			fired.push_back(ev);
			emit_signal(SNAME("event_replayed"), ev);
		}
	}
	if (playback_index >= entries.size()) {
		playing = false;
		emit_signal(SNAME("playback_finished"));
	}
	return fired;
}

void HybridInputMacro::_bind_methods() {
	ClassDB::bind_method(D_METHOD("start_recording"), &HybridInputMacro::start_recording);
	ClassDB::bind_method(D_METHOD("stop_recording"), &HybridInputMacro::stop_recording);
	ClassDB::bind_method(D_METHOD("is_recording"), &HybridInputMacro::is_recording);
	ClassDB::bind_method(D_METHOD("record_event", "event", "time_offset_sec"), &HybridInputMacro::record_event, DEFVAL(-1.0));
	ClassDB::bind_method(D_METHOD("clear"), &HybridInputMacro::clear);
	ClassDB::bind_method(D_METHOD("get_event_count"), &HybridInputMacro::get_event_count);
	ClassDB::bind_method(D_METHOD("get_duration_sec"), &HybridInputMacro::get_duration_sec);
	ClassDB::bind_method(D_METHOD("save_to_json", "path"), &HybridInputMacro::save_to_json);
	ClassDB::bind_method(D_METHOD("load_from_json", "path"), &HybridInputMacro::load_from_json);
	ClassDB::bind_method(D_METHOD("start_playback"), &HybridInputMacro::start_playback);
	ClassDB::bind_method(D_METHOD("stop_playback"), &HybridInputMacro::stop_playback);
	ClassDB::bind_method(D_METHOD("is_playing"), &HybridInputMacro::is_playing);
	ClassDB::bind_method(D_METHOD("step_playback", "delta_sec", "dispatch_to_input"), &HybridInputMacro::step_playback, DEFVAL(true));

	ADD_SIGNAL(MethodInfo("event_replayed", PropertyInfo(Variant::OBJECT, "event", PROPERTY_HINT_RESOURCE_TYPE, "InputEvent")));
	ADD_SIGNAL(MethodInfo("playback_finished"));
}
