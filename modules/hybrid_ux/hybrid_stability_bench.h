/**************************************************************************/
/*  hybrid_stability_bench.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/object.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

// #86 + T090: Managed Crash Report Dump v2 (DbgHelp/.pdb stack trace, active scene, memory map, last subsystem) & Recovery Autosave into .hybrid_recovery/.
class HybridCrashGuard : public Object {
	GDCLASS(HybridCrashGuard, Object);

private:
	static inline HybridCrashGuard *singleton = nullptr;
	String recovery_dir = "user://.hybrid_recovery";
	float autosave_interval_sec = 300.0f;
	String last_report_path;
	String active_scene_path;
	StringName last_subsystem = StringName("core");

protected:
	static void _bind_methods();

public:
	static HybridCrashGuard *get_singleton() { return singleton; }

	void set_recovery_dir(const String &p_dir) { recovery_dir = p_dir; }
	String get_recovery_dir() const { return recovery_dir; }

	void set_autosave_interval_sec(float p_sec) { autosave_interval_sec = MAX(10.0f, p_sec); }
	float get_autosave_interval_sec() const { return autosave_interval_sec; }

	void set_active_scene_path(const String &p_path) { active_scene_path = p_path; }
	String get_active_scene_path() const { return active_scene_path; }

	void set_last_subsystem(const StringName &p_subsystem) { last_subsystem = p_subsystem; }
	StringName get_last_subsystem() const { return last_subsystem; }

	PackedStringArray capture_stack_trace(int p_max_frames = 32) const;
	Dictionary build_memory_map() const;

	String save_recovery_snapshot(const String &p_scene_path, const Dictionary &p_state = Dictionary());
	String write_crash_report(const String &p_error_message, const Dictionary &p_context = Dictionary());
	PackedStringArray list_recovery_files() const;
	String get_last_report_path() const { return last_report_path; }

	HybridCrashGuard();
	~HybridCrashGuard();
};

// #87: Automated CLI Benchmark Runner (--hybrid-bench) with JSON reports & baseline regression diff.
class HybridBenchmarkRunner : public Node {
	GDCLASS(HybridBenchmarkRunner, Node);

protected:
	static void _bind_methods();

public:
	static bool is_bench_cli_requested();
	static Dictionary build_report(const String &p_scene_name, const PackedFloat32Array &p_fps_samples, float p_gpu_ms, float p_cpu_ms, float p_vram_mb, int p_draw_calls);
	static Error save_report(const String &p_path, const Dictionary &p_report);
	static Dictionary load_report(const String &p_path);
	static Dictionary compare_against_baseline(const Dictionary &p_current, const Dictionary &p_baseline, float p_max_fps_drop_pct = 10.0f, float p_max_vram_increase_pct = 20.0f);

	HybridBenchmarkRunner() = default;
};

// #109: Unified Platform Services (Achievements, Cloud Saves, Rich Presence) with built-in offline backend.
class HybridPlatformServices : public Object {
	GDCLASS(HybridPlatformServices, Object);

private:
	static inline HybridPlatformServices *singleton = nullptr;
	String backend_name = "LocalOffline";
	String storage_dir = "user://hybrid_platform";
	Dictionary achievements;
	Dictionary presence;

protected:
	static void _bind_methods();

public:
	static HybridPlatformServices *get_singleton() { return singleton; }

	String get_backend_name() const { return backend_name; }
	void set_storage_dir(const String &p_dir) { storage_dir = p_dir; }

	bool unlock_achievement(const StringName &p_id, const String &p_title = String());
	bool is_achievement_unlocked(const StringName &p_id) const;
	Array get_unlocked_achievements() const;

	void set_rich_presence(const String &p_status, const Dictionary &p_details = Dictionary());
	Dictionary get_rich_presence() const { return presence; }

	Error upload_cloud_save(const String &p_key, const Dictionary &p_data);
	Dictionary download_cloud_save(const String &p_key) const;

	HybridPlatformServices();
	~HybridPlatformServices();
};
