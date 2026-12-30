/**************************************************************************/
/*  hybrid_job_graph.h                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/os/mutex.h"
#include "core/templates/local_vector.h"
#include "core/variant/callable.h"
#include "core/variant/dictionary.h"

#include <functional>

// T082: Lightweight DAG Job System layered on Godot's WorkerThreadPool with per-job microsecond telemetry.
class HybridJobGraph : public RefCounted {
	GDCLASS(HybridJobGraph, RefCounted);

private:
	struct JobNode {
		int id = -1;
		StringName name;
		Callable callable;
		std::function<void()> native_fn;
		LocalVector<int> dependencies;
		LocalVector<int> dependents;
		uint64_t last_duration_usec = 0;
		uint64_t last_thread_id = 0;
		int last_order = -1;
	};

	struct TaskExecContext {
		JobNode *job = nullptr;
		Mutex *order_mutex = nullptr;
		PackedStringArray *exec_order = nullptr;
		int *order_counter = nullptr;
	};

	LocalVector<JobNode> jobs;
	PackedStringArray last_execution_order;
	uint64_t last_total_usec = 0;
	bool multithreaded_enabled = true;

	static void _run_task_entry(void *p_userdata);
	bool _build_levels(LocalVector<LocalVector<int>> &r_levels, PackedInt32Array &r_topo_order) const;

protected:
	static void _bind_methods();

public:
	int add_job(const StringName &p_name, const Callable &p_task);
	int add_native_job(const StringName &p_name, const std::function<void()> &p_fn);
	Error add_dependency(int p_before_id, int p_after_id);
	void clear();

	int get_job_count() const { return int(jobs.size()); }
	bool has_cycle() const;
	PackedInt32Array get_topological_order() const;

	void set_multithreaded_enabled(bool p_enabled) { multithreaded_enabled = p_enabled; }
	bool is_multithreaded_enabled() const { return multithreaded_enabled; }

	Dictionary dispatch_and_wait();
	Dictionary get_last_timings_usec() const;
	PackedStringArray get_last_execution_order() const { return last_execution_order; }
	int64_t get_last_total_usec() const { return int64_t(last_total_usec); }

	HybridJobGraph() = default;
};
