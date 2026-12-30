/**************************************************************************/
/*  hybrid_async_loader.h                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/io/resource.h"
#include "core/object/object.h"
#include "core/templates/hash_map.h"
#include "core/variant/callable.h"
#include "core/variant/dictionary.h"

class HybridAsyncLoader : public Object {
	GDCLASS(HybridAsyncLoader, Object);

private:
	struct PendingRequest {
		String path;
		String type_hint;
		int priority = 0;
		bool use_sub_threads = false;
		bool requested = false;
		float progress = 0.0f;
		Vector<Callable> callbacks;
		Vector<int> batch_ids;
	};

	struct BatchState {
		int id = 0;
		PackedStringArray paths;
		int total = 0;
		int completed = 0;
		int failed = 0;
		Dictionary results;
		Callable on_progress;
		Callable on_complete;
	};

	static inline HybridAsyncLoader *singleton = nullptr;

	HashMap<String, PendingRequest> active_requests;
	HashMap<int, BatchState> active_batches;
	int next_batch_id = 1;
	float frame_budget_ms = 2.5f;
	int max_concurrent_requests = 6;
	bool tree_connected = false;

	void _ensure_connected();
	void _on_process_frame();
	void _update_batches_for_path(const String &p_path, const Ref<Resource> &p_res, bool p_failed);

protected:
	static void _bind_methods();

public:
	static HybridAsyncLoader *get_singleton() { return singleton; }

	void _on_deferred_init();
	void _disconnect_signals();

	void set_frame_budget_ms(float p_ms);
	float get_frame_budget_ms() const { return frame_budget_ms; }

	void set_max_concurrent_requests(int p_max);
	int get_max_concurrent_requests() const { return max_concurrent_requests; }

	Error request_load(const String &p_path, const Callable &p_on_complete = Callable(), int p_priority = 0, const String &p_type_hint = "", bool p_use_sub_threads = false);
	int request_batch(const PackedStringArray &p_paths, const Callable &p_on_progress = Callable(), const Callable &p_on_all_complete = Callable());
	void cancel_load(const String &p_path);
	void clear_all();

	float get_progress(const String &p_path) const;
	float get_batch_progress(int p_batch_id) const;
	float get_overall_progress() const;
	bool is_loading() const { return !active_requests.is_empty(); }
	int get_pending_count() const { return active_requests.size(); }

	int poll(float p_budget_ms = -1.0f);

	HybridAsyncLoader();
	~HybridAsyncLoader();
};
