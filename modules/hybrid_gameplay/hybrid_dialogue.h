/**************************************************************************/
/*  hybrid_dialogue.h                                                     */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/io/resource.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

// #60: Branching Dialogue Graph Resource with speaker, expression, conditions & events.
class HybridDialogueGraph : public Resource {
	GDCLASS(HybridDialogueGraph, Resource);

public:
	struct ChoiceDef {
		String text;
		StringName target_node_id;
		StringName condition_key;
		Variant condition_expected;
		bool has_condition = false;
		StringName event_name;
	};

	struct DialogueNodeDef {
		StringName id;
		String speaker;
		String text;
		StringName expression;
		StringName next_node_id;
		StringName event_name;
		LocalVector<ChoiceDef> choices;
	};

private:
	HashMap<StringName, DialogueNodeDef> nodes;
	StringName start_node_id;

protected:
	static void _bind_methods();

public:
	void clear();
	void add_dialogue_node(const StringName &p_id, const String &p_speaker, const String &p_text, const StringName &p_expression = StringName(), const StringName &p_next_id = StringName(), const StringName &p_event = StringName());
	void add_choice(const StringName &p_node_id, const String &p_text, const StringName &p_target_id, const StringName &p_condition_key = StringName(), const Variant &p_condition_val = Variant(), const StringName &p_event = StringName());
	void set_start_node_id(const StringName &p_id) { start_node_id = p_id; }
	StringName get_start_node_id() const { return start_node_id; }
	bool has_node(const StringName &p_id) const { return nodes.has(p_id); }
	const DialogueNodeDef *get_node_ptr(const StringName &p_id) const { return nodes.has(p_id) ? &nodes[p_id] : nullptr; }
	PackedStringArray get_node_ids() const;
	Dictionary get_dialogue_node_info(const StringName &p_id) const;
	int get_node_count() const { return nodes.size(); }

	HybridDialogueGraph() = default;
};

// #60: Dialogue Runtime Runner evaluating conditions, driving facial expressions & localization.
class HybridDialogueRunner : public Node {
	GDCLASS(HybridDialogueRunner, Node);

private:
	Ref<HybridDialogueGraph> graph;
	StringName current_node_id;
	Dictionary context_vars;
	bool active = false;

	bool _eval_choice_condition(const HybridDialogueGraph::ChoiceDef &p_choice) const;
	void _present_current_node();

protected:
	static void _bind_methods();

public:
	bool start_dialogue(const Ref<HybridDialogueGraph> &p_graph, const Dictionary &p_variables = Dictionary(), const StringName &p_start_override = StringName());
	void set_variable(const StringName &p_key, const Variant &p_val) { context_vars[p_key] = p_val; }
	Variant get_variable(const StringName &p_key) const { return context_vars.get(p_key, Variant()); }

	Dictionary get_current_line() const;
	Array get_available_choices() const;
	bool choose_option(int p_visible_choice_index);
	bool advance();
	bool is_active() const { return active; }
	StringName get_current_node_id() const { return current_node_id; }

	HybridDialogueRunner() = default;
};
