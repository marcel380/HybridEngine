/**************************************************************************/
/*  hybrid_dev_diagnostics.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_dev_diagnostics.h"

#include "hybrid_profile_macros.h"

#include "core/config/project_settings.h"
#include "core/extension/gdextension_manager.h"
#include "core/io/file_access.h"
#include "core/io/resource_loader.h"
#include "core/object/class_db.h"
#include "core/os/memory.h"
#include "core/os/os.h"
#include "core/templates/hash_set.h"
#include "main/performance.h"
#include "scene/main/node.h"
#include "servers/rendering/rendering_server.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"
#endif

// ======================== HybridNativeReloadWatcher (T085) ========================

HybridNativeReloadWatcher::HybridNativeReloadWatcher() {
	if (!singleton) {
		singleton = this;
	}
}

HybridNativeReloadWatcher::~HybridNativeReloadWatcher() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

uint64_t HybridNativeReloadWatcher::_get_file_size(const String &p_abs_path) {
	Ref<FileAccess> f = FileAccess::open(p_abs_path, FileAccess::READ);
	return f.is_valid() ? f->get_length() : 0;
}

bool HybridNativeReloadWatcher::watch_path(const String &p_path) {
	ERR_FAIL_COND_V(p_path.is_empty(), false);
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	if (!FileAccess::exists(abs)) {
		return false;
	}
	WatchedEntry e;
	e.path = p_path;
	e.last_mtime = FileAccess::get_modified_time(abs);
	e.last_size = _get_file_size(abs);
	watched[p_path] = e;
	return true;
}

void HybridNativeReloadWatcher::unwatch_path(const String &p_path) {
	watched.erase(p_path);
}

void HybridNativeReloadWatcher::clear_watched() {
	watched.clear();
}

PackedStringArray HybridNativeReloadWatcher::get_watched_paths() const {
	PackedStringArray out;
	for (const KeyValue<String, WatchedEntry> &kv : watched) {
		out.push_back(kv.key);
	}
	return out;
}

PackedStringArray HybridNativeReloadWatcher::poll_changes() {
	PackedStringArray changed;
	for (KeyValue<String, WatchedEntry> &kv : watched) {
		String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(kv.key) : kv.key;
		if (!FileAccess::exists(abs)) {
			continue;
		}
		uint64_t mtime = FileAccess::get_modified_time(abs);
		uint64_t fsize = _get_file_size(abs);
		if (mtime != kv.value.last_mtime || fsize != kv.value.last_size) {
			kv.value.last_mtime = mtime;
			kv.value.last_size = fsize;
			changed.push_back(kv.key);
		}
	}
	return changed;
}

Dictionary HybridNativeReloadWatcher::capture_scene_state(Node *p_root) const {
	Dictionary state;
	if (!p_root) {
		return state;
	}
	Vector<Node *> stack;
	stack.push_back(p_root);
	while (!stack.is_empty()) {
		Node *n = stack[stack.size() - 1];
		stack.resize(stack.size() - 1);

		String rel_path = (n == p_root) ? String(".") : String(p_root->get_path_to(n));
		Dictionary entry;
#ifndef _3D_DISABLED
		if (Node3D *n3 = Object::cast_to<Node3D>(n)) {
			entry["transform"] = n3->get_transform();
			entry["visible"] = n3->is_visible();
		}
#endif
		// Preserve serializable script/exported properties (primitives, vectors, colors, strings).
		List<PropertyInfo> props;
		n->get_property_list(&props);
		Dictionary custom;
		for (const PropertyInfo &pi : props) {
			if ((pi.usage & PROPERTY_USAGE_SCRIPT_VARIABLE) && (pi.usage & PROPERTY_USAGE_STORAGE)) {
				Variant v = n->get(pi.name);
				if (v.get_type() != Variant::OBJECT && v.get_type() != Variant::CALLABLE && v.get_type() != Variant::SIGNAL) {
					custom[pi.name] = v;
				}
			}
		}
		if (!custom.is_empty()) {
			entry["script_props"] = custom;
		}
		if (!entry.is_empty()) {
			state[rel_path] = entry;
		}

		for (int i = 0; i < n->get_child_count(); i++) {
			stack.push_back(n->get_child(i));
		}
	}
	return state;
}

int HybridNativeReloadWatcher::restore_scene_state(Node *p_root, const Dictionary &p_state) const {
	if (!p_root || p_state.is_empty()) {
		return 0;
	}
	int restored = 0;
	Array keys = p_state.keys();
	for (int i = 0; i < keys.size(); i++) {
		String rel_path = String(keys[i]);
		Node *target = (rel_path == ".") ? p_root : p_root->get_node_or_null(NodePath(rel_path));
		if (!target) {
			continue;
		}
		Dictionary entry = p_state[keys[i]];
#ifndef _3D_DISABLED
		if (Node3D *n3 = Object::cast_to<Node3D>(target)) {
			if (entry.has("transform")) {
				n3->set_transform(Transform3D(entry["transform"]));
			}
			if (entry.has("visible")) {
				n3->set_visible(bool(entry["visible"]));
			}
		}
#endif
		if (entry.has("script_props")) {
			Dictionary custom = entry["script_props"];
			Array pkeys = custom.keys();
			for (int j = 0; j < pkeys.size(); j++) {
				target->set(StringName(String(pkeys[j])), custom[pkeys[j]]);
			}
		}
		restored++;
	}
	return restored;
}

Dictionary HybridNativeReloadWatcher::reload_if_changed(Node *p_scene_root) {
	HYBRID_ZONE_SCOPED("HybridNativeReloadWatcher::reload_if_changed");
	Dictionary out;
	PackedStringArray changed = poll_changes();
	out["changed"] = changed;
	out["reloaded_count"] = 0;
	out["restored_nodes"] = 0;
	if (changed.is_empty()) {
		return out;
	}

	Dictionary saved_state = capture_scene_state(p_scene_root);
	int reloaded = 0;

	for (int i = 0; i < changed.size(); i++) {
		const String &p = changed[i];
		String ext = p.get_extension().to_lower();
		if (ext == "gdextension") {
			if (GDExtensionManager *mgr = GDExtensionManager::get_singleton()) {
				if (mgr->is_extension_loaded(p)) {
					if (mgr->reload_extension(p) == GDExtensionManager::LOAD_STATUS_OK) {
						reloaded++;
					}
				}
			}
		} else if (ext == "dll" || ext == "so" || ext == "dylib") {
			if (GDExtensionManager *mgr = GDExtensionManager::get_singleton()) {
				mgr->reload_extensions();
				reloaded++;
			}
		} else if (ext == "gd" || ext == "tres" || ext == "gdshader") {
			Error err = OK;
			Ref<Resource> res = ResourceLoader::load(p, "", ResourceFormatLoader::CACHE_MODE_REPLACE, &err);
			if (err == OK && res.is_valid()) {
				reloaded++;
			}
		}
	}

	int restored = restore_scene_state(p_scene_root, saved_state);
	reload_count += reloaded;
	out["reloaded_count"] = reloaded;
	out["restored_nodes"] = restored;
	emit_signal(SNAME("reload_triggered"), changed, restored);
	return out;
}

void HybridNativeReloadWatcher::_bind_methods() {
	ClassDB::bind_method(D_METHOD("watch_path", "path"), &HybridNativeReloadWatcher::watch_path);
	ClassDB::bind_method(D_METHOD("unwatch_path", "path"), &HybridNativeReloadWatcher::unwatch_path);
	ClassDB::bind_method(D_METHOD("clear_watched"), &HybridNativeReloadWatcher::clear_watched);
	ClassDB::bind_method(D_METHOD("get_watched_paths"), &HybridNativeReloadWatcher::get_watched_paths);
	ClassDB::bind_method(D_METHOD("poll_changes"), &HybridNativeReloadWatcher::poll_changes);
	ClassDB::bind_method(D_METHOD("capture_scene_state", "root"), &HybridNativeReloadWatcher::capture_scene_state);
	ClassDB::bind_method(D_METHOD("restore_scene_state", "root", "state"), &HybridNativeReloadWatcher::restore_scene_state);
	ClassDB::bind_method(D_METHOD("reload_if_changed", "scene_root"), &HybridNativeReloadWatcher::reload_if_changed, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("get_reload_count"), &HybridNativeReloadWatcher::get_reload_count);

	ADD_SIGNAL(MethodInfo("reload_triggered", PropertyInfo(Variant::PACKED_STRING_ARRAY, "changed_paths"), PropertyInfo(Variant::INT, "restored_nodes")));
}

// ======================== HybridLeakWatchdog (T086) ========================

HybridLeakWatchdog::HybridLeakWatchdog() {
	if (!singleton) {
		singleton = this;
	}
}

HybridLeakWatchdog::~HybridLeakWatchdog() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

HybridLeakWatchdog::LeakSnapshot HybridLeakWatchdog::_capture_now(const StringName &p_label) {
	HYBRID_ZONE_SCOPED("HybridLeakWatchdog::capture");
	LeakSnapshot snap;
	snap.label = p_label;

	TypedArray<int> orphans = Node::get_orphan_node_ids();
	for (int i = 0; i < orphans.size(); i++) {
		int64_t raw_id = int64_t(orphans[i]);
		snap.orphan_ids.push_back(raw_id);
		Object *obj = ObjectDB::get_instance(ObjectID(uint64_t(raw_id)));
		if (Node *n = Object::cast_to<Node>(obj)) {
			snap.orphan_info[raw_id] = vformat("%s(%s)", n->get_class(), String(n->get_name()));
		} else if (obj) {
			snap.orphan_info[raw_id] = obj->get_class();
		} else {
			snap.orphan_info[raw_id] = "Unknown";
		}
	}

	if (Performance *perf = Performance::get_singleton()) {
		snap.object_count = int64_t(perf->get_monitor(Performance::OBJECT_COUNT));
		snap.resource_count = int64_t(perf->get_monitor(Performance::OBJECT_RESOURCE_COUNT));
		snap.node_count = int64_t(perf->get_monitor(Performance::OBJECT_NODE_COUNT));
	}
	if (RenderingServer *rs = RenderingServer::get_singleton()) {
		snap.render_objects = int64_t(rs->get_rendering_info(RSE::RENDERING_INFO_TOTAL_OBJECTS_IN_FRAME));
		snap.vram_mb = double(rs->get_rendering_info(RSE::RENDERING_INFO_VIDEO_MEM_USED)) / (1024.0 * 1024.0);
	}
	snap.static_mem_bytes = int64_t(Memory::get_mem_usage());
	return snap;
}

Dictionary HybridLeakWatchdog::_snapshot_to_dict(const LeakSnapshot &p_snap) {
	Dictionary d;
	d["label"] = String(p_snap.label);
	d["orphan_count"] = int(p_snap.orphan_ids.size());
	d["object_count"] = p_snap.object_count;
	d["resource_count"] = p_snap.resource_count;
	d["node_count"] = p_snap.node_count;
	d["render_objects"] = p_snap.render_objects;
	d["vram_mb"] = p_snap.vram_mb;
	d["static_mem_bytes"] = p_snap.static_mem_bytes;
	return d;
}

Dictionary HybridLeakWatchdog::_diff_snapshots(const LeakSnapshot &p_before, const LeakSnapshot &p_after) {
	HashSet<int64_t> before_set;
	for (int i = 0; i < p_before.orphan_ids.size(); i++) {
		before_set.insert(p_before.orphan_ids[i]);
	}

	Array leaked_orphans;
	for (int i = 0; i < p_after.orphan_ids.size(); i++) {
		int64_t oid = p_after.orphan_ids[i];
		if (!before_set.has(oid)) {
			Dictionary item;
			item["id"] = oid;
			Object *obj = ObjectDB::get_instance(ObjectID(uint64_t(oid)));
			if (Node *n = Object::cast_to<Node>(obj)) {
				item["class"] = n->get_class();
				item["name"] = String(n->get_name());
				item["scene_file_path"] = n->get_scene_file_path();
			} else if (const String *info = p_after.orphan_info.getptr(oid)) {
				item["class"] = *info;
				item["name"] = "";
			}
			leaked_orphans.push_back(item);
		}
	}

	int64_t orphan_delta = int64_t(p_after.orphan_ids.size()) - int64_t(p_before.orphan_ids.size());
	double vram_delta_mb = p_after.vram_mb - p_before.vram_mb;

	Dictionary report;
	report["before_label"] = String(p_before.label);
	report["after_label"] = String(p_after.label);
	report["orphan_delta"] = orphan_delta;
	report["leaked_orphans"] = leaked_orphans;
	report["resource_delta"] = p_after.resource_count - p_before.resource_count;
	report["render_objects_delta"] = p_after.render_objects - p_before.render_objects;
	report["vram_delta_mb"] = vram_delta_mb;
	report["static_mem_delta_bytes"] = p_after.static_mem_bytes - p_before.static_mem_bytes;
	report["has_leaks"] = (!leaked_orphans.is_empty() || orphan_delta > 0);

	if (bool(report["has_leaks"])) {
		emit_signal(SNAME("leak_detected"), report);
	}
	return report;
}

Dictionary HybridLeakWatchdog::take_snapshot(const StringName &p_label) {
	LeakSnapshot snap = _capture_now(p_label);
	snapshots[p_label] = snap;
	return _snapshot_to_dict(snap);
}

Dictionary HybridLeakWatchdog::get_snapshot(const StringName &p_label) const {
	const LeakSnapshot *snap = snapshots.getptr(p_label);
	if (!snap) {
		return Dictionary();
	}
	return _snapshot_to_dict(*snap);
}

Dictionary HybridLeakWatchdog::compare_snapshots(const StringName &p_before_label, const StringName &p_after_label) {
	const LeakSnapshot *before = snapshots.getptr(p_before_label);
	const LeakSnapshot *after = snapshots.getptr(p_after_label);
	if (!before || !after) {
		Dictionary err;
		err["error"] = "Missing snapshot label.";
		err["has_leaks"] = false;
		return err;
	}
	return _diff_snapshots(*before, *after);
}

Dictionary HybridLeakWatchdog::compare_against_snapshot(const StringName &p_before_label) {
	const LeakSnapshot *before = snapshots.getptr(p_before_label);
	if (!before) {
		Dictionary err;
		err["error"] = "Missing baseline snapshot label.";
		err["has_leaks"] = false;
		return err;
	}
	LeakSnapshot now = _capture_now(SNAME("__now__"));
	return _diff_snapshots(*before, now);
}

void HybridLeakWatchdog::clear_snapshots() {
	snapshots.clear();
}

void HybridLeakWatchdog::_bind_methods() {
	ClassDB::bind_method(D_METHOD("take_snapshot", "label"), &HybridLeakWatchdog::take_snapshot);
	ClassDB::bind_method(D_METHOD("get_snapshot", "label"), &HybridLeakWatchdog::get_snapshot);
	ClassDB::bind_method(D_METHOD("compare_snapshots", "before_label", "after_label"), &HybridLeakWatchdog::compare_snapshots);
	ClassDB::bind_method(D_METHOD("compare_against_snapshot", "before_label"), &HybridLeakWatchdog::compare_against_snapshot);
	ClassDB::bind_method(D_METHOD("clear_snapshots"), &HybridLeakWatchdog::clear_snapshots);

	ADD_SIGNAL(MethodInfo("leak_detected", PropertyInfo(Variant::DICTIONARY, "report")));
}

// ======================== HybridBudgetTracker (T088) ========================

HybridBudgetTracker::HybridBudgetTracker() {
	if (!singleton) {
		singleton = this;
	}
	// Default 60 FPS (16.6 ms) frame budgets per subsystem.
	set_budget_ms(SNAME("render"), 8.0f);
	set_budget_ms(SNAME("water"), 2.0f);
	set_budget_ms(SNAME("world"), 2.0f);
	set_budget_ms(SNAME("physics"), 2.5f);
	set_budget_ms(SNAME("ai"), 1.5f);
	set_budget_ms(SNAME("audio"), 0.6f);
}

HybridBudgetTracker::~HybridBudgetTracker() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridBudgetTracker::set_budget_ms(const StringName &p_subsystem, float p_budget_ms) {
	ERR_FAIL_COND(p_subsystem == StringName());
	subsystems[p_subsystem].budget_ms = MAX(0.05f, p_budget_ms);
}

float HybridBudgetTracker::get_budget_ms(const StringName &p_subsystem) const {
	const SubsystemEntry *e = subsystems.getptr(p_subsystem);
	return e ? e->budget_ms : 0.0f;
}

void HybridBudgetTracker::record_sample_ms(const StringName &p_subsystem, float p_ms) {
	ERR_FAIL_COND(p_subsystem == StringName());
	SubsystemEntry &e = subsystems[p_subsystem];
	float val = MAX(0.0f, p_ms);
	e.last_ms = val;
	if (val > e.peak_ms) {
		e.peak_ms = val;
	}
	if (val > e.budget_ms) {
		e.exceed_count++;
		emit_signal(SNAME("budget_exceeded"), p_subsystem, val, e.budget_ms);
	}
}

void HybridBudgetTracker::record_sample_usec(const StringName &p_subsystem, int64_t p_usec) {
	record_sample_ms(p_subsystem, float(double(MAX(int64_t(0), p_usec)) / 1000.0));
}

void HybridBudgetTracker::begin_frame() {
	for (KeyValue<StringName, SubsystemEntry> &kv : subsystems) {
		kv.value.last_ms = 0.0f;
	}
}

void HybridBudgetTracker::reset_stats() {
	for (KeyValue<StringName, SubsystemEntry> &kv : subsystems) {
		kv.value.last_ms = 0.0f;
		kv.value.peak_ms = 0.0f;
		kv.value.exceed_count = 0;
	}
}

PackedStringArray HybridBudgetTracker::get_exceeded_subsystems() const {
	PackedStringArray out;
	for (const KeyValue<StringName, SubsystemEntry> &kv : subsystems) {
		if (kv.value.last_ms > kv.value.budget_ms) {
			out.push_back(String(kv.key));
		}
	}
	return out;
}

Dictionary HybridBudgetTracker::get_report() const {
	Dictionary subs;
	PackedStringArray exceeded;
	float total_ms = 0.0f;
	float total_budget = 0.0f;
	for (const KeyValue<StringName, SubsystemEntry> &kv : subsystems) {
		Dictionary item;
		bool over = kv.value.last_ms > kv.value.budget_ms;
		item["last_ms"] = kv.value.last_ms;
		item["peak_ms"] = kv.value.peak_ms;
		item["budget_ms"] = kv.value.budget_ms;
		item["exceeded"] = over;
		item["exceed_count"] = kv.value.exceed_count;
		subs[String(kv.key)] = item;
		total_ms += kv.value.last_ms;
		total_budget += kv.value.budget_ms;
		if (over) {
			exceeded.push_back(String(kv.key));
		}
	}
	Dictionary out;
	out["subsystems"] = subs;
	out["exceeded"] = exceeded;
	out["total_ms"] = total_ms;
	out["total_budget_ms"] = total_budget;
	out["within_budget"] = exceeded.is_empty();
	return out;
}

String HybridBudgetTracker::get_overlay_summary() const {
	static const char *ORDER[6] = { "render", "water", "world", "physics", "ai", "audio" };
	String line = "Budgets:";
	for (int i = 0; i < 6; i++) {
		StringName key(ORDER[i]);
		const SubsystemEntry *e = subsystems.getptr(key);
		if (!e) {
			continue;
		}
		bool over = e->last_ms > e->budget_ms;
		line += vformat(" %s:%.1f/%.1f%s", String(ORDER[i]), e->last_ms, e->budget_ms, over ? "[!]" : "");
	}
	return line;
}

void HybridBudgetTracker::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_budget_ms", "subsystem", "budget_ms"), &HybridBudgetTracker::set_budget_ms);
	ClassDB::bind_method(D_METHOD("get_budget_ms", "subsystem"), &HybridBudgetTracker::get_budget_ms);
	ClassDB::bind_method(D_METHOD("record_sample_ms", "subsystem", "ms"), &HybridBudgetTracker::record_sample_ms);
	ClassDB::bind_method(D_METHOD("record_sample_usec", "subsystem", "usec"), &HybridBudgetTracker::record_sample_usec);
	ClassDB::bind_method(D_METHOD("begin_frame"), &HybridBudgetTracker::begin_frame);
	ClassDB::bind_method(D_METHOD("reset_stats"), &HybridBudgetTracker::reset_stats);
	ClassDB::bind_method(D_METHOD("get_exceeded_subsystems"), &HybridBudgetTracker::get_exceeded_subsystems);
	ClassDB::bind_method(D_METHOD("get_report"), &HybridBudgetTracker::get_report);
	ClassDB::bind_method(D_METHOD("get_overlay_summary"), &HybridBudgetTracker::get_overlay_summary);

	ADD_SIGNAL(MethodInfo("budget_exceeded", PropertyInfo(Variant::STRING_NAME, "subsystem"), PropertyInfo(Variant::FLOAT, "actual_ms"), PropertyInfo(Variant::FLOAT, "budget_ms")));
}
