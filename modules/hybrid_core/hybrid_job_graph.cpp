/**************************************************************************/
/*  hybrid_job_graph.cpp                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_job_graph.h"

#include "hybrid_profile_macros.h"

#include "core/object/class_db.h"
#include "core/object/worker_thread_pool.h"
#include "core/os/thread.h"
#include "core/os/time.h"

int HybridJobGraph::add_job(const StringName &p_name, const Callable &p_task) {
	JobNode node;
	node.id = int(jobs.size());
	node.name = p_name == StringName() ? StringName(vformat("job_%d", node.id)) : p_name;
	node.callable = p_task;
	jobs.push_back(node);
	return node.id;
}

int HybridJobGraph::add_native_job(const StringName &p_name, const std::function<void()> &p_fn) {
	JobNode node;
	node.id = int(jobs.size());
	node.name = p_name == StringName() ? StringName(vformat("job_%d", node.id)) : p_name;
	node.native_fn = p_fn;
	jobs.push_back(node);
	return node.id;
}

Error HybridJobGraph::add_dependency(int p_before_id, int p_after_id) {
	ERR_FAIL_INDEX_V(p_before_id, int(jobs.size()), ERR_INVALID_PARAMETER);
	ERR_FAIL_INDEX_V(p_after_id, int(jobs.size()), ERR_INVALID_PARAMETER);
	ERR_FAIL_COND_V_MSG(p_before_id == p_after_id, ERR_CYCLIC_LINK, "A job cannot depend on itself.");

	JobNode &after = jobs[uint32_t(p_after_id)];
	for (uint32_t i = 0; i < after.dependencies.size(); i++) {
		if (after.dependencies[i] == p_before_id) {
			return OK;
		}
	}
	after.dependencies.push_back(p_before_id);
	jobs[uint32_t(p_before_id)].dependents.push_back(p_after_id);
	return OK;
}

void HybridJobGraph::clear() {
	jobs.clear();
	last_execution_order.clear();
	last_total_usec = 0;
}

bool HybridJobGraph::_build_levels(LocalVector<LocalVector<int>> &r_levels, PackedInt32Array &r_topo_order) const {
	r_levels.clear();
	r_topo_order.clear();
	uint32_t n = jobs.size();
	if (n == 0) {
		return true;
	}

	LocalVector<int> in_degree;
	in_degree.resize(n);
	LocalVector<int> current_level;
	for (uint32_t i = 0; i < n; i++) {
		in_degree[i] = int(jobs[i].dependencies.size());
		if (in_degree[i] == 0) {
			current_level.push_back(int(i));
		}
	}

	uint32_t visited = 0;
	while (!current_level.is_empty()) {
		r_levels.push_back(current_level);
		LocalVector<int> next_level;
		for (uint32_t i = 0; i < current_level.size(); i++) {
			int u = current_level[i];
			r_topo_order.push_back(u);
			visited++;
			const LocalVector<int> &deps = jobs[uint32_t(u)].dependents;
			for (uint32_t j = 0; j < deps.size(); j++) {
				int v = deps[j];
				in_degree[uint32_t(v)]--;
				if (in_degree[uint32_t(v)] == 0) {
					next_level.push_back(v);
				}
			}
		}
		current_level = next_level;
	}

	return visited == n;
}

bool HybridJobGraph::has_cycle() const {
	LocalVector<LocalVector<int>> levels;
	PackedInt32Array order;
	return !_build_levels(levels, order);
}

PackedInt32Array HybridJobGraph::get_topological_order() const {
	LocalVector<LocalVector<int>> levels;
	PackedInt32Array order;
	if (!_build_levels(levels, order)) {
		return PackedInt32Array();
	}
	return order;
}

void HybridJobGraph::_run_task_entry(void *p_userdata) {
	TaskExecContext *ctx = static_cast<TaskExecContext *>(p_userdata);
	if (!ctx || !ctx->job) {
		return;
	}
	HYBRID_ZONE_SCOPED("HybridJobGraph::Task");
	Time *time = Time::get_singleton();
	uint64_t t0 = time ? time->get_ticks_usec() : 0;

	if (ctx->job->native_fn) {
		ctx->job->native_fn();
	} else if (ctx->job->callable.is_valid()) {
		Callable::CallError ce;
		Variant ret;
		ctx->job->callable.callp(nullptr, 0, ret, ce);
	}

	uint64_t t1 = time ? time->get_ticks_usec() : t0;
	ctx->job->last_duration_usec = (t1 >= t0) ? (t1 - t0) : 0;
	ctx->job->last_thread_id = uint64_t(Thread::get_caller_id());

	if (ctx->order_mutex && ctx->exec_order && ctx->order_counter) {
		MutexLock lock(*ctx->order_mutex);
		ctx->job->last_order = (*ctx->order_counter)++;
		ctx->exec_order->push_back(String(ctx->job->name));
	}
}

Dictionary HybridJobGraph::dispatch_and_wait() {
	HYBRID_ZONE_SCOPED("HybridJobGraph::dispatch_and_wait");
	Dictionary result;
	last_execution_order.clear();
	last_total_usec = 0;

	LocalVector<LocalVector<int>> levels;
	PackedInt32Array topo;
	if (!_build_levels(levels, topo)) {
		result["ok"] = false;
		result["error"] = "Cycle detected in HybridJobGraph DAG.";
		return result;
	}

	Time *time = Time::get_singleton();
	uint64_t wall_t0 = time ? time->get_ticks_usec() : 0;

	Mutex order_mutex;
	int order_counter = 0;
	WorkerThreadPool *wtp = multithreaded_enabled ? WorkerThreadPool::get_singleton() : nullptr;

	for (uint32_t lvl = 0; lvl < levels.size(); lvl++) {
		const LocalVector<int> &batch = levels[lvl];
		LocalVector<TaskExecContext> contexts;
		contexts.resize(batch.size());

		for (uint32_t i = 0; i < batch.size(); i++) {
			contexts[i].job = &jobs[uint32_t(batch[i])];
			contexts[i].order_mutex = &order_mutex;
			contexts[i].exec_order = &last_execution_order;
			contexts[i].order_counter = &order_counter;
		}

		if (wtp && batch.size() > 1) {
			LocalVector<WorkerThreadPool::TaskID> task_ids;
			task_ids.resize(batch.size());
			for (uint32_t i = 0; i < batch.size(); i++) {
				task_ids[i] = wtp->add_native_task(&HybridJobGraph::_run_task_entry, &contexts[i], true, String(contexts[i].job->name));
			}
			for (uint32_t i = 0; i < task_ids.size(); i++) {
				wtp->wait_for_task_completion(task_ids[i]);
			}
		} else if (wtp && batch.size() == 1) {
			WorkerThreadPool::TaskID tid = wtp->add_native_task(&HybridJobGraph::_run_task_entry, &contexts[0], true, String(contexts[0].job->name));
			wtp->wait_for_task_completion(tid);
		} else {
			for (uint32_t i = 0; i < batch.size(); i++) {
				_run_task_entry(&contexts[i]);
			}
		}
	}

	uint64_t wall_t1 = time ? time->get_ticks_usec() : wall_t0;
	last_total_usec = (wall_t1 >= wall_t0) ? (wall_t1 - wall_t0) : 0;

	result["ok"] = true;
	result["job_count"] = int(jobs.size());
	result["level_count"] = int(levels.size());
	result["total_usec"] = int64_t(last_total_usec);
	result["execution_order"] = last_execution_order;
	result["timings_usec"] = get_last_timings_usec();
	return result;
}

Dictionary HybridJobGraph::get_last_timings_usec() const {
	Dictionary d;
	for (uint32_t i = 0; i < jobs.size(); i++) {
		Dictionary info;
		info["id"] = jobs[i].id;
		info["duration_usec"] = int64_t(jobs[i].last_duration_usec);
		info["thread_id"] = int64_t(jobs[i].last_thread_id);
		info["order"] = jobs[i].last_order;
		d[String(jobs[i].name)] = info;
	}
	return d;
}

void HybridJobGraph::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add_job", "name", "task"), &HybridJobGraph::add_job);
	ClassDB::bind_method(D_METHOD("add_dependency", "before_id", "after_id"), &HybridJobGraph::add_dependency);
	ClassDB::bind_method(D_METHOD("clear"), &HybridJobGraph::clear);
	ClassDB::bind_method(D_METHOD("get_job_count"), &HybridJobGraph::get_job_count);
	ClassDB::bind_method(D_METHOD("has_cycle"), &HybridJobGraph::has_cycle);
	ClassDB::bind_method(D_METHOD("get_topological_order"), &HybridJobGraph::get_topological_order);
	ClassDB::bind_method(D_METHOD("set_multithreaded_enabled", "enabled"), &HybridJobGraph::set_multithreaded_enabled);
	ClassDB::bind_method(D_METHOD("is_multithreaded_enabled"), &HybridJobGraph::is_multithreaded_enabled);
	ClassDB::bind_method(D_METHOD("dispatch_and_wait"), &HybridJobGraph::dispatch_and_wait);
	ClassDB::bind_method(D_METHOD("get_last_timings_usec"), &HybridJobGraph::get_last_timings_usec);
	ClassDB::bind_method(D_METHOD("get_last_execution_order"), &HybridJobGraph::get_last_execution_order);
	ClassDB::bind_method(D_METHOD("get_last_total_usec"), &HybridJobGraph::get_last_total_usec);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "multithreaded_enabled"), "set_multithreaded_enabled", "is_multithreaded_enabled");
}
