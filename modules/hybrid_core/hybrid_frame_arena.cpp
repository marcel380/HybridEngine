/**************************************************************************/
/*  hybrid_frame_arena.cpp                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_frame_arena.h"

#include "hybrid_profile_macros.h"

#include "core/object/class_db.h"
#include "core/os/memory.h"

HybridFrameArena::HybridFrameArena() {
	if (!singleton) {
		singleton = this;
	}
	MutexLock lock(mutex);
	_allocate_backing_unlocked();
}

HybridFrameArena::~HybridFrameArena() {
	{
		MutexLock lock(mutex);
		_free_backing_unlocked();
	}
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridFrameArena::_allocate_backing_unlocked() {
	_free_backing_unlocked();
	for (int i = 0; i < buffer_count; i++) {
		buffers[i] = static_cast<uint8_t *>(memalloc(size_t(buffer_capacity)));
	}
	active_buffer = 0;
	current_offset = 0;
	frame_allocation_count = 0;
}

void HybridFrameArena::_free_backing_unlocked() {
	for (int i = 0; i < MAX_BUFFERS; i++) {
		if (buffers[i]) {
			memfree(buffers[i]);
			buffers[i] = nullptr;
		}
	}
}

void *HybridFrameArena::alloc(size_t p_bytes, size_t p_align) {
	if (p_bytes == 0) {
		return nullptr;
	}
	size_t align = (p_align == 0 || (p_align & (p_align - 1)) != 0) ? 16 : p_align;

	MutexLock lock(mutex);
	if (!buffers[active_buffer]) {
		_allocate_backing_unlocked();
	}
	size_t aligned_offset = (size_t(current_offset) + (align - 1)) & ~(align - 1);
	if (aligned_offset + p_bytes > size_t(buffer_capacity)) {
		overflow_count++;
		return nullptr;
	}
	void *ptr = buffers[active_buffer] + aligned_offset;
	current_offset = int64_t(aligned_offset + p_bytes);
	if (current_offset > peak_used_bytes) {
		peak_used_bytes = current_offset;
	}
	frame_allocation_count++;
	total_allocation_count++;
	return ptr;
}

int64_t HybridFrameArena::allocate_bytes(int64_t p_bytes, int64_t p_align) {
	ERR_FAIL_COND_V(p_bytes <= 0, -1);
	size_t align = (p_align <= 0) ? 16 : size_t(p_align);
	MutexLock lock(mutex);
	if (!buffers[active_buffer]) {
		_allocate_backing_unlocked();
	}
	if ((align & (align - 1)) != 0) {
		align = 16;
	}
	size_t aligned_offset = (size_t(current_offset) + (align - 1)) & ~(align - 1);
	if (aligned_offset + size_t(p_bytes) > size_t(buffer_capacity)) {
		overflow_count++;
		return -1;
	}
	current_offset = int64_t(aligned_offset + size_t(p_bytes));
	if (current_offset > peak_used_bytes) {
		peak_used_bytes = current_offset;
	}
	frame_allocation_count++;
	total_allocation_count++;
	return int64_t(aligned_offset);
}

void HybridFrameArena::begin_frame() {
	HYBRID_FRAME_MARK;
	MutexLock lock(mutex);
	active_buffer = (active_buffer + 1) % buffer_count;
	current_offset = 0;
	frame_allocation_count = 0;
	frame_index++;
}

void HybridFrameArena::reset_all() {
	MutexLock lock(mutex);
	active_buffer = 0;
	current_offset = 0;
	peak_used_bytes = 0;
	frame_allocation_count = 0;
	overflow_count = 0;
}

void HybridFrameArena::set_buffer_capacity_bytes(int64_t p_bytes) {
	int64_t clamped = CLAMP(p_bytes, int64_t(4096), int64_t(256LL * 1024LL * 1024LL));
	MutexLock lock(mutex);
	if (clamped == buffer_capacity) {
		return;
	}
	buffer_capacity = clamped;
	_allocate_backing_unlocked();
}

int64_t HybridFrameArena::get_buffer_capacity_bytes() const {
	MutexLock lock(mutex);
	return buffer_capacity;
}

void HybridFrameArena::set_buffer_count(int p_count) {
	int clamped = CLAMP(p_count, 2, MAX_BUFFERS);
	MutexLock lock(mutex);
	if (clamped == buffer_count) {
		return;
	}
	buffer_count = clamped;
	_allocate_backing_unlocked();
}

int HybridFrameArena::get_buffer_count() const {
	MutexLock lock(mutex);
	return buffer_count;
}

int64_t HybridFrameArena::get_used_bytes() const {
	MutexLock lock(mutex);
	return current_offset;
}

int64_t HybridFrameArena::get_peak_used_bytes() const {
	MutexLock lock(mutex);
	return peak_used_bytes;
}

int64_t HybridFrameArena::get_allocation_count() const {
	MutexLock lock(mutex);
	return frame_allocation_count;
}

int64_t HybridFrameArena::get_total_allocation_count() const {
	MutexLock lock(mutex);
	return total_allocation_count;
}

int64_t HybridFrameArena::get_overflow_count() const {
	MutexLock lock(mutex);
	return overflow_count;
}

int HybridFrameArena::get_active_buffer_index() const {
	MutexLock lock(mutex);
	return active_buffer;
}

Dictionary HybridFrameArena::get_stats() const {
	MutexLock lock(mutex);
	Dictionary d;
	d["buffer_count"] = buffer_count;
	d["active_buffer"] = active_buffer;
	d["capacity_bytes"] = buffer_capacity;
	d["total_backing_bytes"] = buffer_capacity * int64_t(buffer_count);
	d["used_bytes"] = current_offset;
	d["peak_used_bytes"] = peak_used_bytes;
	d["frame_allocations"] = frame_allocation_count;
	d["total_allocations"] = total_allocation_count;
	d["overflow_count"] = overflow_count;
	d["frame_index"] = frame_index;
	d["utilization_pct"] = buffer_capacity > 0 ? (double(current_offset) / double(buffer_capacity)) * 100.0 : 0.0;
	return d;
}

void HybridFrameArena::_bind_methods() {
	ClassDB::bind_method(D_METHOD("allocate_bytes", "bytes", "align"), &HybridFrameArena::allocate_bytes, DEFVAL(int64_t(16)));
	ClassDB::bind_method(D_METHOD("begin_frame"), &HybridFrameArena::begin_frame);
	ClassDB::bind_method(D_METHOD("reset_all"), &HybridFrameArena::reset_all);
	ClassDB::bind_method(D_METHOD("set_buffer_capacity_bytes", "bytes"), &HybridFrameArena::set_buffer_capacity_bytes);
	ClassDB::bind_method(D_METHOD("get_buffer_capacity_bytes"), &HybridFrameArena::get_buffer_capacity_bytes);
	ClassDB::bind_method(D_METHOD("set_buffer_count", "count"), &HybridFrameArena::set_buffer_count);
	ClassDB::bind_method(D_METHOD("get_buffer_count"), &HybridFrameArena::get_buffer_count);
	ClassDB::bind_method(D_METHOD("get_used_bytes"), &HybridFrameArena::get_used_bytes);
	ClassDB::bind_method(D_METHOD("get_peak_used_bytes"), &HybridFrameArena::get_peak_used_bytes);
	ClassDB::bind_method(D_METHOD("get_allocation_count"), &HybridFrameArena::get_allocation_count);
	ClassDB::bind_method(D_METHOD("get_total_allocation_count"), &HybridFrameArena::get_total_allocation_count);
	ClassDB::bind_method(D_METHOD("get_overflow_count"), &HybridFrameArena::get_overflow_count);
	ClassDB::bind_method(D_METHOD("get_active_buffer_index"), &HybridFrameArena::get_active_buffer_index);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridFrameArena::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "buffer_capacity_bytes"), "set_buffer_capacity_bytes", "get_buffer_capacity_bytes");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "buffer_count", PROPERTY_HINT_RANGE, "2,3,1"), "set_buffer_count", "get_buffer_count");
}
