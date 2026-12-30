/**************************************************************************/
/*  hybrid_squad_director.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_squad_director.h"

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

void HybridSquadDirector::register_member(int p_agent_id) {
	if (!squad_members.has(p_agent_id)) {
		squad_members.push_back(p_agent_id);
	}
}

void HybridSquadDirector::unregister_member(int p_agent_id) {
	squad_members.erase(p_agent_id);
	active_tokens.erase(p_agent_id);
}

bool HybridSquadDirector::request_attack_token(int p_agent_id, float p_duration_sec) {
	register_member(p_agent_id);
	float dur = (p_duration_sec > 0.0f) ? p_duration_sec : token_timeout_sec;
	if (active_tokens.has(p_agent_id)) {
		active_tokens[p_agent_id] = dur;
		return true;
	}
	if (int(active_tokens.size()) >= max_attack_tokens) {
		return false;
	}
	active_tokens[p_agent_id] = dur;
	emit_signal(SNAME("token_granted"), p_agent_id);
	return true;
}

void HybridSquadDirector::release_attack_token(int p_agent_id) {
	if (active_tokens.erase(p_agent_id)) {
		emit_signal(SNAME("token_released"), p_agent_id);
	}
}

void HybridSquadDirector::step_tokens(float p_delta) {
	float dt = MAX(0.0f, p_delta);
	Vector<int> expired;
	for (KeyValue<int, float> &E : active_tokens) {
		E.value -= dt;
		if (E.value <= 0.0f) {
			expired.push_back(E.key);
		}
	}
	for (int i = 0; i < expired.size(); i++) {
		release_attack_token(expired[i]);
	}
}

Vector3 HybridSquadDirector::compute_flank_position(int p_agent_id, const Vector3 &p_target_pos, float p_ring_radius) const {
	int idx = squad_members.find(p_agent_id);
	int count = MAX(1, squad_members.size());
	float angle = (idx >= 0 ? float(idx) : 0.0f) * (Math::TAU / float(count));
	return p_target_pos + Vector3(Math::cos(angle) * p_ring_radius, 0.0f, Math::sin(angle) * p_ring_radius);
}

void HybridSquadDirector::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && !Engine::get_singleton()->is_editor_hint()) {
		set_process(true);
	} else if (p_what == NOTIFICATION_PROCESS && !Engine::get_singleton()->is_editor_hint()) {
		if (!active_tokens.is_empty()) {
			step_tokens(float(get_process_delta_time()));
		}
	}
}

void HybridSquadDirector::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_max_attack_tokens", "max_tokens"), &HybridSquadDirector::set_max_attack_tokens);
	ClassDB::bind_method(D_METHOD("get_max_attack_tokens"), &HybridSquadDirector::get_max_attack_tokens);
	ClassDB::bind_method(D_METHOD("set_token_timeout_sec", "seconds"), &HybridSquadDirector::set_token_timeout_sec);
	ClassDB::bind_method(D_METHOD("get_token_timeout_sec"), &HybridSquadDirector::get_token_timeout_sec);
	ClassDB::bind_method(D_METHOD("register_member", "agent_id"), &HybridSquadDirector::register_member);
	ClassDB::bind_method(D_METHOD("unregister_member", "agent_id"), &HybridSquadDirector::unregister_member);
	ClassDB::bind_method(D_METHOD("request_attack_token", "agent_id", "duration_sec"), &HybridSquadDirector::request_attack_token, DEFVAL(-1.0f));
	ClassDB::bind_method(D_METHOD("release_attack_token", "agent_id"), &HybridSquadDirector::release_attack_token);
	ClassDB::bind_method(D_METHOD("has_attack_token", "agent_id"), &HybridSquadDirector::has_attack_token);
	ClassDB::bind_method(D_METHOD("get_active_token_count"), &HybridSquadDirector::get_active_token_count);
	ClassDB::bind_method(D_METHOD("step_tokens", "delta"), &HybridSquadDirector::step_tokens);
	ClassDB::bind_method(D_METHOD("compute_flank_position", "agent_id", "target_pos", "ring_radius"), &HybridSquadDirector::compute_flank_position, DEFVAL(4.5f));

	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_attack_tokens", PROPERTY_HINT_RANGE, "1,16,1"), "set_max_attack_tokens", "get_max_attack_tokens");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "token_timeout_sec", PROPERTY_HINT_RANGE, "0.5,20.0,0.5,suffix:s"), "set_token_timeout_sec", "get_token_timeout_sec");

	ADD_SIGNAL(MethodInfo("token_granted", PropertyInfo(Variant::INT, "agent_id")));
	ADD_SIGNAL(MethodInfo("token_released", PropertyInfo(Variant::INT, "agent_id")));
}
