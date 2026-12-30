/**************************************************************************/
/*  hybrid_vehicle_3d.cpp                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_vehicle_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

HybridVehicle3D::HybridVehicle3D() {
	set_mass(950.0f);
	wheel_or_hull_points.push_back(Vector3(-0.95f, -0.35f, -1.55f)); // FL
	wheel_or_hull_points.push_back(Vector3(0.95f, -0.35f, -1.55f));  // FR
	wheel_or_hull_points.push_back(Vector3(-0.95f, -0.35f, 1.55f));  // RL
	wheel_or_hull_points.push_back(Vector3(0.95f, -0.35f, 1.55f));   // RR
}

void HybridVehicle3D::set_controls(float p_throttle, float p_steer) {
	throttle_input = CLAMP(p_throttle, -1.0f, 1.0f);
	steer_input = CLAMP(p_steer, -1.0f, 1.0f);
}

void HybridVehicle3D::step_vehicle(float p_delta) {
	if (!is_inside_tree()) {
		return;
	}
	Transform3D xf = get_global_transform();
	Vector3 fwd = -xf.basis.get_column(2).normalized();
	Vector3 up = xf.basis.get_column(1).normalized();
	Vector3 right = xf.basis.get_column(0).normalized();

	if (vehicle_type == VEHICLE_BOAT) {
		Node *water = (!water_path.is_empty()) ? get_node_or_null(water_path) : nullptr;
		if (!water && get_parent()) {
			for (int i = 0; i < get_parent()->get_child_count(); i++) {
				if (get_parent()->get_child(i)->is_class("HybridWater3D")) {
					water = get_parent()->get_child(i);
					break;
				}
			}
		}
		if (water && water->has_method(SNAME("get_water_height_at"))) {
			int sub = 0;
			int n = wheel_or_hull_points.size();
			float per_m = float(get_mass()) / float(MAX(1, n));
			for (int i = 0; i < n; i++) {
				Vector3 wp = xf.xform(wheel_or_hull_points[i]);
				float wy = float(water->call(SNAME("get_water_height_at"), wp));
				float depth = wy - float(wp.y);
				if (depth > 0.0f) {
					sub++;
					Vector3 rel = wp - xf.origin;
					apply_force(Vector3(0, per_m * 9.81f * 1.9f * CLAMP(depth, 0.0f, 2.5f), 0), rel);
					Vector3 flow;
					if (water->has_method(SNAME("get_flow_velocity_at"))) {
						flow = Vector3(water->call(SNAME("get_flow_velocity_at"), wp));
					}
					Vector3 pt_vel = get_linear_velocity() + get_angular_velocity().cross(rel) - flow;
					apply_force(-pt_vel * (per_m * 2.4f), rel);
				}
			}
			grounded_wheels = sub;
			if (sub > 0) {
				apply_central_force(fwd * real_t(throttle_input * engine_force));
				apply_torque(Vector3(0, -steer_input * steer_torque, 0));
			}
		}
		return;
	}

	// Wheeled / Mount raycast suspension with anti-roll stabilization.
	PhysicsDirectSpaceState3D *space = get_world_3d().is_valid() ? get_world_3d()->get_direct_space_state() : nullptr;
	if (!space) {
		return;
	}

	int hits = 0;
	float compressions[4] = { 0, 0, 0, 0 };
	int n = MIN(4, wheel_or_hull_points.size());

	for (int i = 0; i < n; i++) {
		Vector3 wp = xf.xform(wheel_or_hull_points[i]);
		PS3DT::RayParameters rp;
		rp.from = wp;
		rp.to = wp - up * real_t(suspension_rest_length);
		rp.collision_mask = ground_mask;
		rp.collide_with_bodies = true;
		rp.exclude.insert(get_rid());
		PS3DT::RayResult res;
		if (space->intersect_ray(rp, res)) {
			hits++;
			float dist = float(wp.distance_to(res.position));
			float comp = CLAMP(suspension_rest_length - dist, 0.0f, suspension_rest_length);
			compressions[i] = comp;
			Vector3 rel = wp - xf.origin;
			Vector3 pt_vel = get_linear_velocity() + get_angular_velocity().cross(rel);
			float vel_up = float(pt_vel.dot(up));
			float spring_f = MAX(0.0f, comp * suspension_stiffness - vel_up * suspension_damping);
			apply_force(up * real_t(spring_f), rel);

			// Lateral tire grip eliminates uncontrollable sliding.
			float lat_speed = float(pt_vel.dot(right));
			apply_force(-right * real_t(lat_speed * float(get_mass()) * lateral_grip * 0.25f), rel);
		}
	}

	// Anti-roll bar across left/right pairs prevents flipping during sharp turns.
	if (hits >= 2) {
		float front_diff = compressions[0] - compressions[1];
		float rear_diff = compressions[2] - compressions[3];
		apply_torque(fwd * real_t((front_diff + rear_diff) * anti_roll_stiffness));
		apply_central_force(fwd * real_t(throttle_input * engine_force));
		apply_torque(up * real_t(-steer_input * steer_torque));
	}
	grounded_wheels = hits;
	(void)p_delta;
}

void HybridVehicle3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				set_physics_process(true);
			}
		} break;
		case NOTIFICATION_PHYSICS_PROCESS: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				step_vehicle(float(get_physics_process_delta_time()));
			}
		} break;
	}
}

void HybridVehicle3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_vehicle_type", "type"), &HybridVehicle3D::set_vehicle_type);
	ClassDB::bind_method(D_METHOD("get_vehicle_type"), &HybridVehicle3D::get_vehicle_type);
	ClassDB::bind_method(D_METHOD("set_engine_force", "force"), &HybridVehicle3D::set_engine_force);
	ClassDB::bind_method(D_METHOD("get_engine_force"), &HybridVehicle3D::get_engine_force);
	ClassDB::bind_method(D_METHOD("set_steer_torque", "torque"), &HybridVehicle3D::set_steer_torque);
	ClassDB::bind_method(D_METHOD("get_steer_torque"), &HybridVehicle3D::get_steer_torque);
	ClassDB::bind_method(D_METHOD("set_water_path", "path"), &HybridVehicle3D::set_water_path);
	ClassDB::bind_method(D_METHOD("get_water_path"), &HybridVehicle3D::get_water_path);
	ClassDB::bind_method(D_METHOD("set_controls", "throttle", "steer"), &HybridVehicle3D::set_controls);
	ClassDB::bind_method(D_METHOD("step_vehicle", "delta"), &HybridVehicle3D::step_vehicle);
	ClassDB::bind_method(D_METHOD("get_grounded_wheel_count"), &HybridVehicle3D::get_grounded_wheel_count);
	ClassDB::bind_method(D_METHOD("get_speed_kmh"), &HybridVehicle3D::get_speed_kmh);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "vehicle_type", PROPERTY_HINT_ENUM, "Wheeled,Mount,Boat"), "set_vehicle_type", "get_vehicle_type");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "engine_force", PROPERTY_HINT_RANGE, "0.0,100000.0,100.0"), "set_engine_force", "get_engine_force");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "steer_torque", PROPERTY_HINT_RANGE, "0.0,50000.0,50.0"), "set_steer_torque", "get_steer_torque");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "water_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HybridWater3D"), "set_water_path", "get_water_path");

	BIND_ENUM_CONSTANT(VEHICLE_WHEELED);
	BIND_ENUM_CONSTANT(VEHICLE_MOUNT);
	BIND_ENUM_CONSTANT(VEHICLE_BOAT);
}

#endif // _3D_DISABLED
