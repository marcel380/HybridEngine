/**************************************************************************/
/*  hybrid_async_pack_reader.h                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/object.h"
#include "core/os/mutex.h"
#include "core/templates/hash_map.h"
#include "core/variant/binder_common.h"
#include "core/variant/callable.h"
#include "core/variant/dictionary.h"

// T084: Asynchronous block-compressed pack reader/writer (Zstd with Deflate fallback) with priority queue on WorkerThreadPool.
class HybridAsyncPackReader : public Object {
	GDCLASS(HybridAsyncPackReader, Object);

public:
	enum Priority {
		PRIORITY_LOW = 0,
		PRIORITY_NORMAL = 1,
		PRIORITY_HIGH = 2,
	};

private:
	struct RequestState {
		int64_t id = 0;
		String path;
		Priority priority = PRIORITY_NORMAL;
		Callable callback;
		int64_t worker_task_id = -1;
		bool completed = false;
		bool callback_dispatched = false;
		Error status = OK;
		PackedByteArray data;
		String compression_used;
		int64_t read_usec = 0;
	};

	static inline HybridAsyncPackReader *singleton = nullptr;

	mutable Mutex mutex;
	int64_t next_request_id = 1;
	HashMap<int64_t, RequestState *> requests;

	static void _worker_read_entry(void *p_userdata);
	static Error _read_and_decompress_sync(const String &p_path, PackedByteArray &r_out, String &r_codec);

protected:
	static void _bind_methods();

public:
	static HybridAsyncPackReader *get_singleton() { return singleton; }

	static Error write_block_pack(const String &p_path, const PackedByteArray &p_data, int p_block_size = 65536, bool p_use_zstd = true);
	static PackedByteArray read_block_pack_sync(const String &p_path);

	int64_t request_read(const String &p_path, int p_priority = PRIORITY_NORMAL, const Callable &p_callback = Callable());
	bool is_request_completed(int64_t p_request_id) const;
	Error wait_request(int64_t p_request_id);
	Dictionary get_result(int64_t p_request_id, bool p_consume = true);
	int poll_completed();
	int get_pending_count() const;

	HybridAsyncPackReader();
	~HybridAsyncPackReader();
};

VARIANT_ENUM_CAST(HybridAsyncPackReader::Priority);
