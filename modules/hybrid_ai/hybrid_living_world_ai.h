/**************************************************************************/
/*  hybrid_living_world_ai.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/object/worker_thread_pool.h"
#include "core/os/mutex.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/templates/vector.h"
#include "core/variant/dictionary.h"
#include "core/variant/typed_array.h"
#include "scene/main/node.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"

// T051: Dynamic tile-based NavMesh obstacle cache with async WorkerThreadPool partial tile rebuilds.
class HybridNavTileCache3D : public Node3D {
	GDCLASS(HybridNavTileCache3D, Node3D);

private:
	struct NavTile {
		int tx = 0;
		int tz = 0;
		bool dirty = false;
		uint64_t version = 0;
		LocalVector<uint8_t> walkable; // 1 = walkable, 0 = blocked
	};

	struct RebuildJobCtx {
		HybridNavTileCache3D *self = nullptr;
		Vector<int> tile_indices;
		Vector<AABB> obstacle_snapshot;
	};

	real_t tile_size_m = 8.0;
	int cells_per_tile = 8;
	int grid_tiles_x = 16;
	int grid_tiles_z = 16;
	Vector3 grid_origin;
	bool auto_rebuild = true;

	LocalVector<NavTile> tiles;
	HashMap<int, AABB> obstacles;
	int next_obstacle_id = 1;

	mutable Mutex cache_mutex;
	WorkerThreadPool::GroupID active_group_id = WorkerThreadPool::INVALID_TASK_ID;
	RebuildJobCtx active_ctx;
	uint64_t active_start_usec = 0;
	double last_rebuild_ms = 0.0;
	int total_rebuilt_tiles = 0;

	void _allocate_grid();
	void _mark_aabb_dirty(const AABB &p_aabb);
	static void _rebuild_tile_worker(void *p_userdata, uint32_t p_index);

protected:
	static void _bind_methods();

public:
	void configure_grid(real_t p_tile_size_m = 8.0, int p_cells_per_tile = 8, int p_tiles_x = 16, int p_tiles_z = 16, const Vector3 &p_origin = Vector3());
	void set_auto_rebuild(bool p_auto) { auto_rebuild = p_auto; }
	bool is_auto_rebuild() const { return auto_rebuild; }

	int add_obstacle(const AABB &p_bounds, int p_custom_id = -1);
	bool remove_obstacle(int p_obstacle_id);
	void clear_obstacles();
	int on_destructible_fractured(Node3D *p_destructible, const AABB &p_fallback_bounds = AABB());

	int rebuild_dirty_tiles_async();
	void wait_all_tiles();

	bool is_point_walkable(const Vector3 &p_world_pos) const;
	int get_dirty_tile_count() const;
	int get_obstacle_count() const;
	int get_rebuilt_tile_count() const { return total_rebuilt_tiles; }
	double get_last_rebuild_ms() const { return last_rebuild_ms; }
	Dictionary get_stats() const;

	HybridNavTileCache3D();
	~HybridNavTileCache3D();
};

// T052: Lightweight offscreen simulation for 500+ living-world NPCs with radius-based materialization.
class HybridOffscreenNPCSim : public Node3D {
	GDCLASS(HybridOffscreenNPCSim, Node3D);

private:
	struct OffscreenNPC {
		int id = 0;
		String name;
		StringName faction;
		Vector3 home_pos;
		Vector3 work_pos;
		Vector3 shelter_pos;
		Vector3 current_pos;
		float work_start_hour = 8.0f;
		float work_end_hour = 18.0f;
		float move_speed = 2.8f;
		StringName activity = SNAME("Rest");
		bool materialized = false;
		Dictionary inventory;
	};

	LocalVector<OffscreenNPC> npcs;
	HashMap<int, uint32_t> id_to_index;
	int next_npc_id = 1;

	real_t materialize_radius = 45.0;
	real_t dematerialize_radius = 55.0;
	double last_update_ms = 0.0;
	int materialized_count = 0;

protected:
	static void _bind_methods();

public:
	void clear_npcs();
	int register_npc(const String &p_name, const Vector3 &p_home, const Vector3 &p_work, const Vector3 &p_shelter, const StringName &p_faction = SNAME("Townsfolk"), float p_work_start = 8.0f, float p_work_end = 18.0f);
	int populate_town(int p_count, const Vector3 &p_center = Vector3(), real_t p_radius = 120.0);
	void set_materialization_radii(real_t p_materialize_r, real_t p_dematerialize_r);
	real_t get_materialize_radius() const { return materialize_radius; }
	real_t get_dematerialize_radius() const { return dematerialize_radius; }

	Dictionary update_simulation(float p_delta, const Vector3 &p_player_pos, float p_hour_24 = 12.0f, bool p_is_raining = false);
	Dictionary get_npc_state(int p_id) const;
	PackedInt32Array get_materialized_ids() const;
	int get_npc_count() const { return int(npcs.size()); }
	int get_materialized_count() const { return materialized_count; }
	double get_last_update_ms() const { return last_update_ms; }
	Dictionary get_stats() const;

	HybridOffscreenNPCSim() = default;
};

// T053: Native C++ Environment Query System (EQS) with ring/grid/cover generators & weighted evaluators.
class HybridEQS : public RefCounted {
	GDCLASS(HybridEQS, RefCounted);

private:
	static bool _segment_intersects_aabb(const Vector3 &p_a, const Vector3 &p_b, const AABB &p_box);
	static bool _is_occluded(const Vector3 &p_from, const Vector3 &p_to, const Vector<AABB> &p_obstacles, Node3D *p_world_node);

protected:
	static void _bind_methods();

public:
	PackedVector3Array generate_ring_points(const Vector3 &p_center, real_t p_inner_radius = 2.0, real_t p_outer_radius = 14.0, int p_rings = 3, int p_points_per_ring = 12) const;
	PackedVector3Array generate_grid_points(const Vector3 &p_center, real_t p_half_extent = 12.0, real_t p_step = 3.0) const;
	PackedVector3Array generate_cover_points(const Vector3 &p_threat_pos, const TypedArray<AABB> &p_obstacles, real_t p_offset_from_wall = 1.2) const;

	Dictionary evaluate_points(const PackedVector3Array &p_candidates, const Vector3 &p_querier_pos, const Vector3 &p_threat_pos, const Dictionary &p_config = Dictionary(), const TypedArray<AABB> &p_obstacles = TypedArray<AABB>(), Node3D *p_world_node = nullptr) const;

	HybridEQS() = default;
};

// T054: Smart Object with atomic mutex-protected slot reservations preventing NPC overlap.
class HybridSmartObject3D : public Node3D {
	GDCLASS(HybridSmartObject3D, Node3D);

private:
	struct Slot {
		Vector3 local_offset;
		float facing_yaw = 0.0f;
		int reserved_by_npc = -1;
	};

	StringName activity_tag = SNAME("Sit");
	LocalVector<Slot> slots;
	mutable Mutex slot_mutex;

protected:
	static void _bind_methods();

public:
	void configure_slots(int p_slot_count, const StringName &p_activity_tag = SNAME("Sit"), real_t p_radius = 1.2);
	void set_activity_tag(const StringName &p_tag) { activity_tag = p_tag; }
	StringName get_activity_tag() const { return activity_tag; }

	int try_reserve(int p_npc_id, int p_preferred_slot = -1);
	bool release(int p_npc_id);
	bool release_slot(int p_slot_index);
	void release_all();

	int get_slot_count() const;
	int get_available_slot_count() const;
	int get_reserved_npc(int p_slot_index) const;
	bool is_npc_reserved(int p_npc_id) const;
	Vector3 get_slot_world_position(int p_slot_index) const;

	HybridSmartObject3D();
};

// T055: Hierarchical Pathfinding A* (HPA*) for sub-millisecond multi-kilometer world routing.
class HybridHPAStar : public RefCounted {
	GDCLASS(HybridHPAStar, RefCounted);

private:
	struct PortalEdge {
		int to_portal = -1;
		real_t cost = 0.0;
	};

	struct Portal {
		int id = 0;
		Vector3 position;
		int region_a = -1;
		int region_b = -1;
		LocalVector<PortalEdge> edges;
	};

	LocalVector<Portal> portals;
	HashMap<int, LocalVector<int>> region_to_portals;
	real_t world_size_m = 4096.0;
	real_t region_size_m = 256.0;
	int regions_per_side = 16;
	Vector3 world_origin;

	int _region_id_for_pos(const Vector3 &p_pos) const;

protected:
	static void _bind_methods();

public:
	void clear();
	Dictionary build_grid_regions(real_t p_world_size_m = 4096.0, real_t p_region_size_m = 256.0, const TypedArray<AABB> &p_blocked_regions = TypedArray<AABB>(), const Vector3 &p_origin = Vector3());
	int add_portal(const Vector3 &p_position, int p_region_a, int p_region_b);
	void connect_portals(int p_portal_a, int p_portal_b, real_t p_cost = -1.0);
	Dictionary find_path(const Vector3 &p_start, const Vector3 &p_goal) const;
	int get_portal_count() const { return int(portals.size()); }

	HybridHPAStar() = default;
};

#endif // _3D_DISABLED

// T057: A* Goal-Oriented Action Planner (GOAP) integrable with HybridBehaviorTree.
class HybridGOAPPlanner : public RefCounted {
	GDCLASS(HybridGOAPPlanner, RefCounted);

private:
	struct ActionDef {
		StringName name;
		Dictionary preconditions;
		Dictionary effects;
		float cost = 1.0f;
	};

	LocalVector<ActionDef> actions;

protected:
	static void _bind_methods();

public:
	void clear_actions();
	void add_action(const StringName &p_name, const Dictionary &p_preconditions, const Dictionary &p_effects, float p_cost = 1.0f);
	int get_action_count() const { return int(actions.size()); }
	Dictionary plan(const Dictionary &p_start_state, const Dictionary &p_goal_state, int p_max_iterations = 2048) const;
	bool apply_plan_to_bt(Node *p_behavior_tree, const Dictionary &p_plan_result, const StringName &p_bb_key = SNAME("goap_plan")) const;

	HybridGOAPPlanner() = default;
};

// T058: Shared Faction Blackboard propagating alerts, last-known threat positions & reputation.
class HybridFactionBlackboard : public Node {
	GDCLASS(HybridFactionBlackboard, Node);

private:
	struct ThreatReport {
		StringName faction;
		Vector3 reporter_pos;
		Vector3 threat_pos;
		StringName threat_id;
		float confidence = 1.0f;
		double timestamp_sec = 0.0;
		real_t comm_radius = 40.0;
	};

	LocalVector<ThreatReport> reports;
	HashMap<StringName, HashMap<StringName, float>> reputation;
	double current_time_sec = 0.0;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void clear();
	void advance_clock(double p_delta_sec) { current_time_sec += MAX(0.0, p_delta_sec); }
	void report_threat(const StringName &p_faction, const Vector3 &p_reporter_pos, const Vector3 &p_threat_pos, const StringName &p_threat_id = SNAME("player"), real_t p_comm_radius = 40.0, float p_confidence = 1.0f);
	Array query_faction_intel(const StringName &p_faction, const Vector3 &p_listener_pos, double p_max_age_sec = 30.0) const;
	Dictionary get_latest_threat(const StringName &p_faction, const Vector3 &p_listener_pos, double p_max_age_sec = 30.0) const;

	void set_reputation(const StringName &p_faction, const StringName &p_target_id, float p_value);
	void modify_reputation(const StringName &p_faction, const StringName &p_target_id, float p_delta);
	float get_reputation(const StringName &p_faction, const StringName &p_target_id) const;

	HybridFactionBlackboard() = default;
};

// T060: Circular AI Decision Replay Timeline for live BT/Utility/GOAP/EQS debugging.
class HybridAIReplayTimeline : public Node {
	GDCLASS(HybridAIReplayTimeline, Node);

private:
	struct DecisionEntry {
		uint64_t tick = 0;
		double time_sec = 0.0;
		StringName agent_id;
		StringName system_name;
		String decision;
		float score = 0.0f;
		Dictionary details;
	};

	LocalVector<DecisionEntry> ring;
	int capacity = 512;
	int write_head = 0;
	int count = 0;
	uint64_t tick_counter = 0;

protected:
	static void _bind_methods();

public:
	void set_capacity(int p_capacity);
	int get_capacity() const { return capacity; }
	void clear();
	void record_decision(const StringName &p_agent_id, const StringName &p_system_name, const String &p_decision, float p_score = 0.0f, const Dictionary &p_details = Dictionary());
	Array get_recent_decisions(const StringName &p_agent_id = StringName(), int p_max_count = 32) const;
	int get_entry_count() const { return count; }
	String export_timeline_json() const;

	HybridAIReplayTimeline();
};
