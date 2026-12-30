/**************************************************************************/
/*  hybrid_buoyancy_body_3d.h                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "scene/3d/physics/rigid_body_3d.h"

class HybridWater3D;

class HybridBuoyancyBody3D : public RigidBody3D {
	GDCLASS(HybridBuoyancyBody3D, RigidBody3D);

private:
	PackedVector3Array buoyancy_points; // Local-space hull sample probes (4 to 8+ points).
	NodePath water_path;
	float buoyancy_multiplier = 1.85f;
	float water_linear_drag = 2.2f;
	float water_angular_drag = 3.2f;
	float current_drift_factor = 1.0f;
	int submerged_point_count = 0;

	HybridWater3D *_resolve_water() const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_buoyancy_points(const PackedVector3Array &p_points);
	PackedVector3Array get_buoyancy_points() const { return buoyancy_points; }

	void generate_hull_points(const Vector3 &p_hull_size = Vector3(2.2f, 0.8f, 4.6f), int p_point_count = 6);

	void set_water_path(const NodePath &p_path);
	NodePath get_water_path() const { return water_path; }

	void set_buoyancy_multiplier(float p_mult);
	float get_buoyancy_multiplier() const { return buoyancy_multiplier; }

	void set_water_linear_drag(float p_drag);
	float get_water_linear_drag() const { return water_linear_drag; }

	void set_water_angular_drag(float p_drag);
	float get_water_angular_drag() const { return water_angular_drag; }

	void set_current_drift_factor(float p_factor);
	float get_current_drift_factor() const { return current_drift_factor; }

	int get_submerged_point_count() const { return submerged_point_count; }

	HybridBuoyancyBody3D();
};

#endif // _3D_DISABLED
