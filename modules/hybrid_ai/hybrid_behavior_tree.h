/**************************************************************************/
/*  hybrid_behavior_tree.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/callable.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

// #49: Native C++ Behavior Tree with Blackboard, Cooldowns, Decorators & Parallel execution.
class HybridBehaviorTree : public Node {
	GDCLASS(HybridBehaviorTree, Node);

public:
	enum NodeType {
		BT_SELECTOR = 0,
		BT_SEQUENCE = 1,
		BT_PARALLEL = 2,
		BT_INVERTER = 3,
		BT_COOLDOWN = 4,
		BT_CONDITION = 5,
		BT_ACTION = 6,
		BT_REPEATER = 7,
	};

	enum Status {
		STATUS_SUCCESS = 0,
		STATUS_FAILURE = 1,
		STATUS_RUNNING = 2,
	};

private:
	struct BTNodeDef {
		StringName id;
		NodeType type = BT_ACTION;
		StringName parent_id;
		Vector<StringName> children;
		float cooldown_sec = 0.0f;
		float cooldown_remaining = 0.0f;
		int repeat_count = 1;
		int repeat_done = 0;
		int parallel_success_threshold = 1;
		StringName blackboard_key;
		Variant expected_value;
	};

	bool enabled = true;
	StringName root_node_id;
	StringName last_active_node_id;
	Status last_status = STATUS_FAILURE;

	HashMap<StringName, BTNodeDef> nodes;
	Dictionary blackboard;
	HashMap<StringName, Callable> action_handlers;
	HashMap<StringName, Callable> condition_handlers;

	Status _eval_node(const StringName &p_id, float p_delta);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_en) { enabled = p_en; }
	bool is_enabled() const { return enabled; }

	void clear_tree();
	void add_bt_node(const StringName &p_id, int p_type, const StringName &p_parent_id = StringName(), const Dictionary &p_config = Dictionary());
	void remove_bt_node(const StringName &p_id);
	void set_root_node_id(const StringName &p_id) { root_node_id = p_id; }
	StringName get_root_node_id() const { return root_node_id; }
	int get_node_count() const { return nodes.size(); }

	void set_blackboard_value(const StringName &p_key, const Variant &p_val);
	Variant get_blackboard_value(const StringName &p_key, const Variant &p_default = Variant()) const;
	bool has_blackboard_key(const StringName &p_key) const { return blackboard.has(p_key); }
	Dictionary get_blackboard() const { return blackboard; }

	void register_action_handler(const StringName &p_node_id, const Callable &p_callable);
	void register_condition_handler(const StringName &p_node_id, const Callable &p_callable);

	int tick_tree(float p_delta);
	StringName get_active_node_id() const { return last_active_node_id; }
	int get_last_status() const { return int(last_status); }
	Dictionary get_visual_graph_data() const;

	HybridBehaviorTree() = default;
};

VARIANT_ENUM_CAST(HybridBehaviorTree::NodeType);
VARIANT_ENUM_CAST(HybridBehaviorTree::Status);

// #49: Native Hierarchical State Machine (HSM).
class HybridHSM : public Node {
	GDCLASS(HybridHSM, Node);

private:
	HashMap<StringName, StringName> parent_map;
	StringName current_state;
	StringName previous_state;

protected:
	static void _bind_methods();

public:
	void add_state(const StringName &p_state, const StringName &p_parent_state = StringName());
	void transition_to(const StringName &p_state);
	StringName get_current_state() const { return current_state; }
	StringName get_previous_state() const { return previous_state; }
	bool is_in_state(const StringName &p_state) const;
	PackedStringArray get_active_hierarchy() const;

	HybridHSM() = default;
};
