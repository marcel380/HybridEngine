/**************************************************************************/
/*  hybrid_camera_rig_3d.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/variant/binder_common.h"
#include "scene/3d/node_3d.h"

class Camera3D;

class HybridCameraRig3D : public Node3D {
	GDCLASS(HybridCameraRig3D, Node3D);

public:
	enum CameraMode {
		MODE_THIRD_PERSON = 0,
		MODE_LOCK_ON = 1,
		MODE_TURN_BASED_DIALOGUE = 2,
		MODE_FIRST_PERSON = 3,
	};

private:
	CameraMode mode = MODE_THIRD_PERSON;
	NodePath follow_target_path;
	NodePath lock_on_target_path;
	Vector3 pivot_offset = Vector3(0.0f, 1.65f, 0.0f);
	Vector3 dialogue_shoulder_offset = Vector3(0.85f, 1.55f, 2.2f);
	float arm_length = 4.8f;
	float min_arm_length = 0.65f;
	float yaw_rad = 0.0f;
	float pitch_rad = -0.22f;
	float pitch_min_deg = -75.0f;
	float pitch_max_deg = 65.0f;
	float follow_damping = 12.0f;
	float rotation_damping = 14.0f;
	bool anti_clipping_enabled = true;
	float wall_margin = 0.32f;
	uint32_t collision_mask = 1;

	// Directional Camera Shake (#32 / #34).
	Vector3 shake_dir = Vector3(1, 0.5f, 0);
	float shake_intensity = 0.0f;
	float shake_decay = 6.0f;
	double shake_time = 0.0;

	Camera3D *camera = nullptr;
	float current_arm_length = 4.8f;
	bool clipped_last_step = false;

	void _ensure_camera();
	Node3D *_resolve_node(const NodePath &p_path) const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_mode(CameraMode p_mode) { mode = p_mode; }
	CameraMode get_mode() const { return mode; }

	void set_follow_target_path(const NodePath &p_path) { follow_target_path = p_path; }
	NodePath get_follow_target_path() const { return follow_target_path; }

	void set_lock_on_target_path(const NodePath &p_path) { lock_on_target_path = p_path; }
	NodePath get_lock_on_target_path() const { return lock_on_target_path; }

	void set_lock_on_target(Node3D *p_target);
	void clear_lock_on();

	void set_arm_length(float p_len) { arm_length = MAX(0.5f, p_len); }
	float get_arm_length() const { return arm_length; }

	void set_pivot_offset(const Vector3 &p_off) { pivot_offset = p_off; }
	Vector3 get_pivot_offset() const { return pivot_offset; }

	void set_anti_clipping_enabled(bool p_en) { anti_clipping_enabled = p_en; }
	bool is_anti_clipping_enabled() const { return anti_clipping_enabled; }

	void set_collision_mask(uint32_t p_mask) { collision_mask = p_mask; }
	uint32_t get_collision_mask() const { return collision_mask; }

	void add_look_input(float p_yaw_delta, float p_pitch_delta);
	void add_camera_shake(float p_intensity, const Vector3 &p_direction = Vector3(1, 0.4f, 0), float p_decay = 6.0f);
	void step_camera(float p_delta);

	Camera3D *get_camera() const { return camera; }
	float get_effective_arm_length() const { return current_arm_length; }
	bool is_clipped_against_wall() const { return clipped_last_step; }

	HybridCameraRig3D() = default;
};

VARIANT_ENUM_CAST(HybridCameraRig3D::CameraMode);

#endif // _3D_DISABLED
