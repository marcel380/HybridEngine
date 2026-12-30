/**************************************************************************/
/*  hybrid_quest_manager.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_quest_manager.h"

#include "core/object/class_db.h"

void HybridQuestManager::register_quest(const StringName &p_quest_id, const String &p_title, bool p_is_main, const Dictionary &p_rewards) {
	ERR_FAIL_COND(p_quest_id == StringName());
	QuestDef q;
	q.id = p_quest_id;
	q.title = p_title;
	q.is_main_quest = p_is_main;
	q.state = QUEST_LOCKED;
	q.rewards = p_rewards.duplicate(true);
	quests[p_quest_id] = q;
}

void HybridQuestManager::add_objective(const StringName &p_quest_id, const StringName &p_obj_id, int p_type, const StringName &p_target_id, int p_required_count, const Vector3 &p_marker_pos, bool p_has_marker) {
	ERR_FAIL_COND(!quests.has(p_quest_id));
	ObjectiveDef obj;
	obj.id = p_obj_id;
	obj.type = ObjectiveType(CLAMP(p_type, int(OBJ_TALK), int(OBJ_CUSTOM)));
	obj.target_id = p_target_id;
	obj.required_count = MAX(1, p_required_count);
	obj.marker_pos = p_marker_pos;
	obj.has_marker = p_has_marker;
	quests[p_quest_id].objectives.push_back(obj);
}

bool HybridQuestManager::start_quest(const StringName &p_quest_id) {
	if (!quests.has(p_quest_id) || quests[p_quest_id].state == QUEST_ACTIVE || quests[p_quest_id].state == QUEST_COMPLETED) {
		return false;
	}
	quests[p_quest_id].state = QUEST_ACTIVE;
	emit_signal(SNAME("quest_started"), p_quest_id);
	return true;
}

void HybridQuestManager::_check_quest_completion(QuestDef &r_q) {
	if (r_q.state != QUEST_ACTIVE || r_q.objectives.is_empty()) {
		return;
	}
	for (uint32_t i = 0; i < r_q.objectives.size(); i++) {
		if (!r_q.objectives[i].completed) {
			return;
		}
	}
	r_q.state = QUEST_COMPLETED;
	emit_signal(SNAME("quest_completed"), r_q.id, r_q.rewards);
}

int HybridQuestManager::report_progress(int p_objective_type, const StringName &p_target_id, int p_delta) {
	int updated = 0;
	for (KeyValue<StringName, QuestDef> &E : quests) {
		QuestDef &q = E.value;
		if (q.state != QUEST_ACTIVE) {
			continue;
		}
		for (uint32_t i = 0; i < q.objectives.size(); i++) {
			ObjectiveDef &obj = q.objectives[i];
			if (!obj.completed && int(obj.type) == p_objective_type && obj.target_id == p_target_id) {
				obj.current_count = CLAMP(obj.current_count + p_delta, 0, obj.required_count);
				if (obj.current_count >= obj.required_count) {
					obj.completed = true;
				}
				updated++;
				emit_signal(SNAME("objective_updated"), q.id, obj.id, obj.current_count, obj.required_count);
			}
		}
		_check_quest_completion(q);
	}
	return updated;
}

int HybridQuestManager::get_quest_state(const StringName &p_quest_id) const {
	return quests.has(p_quest_id) ? int(quests[p_quest_id].state) : int(QUEST_LOCKED);
}

Dictionary HybridQuestManager::get_quest_summary(const StringName &p_quest_id) const {
	Dictionary out;
	if (!quests.has(p_quest_id)) {
		return out;
	}
	const QuestDef &q = quests[p_quest_id];
	out["id"] = q.id;
	out["title"] = q.title;
	out["is_main_quest"] = q.is_main_quest;
	out["state"] = int(q.state);
	out["rewards"] = q.rewards;
	Array objs;
	for (uint32_t i = 0; i < q.objectives.size(); i++) {
		Dictionary o;
		o["id"] = q.objectives[i].id;
		o["current"] = q.objectives[i].current_count;
		o["required"] = q.objectives[i].required_count;
		o["completed"] = q.objectives[i].completed;
		objs.push_back(o);
	}
	out["objectives"] = objs;
	return out;
}

Array HybridQuestManager::get_active_markers() const {
	Array out;
	for (const KeyValue<StringName, QuestDef> &E : quests) {
		const QuestDef &q = E.value;
		if (q.state != QUEST_ACTIVE) {
			continue;
		}
		for (uint32_t i = 0; i < q.objectives.size(); i++) {
			const ObjectiveDef &obj = q.objectives[i];
			if (!obj.completed && obj.has_marker) {
				Dictionary m;
				m["quest_id"] = q.id;
				m["objective_id"] = obj.id;
				m["position"] = obj.marker_pos;
				out.push_back(m);
			}
		}
	}
	return out;
}

void HybridQuestManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("register_quest", "quest_id", "title", "is_main", "rewards"), &HybridQuestManager::register_quest, DEFVAL(false), DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("add_objective", "quest_id", "obj_id", "type", "target_id", "required_count", "marker_pos", "has_marker"), &HybridQuestManager::add_objective, DEFVAL(1), DEFVAL(Vector3()), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("start_quest", "quest_id"), &HybridQuestManager::start_quest);
	ClassDB::bind_method(D_METHOD("report_progress", "objective_type", "target_id", "delta"), &HybridQuestManager::report_progress, DEFVAL(1));
	ClassDB::bind_method(D_METHOD("get_quest_state", "quest_id"), &HybridQuestManager::get_quest_state);
	ClassDB::bind_method(D_METHOD("get_quest_summary", "quest_id"), &HybridQuestManager::get_quest_summary);
	ClassDB::bind_method(D_METHOD("get_active_markers"), &HybridQuestManager::get_active_markers);

	BIND_ENUM_CONSTANT(QUEST_LOCKED);
	BIND_ENUM_CONSTANT(QUEST_ACTIVE);
	BIND_ENUM_CONSTANT(QUEST_COMPLETED);
	BIND_ENUM_CONSTANT(QUEST_FAILED);

	BIND_ENUM_CONSTANT(OBJ_TALK);
	BIND_ENUM_CONSTANT(OBJ_DEFEAT);
	BIND_ENUM_CONSTANT(OBJ_COLLECT);
	BIND_ENUM_CONSTANT(OBJ_REACH_ZONE);
	BIND_ENUM_CONSTANT(OBJ_CUSTOM);

	ADD_SIGNAL(MethodInfo("quest_started", PropertyInfo(Variant::STRING_NAME, "quest_id")));
	ADD_SIGNAL(MethodInfo("objective_updated", PropertyInfo(Variant::STRING_NAME, "quest_id"), PropertyInfo(Variant::STRING_NAME, "objective_id"), PropertyInfo(Variant::INT, "current"), PropertyInfo(Variant::INT, "required")));
	ADD_SIGNAL(MethodInfo("quest_completed", PropertyInfo(Variant::STRING_NAME, "quest_id"), PropertyInfo(Variant::DICTIONARY, "rewards")));
}
