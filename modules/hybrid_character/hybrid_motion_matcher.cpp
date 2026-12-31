/**************************************************************************/
/*  hybrid_motion_matcher.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_motion_matcher.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"

#include <algorithm>

void HybridMotionMatcher::_compute_sample_features(PoseSample &r_s) const {
	const float wv = Math::sqrt(MAX(0.0f, velocity_weight));
	const float wt1 = Math::sqrt(MAX(0.0f, trajectory_weight));
	const float wt2 = Math::sqrt(MAX(0.0f, trajectory_weight * 0.75f));
	const float wf = Math::sqrt(MAX(0.0f, facing_weight));
	r_s.feat[0] = float(r_s.velocity.x) * wv;
	r_s.feat[1] = float(r_s.velocity.y) * wv;
	r_s.feat[2] = float(r_s.velocity.z) * wv;
	r_s.feat[3] = float(r_s.future_pos_03s.x) * wt1;
	r_s.feat[4] = float(r_s.future_pos_03s.y) * wt1;
	r_s.feat[5] = float(r_s.future_pos_03s.z) * wt1;
	r_s.feat[6] = float(r_s.future_pos_06s.x) * wt2;
	r_s.feat[7] = float(r_s.future_pos_06s.y) * wt2;
	r_s.feat[8] = float(r_s.future_pos_06s.z) * wt2;
	r_s.feat[9] = float(r_s.facing_dir.x) * wf;
	r_s.feat[10] = float(r_s.facing_dir.y) * wf;
	r_s.feat[11] = float(r_s.facing_dir.z) * wf;
}

void HybridMotionMatcher::_compute_query_features(const Vector3 &p_vel, const Vector3 &p_f03, const Vector3 &p_f06, const Vector3 &p_face, float r_q[FEAT_DIM]) const {
	const float wv = Math::sqrt(MAX(0.0f, velocity_weight));
	const float wt1 = Math::sqrt(MAX(0.0f, trajectory_weight));
	const float wt2 = Math::sqrt(MAX(0.0f, trajectory_weight * 0.75f));
	const float wf = Math::sqrt(MAX(0.0f, facing_weight));
	r_q[0] = float(p_vel.x) * wv;
	r_q[1] = float(p_vel.y) * wv;
	r_q[2] = float(p_vel.z) * wv;
	r_q[3] = float(p_f03.x) * wt1;
	r_q[4] = float(p_f03.y) * wt1;
	r_q[5] = float(p_f03.z) * wt1;
	r_q[6] = float(p_f06.x) * wt2;
	r_q[7] = float(p_f06.y) * wt2;
	r_q[8] = float(p_f06.z) * wt2;
	r_q[9] = float(p_face.x) * wf;
	r_q[10] = float(p_face.y) * wf;
	r_q[11] = float(p_face.z) * wf;
}

int HybridMotionMatcher::_build_kd_recursive(Vector<int> &p_indices, int p_begin, int p_end, int p_depth) {
	if (p_begin >= p_end) {
		return -1;
	}
	// Choose axis with maximum spread for tighter branch-and-bound pruning.
	int best_axis = p_depth % FEAT_DIM;
	float best_span = -1.0f;
	for (int d = 0; d < FEAT_DIM; d++) {
		float mn = database[uint32_t(p_indices[p_begin])].feat[d];
		float mx = mn;
		for (int i = p_begin + 1; i < p_end; i++) {
			float v = database[uint32_t(p_indices[i])].feat[d];
			if (v < mn) {
				mn = v;
			}
			if (v > mx) {
				mx = v;
			}
		}
		float span = mx - mn;
		if (span > best_span) {
			best_span = span;
			best_axis = d;
		}
	}

	const int mid = p_begin + (p_end - p_begin) / 2;
	int *ptr = p_indices.ptrw();
	std::nth_element(ptr + p_begin, ptr + mid, ptr + p_end, [&](int a, int b) {
		return database[uint32_t(a)].feat[best_axis] < database[uint32_t(b)].feat[best_axis];
	});

	const int node_idx = kd_nodes.size();
	KDNode node;
	node.sample_idx = p_indices[mid];
	node.split_axis = best_axis;
	node.split_val = database[uint32_t(node.sample_idx)].feat[best_axis];
	kd_nodes.push_back(node);

	int l = _build_kd_recursive(p_indices, p_begin, mid, p_depth + 1);
	int r = _build_kd_recursive(p_indices, mid + 1, p_end, p_depth + 1);
	kd_nodes.write[node_idx].left = l;
	kd_nodes.write[node_idx].right = r;
	return node_idx;
}

void HybridMotionMatcher::build_kdtree() {
	kd_nodes.clear();
	kd_root = -1;
	const int n = int(database.size());
	if (n == 0) {
		kd_dirty = false;
		return;
	}
	Vector<int> indices;
	indices.resize(n);
	for (int i = 0; i < n; i++) {
		_compute_sample_features(database[uint32_t(i)]);
		indices.write[i] = i;
	}
	kd_root = _build_kd_recursive(indices, 0, n, 0);
	kd_dirty = false;
}

void HybridMotionMatcher::_search_kd_recursive(int p_node_idx, const float p_q[FEAT_DIM], int &r_best_idx, float &r_best_dist_sq, int &r_visited) const {
	if (p_node_idx < 0) {
		return;
	}
	r_visited++;
	const KDNode &node = kd_nodes[p_node_idx];
	const PoseSample &s = database[uint32_t(node.sample_idx)];

	float d2 = 0.0f;
	for (int k = 0; k < FEAT_DIM; k++) {
		float diff = s.feat[k] - p_q[k];
		d2 += diff * diff;
	}
	// Small continuity preference avoids frame-to-frame clip chatter.
	float adj = d2;
	if (s.clip_name == current_clip && Math::abs(s.time_sec - current_time) < 0.25f) {
		adj = MAX(0.0f, d2 - 0.02f);
	}
	if (adj < r_best_dist_sq) {
		r_best_dist_sq = adj;
		r_best_idx = node.sample_idx;
	}

	const float plane_diff = p_q[node.split_axis] - node.split_val;
	const int first = (plane_diff <= 0.0f) ? node.left : node.right;
	const int second = (plane_diff <= 0.0f) ? node.right : node.left;

	_search_kd_recursive(first, p_q, r_best_idx, r_best_dist_sq, r_visited);
	// Account for 0.02 continuity slack in exact branch-and-bound pruning.
	if (plane_diff * plane_diff <= r_best_dist_sq + 0.02f) {
		_search_kd_recursive(second, p_q, r_best_idx, r_best_dist_sq, r_visited);
	}
}

void HybridMotionMatcher::_step_inertialization(float p_delta) {
	// Critically-damped spring decay (Holden/Orangeduck Dead Blending): x(t) = (x0 + (v0 + w*x0)*dt) * exp(-w*dt).
	const float dt = CLAMP(p_delta, 0.0001f, 0.1f);
	const float halflife = MAX(0.015f, inertialization_duration * 0.45f);
	const float y = (4.0f * 0.69314718f) / halflife; // ln(2) * 4 / halflife
	const float ey = Math::exp(-y * dt);

	Vector3 j1 = inertial_vel + inertial_offset * real_t(y);
	inertial_offset = (inertial_offset + j1 * real_t(dt)) * real_t(ey);
	inertial_vel = (inertial_vel - j1 * real_t(y * dt)) * real_t(ey);
	if (inertial_offset.length_squared() < real_t(1e-8) && inertial_vel.length_squared() < real_t(1e-8)) {
		inertial_offset = Vector3();
		inertial_vel = Vector3();
	}
}

void HybridMotionMatcher::add_pose_sample(const StringName &p_clip, float p_time_sec, const Vector3 &p_velocity, const Vector3 &p_future_03s, const Vector3 &p_future_06s, const Vector3 &p_facing) {
	PoseSample s;
	s.clip_name = p_clip;
	s.time_sec = p_time_sec;
	s.velocity = p_velocity;
	s.future_pos_03s = p_future_03s;
	s.future_pos_06s = p_future_06s;
	s.facing_dir = p_facing.length_squared() > real_t(1e-6) ? p_facing.normalized() : Vector3(0, 0, -1);
	_compute_sample_features(s);
	database.push_back(s);
	kd_dirty = true;
}

void HybridMotionMatcher::clear_database() {
	database.clear();
	kd_nodes.clear();
	kd_root = -1;
	kd_dirty = true;
	current_clip = StringName();
	current_time = 0.0f;
	blend_remaining = 0.0f;
	last_output_vel = Vector3();
	inertial_offset = Vector3();
	inertial_vel = Vector3();
}

void HybridMotionMatcher::set_weights(float p_vel, float p_traj, float p_facing) {
	velocity_weight = MAX(0.0f, p_vel);
	trajectory_weight = MAX(0.0f, p_traj);
	facing_weight = MAX(0.0f, p_facing);
	kd_dirty = true;
}

Dictionary HybridMotionMatcher::query_best_pose(const Vector3 &p_current_velocity, const Vector3 &p_desired_pos_03s, const Vector3 &p_desired_pos_06s, const Vector3 &p_desired_facing, float p_delta) {
	Dictionary out;
	out["found"] = false;
	if (database.is_empty()) {
		return out;
	}

	if (use_kdtree && kd_dirty) {
		build_kdtree();
	}

	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;
	Vector3 want_face = p_desired_facing.length_squared() > real_t(1e-6) ? p_desired_facing.normalized() : Vector3(0, 0, -1);
	int best_idx = 0;
	float best_cost = 1e30f;
	int visited = 0;

	if (use_kdtree && kd_root >= 0) {
		float q[FEAT_DIM];
		_compute_query_features(p_current_velocity, p_desired_pos_03s, p_desired_pos_06s, want_face, q);
		_search_kd_recursive(kd_root, q, best_idx, best_cost, visited);
	} else {
		for (uint32_t i = 0; i < database.size(); i++) {
			visited++;
			const PoseSample &s = database[i];
			float c_vel = float(s.velocity.distance_squared_to(p_current_velocity)) * velocity_weight;
			float c_t1 = float(s.future_pos_03s.distance_squared_to(p_desired_pos_03s)) * trajectory_weight;
			float c_t2 = float(s.future_pos_06s.distance_squared_to(p_desired_pos_06s)) * (trajectory_weight * 0.75f);
			float c_face = (1.0f - float(s.facing_dir.dot(want_face))) * facing_weight * 2.0f;
			float cont_bonus = (s.clip_name == current_clip && Math::abs(s.time_sec - current_time) < 0.25f) ? -0.05f : 0.0f;
			float total = c_vel + c_t1 + c_t2 + c_face + cont_bonus;
			if (total < best_cost) {
				best_cost = total;
				best_idx = int(i);
			}
		}
	}

	if (Time::get_singleton()) {
		last_query_usec = double(Time::get_singleton()->get_ticks_usec() - t0);
	}
	last_nodes_visited = visited;

	const PoseSample &winner = database[uint32_t(best_idx)];
	bool transitioned = (winner.clip_name != current_clip) || (Math::abs(winner.time_sec - current_time) > 0.35f);
	if (transitioned) {
		// Capture exact velocity discontinuity into critically-damped inertialization offset so output is C1 continuous!
		Vector3 prev_continuous = last_output_vel + inertial_offset;
		if (current_clip != StringName()) {
			inertial_offset = prev_continuous - winner.velocity;
			inertial_vel = Vector3();
		} else {
			inertial_offset = Vector3();
			inertial_vel = Vector3();
		}
		current_clip = winner.clip_name;
		current_time = winner.time_sec;
		blend_remaining = inertialization_duration;
	} else {
		current_time += MAX(0.0f, p_delta);
		blend_remaining = MAX(0.0f, blend_remaining - MAX(0.0f, p_delta));
	}
	last_output_vel = winner.velocity;
	_step_inertialization(p_delta);

	out["found"] = true;
	out["clip_name"] = winner.clip_name;
	out["time_sec"] = winner.time_sec;
	out["cost"] = best_cost;
	out["transitioned"] = transitioned;
	out["inertialization_alpha"] = (inertialization_duration > 0.001f) ? CLAMP(1.0f - blend_remaining / inertialization_duration, 0.0f, 1.0f) : 1.0f;
	out["inertialized_velocity"] = get_inertialized_velocity();
	out["query_usec"] = last_query_usec;
	out["nodes_visited"] = last_nodes_visited;
	return out;
}

Dictionary HybridMotionMatcher::get_stats() const {
	Dictionary d;
	d["sample_count"] = int(database.size());
	d["kdtree_built"] = (kd_root >= 0 && !kd_dirty);
	d["kdtree_nodes"] = kd_nodes.size();
	d["last_query_usec"] = last_query_usec;
	d["last_nodes_visited"] = last_nodes_visited;
	d["inertial_offset_len"] = float(inertial_offset.length());
	return d;
}

void HybridMotionMatcher::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add_pose_sample", "clip_name", "time_sec", "velocity", "future_pos_03s", "future_pos_06s", "facing"), &HybridMotionMatcher::add_pose_sample, DEFVAL(Vector3(0, 0, -1)));
	ClassDB::bind_method(D_METHOD("clear_database"), &HybridMotionMatcher::clear_database);
	ClassDB::bind_method(D_METHOD("get_sample_count"), &HybridMotionMatcher::get_sample_count);
	ClassDB::bind_method(D_METHOD("set_weights", "velocity_weight", "trajectory_weight", "facing_weight"), &HybridMotionMatcher::set_weights);
	ClassDB::bind_method(D_METHOD("set_inertialization_duration", "seconds"), &HybridMotionMatcher::set_inertialization_duration);
	ClassDB::bind_method(D_METHOD("get_inertialization_duration"), &HybridMotionMatcher::get_inertialization_duration);
	ClassDB::bind_method(D_METHOD("set_use_kdtree", "use_kdtree"), &HybridMotionMatcher::set_use_kdtree);
	ClassDB::bind_method(D_METHOD("is_using_kdtree"), &HybridMotionMatcher::is_using_kdtree);
	ClassDB::bind_method(D_METHOD("build_kdtree"), &HybridMotionMatcher::build_kdtree);
	ClassDB::bind_method(D_METHOD("get_inertialized_velocity"), &HybridMotionMatcher::get_inertialized_velocity);
	ClassDB::bind_method(D_METHOD("get_inertial_offset"), &HybridMotionMatcher::get_inertial_offset);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridMotionMatcher::get_stats);
	ClassDB::bind_method(D_METHOD("query_best_pose", "current_velocity", "desired_pos_03s", "desired_pos_06s", "desired_facing", "delta"), &HybridMotionMatcher::query_best_pose, DEFVAL(Vector3(0, 0, -1)), DEFVAL(0.016f));

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "inertialization_duration", PROPERTY_HINT_RANGE, "0.02,1.0,0.01,suffix:s"), "set_inertialization_duration", "get_inertialization_duration");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_kdtree"), "set_use_kdtree", "is_using_kdtree");
}

#endif // _3D_DISABLED
