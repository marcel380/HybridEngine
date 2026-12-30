/**************************************************************************/
/*  hybrid_buoyancy_body_3d.cpp                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_buoyancy_body_3d.h"

#ifndef _3D_DISABLED

#include "hybrid_water_3d.h"

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

HybridBuoyancyBody3D::HybridBuoyancyBody3D() {
	// Default 4-corner boat hull probes so multi-point buoyancy works out of the box.
	generate_hull_points(Vector3(2.2f, 0.8f, 4.4f), 4);
}

void HybridBuoyancyBody3D::generate_hull_points(const Vector3 &p_hull_size, int p_point_count) {
	buoyancy_points.clear();
	float hx = float(p_hull_size.x) * 0.45f;
	float hy = -float(p_hull_size.y) * 0.35f;
	float hz = float(p_hull_size.z) * 0.45f;

	int count = CLAMP(p_point_count, 4, 8);
	// Bow & stern port/starboard corners (4 primary probes).
	buoyancy_points.push_back(Vector3(-hx, hy, -hz));
	buoyancy_points.push_back(Vector3(hx, hy, -hz));
	buoyancy_points.push_back(Vector3(-hx, hy, hz));
	buoyancy_points.push_back(Vector3(hx, hy, hz));

	if (count >= 6) {
		buoyancy_points.push_back(Vector3(-hx * 1.05f, hy, 0.0f));
		buoyancy_points.push_back(Vector3(hx * 1.05f, hy, 0.0f));
	}
	if (count >= 8) {
		buoyancy_points.push_back(Vector3(0.0f, hy - 0.12f, -hz * 1.1f));
		buoyancy_points.push_back(Vector3(0.0f, hy - 0.12f, hz * 1.1f));
	}
}

HybridWater3D *HybridBuoyancyBody3D::_resolve_water() const {
	if (!is_inside_tree()) {
		return nullptr;
	}
	if (!water_path.is_empty()) {
		if (HybridWater3D *w = Object::cast_to<HybridWater3D>(get_node_or_null(water_path))) {
			return w;
		}
	}
	if (Node *p = get_parent()) {
		for (int i = 0; i < p->get_child_count(); i++) {
			if (HybridWater3D *w = Object::cast_to<HybridWater3D>(p->get_child(i))) {
				return w;
			}
		}
	}
	return nullptr;
}

void HybridBuoyancyBody3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				set_physics_process(true);
			}
		} break;
		case NOTIFICATION_PHYSICS_PROCESS: {
			if (Engine::get_singleton()->is_editor_hint() || buoyancy_points.is_empty()) {
				return;
			}
			HybridWater3D *water = _resolve_water();
			if (!water) {
				submerged_point_count = 0;
				return;
			}

			const double dt = get_physics_process_delta_time();
			const Transform3D xf = get_global_transform();
			const int n = buoyancy_points.size();
			const float per_point_mass = MAX(0.05f, float(get_mass()) / float(n));
			const float g_accel = 9.81f;

			int sub_count = 0;
			Vector3 avg_flow;

			for (int i = 0; i < n; i++) {
				Vector3 world_pt = xf.xform(buoyancy_points[i]);
				float water_y = water->get_water_height_at(world_pt);
				float depth = water_y - float(world_pt.y);
				if (depth > 0.0f) {
					sub_count++;
					float clamped_d = CLAMP(depth, 0.0f, 2.5f);
					Vector3 rel_pos = world_pt - xf.origin;
					Vector3 up_force(0.0f, per_point_mass * g_accel * buoyancy_multiplier * clamped_d, 0.0f);
					apply_force(up_force, rel_pos);

					// Local vertical velocity damping at each hull probe eliminates bobbing instability.
					Vector3 pt_vel = get_linear_velocity() + get_angular_velocity().cross(rel_pos);
					Vector3 flow = water->get_flow_velocity_at(world_pt) * current_drift_factor;
					avg_flow += flow;
					Vector3 rel_v = pt_vel - flow;
					apply_force(-rel_v * (per_point_mass * water_linear_drag), rel_pos);
				}
			}

			submerged_point_count = sub_count;
			if (sub_count > 0) {
				float sub_ratio = float(sub_count) / float(n);
				Vector3 ang = get_angular_velocity();
				float ang_damp = CLAMP(1.0f - water_angular_drag * sub_ratio * float(dt), 0.0f, 1.0f);
				set_angular_velocity(ang * ang_damp);
			}
		} break;
	}
}

void HybridBuoyancyBody3D::set_buoyancy_points(const PackedVector3Array &p_points) { buoyancy_points = p_points; }
void HybridBuoyancyBody3D::set_water_path(const NodePath &p_path) { water_path = p_path; }
void HybridBuoyancyBody3D::set_buoyancy_multiplier(float p_mult) { buoyancy_multiplier = CLAMP(p_mult, 0.1f, 12.0f); }
void HybridBuoyancyBody3D::set_water_linear_drag(float p_drag) { water_linear_drag = CLAMP(p_drag, 0.0f, 20.0f); }
void HybridBuoyancyBody3D::set_water_angular_drag(float p_drag) { water_angular_drag = CLAMP(p_drag, 0.0f, 20.0f); }
void HybridBuoyancyBody3D::set_current_drift_factor(float p_factor) { current_drift_factor = CLAMP(p_factor, 0.0f, 5.0f); }

void HybridBuoyancyBody3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_buoyancy_points", "points"), &HybridBuoyancyBody3D::set_buoyancy_points);
	ClassDB::bind_method(D_METHOD("get_buoyancy_points"), &HybridBuoyancyBody3D::get_buoyancy_points);
	ClassDB::bind_method(D_METHOD("generate_hull_points", "hull_size", "point_count"), &HybridBuoyancyBody3D::generate_hull_points, DEFVAL(Vector3(2.2f, 0.8f, 4.6f)), DEFVAL(6));
	ClassDB::bind_method(D_METHOD("set_water_path", "path"), &HybridBuoyancyBody3D::set_water_path);
	ClassDB::bind_method(D_METHOD("get_water_path"), &HybridBuoyancyBody3D::get_water_path);
	ClassDB::bind_method(D_METHOD("set_buoyancy_multiplier", "multiplier"), &HybridBuoyancyBody3D::set_buoyancy_multiplier);
	ClassDB::bind_method(D_METHOD("get_buoyancy_multiplier"), &HybridBuoyancyBody3D::get_buoyancy_multiplier);
	ClassDB::bind_method(D_METHOD("set_water_linear_drag", "drag"), &HybridBuoyancyBody3D::set_water_linear_drag);
	ClassDB::bind_method(D_METHOD("get_water_linear_drag"), &HybridBuoyancyBody3D::get_water_linear_drag);
	ClassDB::bind_method(D_METHOD("set_water_angular_drag", "drag"), &HybridBuoyancyBody3D::set_water_angular_drag);
	ClassDB::bind_method(D_METHOD("get_water_angular_drag"), &HybridBuoyancyBody3D::get_water_angular_drag);
	ClassDB::bind_method(D_METHOD("set_current_drift_factor", "factor"), &HybridBuoyancyBody3D::set_current_drift_factor);
	ClassDB::bind_method(D_METHOD("get_current_drift_factor"), &HybridBuoyancyBody3D::get_current_drift_factor);
	ClassDB::bind_method(D_METHOD("get_submerged_point_count"), &HybridBuoyancyBody3D::get_submerged_point_count);

	ADD_PROPERTY(PropertyInfo(Variant::PACKED_VECTOR3_ARRAY, "buoyancy_points"), "set_buoyancy_points", "get_buoyancy_points");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "water_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HybridWater3D"), "set_water_path", "get_water_path");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "buoyancy_multiplier", PROPERTY_HINT_RANGE, "0.1,12.0,0.05"), "set_buoyancy_multiplier", "get_buoyancy_multiplier");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "water_linear_drag", PROPERTY_HINT_RANGE, "0.0,20.0,0.1"), "set_water_linear_drag", "get_water_linear_drag");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "water_angular_drag", PROPERTY_HINT_RANGE, "0.0,20.0,0.1"), "set_water_angular_drag", "get_water_angular_drag");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "current_drift_factor", PROPERTY_HINT_RANGE, "0.0,5.0,0.05"), "set_current_drift_factor", "get_current_drift_factor");
}

#endif // _3D_DISABLED
