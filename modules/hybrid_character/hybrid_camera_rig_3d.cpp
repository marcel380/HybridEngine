/**************************************************************************/
/*  hybrid_camera_rig_3d.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_camera_rig_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

void HybridCameraRig3D::_ensure_camera() {
	if (!camera && is_inside_tree()) {
		for (int i = 0; i < get_child_count(); i++) {
			if (Camera3D *c = Object::cast_to<Camera3D>(get_child(i))) {
				camera = c;
				return;
			}
		}
		camera = memnew(Camera3D);
		camera->set_name("_HybridRigCamera");
		add_child(camera);
	}
}

Node3D *HybridCameraRig3D::_resolve_node(const NodePath &p_path) const {
	if (!p_path.is_empty() && is_inside_tree()) {
		return Object::cast_to<Node3D>(get_node_or_null(p_path));
	}
	return nullptr;
}

void HybridCameraRig3D::set_lock_on_target(Node3D *p_target) {
	if (!p_target || !is_inside_tree()) {
		clear_lock_on();
		return;
	}
	lock_on_target_path = get_path_to(p_target);
	mode = MODE_LOCK_ON;
}

void HybridCameraRig3D::clear_lock_on() {
	lock_on_target_path = NodePath();
	if (mode == MODE_LOCK_ON) {
		mode = MODE_THIRD_PERSON;
	}
}

void HybridCameraRig3D::add_look_input(float p_yaw_delta, float p_pitch_delta) {
	yaw_rad -= p_yaw_delta;
	pitch_rad = CLAMP(pitch_rad - p_pitch_delta, Math::deg_to_rad(pitch_min_deg), Math::deg_to_rad(pitch_max_deg));
}

void HybridCameraRig3D::add_camera_shake(float p_intensity, const Vector3 &p_direction, float p_decay) {
	shake_intensity = MAX(shake_intensity, CLAMP(p_intensity, 0.0f, 4.0f));
	shake_dir = p_direction.length_squared() > real_t(1e-5) ? p_direction.normalized() : Vector3(1, 0.4f, 0);
	shake_decay = MAX(0.5f, p_decay);
}

void HybridCameraRig3D::step_camera(float p_delta) {
	_ensure_camera();
	if (!camera || !is_inside_tree()) {
		return;
	}

	Node3D *follow = _resolve_node(follow_target_path);
	Vector3 target_pivot = follow ? (follow->get_global_position() + pivot_offset) : (get_global_position() + pivot_offset);
	float t_pos = CLAMP(1.0f - Math::exp(-follow_damping * p_delta), 0.0f, 1.0f);
	Vector3 cur_pivot = get_global_position().lerp(target_pivot, real_t(t_pos));
	set_global_position(cur_pivot);

	Node3D *lock_target = (mode == MODE_LOCK_ON) ? _resolve_node(lock_on_target_path) : nullptr;
	if (mode == MODE_LOCK_ON && lock_target) {
		Vector3 to_enemy = lock_target->get_global_position() - cur_pivot;
		if (to_enemy.length_squared() > real_t(0.01)) {
			float desired_yaw = Math::atan2(float(-to_enemy.x), float(-to_enemy.z));
			float desired_pitch = CLAMP(Math::asin(CLAMP(float(to_enemy.normalized().y), -0.8f, 0.8f)) - 0.14f, Math::deg_to_rad(pitch_min_deg), Math::deg_to_rad(pitch_max_deg));
			float t_rot = CLAMP(1.0f - Math::exp(-rotation_damping * p_delta), 0.0f, 1.0f);
			yaw_rad = Math::lerp_angle(yaw_rad, desired_yaw, t_rot);
			pitch_rad = Math::lerp(pitch_rad, desired_pitch, t_rot);
		}
	}

	Basis rot = Basis::from_euler(Vector3(pitch_rad, yaw_rad, 0.0f));
	Vector3 desired_cam_pos = cur_pivot;
	float desired_len = arm_length;

	if (mode == MODE_FIRST_PERSON) {
		desired_len = 0.0f;
		desired_cam_pos = cur_pivot;
	} else if (mode == MODE_TURN_BASED_DIALOGUE) {
		desired_cam_pos = cur_pivot + rot.xform(dialogue_shoulder_offset);
		desired_len = float(cur_pivot.distance_to(desired_cam_pos));
	} else {
		Vector3 back = rot.get_column(2); // +Z backward from camera view.
		desired_cam_pos = cur_pivot + back * real_t(arm_length);
	}

	// Anti-clipping ray/wall check against world geometry.
	clipped_last_step = false;
	if (anti_clipping_enabled && desired_len > 0.05f && get_world_3d().is_valid()) {
		PhysicsDirectSpaceState3D *space = get_world_3d()->get_direct_space_state();
		if (space) {
			PS3DT::RayParameters rp;
			rp.from = cur_pivot;
			rp.to = desired_cam_pos;
			rp.collision_mask = collision_mask;
			rp.collide_with_bodies = true;
			PS3DT::RayResult res;
			if (space->intersect_ray(rp, res)) {
				float hit_dist = float(cur_pivot.distance_to(res.position));
				float safe_dist = MAX(min_arm_length, hit_dist - wall_margin);
				if (safe_dist < desired_len) {
					Vector3 dir = (desired_cam_pos - cur_pivot).normalized();
					desired_cam_pos = cur_pivot + dir * real_t(safe_dist);
					desired_len = safe_dist;
					clipped_last_step = true;
				}
			}
		}
	}
	current_arm_length = desired_len;

	// Directional camera shake overlay.
	Vector3 shake_off;
	if (shake_intensity > 0.001f) {
		shake_time += double(p_delta);
		float osc = Math::sin(float(shake_time) * 58.0f) * 0.7f + Math::cos(float(shake_time) * 91.0f) * 0.3f;
		shake_off = shake_dir * real_t(osc * shake_intensity * 0.25f);
		shake_intensity = MAX(0.0f, shake_intensity - shake_decay * p_delta);
	}

	Vector3 final_cam_pos = desired_cam_pos + shake_off;
	if (mode == MODE_LOCK_ON && lock_target) {
		Vector3 focus = cur_pivot.lerp(lock_target->get_global_position(), real_t(0.55));
		if (final_cam_pos.distance_squared_to(focus) > real_t(0.01)) {
			camera->look_at_from_position(final_cam_pos, focus, Vector3(0, 1, 0));
		}
	} else {
		camera->set_global_transform(Transform3D(rot, final_cam_pos));
	}
}

void HybridCameraRig3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_camera();
			if (!Engine::get_singleton()->is_editor_hint()) {
				set_physics_process(true);
			}
		} break;
		case NOTIFICATION_PHYSICS_PROCESS: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				step_camera(float(get_physics_process_delta_time()));
			}
		} break;
	}
}

void HybridCameraRig3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_mode", "mode"), &HybridCameraRig3D::set_mode);
	ClassDB::bind_method(D_METHOD("get_mode"), &HybridCameraRig3D::get_mode);
	ClassDB::bind_method(D_METHOD("set_follow_target_path", "path"), &HybridCameraRig3D::set_follow_target_path);
	ClassDB::bind_method(D_METHOD("get_follow_target_path"), &HybridCameraRig3D::get_follow_target_path);
	ClassDB::bind_method(D_METHOD("set_lock_on_target_path", "path"), &HybridCameraRig3D::set_lock_on_target_path);
	ClassDB::bind_method(D_METHOD("get_lock_on_target_path"), &HybridCameraRig3D::get_lock_on_target_path);
	ClassDB::bind_method(D_METHOD("set_lock_on_target", "target"), &HybridCameraRig3D::set_lock_on_target);
	ClassDB::bind_method(D_METHOD("clear_lock_on"), &HybridCameraRig3D::clear_lock_on);
	ClassDB::bind_method(D_METHOD("set_arm_length", "length"), &HybridCameraRig3D::set_arm_length);
	ClassDB::bind_method(D_METHOD("get_arm_length"), &HybridCameraRig3D::get_arm_length);
	ClassDB::bind_method(D_METHOD("set_pivot_offset", "offset"), &HybridCameraRig3D::set_pivot_offset);
	ClassDB::bind_method(D_METHOD("get_pivot_offset"), &HybridCameraRig3D::get_pivot_offset);
	ClassDB::bind_method(D_METHOD("set_anti_clipping_enabled", "enabled"), &HybridCameraRig3D::set_anti_clipping_enabled);
	ClassDB::bind_method(D_METHOD("is_anti_clipping_enabled"), &HybridCameraRig3D::is_anti_clipping_enabled);
	ClassDB::bind_method(D_METHOD("set_collision_mask", "mask"), &HybridCameraRig3D::set_collision_mask);
	ClassDB::bind_method(D_METHOD("get_collision_mask"), &HybridCameraRig3D::get_collision_mask);

	ClassDB::bind_method(D_METHOD("add_look_input", "yaw_delta", "pitch_delta"), &HybridCameraRig3D::add_look_input);
	ClassDB::bind_method(D_METHOD("add_camera_shake", "intensity", "direction", "decay"), &HybridCameraRig3D::add_camera_shake, DEFVAL(Vector3(1, 0.4f, 0)), DEFVAL(6.0f));
	ClassDB::bind_method(D_METHOD("step_camera", "delta"), &HybridCameraRig3D::step_camera);
	ClassDB::bind_method(D_METHOD("get_camera"), &HybridCameraRig3D::get_camera);
	ClassDB::bind_method(D_METHOD("get_effective_arm_length"), &HybridCameraRig3D::get_effective_arm_length);
	ClassDB::bind_method(D_METHOD("is_clipped_against_wall"), &HybridCameraRig3D::is_clipped_against_wall);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "mode", PROPERTY_HINT_ENUM, "Third Person,Lock-On,Turn-Based / Dialogue,First Person"), "set_mode", "get_mode");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "follow_target_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_follow_target_path", "get_follow_target_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "lock_on_target_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_lock_on_target_path", "get_lock_on_target_path");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "arm_length", PROPERTY_HINT_RANGE, "0.5,24.0,0.1,suffix:m"), "set_arm_length", "get_arm_length");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "pivot_offset"), "set_pivot_offset", "get_pivot_offset");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "anti_clipping_enabled"), "set_anti_clipping_enabled", "is_anti_clipping_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "collision_mask", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_collision_mask", "get_collision_mask");

	BIND_ENUM_CONSTANT(MODE_THIRD_PERSON);
	BIND_ENUM_CONSTANT(MODE_LOCK_ON);
	BIND_ENUM_CONSTANT(MODE_TURN_BASED_DIALOGUE);
	BIND_ENUM_CONSTANT(MODE_FIRST_PERSON);
}

#endif // _3D_DISABLED
