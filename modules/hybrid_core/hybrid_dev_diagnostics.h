/**************************************************************************/
/*  hybrid_dev_diagnostics.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/object.h"
#include "core/templates/hash_map.h"
#include "core/variant/dictionary.h"

class Node;

// T085: Assisted Hot-Reload Watcher for GDExtension DLLs & key scripts while preserving active scene state.
class HybridNativeReloadWatcher : public Object {
	GDCLASS(HybridNativeReloadWatcher, Object);

private:
	struct WatchedEntry {
		String path;
		uint64_t last_mtime = 0;
		uint64_t last_size = 0;
	};

	static inline HybridNativeReloadWatcher *singleton = nullptr;
	HashMap<String, WatchedEntry> watched;
	int reload_count = 0;

	static uint64_t _get_file_size(const String &p_abs_path);

protected:
	static void _bind_methods();

public:
	static HybridNativeReloadWatcher *get_singleton() { return singleton; }

	bool watch_path(const String &p_path);
	void unwatch_path(const String &p_path);
	void clear_watched();
	PackedStringArray get_watched_paths() const;

	PackedStringArray poll_changes();
	Dictionary capture_scene_state(Node *p_root) const;
	int restore_scene_state(Node *p_root, const Dictionary &p_state) const;
	Dictionary reload_if_changed(Node *p_scene_root = nullptr);
	int get_reload_count() const { return reload_count; }

	HybridNativeReloadWatcher();
	~HybridNativeReloadWatcher();
};

// T086: Automatic Leak Watchdog for orphan nodes, RIDs, resources, and VRAM snapshots.
class HybridLeakWatchdog : public Object {
	GDCLASS(HybridLeakWatchdog, Object);

private:
	struct LeakSnapshot {
		StringName label;
		Vector<int64_t> orphan_ids;
		HashMap<int64_t, String> orphan_info;
		int64_t object_count = 0;
		int64_t resource_count = 0;
		int64_t node_count = 0;
		int64_t render_objects = 0;
		double vram_mb = 0.0;
		int64_t static_mem_bytes = 0;
	};

	static inline HybridLeakWatchdog *singleton = nullptr;
	HashMap<StringName, LeakSnapshot> snapshots;

	static LeakSnapshot _capture_now(const StringName &p_label);
	static Dictionary _snapshot_to_dict(const LeakSnapshot &p_snap);
	Dictionary _diff_snapshots(const LeakSnapshot &p_before, const LeakSnapshot &p_after);

protected:
	static void _bind_methods();

public:
	static HybridLeakWatchdog *get_singleton() { return singleton; }

	Dictionary take_snapshot(const StringName &p_label);
	Dictionary get_snapshot(const StringName &p_label) const;
	Dictionary compare_snapshots(const StringName &p_before_label, const StringName &p_after_label);
	Dictionary compare_against_snapshot(const StringName &p_before_label);
	void clear_snapshots();

	HybridLeakWatchdog();
	~HybridLeakWatchdog();
};

// T088: Per-Subsystem Millisecond Budget Tracker integrated with HybridProfilerOverlay.
class HybridBudgetTracker : public Object {
	GDCLASS(HybridBudgetTracker, Object);

private:
	struct SubsystemEntry {
		float budget_ms = 2.0f;
		float last_ms = 0.0f;
		float peak_ms = 0.0f;
		int exceed_count = 0;
	};

	static inline HybridBudgetTracker *singleton = nullptr;
	HashMap<StringName, SubsystemEntry> subsystems;

protected:
	static void _bind_methods();

public:
	static HybridBudgetTracker *get_singleton() { return singleton; }

	void set_budget_ms(const StringName &p_subsystem, float p_budget_ms);
	float get_budget_ms(const StringName &p_subsystem) const;

	void record_sample_ms(const StringName &p_subsystem, float p_ms);
	void record_sample_usec(const StringName &p_subsystem, int64_t p_usec);
	void begin_frame();
	void reset_stats();

	PackedStringArray get_exceeded_subsystems() const;
	Dictionary get_report() const;
	String get_overlay_summary() const;

	HybridBudgetTracker();
	~HybridBudgetTracker();
};
