/**************************************************************************/
/*  hybrid_vehicle_3d.h                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "scene/3d/physics/rigid_body_3d.h"

class HybridVehicle3D : public RigidBody3D {
	GDCLASS(HybridVehicle3D, RigidBody3D);

public:
	enum VehicleType {
		VEHICLE_WHEELED = 0,
		VEHICLE_MOUNT = 1,
		VEHICLE_BOAT = 2,
	};

private:
	VehicleType vehicle_type = VEHICLE_WHEELED;
	PackedVector3Array wheel_or_hull_points;
	float engine_force = 3200.0f;
	float steer_torque = 1400.0f;
	float suspension_rest_length = 0.65f;
	float suspension_stiffness = 28000.0f;
	float suspension_damping = 3400.0f;
	float anti_roll_stiffness = 6500.0f;
	float lateral_grip = 5.5f;
	uint32_t ground_mask = 1;
	NodePath water_path;

	float throttle_input = 0.0f;
	float steer_input = 0.0f;
	float brake_input = 0.0f;
	bool handbrake_active = false;
	int grounded_wheels = 0;

	// T035: Pacejka Magic Formula tire parameters & per-surface friction detection.
	bool pacejka_enabled = true;
	float pacejka_B = 10.0f;
	float pacejka_C = 1.9f;
	float pacejka_D = 1.0f;
	float pacejka_E = 0.97f;
	float brake_force = 6800.0f;
	float weight_transfer_factor = 0.35f;
	String surface_override;
	String detected_surface = "asphalt";
	float current_surface_friction = 1.05f;
	Vector3 prev_linear_vel;
	float last_longitudinal_force = 0.0f;
	float last_lateral_force = 0.0f;
	float last_wheel_loads[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

	static float _friction_for_surface_name(const String &p_surface);
	String _detect_surface_from_collider(Object *p_collider, const Vector3 &p_hit_pos) const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_vehicle_type(VehicleType p_type) { vehicle_type = p_type; }
	VehicleType get_vehicle_type() const { return vehicle_type; }

	void set_engine_force(float p_f) { engine_force = MAX(0.0f, p_f); }
	float get_engine_force() const { return engine_force; }

	void set_steer_torque(float p_t) { steer_torque = MAX(0.0f, p_t); }
	float get_steer_torque() const { return steer_torque; }

	void set_water_path(const NodePath &p_path) { water_path = p_path; }
	NodePath get_water_path() const { return water_path; }

	void set_controls(float p_throttle, float p_steer);
	void set_brake(float p_brake) { brake_input = CLAMP(p_brake, 0.0f, 1.0f); }
	float get_brake() const { return brake_input; }
	void set_handbrake(bool p_active) { handbrake_active = p_active; }
	bool is_handbrake_active() const { return handbrake_active; }

	void set_pacejka_enabled(bool p_enabled) { pacejka_enabled = p_enabled; }
	bool is_pacejka_enabled() const { return pacejka_enabled; }
	void set_surface_override(const String &p_surface);
	String get_surface_override() const { return surface_override; }
	String get_current_surface() const { return detected_surface; }
	float get_surface_friction() const { return current_surface_friction; }
	static float get_friction_for_surface(const String &p_surface);
	float evaluate_pacejka_force(float p_slip, float p_normal_load, float p_surface_mu) const;
	Dictionary get_wheel_telemetry() const;

	void step_vehicle(float p_delta);
	int get_grounded_wheel_count() const { return grounded_wheels; }
	float get_speed_kmh() const { return float(get_linear_velocity().length()) * 3.6f; }

	HybridVehicle3D();
};

VARIANT_ENUM_CAST(HybridVehicle3D::VehicleType);

#endif // _3D_DISABLED
