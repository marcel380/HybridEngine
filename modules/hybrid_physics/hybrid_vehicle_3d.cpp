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

float HybridVehicle3D::_friction_for_surface_name(const String &p_surface) {
	String s = p_surface.strip_edges().to_lower();
	if (s == "ice" || s == "snow_ice") {
		return 0.14f;
	}
	if (s == "mud" || s == "swamp") {
		return 0.45f;
	}
	if (s == "water" || s == "wet" || s == "wet_asphalt") {
		return 0.58f;
	}
	if (s == "dirt" || s == "gravel" || s == "sand" || s == "grass") {
		return 0.72f;
	}
	return 1.05f; // Dry asphalt default.
}

float HybridVehicle3D::get_friction_for_surface(const String &p_surface) {
	return _friction_for_surface_name(p_surface);
}

void HybridVehicle3D::set_surface_override(const String &p_surface) {
	surface_override = p_surface.strip_edges().to_lower();
	if (!surface_override.is_empty()) {
		detected_surface = surface_override;
		current_surface_friction = _friction_for_surface_name(surface_override);
	}
}

String HybridVehicle3D::_detect_surface_from_collider(Object *p_collider, const Vector3 &p_hit_pos) const {
	if (!surface_override.is_empty()) {
		return surface_override;
	}
	if (!p_collider) {
		return "asphalt";
	}
	if (Node *n = Object::cast_to<Node>(p_collider)) {
		if (n->has_meta(SNAME("hybrid_surface_type"))) {
			return String(n->get_meta(SNAME("hybrid_surface_type"))).to_lower();
		}
		if (n->get_parent() && n->get_parent()->has_meta(SNAME("hybrid_surface_type"))) {
			return String(n->get_parent()->get_meta(SNAME("hybrid_surface_type"))).to_lower();
		}
		if (n->has_method(SNAME("get_surface_material_at"))) {
			return String(n->call(SNAME("get_surface_material_at"), p_hit_pos)).to_lower();
		}
		String low_name = String(n->get_name()).to_lower();
		if (low_name.contains("ice")) {
			return "ice";
		}
		if (low_name.contains("mud")) {
			return "mud";
		}
		if (low_name.contains("dirt") || low_name.contains("gravel") || low_name.contains("sand")) {
			return "dirt";
		}
		if (low_name.contains("water") || low_name.contains("wet")) {
			return "water";
		}
	}
	return "asphalt";
}

float HybridVehicle3D::evaluate_pacejka_force(float p_slip, float p_normal_load, float p_surface_mu) const {
	const float B = pacejka_B;
	const float C = pacejka_C;
	const float D = pacejka_D;
	const float E = pacejka_E;
	const float x = CLAMP(p_slip, -4.0f, 4.0f);
	const float bx = B * x;
	const float magic = D * Math::sin(C * Math::atan(bx - E * (bx - Math::atan(bx))));
	return MAX(0.0f, p_normal_load) * MAX(0.05f, p_surface_mu) * magic;
}

Dictionary HybridVehicle3D::get_wheel_telemetry() const {
	Dictionary d;
	d["surface"] = detected_surface;
	d["surface_friction"] = current_surface_friction;
	d["grounded_wheels"] = grounded_wheels;
	d["speed_kmh"] = get_speed_kmh();
	d["longitudinal_force"] = last_longitudinal_force;
	d["lateral_force"] = last_lateral_force;
	PackedFloat32Array loads;
	loads.resize(4);
	for (int i = 0; i < 4; i++) {
		loads.set(i, last_wheel_loads[i]);
	}
	d["wheel_normal_loads"] = loads;
	return d;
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

	// T035: Dynamic longitudinal & lateral weight transfer from body acceleration.
	const float dt_safe = MAX(0.002f, p_delta);
	const Vector3 cur_vel = get_linear_velocity();
	const Vector3 accel_w = (cur_vel - prev_linear_vel) / real_t(dt_safe);
	prev_linear_vel = cur_vel;
	const float long_accel = CLAMP(float(accel_w.dot(fwd)), -20.0f, 20.0f);
	const float lat_accel = CLAMP(float(accel_w.dot(right)), -20.0f, 20.0f);

	last_longitudinal_force = 0.0f;
	last_lateral_force = 0.0f;
	String primary_surface = surface_override.is_empty() ? String("asphalt") : surface_override;
	float primary_mu = _friction_for_surface_name(primary_surface);
	bool surface_sampled = false;

	for (int i = 0; i < n; i++) {
		last_wheel_loads[i] = 0.0f;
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
			Vector3 pt_vel = cur_vel + get_angular_velocity().cross(rel);
			float vel_up = float(pt_vel.dot(up));
			float spring_f = MAX(0.0f, comp * suspension_stiffness - vel_up * suspension_damping);
			apply_force(up * real_t(spring_f), rel);

			// Detect road/terrain surface friction under this wheel.
			String w_surf = _detect_surface_from_collider(ObjectDB::get_instance(res.collider_id), res.position);
			float w_mu = _friction_for_surface_name(w_surf);
			if (!surface_sampled) {
				primary_surface = w_surf;
				primary_mu = w_mu;
				surface_sampled = true;
			}

			// Normal tire load including weight transfer (front wheels 0,1 load up under braking; outer wheels load up in turns).
			bool is_front = (i < 2);
			bool is_right = (i % 2 == 1);
			float base_load = MAX(spring_f, float(get_mass()) * 9.81f * 0.25f);
			float wt_long = (is_front ? -long_accel : long_accel) * float(get_mass()) * weight_transfer_factor * 0.08f;
			float wt_lat = (is_right ? -lat_accel : lat_accel) * float(get_mass()) * weight_transfer_factor * 0.08f;
			float fz = MAX(100.0f, base_load + wt_long + wt_lat);
			last_wheel_loads[i] = fz;

			if (pacejka_enabled) {
				float fwd_speed = float(pt_vel.dot(fwd));
				float lat_speed = float(pt_vel.dot(right));
				// Lateral slip angle alpha & Pacejka lateral grip force.
				float slip_angle = Math::atan2(-lat_speed, MAX(1.5f, Math::abs(fwd_speed)));
				float handbrake_mul = (handbrake_active && !is_front) ? 0.35f : 1.0f;
				float f_lat = evaluate_pacejka_force(slip_angle, fz, w_mu * handbrake_mul);
				apply_force(right * real_t(f_lat), rel);
				last_lateral_force += f_lat;

				// Longitudinal drive + braking Pacejka force capped by tire friction circle!
				float f_long = 0.0f;
				if (brake_input > 0.01f || handbrake_active) {
					float b_amt = handbrake_active ? MAX(brake_input, 0.85f) : brake_input;
					float sgn = (fwd_speed >= 0.0f) ? 1.0f : -1.0f;
					float brake_slip = (Math::abs(fwd_speed) > 0.05f) ? (-sgn * CLAMP(b_amt * 0.85f, 0.05f, 0.95f)) : 0.0f;
					float max_tire_brake = evaluate_pacejka_force(brake_slip, fz, w_mu);
					float requested_brake = -sgn * brake_force * 0.25f * b_amt;
					f_long = (Math::abs(requested_brake) < Math::abs(max_tire_brake)) ? requested_brake : max_tire_brake;
				} else if (Math::abs(throttle_input) > 0.01f) {
					float drive_slip = throttle_input * 0.22f;
					float tire_cap = Math::abs(evaluate_pacejka_force(drive_slip, fz, w_mu));
					float req_drive = throttle_input * engine_force * 0.25f;
					f_long = CLAMP(req_drive, -tire_cap, tire_cap);
				}
				apply_force(fwd * real_t(f_long), rel);
				last_longitudinal_force += f_long;
			} else {
				// Legacy simplified lateral grip.
				float lat_speed = float(pt_vel.dot(right));
				apply_force(-right * real_t(lat_speed * float(get_mass()) * lateral_grip * 0.25f), rel);
			}
		}
	}

	detected_surface = primary_surface;
	current_surface_friction = primary_mu;

	// Anti-roll bar across left/right pairs prevents flipping during sharp turns.
	if (hits >= 2) {
		float front_diff = compressions[0] - compressions[1];
		float rear_diff = compressions[2] - compressions[3];
		apply_torque(fwd * real_t((front_diff + rear_diff) * anti_roll_stiffness));
		if (!pacejka_enabled) {
			apply_central_force(fwd * real_t(throttle_input * engine_force));
		}
		apply_torque(up * real_t(-steer_input * steer_torque * CLAMP(primary_mu, 0.25f, 1.2f)));
	}
	grounded_wheels = hits;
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
	ClassDB::bind_method(D_METHOD("set_brake", "brake"), &HybridVehicle3D::set_brake);
	ClassDB::bind_method(D_METHOD("get_brake"), &HybridVehicle3D::get_brake);
	ClassDB::bind_method(D_METHOD("set_handbrake", "active"), &HybridVehicle3D::set_handbrake);
	ClassDB::bind_method(D_METHOD("is_handbrake_active"), &HybridVehicle3D::is_handbrake_active);
	ClassDB::bind_method(D_METHOD("set_pacejka_enabled", "enabled"), &HybridVehicle3D::set_pacejka_enabled);
	ClassDB::bind_method(D_METHOD("is_pacejka_enabled"), &HybridVehicle3D::is_pacejka_enabled);
	ClassDB::bind_method(D_METHOD("set_surface_override", "surface"), &HybridVehicle3D::set_surface_override);
	ClassDB::bind_method(D_METHOD("get_surface_override"), &HybridVehicle3D::get_surface_override);
	ClassDB::bind_method(D_METHOD("get_current_surface"), &HybridVehicle3D::get_current_surface);
	ClassDB::bind_method(D_METHOD("get_surface_friction"), &HybridVehicle3D::get_surface_friction);
	ClassDB::bind_static_method("HybridVehicle3D", D_METHOD("get_friction_for_surface", "surface"), &HybridVehicle3D::get_friction_for_surface);
	ClassDB::bind_method(D_METHOD("evaluate_pacejka_force", "slip", "normal_load", "surface_mu"), &HybridVehicle3D::evaluate_pacejka_force);
	ClassDB::bind_method(D_METHOD("get_wheel_telemetry"), &HybridVehicle3D::get_wheel_telemetry);
	ClassDB::bind_method(D_METHOD("step_vehicle", "delta"), &HybridVehicle3D::step_vehicle);
	ClassDB::bind_method(D_METHOD("get_grounded_wheel_count"), &HybridVehicle3D::get_grounded_wheel_count);
	ClassDB::bind_method(D_METHOD("get_speed_kmh"), &HybridVehicle3D::get_speed_kmh);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "vehicle_type", PROPERTY_HINT_ENUM, "Wheeled,Mount,Boat"), "set_vehicle_type", "get_vehicle_type");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "engine_force", PROPERTY_HINT_RANGE, "0.0,100000.0,100.0"), "set_engine_force", "get_engine_force");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "steer_torque", PROPERTY_HINT_RANGE, "0.0,50000.0,50.0"), "set_steer_torque", "get_steer_torque");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "water_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HybridWater3D"), "set_water_path", "get_water_path");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "pacejka_enabled"), "set_pacejka_enabled", "is_pacejka_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "surface_override"), "set_surface_override", "get_surface_override");

	BIND_ENUM_CONSTANT(VEHICLE_WHEELED);
	BIND_ENUM_CONSTANT(VEHICLE_MOUNT);
	BIND_ENUM_CONSTANT(VEHICLE_BOAT);
}

#endif // _3D_DISABLED
