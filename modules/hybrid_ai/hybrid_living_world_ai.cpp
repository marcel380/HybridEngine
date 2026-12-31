/**************************************************************************/
/*  hybrid_living_world_ai.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_living_world_ai.h"

#include "core/io/json.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"

#include <algorithm>
#include <queue>
#include <unordered_map>
#include <vector>

#ifndef _3D_DISABLED
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

// ============================================================================
// T051: HybridNavTileCache3D
// ============================================================================

HybridNavTileCache3D::HybridNavTileCache3D() {
	_allocate_grid();
}

HybridNavTileCache3D::~HybridNavTileCache3D() {
	wait_all_tiles();
}

void HybridNavTileCache3D::_allocate_grid() {
	tiles.clear();
	const int total = grid_tiles_x * grid_tiles_z;
	tiles.resize(total);
	const int cell_count = cells_per_tile * cells_per_tile;
	for (int tz = 0; tz < grid_tiles_z; tz++) {
		for (int tx = 0; tx < grid_tiles_x; tx++) {
			NavTile &t = tiles[tz * grid_tiles_x + tx];
			t.tx = tx;
			t.tz = tz;
			t.dirty = false;
			t.version = 0;
			t.walkable.resize(cell_count);
			for (int c = 0; c < cell_count; c++) {
				t.walkable[c] = 1;
			}
		}
	}
}

void HybridNavTileCache3D::configure_grid(real_t p_tile_size_m, int p_cells_per_tile, int p_tiles_x, int p_tiles_z, const Vector3 &p_origin) {
	wait_all_tiles();
	MutexLock lock(cache_mutex);
	tile_size_m = MAX(real_t(1.0), p_tile_size_m);
	cells_per_tile = CLAMP(p_cells_per_tile, 2, 64);
	grid_tiles_x = CLAMP(p_tiles_x, 1, 128);
	grid_tiles_z = CLAMP(p_tiles_z, 1, 128);
	grid_origin = p_origin;
	obstacles.clear();
	total_rebuilt_tiles = 0;
	_allocate_grid();
}

void HybridNavTileCache3D::_mark_aabb_dirty(const AABB &p_aabb) {
	const Vector3 mn = p_aabb.position - grid_origin;
	const Vector3 mx = (p_aabb.position + p_aabb.size) - grid_origin;
	const int tx0 = CLAMP(int(Math::floor(mn.x / tile_size_m)), 0, grid_tiles_x - 1);
	const int tx1 = CLAMP(int(Math::floor(mx.x / tile_size_m)), 0, grid_tiles_x - 1);
	const int tz0 = CLAMP(int(Math::floor(mn.z / tile_size_m)), 0, grid_tiles_z - 1);
	const int tz1 = CLAMP(int(Math::floor(mx.z / tile_size_m)), 0, grid_tiles_z - 1);
	for (int tz = tz0; tz <= tz1; tz++) {
		for (int tx = tx0; tx <= tx1; tx++) {
			tiles[tz * grid_tiles_x + tx].dirty = true;
		}
	}
}

int HybridNavTileCache3D::add_obstacle(const AABB &p_bounds, int p_custom_id) {
	wait_all_tiles();
	int id = p_custom_id >= 0 ? p_custom_id : next_obstacle_id++;
	if (id >= next_obstacle_id) {
		next_obstacle_id = id + 1;
	}
	{
		MutexLock lock(cache_mutex);
		if (obstacles.has(id)) {
			_mark_aabb_dirty(obstacles[id]);
		}
		obstacles[id] = p_bounds;
		_mark_aabb_dirty(p_bounds);
	}
	if (auto_rebuild) {
		rebuild_dirty_tiles_async();
	}
	return id;
}

bool HybridNavTileCache3D::remove_obstacle(int p_obstacle_id) {
	wait_all_tiles();
	bool removed = false;
	{
		MutexLock lock(cache_mutex);
		if (obstacles.has(p_obstacle_id)) {
			_mark_aabb_dirty(obstacles[p_obstacle_id]);
			obstacles.erase(p_obstacle_id);
			removed = true;
		}
	}
	if (removed && auto_rebuild) {
		rebuild_dirty_tiles_async();
	}
	return removed;
}

void HybridNavTileCache3D::clear_obstacles() {
	wait_all_tiles();
	{
		MutexLock lock(cache_mutex);
		for (const KeyValue<int, AABB> &kv : obstacles) {
			_mark_aabb_dirty(kv.value);
		}
		obstacles.clear();
	}
	if (auto_rebuild) {
		rebuild_dirty_tiles_async();
	}
}

int HybridNavTileCache3D::on_destructible_fractured(Node3D *p_destructible, const AABB &p_fallback_bounds) {
	wait_all_tiles();
	AABB region = p_fallback_bounds;
	if (region.size == Vector3() && p_destructible) {
		Vector3 p = p_destructible->is_inside_tree() ? p_destructible->get_global_position() : p_destructible->get_position();
		region = AABB(p - Vector3(2.0, 2.0, 2.0), Vector3(4.0, 4.0, 4.0));
	}
	Vector<int> to_remove;
	{
		MutexLock lock(cache_mutex);
		for (const KeyValue<int, AABB> &kv : obstacles) {
			if (kv.value.intersects(region)) {
				to_remove.push_back(kv.key);
			}
		}
		for (int i = 0; i < to_remove.size(); i++) {
			_mark_aabb_dirty(obstacles[to_remove[i]]);
			obstacles.erase(to_remove[i]);
		}
		_mark_aabb_dirty(region);
	}
	if (auto_rebuild) {
		rebuild_dirty_tiles_async();
	}
	return to_remove.size();
}

void HybridNavTileCache3D::_rebuild_tile_worker(void *p_userdata, uint32_t p_index) {
	RebuildJobCtx *ctx = static_cast<RebuildJobCtx *>(p_userdata);
	HybridNavTileCache3D *self = ctx->self;
	const int tile_idx = ctx->tile_indices[int(p_index)];
	NavTile &tile = self->tiles[tile_idx];

	const real_t cell_size = self->tile_size_m / real_t(self->cells_per_tile);
	const real_t tile_x0 = self->grid_origin.x + real_t(tile.tx) * self->tile_size_m;
	const real_t tile_z0 = self->grid_origin.z + real_t(tile.tz) * self->tile_size_m;

	const AABB tile_bounds(Vector3(tile_x0, -1e6, tile_z0), Vector3(self->tile_size_m, 2e6, self->tile_size_m));
	LocalVector<AABB> local_obs;
	for (int i = 0; i < ctx->obstacle_snapshot.size(); i++) {
		if (ctx->obstacle_snapshot[i].intersects(tile_bounds)) {
			local_obs.push_back(ctx->obstacle_snapshot[i]);
		}
	}

	const int N = self->cells_per_tile;
	for (int cz = 0; cz < N; cz++) {
		const real_t wz = tile_z0 + (real_t(cz) + real_t(0.5)) * cell_size;
		for (int cx = 0; cx < N; cx++) {
			const real_t wx = tile_x0 + (real_t(cx) + real_t(0.5)) * cell_size;
			uint8_t open = 1;
			for (uint32_t k = 0; k < local_obs.size(); k++) {
				const AABB &b = local_obs[k];
				if (wx >= b.position.x && wx <= b.position.x + b.size.x &&
						wz >= b.position.z && wz <= b.position.z + b.size.z) {
					open = 0;
					break;
				}
			}
			tile.walkable[cz * N + cx] = open;
		}
	}
	tile.dirty = false;
	tile.version++;
}

int HybridNavTileCache3D::rebuild_dirty_tiles_async() {
	wait_all_tiles();
	MutexLock lock(cache_mutex);
	active_ctx.self = this;
	active_ctx.tile_indices.clear();
	active_ctx.obstacle_snapshot.clear();

	for (uint32_t i = 0; i < tiles.size(); i++) {
		if (tiles[i].dirty) {
			active_ctx.tile_indices.push_back(int(i));
		}
	}
	if (active_ctx.tile_indices.is_empty()) {
		return 0;
	}
	for (const KeyValue<int, AABB> &kv : obstacles) {
		active_ctx.obstacle_snapshot.push_back(kv.value);
	}

	active_start_usec = Time::get_singleton()->get_ticks_usec();
	WorkerThreadPool *wtp = WorkerThreadPool::get_singleton();
	if (wtp && active_ctx.tile_indices.size() > 1) {
		active_group_id = wtp->add_native_group_task(&HybridNavTileCache3D::_rebuild_tile_worker, &active_ctx, active_ctx.tile_indices.size(), -1, false, "HybridNavTileRebuild");
	} else {
		for (int i = 0; i < active_ctx.tile_indices.size(); i++) {
			_rebuild_tile_worker(&active_ctx, uint32_t(i));
		}
		last_rebuild_ms = double(Time::get_singleton()->get_ticks_usec() - active_start_usec) * 0.001;
		total_rebuilt_tiles += active_ctx.tile_indices.size();
	}
	return active_ctx.tile_indices.size();
}

void HybridNavTileCache3D::wait_all_tiles() {
	if (active_group_id != WorkerThreadPool::INVALID_TASK_ID) {
		WorkerThreadPool *wtp = WorkerThreadPool::get_singleton();
		if (wtp) {
			wtp->wait_for_group_task_completion(active_group_id);
		}
		active_group_id = WorkerThreadPool::INVALID_TASK_ID;
		last_rebuild_ms = double(Time::get_singleton()->get_ticks_usec() - active_start_usec) * 0.001;
		total_rebuilt_tiles += active_ctx.tile_indices.size();
	}
}

bool HybridNavTileCache3D::is_point_walkable(const Vector3 &p_world_pos) const {
	MutexLock lock(cache_mutex);
	const Vector3 rel = p_world_pos - grid_origin;
	const int tx = int(Math::floor(rel.x / tile_size_m));
	const int tz = int(Math::floor(rel.z / tile_size_m));
	if (tx < 0 || tx >= grid_tiles_x || tz < 0 || tz >= grid_tiles_z) {
		return false;
	}
	const real_t cell_size = tile_size_m / real_t(cells_per_tile);
	const int cx = CLAMP(int(Math::floor((rel.x - real_t(tx) * tile_size_m) / cell_size)), 0, cells_per_tile - 1);
	const int cz = CLAMP(int(Math::floor((rel.z - real_t(tz) * tile_size_m) / cell_size)), 0, cells_per_tile - 1);
	return tiles[tz * grid_tiles_x + tx].walkable[cz * cells_per_tile + cx] != 0;
}

int HybridNavTileCache3D::get_dirty_tile_count() const {
	MutexLock lock(cache_mutex);
	int d = 0;
	for (uint32_t i = 0; i < tiles.size(); i++) {
		if (tiles[i].dirty) {
			d++;
		}
	}
	return d;
}

int HybridNavTileCache3D::get_obstacle_count() const {
	MutexLock lock(cache_mutex);
	return obstacles.size();
}

Dictionary HybridNavTileCache3D::get_stats() const {
	Dictionary d;
	d["tiles_total"] = int(tiles.size());
	d["dirty_tiles"] = get_dirty_tile_count();
	d["obstacles"] = get_obstacle_count();
	d["rebuilt_tiles_total"] = total_rebuilt_tiles;
	d["last_rebuild_ms"] = last_rebuild_ms;
	return d;
}

void HybridNavTileCache3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure_grid", "tile_size_m", "cells_per_tile", "tiles_x", "tiles_z", "origin"), &HybridNavTileCache3D::configure_grid, DEFVAL(8.0), DEFVAL(8), DEFVAL(16), DEFVAL(16), DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("set_auto_rebuild", "auto_rebuild"), &HybridNavTileCache3D::set_auto_rebuild);
	ClassDB::bind_method(D_METHOD("is_auto_rebuild"), &HybridNavTileCache3D::is_auto_rebuild);
	ClassDB::bind_method(D_METHOD("add_obstacle", "bounds", "custom_id"), &HybridNavTileCache3D::add_obstacle, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("remove_obstacle", "obstacle_id"), &HybridNavTileCache3D::remove_obstacle);
	ClassDB::bind_method(D_METHOD("clear_obstacles"), &HybridNavTileCache3D::clear_obstacles);
	ClassDB::bind_method(D_METHOD("on_destructible_fractured", "destructible", "fallback_bounds"), &HybridNavTileCache3D::on_destructible_fractured, DEFVAL(AABB()));
	ClassDB::bind_method(D_METHOD("rebuild_dirty_tiles_async"), &HybridNavTileCache3D::rebuild_dirty_tiles_async);
	ClassDB::bind_method(D_METHOD("wait_all_tiles"), &HybridNavTileCache3D::wait_all_tiles);
	ClassDB::bind_method(D_METHOD("is_point_walkable", "world_pos"), &HybridNavTileCache3D::is_point_walkable);
	ClassDB::bind_method(D_METHOD("get_dirty_tile_count"), &HybridNavTileCache3D::get_dirty_tile_count);
	ClassDB::bind_method(D_METHOD("get_obstacle_count"), &HybridNavTileCache3D::get_obstacle_count);
	ClassDB::bind_method(D_METHOD("get_rebuilt_tile_count"), &HybridNavTileCache3D::get_rebuilt_tile_count);
	ClassDB::bind_method(D_METHOD("get_last_rebuild_ms"), &HybridNavTileCache3D::get_last_rebuild_ms);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridNavTileCache3D::get_stats);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_rebuild"), "set_auto_rebuild", "is_auto_rebuild");
}

// ============================================================================
// T052: HybridOffscreenNPCSim
// ============================================================================

void HybridOffscreenNPCSim::clear_npcs() {
	npcs.clear();
	id_to_index.clear();
	materialized_count = 0;
}

int HybridOffscreenNPCSim::register_npc(const String &p_name, const Vector3 &p_home, const Vector3 &p_work, const Vector3 &p_shelter, const StringName &p_faction, float p_work_start, float p_work_end) {
	OffscreenNPC n;
	n.id = next_npc_id++;
	n.name = p_name;
	n.faction = p_faction;
	n.home_pos = p_home;
	n.work_pos = p_work;
	n.shelter_pos = p_shelter;
	n.current_pos = p_home;
	n.work_start_hour = CLAMP(p_work_start, 0.0f, 24.0f);
	n.work_end_hour = CLAMP(p_work_end, 0.0f, 24.0f);
	n.activity = SNAME("Rest");
	const uint32_t idx = npcs.size();
	npcs.push_back(n);
	id_to_index[n.id] = idx;
	return n.id;
}

int HybridOffscreenNPCSim::populate_town(int p_count, const Vector3 &p_center, real_t p_radius) {
	const int n = CLAMP(p_count, 1, 10000);
	const real_t rad = MAX(real_t(5.0), p_radius);
	for (int i = 0; i < n; i++) {
		const real_t angle = real_t(i) * real_t(2.399963229728653); // Golden angle distribution.
		const real_t dist = rad * Math::sqrt(real_t(i + 1) / real_t(n));
		const Vector3 home = p_center + Vector3(Math::cos(angle) * dist, 0.0, Math::sin(angle) * dist);
		const Vector3 work = p_center + Vector3(Math::cos(angle + real_t(1.2)) * dist * real_t(0.5), 0.0, Math::sin(angle + real_t(1.2)) * dist * real_t(0.5));
		const Vector3 shelter = home;
		register_npc(vformat("Citizen_%d", i), home, work, shelter, SNAME("Townsfolk"), 8.0f, 18.0f);
	}
	return n;
}

void HybridOffscreenNPCSim::set_materialization_radii(real_t p_materialize_r, real_t p_dematerialize_r) {
	materialize_radius = MAX(real_t(1.0), p_materialize_r);
	dematerialize_radius = MAX(materialize_radius + real_t(2.0), p_dematerialize_r);
}

Dictionary HybridOffscreenNPCSim::update_simulation(float p_delta, const Vector3 &p_player_pos, float p_hour_24, bool p_is_raining) {
	const uint64_t t0 = Time::get_singleton()->get_ticks_usec();
	const float dt = CLAMP(p_delta, 0.001f, 1.0f);
	const real_t mat_r2 = materialize_radius * materialize_radius;
	const real_t demat_r2 = dematerialize_radius * dematerialize_radius;

	int newly_materialized = 0;
	int newly_dematerialized = 0;
	int active_mat = 0;

	for (uint32_t i = 0; i < npcs.size(); i++) {
		OffscreenNPC &n = npcs[i];
		Vector3 target = n.home_pos;
		if (p_is_raining) {
			target = n.shelter_pos;
			n.activity = SNAME("SeekShelter");
		} else if (p_hour_24 >= n.work_start_hour && p_hour_24 < n.work_end_hour) {
			target = n.work_pos;
			n.activity = SNAME("Work");
		} else {
			target = n.home_pos;
			n.activity = SNAME("Rest");
		}

		Vector3 to_target = target - n.current_pos;
		to_target.y = 0.0;
		const real_t dist = to_target.length();
		const real_t step = real_t(n.move_speed * dt);
		if (dist > step && dist > real_t(1e-4)) {
			n.current_pos += (to_target / dist) * step;
		} else {
			n.current_pos = target;
		}

		const real_t player_d2 = n.current_pos.distance_squared_to(p_player_pos);
		if (!n.materialized && player_d2 <= mat_r2) {
			n.materialized = true;
			newly_materialized++;
			emit_signal("npc_materialized", n.id, n.current_pos, n.activity);
		} else if (n.materialized && player_d2 > demat_r2) {
			n.materialized = false;
			newly_dematerialized++;
			emit_signal("npc_dematerialized", n.id, n.current_pos);
		}
		if (n.materialized) {
			active_mat++;
		}
	}

	materialized_count = active_mat;
	last_update_ms = double(Time::get_singleton()->get_ticks_usec() - t0) * 0.001;

	Dictionary d;
	d["npc_count"] = int(npcs.size());
	d["materialized_count"] = materialized_count;
	d["newly_materialized"] = newly_materialized;
	d["newly_dematerialized"] = newly_dematerialized;
	d["update_ms"] = last_update_ms;
	return d;
}

Dictionary HybridOffscreenNPCSim::get_npc_state(int p_id) const {
	Dictionary d;
	const uint32_t *idx = id_to_index.getptr(p_id);
	if (!idx) {
		return d;
	}
	const OffscreenNPC &n = npcs[*idx];
	d["id"] = n.id;
	d["name"] = n.name;
	d["faction"] = n.faction;
	d["position"] = n.current_pos;
	d["activity"] = n.activity;
	d["materialized"] = n.materialized;
	return d;
}

PackedInt32Array HybridOffscreenNPCSim::get_materialized_ids() const {
	PackedInt32Array out;
	for (uint32_t i = 0; i < npcs.size(); i++) {
		if (npcs[i].materialized) {
			out.push_back(npcs[i].id);
		}
	}
	return out;
}

Dictionary HybridOffscreenNPCSim::get_stats() const {
	Dictionary d;
	d["npc_count"] = int(npcs.size());
	d["materialized_count"] = materialized_count;
	d["offscreen_count"] = int(npcs.size()) - materialized_count;
	d["last_update_ms"] = last_update_ms;
	return d;
}

void HybridOffscreenNPCSim::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear_npcs"), &HybridOffscreenNPCSim::clear_npcs);
	ClassDB::bind_method(D_METHOD("register_npc", "name", "home", "work", "shelter", "faction", "work_start", "work_end"), &HybridOffscreenNPCSim::register_npc, DEFVAL(SNAME("Townsfolk")), DEFVAL(8.0f), DEFVAL(18.0f));
	ClassDB::bind_method(D_METHOD("populate_town", "count", "center", "radius"), &HybridOffscreenNPCSim::populate_town, DEFVAL(Vector3()), DEFVAL(120.0));
	ClassDB::bind_method(D_METHOD("set_materialization_radii", "materialize_r", "dematerialize_r"), &HybridOffscreenNPCSim::set_materialization_radii);
	ClassDB::bind_method(D_METHOD("get_materialize_radius"), &HybridOffscreenNPCSim::get_materialize_radius);
	ClassDB::bind_method(D_METHOD("get_dematerialize_radius"), &HybridOffscreenNPCSim::get_dematerialize_radius);
	ClassDB::bind_method(D_METHOD("update_simulation", "delta", "player_pos", "hour_24", "is_raining"), &HybridOffscreenNPCSim::update_simulation, DEFVAL(12.0f), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_npc_state", "id"), &HybridOffscreenNPCSim::get_npc_state);
	ClassDB::bind_method(D_METHOD("get_materialized_ids"), &HybridOffscreenNPCSim::get_materialized_ids);
	ClassDB::bind_method(D_METHOD("get_npc_count"), &HybridOffscreenNPCSim::get_npc_count);
	ClassDB::bind_method(D_METHOD("get_materialized_count"), &HybridOffscreenNPCSim::get_materialized_count);
	ClassDB::bind_method(D_METHOD("get_last_update_ms"), &HybridOffscreenNPCSim::get_last_update_ms);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridOffscreenNPCSim::get_stats);

	ADD_SIGNAL(MethodInfo("npc_materialized", PropertyInfo(Variant::INT, "npc_id"), PropertyInfo(Variant::VECTOR3, "position"), PropertyInfo(Variant::STRING_NAME, "activity")));
	ADD_SIGNAL(MethodInfo("npc_dematerialized", PropertyInfo(Variant::INT, "npc_id"), PropertyInfo(Variant::VECTOR3, "position")));
}

// ============================================================================
// T053: HybridEQS
// ============================================================================

bool HybridEQS::_segment_intersects_aabb(const Vector3 &p_a, const Vector3 &p_b, const AABB &p_box) {
	const Vector3 dir = p_b - p_a;
	real_t tmin = 0.0;
	real_t tmax = 1.0;
	const Vector3 bmin = p_box.position;
	const Vector3 bmax = p_box.position + p_box.size;
	for (int axis = 0; axis < 3; axis++) {
		if (Math::abs(dir[axis]) < real_t(1e-7)) {
			if (p_a[axis] < bmin[axis] || p_a[axis] > bmax[axis]) {
				return false;
			}
		} else {
			real_t inv_d = real_t(1.0) / dir[axis];
			real_t t1 = (bmin[axis] - p_a[axis]) * inv_d;
			real_t t2 = (bmax[axis] - p_a[axis]) * inv_d;
			if (t1 > t2) {
				real_t tmp = t1;
				t1 = t2;
				t2 = tmp;
			}
			tmin = MAX(tmin, t1);
			tmax = MIN(tmax, t2);
			if (tmin > tmax) {
				return false;
			}
		}
	}
	return true;
}

bool HybridEQS::_is_occluded(const Vector3 &p_from, const Vector3 &p_to, const Vector<AABB> &p_obstacles, Node3D *p_world_node) {
	for (int i = 0; i < p_obstacles.size(); i++) {
		if (_segment_intersects_aabb(p_from, p_to, p_obstacles[i])) {
			return true;
		}
	}
	if (p_world_node && p_world_node->is_inside_tree()) {
		Ref<World3D> w3d = p_world_node->get_world_3d();
		if (w3d.is_valid()) {
			PhysicsDirectSpaceState3D *space = w3d->get_direct_space_state();
			if (space) {
				PS3DT::RayParameters rp;
				rp.from = p_from;
				rp.to = p_to;
				PS3DT::RayResult rr;
				if (space->intersect_ray(rp, rr)) {
					return true;
				}
			}
		}
	}
	return false;
}

PackedVector3Array HybridEQS::generate_ring_points(const Vector3 &p_center, real_t p_inner_radius, real_t p_outer_radius, int p_rings, int p_points_per_ring) const {
	PackedVector3Array pts;
	const int rings = CLAMP(p_rings, 1, 32);
	const int per_ring = CLAMP(p_points_per_ring, 3, 128);
	const real_t r0 = MAX(real_t(0.1), p_inner_radius);
	const real_t r1 = MAX(r0, p_outer_radius);
	for (int r = 0; r < rings; r++) {
		const real_t t = rings > 1 ? real_t(r) / real_t(rings - 1) : real_t(1.0);
		const real_t rad = Math::lerp(r0, r1, t);
		for (int i = 0; i < per_ring; i++) {
			const real_t a = real_t(i) * real_t(Math::TAU) / real_t(per_ring);
			pts.push_back(p_center + Vector3(Math::cos(a) * rad, 0.0, Math::sin(a) * rad));
		}
	}
	return pts;
}

PackedVector3Array HybridEQS::generate_grid_points(const Vector3 &p_center, real_t p_half_extent, real_t p_step) const {
	PackedVector3Array pts;
	const real_t step = MAX(real_t(0.5), p_step);
	const real_t ext = MAX(step, p_half_extent);
	for (real_t z = -ext; z <= ext + real_t(0.001); z += step) {
		for (real_t x = -ext; x <= ext + real_t(0.001); x += step) {
			pts.push_back(p_center + Vector3(x, 0.0, z));
		}
	}
	return pts;
}

PackedVector3Array HybridEQS::generate_cover_points(const Vector3 &p_threat_pos, const TypedArray<AABB> &p_obstacles, real_t p_offset_from_wall) const {
	PackedVector3Array pts;
	const real_t off = MAX(real_t(0.3), p_offset_from_wall);
	for (int i = 0; i < p_obstacles.size(); i++) {
		const AABB b = p_obstacles[i];
		const Vector3 center = b.position + b.size * real_t(0.5);
		Vector3 away = center - p_threat_pos;
		away.y = 0.0;
		if (away.length_squared() < real_t(1e-4)) {
			away = Vector3(0, 0, 1);
		} else {
			away.normalize();
		}
		const Vector3 half = b.size * real_t(0.5);
		const Vector3 cover_spot = Vector3(
				center.x + away.x * (half.x + off),
				b.position.y,
				center.z + away.z * (half.z + off));
		pts.push_back(cover_spot);
	}
	return pts;
}

Dictionary HybridEQS::evaluate_points(const PackedVector3Array &p_candidates, const Vector3 &p_querier_pos, const Vector3 &p_threat_pos, const Dictionary &p_config, const TypedArray<AABB> &p_obstacles, Node3D *p_world_node) const {
	const uint64_t t0 = Time::get_singleton()->get_ticks_usec();
	const real_t optimal_dist = real_t(double(p_config.get("optimal_distance", 10.0)));
	const real_t dist_w = real_t(double(p_config.get("distance_weight", 1.0)));
	const real_t cover_w = real_t(double(p_config.get("cover_weight", 3.0)));
	const real_t los_w = real_t(double(p_config.get("los_weight", 0.0)));
	const real_t height_w = real_t(double(p_config.get("height_weight", 0.3)));
	const real_t querier_w = real_t(double(p_config.get("querier_proximity_weight", 0.4)));
	const real_t eye_h = real_t(double(p_config.get("eye_height", 1.3)));

	Vector<AABB> obs_vec;
	obs_vec.resize(p_obstacles.size());
	for (int i = 0; i < p_obstacles.size(); i++) {
		obs_vec.write[i] = p_obstacles[i];
	}

	struct ScoredPt {
		int idx = -1;
		Vector3 pos;
		real_t score = -1e9;
		bool has_cover = false;
	};
	std::vector<ScoredPt> scored;
	scored.reserve(size_t(p_candidates.size()));

	const Vector3 threat_eye = p_threat_pos + Vector3(0.0, eye_h, 0.0);

	for (int i = 0; i < p_candidates.size(); i++) {
		const Vector3 pt = p_candidates[i];
		const Vector3 pt_eye = pt + Vector3(0.0, eye_h, 0.0);
		const bool occluded = _is_occluded(pt_eye, threat_eye, obs_vec, p_world_node);

		const real_t dist_threat = pt.distance_to(p_threat_pos);
		const real_t dist_err = Math::abs(dist_threat - optimal_dist);
		const real_t dist_score = real_t(1.0) / (real_t(1.0) + dist_err * real_t(0.15));

		const real_t dist_querier = pt.distance_to(p_querier_pos);
		const real_t prox_score = real_t(1.0) / (real_t(1.0) + dist_querier * real_t(0.1));

		const real_t height_adv = CLAMP((pt.y - p_threat_pos.y) * real_t(0.2) + real_t(0.5), real_t(0.0), real_t(1.0));
		const real_t cover_score = occluded ? real_t(1.0) : real_t(0.0);
		const real_t los_score = occluded ? real_t(0.0) : real_t(1.0);

		const real_t total = dist_score * dist_w + cover_score * cover_w + los_score * los_w + height_adv * height_w + prox_score * querier_w;
		ScoredPt sp;
		sp.idx = i;
		sp.pos = pt;
		sp.score = total;
		sp.has_cover = occluded;
		scored.push_back(sp);
	}

	std::sort(scored.begin(), scored.end(), [](const ScoredPt &a, const ScoredPt &b) {
		return a.score > b.score;
	});

	Array out_list;
	for (size_t i = 0; i < scored.size(); i++) {
		Dictionary item;
		item["index"] = scored[i].idx;
		item["point"] = scored[i].pos;
		item["score"] = double(scored[i].score);
		item["has_cover"] = scored[i].has_cover;
		out_list.push_back(item);
	}

	Dictionary result;
	result["evaluated_count"] = int(scored.size());
	result["query_ms"] = double(Time::get_singleton()->get_ticks_usec() - t0) * 0.001;
	result["scored_points"] = out_list;
	if (!scored.empty()) {
		result["best_index"] = scored[0].idx;
		result["best_point"] = scored[0].pos;
		result["best_score"] = double(scored[0].score);
		result["best_has_cover"] = scored[0].has_cover;
	} else {
		result["best_index"] = -1;
		result["best_point"] = p_querier_pos;
		result["best_score"] = 0.0;
		result["best_has_cover"] = false;
	}
	return result;
}

void HybridEQS::_bind_methods() {
	ClassDB::bind_method(D_METHOD("generate_ring_points", "center", "inner_radius", "outer_radius", "rings", "points_per_ring"), &HybridEQS::generate_ring_points, DEFVAL(2.0), DEFVAL(14.0), DEFVAL(3), DEFVAL(12));
	ClassDB::bind_method(D_METHOD("generate_grid_points", "center", "half_extent", "step"), &HybridEQS::generate_grid_points, DEFVAL(12.0), DEFVAL(3.0));
	ClassDB::bind_method(D_METHOD("generate_cover_points", "threat_pos", "obstacles", "offset_from_wall"), &HybridEQS::generate_cover_points, DEFVAL(1.2));
	ClassDB::bind_method(D_METHOD("evaluate_points", "candidates", "querier_pos", "threat_pos", "config", "obstacles", "world_node"), &HybridEQS::evaluate_points, DEFVAL(Dictionary()), DEFVAL(TypedArray<AABB>()), DEFVAL(Variant()));
}

// ============================================================================
// T054: HybridSmartObject3D
// ============================================================================

HybridSmartObject3D::HybridSmartObject3D() {
	configure_slots(2, SNAME("Sit"), 1.2);
}

void HybridSmartObject3D::configure_slots(int p_slot_count, const StringName &p_activity_tag, real_t p_radius) {
	MutexLock lock(slot_mutex);
	activity_tag = p_activity_tag;
	const int n = CLAMP(p_slot_count, 1, 32);
	const real_t rad = MAX(real_t(0.2), p_radius);
	slots.clear();
	slots.resize(n);
	for (int i = 0; i < n; i++) {
		const real_t a = real_t(i) * real_t(Math::TAU) / real_t(n);
		slots[i].local_offset = Vector3(Math::cos(a) * rad, 0.0, Math::sin(a) * rad);
		slots[i].facing_yaw = float(a + real_t(Math::PI));
		slots[i].reserved_by_npc = -1;
	}
}

int HybridSmartObject3D::try_reserve(int p_npc_id, int p_preferred_slot) {
	if (p_npc_id < 0) {
		return -1;
	}
	MutexLock lock(slot_mutex);
	// Prevent duplicate reservation by the same NPC.
	for (uint32_t i = 0; i < slots.size(); i++) {
		if (slots[i].reserved_by_npc == p_npc_id) {
			return int(i);
		}
	}
	if (p_preferred_slot >= 0 && p_preferred_slot < int(slots.size())) {
		if (slots[p_preferred_slot].reserved_by_npc < 0) {
			slots[p_preferred_slot].reserved_by_npc = p_npc_id;
			return p_preferred_slot;
		}
	}
	for (uint32_t i = 0; i < slots.size(); i++) {
		if (slots[i].reserved_by_npc < 0) {
			slots[i].reserved_by_npc = p_npc_id;
			return int(i);
		}
	}
	return -1;
}

bool HybridSmartObject3D::release(int p_npc_id) {
	MutexLock lock(slot_mutex);
	for (uint32_t i = 0; i < slots.size(); i++) {
		if (slots[i].reserved_by_npc == p_npc_id) {
			slots[i].reserved_by_npc = -1;
			return true;
		}
	}
	return false;
}

bool HybridSmartObject3D::release_slot(int p_slot_index) {
	MutexLock lock(slot_mutex);
	if (p_slot_index < 0 || p_slot_index >= int(slots.size())) {
		return false;
	}
	if (slots[p_slot_index].reserved_by_npc < 0) {
		return false;
	}
	slots[p_slot_index].reserved_by_npc = -1;
	return true;
}

void HybridSmartObject3D::release_all() {
	MutexLock lock(slot_mutex);
	for (uint32_t i = 0; i < slots.size(); i++) {
		slots[i].reserved_by_npc = -1;
	}
}

int HybridSmartObject3D::get_slot_count() const {
	MutexLock lock(slot_mutex);
	return int(slots.size());
}

int HybridSmartObject3D::get_available_slot_count() const {
	MutexLock lock(slot_mutex);
	int avail = 0;
	for (uint32_t i = 0; i < slots.size(); i++) {
		if (slots[i].reserved_by_npc < 0) {
			avail++;
		}
	}
	return avail;
}

int HybridSmartObject3D::get_reserved_npc(int p_slot_index) const {
	MutexLock lock(slot_mutex);
	if (p_slot_index < 0 || p_slot_index >= int(slots.size())) {
		return -1;
	}
	return slots[p_slot_index].reserved_by_npc;
}

bool HybridSmartObject3D::is_npc_reserved(int p_npc_id) const {
	MutexLock lock(slot_mutex);
	for (uint32_t i = 0; i < slots.size(); i++) {
		if (slots[i].reserved_by_npc == p_npc_id) {
			return true;
		}
	}
	return false;
}

Vector3 HybridSmartObject3D::get_slot_world_position(int p_slot_index) const {
	Vector3 local;
	{
		MutexLock lock(slot_mutex);
		if (p_slot_index < 0 || p_slot_index >= int(slots.size())) {
			return Vector3();
		}
		local = slots[p_slot_index].local_offset;
	}
	return is_inside_tree() ? get_global_transform().xform(local) : (get_position() + local);
}

void HybridSmartObject3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure_slots", "slot_count", "activity_tag", "radius"), &HybridSmartObject3D::configure_slots, DEFVAL(SNAME("Sit")), DEFVAL(1.2));
	ClassDB::bind_method(D_METHOD("set_activity_tag", "tag"), &HybridSmartObject3D::set_activity_tag);
	ClassDB::bind_method(D_METHOD("get_activity_tag"), &HybridSmartObject3D::get_activity_tag);
	ClassDB::bind_method(D_METHOD("try_reserve", "npc_id", "preferred_slot"), &HybridSmartObject3D::try_reserve, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("release", "npc_id"), &HybridSmartObject3D::release);
	ClassDB::bind_method(D_METHOD("release_slot", "slot_index"), &HybridSmartObject3D::release_slot);
	ClassDB::bind_method(D_METHOD("release_all"), &HybridSmartObject3D::release_all);
	ClassDB::bind_method(D_METHOD("get_slot_count"), &HybridSmartObject3D::get_slot_count);
	ClassDB::bind_method(D_METHOD("get_available_slot_count"), &HybridSmartObject3D::get_available_slot_count);
	ClassDB::bind_method(D_METHOD("get_reserved_npc", "slot_index"), &HybridSmartObject3D::get_reserved_npc);
	ClassDB::bind_method(D_METHOD("is_npc_reserved", "npc_id"), &HybridSmartObject3D::is_npc_reserved);
	ClassDB::bind_method(D_METHOD("get_slot_world_position", "slot_index"), &HybridSmartObject3D::get_slot_world_position);
	ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "activity_tag"), "set_activity_tag", "get_activity_tag");
}

// ============================================================================
// T055: HybridHPAStar
// ============================================================================

void HybridHPAStar::clear() {
	portals.clear();
	region_to_portals.clear();
}

int HybridHPAStar::_region_id_for_pos(const Vector3 &p_pos) const {
	const Vector3 rel = p_pos - world_origin;
	const int rx = CLAMP(int(Math::floor(rel.x / region_size_m)), 0, regions_per_side - 1);
	const int rz = CLAMP(int(Math::floor(rel.z / region_size_m)), 0, regions_per_side - 1);
	return rz * regions_per_side + rx;
}

int HybridHPAStar::add_portal(const Vector3 &p_position, int p_region_a, int p_region_b) {
	Portal p;
	p.id = int(portals.size());
	p.position = p_position;
	p.region_a = p_region_a;
	p.region_b = p_region_b;
	portals.push_back(p);
	if (p_region_a >= 0) {
		region_to_portals[p_region_a].push_back(p.id);
	}
	if (p_region_b >= 0 && p_region_b != p_region_a) {
		region_to_portals[p_region_b].push_back(p.id);
	}
	return p.id;
}

void HybridHPAStar::connect_portals(int p_portal_a, int p_portal_b, real_t p_cost) {
	if (p_portal_a < 0 || p_portal_a >= int(portals.size()) || p_portal_b < 0 || p_portal_b >= int(portals.size()) || p_portal_a == p_portal_b) {
		return;
	}
	const real_t cost = p_cost > real_t(0.0) ? p_cost : portals[p_portal_a].position.distance_to(portals[p_portal_b].position);
	portals[p_portal_a].edges.push_back({ p_portal_b, cost });
	portals[p_portal_b].edges.push_back({ p_portal_a, cost });
}

Dictionary HybridHPAStar::build_grid_regions(real_t p_world_size_m, real_t p_region_size_m, const TypedArray<AABB> &p_blocked_regions, const Vector3 &p_origin) {
	clear();
	world_size_m = MAX(real_t(64.0), p_world_size_m);
	region_size_m = MAX(real_t(16.0), p_region_size_m);
	regions_per_side = CLAMP(int(Math::ceil(world_size_m / region_size_m)), 2, 64);
	world_origin = p_origin;

	const int total_regions = regions_per_side * regions_per_side;
	LocalVector<uint8_t> blocked;
	blocked.resize(total_regions);
	for (int i = 0; i < total_regions; i++) {
		blocked[i] = 0;
	}
	for (int rz = 0; rz < regions_per_side; rz++) {
		for (int rx = 0; rx < regions_per_side; rx++) {
			const AABB rbox(world_origin + Vector3(real_t(rx) * region_size_m, -1000.0, real_t(rz) * region_size_m), Vector3(region_size_m, 2000.0, region_size_m));
			for (int k = 0; k < p_blocked_regions.size(); k++) {
				const AABB blk = p_blocked_regions[k];
				if (blk.intersects(rbox)) {
					blocked[rz * regions_per_side + rx] = 1;
					break;
				}
			}
		}
	}

	// Create border portals between adjacent walkable regions.
	for (int rz = 0; rz < regions_per_side; rz++) {
		for (int rx = 0; rx < regions_per_side; rx++) {
			const int r0 = rz * regions_per_side + rx;
			if (blocked[r0]) {
				continue;
			}
			if (rx + 1 < regions_per_side) {
				const int r1 = rz * regions_per_side + (rx + 1);
				if (!blocked[r1]) {
					const Vector3 pos = world_origin + Vector3(real_t(rx + 1) * region_size_m, 0.0, (real_t(rz) + real_t(0.5)) * region_size_m);
					add_portal(pos, r0, r1);
				}
			}
			if (rz + 1 < regions_per_side) {
				const int r2 = (rz + 1) * regions_per_side + rx;
				if (!blocked[r2]) {
					const Vector3 pos = world_origin + Vector3((real_t(rx) + real_t(0.5)) * region_size_m, 0.0, real_t(rz + 1) * region_size_m);
					add_portal(pos, r0, r2);
				}
			}
		}
	}

	// Connect all portals sharing the same region (intra-region macro edges).
	for (const KeyValue<int, LocalVector<int>> &kv : region_to_portals) {
		const LocalVector<int> &plist = kv.value;
		for (uint32_t i = 0; i < plist.size(); i++) {
			for (uint32_t j = i + 1; j < plist.size(); j++) {
				connect_portals(plist[i], plist[j]);
			}
		}
	}

	Dictionary d;
	d["regions_per_side"] = regions_per_side;
	d["portal_count"] = int(portals.size());
	return d;
}

Dictionary HybridHPAStar::find_path(const Vector3 &p_start, const Vector3 &p_goal) const {
	const uint64_t t0 = Time::get_singleton()->get_ticks_usec();
	Dictionary res;
	res["found"] = false;
	res["path"] = PackedVector3Array();
	res["distance_m"] = 0.0;
	res["nodes_expanded"] = 0;
	res["portal_count"] = int(portals.size());

	if (portals.is_empty()) {
		res["query_ms"] = double(Time::get_singleton()->get_ticks_usec() - t0) * 0.001;
		return res;
	}

	const int start_reg = _region_id_for_pos(p_start);
	const int goal_reg = _region_id_for_pos(p_goal);
	if (start_reg == goal_reg) {
		PackedVector3Array p;
		p.push_back(p_start);
		p.push_back(p_goal);
		res["found"] = true;
		res["path"] = p;
		res["distance_m"] = double(p_start.distance_to(p_goal));
		res["query_ms"] = double(Time::get_singleton()->get_ticks_usec() - t0) * 0.001;
		return res;
	}

	const LocalVector<int> *start_portals = region_to_portals.getptr(start_reg);
	const LocalVector<int> *goal_portals = region_to_portals.getptr(goal_reg);
	if (!start_portals || start_portals->is_empty() || !goal_portals || goal_portals->is_empty()) {
		res["query_ms"] = double(Time::get_singleton()->get_ticks_usec() - t0) * 0.001;
		return res;
	}

	const int n = int(portals.size());
	const int GOAL_NODE = n;
	std::vector<real_t> g_score;
	g_score.assign(size_t(n + 1), real_t(1e30));
	std::vector<int> parent;
	parent.assign(size_t(n + 1), -1);
	std::vector<uint8_t> is_goal_portal;
	is_goal_portal.assign(size_t(n), 0);
	for (uint32_t i = 0; i < goal_portals->size(); i++) {
		is_goal_portal[size_t((*goal_portals)[i])] = 1;
	}

	struct OpenItem {
		real_t f = 0.0;
		int node = -1;
		bool operator>(const OpenItem &o) const { return f > o.f; }
	};
	std::priority_queue<OpenItem, std::vector<OpenItem>, std::greater<OpenItem>> open;

	for (uint32_t i = 0; i < start_portals->size(); i++) {
		const int pid = (*start_portals)[i];
		const real_t g = p_start.distance_to(portals[pid].position);
		const real_t h = portals[pid].position.distance_to(p_goal);
		g_score[size_t(pid)] = g;
		open.push({ g + h, pid });
	}

	int expanded = 0;
	bool found = false;
	while (!open.empty()) {
		const OpenItem cur = open.top();
		open.pop();
		if (cur.node == GOAL_NODE) {
			found = true;
			break;
		}
		if (cur.f > g_score[size_t(cur.node)] + portals[cur.node].position.distance_to(p_goal) + real_t(1e-3)) {
			continue;
		}
		expanded++;

		if (is_goal_portal[size_t(cur.node)]) {
			const real_t cand_g = g_score[size_t(cur.node)] + portals[cur.node].position.distance_to(p_goal);
			if (cand_g < g_score[size_t(GOAL_NODE)]) {
				g_score[size_t(GOAL_NODE)] = cand_g;
				parent[size_t(GOAL_NODE)] = cur.node;
				open.push({ cand_g, GOAL_NODE });
			}
		}

		const LocalVector<PortalEdge> &edges = portals[cur.node].edges;
		for (uint32_t i = 0; i < edges.size(); i++) {
			const int nxt = edges[i].to_portal;
			const real_t cand_g = g_score[size_t(cur.node)] + edges[i].cost;
			if (cand_g < g_score[size_t(nxt)]) {
				g_score[size_t(nxt)] = cand_g;
				parent[size_t(nxt)] = cur.node;
				const real_t h = portals[nxt].position.distance_to(p_goal);
				open.push({ cand_g + h, nxt });
			}
		}
	}

	if (found) {
		std::vector<Vector3> rev;
		rev.push_back(p_goal);
		int p = parent[size_t(GOAL_NODE)];
		while (p >= 0) {
			rev.push_back(portals[p].position);
			p = parent[size_t(p)];
		}
		rev.push_back(p_start);
		PackedVector3Array out_path;
		out_path.resize(int(rev.size()));
		for (size_t i = 0; i < rev.size(); i++) {
			out_path.set(int(i), rev[rev.size() - 1 - i]);
		}
		res["found"] = true;
		res["path"] = out_path;
		res["distance_m"] = double(g_score[size_t(GOAL_NODE)]);
	}
	res["nodes_expanded"] = expanded;
	res["query_ms"] = double(Time::get_singleton()->get_ticks_usec() - t0) * 0.001;
	return res;
}

void HybridHPAStar::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear"), &HybridHPAStar::clear);
	ClassDB::bind_method(D_METHOD("build_grid_regions", "world_size_m", "region_size_m", "blocked_regions", "origin"), &HybridHPAStar::build_grid_regions, DEFVAL(4096.0), DEFVAL(256.0), DEFVAL(TypedArray<AABB>()), DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("add_portal", "position", "region_a", "region_b"), &HybridHPAStar::add_portal);
	ClassDB::bind_method(D_METHOD("connect_portals", "portal_a", "portal_b", "cost"), &HybridHPAStar::connect_portals, DEFVAL(-1.0));
	ClassDB::bind_method(D_METHOD("find_path", "start", "goal"), &HybridHPAStar::find_path);
	ClassDB::bind_method(D_METHOD("get_portal_count"), &HybridHPAStar::get_portal_count);
}

#endif // _3D_DISABLED

// ============================================================================
// T057: HybridGOAPPlanner
// ============================================================================

void HybridGOAPPlanner::clear_actions() {
	actions.clear();
}

void HybridGOAPPlanner::add_action(const StringName &p_name, const Dictionary &p_preconditions, const Dictionary &p_effects, float p_cost) {
	ActionDef a;
	a.name = p_name;
	a.preconditions = p_preconditions.duplicate();
	a.effects = p_effects.duplicate();
	a.cost = MAX(0.01f, p_cost);
	actions.push_back(a);
}

Dictionary HybridGOAPPlanner::plan(const Dictionary &p_start_state, const Dictionary &p_goal_state, int p_max_iterations) const {
	const uint64_t t0 = Time::get_singleton()->get_ticks_usec();
	Dictionary res;
	res["found"] = false;
	res["actions"] = PackedStringArray();
	res["total_cost"] = 0.0;
	res["nodes_expanded"] = 0;

	// Build key index map for compact integer world-state comparison & hashing.
	HashMap<StringName, int> key_to_idx;
	auto register_dict_keys = [&](const Dictionary &p_d) {
		Array ks = p_d.keys();
		for (int i = 0; i < ks.size(); i++) {
			StringName k = StringName(String(ks[i]));
			if (!key_to_idx.has(k)) {
				int next_i = key_to_idx.size();
				key_to_idx[k] = next_i;
			}
		}
	};
	register_dict_keys(p_start_state);
	register_dict_keys(p_goal_state);
	for (uint32_t i = 0; i < actions.size(); i++) {
		register_dict_keys(actions[i].preconditions);
		register_dict_keys(actions[i].effects);
	}

	const int num_keys = key_to_idx.size();
	auto var_to_int = [](const Variant &p_v) -> int {
		if (p_v.get_type() == Variant::BOOL) {
			return bool(p_v) ? 1 : 0;
		}
		if (p_v.get_type() == Variant::INT || p_v.get_type() == Variant::FLOAT) {
			return int(p_v);
		}
		return int(String(p_v).hash());
	};

	std::vector<int> start_vec;
	start_vec.assign(size_t(num_keys), 0);
	{
		Array ks = p_start_state.keys();
		for (int i = 0; i < ks.size(); i++) {
			StringName k = StringName(String(ks[i]));
			start_vec[size_t(key_to_idx[k])] = var_to_int(p_start_state[ks[i]]);
		}
	}

	struct Pred {
		int key_idx = 0;
		int val = 0;
	};
	std::vector<Pred> goal_preds;
	{
		Array ks = p_goal_state.keys();
		for (int i = 0; i < ks.size(); i++) {
			StringName k = StringName(String(ks[i]));
			goal_preds.push_back({ key_to_idx[k], var_to_int(p_goal_state[ks[i]]) });
		}
	}

	struct CompiledAction {
		StringName name;
		std::vector<Pred> pre;
		std::vector<Pred> eff;
		float cost = 1.0f;
	};
	std::vector<CompiledAction> compiled;
	compiled.resize(size_t(actions.size()));
	float min_cost = 1e9f;
	for (uint32_t i = 0; i < actions.size(); i++) {
		compiled[i].name = actions[i].name;
		compiled[i].cost = actions[i].cost;
		min_cost = MIN(min_cost, actions[i].cost);
		Array pk = actions[i].preconditions.keys();
		for (int j = 0; j < pk.size(); j++) {
			StringName k = StringName(String(pk[j]));
			compiled[i].pre.push_back({ key_to_idx[k], var_to_int(actions[i].preconditions[pk[j]]) });
		}
		Array ek = actions[i].effects.keys();
		for (int j = 0; j < ek.size(); j++) {
			StringName k = StringName(String(ek[j]));
			compiled[i].eff.push_back({ key_to_idx[k], var_to_int(actions[i].effects[ek[j]]) });
		}
	}
	if (min_cost > 1e8f) {
		min_cost = 1.0f;
	}

	auto heuristic = [&](const std::vector<int> &st) -> float {
		int unsatisfied = 0;
		for (size_t i = 0; i < goal_preds.size(); i++) {
			if (st[size_t(goal_preds[i].key_idx)] != goal_preds[i].val) {
				unsatisfied++;
			}
		}
		return float(unsatisfied) * min_cost;
	};

	auto hash_state = [](const std::vector<int> &st) -> uint64_t {
		uint64_t h = 1469598103934665603ULL;
		for (size_t i = 0; i < st.size(); i++) {
			h ^= uint64_t(uint32_t(st[i]));
			h *= 1099511628211ULL;
		}
		return h;
	};

	struct SearchNode {
		std::vector<int> state;
		float g = 0.0f;
		float f = 0.0f;
		int parent_idx = -1;
		int action_idx = -1;
	};

	std::vector<SearchNode> pool;
	pool.reserve(256);
	SearchNode root;
	root.state = start_vec;
	root.g = 0.0f;
	root.f = heuristic(start_vec);
	pool.push_back(root);

	struct PQItem {
		float f = 0.0f;
		int idx = 0;
		bool operator>(const PQItem &o) const { return f > o.f; }
	};
	std::priority_queue<PQItem, std::vector<PQItem>, std::greater<PQItem>> open;
	open.push({ root.f, 0 });

	std::unordered_map<uint64_t, float> best_g;
	best_g[hash_state(start_vec)] = 0.0f;

	int expanded = 0;
	int goal_node_idx = -1;
	const int max_iter = CLAMP(p_max_iterations, 16, 32768);

	while (!open.empty() && expanded < max_iter) {
		const PQItem cur = open.top();
		open.pop();
		const SearchNode cur_copy = pool[size_t(cur.idx)];
		if (heuristic(cur_copy.state) == 0.0f) {
			goal_node_idx = cur.idx;
			break;
		}
		expanded++;

		for (size_t a = 0; a < compiled.size(); a++) {
			bool pre_ok = true;
			for (size_t p = 0; p < compiled[a].pre.size(); p++) {
				if (cur_copy.state[size_t(compiled[a].pre[p].key_idx)] != compiled[a].pre[p].val) {
					pre_ok = false;
					break;
				}
			}
			if (!pre_ok) {
				continue;
			}
			std::vector<int> next_state = cur_copy.state;
			for (size_t e = 0; e < compiled[a].eff.size(); e++) {
				next_state[size_t(compiled[a].eff[e].key_idx)] = compiled[a].eff[e].val;
			}
			const float next_g = cur_copy.g + compiled[a].cost;
			const uint64_t hkey = hash_state(next_state);
			auto it = best_g.find(hkey);
			if (it != best_g.end() && next_g >= it->second) {
				continue;
			}
			best_g[hkey] = next_g;
			SearchNode child;
			child.state = next_state;
			child.g = next_g;
			child.f = next_g + heuristic(next_state);
			child.parent_idx = cur.idx;
			child.action_idx = int(a);
			const int child_idx = int(pool.size());
			pool.push_back(child);
			open.push({ child.f, child_idx });
		}
	}

	if (goal_node_idx >= 0) {
		std::vector<String> rev_actions;
		int cur = goal_node_idx;
		while (cur >= 0 && pool[size_t(cur)].action_idx >= 0) {
			rev_actions.push_back(String(compiled[size_t(pool[size_t(cur)].action_idx)].name));
			cur = pool[size_t(cur)].parent_idx;
		}
		PackedStringArray plan_actions;
		plan_actions.resize(int(rev_actions.size()));
		for (size_t i = 0; i < rev_actions.size(); i++) {
			plan_actions.set(int(i), rev_actions[rev_actions.size() - 1 - i]);
		}
		res["found"] = true;
		res["actions"] = plan_actions;
		res["total_cost"] = double(pool[size_t(goal_node_idx)].g);
	}
	res["nodes_expanded"] = expanded;
	res["plan_ms"] = double(Time::get_singleton()->get_ticks_usec() - t0) * 0.001;
	return res;
}

bool HybridGOAPPlanner::apply_plan_to_bt(Node *p_behavior_tree, const Dictionary &p_plan_result, const StringName &p_bb_key) const {
	if (!p_behavior_tree || !p_behavior_tree->has_method("set_blackboard_value")) {
		return false;
	}
	p_behavior_tree->call("set_blackboard_value", p_bb_key, p_plan_result.get("actions", PackedStringArray()));
	return true;
}

void HybridGOAPPlanner::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear_actions"), &HybridGOAPPlanner::clear_actions);
	ClassDB::bind_method(D_METHOD("add_action", "name", "preconditions", "effects", "cost"), &HybridGOAPPlanner::add_action, DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("get_action_count"), &HybridGOAPPlanner::get_action_count);
	ClassDB::bind_method(D_METHOD("plan", "start_state", "goal_state", "max_iterations"), &HybridGOAPPlanner::plan, DEFVAL(2048));
	ClassDB::bind_method(D_METHOD("apply_plan_to_bt", "behavior_tree", "plan_result", "blackboard_key"), &HybridGOAPPlanner::apply_plan_to_bt, DEFVAL(SNAME("goap_plan")));
}

// ============================================================================
// T058: HybridFactionBlackboard
// ============================================================================

void HybridFactionBlackboard::_notification(int p_what) {
	if (p_what == NOTIFICATION_READY) {
		set_process(true);
	} else if (p_what == NOTIFICATION_PROCESS) {
		current_time_sec += get_process_delta_time();
	}
}

void HybridFactionBlackboard::clear() {
	reports.clear();
	reputation.clear();
}

void HybridFactionBlackboard::report_threat(const StringName &p_faction, const Vector3 &p_reporter_pos, const Vector3 &p_threat_pos, const StringName &p_threat_id, real_t p_comm_radius, float p_confidence) {
	ThreatReport r;
	r.faction = p_faction;
	r.reporter_pos = p_reporter_pos;
	r.threat_pos = p_threat_pos;
	r.threat_id = p_threat_id;
	r.comm_radius = MAX(real_t(1.0), p_comm_radius);
	r.confidence = CLAMP(p_confidence, 0.0f, 1.0f);
	r.timestamp_sec = current_time_sec;
	if (reports.size() >= 256) {
		reports.remove_at(0);
	}
	reports.push_back(r);
}

Array HybridFactionBlackboard::query_faction_intel(const StringName &p_faction, const Vector3 &p_listener_pos, double p_max_age_sec) const {
	Array out;
	for (uint32_t i = 0; i < reports.size(); i++) {
		const ThreatReport &r = reports[i];
		if (r.faction != p_faction) {
			continue;
		}
		const double age = current_time_sec - r.timestamp_sec;
		if (age > p_max_age_sec) {
			continue;
		}
		if (r.reporter_pos.distance_squared_to(p_listener_pos) <= r.comm_radius * r.comm_radius) {
			Dictionary d;
			d["threat_id"] = r.threat_id;
			d["threat_pos"] = r.threat_pos;
			d["reporter_pos"] = r.reporter_pos;
			d["confidence"] = r.confidence;
			d["age_sec"] = age;
			out.push_back(d);
		}
	}
	return out;
}

Dictionary HybridFactionBlackboard::get_latest_threat(const StringName &p_faction, const Vector3 &p_listener_pos, double p_max_age_sec) const {
	Array intel = query_faction_intel(p_faction, p_listener_pos, p_max_age_sec);
	if (intel.is_empty()) {
		return Dictionary();
	}
	return intel[intel.size() - 1];
}

void HybridFactionBlackboard::set_reputation(const StringName &p_faction, const StringName &p_target_id, float p_value) {
	reputation[p_faction][p_target_id] = CLAMP(p_value, -100.0f, 100.0f);
}

void HybridFactionBlackboard::modify_reputation(const StringName &p_faction, const StringName &p_target_id, float p_delta) {
	const float cur = get_reputation(p_faction, p_target_id);
	set_reputation(p_faction, p_target_id, cur + p_delta);
}

float HybridFactionBlackboard::get_reputation(const StringName &p_faction, const StringName &p_target_id) const {
	const HashMap<StringName, float> *fm = reputation.getptr(p_faction);
	if (!fm) {
		return 0.0f;
	}
	const float *v = fm->getptr(p_target_id);
	return v ? *v : 0.0f;
}

void HybridFactionBlackboard::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear"), &HybridFactionBlackboard::clear);
	ClassDB::bind_method(D_METHOD("advance_clock", "delta_sec"), &HybridFactionBlackboard::advance_clock);
	ClassDB::bind_method(D_METHOD("report_threat", "faction", "reporter_pos", "threat_pos", "threat_id", "comm_radius", "confidence"), &HybridFactionBlackboard::report_threat, DEFVAL(SNAME("player")), DEFVAL(40.0), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("query_faction_intel", "faction", "listener_pos", "max_age_sec"), &HybridFactionBlackboard::query_faction_intel, DEFVAL(30.0));
	ClassDB::bind_method(D_METHOD("get_latest_threat", "faction", "listener_pos", "max_age_sec"), &HybridFactionBlackboard::get_latest_threat, DEFVAL(30.0));
	ClassDB::bind_method(D_METHOD("set_reputation", "faction", "target_id", "value"), &HybridFactionBlackboard::set_reputation);
	ClassDB::bind_method(D_METHOD("modify_reputation", "faction", "target_id", "delta"), &HybridFactionBlackboard::modify_reputation);
	ClassDB::bind_method(D_METHOD("get_reputation", "faction", "target_id"), &HybridFactionBlackboard::get_reputation);
}

// ============================================================================
// T060: HybridAIReplayTimeline
// ============================================================================

HybridAIReplayTimeline::HybridAIReplayTimeline() {
	ring.resize(capacity);
}

void HybridAIReplayTimeline::set_capacity(int p_capacity) {
	capacity = CLAMP(p_capacity, 16, 16384);
	ring.clear();
	ring.resize(capacity);
	write_head = 0;
	count = 0;
}

void HybridAIReplayTimeline::clear() {
	write_head = 0;
	count = 0;
	tick_counter = 0;
}

void HybridAIReplayTimeline::record_decision(const StringName &p_agent_id, const StringName &p_system_name, const String &p_decision, float p_score, const Dictionary &p_details) {
	DecisionEntry &e = ring[write_head];
	e.tick = ++tick_counter;
	e.time_sec = double(Time::get_singleton()->get_ticks_usec()) * 1e-6;
	e.agent_id = p_agent_id;
	e.system_name = p_system_name;
	e.decision = p_decision;
	e.score = p_score;
	e.details = p_details.duplicate();

	write_head = (write_head + 1) % capacity;
	if (count < capacity) {
		count++;
	}
}

Array HybridAIReplayTimeline::get_recent_decisions(const StringName &p_agent_id, int p_max_count) const {
	Array out;
	const int max_n = MAX(1, p_max_count);
	const bool filter_agent = p_agent_id != StringName();
	for (int i = 0; i < count && out.size() < max_n; i++) {
		const int idx = (write_head - 1 - i + capacity) % capacity;
		const DecisionEntry &e = ring[idx];
		if (filter_agent && e.agent_id != p_agent_id) {
			continue;
		}
		Dictionary d;
		d["tick"] = uint64_t(e.tick);
		d["time_sec"] = e.time_sec;
		d["agent_id"] = e.agent_id;
		d["system"] = e.system_name;
		d["decision"] = e.decision;
		d["score"] = e.score;
		d["details"] = e.details;
		out.push_back(d);
	}
	return out;
}

String HybridAIReplayTimeline::export_timeline_json() const {
	Array all = get_recent_decisions(StringName(), count > 0 ? count : 1);
	return JSON::stringify(all, "  ");
}

void HybridAIReplayTimeline::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_capacity", "capacity"), &HybridAIReplayTimeline::set_capacity);
	ClassDB::bind_method(D_METHOD("get_capacity"), &HybridAIReplayTimeline::get_capacity);
	ClassDB::bind_method(D_METHOD("clear"), &HybridAIReplayTimeline::clear);
	ClassDB::bind_method(D_METHOD("record_decision", "agent_id", "system_name", "decision", "score", "details"), &HybridAIReplayTimeline::record_decision, DEFVAL(0.0f), DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_recent_decisions", "agent_id", "max_count"), &HybridAIReplayTimeline::get_recent_decisions, DEFVAL(StringName()), DEFVAL(32));
	ClassDB::bind_method(D_METHOD("get_entry_count"), &HybridAIReplayTimeline::get_entry_count);
	ClassDB::bind_method(D_METHOD("export_timeline_json"), &HybridAIReplayTimeline::export_timeline_json);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "capacity"), "set_capacity", "get_capacity");
}
