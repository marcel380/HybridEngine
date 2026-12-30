/**************************************************************************/
/*  hybrid_async_loader.cpp                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_async_loader.h"

#include "core/io/resource_loader.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "scene/main/scene_tree.h"

HybridAsyncLoader::HybridAsyncLoader() {
	singleton = this;
}

HybridAsyncLoader::~HybridAsyncLoader() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridAsyncLoader::_on_deferred_init() {
	_ensure_connected();
}

void HybridAsyncLoader::_ensure_connected() {
	if (tree_connected || !SceneTree::get_singleton()) {
		return;
	}
	SceneTree::get_singleton()->connect(SNAME("process_frame"), callable_mp(this, &HybridAsyncLoader::_on_process_frame));
	tree_connected = true;
}

void HybridAsyncLoader::_disconnect_signals() {
	if (tree_connected && SceneTree::get_singleton()) {
		Callable cb = callable_mp(this, &HybridAsyncLoader::_on_process_frame);
		if (SceneTree::get_singleton()->is_connected(SNAME("process_frame"), cb)) {
			SceneTree::get_singleton()->disconnect(SNAME("process_frame"), cb);
		}
		tree_connected = false;
	}
}

void HybridAsyncLoader::_on_process_frame() {
	if (!active_requests.is_empty()) {
		poll(frame_budget_ms);
	}
}

void HybridAsyncLoader::set_frame_budget_ms(float p_ms) {
	frame_budget_ms = MAX(0.25f, p_ms);
}

void HybridAsyncLoader::set_max_concurrent_requests(int p_max) {
	max_concurrent_requests = CLAMP(p_max, 1, 64);
}

Error HybridAsyncLoader::request_load(const String &p_path, const Callable &p_on_complete, int p_priority, const String &p_type_hint, bool p_use_sub_threads) {
	ERR_FAIL_COND_V_MSG(p_path.is_empty(), ERR_INVALID_PARAMETER, "HybridAsyncLoader: path cannot be empty.");
	_ensure_connected();

	if (active_requests.has(p_path)) {
		PendingRequest &existing = active_requests[p_path];
		existing.priority = MAX(existing.priority, p_priority);
		if (p_on_complete.is_valid()) {
			existing.callbacks.push_back(p_on_complete);
		}
		return OK;
	}

	PendingRequest req;
	req.path = p_path;
	req.type_hint = p_type_hint;
	req.priority = p_priority;
	req.use_sub_threads = p_use_sub_threads;
	req.progress = 0.0f;
	if (p_on_complete.is_valid()) {
		req.callbacks.push_back(p_on_complete);
	}

	// Count currently active threaded loads.
	int in_flight = 0;
	for (const KeyValue<String, PendingRequest> &E : active_requests) {
		if (E.value.requested) {
			in_flight++;
		}
	}

	if (in_flight < max_concurrent_requests) {
		Error err = ResourceLoader::load_threaded_request(p_path, p_type_hint, p_use_sub_threads, ResourceLoader::CACHE_MODE_REUSE);
		if (err != OK) {
			emit_signal(SNAME("resource_failed"), p_path, int(err));
			return err;
		}
		req.requested = true;
	}

	active_requests[p_path] = req;
	return OK;
}

int HybridAsyncLoader::request_batch(const PackedStringArray &p_paths, const Callable &p_on_progress, const Callable &p_on_all_complete) {
	_ensure_connected();
	if (p_paths.is_empty()) {
		if (p_on_all_complete.is_valid()) {
			p_on_all_complete.call(Dictionary());
		}
		return 0;
	}

	int batch_id = next_batch_id++;
	BatchState batch;
	batch.id = batch_id;
	batch.paths = p_paths;
	batch.total = p_paths.size();
	batch.on_progress = p_on_progress;
	batch.on_complete = p_on_all_complete;
	active_batches[batch_id] = batch;

	for (int i = 0; i < p_paths.size(); i++) {
		const String &p = p_paths[i];
		Error err = request_load(p);
		if (err != OK) {
			_update_batches_for_path(p, Ref<Resource>(), true);
		} else if (active_requests.has(p)) {
			active_requests[p].batch_ids.push_back(batch_id);
		}
	}
	return batch_id;
}

void HybridAsyncLoader::cancel_load(const String &p_path) {
	active_requests.erase(p_path);
}

void HybridAsyncLoader::clear_all() {
	active_requests.clear();
	active_batches.clear();
}

float HybridAsyncLoader::get_progress(const String &p_path) const {
	if (!active_requests.has(p_path)) {
		return 1.0f;
	}
	return active_requests[p_path].progress;
}

float HybridAsyncLoader::get_batch_progress(int p_batch_id) const {
	if (!active_batches.has(p_batch_id)) {
		return 1.0f;
	}
	const BatchState &b = active_batches[p_batch_id];
	if (b.total <= 0) {
		return 1.0f;
	}
	float sum = float(b.completed + b.failed);
	for (int i = 0; i < b.paths.size(); i++) {
		const String &p = b.paths[i];
		if (active_requests.has(p)) {
			sum += active_requests[p].progress;
		}
	}
	return CLAMP(sum / float(b.total), 0.0f, 1.0f);
}

float HybridAsyncLoader::get_overall_progress() const {
	if (active_requests.is_empty()) {
		return 1.0f;
	}
	float sum = 0.0f;
	for (const KeyValue<String, PendingRequest> &E : active_requests) {
		sum += E.value.progress;
	}
	return CLAMP(sum / float(active_requests.size()), 0.0f, 1.0f);
}

void HybridAsyncLoader::_update_batches_for_path(const String &p_path, const Ref<Resource> &p_res, bool p_failed) {
	Vector<int> finished_batches;
	for (KeyValue<int, BatchState> &E : active_batches) {
		BatchState &b = E.value;
		bool belongs = false;
		for (int i = 0; i < b.paths.size(); i++) {
			if (b.paths[i] == p_path) {
				belongs = true;
				break;
			}
		}
		if (!belongs) {
			continue;
		}
		if (p_failed) {
			b.failed++;
		} else {
			b.completed++;
			b.results[p_path] = p_res;
		}
		float prog = CLAMP(float(b.completed + b.failed) / float(MAX(1, b.total)), 0.0f, 1.0f);
		if (b.on_progress.is_valid()) {
			b.on_progress.call(prog);
		}
		if (b.completed + b.failed >= b.total) {
			finished_batches.push_back(E.key);
		}
	}

	for (int i = 0; i < finished_batches.size(); i++) {
		int bid = finished_batches[i];
		BatchState finished = active_batches[bid];
		active_batches.erase(bid);
		if (finished.on_complete.is_valid()) {
			finished.on_complete.call(finished.results);
		}
	}
}

int HybridAsyncLoader::poll(float p_budget_ms) {
	if (active_requests.is_empty()) {
		return 0;
	}
	const float budget = (p_budget_ms > 0.0f) ? p_budget_ms : frame_budget_ms;
	const uint64_t start_us = OS::get_singleton()->get_ticks_usec();

	// 1. Kick off queued requests up to max_concurrent_requests by highest priority.
	int in_flight = 0;
	for (const KeyValue<String, PendingRequest> &E : active_requests) {
		if (E.value.requested) {
			in_flight++;
		}
	}

	while (in_flight < max_concurrent_requests) {
		String best_path;
		int best_prio = -2147483647;
		for (const KeyValue<String, PendingRequest> &E : active_requests) {
			if (!E.value.requested && E.value.priority >= best_prio) {
				best_prio = E.value.priority;
				best_path = E.key;
			}
		}
		if (best_path.is_empty()) {
			break;
		}
		PendingRequest &req = active_requests[best_path];
		Error err = ResourceLoader::load_threaded_request(req.path, req.type_hint, req.use_sub_threads, ResourceLoader::CACHE_MODE_REUSE);
		if (err == OK) {
			req.requested = true;
			in_flight++;
		} else {
			Vector<Callable> cbs = req.callbacks;
			active_requests.erase(best_path);
			emit_signal(SNAME("resource_failed"), best_path, int(err));
			for (int i = 0; i < cbs.size(); i++) {
				if (cbs[i].is_valid()) {
					cbs[i].call(Ref<Resource>(), best_path);
				}
			}
			_update_batches_for_path(best_path, Ref<Resource>(), true);
		}
	}

	// 2. Poll in-flight loads within frame budget.
	Vector<String> keys;
	for (const KeyValue<String, PendingRequest> &E : active_requests) {
		if (E.value.requested) {
			keys.push_back(E.key);
		}
	}

	int completed_this_frame = 0;
	for (int i = 0; i < keys.size(); i++) {
		const String &path = keys[i];
		if (!active_requests.has(path)) {
			continue;
		}

		float prog = 0.0f;
		ResourceLoader::ThreadLoadStatus status = ResourceLoader::load_threaded_get_status(path, &prog);
		active_requests[path].progress = prog;

		if (status == ResourceLoader::THREAD_LOAD_LOADED) {
			Error err = OK;
			Ref<Resource> res = ResourceLoader::load_threaded_get(path, &err);
			Vector<Callable> cbs = active_requests[path].callbacks;
			active_requests.erase(path);
			completed_this_frame++;

			if (err == OK && res.is_valid()) {
				emit_signal(SNAME("resource_loaded"), path, res);
				for (int j = 0; j < cbs.size(); j++) {
					if (cbs[j].is_valid()) {
						cbs[j].call(res, path);
					}
				}
				_update_batches_for_path(path, res, false);
			} else {
				emit_signal(SNAME("resource_failed"), path, int(err));
				for (int j = 0; j < cbs.size(); j++) {
					if (cbs[j].is_valid()) {
						cbs[j].call(Ref<Resource>(), path);
					}
				}
				_update_batches_for_path(path, Ref<Resource>(), true);
			}
		} else if (status == ResourceLoader::THREAD_LOAD_FAILED || status == ResourceLoader::THREAD_LOAD_INVALID_RESOURCE) {
			Vector<Callable> cbs = active_requests[path].callbacks;
			active_requests.erase(path);
			completed_this_frame++;
			emit_signal(SNAME("resource_failed"), path, int(ERR_CANT_OPEN));
			for (int j = 0; j < cbs.size(); j++) {
				if (cbs[j].is_valid()) {
					cbs[j].call(Ref<Resource>(), path);
				}
			}
			_update_batches_for_path(path, Ref<Resource>(), true);
		}

		double elapsed_ms = double(OS::get_singleton()->get_ticks_usec() - start_us) / 1000.0;
		if (elapsed_ms >= double(budget)) {
			break;
		}
	}

	emit_signal(SNAME("progress_changed"), get_overall_progress());
	return completed_this_frame;
}

void HybridAsyncLoader::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_frame_budget_ms", "budget_ms"), &HybridAsyncLoader::set_frame_budget_ms);
	ClassDB::bind_method(D_METHOD("get_frame_budget_ms"), &HybridAsyncLoader::get_frame_budget_ms);

	ClassDB::bind_method(D_METHOD("set_max_concurrent_requests", "max_requests"), &HybridAsyncLoader::set_max_concurrent_requests);
	ClassDB::bind_method(D_METHOD("get_max_concurrent_requests"), &HybridAsyncLoader::get_max_concurrent_requests);

	ClassDB::bind_method(D_METHOD("request_load", "path", "on_complete", "priority", "type_hint", "use_sub_threads"), &HybridAsyncLoader::request_load, DEFVAL(Callable()), DEFVAL(0), DEFVAL(""), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("request_batch", "paths", "on_progress", "on_all_complete"), &HybridAsyncLoader::request_batch, DEFVAL(Callable()), DEFVAL(Callable()));
	ClassDB::bind_method(D_METHOD("cancel_load", "path"), &HybridAsyncLoader::cancel_load);
	ClassDB::bind_method(D_METHOD("clear_all"), &HybridAsyncLoader::clear_all);

	ClassDB::bind_method(D_METHOD("get_progress", "path"), &HybridAsyncLoader::get_progress);
	ClassDB::bind_method(D_METHOD("get_batch_progress", "batch_id"), &HybridAsyncLoader::get_batch_progress);
	ClassDB::bind_method(D_METHOD("get_overall_progress"), &HybridAsyncLoader::get_overall_progress);
	ClassDB::bind_method(D_METHOD("is_loading"), &HybridAsyncLoader::is_loading);
	ClassDB::bind_method(D_METHOD("get_pending_count"), &HybridAsyncLoader::get_pending_count);
	ClassDB::bind_method(D_METHOD("poll", "budget_ms"), &HybridAsyncLoader::poll, DEFVAL(-1.0f));

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "frame_budget_ms", PROPERTY_HINT_RANGE, "0.25,16.0,0.25,suffix:ms"), "set_frame_budget_ms", "get_frame_budget_ms");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_concurrent_requests", PROPERTY_HINT_RANGE, "1,64,1"), "set_max_concurrent_requests", "get_max_concurrent_requests");

	ADD_SIGNAL(MethodInfo("resource_loaded", PropertyInfo(Variant::STRING, "path"), PropertyInfo(Variant::OBJECT, "resource", PROPERTY_HINT_RESOURCE_TYPE, "Resource")));
	ADD_SIGNAL(MethodInfo("resource_failed", PropertyInfo(Variant::STRING, "path"), PropertyInfo(Variant::INT, "error")));
	ADD_SIGNAL(MethodInfo("progress_changed", PropertyInfo(Variant::FLOAT, "overall_progress")));
}
