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
#include "core/variant/dictionary.h"

class HybridMotionMatcher : public RefCounted {
	GDCLASS(HybridMotionMatcher, RefCounted);

private:
	struct PoseSample {
		StringName clip_name;
		float time_sec = 0.0f;
		Vector3 velocity;
		Vector3 future_pos_03s;
		Vector3 future_pos_06s;
		Vector3 facing_dir = Vector3(0, 0, -1);
	};

	LocalVector<PoseSample> database;
	float velocity_weight = 1.0f;
	float trajectory_weight = 1.6f;
	float facing_weight = 0.8f;
	float inertialization_duration = 0.18f;
	StringName current_clip;
	float current_time = 0.0f;
	float blend_remaining = 0.0f;

protected:
	static void _bind_methods();

public:
	void add_pose_sample(const StringName &p_clip, float p_time_sec, const Vector3 &p_velocity, const Vector3 &p_future_03s, const Vector3 &p_future_06s, const Vector3 &p_facing = Vector3(0, 0, -1));
	void clear_database();
	int get_sample_count() const { return int(database.size()); }

	void set_weights(float p_vel, float p_traj, float p_facing);
	void set_inertialization_duration(float p_sec) { inertialization_duration = CLAMP(p_sec, 0.02f, 1.0f); }
	float get_inertialization_duration() const { return inertialization_duration; }

	Dictionary query_best_pose(const Vector3 &p_current_velocity, const Vector3 &p_desired_pos_03s, const Vector3 &p_desired_pos_06s, const Vector3 &p_desired_facing = Vector3(0, 0, -1), float p_delta = 0.016f);

	HybridMotionMatcher() = default;
};

#endif // _3D_DISABLED
