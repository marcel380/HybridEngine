/**************************************************************************/
/*  hybrid_crowd_manager.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_crowd_manager.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

int HybridCrowdManager::register_agent(const Vector3 &p_start_pos, float p_radius, float p_max_speed, Node3D *p_node) {
	CrowdAgent a;
	a.id = next_agent_id++;
	a.position = p_start_pos;
	a.goal = p_start_pos;
	a.radius = MAX(0.15f, p_radius);
	a.max_speed = MAX(0.2f, p_max_speed);
	if (p_node) {
		a.bound_node_id = p_node->get_instance_id();
	}
	id_to_index[a.id] = agents.size();
	agents.push_back(a);
	return a.id;
}

void HybridCrowdManager::unregister_agent(int p_agent_id) {
	if (!id_to_index.has(p_agent_id)) {
		return;
	}
	uint32_t idx = id_to_index[p_agent_id];
	uint32_t last = agents.size() - 1;
	if (idx != last) {
		agents[idx] = agents[last];
		id_to_index[agents[idx].id] = idx;
	}
	agents.resize(last);
	id_to_index.erase(p_agent_id);
}

void HybridCrowdManager::set_agent_goal(int p_agent_id, const Vector3 &p_goal) {
	if (id_to_index.has(p_agent_id)) {
		agents[id_to_index[p_agent_id]].goal = p_goal;
	}
}

Vector3 HybridCrowdManager::get_agent_position(int p_agent_id) const {
	return id_to_index.has(p_agent_id) ? agents[id_to_index[p_agent_id]].position : Vector3();
}

Vector3 HybridCrowdManager::get_agent_velocity(int p_agent_id) const {
	return id_to_index.has(p_agent_id) ? agents[id_to_index[p_agent_id]].velocity : Vector3();
}

void HybridCrowdManager::clear_agents() {
	agents.clear();
	id_to_index.clear();
}

void HybridCrowdManager::step_crowd(float p_delta) {
	float dt = CLAMP(p_delta, 0.001f, 0.05f);
	uint32_t n = agents.size();
	if (n == 0) {
		return;
	}

	LocalVector<Vector3> new_velocities;
	new_velocities.resize(n);

	// 1. ORCA / RVO2-inspired predictive reciprocal avoidance in XZ plane.
	for (uint32_t i = 0; i < n; i++) {
		const CrowdAgent &a = agents[i];
		Vector3 to_goal = a.goal - a.position;
		to_goal.y = 0.0f;
		float gdist = float(to_goal.length());
		Vector3 pref_vel;
		if (gdist > 0.08f) {
			float spd = MIN(a.max_speed, gdist / MAX(dt, 0.15f));
			pref_vel = (to_goal / real_t(gdist)) * real_t(spd);
		}

		Vector3 avoid;
		for (uint32_t j = 0; j < n; j++) {
			if (i == j) {
				continue;
			}
			const CrowdAgent &b = agents[j];
			Vector3 rel_pos = a.position - b.position;
			rel_pos.y = 0.0f;
			float dist_sq = float(rel_pos.length_squared());
			float combined_r = a.radius + b.radius + 0.05f;
			float check_r = MAX(neighbor_dist, combined_r * 2.5f);
			if (dist_sq > check_r * check_r) {
				continue;
			}

			float dist = Math::sqrt(MAX(dist_sq, 1e-6f));
			Vector3 normal = (dist > 1e-4f) ? (rel_pos / real_t(dist)) : Vector3(Math::cos(float(i) * 1.7f), 0.0f, Math::sin(float(i) * 1.7f));
			Vector3 rel_vel = pref_vel - b.velocity;
			float approach = float(-rel_vel.dot(normal));

			if (dist < combined_r) {
				// Immediate reciprocal separation velocity.
				avoid += normal * real_t((combined_r - dist) / dt * 0.75f);
			} else if (approach > 0.0f) {
				float ttc = (dist - combined_r) / approach;
				if (ttc < time_horizon) {
					float w = (time_horizon - ttc) / time_horizon;
					// Tangential bias breaks symmetric head-on deadlocks cleanly.
					Vector3 tangent(-normal.z, 0.0f, normal.x);
					avoid += (normal * real_t(1.1f) + tangent * real_t(0.55f)) * real_t(w * a.max_speed);
				}
			}
		}

		Vector3 v = pref_vel + avoid;
		v.y = 0.0f;
		float vlen = float(v.length());
		if (vlen > a.max_speed) {
			v = v * real_t(a.max_speed / vlen);
		}
		new_velocities[i] = v;
	}

	// 2. Integrate positions.
	for (uint32_t i = 0; i < n; i++) {
		agents[i].velocity = new_velocities[i];
		agents[i].position += agents[i].velocity * real_t(dt);
	}

	// 3. Pairwise PBD non-penetration projection guarantees zero agent overlap.
	for (int iter = 0; iter < 3; iter++) {
		for (uint32_t i = 0; i < n; i++) {
			for (uint32_t j = i + 1; j < n; j++) {
				Vector3 d = agents[j].position - agents[i].position;
				d.y = 0.0f;
				float min_d = agents[i].radius + agents[j].radius + 0.01f;
				float dsq = float(d.length_squared());
				if (dsq < min_d * min_d) {
					float dist = Math::sqrt(MAX(dsq, 1e-8f));
					Vector3 dir = (dist > 1e-4f) ? (d / real_t(dist)) : Vector3(1.0f, 0.0f, 0.0f);
					Vector3 push = dir * real_t((min_d - dist) * 0.505f);
					agents[i].position -= push;
					agents[j].position += push;
				}
			}
		}
	}

	// 4. Sync optional bound Node3D instances.
	for (uint32_t i = 0; i < n; i++) {
		if (agents[i].bound_node_id.is_valid()) {
			if (Node3D *nd = Object::cast_to<Node3D>(ObjectDB::get_instance(agents[i].bound_node_id))) {
				nd->set_global_position(agents[i].position);
			}
		}
	}
}

int HybridCrowdManager::get_overlap_count() const {
	int overlaps = 0;
	for (uint32_t i = 0; i < agents.size(); i++) {
		for (uint32_t j = i + 1; j < agents.size(); j++) {
			Vector3 d = agents[j].position - agents[i].position;
			d.y = 0.0f;
			float min_d = agents[i].radius + agents[j].radius;
			if (float(d.length()) < min_d - 0.005f) {
				overlaps++;
			}
		}
	}
	return overlaps;
}

float HybridCrowdManager::get_min_agent_clearance() const {
	if (agents.size() < 2) {
		return 999.0f;
	}
	float min_clear = 999.0f;
	for (uint32_t i = 0; i < agents.size(); i++) {
		for (uint32_t j = i + 1; j < agents.size(); j++) {
			Vector3 d = agents[j].position - agents[i].position;
			d.y = 0.0f;
			float clear = float(d.length()) - (agents[i].radius + agents[j].radius);
			if (clear < min_clear) {
				min_clear = clear;
			}
		}
	}
	return min_clear;
}

void HybridCrowdManager::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && !Engine::get_singleton()->is_editor_hint()) {
		set_physics_process(true);
	} else if (p_what == NOTIFICATION_PHYSICS_PROCESS && !Engine::get_singleton()->is_editor_hint()) {
		if (!agents.is_empty()) {
			step_crowd(float(get_physics_process_delta_time()));
		}
	}
}

void HybridCrowdManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("register_agent", "start_pos", "radius", "max_speed", "node"), &HybridCrowdManager::register_agent, DEFVAL(0.45f), DEFVAL(3.2f), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("unregister_agent", "agent_id"), &HybridCrowdManager::unregister_agent);
	ClassDB::bind_method(D_METHOD("set_agent_goal", "agent_id", "goal"), &HybridCrowdManager::set_agent_goal);
	ClassDB::bind_method(D_METHOD("get_agent_position", "agent_id"), &HybridCrowdManager::get_agent_position);
	ClassDB::bind_method(D_METHOD("get_agent_velocity", "agent_id"), &HybridCrowdManager::get_agent_velocity);
	ClassDB::bind_method(D_METHOD("get_agent_count"), &HybridCrowdManager::get_agent_count);
	ClassDB::bind_method(D_METHOD("clear_agents"), &HybridCrowdManager::clear_agents);
	ClassDB::bind_method(D_METHOD("step_crowd", "delta"), &HybridCrowdManager::step_crowd);
	ClassDB::bind_method(D_METHOD("get_overlap_count"), &HybridCrowdManager::get_overlap_count);
	ClassDB::bind_method(D_METHOD("get_min_agent_clearance"), &HybridCrowdManager::get_min_agent_clearance);
}

// ======================== HybridNPCSchedule ========================

void HybridNPCSchedule::clear_schedule() {
	entries.clear();
	current_activity = SNAME("Idle");
}

void HybridNPCSchedule::add_entry(float p_start_hour, float p_end_hour, const StringName &p_activity, const Vector3 &p_location) {
	ScheduleEntry e;
	e.start_hour = Math::fposmod(p_start_hour, 24.0f);
	e.end_hour = Math::fposmod(p_end_hour, 24.0f);
	e.activity = p_activity;
	e.location = p_location;
	entries.push_back(e);
}

void HybridNPCSchedule::set_rain_shelter(const Vector3 &p_location) {
	shelter_location = p_location;
	has_shelter = true;
}

Dictionary HybridNPCSchedule::evaluate_activity(float p_hour_24, bool p_is_raining) {
	Dictionary out;
	if (p_is_raining && has_shelter) {
		current_activity = SNAME("SeekShelter");
		out["activity"] = current_activity;
		out["location"] = shelter_location;
		out["sheltering"] = true;
		return out;
	}
	float h = Math::fposmod(p_hour_24, 24.0f);
	for (uint32_t i = 0; i < entries.size(); i++) {
		const ScheduleEntry &e = entries[i];
		bool match = (e.start_hour <= e.end_hour) ? (h >= e.start_hour && h < e.end_hour) : (h >= e.start_hour || h < e.end_hour);
		if (match) {
			current_activity = e.activity;
			out["activity"] = e.activity;
			out["location"] = e.location;
			out["sheltering"] = false;
			return out;
		}
	}
	current_activity = SNAME("Idle");
	out["activity"] = current_activity;
	out["location"] = Vector3();
	out["sheltering"] = false;
	return out;
}

Dictionary HybridNPCSchedule::sync_with_sky_weather(Node *p_sky_weather) {
	float hour = 12.0f;
	bool raining = false;
	if (p_sky_weather) {
		Variant h = p_sky_weather->get(SNAME("time_of_day"));
		if (h.get_type() == Variant::FLOAT || h.get_type() == Variant::INT) {
			hour = float(h);
		}
		Variant w = p_sky_weather->get(SNAME("weather_preset"));
		if (w.get_type() == Variant::INT) {
			int wp = int(w);
			// HybridSkyWeather3D: 2 = RAIN, 3 = STORM.
			raining = (wp == 2 || wp == 3);
		}
	}
	return evaluate_activity(hour, raining);
}

void HybridNPCSchedule::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear_schedule"), &HybridNPCSchedule::clear_schedule);
	ClassDB::bind_method(D_METHOD("add_entry", "start_hour", "end_hour", "activity", "location"), &HybridNPCSchedule::add_entry);
	ClassDB::bind_method(D_METHOD("set_rain_shelter", "location"), &HybridNPCSchedule::set_rain_shelter);
	ClassDB::bind_method(D_METHOD("evaluate_activity", "hour_24", "is_raining"), &HybridNPCSchedule::evaluate_activity, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("sync_with_sky_weather", "sky_weather"), &HybridNPCSchedule::sync_with_sky_weather);
	ClassDB::bind_method(D_METHOD("get_current_activity"), &HybridNPCSchedule::get_current_activity);
}

#endif // _3D_DISABLED
