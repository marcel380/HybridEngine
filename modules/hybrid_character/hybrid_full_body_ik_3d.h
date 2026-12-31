/**************************************************************************/
/*  hybrid_full_body_ik_3d.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "scene/3d/node_3d.h"

class Skeleton3D;

class HybridFullBodyIK3D : public Node3D {
	GDCLASS(HybridFullBodyIK3D, Node3D);

private:
	bool enabled = true;
	NodePath skeleton_path;

	// Foot IK (stairs & slopes).
	bool foot_ik_enabled = true;
	String hips_bone = "Hips";
	String left_upper_leg = "LeftUpperLeg";
	String left_lower_leg = "LeftLowerLeg";
	String left_foot = "LeftFoot";
	String right_upper_leg = "RightUpperLeg";
	String right_lower_leg = "RightLowerLeg";
	String right_foot = "RightFoot";
	float foot_raycast_height = 0.8f;
	float foot_raycast_depth = 0.9f;
	float foot_offset_y = 0.08f;
	float max_pelvis_drop = 0.45f;
	uint32_t foot_collision_mask = 1;
	float current_pelvis_offset = 0.0f;

	// Hand IK (ledges, 2-handed weapons, pickups).
	bool left_hand_ik_enabled = false;
	bool right_hand_ik_enabled = false;
	Vector3 left_hand_target;
	Vector3 right_hand_target;
	String left_upper_arm = "LeftUpperArm";
	String left_lower_arm = "LeftLowerArm";
	String left_hand = "LeftHand";
	String right_upper_arm = "RightUpperArm";
	String right_lower_arm = "RightLowerArm";
	String right_hand = "RightHand";

	// Look-At IK (head & eyes with soft angular limits).
	bool look_at_enabled = false;
	Vector3 look_at_target;
	String head_bone = "Head";
	float look_at_max_yaw_deg = 65.0f;
	float look_at_max_pitch_deg = 40.0f;
	float look_at_weight = 0.85f;
	float last_look_yaw_deg = 0.0f;
	float last_look_pitch_deg = 0.0f;
	float last_left_foot_y = 0.0f;
	float last_right_foot_y = 0.0f;

	// T042: Anatomical joint limits (hinge & twist) + spine/pelvis slope compensation.
	bool anatomical_limits_enabled = true;
	float knee_min_bend_deg = 2.0f;
	float knee_max_bend_deg = 145.0f;
	float elbow_min_bend_deg = 4.0f;
	float elbow_max_bend_deg = 148.0f;
	float shoulder_max_swing_deg = 115.0f;
	float spine_slope_compensation = 0.35f;
	String spine_bone = "Spine";
	float last_left_knee_deg = 0.0f;
	float last_right_knee_deg = 0.0f;
	float last_left_elbow_deg = 0.0f;
	float last_right_elbow_deg = 0.0f;
	float last_spine_pitch_deg = 0.0f;

	Skeleton3D *_resolve_skeleton() const;
	bool _solve_two_bone_ik(Skeleton3D *p_skel, int p_root, int p_mid, int p_end, const Vector3 &p_target_world, const Vector3 &p_pole_hint_local, float p_min_bend_deg = 2.0f, float p_max_bend_deg = 145.0f, float *r_solved_bend_deg = nullptr);
	bool _raycast_foot(const Vector3 &p_foot_world, Vector3 &r_hit_pos, Vector3 &r_hit_normal) const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_en) { enabled = p_en; }
	bool is_enabled() const { return enabled; }

	void set_skeleton_path(const NodePath &p_path) { skeleton_path = p_path; }
	NodePath get_skeleton_path() const { return skeleton_path; }

	void set_foot_ik_enabled(bool p_en) { foot_ik_enabled = p_en; }
	bool is_foot_ik_enabled() const { return foot_ik_enabled; }

	void set_foot_collision_mask(uint32_t p_mask) { foot_collision_mask = p_mask; }
	uint32_t get_foot_collision_mask() const { return foot_collision_mask; }

	void set_left_hand_ik(bool p_enabled, const Vector3 &p_world_target);
	void set_right_hand_ik(bool p_enabled, const Vector3 &p_world_target);
	void set_look_at(bool p_enabled, const Vector3 &p_world_target);

	void set_look_at_limits(float p_max_yaw_deg, float p_max_pitch_deg);
	float get_pelvis_offset() const { return current_pelvis_offset; }
	Vector2 get_last_look_angles_deg() const { return Vector2(last_look_yaw_deg, last_look_pitch_deg); }
	Vector2 get_last_foot_heights() const { return Vector2(last_left_foot_y, last_right_foot_y); }

	// T042: Anatomical limits API.
	void set_anatomical_limits_enabled(bool p_en) { anatomical_limits_enabled = p_en; }
	bool is_anatomical_limits_enabled() const { return anatomical_limits_enabled; }
	void set_knee_limits_deg(float p_min_deg, float p_max_deg);
	void set_elbow_limits_deg(float p_min_deg, float p_max_deg);
	void set_spine_slope_compensation(float p_weight) { spine_slope_compensation = CLAMP(p_weight, 0.0f, 1.0f); }
	float get_spine_slope_compensation() const { return spine_slope_compensation; }
	float clamp_joint_angle_deg(const String &p_joint_type, float p_angle_deg) const;
	Vector2 get_last_knee_angles_deg() const { return Vector2(last_left_knee_deg, last_right_knee_deg); }
	Vector2 get_last_elbow_angles_deg() const { return Vector2(last_left_elbow_deg, last_right_elbow_deg); }
	float get_last_spine_pitch_deg() const { return last_spine_pitch_deg; }

	void solve_ik(float p_delta);

	HybridFullBodyIK3D() = default;
};

#endif // _3D_DISABLED
