/**************************************************************************/
/*  hybrid_full_body_ik_3d.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_full_body_ik_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/skeleton_3d.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

Skeleton3D *HybridFullBodyIK3D::_resolve_skeleton() const {
	if (!is_inside_tree()) {
		return nullptr;
	}
	if (!skeleton_path.is_empty()) {
		if (Skeleton3D *s = Object::cast_to<Skeleton3D>(get_node_or_null(skeleton_path))) {
			return s;
		}
	}
	return Object::cast_to<Skeleton3D>(get_parent());
}

bool HybridFullBodyIK3D::_raycast_foot(const Vector3 &p_foot_world, Vector3 &r_hit_pos, Vector3 &r_hit_normal) const {
	if (!is_inside_tree() || get_world_3d().is_null()) {
		return false;
	}
	PhysicsDirectSpaceState3D *space = get_world_3d()->get_direct_space_state();
	if (!space) {
		return false;
	}
	PS3DT::RayParameters rp;
	rp.from = p_foot_world + Vector3(0.0f, foot_raycast_height, 0.0f);
	rp.to = p_foot_world - Vector3(0.0f, foot_raycast_depth, 0.0f);
	rp.collision_mask = foot_collision_mask;
	rp.collide_with_bodies = true;
	PS3DT::RayResult res;
	if (space->intersect_ray(rp, res)) {
		r_hit_pos = res.position;
		r_hit_normal = res.normal;
		return true;
	}
	return false;
}

bool HybridFullBodyIK3D::_solve_two_bone_ik(Skeleton3D *p_skel, int p_root, int p_mid, int p_end, const Vector3 &p_target_world, const Vector3 &p_pole_hint_local, float p_min_bend_deg, float p_max_bend_deg, float *r_solved_bend_deg) {
	if (!p_skel || p_root < 0 || p_mid < 0 || p_end < 0) {
		return false;
	}
	Transform3D skel_xf = p_skel->get_global_transform();
	Transform3D skel_inv = skel_xf.affine_inverse();
	Vector3 target = skel_inv.xform(p_target_world);

	Transform3D t_root = p_skel->get_bone_global_pose(p_root);
	Transform3D t_mid = p_skel->get_bone_global_pose(p_mid);
	Transform3D t_end = p_skel->get_bone_global_pose(p_end);

	Vector3 a = t_root.origin;
	Vector3 b = t_mid.origin;
	Vector3 c = t_end.origin;

	real_t len1 = MAX(real_t(0.01), a.distance_to(b));
	real_t len2 = MAX(real_t(0.01), b.distance_to(c));
	Vector3 at = target - a;
	// T042: Enforce anatomical hinge min/max bend angle limits via exact law-of-cosines distance clamping!
	real_t min_dist = Math::abs(len1 - len2) + real_t(0.005);
	real_t max_dist = len1 + len2 - real_t(0.005);
	if (anatomical_limits_enabled) {
		float max_int_rad = Math::deg_to_rad(180.0f - CLAMP(p_min_bend_deg, 0.5f, 175.0f));
		float min_int_rad = Math::deg_to_rad(180.0f - CLAMP(p_max_bend_deg, 1.0f, 178.0f));
		real_t d_from_min_bend = Math::sqrt(MAX(real_t(1e-6), len1 * len1 + len2 * len2 - real_t(2.0) * len1 * len2 * Math::cos(real_t(max_int_rad))));
		real_t d_from_max_bend = Math::sqrt(MAX(real_t(1e-6), len1 * len1 + len2 * len2 - real_t(2.0) * len1 * len2 * Math::cos(real_t(min_int_rad))));
		min_dist = MAX(min_dist, d_from_max_bend);
		max_dist = MIN(max_dist, d_from_min_bend);
		if (min_dist > max_dist) {
			min_dist = max_dist;
		}
	}
	real_t dist = CLAMP(at.length(), min_dist, max_dist);
	Vector3 dir = at.length_squared() > real_t(1e-6) ? at.normalized() : Vector3(0, -1, 0);

	// Law of cosines for exact analytical knee/elbow bend angle.
	real_t cos_a = CLAMP((len1 * len1 + dist * dist - len2 * len2) / (real_t(2.0) * len1 * dist), real_t(-1.0), real_t(1.0));
	real_t ang_a = Math::acos(cos_a);
	real_t cos_mid = CLAMP((len1 * len1 + len2 * len2 - dist * dist) / (real_t(2.0) * len1 * len2), real_t(-1.0), real_t(1.0));
	float bend_deg = CLAMP(180.0f - Math::rad_to_deg(float(Math::acos(cos_mid))), p_min_bend_deg, p_max_bend_deg);
	if (r_solved_bend_deg) {
		*r_solved_bend_deg = bend_deg;
	}

	Vector3 bend_axis = dir.cross(p_pole_hint_local);
	if (bend_axis.length_squared() < real_t(1e-6)) {
		bend_axis = Vector3(1, 0, 0);
	} else {
		bend_axis.normalize();
	}

	Vector3 upper_dir = dir.rotated(bend_axis, ang_a).normalized();
	Vector3 new_mid = a + upper_dir * len1;
	Vector3 clamped_target = a + dir * dist;
	Vector3 lower_dir = (clamped_target - new_mid);
	if (lower_dir.length_squared() > real_t(1e-6)) {
		lower_dir.normalize();
	} else {
		lower_dir = dir;
	}
	Vector3 new_end = new_mid + lower_dir * len2;

	Vector3 orig_u = (b - a).normalized();
	Vector3 orig_l = (c - b).normalized();
	t_root.basis = Basis(Quaternion(orig_u, upper_dir)) * t_root.basis;
	t_mid.origin = new_mid;
	t_mid.basis = Basis(Quaternion(orig_l, lower_dir)) * t_mid.basis;
	t_end.origin = new_end;

	p_skel->set_bone_global_pose(p_root, t_root);
	p_skel->set_bone_global_pose(p_mid, t_mid);
	p_skel->set_bone_global_pose(p_end, t_end);
	return true;
}

void HybridFullBodyIK3D::solve_ik(float p_delta) {
	if (!enabled) {
		return;
	}
	Skeleton3D *skel = _resolve_skeleton();
	if (!skel) {
		return;
	}
	Transform3D skel_xf = skel->get_global_transform();

	// 1. Foot IK + Pelvis height adjustment on stairs/slopes.
	if (foot_ik_enabled) {
		int i_hips = skel->find_bone(hips_bone);
		int i_lu = skel->find_bone(left_upper_leg);
		int i_ll = skel->find_bone(left_lower_leg);
		int i_lf = skel->find_bone(left_foot);
		int i_ru = skel->find_bone(right_upper_leg);
		int i_rl = skel->find_bone(right_lower_leg);
		int i_rf = skel->find_bone(right_foot);

		bool hit_l = false, hit_r = false;
		Vector3 l_pos, l_n, r_pos, r_n;
		float target_pelvis_drop = 0.0f;

		if (i_lf >= 0) {
			Vector3 lf_w = skel_xf.xform(skel->get_bone_global_pose(i_lf).origin);
			hit_l = _raycast_foot(lf_w, l_pos, l_n);
			if (hit_l) {
				last_left_foot_y = float(l_pos.y);
				float dy = float(l_pos.y + foot_offset_y - lf_w.y);
				if (dy < target_pelvis_drop) {
					target_pelvis_drop = dy;
				}
			}
		}
		if (i_rf >= 0) {
			Vector3 rf_w = skel_xf.xform(skel->get_bone_global_pose(i_rf).origin);
			hit_r = _raycast_foot(rf_w, r_pos, r_n);
			if (hit_r) {
				last_right_foot_y = float(r_pos.y);
				float dy = float(r_pos.y + foot_offset_y - rf_w.y);
				if (dy < target_pelvis_drop) {
					target_pelvis_drop = dy;
				}
			}
		}

		target_pelvis_drop = CLAMP(target_pelvis_drop, -max_pelvis_drop, 0.25f);
		float blend = CLAMP(p_delta * 14.0f, 0.05f, 1.0f);
		current_pelvis_offset = Math::lerp(current_pelvis_offset, target_pelvis_drop, blend);

		if (i_hips >= 0 && Math::abs(current_pelvis_offset) > 0.001f) {
			Transform3D hp = skel->get_bone_global_pose(i_hips);
			hp.origin.y += real_t(current_pelvis_offset);
			skel->set_bone_global_pose(i_hips, hp);
		}
		if (hit_l && i_lu >= 0 && i_ll >= 0 && i_lf >= 0) {
			_solve_two_bone_ik(skel, i_lu, i_ll, i_lf, l_pos + Vector3(0, foot_offset_y, 0), Vector3(0, 0, 1), knee_min_bend_deg, knee_max_bend_deg, &last_left_knee_deg);
		}
		if (hit_r && i_ru >= 0 && i_rl >= 0 && i_rf >= 0) {
			_solve_two_bone_ik(skel, i_ru, i_rl, i_rf, r_pos + Vector3(0, foot_offset_y, 0), Vector3(0, 0, 1), knee_min_bend_deg, knee_max_bend_deg, &last_right_knee_deg);
		}

		// T042: Smooth spine counter-tilt compensation on slopes & stairs.
		if ((hit_l || hit_r) && spine_slope_compensation > 0.001f) {
			Vector3 avg_n = ((hit_l ? l_n : Vector3(0, 1, 0)) + (hit_r ? r_n : Vector3(0, 1, 0))).normalized();
			float slope_deg = Math::rad_to_deg(Math::acos(CLAMP(float(avg_n.y), 0.0f, 1.0f)));
			float target_spine = CLAMP(slope_deg * spine_slope_compensation, -18.0f, 18.0f);
			last_spine_pitch_deg = Math::lerp(last_spine_pitch_deg, target_spine, blend);
			int i_spine = skel->find_bone(spine_bone);
			if (i_spine >= 0) {
				Transform3D sp = skel->get_bone_global_pose(i_spine);
				sp.basis = Basis(Vector3(1, 0, 0), Math::deg_to_rad(last_spine_pitch_deg)) * sp.basis;
				skel->set_bone_global_pose(i_spine, sp);
			}
		}
	}

	// 2. Hand IK (ledge grab / 2-handed grip) with anatomical elbow hinge constraints.
	if (left_hand_ik_enabled) {
		_solve_two_bone_ik(skel, skel->find_bone(left_upper_arm), skel->find_bone(left_lower_arm), skel->find_bone(left_hand), left_hand_target, Vector3(0, 0, -1), elbow_min_bend_deg, elbow_max_bend_deg, &last_left_elbow_deg);
	}
	if (right_hand_ik_enabled) {
		_solve_two_bone_ik(skel, skel->find_bone(right_upper_arm), skel->find_bone(right_lower_arm), skel->find_bone(right_hand), right_hand_target, Vector3(0, 0, -1), elbow_min_bend_deg, elbow_max_bend_deg, &last_right_elbow_deg);
	}

	// 3. Look-At IK with soft yaw/pitch clamping.
	if (look_at_enabled) {
		int i_head = skel->find_bone(head_bone);
		if (i_head >= 0) {
			Transform3D head_pose = skel->get_bone_global_pose(i_head);
			Vector3 head_world = skel_xf.xform(head_pose.origin);
			Vector3 to_target_local = skel_xf.basis.xform_inv(look_at_target - head_world);
			if (to_target_local.length_squared() > real_t(1e-5)) {
				to_target_local.normalize();
				float yaw = Math::rad_to_deg(Math::atan2(float(to_target_local.x), float(to_target_local.z)));
				float pitch = Math::rad_to_deg(Math::asin(CLAMP(float(-to_target_local.y), -1.0f, 1.0f)));
				yaw = CLAMP(yaw, -look_at_max_yaw_deg, look_at_max_yaw_deg);
				pitch = CLAMP(pitch, -look_at_max_pitch_deg, look_at_max_pitch_deg);
				last_look_yaw_deg = yaw;
				last_look_pitch_deg = pitch;

				Quaternion target_q = Quaternion::from_euler(Vector3(Math::deg_to_rad(pitch), Math::deg_to_rad(yaw), 0.0f));
				Quaternion cur_q = head_pose.basis.get_rotation_quaternion();
				head_pose.basis = Basis(cur_q.slerp(target_q, real_t(look_at_weight)));
				skel->set_bone_global_pose(i_head, head_pose);
			}
		}
	}
}

void HybridFullBodyIK3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			set_physics_process(true);
		} break;
		case NOTIFICATION_PHYSICS_PROCESS: {
			if (enabled && !Engine::get_singleton()->is_editor_hint()) {
				solve_ik(float(get_physics_process_delta_time()));
			}
		} break;
	}
}

void HybridFullBodyIK3D::set_left_hand_ik(bool p_enabled, const Vector3 &p_world_target) {
	left_hand_ik_enabled = p_enabled;
	left_hand_target = p_world_target;
}

void HybridFullBodyIK3D::set_right_hand_ik(bool p_enabled, const Vector3 &p_world_target) {
	right_hand_ik_enabled = p_enabled;
	right_hand_target = p_world_target;
}

void HybridFullBodyIK3D::set_look_at(bool p_enabled, const Vector3 &p_world_target) {
	look_at_enabled = p_enabled;
	look_at_target = p_world_target;
}

void HybridFullBodyIK3D::set_look_at_limits(float p_max_yaw_deg, float p_max_pitch_deg) {
	look_at_max_yaw_deg = CLAMP(p_max_yaw_deg, 5.0f, 120.0f);
	look_at_max_pitch_deg = CLAMP(p_max_pitch_deg, 5.0f, 85.0f);
}

void HybridFullBodyIK3D::set_knee_limits_deg(float p_min_deg, float p_max_deg) {
	knee_min_bend_deg = CLAMP(p_min_deg, 0.5f, 90.0f);
	knee_max_bend_deg = CLAMP(p_max_deg, knee_min_bend_deg + 5.0f, 165.0f);
}

void HybridFullBodyIK3D::set_elbow_limits_deg(float p_min_deg, float p_max_deg) {
	elbow_min_bend_deg = CLAMP(p_min_deg, 0.5f, 90.0f);
	elbow_max_bend_deg = CLAMP(p_max_deg, elbow_min_bend_deg + 5.0f, 165.0f);
}

float HybridFullBodyIK3D::clamp_joint_angle_deg(const String &p_joint_type, float p_angle_deg) const {
	String jt = p_joint_type.strip_edges().to_lower();
	if (jt == "knee") {
		return CLAMP(p_angle_deg, knee_min_bend_deg, knee_max_bend_deg);
	}
	if (jt == "elbow") {
		return CLAMP(p_angle_deg, elbow_min_bend_deg, elbow_max_bend_deg);
	}
	if (jt == "shoulder") {
		return CLAMP(p_angle_deg, -shoulder_max_swing_deg, shoulder_max_swing_deg);
	}
	if (jt == "neck_yaw") {
		return CLAMP(p_angle_deg, -look_at_max_yaw_deg, look_at_max_yaw_deg);
	}
	if (jt == "neck_pitch") {
		return CLAMP(p_angle_deg, -look_at_max_pitch_deg, look_at_max_pitch_deg);
	}
	return p_angle_deg;
}

void HybridFullBodyIK3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridFullBodyIK3D::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridFullBodyIK3D::is_enabled);
	ClassDB::bind_method(D_METHOD("set_skeleton_path", "path"), &HybridFullBodyIK3D::set_skeleton_path);
	ClassDB::bind_method(D_METHOD("get_skeleton_path"), &HybridFullBodyIK3D::get_skeleton_path);
	ClassDB::bind_method(D_METHOD("set_foot_ik_enabled", "enabled"), &HybridFullBodyIK3D::set_foot_ik_enabled);
	ClassDB::bind_method(D_METHOD("is_foot_ik_enabled"), &HybridFullBodyIK3D::is_foot_ik_enabled);
	ClassDB::bind_method(D_METHOD("set_foot_collision_mask", "mask"), &HybridFullBodyIK3D::set_foot_collision_mask);
	ClassDB::bind_method(D_METHOD("get_foot_collision_mask"), &HybridFullBodyIK3D::get_foot_collision_mask);
	ClassDB::bind_method(D_METHOD("set_left_hand_ik", "enabled", "world_target"), &HybridFullBodyIK3D::set_left_hand_ik);
	ClassDB::bind_method(D_METHOD("set_right_hand_ik", "enabled", "world_target"), &HybridFullBodyIK3D::set_right_hand_ik);
	ClassDB::bind_method(D_METHOD("set_look_at", "enabled", "world_target"), &HybridFullBodyIK3D::set_look_at);
	ClassDB::bind_method(D_METHOD("set_look_at_limits", "max_yaw_deg", "max_pitch_deg"), &HybridFullBodyIK3D::set_look_at_limits);
	ClassDB::bind_method(D_METHOD("get_pelvis_offset"), &HybridFullBodyIK3D::get_pelvis_offset);
	ClassDB::bind_method(D_METHOD("get_last_look_angles_deg"), &HybridFullBodyIK3D::get_last_look_angles_deg);
	ClassDB::bind_method(D_METHOD("get_last_foot_heights"), &HybridFullBodyIK3D::get_last_foot_heights);
	ClassDB::bind_method(D_METHOD("set_anatomical_limits_enabled", "enabled"), &HybridFullBodyIK3D::set_anatomical_limits_enabled);
	ClassDB::bind_method(D_METHOD("is_anatomical_limits_enabled"), &HybridFullBodyIK3D::is_anatomical_limits_enabled);
	ClassDB::bind_method(D_METHOD("set_knee_limits_deg", "min_deg", "max_deg"), &HybridFullBodyIK3D::set_knee_limits_deg);
	ClassDB::bind_method(D_METHOD("set_elbow_limits_deg", "min_deg", "max_deg"), &HybridFullBodyIK3D::set_elbow_limits_deg);
	ClassDB::bind_method(D_METHOD("set_spine_slope_compensation", "weight"), &HybridFullBodyIK3D::set_spine_slope_compensation);
	ClassDB::bind_method(D_METHOD("get_spine_slope_compensation"), &HybridFullBodyIK3D::get_spine_slope_compensation);
	ClassDB::bind_method(D_METHOD("clamp_joint_angle_deg", "joint_type", "angle_deg"), &HybridFullBodyIK3D::clamp_joint_angle_deg);
	ClassDB::bind_method(D_METHOD("get_last_knee_angles_deg"), &HybridFullBodyIK3D::get_last_knee_angles_deg);
	ClassDB::bind_method(D_METHOD("get_last_elbow_angles_deg"), &HybridFullBodyIK3D::get_last_elbow_angles_deg);
	ClassDB::bind_method(D_METHOD("get_last_spine_pitch_deg"), &HybridFullBodyIK3D::get_last_spine_pitch_deg);
	ClassDB::bind_method(D_METHOD("solve_ik", "delta"), &HybridFullBodyIK3D::solve_ik);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "skeleton_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Skeleton3D"), "set_skeleton_path", "get_skeleton_path");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "foot_ik_enabled"), "set_foot_ik_enabled", "is_foot_ik_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "foot_collision_mask", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_foot_collision_mask", "get_foot_collision_mask");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "anatomical_limits_enabled"), "set_anatomical_limits_enabled", "is_anatomical_limits_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "spine_slope_compensation", PROPERTY_HINT_RANGE, "0.0,1.0,0.05"), "set_spine_slope_compensation", "get_spine_slope_compensation");
}

#endif // _3D_DISABLED
