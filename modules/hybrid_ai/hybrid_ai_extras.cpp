/**************************************************************************/
/*  hybrid_ai_extras.cpp                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_ai_extras.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/control.h"
#include "scene/gui/label.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h"

#ifndef _3D_DISABLED
// ======================== HybridNavLink3D (#55) ========================

Vector3 HybridNavLink3D::get_world_start() const {
	return is_inside_tree() ? to_global(start_offset) : (get_position() + start_offset);
}

Vector3 HybridNavLink3D::get_world_end() const {
	return is_inside_tree() ? to_global(end_offset) : (get_position() + end_offset);
}

bool HybridNavLink3D::can_traverse(uint32_t p_agent_capabilities_mask) const {
	if (!enabled) {
		return false;
	}
	uint32_t required_bit = 1u << uint32_t(link_type);
	return (p_agent_capabilities_mask & required_bit) != 0;
}

void HybridNavLink3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_link_type", "type"), &HybridNavLink3D::set_link_type);
	ClassDB::bind_method(D_METHOD("get_link_type"), &HybridNavLink3D::get_link_type);
	ClassDB::bind_method(D_METHOD("set_start_offset", "offset"), &HybridNavLink3D::set_start_offset);
	ClassDB::bind_method(D_METHOD("get_start_offset"), &HybridNavLink3D::get_start_offset);
	ClassDB::bind_method(D_METHOD("set_end_offset", "offset"), &HybridNavLink3D::set_end_offset);
	ClassDB::bind_method(D_METHOD("get_end_offset"), &HybridNavLink3D::get_end_offset);
	ClassDB::bind_method(D_METHOD("set_bidirectional", "bidirectional"), &HybridNavLink3D::set_bidirectional);
	ClassDB::bind_method(D_METHOD("is_bidirectional"), &HybridNavLink3D::is_bidirectional);
	ClassDB::bind_method(D_METHOD("set_traversal_cost", "cost"), &HybridNavLink3D::set_traversal_cost);
	ClassDB::bind_method(D_METHOD("get_traversal_cost"), &HybridNavLink3D::get_traversal_cost);
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridNavLink3D::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridNavLink3D::is_enabled);
	ClassDB::bind_method(D_METHOD("get_world_start"), &HybridNavLink3D::get_world_start);
	ClassDB::bind_method(D_METHOD("get_world_end"), &HybridNavLink3D::get_world_end);
	ClassDB::bind_method(D_METHOD("get_link_length"), &HybridNavLink3D::get_link_length);
	ClassDB::bind_method(D_METHOD("can_traverse", "agent_capabilities_mask"), &HybridNavLink3D::can_traverse);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "link_type", PROPERTY_HINT_ENUM, "Jump,Climb,Door,Swim"), "set_link_type", "get_link_type");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "start_offset"), "set_start_offset", "get_start_offset");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "end_offset"), "set_end_offset", "get_end_offset");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "bidirectional"), "set_bidirectional", "is_bidirectional");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "traversal_cost", PROPERTY_HINT_RANGE, "0.1,20.0,0.05"), "set_traversal_cost", "get_traversal_cost");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");

	BIND_ENUM_CONSTANT(LINK_JUMP);
	BIND_ENUM_CONSTANT(LINK_CLIMB);
	BIND_ENUM_CONSTANT(LINK_DOOR);
	BIND_ENUM_CONSTANT(LINK_SWIM);
}
#endif // _3D_DISABLED

// ======================== HybridUtilityAI (#56) ========================

float HybridUtilityAI::_eval_curve(float p_norm, CurveType p_curve) {
	float x = CLAMP(p_norm, 0.0f, 1.0f);
	switch (p_curve) {
		case CURVE_QUADRATIC:
			return x * x;
		case CURVE_LOGISTIC:
			return 1.0f / (1.0f + Math::exp(-10.0f * (x - 0.5f)));
		case CURVE_STEP:
			return x >= 0.5f ? 1.0f : 0.0f;
		case CURVE_LINEAR:
		default:
			return x;
	}
}

void HybridUtilityAI::clear_actions() {
	actions.clear();
	last_chosen_action = StringName();
}

void HybridUtilityAI::add_action(const StringName &p_name, float p_base_priority) {
	for (uint32_t i = 0; i < actions.size(); i++) {
		if (actions[i].name == p_name) {
			actions[i].base_priority = MAX(0.01f, p_base_priority);
			return;
		}
	}
	UtilityAction act;
	act.name = p_name;
	act.base_priority = MAX(0.01f, p_base_priority);
	actions.push_back(act);
}

void HybridUtilityAI::add_consideration(const StringName &p_action_name, const StringName &p_input_key, int p_curve_type, float p_min_val, float p_max_val, bool p_invert, float p_weight) {
	for (uint32_t i = 0; i < actions.size(); i++) {
		if (actions[i].name == p_action_name) {
			Consideration c;
			c.input_key = p_input_key;
			c.curve = CurveType(CLAMP(p_curve_type, int(CURVE_LINEAR), int(CURVE_STEP)));
			c.min_val = p_min_val;
			c.max_val = (Math::abs(p_max_val - p_min_val) < 1e-5f) ? (p_min_val + 1.0f) : p_max_val;
			c.invert = p_invert;
			c.weight = CLAMP(p_weight, 0.05f, 5.0f);
			actions[i].considerations.push_back(c);
			return;
		}
	}
}

Dictionary HybridUtilityAI::evaluate_best_action(const Dictionary &p_context) {
	Dictionary out;
	Dictionary scores;
	StringName best_name;
	float best_score = -1.0f;

	for (uint32_t i = 0; i < actions.size(); i++) {
		const UtilityAction &act = actions[i];
		float score = act.base_priority;
		for (uint32_t j = 0; j < act.considerations.size(); j++) {
			const Consideration &c = act.considerations[j];
			float raw = float(p_context.get(c.input_key, c.min_val));
			float norm = CLAMP((raw - c.min_val) / (c.max_val - c.min_val), 0.0f, 1.0f);
			if (c.invert) {
				norm = 1.0f - norm;
			}
			float val = _eval_curve(norm, c.curve);
			score *= Math::pow(MAX(0.0001f, val), c.weight);
		}
		scores[act.name] = score;
		if (score > best_score) {
			best_score = score;
			best_name = act.name;
		}
	}

	last_chosen_action = best_name;
	out["action"] = best_name;
	out["score"] = best_score;
	out["scores"] = scores;
	return out;
}

void HybridUtilityAI::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear_actions"), &HybridUtilityAI::clear_actions);
	ClassDB::bind_method(D_METHOD("add_action", "name", "base_priority"), &HybridUtilityAI::add_action, DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("add_consideration", "action_name", "input_key", "curve_type", "min_val", "max_val", "invert", "weight"), &HybridUtilityAI::add_consideration, DEFVAL(int(CURVE_LINEAR)), DEFVAL(0.0f), DEFVAL(1.0f), DEFVAL(false), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("evaluate_best_action", "context"), &HybridUtilityAI::evaluate_best_action);
	ClassDB::bind_method(D_METHOD("get_last_chosen_action"), &HybridUtilityAI::get_last_chosen_action);

	BIND_ENUM_CONSTANT(CURVE_LINEAR);
	BIND_ENUM_CONSTANT(CURVE_QUADRATIC);
	BIND_ENUM_CONSTANT(CURVE_LOGISTIC);
	BIND_ENUM_CONSTANT(CURVE_STEP);
}

// ======================== HybridAIDebugger (#57) ========================

HybridAIDebugger::HybridAIDebugger() {
	set_layer(98);
}

void HybridAIDebugger::_ensure_ui() {
	if (panel || !is_inside_tree()) {
		return;
	}
	panel = memnew(ColorRect);
	panel->set_name("_HybridAIDebugPanel");
	panel->set_position(Vector2(12, 296));
	panel->set_size(Vector2(420, 112));
	panel->set_color(Color(0.04f, 0.08f, 0.10f, 0.82f));
	panel->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	add_child(panel);

	label = memnew(Label);
	label->set_position(Vector2(10, 8));
	label->set_size(Vector2(400, 96));
	label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	panel->add_child(label);
	panel->set_visible(overlay_visible);
}

void HybridAIDebugger::_scan_ai(Node *p_root, int &r_bts, int &r_senses_alert, int &r_crowd_agents, int &r_squad_tokens, String &r_sample_bt) const {
	if (!p_root) {
		return;
	}
	if (p_root->is_class("HybridBehaviorTree")) {
		r_bts++;
		if (r_sample_bt.is_empty()) {
			r_sample_bt = String(p_root->call(SNAME("get_active_node_id")));
		}
	} else if (p_root->is_class("HybridAISense3D")) {
		if (int(p_root->call(SNAME("get_alert_state"))) > 0) {
			r_senses_alert++;
		}
	} else if (p_root->is_class("HybridCrowdManager")) {
		r_crowd_agents += int(p_root->call(SNAME("get_agent_count")));
	} else if (p_root->is_class("HybridSquadDirector")) {
		r_squad_tokens += int(p_root->call(SNAME("get_active_token_count")));
	}
	for (int i = 0; i < p_root->get_child_count(); i++) {
		_scan_ai(p_root->get_child(i), r_bts, r_senses_alert, r_crowd_agents, r_squad_tokens, r_sample_bt);
	}
}

Dictionary HybridAIDebugger::collect_snapshot() {
	int bts = 0, alerts = 0, crowd = 0, tokens = 0;
	String active_bt;
	if (SceneTree *tree = SceneTree::get_singleton()) {
		_scan_ai(tree->get_root(), bts, alerts, crowd, tokens, active_bt);
	}
	Dictionary d;
	d["behavior_trees"] = bts;
	d["alert_senses"] = alerts;
	d["crowd_agents"] = crowd;
	d["active_squad_tokens"] = tokens;
	d["sample_active_bt_node"] = active_bt;

	if (label && overlay_visible) {
		label->set_text(vformat(
				"HYBRID 3.0 AI DEBUGGER\nBehavior Trees: %d (Active Node: %s)\nAlert Senses: %d  |  Crowd Agents: %d\nActive Squad Attack Tokens: %d",
				bts, active_bt.is_empty() ? String("None") : active_bt, alerts, crowd, tokens));
	}
	return d;
}

void HybridAIDebugger::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		_ensure_ui();
		set_process(true);
	} else if (p_what == NOTIFICATION_PROCESS && overlay_visible) {
		refresh_accum += get_process_delta_time();
		if (refresh_accum >= 0.25) {
			refresh_accum = 0.0;
			collect_snapshot();
		}
	}
}

void HybridAIDebugger::set_overlay_visible(bool p_vis) {
	overlay_visible = p_vis;
	if (panel) {
		panel->set_visible(p_vis);
	}
	if (p_vis) {
		collect_snapshot();
	}
}

void HybridAIDebugger::toggle() {
	set_overlay_visible(!overlay_visible);
}

void HybridAIDebugger::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_overlay_visible", "visible"), &HybridAIDebugger::set_overlay_visible);
	ClassDB::bind_method(D_METHOD("is_overlay_visible"), &HybridAIDebugger::is_overlay_visible);
	ClassDB::bind_method(D_METHOD("toggle"), &HybridAIDebugger::toggle);
	ClassDB::bind_method(D_METHOD("collect_snapshot"), &HybridAIDebugger::collect_snapshot);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "overlay_visible"), "set_overlay_visible", "is_overlay_visible");
}
