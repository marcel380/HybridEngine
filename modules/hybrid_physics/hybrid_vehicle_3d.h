/**************************************************************************/
/*  hybrid_vehicle_3d.h                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/variant/binder_common.h"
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
	int grounded_wheels = 0;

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
	void step_vehicle(float p_delta);
	int get_grounded_wheel_count() const { return grounded_wheels; }
	float get_speed_kmh() const { return float(get_linear_velocity().length()) * 3.6f; }

	HybridVehicle3D();
};

VARIANT_ENUM_CAST(HybridVehicle3D::VehicleType);

#endif // _3D_DISABLED
