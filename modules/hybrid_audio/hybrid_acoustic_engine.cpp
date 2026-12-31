/**************************************************************************/
/*  hybrid_acoustic_engine.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_acoustic_engine.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

// ======================== HybridReverbZone3D (#72) ========================

Vector<HybridReverbZone3D *> HybridReverbZone3D::active_zones;

HybridReverbZone3D::~HybridReverbZone3D() {
	active_zones.erase(this);
}

void HybridReverbZone3D::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		if (!active_zones.has(this)) {
			active_zones.push_back(this);
		}
	} else if (p_what == NOTIFICATION_EXIT_TREE) {
		active_zones.erase(this);
	}
}

float HybridReverbZone3D::compute_blend_weight(const Vector3 &p_world_pos) const {
	if (!enabled) {
		return 0.0f;
	}
	Vector3 local = is_inside_tree() ? to_local(p_world_pos) : (p_world_pos - get_position());
	Vector3 q(MAX(real_t(0.0), Math::abs(local.x) - extents.x), MAX(real_t(0.0), Math::abs(local.y) - extents.y), MAX(real_t(0.0), Math::abs(local.z) - extents.z));
	float outside_dist = float(q.length());
	if (outside_dist <= 0.0f) {
		return 1.0f;
	}
	if (outside_dist >= blend_distance) {
		return 0.0f;
	}
	return 1.0f - (outside_dist / blend_distance);
}

Dictionary HybridReverbZone3D::get_reverb_params() const {
	Dictionary d;
	d["preset"] = int(preset);
	switch (preset) {
		case REVERB_INTERIOR:
			d["room_size"] = 0.35f;
			d["damping"] = 0.65f;
			d["wet"] = 0.28f;
			break;
		case REVERB_CAVE:
			d["room_size"] = 0.82f;
			d["damping"] = 0.32f;
			d["wet"] = 0.55f;
			break;
		case REVERB_CATHEDRAL:
			d["room_size"] = 0.96f;
			d["damping"] = 0.20f;
			d["wet"] = 0.72f;
			break;
		case REVERB_FOREST:
		default:
			d["room_size"] = 0.45f;
			d["damping"] = 0.80f;
			d["wet"] = 0.16f;
			break;
	}
	return d;
}

Dictionary HybridReverbZone3D::evaluate_reverb_at(const Vector3 &p_world_pos) {
	Dictionary out;
	out["room_size"] = 0.15f;
	out["damping"] = 0.85f;
	out["wet"] = 0.0f;
	out["preset"] = int(REVERB_FOREST);

	HybridReverbZone3D *best = nullptr;
	float best_w = 0.0f;
	for (int i = 0; i < active_zones.size(); i++) {
		HybridReverbZone3D *z = active_zones[i];
		if (!z || !z->is_inside_tree()) {
			continue;
		}
		float w = z->compute_blend_weight(p_world_pos);
		if (w > 0.0f && (!best || z->get_priority() > best->get_priority() || (z->get_priority() == best->get_priority() && w > best_w))) {
			best = z;
			best_w = w;
		}
	}
	if (best) {
		Dictionary p = best->get_reverb_params();
		out["preset"] = p["preset"];
		out["room_size"] = Math::lerp(0.15f, float(p["room_size"]), best_w);
		out["damping"] = Math::lerp(0.85f, float(p["damping"]), best_w);
		out["wet"] = float(p["wet"]) * best_w;
		out["weight"] = best_w;
	}
	return out;
}

void HybridReverbZone3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_preset", "preset"), &HybridReverbZone3D::set_preset);
	ClassDB::bind_method(D_METHOD("get_preset"), &HybridReverbZone3D::get_preset);
	ClassDB::bind_method(D_METHOD("set_priority", "priority"), &HybridReverbZone3D::set_priority);
	ClassDB::bind_method(D_METHOD("get_priority"), &HybridReverbZone3D::get_priority);
	ClassDB::bind_method(D_METHOD("set_extents", "extents"), &HybridReverbZone3D::set_extents);
	ClassDB::bind_method(D_METHOD("get_extents"), &HybridReverbZone3D::get_extents);
	ClassDB::bind_method(D_METHOD("set_blend_distance", "distance"), &HybridReverbZone3D::set_blend_distance);
	ClassDB::bind_method(D_METHOD("get_blend_distance"), &HybridReverbZone3D::get_blend_distance);
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridReverbZone3D::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridReverbZone3D::is_enabled);
	ClassDB::bind_method(D_METHOD("compute_blend_weight", "world_pos"), &HybridReverbZone3D::compute_blend_weight);
	ClassDB::bind_method(D_METHOD("get_reverb_params"), &HybridReverbZone3D::get_reverb_params);
	ClassDB::bind_static_method("HybridReverbZone3D", D_METHOD("evaluate_reverb_at", "world_pos"), &HybridReverbZone3D::evaluate_reverb_at);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "preset", PROPERTY_HINT_ENUM, "Forest,Interior,Cave,Cathedral"), "set_preset", "get_preset");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "priority"), "set_priority", "get_priority");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "extents"), "set_extents", "get_extents");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "blend_distance", PROPERTY_HINT_RANGE, "0.1,50.0,0.1,suffix:m"), "set_blend_distance", "get_blend_distance");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");

	BIND_ENUM_CONSTANT(REVERB_FOREST);
	BIND_ENUM_CONSTANT(REVERB_INTERIOR);
	BIND_ENUM_CONSTANT(REVERB_CAVE);
	BIND_ENUM_CONSTANT(REVERB_CATHEDRAL);
}

// ======================== HybridAcousticEngine (#71) ========================

Dictionary HybridAcousticEngine::evaluate_occlusion(const Vector3 &p_listener_pos, const Vector3 &p_source_pos) const {
	Dictionary out;
	bool occluded = false;
	float occ_factor = 0.0f;

	if (is_inside_tree() && get_world_3d().is_valid()) {
		PhysicsDirectSpaceState3D *space = get_world_3d()->get_direct_space_state();
		if (space) {
			float dist = float(p_listener_pos.distance_to(p_source_pos));
			if (dist > 0.1f) {
				PS3DT::RayParameters rp;
				rp.from = p_listener_pos;
				rp.to = p_source_pos;
				rp.collision_mask = occlusion_mask;
				rp.collide_with_bodies = true;
				PS3DT::RayResult res;
				if (space->intersect_ray(rp, res) && float(p_listener_pos.distance_to(res.position)) < dist - 0.1f) {
					occluded = true;
					occ_factor = 0.85f;
				}
			}
		}
	}

	// Logarithmic frequency interpolation matches human pitch/octave perception accurately.
	float cutoff = normal_cutoff_hz * Math::pow(occluded_cutoff_hz / MAX(1.0f, normal_cutoff_hz), occ_factor);
	if (underwater) {
		cutoff = MIN(cutoff, underwater_cutoff_hz);
	}
	out["occluded"] = occluded;
	out["occlusion_factor"] = occ_factor;
	out["lowpass_hz"] = cutoff;
	out["attenuation_db"] = occluded ? -9.5f : 0.0f;
	return out;
}

bool HybridAcousticEngine::update_underwater_state(const Vector3 &p_camera_pos, Node *p_water_override) {
	Node *water = p_water_override;
	if (!water && !water_path.is_empty() && is_inside_tree()) {
		water = get_node_or_null(water_path);
	}
	bool next_uw = false;
	if (water) {
		if (water->has_method(SNAME("is_camera_underwater"))) {
			next_uw = bool(water->call(SNAME("is_camera_underwater")));
		}
		if (!next_uw && water->has_method(SNAME("get_water_height_at"))) {
			float wy = float(water->call(SNAME("get_water_height_at"), p_camera_pos));
			next_uw = float(p_camera_pos.y) < wy - 0.05f;
		}
	}
	if (next_uw != underwater) {
		underwater = next_uw;
		emit_signal(SNAME("underwater_changed"), underwater);
	}
	current_cutoff_hz = underwater ? underwater_cutoff_hz : normal_cutoff_hz;
	return underwater;
}

static bool _ray_aabb_distance(const Vector3 &p_orig, const Vector3 &p_dir, real_t p_max_dist, const AABB &p_box, real_t &r_hit_dist) {
	real_t tmin = 0.0;
	real_t tmax = p_max_dist;
	const Vector3 bmin = p_box.position;
	const Vector3 bmax = p_box.position + p_box.size;
	for (int axis = 0; axis < 3; axis++) {
		if (Math::abs(p_dir[axis]) < real_t(1e-7)) {
			if (p_orig[axis] < bmin[axis] || p_orig[axis] > bmax[axis]) {
				return false;
			}
		} else {
			real_t inv_d = real_t(1.0) / p_dir[axis];
			real_t t1 = (bmin[axis] - p_orig[axis]) * inv_d;
			real_t t2 = (bmax[axis] - p_orig[axis]) * inv_d;
			if (t1 > t2) {
				real_t tmp = t1;
				t1 = t2;
				t2 = tmp;
			}
			tmin = MAX(tmin, t1);
			tmax = MIN(tmax, t2);
			if (tmin > tmax) {
				return false;
			}
		}
	}
	if (tmin > real_t(0.01) && tmin <= p_max_dist) {
		r_hit_dist = tmin;
		return true;
	}
	return false;
}

Dictionary HybridAcousticEngine::trace_room_acoustics(const Vector3 &p_source_pos, int p_ray_count, real_t p_max_dist, const TypedArray<AABB> &p_virtual_walls) {
	const int rays = CLAMP(p_ray_count, 4, 16);
	const real_t max_d = MAX(real_t(2.0), p_max_dist);
	PhysicsDirectSpaceState3D *space = nullptr;
	if (is_inside_tree() && get_world_3d().is_valid()) {
		space = get_world_3d()->get_direct_space_state();
	}

	int hit_count = 0;
	real_t hit_dist_sum = 0.0;
	real_t min_hit_dist = max_d;

	for (int i = 0; i < rays; i++) {
		// Golden-angle Fibonacci hemisphere/sphere directions amortized by cursor.
		const int idx = i;
		const real_t y = real_t(1.0) - (real_t(idx) + real_t(0.5)) * (real_t(2.0) / real_t(rays));
		const real_t r = Math::sqrt(MAX(real_t(0.0), real_t(1.0) - y * y));
		const real_t theta = real_t(idx + amortized_ray_cursor) * real_t(2.399963229728653);
		const Vector3 dir = Vector3(Math::cos(theta) * r, y, Math::sin(theta) * r).normalized();

		bool hit = false;
		real_t best_d = max_d;

		if (space) {
			PS3DT::RayParameters rp;
			rp.from = p_source_pos;
			rp.to = p_source_pos + dir * max_d;
			rp.collision_mask = occlusion_mask;
			rp.collide_with_bodies = true;
			PS3DT::RayResult rr;
			if (space->intersect_ray(rp, rr)) {
				hit = true;
				best_d = p_source_pos.distance_to(rr.position);
			}
		}

		for (int w = 0; w < p_virtual_walls.size(); w++) {
			real_t d = max_d;
			if (_ray_aabb_distance(p_source_pos, dir, best_d, AABB(p_virtual_walls[w]), d)) {
				hit = true;
				best_d = MIN(best_d, d);
			}
		}

		if (hit) {
			hit_count++;
			hit_dist_sum += best_d;
			min_hit_dist = MIN(min_hit_dist, best_d);
		}
	}
	amortized_ray_cursor = (amortized_ray_cursor + 1) % 64;

	const float hit_ratio = float(hit_count) / float(rays);
	const float avg_dist = hit_count > 0 ? float(hit_dist_sum / real_t(hit_count)) : float(max_d);
	const float room_size = CLAMP((avg_dist / float(max_d)) * hit_ratio, 0.0f, 1.0f);
	// Sabine-inspired RT60 approximation scaled by enclosure ratio.
	const float rt60 = CLAMP(0.12f + hit_ratio * (0.25f + avg_dist * 0.065f), 0.1f, 4.5f);
	const float early_refl_ms = hit_count > 0 ? (float(min_hit_dist) * 2.0f / 343.0f) * 1000.0f : 0.0f;

	Dictionary out;
	out["rays_cast"] = rays;
	out["hits"] = hit_count;
	out["hit_ratio"] = hit_ratio;
	out["avg_hit_distance"] = avg_dist;
	out["estimated_room_size"] = room_size;
	out["estimated_rt60_sec"] = rt60;
	out["early_reflections_ms"] = early_refl_ms;
	out["is_enclosed"] = hit_ratio >= 0.6f;
	return out;
}

Dictionary HybridAcousticEngine::compute_doppler_and_air_absorption(const Vector3 &p_listener_pos, const Vector3 &p_listener_vel, const Vector3 &p_source_pos, const Vector3 &p_source_vel, float p_humidity_01, float p_speed_of_sound) const {
	const float c = MAX(100.0f, p_speed_of_sound);
	const Vector3 delta = p_source_pos - p_listener_pos;
	const float dist = float(delta.length());
	Vector3 dir = dist > 1e-4f ? (delta / real_t(dist)) : Vector3(0, 0, -1);

	// Radial velocities along line from listener to source.
	const float v_listener = float(p_listener_vel.dot(dir));
	const float v_source = float(p_source_vel.dot(dir));
	const float denom = MAX(20.0f, c + v_source);
	const float pitch = CLAMP((c + v_listener) / denom, 0.5f, 2.0f);

	// High-frequency atmospheric absorption increases with distance and drier air.
	const float hum = CLAMP(p_humidity_01, 0.0f, 1.0f);
	const float absorb_coeff = Math::lerp(0.018f, 0.008f, hum);
	const float air_lp = CLAMP(20000.0f * Math::exp(-absorb_coeff * dist), 1200.0f, 20000.0f);
	const float air_att_db = -MIN(18.0f, dist * absorb_coeff * 2.5f);

	Dictionary out;
	out["distance_m"] = dist;
	out["pitch_scale"] = pitch;
	out["air_lowpass_hz"] = air_lp;
	out["air_attenuation_db"] = air_att_db;
	return out;
}

Dictionary HybridAcousticEngine::preview_editor_acoustics(const Vector3 &p_camera_pos, const Vector3 &p_source_pos, Node *p_water_override) {
	update_underwater_state(p_camera_pos, p_water_override);
	Dictionary occ = evaluate_occlusion(p_camera_pos, p_source_pos);
	occ["underwater"] = underwater;
	occ["active_lowpass_hz"] = MIN(float(occ.get("lowpass_hz", normal_cutoff_hz)), current_cutoff_hz);
	return occ;
}

void HybridAcousticEngine::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_occlusion_mask", "mask"), &HybridAcousticEngine::set_occlusion_mask);
	ClassDB::bind_method(D_METHOD("get_occlusion_mask"), &HybridAcousticEngine::get_occlusion_mask);
	ClassDB::bind_method(D_METHOD("set_water_path", "path"), &HybridAcousticEngine::set_water_path);
	ClassDB::bind_method(D_METHOD("get_water_path"), &HybridAcousticEngine::get_water_path);
	ClassDB::bind_method(D_METHOD("evaluate_occlusion", "listener_pos", "source_pos"), &HybridAcousticEngine::evaluate_occlusion);
	ClassDB::bind_method(D_METHOD("update_underwater_state", "camera_pos", "water_override"), &HybridAcousticEngine::update_underwater_state, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("is_underwater"), &HybridAcousticEngine::is_underwater);
	ClassDB::bind_method(D_METHOD("get_active_lowpass_hz"), &HybridAcousticEngine::get_active_lowpass_hz);
	ClassDB::bind_method(D_METHOD("trace_room_acoustics", "source_pos", "ray_count", "max_dist", "virtual_walls"), &HybridAcousticEngine::trace_room_acoustics, DEFVAL(8), DEFVAL(40.0), DEFVAL(TypedArray<AABB>()));
	ClassDB::bind_method(D_METHOD("compute_doppler_and_air_absorption", "listener_pos", "listener_vel", "source_pos", "source_vel", "humidity_01", "speed_of_sound"), &HybridAcousticEngine::compute_doppler_and_air_absorption, DEFVAL(0.5f), DEFVAL(343.0f));
	ClassDB::bind_method(D_METHOD("preview_editor_acoustics", "camera_pos", "source_pos", "water_override"), &HybridAcousticEngine::preview_editor_acoustics, DEFVAL(Variant()));

	ADD_PROPERTY(PropertyInfo(Variant::INT, "occlusion_mask", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_occlusion_mask", "get_occlusion_mask");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "water_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HybridWater3D"), "set_water_path", "get_water_path");

	ADD_SIGNAL(MethodInfo("underwater_changed", PropertyInfo(Variant::BOOL, "underwater")));
}

#endif // _3D_DISABLED
