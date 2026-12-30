/**************************************************************************/
/*  hybrid_frame_arena.h                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/object.h"
#include "core/os/mutex.h"
#include "core/variant/dictionary.h"

#include <cstddef>
#include <cstdint>

// T081: Linear double/triple-buffered per-frame arena allocator (zero malloc/new in hot paths).
class HybridFrameArena : public Object {
	GDCLASS(HybridFrameArena, Object);

public:
	static constexpr int MAX_BUFFERS = 3;
	static constexpr int64_t DEFAULT_BUFFER_CAPACITY = 2 * 1024 * 1024; // 2 MiB per ring buffer.

private:
	static inline HybridFrameArena *singleton = nullptr;

	mutable Mutex mutex;
	uint8_t *buffers[MAX_BUFFERS] = {};
	int buffer_count = 2;
	int active_buffer = 0;
	int64_t buffer_capacity = DEFAULT_BUFFER_CAPACITY;
	int64_t current_offset = 0;
	int64_t peak_used_bytes = 0;
	int64_t frame_allocation_count = 0;
	int64_t total_allocation_count = 0;
	int64_t overflow_count = 0;
	int64_t frame_index = 0;

	void _allocate_backing_unlocked();
	void _free_backing_unlocked();

protected:
	static void _bind_methods();

public:
	static HybridFrameArena *get_singleton() { return singleton; }

	// Hot-path C++ allocation API (returns nullptr only if arena capacity is exceeded).
	void *alloc(size_t p_bytes, size_t p_align = 16);

	template <typename T>
	T *alloc_array(size_t p_count) {
		return static_cast<T *>(alloc(sizeof(T) * p_count, alignof(T)));
	}

	// Script / telemetry API.
	int64_t allocate_bytes(int64_t p_bytes, int64_t p_align = 16);
	void begin_frame();
	void reset_all();

	void set_buffer_capacity_bytes(int64_t p_bytes);
	int64_t get_buffer_capacity_bytes() const;

	void set_buffer_count(int p_count);
	int get_buffer_count() const;

	int64_t get_used_bytes() const;
	int64_t get_peak_used_bytes() const;
	int64_t get_allocation_count() const;
	int64_t get_total_allocation_count() const;
	int64_t get_overflow_count() const;
	int get_active_buffer_index() const;
	Dictionary get_stats() const;

	HybridFrameArena();
	~HybridFrameArena();
};
