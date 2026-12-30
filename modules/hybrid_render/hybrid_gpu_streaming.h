/**************************************************************************/
/*  hybrid_gpu_streaming.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/math/aabb.h"
#include "core/object/object.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/callable.h"
#include "core/variant/dictionary.h"

class RenderingDevice;

// T003: Virtual Shadow Map Static Page Cache (invalidates only moved regions or sun delta above threshold).
class HybridShadowPageCache : public Object {
	GDCLASS(HybridShadowPageCache, Object);

private:
	struct ShadowPage {
		Vector2i coord;
		bool dirty = true;
		uint64_t last_baked_frame = 0;
		AABB world_bounds;
	};

	static inline HybridShadowPageCache *singleton = nullptr;

	int grid_dim = 8; // 8x8 virtual pages.
	float world_extent = 512.0f;
	float sun_angle_threshold_deg = 0.75f;
	Vector3 last_sun_dir = Vector3(0.0f, -1.0f, 0.0f);
	bool sun_initialized = false;
	uint64_t frame_counter = 0;
	int64_t total_pages_reused = 0;
	int64_t total_pages_rebaked = 0;
	LocalVector<ShadowPage> pages;

	void _rebuild_grid();

protected:
	static void _bind_methods();

public:
	static HybridShadowPageCache *get_singleton() { return singleton; }

	void configure(int p_grid_dim, float p_world_extent, float p_sun_angle_threshold_deg = 0.75f);
	int update_sun_direction(const Vector3 &p_sun_dir);
	int notify_object_moved(const AABB &p_world_bounds);
	void invalidate_all();
	Dictionary step_frame(int p_max_rebakes_per_frame = 4);
	Dictionary get_stats() const;

	HybridShadowPageCache();
	~HybridShadowPageCache();
};

// T004: Streaming Virtual Texture Manager with Page Table & Strict VRAM Budget (<= 5.5 GB default on RX 580 8 GB).
class HybridVirtualTextureManager : public Object {
	GDCLASS(HybridVirtualTextureManager, Object);

private:
	struct VirtualTextureEntry {
		StringName id;
		int width = 1024;
		int height = 1024;
		int mip_count = 10;
		int bytes_per_pixel = 1; // BC7 = 1 byte/px.
		int tile_size = 128;
	};

	struct ResidentTile {
		StringName texture_id;
		int mip_level = 0;
		int tile_index = 0;
		int64_t size_bytes = 0;
		uint64_t last_used_frame = 0;
	};

	static inline HybridVirtualTextureManager *singleton = nullptr;

	double vram_budget_mb = 5632.0; // <= 5.5 GiB safe ceiling on 8 GB RX 580.
	int64_t resident_bytes = 0;
	uint64_t frame_counter = 0;
	int64_t total_hits = 0;
	int64_t total_misses = 0;
	int64_t total_evictions = 0;

	HashMap<StringName, VirtualTextureEntry> textures;
	HashMap<String, ResidentTile> page_table;

	static String _tile_key(const StringName &p_id, int p_mip, int p_tile);
	int _evict_until_fits(int64_t p_needed_bytes);

protected:
	static void _bind_methods();

public:
	static HybridVirtualTextureManager *get_singleton() { return singleton; }

	void set_vram_budget_mb(double p_mb);
	double get_vram_budget_mb() const { return vram_budget_mb; }

	void register_texture(const StringName &p_id, int p_width, int p_height, int p_mip_count = 10, int p_bytes_per_pixel = 1, int p_tile_size = 128);
	void unregister_texture(const StringName &p_id);
	Dictionary request_tiles(const StringName &p_id, int p_mip_level, int p_tile_count);
	int evict_lru_to_budget();
	void clear_cache();

	double get_resident_mb() const { return double(resident_bytes) / (1024.0 * 1024.0); }
	Dictionary get_page_table_stats() const;

	HybridVirtualTextureManager();
	~HybridVirtualTextureManager();
};

// T005: Async Compute Pass Scheduler for Volumetric Clouds & Post-FX over RenderingDevice (with transparent fallback).
class HybridAsyncComputeScheduler : public Object {
	GDCLASS(HybridAsyncComputeScheduler, Object);

private:
	struct ComputePassJob {
		StringName name;
		String glsl_source;
		PackedByteArray payload;
		Vector3i workgroups = Vector3i(1, 1, 1);
		Callable fallback_callable;
	};

	static inline HybridAsyncComputeScheduler *singleton = nullptr;

	LocalVector<ComputePassJob> queue;
	RenderingDevice *local_rd = nullptr;
	bool rd_checked = false;
	bool gpu_queue_ready = false;
	bool dedicated_async_queue = false;
	int64_t total_dispatches = 0;

	void _ensure_rd();
	void _cleanup_rd();

protected:
	static void _bind_methods();

public:
	static HybridAsyncComputeScheduler *get_singleton() { return singleton; }

	bool has_dedicated_async_queue() const;
	bool is_gpu_compute_ready();

	void enqueue_compute_pass(const StringName &p_name, const String &p_glsl_source, const PackedByteArray &p_payload, const Vector3i &p_workgroups = Vector3i(1, 1, 1), const Callable &p_fallback = Callable());
	void clear_queue();
	int get_queued_count() const { return int(queue.size()); }
	Dictionary execute_queued_passes();

	HybridAsyncComputeScheduler();
	~HybridAsyncComputeScheduler();
};
