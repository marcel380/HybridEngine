/**************************************************************************/
/*  hybrid_ai_sense_3d.cpp                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_ai_sense_3d.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

void HybridAISense3D::_update_alert_state() {
	AlertState next = ALERT_UNAWARE;
	if (suspicion >= 0.999f) {
		next = ALERT_DETECTED;
	} else if (suspicion >= 0.20f) {
		next = ALERT_SUSPICIOUS;
	}
	if (next != alert_state) {
		AlertState prev = alert_state;
		alert_state = next;
		emit_signal(SNAME("alert_state_changed"), int(prev), int(alert_state));
		if (alert_state == ALERT_DETECTED) {
			emit_signal(SNAME("target_spotted"), last_known_position);
		}
	}
}

void HybridAISense3D::set_suspicion(float p_val) {
	float next = CLAMP(p_val, 0.0f, 1.0f);
	if (Math::abs(next - suspicion) > 0.0001f) {
		suspicion = next;
		emit_signal(SNAME("suspicion_changed"), suspicion);
		_update_alert_state();
	}
}

bool HybridAISense3D::can_see_point(const Vector3 &p_world_point, const Array &p_exclude_rids) const {
	Transform3D xf = is_inside_tree() ? get_global_transform() : get_transform();
	Vector3 eye = xf.origin + Vector3(0.0f, eye_height, 0.0f);
	Vector3 to_target = p_world_point - eye;
	float dist = float(to_target.length());
	float eff_view = get_effective_view_distance();
	if (dist > eff_view || dist < 1e-4f) {
		return false;
	}

	Vector3 fwd = -xf.basis.get_column(2).normalized();
	Vector3 dir = to_target / real_t(dist);
	float cos_half_fov = Math::cos(Math::deg_to_rad(fov_deg * 0.5f));
	if (float(fwd.dot(dir)) < cos_half_fov) {
		return false;
	}

	if (is_inside_tree() && get_world_3d().is_valid()) {
		PhysicsDirectSpaceState3D *space = get_world_3d()->get_direct_space_state();
		if (space) {
			PS3DT::RayParameters rp;
			rp.from = eye;
			rp.to = p_world_point;
			rp.collision_mask = occlusion_mask;
			rp.collide_with_bodies = true;
			for (int i = 0; i < p_exclude_rids.size(); i++) {
				if (p_exclude_rids[i].get_type() == Variant::RID) {
					rp.exclude.insert(RID(p_exclude_rids[i]));
				}
			}
			PS3DT::RayResult res;
			if (space->intersect_ray(rp, res)) {
				// Occluded if hit point is meaningfully closer than the target point.
				if (float(eye.distance_to(res.position)) < dist - 0.15f) {
					return false;
				}
			}
		}
	}
	return true;
}

bool HybridAISense3D::step_vision(float p_delta, const Vector3 &p_target_world_pos, const Array &p_exclude_rids) {
	float dt = MAX(0.0f, p_delta);
	target_currently_visible = can_see_point(p_target_world_pos, p_exclude_rids);
	if (target_currently_visible) {
		last_known_position = p_target_world_pos;
		has_last_known = true;
		Transform3D xf = is_inside_tree() ? get_global_transform() : get_transform();
		float dist = float(xf.origin.distance_to(p_target_world_pos));
		float dist_factor = CLAMP(1.5f - (dist / MAX(1.0f, view_distance)), 0.4f, 1.5f);
		set_suspicion(suspicion + suspicion_rise_rate * dist_factor * dt);
	} else {
		set_suspicion(suspicion - suspicion_decay_rate * dt);
	}
	return target_currently_visible;
}

bool HybridAISense3D::notify_sound_event(const Vector3 &p_sound_world_pos, float p_loudness) {
	Vector3 pos = is_inside_tree() ? get_global_position() : get_position();
	float dist = float(pos.distance_to(p_sound_world_pos));
	float eff_radius = get_effective_hearing_radius() * CLAMP(p_loudness, 0.1f, 4.0f);
	if (dist <= eff_radius) {
		float intensity = CLAMP(1.0f - (dist / MAX(0.1f, eff_radius)), 0.05f, 1.0f);
		last_known_position = p_sound_world_pos;
		has_last_known = true;
		set_suspicion(suspicion + intensity * 0.65f);
		emit_signal(SNAME("sound_heard"), p_sound_world_pos, intensity);
		return true;
	}
	return false;
}

void HybridAISense3D::reset_memory() {
	has_last_known = false;
	target_currently_visible = false;
	last_known_position = Vector3();
	tracks.clear();
	set_suspicion(0.0f);
}

void HybridAISense3D::set_environment_modifiers(float p_ambient_light_01, float p_fog_01, float p_rain_01) {
	ambient_light_factor = CLAMP(p_ambient_light_01, 0.0f, 1.0f);
	fog_factor = CLAMP(p_fog_01, 0.0f, 1.0f);
	rain_noise_factor = CLAMP(p_rain_01, 0.0f, 1.0f);
}

void HybridAISense3D::sync_weather_environment(Node *p_sky_weather) {
	if (!p_sky_weather) {
		return;
	}
	float amb = 1.0f;
	if (p_sky_weather->has_method(SNAME("get_sun_direction"))) {
		Vector3 sdir = p_sky_weather->call(SNAME("get_sun_direction"));
		amb = CLAMP((float(sdir.y) + 0.1f) * 2.5f, 0.15f, 1.0f);
	}
	float wet = float(p_sky_weather->get(SNAME("wetness")));
	int wstate = int(p_sky_weather->get(SNAME("weather")));
	float fog = (wstate == 5) ? 0.85f : ((wstate == 2 || wstate == 3 || wstate == 4) ? 0.35f : 0.05f);
	float rain = (wstate == 3) ? 1.0f : ((wstate == 2) ? 0.75f : wet * 0.3f);
	set_environment_modifiers(amb, fog, rain);
}

float HybridAISense3D::get_effective_view_distance() const {
	float light_mul = Math::lerp(0.32f, 1.0f, ambient_light_factor);
	float fog_mul = CLAMP(1.0f - fog_factor * 0.62f, 0.22f, 1.0f);
	return MAX(1.5f, view_distance * light_mul * fog_mul);
}

float HybridAISense3D::get_effective_hearing_radius() const {
	float rain_mul = CLAMP(1.0f - rain_noise_factor * 0.55f, 0.35f, 1.0f);
	return MAX(1.5f, hearing_radius * rain_mul);
}

void HybridAISense3D::record_track_point(const Vector3 &p_world_pos, const StringName &p_tag, float p_lifetime_sec) {
	TrackPoint tp;
	tp.pos = p_world_pos;
	tp.tag = p_tag;
	tp.age = 0.0f;
	tp.lifetime = MAX(0.5f, p_lifetime_sec);
	if (tracks.size() >= 64) {
		tracks.remove_at(0);
	}
	tracks.push_back(tp);
}

void HybridAISense3D::step_tracks(float p_delta) {
	const float dt = MAX(0.0f, p_delta);
	Vector<TrackPoint> alive;
	for (int i = 0; i < tracks.size(); i++) {
		TrackPoint tp = tracks[i];
		tp.age += dt;
		if (tp.age < tp.lifetime) {
			alive.push_back(tp);
		}
	}
	tracks = alive;
}

Dictionary HybridAISense3D::find_freshest_track(float p_search_radius) const {
	Dictionary out;
	out["found"] = false;
	const Vector3 pos = is_inside_tree() ? get_global_position() : get_position();
	float best_age = 1e9f;
	int best_i = -1;
	for (int i = 0; i < tracks.size(); i++) {
		if (float(pos.distance_to(tracks[i].pos)) <= p_search_radius && tracks[i].age < best_age) {
			best_age = tracks[i].age;
			best_i = i;
		}
	}
	if (best_i >= 0) {
		out["found"] = true;
		out["position"] = tracks[best_i].pos;
		out["age"] = tracks[best_i].age;
		out["tag"] = tracks[best_i].tag;
	}
	return out;
}

void HybridAISense3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_fov_deg", "deg"), &HybridAISense3D::set_fov_deg);
	ClassDB::bind_method(D_METHOD("get_fov_deg"), &HybridAISense3D::get_fov_deg);
	ClassDB::bind_method(D_METHOD("set_view_distance", "distance"), &HybridAISense3D::set_view_distance);
	ClassDB::bind_method(D_METHOD("get_view_distance"), &HybridAISense3D::get_view_distance);
	ClassDB::bind_method(D_METHOD("set_hearing_radius", "radius"), &HybridAISense3D::set_hearing_radius);
	ClassDB::bind_method(D_METHOD("get_hearing_radius"), &HybridAISense3D::get_hearing_radius);
	ClassDB::bind_method(D_METHOD("set_occlusion_mask", "mask"), &HybridAISense3D::set_occlusion_mask);
	ClassDB::bind_method(D_METHOD("get_occlusion_mask"), &HybridAISense3D::get_occlusion_mask);
	ClassDB::bind_method(D_METHOD("can_see_point", "world_point", "exclude_rids"), &HybridAISense3D::can_see_point, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("step_vision", "delta", "target_world_pos", "exclude_rids"), &HybridAISense3D::step_vision, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("notify_sound_event", "sound_world_pos", "loudness"), &HybridAISense3D::notify_sound_event, DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("get_suspicion"), &HybridAISense3D::get_suspicion);
	ClassDB::bind_method(D_METHOD("set_suspicion", "value"), &HybridAISense3D::set_suspicion);
	ClassDB::bind_method(D_METHOD("get_alert_state"), &HybridAISense3D::get_alert_state);
	ClassDB::bind_method(D_METHOD("get_last_known_position"), &HybridAISense3D::get_last_known_position);
	ClassDB::bind_method(D_METHOD("has_memory"), &HybridAISense3D::has_memory);
	ClassDB::bind_method(D_METHOD("is_target_visible"), &HybridAISense3D::is_target_visible);
	ClassDB::bind_method(D_METHOD("reset_memory"), &HybridAISense3D::reset_memory);
	ClassDB::bind_method(D_METHOD("set_environment_modifiers", "ambient_light_01", "fog_01", "rain_01"), &HybridAISense3D::set_environment_modifiers);
	ClassDB::bind_method(D_METHOD("sync_weather_environment", "sky_weather"), &HybridAISense3D::sync_weather_environment);
	ClassDB::bind_method(D_METHOD("get_effective_view_distance"), &HybridAISense3D::get_effective_view_distance);
	ClassDB::bind_method(D_METHOD("get_effective_hearing_radius"), &HybridAISense3D::get_effective_hearing_radius);
	ClassDB::bind_method(D_METHOD("record_track_point", "world_pos", "tag", "lifetime_sec"), &HybridAISense3D::record_track_point, DEFVAL(SNAME("Footprint")), DEFVAL(20.0f));
	ClassDB::bind_method(D_METHOD("step_tracks", "delta"), &HybridAISense3D::step_tracks);
	ClassDB::bind_method(D_METHOD("find_freshest_track", "search_radius"), &HybridAISense3D::find_freshest_track, DEFVAL(12.0f));

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fov_deg", PROPERTY_HINT_RANGE, "10.0,360.0,1.0,suffix:deg"), "set_fov_deg", "get_fov_deg");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "view_distance", PROPERTY_HINT_RANGE, "1.0,200.0,0.5,suffix:m"), "set_view_distance", "get_view_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hearing_radius", PROPERTY_HINT_RANGE, "1.0,120.0,0.5,suffix:m"), "set_hearing_radius", "get_hearing_radius");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "occlusion_mask", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_occlusion_mask", "get_occlusion_mask");

	BIND_ENUM_CONSTANT(ALERT_UNAWARE);
	BIND_ENUM_CONSTANT(ALERT_SUSPICIOUS);
	BIND_ENUM_CONSTANT(ALERT_DETECTED);

	ADD_SIGNAL(MethodInfo("suspicion_changed", PropertyInfo(Variant::FLOAT, "suspicion")));
	ADD_SIGNAL(MethodInfo("alert_state_changed", PropertyInfo(Variant::INT, "old_state"), PropertyInfo(Variant::INT, "new_state")));
	ADD_SIGNAL(MethodInfo("target_spotted", PropertyInfo(Variant::VECTOR3, "position")));
	ADD_SIGNAL(MethodInfo("sound_heard", PropertyInfo(Variant::VECTOR3, "position"), PropertyInfo(Variant::FLOAT, "intensity")));
}

#endif // _3D_DISABLED
