/**************************************************************************/
/*  hybrid_quest_manager.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

// #61: Universal Quest Manager with main/side quests, progressive objectives, 3D markers & rewards.
class HybridQuestManager : public Node {
	GDCLASS(HybridQuestManager, Node);

public:
	enum QuestState {
		QUEST_LOCKED = 0,
		QUEST_ACTIVE = 1,
		QUEST_COMPLETED = 2,
		QUEST_FAILED = 3,
	};

	enum ObjectiveType {
		OBJ_TALK = 0,
		OBJ_DEFEAT = 1,
		OBJ_COLLECT = 2,
		OBJ_REACH_ZONE = 3,
		OBJ_CUSTOM = 4,
	};

private:
	struct ObjectiveDef {
		StringName id;
		ObjectiveType type = OBJ_CUSTOM;
		StringName target_id;
		int required_count = 1;
		int current_count = 0;
		Vector3 marker_pos;
		bool has_marker = false;
		bool completed = false;
	};

	struct QuestDef {
		StringName id;
		String title;
		bool is_main_quest = false;
		QuestState state = QUEST_LOCKED;
		LocalVector<ObjectiveDef> objectives;
		Dictionary rewards;
	};

	HashMap<StringName, QuestDef> quests;

	void _check_quest_completion(QuestDef &r_q);

protected:
	static void _bind_methods();

public:
	void register_quest(const StringName &p_quest_id, const String &p_title, bool p_is_main = false, const Dictionary &p_rewards = Dictionary());
	void add_objective(const StringName &p_quest_id, const StringName &p_obj_id, int p_type, const StringName &p_target_id, int p_required_count = 1, const Vector3 &p_marker_pos = Vector3(), bool p_has_marker = false);
	bool start_quest(const StringName &p_quest_id);
	int report_progress(int p_objective_type, const StringName &p_target_id, int p_delta = 1);
	int get_quest_state(const StringName &p_quest_id) const;
	Dictionary get_quest_summary(const StringName &p_quest_id) const;
	Array get_active_markers() const;

	HybridQuestManager() = default;
};

VARIANT_ENUM_CAST(HybridQuestManager::QuestState);
VARIANT_ENUM_CAST(HybridQuestManager::ObjectiveType);
