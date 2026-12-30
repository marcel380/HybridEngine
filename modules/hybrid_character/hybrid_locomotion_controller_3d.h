/**************************************************************************/
/*  hybrid_locomotion_controller_3d.h                                     */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/variant/binder_common.h"
#include "scene/main/node.h"

class CharacterBody3D;

class HybridLocomotionController3D : public Node {
	GDCLASS(HybridLocomotionController3D, Node);

public:
	enum LocomotionState {
		STATE_GROUND = 0,
		STATE_AIR = 1,
		STATE_DODGE = 2,
		STATE_CLIMB = 3,
		STATE_GLIDE = 4,
		STATE_SWIM = 5,
		STATE_DIVE = 6,
		STATE_LEDGE_GRAB = 7,
	};

private:
	NodePath body_path;
	NodePath water_path;

	LocomotionState state = STATE_GROUND;
	float walk_speed = 5.2f;
	float sprint_speed = 9.0f;
	float jump_velocity = 7.4f;
	float gravity = 18.0f;
	Vector3 custom_gravity_dir = Vector3(0, -1, 0);

	// Stamina & Dodge i-frames.
	float max_stamina = 100.0f;
	float stamina = 100.0f;
	float stamina_regen_rate = 22.0f;
	float sprint_stamina_cost = 18.0f;
	float climb_stamina_cost = 14.0f;
	float glide_stamina_cost = 6.0f;
	float dodge_speed = 13.5f;
	float dodge_duration = 0.32f;
	float dodge_iframe_duration = 0.24f;
	float dodge_timer = 0.0f;
	Vector3 dodge_dir;

	// Climb, Glide, Swim.
	float climb_speed = 3.2f;
	float climb_detect_distance = 0.85f;
	Vector3 climb_wall_normal = Vector3(0, 0, 1);
	float glide_speed = 7.8f;
	float glide_sink_speed = 1.6f;
	Vector3 wind_velocity;
	float swim_speed = 4.6f;
	float swim_surface_offset = 0.45f;
	uint32_t climb_collision_mask = 1;

	CharacterBody3D *_resolve_body() const;
	Node *_resolve_water() const;
	bool _detect_climb_wall(CharacterBody3D *p_body, const Vector3 &p_dir, Vector3 &r_normal) const;

protected:
	static void _bind_methods();

public:
	void set_body_path(const NodePath &p_path) { body_path = p_path; }
	NodePath get_body_path() const { return body_path; }

	void set_water_path(const NodePath &p_path) { water_path = p_path; }
	NodePath get_water_path() const { return water_path; }

	LocomotionState get_state() const { return state; }
	void set_state(LocomotionState p_state);

	float get_stamina() const { return stamina; }
	float get_max_stamina() const { return max_stamina; }
	void set_max_stamina(float p_max) { max_stamina = MAX(10.0f, p_max); stamina = MIN(stamina, max_stamina); }

	void set_wind_velocity(const Vector3 &p_wind) { wind_velocity = p_wind; }
	Vector3 get_wind_velocity() const { return wind_velocity; }

	void set_custom_gravity_direction(const Vector3 &p_dir) { custom_gravity_dir = p_dir.length_squared() > real_t(1e-5) ? p_dir.normalized() : Vector3(0, -1, 0); }
	Vector3 get_custom_gravity_direction() const { return custom_gravity_dir; }

	bool is_invulnerable() const { return state == STATE_DODGE && dodge_timer > (dodge_duration - dodge_iframe_duration); }
	bool try_start_dodge(const Vector3 &p_direction);
	bool try_start_climb(const Vector3 &p_forward_dir);
	bool try_start_glide();
	void stop_glide();

	int step_locomotion(float p_delta, const Vector3 &p_move_input, bool p_sprint = false, bool p_jump_pressed = false, bool p_dive_pressed = false);

	HybridLocomotionController3D() = default;
};

VARIANT_ENUM_CAST(HybridLocomotionController3D::LocomotionState);

#endif // _3D_DISABLED
