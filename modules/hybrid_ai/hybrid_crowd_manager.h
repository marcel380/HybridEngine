/**************************************************************************/
/*  hybrid_crowd_manager.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/worker_thread_pool.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/templates/vector.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"

// #51: High-performance RVO2/ORCA-style local collision avoidance for 50-500+ city NPCs.
class HybridCrowdManager : public Node3D {
	GDCLASS(HybridCrowdManager, Node3D);

private:
	struct CrowdAgent {
		int id = 0;
		Vector3 position;
		Vector3 velocity;
		Vector3 goal;
		float radius = 0.45f;
		float max_speed = 3.2f;
		ObjectID bound_node_id;
	};

	LocalVector<CrowdAgent> agents;
	HashMap<int, uint32_t> id_to_index;
	int next_agent_id = 1;
	float time_horizon = 1.6f;
	float neighbor_dist = 4.5f;

	// T056: Spatial hash grid + multithreaded WorkerThreadPool RVO2/ORCA acceleration.
	bool multithreaded = true;
	double last_step_ms = 0.0;

	struct SpatialGrid {
		static constexpr int TABLE_SIZE = 4096; // Power of two for fast bitmasking.
		float inv_cell = 0.25f;
		int head[TABLE_SIZE];
		Vector<int> next_idx;
		static inline int hash_cell(int p_cx, int p_cz) {
			uint32_t h = uint32_t(p_cx) * 73856093u ^ uint32_t(p_cz) * 19349663u;
			return int(h & (TABLE_SIZE - 1));
		}
		void build(const LocalVector<CrowdAgent> &p_agents, float p_cell_size);
	};

	struct ParallelAvoidCtx {
		const LocalVector<CrowdAgent> *agents = nullptr;
		const SpatialGrid *grid = nullptr;
		Vector<Vector3> *out_velocities = nullptr;
		float dt = 0.016f;
		float time_horizon = 1.6f;
		float neighbor_dist = 4.5f;
	};

	SpatialGrid spatial_grid;
	Vector<Vector3> scratch_velocities;

	static void _avoidance_task(void *p_userdata, uint32_t p_agent_idx);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	int register_agent(const Vector3 &p_start_pos, float p_radius = 0.45f, float p_max_speed = 3.2f, Node3D *p_node = nullptr);
	void unregister_agent(int p_agent_id);
	void set_agent_goal(int p_agent_id, const Vector3 &p_goal);
	Vector3 get_agent_position(int p_agent_id) const;
	Vector3 get_agent_velocity(int p_agent_id) const;
	int get_agent_count() const { return int(agents.size()); }
	void clear_agents();

	void set_multithreaded(bool p_mt) { multithreaded = p_mt; }
	bool is_multithreaded() const { return multithreaded; }
	double get_last_step_ms() const { return last_step_ms; }
	bool has_finite_state() const;
	Dictionary get_stats() const;

	void step_crowd(float p_delta);
	int get_overlap_count() const;
	float get_min_agent_clearance() const;

	HybridCrowdManager() = default;
};

// #51: Daily NPC routines linked to HybridSkyWeather3D time-of-day & rain shelter behavior.
class HybridNPCSchedule : public Node {
	GDCLASS(HybridNPCSchedule, Node);

private:
	struct ScheduleEntry {
		float start_hour = 8.0f;
		float end_hour = 18.0f;
		StringName activity;
		Vector3 location;
	};

	LocalVector<ScheduleEntry> entries;
	Vector3 shelter_location;
	bool has_shelter = false;
	StringName current_activity = SNAME("Idle");

protected:
	static void _bind_methods();

public:
	void clear_schedule();
	void add_entry(float p_start_hour, float p_end_hour, const StringName &p_activity, const Vector3 &p_location);
	void set_rain_shelter(const Vector3 &p_location);
	Dictionary evaluate_activity(float p_hour_24, bool p_is_raining = false);
	Dictionary sync_with_sky_weather(Node *p_sky_weather);
	StringName get_current_activity() const { return current_activity; }

	HybridNPCSchedule() = default;
};

#endif // _3D_DISABLED
