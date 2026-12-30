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

void HybridMotionMatcher::add_pose_sample(const StringName &p_clip, float p_time_sec, const Vector3 &p_velocity, const Vector3 &p_future_03s, const Vector3 &p_future_06s, const Vector3 &p_facing) {
	PoseSample s;
	s.clip_name = p_clip;
	s.time_sec = p_time_sec;
	s.velocity = p_velocity;
	s.future_pos_03s = p_future_03s;
	s.future_pos_06s = p_future_06s;
	s.facing_dir = p_facing.length_squared() > real_t(1e-6) ? p_facing.normalized() : Vector3(0, 0, -1);
	database.push_back(s);
}

void HybridMotionMatcher::clear_database() {
	database.clear();
	current_clip = StringName();
	current_time = 0.0f;
	blend_remaining = 0.0f;
}

void HybridMotionMatcher::set_weights(float p_vel, float p_traj, float p_facing) {
	velocity_weight = MAX(0.0f, p_vel);
	trajectory_weight = MAX(0.0f, p_traj);
	facing_weight = MAX(0.0f, p_facing);
}

Dictionary HybridMotionMatcher::query_best_pose(const Vector3 &p_current_velocity, const Vector3 &p_desired_pos_03s, const Vector3 &p_desired_pos_06s, const Vector3 &p_desired_facing, float p_delta) {
	Dictionary out;
	out["found"] = false;
	if (database.is_empty()) {
		return out;
	}

	Vector3 want_face = p_desired_facing.length_squared() > real_t(1e-6) ? p_desired_facing.normalized() : Vector3(0, 0, -1);
	int best_idx = 0;
	float best_cost = 1e30f;

	for (uint32_t i = 0; i < database.size(); i++) {
		const PoseSample &s = database[i];
		float c_vel = float(s.velocity.distance_squared_to(p_current_velocity)) * velocity_weight;
		float c_t1 = float(s.future_pos_03s.distance_squared_to(p_desired_pos_03s)) * trajectory_weight;
		float c_t2 = float(s.future_pos_06s.distance_squared_to(p_desired_pos_06s)) * (trajectory_weight * 0.75f);
		float c_face = (1.0f - float(s.facing_dir.dot(want_face))) * facing_weight * 2.0f;
		// Slight continuity bonus avoids rapid clip flickering on equal-cost samples.
		float cont_bonus = (s.clip_name == current_clip && Math::abs(s.time_sec - current_time) < 0.25f) ? -0.05f : 0.0f;
		float total = c_vel + c_t1 + c_t2 + c_face + cont_bonus;
		if (total < best_cost) {
			best_cost = total;
			best_idx = int(i);
		}
	}

	const PoseSample &winner = database[uint32_t(best_idx)];
	bool transitioned = (winner.clip_name != current_clip) || (Math::abs(winner.time_sec - current_time) > 0.35f);
	if (transitioned) {
		current_clip = winner.clip_name;
		current_time = winner.time_sec;
		blend_remaining = inertialization_duration;
	} else {
		current_time += MAX(0.0f, p_delta);
		blend_remaining = MAX(0.0f, blend_remaining - MAX(0.0f, p_delta));
	}

	out["found"] = true;
	out["clip_name"] = winner.clip_name;
	out["time_sec"] = winner.time_sec;
	out["cost"] = best_cost;
	out["transitioned"] = transitioned;
	out["inertialization_alpha"] = (inertialization_duration > 0.001f) ? CLAMP(1.0f - blend_remaining / inertialization_duration, 0.0f, 1.0f) : 1.0f;
	return out;
}

void HybridMotionMatcher::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add_pose_sample", "clip_name", "time_sec", "velocity", "future_pos_03s", "future_pos_06s", "facing"), &HybridMotionMatcher::add_pose_sample, DEFVAL(Vector3(0, 0, -1)));
	ClassDB::bind_method(D_METHOD("clear_database"), &HybridMotionMatcher::clear_database);
	ClassDB::bind_method(D_METHOD("get_sample_count"), &HybridMotionMatcher::get_sample_count);
	ClassDB::bind_method(D_METHOD("set_weights", "velocity_weight", "trajectory_weight", "facing_weight"), &HybridMotionMatcher::set_weights);
	ClassDB::bind_method(D_METHOD("set_inertialization_duration", "seconds"), &HybridMotionMatcher::set_inertialization_duration);
	ClassDB::bind_method(D_METHOD("get_inertialization_duration"), &HybridMotionMatcher::get_inertialization_duration);
	ClassDB::bind_method(D_METHOD("query_best_pose", "current_velocity", "desired_pos_03s", "desired_pos_06s", "desired_facing", "delta"), &HybridMotionMatcher::query_best_pose, DEFVAL(Vector3(0, 0, -1)), DEFVAL(0.016f));

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "inertialization_duration", PROPERTY_HINT_RANGE, "0.02,1.0,0.01,suffix:s"), "set_inertialization_duration", "get_inertialization_duration");
}

#endif // _3D_DISABLED
