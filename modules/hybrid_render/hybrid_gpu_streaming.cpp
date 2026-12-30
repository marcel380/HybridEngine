/**************************************************************************/
/*  hybrid_gpu_streaming.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_gpu_streaming.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_server.h"

#include <cmath>

// ======================== HybridShadowPageCache (T003) ========================

HybridShadowPageCache::HybridShadowPageCache() {
	if (!singleton) {
		singleton = this;
	}
	_rebuild_grid();
}

HybridShadowPageCache::~HybridShadowPageCache() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridShadowPageCache::_rebuild_grid() {
	pages.clear();
	float cell = world_extent / float(MAX(1, grid_dim));
	float half = world_extent * 0.5f;
	for (int z = 0; z < grid_dim; z++) {
		for (int x = 0; x < grid_dim; x++) {
			ShadowPage p;
			p.coord = Vector2i(x, z);
			p.dirty = true;
			p.world_bounds = AABB(Vector3(-half + float(x) * cell, -1000.0f, -half + float(z) * cell), Vector3(cell, 2000.0f, cell));
			pages.push_back(p);
		}
	}
}

void HybridShadowPageCache::configure(int p_grid_dim, float p_world_extent, float p_sun_angle_threshold_deg) {
	grid_dim = CLAMP(p_grid_dim, 2, 32);
	world_extent = MAX(32.0f, p_world_extent);
	sun_angle_threshold_deg = CLAMP(p_sun_angle_threshold_deg, 0.05f, 15.0f);
	sun_initialized = false;
	_rebuild_grid();
}

int HybridShadowPageCache::update_sun_direction(const Vector3 &p_sun_dir) {
	Vector3 n = p_sun_dir.length_squared() > real_t(1e-6) ? p_sun_dir.normalized() : Vector3(0, -1, 0);
	if (!sun_initialized) {
		last_sun_dir = n;
		sun_initialized = true;
		return 0;
	}
	float dot_v = CLAMP(float(last_sun_dir.dot(n)), -1.0f, 1.0f);
	float delta_deg = Math::rad_to_deg(std::acos(dot_v));
	if (delta_deg >= sun_angle_threshold_deg) {
		last_sun_dir = n;
		invalidate_all();
		return int(pages.size());
	}
	return 0;
}

int HybridShadowPageCache::notify_object_moved(const AABB &p_world_bounds) {
	int invalidated = 0;
	for (uint32_t i = 0; i < pages.size(); i++) {
		if (pages[i].world_bounds.intersects(p_world_bounds)) {
			if (!pages[i].dirty) {
				pages[i].dirty = true;
				invalidated++;
			}
		}
	}
	return invalidated;
}

void HybridShadowPageCache::invalidate_all() {
	for (uint32_t i = 0; i < pages.size(); i++) {
		pages[i].dirty = true;
	}
}

Dictionary HybridShadowPageCache::step_frame(int p_max_rebakes_per_frame) {
	frame_counter++;
	int budget = CLAMP(p_max_rebakes_per_frame, 1, 64);
	int rebaked = 0;
	int reused = 0;
	int dirty_rem = 0;

	for (uint32_t i = 0; i < pages.size(); i++) {
		if (pages[i].dirty) {
			if (rebaked < budget) {
				pages[i].dirty = false;
				pages[i].last_baked_frame = frame_counter;
				rebaked++;
			} else {
				dirty_rem++;
			}
		} else {
			reused++;
		}
	}
	total_pages_reused += reused;
	total_pages_rebaked += rebaked;

	Dictionary d;
	d["pages_reused"] = reused;
	d["pages_rebaked"] = rebaked;
	d["dirty_remaining"] = dirty_rem;
	d["total_pages"] = int(pages.size());
	d["cache_hit_ratio_pct"] = !pages.is_empty() ? (double(reused) / double(pages.size())) * 100.0 : 0.0;
	return d;
}

Dictionary HybridShadowPageCache::get_stats() const {
	int dirty = 0;
	for (uint32_t i = 0; i < pages.size(); i++) {
		if (pages[i].dirty) {
			dirty++;
		}
	}
	int64_t denom = MAX(int64_t(1), total_pages_reused + total_pages_rebaked);
	Dictionary d;
	d["grid_dim"] = grid_dim;
	d["total_pages"] = int(pages.size());
	d["dirty_pages"] = dirty;
	d["total_reused"] = total_pages_reused;
	d["total_rebaked"] = total_pages_rebaked;
	d["cumulative_hit_ratio_pct"] = (double(total_pages_reused) / double(denom)) * 100.0;
	return d;
}

void HybridShadowPageCache::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure", "grid_dim", "world_extent", "sun_angle_threshold_deg"), &HybridShadowPageCache::configure, DEFVAL(0.75f));
	ClassDB::bind_method(D_METHOD("update_sun_direction", "sun_dir"), &HybridShadowPageCache::update_sun_direction);
	ClassDB::bind_method(D_METHOD("notify_object_moved", "world_bounds"), &HybridShadowPageCache::notify_object_moved);
	ClassDB::bind_method(D_METHOD("invalidate_all"), &HybridShadowPageCache::invalidate_all);
	ClassDB::bind_method(D_METHOD("step_frame", "max_rebakes_per_frame"), &HybridShadowPageCache::step_frame, DEFVAL(4));
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridShadowPageCache::get_stats);
}

// ======================== HybridVirtualTextureManager (T004) ========================

HybridVirtualTextureManager::HybridVirtualTextureManager() {
	if (!singleton) {
		singleton = this;
	}
}

HybridVirtualTextureManager::~HybridVirtualTextureManager() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

String HybridVirtualTextureManager::_tile_key(const StringName &p_id, int p_mip, int p_tile) {
	return vformat("%s:%d:%d", String(p_id), p_mip, p_tile);
}

void HybridVirtualTextureManager::set_vram_budget_mb(double p_mb) {
	vram_budget_mb = CLAMP(p_mb, 1.0, 24576.0);
	evict_lru_to_budget();
}

void HybridVirtualTextureManager::register_texture(const StringName &p_id, int p_width, int p_height, int p_mip_count, int p_bytes_per_pixel, int p_tile_size) {
	ERR_FAIL_COND(p_id == StringName());
	VirtualTextureEntry e;
	e.id = p_id;
	e.width = MAX(16, p_width);
	e.height = MAX(16, p_height);
	e.mip_count = CLAMP(p_mip_count, 1, 16);
	e.bytes_per_pixel = CLAMP(p_bytes_per_pixel, 1, 16);
	e.tile_size = CLAMP(p_tile_size, 32, 512);
	textures[p_id] = e;
}

void HybridVirtualTextureManager::unregister_texture(const StringName &p_id) {
	textures.erase(p_id);
	Vector<String> to_remove;
	for (const KeyValue<String, ResidentTile> &kv : page_table) {
		if (kv.value.texture_id == p_id) {
			to_remove.push_back(kv.key);
		}
	}
	for (int i = 0; i < to_remove.size(); i++) {
		resident_bytes = MAX(int64_t(0), resident_bytes - page_table[to_remove[i]].size_bytes);
		page_table.erase(to_remove[i]);
	}
}

int HybridVirtualTextureManager::_evict_until_fits(int64_t p_needed_bytes) {
	int64_t budget_bytes = int64_t(vram_budget_mb * 1024.0 * 1024.0);
	int evicted = 0;
	while (!page_table.is_empty() && (resident_bytes + p_needed_bytes > budget_bytes)) {
		String oldest_key;
		uint64_t oldest_frame = UINT64_MAX;
		for (const KeyValue<String, ResidentTile> &kv : page_table) {
			if (kv.value.last_used_frame < oldest_frame) {
				oldest_frame = kv.value.last_used_frame;
				oldest_key = kv.key;
			}
		}
		if (oldest_key.is_empty()) {
			break;
		}
		resident_bytes = MAX(int64_t(0), resident_bytes - page_table[oldest_key].size_bytes);
		page_table.erase(oldest_key);
		evicted++;
		total_evictions++;
	}
	return evicted;
}

Dictionary HybridVirtualTextureManager::request_tiles(const StringName &p_id, int p_mip_level, int p_tile_count) {
	Dictionary out;
	const VirtualTextureEntry *tex = textures.getptr(p_id);
	if (!tex) {
		out["ok"] = false;
		out["error"] = "Texture not registered.";
		return out;
	}
	frame_counter++;
	int mip = CLAMP(p_mip_level, 0, tex->mip_count - 1);
	int count = CLAMP(p_tile_count, 1, 4096);
	int64_t tile_bytes = int64_t(tex->tile_size) * int64_t(tex->tile_size) * int64_t(tex->bytes_per_pixel);

	int hits = 0;
	int misses = 0;
	int evicted = 0;
	for (int t = 0; t < count; t++) {
		String key = _tile_key(p_id, mip, t);
		if (ResidentTile *existing = page_table.getptr(key)) {
			existing->last_used_frame = frame_counter;
			hits++;
			total_hits++;
		} else {
			evicted += _evict_until_fits(tile_bytes);
			int64_t budget_bytes = int64_t(vram_budget_mb * 1024.0 * 1024.0);
			if (resident_bytes + tile_bytes <= budget_bytes) {
				ResidentTile rt;
				rt.texture_id = p_id;
				rt.mip_level = mip;
				rt.tile_index = t;
				rt.size_bytes = tile_bytes;
				rt.last_used_frame = frame_counter;
				page_table[key] = rt;
				resident_bytes += tile_bytes;
			}
			misses++;
			total_misses++;
		}
	}

	out["ok"] = true;
	out["hits"] = hits;
	out["misses"] = misses;
	out["evicted"] = evicted;
	out["resident_mb"] = get_resident_mb();
	out["budget_mb"] = vram_budget_mb;
	out["within_budget"] = (get_resident_mb() <= vram_budget_mb + 0.001);
	return out;
}

int HybridVirtualTextureManager::evict_lru_to_budget() {
	return _evict_until_fits(0);
}

void HybridVirtualTextureManager::clear_cache() {
	page_table.clear();
	resident_bytes = 0;
}

Dictionary HybridVirtualTextureManager::get_page_table_stats() const {
	int64_t reqs = MAX(int64_t(1), total_hits + total_misses);
	Dictionary d;
	d["registered_textures"] = int(textures.size());
	d["resident_tiles"] = int(page_table.size());
	d["resident_mb"] = get_resident_mb();
	d["budget_mb"] = vram_budget_mb;
	d["within_budget"] = (get_resident_mb() <= vram_budget_mb + 0.001);
	d["total_hits"] = total_hits;
	d["total_misses"] = total_misses;
	d["total_evictions"] = total_evictions;
	d["hit_rate_pct"] = (double(total_hits) / double(reqs)) * 100.0;
	return d;
}

void HybridVirtualTextureManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_vram_budget_mb", "mb"), &HybridVirtualTextureManager::set_vram_budget_mb);
	ClassDB::bind_method(D_METHOD("get_vram_budget_mb"), &HybridVirtualTextureManager::get_vram_budget_mb);
	ClassDB::bind_method(D_METHOD("register_texture", "id", "width", "height", "mip_count", "bytes_per_pixel", "tile_size"), &HybridVirtualTextureManager::register_texture, DEFVAL(10), DEFVAL(1), DEFVAL(128));
	ClassDB::bind_method(D_METHOD("unregister_texture", "id"), &HybridVirtualTextureManager::unregister_texture);
	ClassDB::bind_method(D_METHOD("request_tiles", "id", "mip_level", "tile_count"), &HybridVirtualTextureManager::request_tiles);
	ClassDB::bind_method(D_METHOD("evict_lru_to_budget"), &HybridVirtualTextureManager::evict_lru_to_budget);
	ClassDB::bind_method(D_METHOD("clear_cache"), &HybridVirtualTextureManager::clear_cache);
	ClassDB::bind_method(D_METHOD("get_resident_mb"), &HybridVirtualTextureManager::get_resident_mb);
	ClassDB::bind_method(D_METHOD("get_page_table_stats"), &HybridVirtualTextureManager::get_page_table_stats);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "vram_budget_mb", PROPERTY_HINT_RANGE, "16.0,24576.0,64.0,suffix:MB"), "set_vram_budget_mb", "get_vram_budget_mb");
}

// ======================== HybridAsyncComputeScheduler (T005) ========================

HybridAsyncComputeScheduler::HybridAsyncComputeScheduler() {
	if (!singleton) {
		singleton = this;
	}
}

HybridAsyncComputeScheduler::~HybridAsyncComputeScheduler() {
	_cleanup_rd();
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridAsyncComputeScheduler::_cleanup_rd() {
	if (local_rd) {
		memdelete(local_rd);
		local_rd = nullptr;
	}
	gpu_queue_ready = false;
	dedicated_async_queue = false;
}

void HybridAsyncComputeScheduler::_ensure_rd() {
	if (rd_checked) {
		return;
	}
	rd_checked = true;
	if (!RenderingServer::get_singleton()) {
		return;
	}
	local_rd = RenderingServer::get_singleton()->create_local_rendering_device();
	if (local_rd) {
		gpu_queue_ready = true;
		// Godot's local RenderingDevice submits on a separate Vulkan device queue context.
		dedicated_async_queue = false;
	}
}

bool HybridAsyncComputeScheduler::has_dedicated_async_queue() const {
	return dedicated_async_queue;
}

bool HybridAsyncComputeScheduler::is_gpu_compute_ready() {
	_ensure_rd();
	return gpu_queue_ready;
}

void HybridAsyncComputeScheduler::enqueue_compute_pass(const StringName &p_name, const String &p_glsl_source, const PackedByteArray &p_payload, const Vector3i &p_workgroups, const Callable &p_fallback) {
	ComputePassJob job;
	job.name = p_name;
	job.glsl_source = p_glsl_source;
	job.payload = p_payload;
	job.workgroups = Vector3i(MAX(1, p_workgroups.x), MAX(1, p_workgroups.y), MAX(1, p_workgroups.z));
	job.fallback_callable = p_fallback;
	queue.push_back(job);
}

void HybridAsyncComputeScheduler::clear_queue() {
	queue.clear();
}

Dictionary HybridAsyncComputeScheduler::execute_queued_passes() {
	_ensure_rd();
	Time *time = Time::get_singleton();
	uint64_t wall_t0 = time ? time->get_ticks_usec() : 0;

	Array pass_reports;
	int gpu_executed = 0;
	int fallback_executed = 0;

	for (uint32_t i = 0; i < queue.size(); i++) {
		const ComputePassJob &job = queue[i];
		uint64_t t0 = time ? time->get_ticks_usec() : 0;
		bool ran_gpu = false;
		PackedByteArray out_bytes;

		if (gpu_queue_ready && local_rd && !job.glsl_source.is_empty()) {
			String err;
			Vector<uint8_t> spirv = local_rd->shader_compile_spirv_from_source(
					RenderingDevice::SHADER_STAGE_COMPUTE,
					job.glsl_source,
					RenderingDevice::SHADER_LANGUAGE_GLSL,
					&err,
					true);
			if (!spirv.is_empty() && err.is_empty()) {
				RenderingDevice::ShaderStageSPIRVData st;
				st.shader_stage = RenderingDevice::SHADER_STAGE_COMPUTE;
				st.spirv = spirv;
				Vector<RenderingDevice::ShaderStageSPIRVData> stages;
				stages.push_back(st);

				RID sh = local_rd->shader_create_from_spirv(stages, String(job.name));
				RID pipe = sh.is_valid() ? local_rd->compute_pipeline_create(sh) : RID();
				if (pipe.is_valid()) {
					Vector<uint8_t> buf_in = job.payload;
					if (buf_in.is_empty()) {
						buf_in.resize(16);
					}
					RID ssbo = local_rd->storage_buffer_create(uint32_t(buf_in.size()), buf_in);
					RenderingDevice::Uniform u;
					u.uniform_type = RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER;
					u.binding = 0;
					u.append_id(ssbo);
					Vector<RenderingDevice::Uniform> us;
					us.push_back(u);
					RID uset = local_rd->uniform_set_create(us, sh, 0);

					RenderingDevice::ComputeListID cl = local_rd->compute_list_begin();
					local_rd->compute_list_bind_compute_pipeline(cl, pipe);
					local_rd->compute_list_bind_uniform_set(cl, uset, 0);
					local_rd->compute_list_dispatch(cl, uint32_t(job.workgroups.x), uint32_t(job.workgroups.y), uint32_t(job.workgroups.z));
					local_rd->compute_list_end();

					local_rd->submit();
					local_rd->sync();
					out_bytes = local_rd->buffer_get_data(ssbo);

					local_rd->free_rid(uset);
					local_rd->free_rid(ssbo);
					local_rd->free_rid(pipe);
					local_rd->free_rid(sh);
					ran_gpu = true;
					gpu_executed++;
				} else if (sh.is_valid()) {
					local_rd->free_rid(sh);
				}
			}
		}

		if (!ran_gpu) {
			if (job.fallback_callable.is_valid()) {
				job.fallback_callable.call(job.payload);
			}
			fallback_executed++;
		}

		uint64_t t1 = time ? time->get_ticks_usec() : t0;
		Dictionary rep;
		rep["name"] = String(job.name);
		rep["ran_on_gpu"] = ran_gpu;
		rep["elapsed_usec"] = int64_t((t1 >= t0) ? (t1 - t0) : 0);
		rep["output_bytes"] = out_bytes;
		pass_reports.push_back(rep);
		total_dispatches++;
	}

	queue.clear();
	uint64_t wall_t1 = time ? time->get_ticks_usec() : wall_t0;

	Dictionary out;
	out["gpu_executed"] = gpu_executed;
	out["fallback_executed"] = fallback_executed;
	out["dedicated_async_queue"] = dedicated_async_queue;
	out["total_usec"] = int64_t((wall_t1 >= wall_t0) ? (wall_t1 - wall_t0) : 0);
	out["passes"] = pass_reports;
	return out;
}

void HybridAsyncComputeScheduler::_bind_methods() {
	ClassDB::bind_method(D_METHOD("has_dedicated_async_queue"), &HybridAsyncComputeScheduler::has_dedicated_async_queue);
	ClassDB::bind_method(D_METHOD("is_gpu_compute_ready"), &HybridAsyncComputeScheduler::is_gpu_compute_ready);
	ClassDB::bind_method(D_METHOD("enqueue_compute_pass", "name", "glsl_source", "payload", "workgroups", "fallback"), &HybridAsyncComputeScheduler::enqueue_compute_pass, DEFVAL(Vector3i(1, 1, 1)), DEFVAL(Callable()));
	ClassDB::bind_method(D_METHOD("clear_queue"), &HybridAsyncComputeScheduler::clear_queue);
	ClassDB::bind_method(D_METHOD("get_queued_count"), &HybridAsyncComputeScheduler::get_queued_count);
	ClassDB::bind_method(D_METHOD("execute_queued_passes"), &HybridAsyncComputeScheduler::execute_queued_passes);
}
