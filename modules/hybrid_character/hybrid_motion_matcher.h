/**************************************************************************/
/*  hybrid_motion_matcher.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "core/templates/local_vector.h"
#include "core/templates/vector.h"
#include "core/variant/dictionary.h"

class HybridMotionMatcher : public RefCounted {
	GDCLASS(HybridMotionMatcher, RefCounted);

private:
	static constexpr int FEAT_DIM = 12;

	struct PoseSample {
		StringName clip_name;
		float time_sec = 0.0f;
		Vector3 velocity;
		Vector3 future_pos_03s;
		Vector3 future_pos_06s;
		Vector3 facing_dir = Vector3(0, 0, -1);
		float feat[FEAT_DIM] = {};
	};

	struct KDNode {
		int sample_idx = -1;
		int split_axis = 0;
		float split_val = 0.0f;
		int left = -1;
		int right = -1;
	};

	LocalVector<PoseSample> database;
	Vector<KDNode> kd_nodes;
	int kd_root = -1;
	bool kd_dirty = true;
	bool use_kdtree = true;

	float velocity_weight = 1.0f;
	float trajectory_weight = 1.6f;
	float facing_weight = 0.8f;
	float inertialization_duration = 0.18f;
	StringName current_clip;
	float current_time = 0.0f;
	float blend_remaining = 0.0f;

	// T041: Real Critically-Damped Spring Inertialization (Dead Blending) state.
	Vector3 last_output_vel;
	Vector3 inertial_offset;
	Vector3 inertial_vel;
	double last_query_usec = 0.0;
	int last_nodes_visited = 0;

	void _compute_sample_features(PoseSample &r_s) const;
	void _compute_query_features(const Vector3 &p_vel, const Vector3 &p_f03, const Vector3 &p_f06, const Vector3 &p_face, float r_q[FEAT_DIM]) const;
	int _build_kd_recursive(Vector<int> &p_indices, int p_begin, int p_end, int p_depth);
	void _search_kd_recursive(int p_node_idx, const float p_q[FEAT_DIM], int &r_best_idx, float &r_best_dist_sq, int &r_visited) const;
	void _step_inertialization(float p_delta);

protected:
	static void _bind_methods();

public:
	void add_pose_sample(const StringName &p_clip, float p_time_sec, const Vector3 &p_velocity, const Vector3 &p_future_03s, const Vector3 &p_future_06s, const Vector3 &p_facing = Vector3(0, 0, -1));
	void clear_database();
	int get_sample_count() const { return int(database.size()); }

	void set_weights(float p_vel, float p_traj, float p_facing);
	void set_inertialization_duration(float p_sec) { inertialization_duration = CLAMP(p_sec, 0.02f, 1.0f); }
	float get_inertialization_duration() const { return inertialization_duration; }

	void set_use_kdtree(bool p_use) { use_kdtree = p_use; }
	bool is_using_kdtree() const { return use_kdtree; }
	void build_kdtree();
	Vector3 get_inertialized_velocity() const { return last_output_vel + inertial_offset; }
	Vector3 get_inertial_offset() const { return inertial_offset; }
	Dictionary get_stats() const;

	Dictionary query_best_pose(const Vector3 &p_current_velocity, const Vector3 &p_desired_pos_03s, const Vector3 &p_desired_pos_06s, const Vector3 &p_desired_facing = Vector3(0, 0, -1), float p_delta = 0.016f);

	HybridMotionMatcher() = default;
};

#endif // _3D_DISABLED
