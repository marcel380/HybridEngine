/**************************************************************************/
/*  hybrid_stability_bench.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_stability_bench.h"

#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/os/time.h"

#include <algorithm>

// ======================== HybridCrashGuard (#86) ========================

HybridCrashGuard::HybridCrashGuard() {
	if (!singleton) {
		singleton = this;
	}
}

HybridCrashGuard::~HybridCrashGuard() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

String HybridCrashGuard::save_recovery_snapshot(const String &p_scene_path, const Dictionary &p_state) {
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(recovery_dir) : recovery_dir;
	DirAccess::make_dir_recursive_absolute(abs_dir);
	int64_t ts = Time::get_singleton() ? int64_t(Time::get_singleton()->get_unix_time_from_system()) : int64_t(0);
	String out_path = abs_dir.path_join(vformat("recovery_%d.json", ts));

	Dictionary doc;
	doc["type"] = "autosave_recovery";
	doc["timestamp"] = ts;
	doc["scene_path"] = p_scene_path;
	doc["state"] = p_state;

	Ref<FileAccess> f = FileAccess::open(out_path, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), String());
	f->store_string(JSON::stringify(doc, "\t"));
	f->flush();
	last_report_path = out_path;
	emit_signal(SNAME("recovery_saved"), out_path);
	return out_path;
}

String HybridCrashGuard::write_crash_report(const String &p_error_message, const Dictionary &p_context) {
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(recovery_dir) : recovery_dir;
	DirAccess::make_dir_recursive_absolute(abs_dir);
	int64_t ts = Time::get_singleton() ? int64_t(Time::get_singleton()->get_unix_time_from_system()) : int64_t(0);
	String out_path = abs_dir.path_join(vformat("crash_report_%d.json", ts));

	Dictionary doc;
	doc["type"] = "crash_report";
	doc["timestamp"] = ts;
	doc["error"] = p_error_message;
	doc["os"] = OS::get_singleton() ? OS::get_singleton()->get_name() : String("Unknown");
	doc["context"] = p_context;

	Ref<FileAccess> f = FileAccess::open(out_path, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), String());
	f->store_string(JSON::stringify(doc, "\t"));
	f->flush();
	last_report_path = out_path;
	emit_signal(SNAME("crash_reported"), out_path, p_error_message);
	return out_path;
}

PackedStringArray HybridCrashGuard::list_recovery_files() const {
	PackedStringArray out;
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(recovery_dir) : recovery_dir;
	Ref<DirAccess> da = DirAccess::open(abs_dir);
	if (da.is_null()) {
		return out;
	}
	da->list_dir_begin();
	String fn = da->get_next();
	while (!fn.is_empty()) {
		if (!da->current_is_dir() && fn.ends_with(".json")) {
			out.push_back(abs_dir.path_join(fn));
		}
		fn = da->get_next();
	}
	da->list_dir_end();
	return out;
}

void HybridCrashGuard::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_recovery_dir", "dir"), &HybridCrashGuard::set_recovery_dir);
	ClassDB::bind_method(D_METHOD("get_recovery_dir"), &HybridCrashGuard::get_recovery_dir);
	ClassDB::bind_method(D_METHOD("set_autosave_interval_sec", "seconds"), &HybridCrashGuard::set_autosave_interval_sec);
	ClassDB::bind_method(D_METHOD("get_autosave_interval_sec"), &HybridCrashGuard::get_autosave_interval_sec);
	ClassDB::bind_method(D_METHOD("save_recovery_snapshot", "scene_path", "state"), &HybridCrashGuard::save_recovery_snapshot, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("write_crash_report", "error_message", "context"), &HybridCrashGuard::write_crash_report, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("list_recovery_files"), &HybridCrashGuard::list_recovery_files);
	ClassDB::bind_method(D_METHOD("get_last_report_path"), &HybridCrashGuard::get_last_report_path);

	ADD_SIGNAL(MethodInfo("recovery_saved", PropertyInfo(Variant::STRING, "path")));
	ADD_SIGNAL(MethodInfo("crash_reported", PropertyInfo(Variant::STRING, "path"), PropertyInfo(Variant::STRING, "error")));
}

// ======================== HybridBenchmarkRunner (#87) ========================

bool HybridBenchmarkRunner::is_bench_cli_requested() {
	if (!OS::get_singleton()) {
		return false;
	}
	List<String> args = OS::get_singleton()->get_cmdline_args();
	for (const String &a : args) {
		if (a == "--hybrid-bench" || a.begins_with("--hybrid-bench=")) {
			return true;
		}
	}
	return false;
}

Dictionary HybridBenchmarkRunner::build_report(const String &p_scene_name, const PackedFloat32Array &p_fps_samples, float p_gpu_ms, float p_cpu_ms, float p_vram_mb, int p_draw_calls) {
	float avg_fps = 0.0f;
	float low1_fps = 0.0f;
	if (!p_fps_samples.is_empty()) {
		Vector<float> sorted;
		sorted.resize(p_fps_samples.size());
		double sum = 0.0;
		for (int i = 0; i < p_fps_samples.size(); i++) {
			float v = p_fps_samples[i];
			sorted.write[i] = v;
			sum += double(v);
		}
		avg_fps = float(sum / double(p_fps_samples.size()));
		sorted.sort();
		int idx = CLAMP(int(sorted.size() * 0.01f), 0, sorted.size() - 1);
		low1_fps = sorted[idx];
	}

	Dictionary rep;
	rep["engine_version"] = "3.0.0";
	rep["scene"] = p_scene_name;
	rep["timestamp"] = Time::get_singleton() ? int64_t(Time::get_singleton()->get_unix_time_from_system()) : int64_t(0);
	rep["avg_fps"] = avg_fps;
	rep["low_1pct_fps"] = low1_fps;
	rep["gpu_ms"] = p_gpu_ms;
	rep["cpu_ms"] = p_cpu_ms;
	rep["vram_mb"] = p_vram_mb;
	rep["draw_calls"] = p_draw_calls;
	rep["sample_count"] = p_fps_samples.size();
	return rep;
}

Error HybridBenchmarkRunner::save_report(const String &p_path, const Dictionary &p_report) {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	DirAccess::make_dir_recursive_absolute(abs.get_base_dir());
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);
	f->store_string(JSON::stringify(p_report, "\t"));
	return OK;
}

Dictionary HybridBenchmarkRunner::load_report(const String &p_path) {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::READ);
	if (f.is_null()) {
		return Dictionary();
	}
	Variant parsed = JSON::parse_string(f->get_as_text());
	return parsed.get_type() == Variant::DICTIONARY ? Dictionary(parsed) : Dictionary();
}

Dictionary HybridBenchmarkRunner::compare_against_baseline(const Dictionary &p_current, const Dictionary &p_baseline, float p_max_fps_drop_pct, float p_max_vram_increase_pct) {
	float cur_fps = float(p_current.get("avg_fps", 0.0f));
	float base_fps = MAX(0.001f, float(p_baseline.get("avg_fps", 0.0f)));
	float fps_delta_pct = ((cur_fps - base_fps) / base_fps) * 100.0f;

	float cur_vram = float(p_current.get("vram_mb", 0.0f));
	float base_vram = MAX(0.001f, float(p_baseline.get("vram_mb", 0.0f)));
	float vram_delta_pct = ((cur_vram - base_vram) / base_vram) * 100.0f;

	Array regressions;
	if (fps_delta_pct < -p_max_fps_drop_pct) {
		regressions.push_back(vformat("FPS regression: %.1f%% (%.1f vs %.1f baseline)", fps_delta_pct, cur_fps, base_fps));
	}
	if (vram_delta_pct > p_max_vram_increase_pct) {
		regressions.push_back(vformat("VRAM increase: +%.1f%% (%.1f MB vs %.1f MB baseline)", vram_delta_pct, cur_vram, base_vram));
	}

	Dictionary out;
	out["passed"] = regressions.is_empty();
	out["fps_delta_pct"] = fps_delta_pct;
	out["vram_delta_pct"] = vram_delta_pct;
	out["regressions"] = regressions;
	return out;
}

void HybridBenchmarkRunner::_bind_methods() {
	ClassDB::bind_static_method("HybridBenchmarkRunner", D_METHOD("is_bench_cli_requested"), &HybridBenchmarkRunner::is_bench_cli_requested);
	ClassDB::bind_static_method("HybridBenchmarkRunner", D_METHOD("build_report", "scene_name", "fps_samples", "gpu_ms", "cpu_ms", "vram_mb", "draw_calls"), &HybridBenchmarkRunner::build_report);
	ClassDB::bind_static_method("HybridBenchmarkRunner", D_METHOD("save_report", "path", "report"), &HybridBenchmarkRunner::save_report);
	ClassDB::bind_static_method("HybridBenchmarkRunner", D_METHOD("load_report", "path"), &HybridBenchmarkRunner::load_report);
	ClassDB::bind_static_method("HybridBenchmarkRunner", D_METHOD("compare_against_baseline", "current", "baseline", "max_fps_drop_pct", "max_vram_increase_pct"), &HybridBenchmarkRunner::compare_against_baseline, DEFVAL(10.0f), DEFVAL(20.0f));
}

// ======================== HybridPlatformServices (#109) ========================

HybridPlatformServices::HybridPlatformServices() {
	if (!singleton) {
		singleton = this;
	}
}

HybridPlatformServices::~HybridPlatformServices() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

bool HybridPlatformServices::unlock_achievement(const StringName &p_id, const String &p_title) {
	ERR_FAIL_COND_V(p_id == StringName(), false);
	if (achievements.has(p_id)) {
		return false;
	}
	Dictionary rec;
	rec["id"] = p_id;
	rec["title"] = p_title.is_empty() ? String(p_id) : p_title;
	rec["unlocked_at"] = Time::get_singleton() ? int64_t(Time::get_singleton()->get_unix_time_from_system()) : int64_t(0);
	achievements[p_id] = rec;
	emit_signal(SNAME("achievement_unlocked"), p_id, rec["title"]);
	return true;
}

bool HybridPlatformServices::is_achievement_unlocked(const StringName &p_id) const {
	return achievements.has(p_id);
}

Array HybridPlatformServices::get_unlocked_achievements() const {
	Array out;
	Array ks = achievements.keys();
	for (int i = 0; i < ks.size(); i++) {
		out.push_back(achievements[ks[i]]);
	}
	return out;
}

void HybridPlatformServices::set_rich_presence(const String &p_status, const Dictionary &p_details) {
	presence["status"] = p_status;
	presence["details"] = p_details.duplicate(true);
	emit_signal(SNAME("presence_updated"), p_status);
}

Error HybridPlatformServices::upload_cloud_save(const String &p_key, const Dictionary &p_data) {
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(storage_dir) : storage_dir;
	DirAccess::make_dir_recursive_absolute(abs_dir);
	String path = abs_dir.path_join(p_key.validate_filename() + ".cloud.json");
	Ref<FileAccess> f = FileAccess::open(path, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);
	f->store_string(JSON::stringify(p_data, "\t"));
	f->flush();
	return OK;
}

Dictionary HybridPlatformServices::download_cloud_save(const String &p_key) const {
	String abs_dir = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(storage_dir) : storage_dir;
	String path = abs_dir.path_join(p_key.validate_filename() + ".cloud.json");
	Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
	if (f.is_null()) {
		return Dictionary();
	}
	Variant parsed = JSON::parse_string(f->get_as_text());
	return parsed.get_type() == Variant::DICTIONARY ? Dictionary(parsed) : Dictionary();
}

void HybridPlatformServices::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_backend_name"), &HybridPlatformServices::get_backend_name);
	ClassDB::bind_method(D_METHOD("set_storage_dir", "dir"), &HybridPlatformServices::set_storage_dir);
	ClassDB::bind_method(D_METHOD("unlock_achievement", "id", "title"), &HybridPlatformServices::unlock_achievement, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("is_achievement_unlocked", "id"), &HybridPlatformServices::is_achievement_unlocked);
	ClassDB::bind_method(D_METHOD("get_unlocked_achievements"), &HybridPlatformServices::get_unlocked_achievements);
	ClassDB::bind_method(D_METHOD("set_rich_presence", "status", "details"), &HybridPlatformServices::set_rich_presence, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_rich_presence"), &HybridPlatformServices::get_rich_presence);
	ClassDB::bind_method(D_METHOD("upload_cloud_save", "key", "data"), &HybridPlatformServices::upload_cloud_save);
	ClassDB::bind_method(D_METHOD("download_cloud_save", "key"), &HybridPlatformServices::download_cloud_save);

	ADD_SIGNAL(MethodInfo("achievement_unlocked", PropertyInfo(Variant::STRING_NAME, "id"), PropertyInfo(Variant::STRING, "title")));
	ADD_SIGNAL(MethodInfo("presence_updated", PropertyInfo(Variant::STRING, "status")));
}
