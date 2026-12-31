/**************************************************************************/
/*  hybrid_dialogue.cpp                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_dialogue.h"

#include "core/object/class_db.h"

void HybridDialogueGraph::clear() {
	nodes.clear();
	start_node_id = StringName();
}

void HybridDialogueGraph::add_dialogue_node(const StringName &p_id, const String &p_speaker, const String &p_text, const StringName &p_expression, const StringName &p_next_id, const StringName &p_event) {
	ERR_FAIL_COND(p_id == StringName());
	DialogueNodeDef nd;
	nd.id = p_id;
	nd.speaker = p_speaker;
	nd.text = p_text;
	nd.expression = p_expression;
	nd.next_node_id = p_next_id;
	nd.event_name = p_event;
	nodes[p_id] = nd;
	if (start_node_id == StringName()) {
		start_node_id = p_id;
	}
}

void HybridDialogueGraph::add_choice(const StringName &p_node_id, const String &p_text, const StringName &p_target_id, const StringName &p_condition_key, const Variant &p_condition_val, const StringName &p_event) {
	ERR_FAIL_COND(!nodes.has(p_node_id));
	ChoiceDef ch;
	ch.text = p_text;
	ch.target_node_id = p_target_id;
	ch.condition_key = p_condition_key;
	ch.condition_expected = p_condition_val;
	ch.has_condition = (p_condition_key != StringName());
	ch.event_name = p_event;
	nodes[p_node_id].choices.push_back(ch);
}

PackedStringArray HybridDialogueGraph::get_node_ids() const {
	PackedStringArray out;
	for (const KeyValue<StringName, DialogueNodeDef> &kv : nodes) {
		out.push_back(String(kv.key));
	}
	return out;
}

Dictionary HybridDialogueGraph::get_dialogue_node_info(const StringName &p_id) const {
	Dictionary d;
	const DialogueNodeDef *nd = nodes.getptr(p_id);
	if (!nd) {
		return d;
	}
	d["id"] = nd->id;
	d["speaker"] = nd->speaker;
	d["text"] = nd->text;
	d["expression"] = nd->expression;
	d["next_node_id"] = nd->next_node_id;
	d["event_name"] = nd->event_name;
	Array ch;
	for (uint32_t i = 0; i < nd->choices.size(); i++) {
		Dictionary c;
		c["text"] = nd->choices[i].text;
		c["target_node_id"] = nd->choices[i].target_node_id;
		ch.push_back(c);
	}
	d["choices"] = ch;
	return d;
}

void HybridDialogueGraph::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear"), &HybridDialogueGraph::clear);
	ClassDB::bind_method(D_METHOD("add_dialogue_node", "id", "speaker", "text", "expression", "next_id", "event_name"), &HybridDialogueGraph::add_dialogue_node, DEFVAL(StringName()), DEFVAL(StringName()), DEFVAL(StringName()));
	ClassDB::bind_method(D_METHOD("add_choice", "node_id", "text", "target_id", "condition_key", "condition_val", "event_name"), &HybridDialogueGraph::add_choice, DEFVAL(StringName()), DEFVAL(Variant()), DEFVAL(StringName()));
	ClassDB::bind_method(D_METHOD("set_start_node_id", "id"), &HybridDialogueGraph::set_start_node_id);
	ClassDB::bind_method(D_METHOD("get_start_node_id"), &HybridDialogueGraph::get_start_node_id);
	ClassDB::bind_method(D_METHOD("has_node", "id"), &HybridDialogueGraph::has_node);
	ClassDB::bind_method(D_METHOD("get_node_ids"), &HybridDialogueGraph::get_node_ids);
	ClassDB::bind_method(D_METHOD("get_dialogue_node_info", "id"), &HybridDialogueGraph::get_dialogue_node_info);
	ClassDB::bind_method(D_METHOD("get_node_count"), &HybridDialogueGraph::get_node_count);
}

// ======================== HybridDialogueRunner ========================

bool HybridDialogueRunner::_eval_choice_condition(const HybridDialogueGraph::ChoiceDef &p_choice) const {
	if (!p_choice.has_condition) {
		return true;
	}
	if (!context_vars.has(p_choice.condition_key)) {
		return false;
	}
	if (p_choice.condition_expected.get_type() == Variant::NIL) {
		return bool(context_vars[p_choice.condition_key]);
	}
	return context_vars[p_choice.condition_key] == p_choice.condition_expected;
}

void HybridDialogueRunner::_present_current_node() {
	if (graph.is_null() || !graph->has_node(current_node_id)) {
		active = false;
		emit_signal(SNAME("dialogue_finished"));
		return;
	}
	const HybridDialogueGraph::DialogueNodeDef *nd = graph->get_node_ptr(current_node_id);
	if (nd->event_name != StringName()) {
		emit_signal(SNAME("dialogue_event"), nd->event_name, current_node_id);
	}
	emit_signal(SNAME("line_displayed"), get_current_line());
	Array choices = get_available_choices();
	if (!choices.is_empty()) {
		emit_signal(SNAME("choices_ready"), choices);
	}
}

bool HybridDialogueRunner::start_dialogue(const Ref<HybridDialogueGraph> &p_graph, const Dictionary &p_variables, const StringName &p_start_override) {
	ERR_FAIL_COND_V(p_graph.is_null(), false);
	graph = p_graph;
	context_vars = p_variables.duplicate(true);
	current_node_id = (p_start_override != StringName()) ? p_start_override : graph->get_start_node_id();
	if (!graph->has_node(current_node_id)) {
		active = false;
		return false;
	}
	active = true;
	_present_current_node();
	return true;
}

Dictionary HybridDialogueRunner::get_current_line() const {
	Dictionary out;
	if (!active || graph.is_null()) {
		return out;
	}
	const HybridDialogueGraph::DialogueNodeDef *nd = graph->get_node_ptr(current_node_id);
	if (!nd) {
		return out;
	}
	out["id"] = nd->id;
	out["speaker"] = nd->speaker;
	out["text"] = nd->text;
	out["expression"] = nd->expression;
	return out;
}

Array HybridDialogueRunner::get_available_choices() const {
	Array out;
	if (!active || graph.is_null()) {
		return out;
	}
	const HybridDialogueGraph::DialogueNodeDef *nd = graph->get_node_ptr(current_node_id);
	if (!nd) {
		return out;
	}
	for (uint32_t i = 0; i < nd->choices.size(); i++) {
		if (_eval_choice_condition(nd->choices[i])) {
			Dictionary c;
			c["text"] = nd->choices[i].text;
			c["target_id"] = nd->choices[i].target_node_id;
			c["event_name"] = nd->choices[i].event_name;
			out.push_back(c);
		}
	}
	return out;
}

bool HybridDialogueRunner::choose_option(int p_visible_choice_index) {
	if (!active || graph.is_null()) {
		return false;
	}
	Array avail = get_available_choices();
	ERR_FAIL_INDEX_V(p_visible_choice_index, avail.size(), false);
	Dictionary picked = avail[p_visible_choice_index];
	StringName ev = picked.get("event_name", StringName());
	if (ev != StringName()) {
		emit_signal(SNAME("dialogue_event"), ev, current_node_id);
	}
	current_node_id = picked.get("target_id", StringName());
	_present_current_node();
	return true;
}

bool HybridDialogueRunner::advance() {
	if (!active || graph.is_null()) {
		return false;
	}
	const HybridDialogueGraph::DialogueNodeDef *nd = graph->get_node_ptr(current_node_id);
	if (!nd || !nd->choices.is_empty()) {
		return false;
	}
	current_node_id = nd->next_node_id;
	_present_current_node();
	return active;
}

void HybridDialogueRunner::_bind_methods() {
	ClassDB::bind_method(D_METHOD("start_dialogue", "graph", "variables", "start_override"), &HybridDialogueRunner::start_dialogue, DEFVAL(Dictionary()), DEFVAL(StringName()));
	ClassDB::bind_method(D_METHOD("set_variable", "key", "value"), &HybridDialogueRunner::set_variable);
	ClassDB::bind_method(D_METHOD("get_variable", "key"), &HybridDialogueRunner::get_variable);
	ClassDB::bind_method(D_METHOD("get_current_line"), &HybridDialogueRunner::get_current_line);
	ClassDB::bind_method(D_METHOD("get_available_choices"), &HybridDialogueRunner::get_available_choices);
	ClassDB::bind_method(D_METHOD("choose_option", "visible_choice_index"), &HybridDialogueRunner::choose_option);
	ClassDB::bind_method(D_METHOD("advance"), &HybridDialogueRunner::advance);
	ClassDB::bind_method(D_METHOD("is_active"), &HybridDialogueRunner::is_active);
	ClassDB::bind_method(D_METHOD("get_current_node_id"), &HybridDialogueRunner::get_current_node_id);

	ADD_SIGNAL(MethodInfo("line_displayed", PropertyInfo(Variant::DICTIONARY, "line")));
	ADD_SIGNAL(MethodInfo("choices_ready", PropertyInfo(Variant::ARRAY, "choices")));
	ADD_SIGNAL(MethodInfo("dialogue_event", PropertyInfo(Variant::STRING_NAME, "event_name"), PropertyInfo(Variant::STRING_NAME, "node_id")));
	ADD_SIGNAL(MethodInfo("dialogue_finished"));
}
