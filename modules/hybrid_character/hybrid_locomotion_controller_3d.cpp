/**************************************************************************/
/*  hybrid_locomotion_controller_3d.cpp                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_locomotion_controller_3d.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

CharacterBody3D *HybridLocomotionController3D::_resolve_body() const {
	if (!is_inside_tree()) {
		return nullptr;
	}
	if (!body_path.is_empty()) {
		return Object::cast_to<CharacterBody3D>(get_node_or_null(body_path));
	}
	return Object::cast_to<CharacterBody3D>(get_parent());
}

Node *HybridLocomotionController3D::_resolve_water() const {
	if (!is_inside_tree()) {
		return nullptr;
	}
	if (!water_path.is_empty()) {
		return get_node_or_null(water_path);
	}
	Node *root = get_parent() ? get_parent()->get_parent() : nullptr;
	if (root) {
		for (int i = 0; i < root->get_child_count(); i++) {
			if (root->get_child(i)->is_class("HybridWater3D")) {
				return root->get_child(i);
			}
		}
	}
	return nullptr;
}

bool HybridLocomotionController3D::_detect_climb_wall(CharacterBody3D *p_body, const Vector3 &p_dir, Vector3 &r_normal) const {
	if (!p_body || p_body->get_world_3d().is_null()) {
		return false;
	}
	PhysicsDirectSpaceState3D *space = p_body->get_world_3d()->get_direct_space_state();
	if (!space) {
		return false;
	}
	Vector3 probe_dir = p_dir.length_squared() > real_t(1e-5) ? p_dir.normalized() : -p_body->get_global_transform().basis.get_column(2).normalized();
	PS3DT::RayParameters rp;
	rp.from = p_body->get_global_position() + Vector3(0.0f, 0.9f, 0.0f);
	rp.to = rp.from + probe_dir * real_t(climb_detect_distance);
	rp.collision_mask = climb_collision_mask;
	rp.collide_with_bodies = true;
	rp.exclude.insert(p_body->get_rid());
	PS3DT::RayResult res;
	if (space->intersect_ray(rp, res) && Math::abs(res.normal.y) < real_t(0.55)) {
		r_normal = res.normal;
		return true;
	}
	return false;
}

void HybridLocomotionController3D::set_state(LocomotionState p_state) {
	if (state != p_state) {
		LocomotionState prev = state;
		state = p_state;
		emit_signal(SNAME("state_changed"), int(prev), int(state));
	}
}

bool HybridLocomotionController3D::try_start_dodge(const Vector3 &p_direction) {
	if (stamina < 15.0f || state == STATE_DODGE || state == STATE_SWIM || state == STATE_DIVE) {
		return false;
	}
	stamina = MAX(0.0f, stamina - 15.0f);
	dodge_dir = p_direction.length_squared() > real_t(1e-5) ? Vector3(p_direction.x, 0, p_direction.z).normalized() : Vector3(0, 0, -1);
	dodge_timer = dodge_duration;
	set_state(STATE_DODGE);
	return true;
}

bool HybridLocomotionController3D::try_start_climb(const Vector3 &p_forward_dir) {
	CharacterBody3D *body = _resolve_body();
	if (!body || stamina < 8.0f) {
		return false;
	}
	Vector3 wall_n;
	if (_detect_climb_wall(body, p_forward_dir, wall_n)) {
		climb_wall_normal = wall_n;
		set_state(STATE_CLIMB);
		return true;
	}
	return false;
}

bool HybridLocomotionController3D::try_start_glide() {
	if (stamina < 5.0f || state == STATE_SWIM || state == STATE_DIVE) {
		return false;
	}
	set_state(STATE_GLIDE);
	return true;
}

void HybridLocomotionController3D::stop_glide() {
	if (state == STATE_GLIDE) {
		set_state(STATE_AIR);
	}
}

int HybridLocomotionController3D::step_locomotion(float p_delta, const Vector3 &p_move_input, bool p_sprint, bool p_jump_pressed, bool p_dive_pressed) {
	CharacterBody3D *body = _resolve_body();
	ERR_FAIL_NULL_V(body, int(state));

	Vector3 vel = body->get_velocity();
	Vector3 move_xz(p_move_input.x, 0.0f, p_move_input.z);
	if (move_xz.length_squared() > real_t(1.0)) {
		move_xz.normalize();
	}

	// Automatic HybridWater3D swimming / diving transition (#33).
	Node *water = _resolve_water();
	if (water && water->has_method(SNAME("get_water_height_at"))) {
		Vector3 bp = body->get_global_position();
		float water_y = float(water->call(SNAME("get_water_height_at"), bp));
		float depth = water_y - float(bp.y);
		if (depth > swim_surface_offset) {
			if (p_dive_pressed && stamina > 5.0f) {
				set_state(STATE_DIVE);
			} else if (state != STATE_SWIM && state != STATE_DIVE) {
				set_state(STATE_SWIM);
			}
		} else if (state == STATE_SWIM || state == STATE_DIVE) {
			set_state(body->is_on_floor() ? STATE_GROUND : STATE_AIR);
		}
	}

	switch (state) {
		case STATE_DODGE: {
			dodge_timer -= p_delta;
			vel.x = dodge_dir.x * real_t(dodge_speed);
			vel.z = dodge_dir.z * real_t(dodge_speed);
			if (dodge_timer <= 0.0f) {
				set_state(body->is_on_floor() ? STATE_GROUND : STATE_AIR);
			}
		} break;

		case STATE_CLIMB: {
			Vector3 wall_n;
			if (!_detect_climb_wall(body, -climb_wall_normal, wall_n) || stamina <= 0.1f) {
				// Reached ledge top or ran out of stamina -> ledge vault boost if moving upward!
				if (p_move_input.z < -0.1f || p_move_input.y > 0.1f) {
					vel = Vector3(-climb_wall_normal.x * 3.0f, 5.0f, -climb_wall_normal.z * 3.0f);
					set_state(STATE_LEDGE_GRAB);
				} else {
					set_state(STATE_AIR);
				}
			} else {
				climb_wall_normal = wall_n;
				Vector3 wall_right = Vector3(0, 1, 0).cross(wall_n).normalized();
				float up_in = float(-p_move_input.z + p_move_input.y);
				vel = wall_right * real_t(float(p_move_input.x) * climb_speed) + Vector3(0, up_in * climb_speed, 0);
				if (vel.length_squared() > real_t(0.05)) {
					stamina = MAX(0.0f, stamina - climb_stamina_cost * p_delta);
				}
				if (p_jump_pressed) {
					vel = wall_n * real_t(5.5f) + Vector3(0, jump_velocity * 0.85f, 0);
					set_state(STATE_AIR);
				}
			}
		} break;

		case STATE_GLIDE: {
			stamina = MAX(0.0f, stamina - glide_stamina_cost * p_delta);
			vel.x = move_xz.x * real_t(glide_speed) + wind_velocity.x * real_t(0.65f);
			vel.z = move_xz.z * real_t(glide_speed) + wind_velocity.z * real_t(0.65f);
			vel.y = real_t(-glide_sink_speed) + wind_velocity.y * real_t(0.85f);
			if (body->is_on_floor()) {
				set_state(STATE_GROUND);
			} else if (stamina <= 0.1f) {
				set_state(STATE_AIR);
			}
		} break;

		case STATE_SWIM:
		case STATE_DIVE: {
			Vector3 flow;
			if (water && water->has_method(SNAME("get_flow_velocity_at"))) {
				flow = Vector3(water->call(SNAME("get_flow_velocity_at"), body->get_global_position()));
			}
			vel.x = move_xz.x * real_t(swim_speed) + flow.x * real_t(0.7f);
			vel.z = move_xz.z * real_t(swim_speed) + flow.z * real_t(0.7f);
			if (state == STATE_DIVE) {
				vel.y = real_t(p_dive_pressed ? -3.2f : (p_jump_pressed ? 3.5f : 0.0f));
				stamina = MAX(0.0f, stamina - 8.0f * p_delta);
			} else {
				float target_y = float(body->get_global_position().y);
				if (water && water->has_method(SNAME("get_water_height_at"))) {
					target_y = float(water->call(SNAME("get_water_height_at"), body->get_global_position())) - swim_surface_offset;
				}
				vel.y = CLAMP(real_t(target_y - float(body->get_global_position().y)) * real_t(6.0f), real_t(-4.0f), real_t(4.0f));
				stamina = MIN(max_stamina, stamina + stamina_regen_rate * 0.45f * p_delta);
			}
		} break;

		case STATE_LEDGE_GRAB: {
			vel += custom_gravity_dir * real_t(gravity * 0.5f * p_delta);
			if (body->is_on_floor()) {
				set_state(STATE_GROUND);
			} else if (vel.y < real_t(0.0)) {
				set_state(STATE_AIR);
			}
		} break;

		case STATE_GROUND:
		case STATE_AIR:
		default: {
			bool sprinting = p_sprint && move_xz.length_squared() > real_t(0.05) && stamina > 1.0f;
			float speed = sprinting ? sprint_speed : walk_speed;
			if (sprinting) {
				stamina = MAX(0.0f, stamina - sprint_stamina_cost * p_delta);
			} else {
				stamina = MIN(max_stamina, stamina + stamina_regen_rate * p_delta);
			}
			vel.x = move_xz.x * real_t(speed);
			vel.z = move_xz.z * real_t(speed);

			if (body->is_on_floor()) {
				set_state(STATE_GROUND);
				if (p_jump_pressed) {
					vel -= custom_gravity_dir * real_t(jump_velocity);
					set_state(STATE_AIR);
				}
			} else {
				set_state(STATE_AIR);
				vel += custom_gravity_dir * real_t(gravity * p_delta);
				if (p_jump_pressed && vel.y < real_t(0.0)) {
					try_start_glide();
				}
			}
		} break;
	}

	body->set_velocity(vel);
	body->move_and_slide();
	return int(state);
}

void HybridLocomotionController3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_body_path", "path"), &HybridLocomotionController3D::set_body_path);
	ClassDB::bind_method(D_METHOD("get_body_path"), &HybridLocomotionController3D::get_body_path);
	ClassDB::bind_method(D_METHOD("set_water_path", "path"), &HybridLocomotionController3D::set_water_path);
	ClassDB::bind_method(D_METHOD("get_water_path"), &HybridLocomotionController3D::get_water_path);
	ClassDB::bind_method(D_METHOD("get_state"), &HybridLocomotionController3D::get_state);
	ClassDB::bind_method(D_METHOD("set_state", "state"), &HybridLocomotionController3D::set_state);
	ClassDB::bind_method(D_METHOD("get_stamina"), &HybridLocomotionController3D::get_stamina);
	ClassDB::bind_method(D_METHOD("get_max_stamina"), &HybridLocomotionController3D::get_max_stamina);
	ClassDB::bind_method(D_METHOD("set_max_stamina", "max_stamina"), &HybridLocomotionController3D::set_max_stamina);
	ClassDB::bind_method(D_METHOD("set_wind_velocity", "wind"), &HybridLocomotionController3D::set_wind_velocity);
	ClassDB::bind_method(D_METHOD("get_wind_velocity"), &HybridLocomotionController3D::get_wind_velocity);
	ClassDB::bind_method(D_METHOD("set_custom_gravity_direction", "direction"), &HybridLocomotionController3D::set_custom_gravity_direction);
	ClassDB::bind_method(D_METHOD("get_custom_gravity_direction"), &HybridLocomotionController3D::get_custom_gravity_direction);
	ClassDB::bind_method(D_METHOD("is_invulnerable"), &HybridLocomotionController3D::is_invulnerable);
	ClassDB::bind_method(D_METHOD("try_start_dodge", "direction"), &HybridLocomotionController3D::try_start_dodge);
	ClassDB::bind_method(D_METHOD("try_start_climb", "forward_dir"), &HybridLocomotionController3D::try_start_climb);
	ClassDB::bind_method(D_METHOD("try_start_glide"), &HybridLocomotionController3D::try_start_glide);
	ClassDB::bind_method(D_METHOD("stop_glide"), &HybridLocomotionController3D::stop_glide);
	ClassDB::bind_method(D_METHOD("step_locomotion", "delta", "move_input", "sprint", "jump_pressed", "dive_pressed"), &HybridLocomotionController3D::step_locomotion, DEFVAL(false), DEFVAL(false), DEFVAL(false));

	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "body_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "CharacterBody3D"), "set_body_path", "get_body_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "water_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HybridWater3D"), "set_water_path", "get_water_path");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_stamina", PROPERTY_HINT_RANGE, "10.0,1000.0,5.0"), "set_max_stamina", "get_max_stamina");

	BIND_ENUM_CONSTANT(STATE_GROUND);
	BIND_ENUM_CONSTANT(STATE_AIR);
	BIND_ENUM_CONSTANT(STATE_DODGE);
	BIND_ENUM_CONSTANT(STATE_CLIMB);
	BIND_ENUM_CONSTANT(STATE_GLIDE);
	BIND_ENUM_CONSTANT(STATE_SWIM);
	BIND_ENUM_CONSTANT(STATE_DIVE);
	BIND_ENUM_CONSTANT(STATE_LEDGE_GRAB);

	ADD_SIGNAL(MethodInfo("state_changed", PropertyInfo(Variant::INT, "old_state"), PropertyInfo(Variant::INT, "new_state")));
}

#endif // _3D_DISABLED
