/**************************************************************************/
/*  hybrid_behavior_tree.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_behavior_tree.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"

void HybridBehaviorTree::clear_tree() {
	nodes.clear();
	root_node_id = StringName();
	last_active_node_id = StringName();
	last_status = STATUS_FAILURE;
}

void HybridBehaviorTree::add_bt_node(const StringName &p_id, int p_type, const StringName &p_parent_id, const Dictionary &p_config) {
	ERR_FAIL_COND(p_id == StringName());
	BTNodeDef def;
	def.id = p_id;
	def.type = NodeType(CLAMP(p_type, int(BT_SELECTOR), int(BT_REPEATER)));
	def.parent_id = p_parent_id;
	def.cooldown_sec = MAX(0.0f, float(p_config.get("cooldown_sec", 0.0f)));
	def.repeat_count = MAX(1, int(p_config.get("repeat_count", 1)));
	def.parallel_success_threshold = MAX(1, int(p_config.get("success_threshold", 1)));
	if (p_config.has("blackboard_key")) {
		def.blackboard_key = StringName(p_config["blackboard_key"]);
	}
	if (p_config.has("expected_value")) {
		def.expected_value = p_config["expected_value"];
	}
	nodes[p_id] = def;

	if (p_parent_id != StringName() && nodes.has(p_parent_id)) {
		if (!nodes[p_parent_id].children.has(p_id)) {
			nodes[p_parent_id].children.push_back(p_id);
		}
	} else if (root_node_id == StringName()) {
		root_node_id = p_id;
	}
}

void HybridBehaviorTree::remove_bt_node(const StringName &p_id) {
	if (!nodes.has(p_id)) {
		return;
	}
	StringName parent = nodes[p_id].parent_id;
	if (parent != StringName() && nodes.has(parent)) {
		nodes[parent].children.erase(p_id);
	}
	nodes.erase(p_id);
	if (root_node_id == p_id) {
		root_node_id = StringName();
	}
}

void HybridBehaviorTree::set_blackboard_value(const StringName &p_key, const Variant &p_val) {
	blackboard[p_key] = p_val;
}

Variant HybridBehaviorTree::get_blackboard_value(const StringName &p_key, const Variant &p_default) const {
	return blackboard.has(p_key) ? blackboard[p_key] : p_default;
}

void HybridBehaviorTree::register_action_handler(const StringName &p_node_id, const Callable &p_callable) {
	action_handlers[p_node_id] = p_callable;
}

void HybridBehaviorTree::register_condition_handler(const StringName &p_node_id, const Callable &p_callable) {
	condition_handlers[p_node_id] = p_callable;
}

HybridBehaviorTree::Status HybridBehaviorTree::_eval_node(const StringName &p_id, float p_delta) {
	if (!nodes.has(p_id)) {
		return STATUS_FAILURE;
	}
	BTNodeDef &node = nodes[p_id];
	last_active_node_id = p_id;

	switch (node.type) {
		case BT_SELECTOR: {
			for (int i = 0; i < node.children.size(); i++) {
				Status st = _eval_node(node.children[i], p_delta);
				if (st != STATUS_FAILURE) {
					return st;
				}
			}
			return STATUS_FAILURE;
		}
		case BT_SEQUENCE: {
			for (int i = 0; i < node.children.size(); i++) {
				Status st = _eval_node(node.children[i], p_delta);
				if (st != STATUS_SUCCESS) {
					return st;
				}
			}
			return STATUS_SUCCESS;
		}
		case BT_PARALLEL: {
			int succ = 0;
			int run = 0;
			for (int i = 0; i < node.children.size(); i++) {
				Status st = _eval_node(node.children[i], p_delta);
				if (st == STATUS_SUCCESS) {
					succ++;
				} else if (st == STATUS_RUNNING) {
					run++;
				}
			}
			if (succ >= node.parallel_success_threshold) {
				return STATUS_SUCCESS;
			}
			return run > 0 ? STATUS_RUNNING : STATUS_FAILURE;
		}
		case BT_INVERTER: {
			if (node.children.is_empty()) {
				return STATUS_FAILURE;
			}
			Status st = _eval_node(node.children[0], p_delta);
			if (st == STATUS_SUCCESS) {
				return STATUS_FAILURE;
			}
			if (st == STATUS_FAILURE) {
				return STATUS_SUCCESS;
			}
			return STATUS_RUNNING;
		}
		case BT_COOLDOWN: {
			if (node.cooldown_remaining > 0.0f) {
				return STATUS_FAILURE;
			}
			if (node.children.is_empty()) {
				return STATUS_FAILURE;
			}
			Status st = _eval_node(node.children[0], p_delta);
			if (st == STATUS_SUCCESS) {
				node.cooldown_remaining = node.cooldown_sec;
			}
			return st;
		}
		case BT_REPEATER: {
			if (node.children.is_empty()) {
				return STATUS_FAILURE;
			}
			Status st = _eval_node(node.children[0], p_delta);
			if (st == STATUS_SUCCESS) {
				node.repeat_done++;
				if (node.repeat_done >= node.repeat_count) {
					node.repeat_done = 0;
					return STATUS_SUCCESS;
				}
				return STATUS_RUNNING;
			}
			return st;
		}
		case BT_CONDITION: {
			if (condition_handlers.has(p_id) && condition_handlers[p_id].is_valid()) {
				Variant args[1] = { blackboard };
				const Variant *argptrs[1] = { &args[0] };
				Variant ret;
				Callable::CallError ce;
				condition_handlers[p_id].callp(argptrs, 1, ret, ce);
				if (ce.error == Callable::CallError::CALL_OK) {
					return bool(ret) ? STATUS_SUCCESS : STATUS_FAILURE;
				}
			}
			if (node.blackboard_key != StringName()) {
				if (!blackboard.has(node.blackboard_key)) {
					return STATUS_FAILURE;
				}
				if (node.expected_value.get_type() == Variant::NIL) {
					return bool(blackboard[node.blackboard_key]) ? STATUS_SUCCESS : STATUS_FAILURE;
				}
				return (blackboard[node.blackboard_key] == node.expected_value) ? STATUS_SUCCESS : STATUS_FAILURE;
			}
			return STATUS_FAILURE;
		}
		case BT_ACTION: {
			emit_signal(SNAME("action_requested"), p_id, blackboard);
			if (action_handlers.has(p_id) && action_handlers[p_id].is_valid()) {
				Variant args[2] = { blackboard, p_delta };
				const Variant *argptrs[2] = { &args[0], &args[1] };
				Variant ret;
				Callable::CallError ce;
				action_handlers[p_id].callp(argptrs, 2, ret, ce);
				if (ce.error == Callable::CallError::CALL_OK) {
					int st_i = CLAMP(int(ret), int(STATUS_SUCCESS), int(STATUS_RUNNING));
					return Status(st_i);
				}
			}
			return STATUS_SUCCESS;
		}
	}
	return STATUS_FAILURE;
}

int HybridBehaviorTree::tick_tree(float p_delta) {
	if (!enabled || root_node_id == StringName() || !nodes.has(root_node_id)) {
		return int(STATUS_FAILURE);
	}
	// Tick down all cooldown timers once per tree tick.
	for (KeyValue<StringName, BTNodeDef> &E : nodes) {
		if (E.value.cooldown_remaining > 0.0f) {
			E.value.cooldown_remaining = MAX(0.0f, E.value.cooldown_remaining - MAX(0.0f, p_delta));
		}
	}
	last_status = _eval_node(root_node_id, p_delta);
	return int(last_status);
}

Dictionary HybridBehaviorTree::get_visual_graph_data() const {
	Dictionary out;
	out["root"] = root_node_id;
	out["active_node"] = last_active_node_id;
	out["last_status"] = int(last_status);
	Array node_list;
	for (const KeyValue<StringName, BTNodeDef> &E : nodes) {
		Dictionary nd;
		nd["id"] = E.value.id;
		nd["type"] = int(E.value.type);
		nd["parent"] = E.value.parent_id;
		nd["cooldown_remaining"] = E.value.cooldown_remaining;
		Array ch;
		for (int i = 0; i < E.value.children.size(); i++) {
			ch.push_back(E.value.children[i]);
		}
		nd["children"] = ch;
		node_list.push_back(nd);
	}
	out["nodes"] = node_list;
	return out;
}

void HybridBehaviorTree::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && !Engine::get_singleton()->is_editor_hint()) {
		set_physics_process(true);
	} else if (p_what == NOTIFICATION_PHYSICS_PROCESS && !Engine::get_singleton()->is_editor_hint()) {
		if (enabled && root_node_id != StringName()) {
			tick_tree(float(get_physics_process_delta_time()));
		}
	}
}

void HybridBehaviorTree::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridBehaviorTree::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridBehaviorTree::is_enabled);
	ClassDB::bind_method(D_METHOD("clear_tree"), &HybridBehaviorTree::clear_tree);
	ClassDB::bind_method(D_METHOD("add_bt_node", "id", "type", "parent_id", "config"), &HybridBehaviorTree::add_bt_node, DEFVAL(StringName()), DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("remove_bt_node", "id"), &HybridBehaviorTree::remove_bt_node);
	ClassDB::bind_method(D_METHOD("set_root_node_id", "id"), &HybridBehaviorTree::set_root_node_id);
	ClassDB::bind_method(D_METHOD("get_root_node_id"), &HybridBehaviorTree::get_root_node_id);
	ClassDB::bind_method(D_METHOD("get_node_count"), &HybridBehaviorTree::get_node_count);
	ClassDB::bind_method(D_METHOD("set_blackboard_value", "key", "value"), &HybridBehaviorTree::set_blackboard_value);
	ClassDB::bind_method(D_METHOD("get_blackboard_value", "key", "default_value"), &HybridBehaviorTree::get_blackboard_value, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("has_blackboard_key", "key"), &HybridBehaviorTree::has_blackboard_key);
	ClassDB::bind_method(D_METHOD("get_blackboard"), &HybridBehaviorTree::get_blackboard);
	ClassDB::bind_method(D_METHOD("register_action_handler", "node_id", "callable"), &HybridBehaviorTree::register_action_handler);
	ClassDB::bind_method(D_METHOD("register_condition_handler", "node_id", "callable"), &HybridBehaviorTree::register_condition_handler);
	ClassDB::bind_method(D_METHOD("tick_tree", "delta"), &HybridBehaviorTree::tick_tree);
	ClassDB::bind_method(D_METHOD("get_active_node_id"), &HybridBehaviorTree::get_active_node_id);
	ClassDB::bind_method(D_METHOD("get_last_status"), &HybridBehaviorTree::get_last_status);
	ClassDB::bind_method(D_METHOD("get_visual_graph_data"), &HybridBehaviorTree::get_visual_graph_data);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "root_node_id"), "set_root_node_id", "get_root_node_id");

	BIND_ENUM_CONSTANT(BT_SELECTOR);
	BIND_ENUM_CONSTANT(BT_SEQUENCE);
	BIND_ENUM_CONSTANT(BT_PARALLEL);
	BIND_ENUM_CONSTANT(BT_INVERTER);
	BIND_ENUM_CONSTANT(BT_COOLDOWN);
	BIND_ENUM_CONSTANT(BT_CONDITION);
	BIND_ENUM_CONSTANT(BT_ACTION);
	BIND_ENUM_CONSTANT(BT_REPEATER);

	BIND_ENUM_CONSTANT(STATUS_SUCCESS);
	BIND_ENUM_CONSTANT(STATUS_FAILURE);
	BIND_ENUM_CONSTANT(STATUS_RUNNING);

	ADD_SIGNAL(MethodInfo("action_requested", PropertyInfo(Variant::STRING_NAME, "node_id"), PropertyInfo(Variant::DICTIONARY, "blackboard")));
}

// ======================== HybridHSM ========================

void HybridHSM::add_state(const StringName &p_state, const StringName &p_parent_state) {
	ERR_FAIL_COND(p_state == StringName());
	parent_map[p_state] = p_parent_state;
	if (current_state == StringName()) {
		current_state = p_state;
	}
}

void HybridHSM::transition_to(const StringName &p_state) {
	ERR_FAIL_COND(!parent_map.has(p_state));
	if (current_state == p_state) {
		return;
	}
	previous_state = current_state;
	current_state = p_state;
	emit_signal(SNAME("state_changed"), previous_state, current_state);
}

bool HybridHSM::is_in_state(const StringName &p_state) const {
	StringName cur = current_state;
	int guard = 0;
	while (cur != StringName() && guard++ < 32) {
		if (cur == p_state) {
			return true;
		}
		cur = parent_map.has(cur) ? parent_map[cur] : StringName();
	}
	return false;
}

PackedStringArray HybridHSM::get_active_hierarchy() const {
	PackedStringArray out;
	StringName cur = current_state;
	int guard = 0;
	while (cur != StringName() && guard++ < 32) {
		out.push_back(String(cur));
		cur = parent_map.has(cur) ? parent_map[cur] : StringName();
	}
	return out;
}

void HybridHSM::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add_state", "state", "parent_state"), &HybridHSM::add_state, DEFVAL(StringName()));
	ClassDB::bind_method(D_METHOD("transition_to", "state"), &HybridHSM::transition_to);
	ClassDB::bind_method(D_METHOD("get_current_state"), &HybridHSM::get_current_state);
	ClassDB::bind_method(D_METHOD("get_previous_state"), &HybridHSM::get_previous_state);
	ClassDB::bind_method(D_METHOD("is_in_state", "state"), &HybridHSM::is_in_state);
	ClassDB::bind_method(D_METHOD("get_active_hierarchy"), &HybridHSM::get_active_hierarchy);

	ADD_SIGNAL(MethodInfo("state_changed", PropertyInfo(Variant::STRING_NAME, "old_state"), PropertyInfo(Variant::STRING_NAME, "new_state")));
}
