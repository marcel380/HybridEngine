/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_ai_extras.h"
#include "hybrid_ai_sense_3d.h"
#include "hybrid_behavior_tree.h"
#include "hybrid_crowd_manager.h"
#include "hybrid_living_world_ai.h"
#include "hybrid_squad_director.h"

#include "core/object/callable_mp.h"
#include "core/object/class_db.h"

#ifdef TOOLS_ENABLED
#include "editor/plugins/editor_plugin.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/label.h"
#include "scene/gui/tree.h"
#include "scene/scene_string_names.h"

// Lightweight visual Behavior Tree bottom-panel editor (#49) — shown ONLY when a HybridBehaviorTree node is selected.
class HybridBTEditorPlugin : public EditorPlugin {
	GDCLASS(HybridBTEditorPlugin, EditorPlugin);

private:
	HybridBehaviorTree *current_bt = nullptr;
	VBoxContainer *panel = nullptr;
	Tree *tree_view = nullptr;
	Label *status_label = nullptr;
	Button *bottom_btn = nullptr;

	void _rebuild_view() {
		if (!tree_view) {
			return;
		}
		tree_view->clear();
		if (!current_bt) {
			return;
		}
		Dictionary graph_data = current_bt->get_visual_graph_data();
		StringName root_id = graph_data.get("root", StringName());
		StringName active_id = graph_data.get("active_node", StringName());
		Array nodes = graph_data.get("nodes", Array());
		if (status_label) {
			status_label->set_text(vformat("HybridBehaviorTree: %s | Nodes: %d | Active: %s", current_bt->get_name(), nodes.size(), String(active_id)));
		}
		TreeItem *root_item = tree_view->create_item();
		root_item->set_text(0, root_id != StringName() ? String(root_id) : String("(Empty Tree)"));
		for (int i = 0; i < nodes.size(); i++) {
			Dictionary nd = nodes[i];
			String nid = String(nd.get("id", ""));
			if (nid == String(root_id)) {
				continue;
			}
			TreeItem *it = tree_view->create_item(root_item);
			it->set_text(0, vformat("%s (type=%d, parent=%s)", nid, int(nd.get("type", 0)), String(nd.get("parent", ""))));
		}
	}

	void _add_quick_node(int p_type, const String &p_prefix) {
		if (!current_bt) {
			return;
		}
		String nid = vformat("%s_%d", p_prefix, current_bt->get_node_count() + 1);
		current_bt->add_bt_node(StringName(nid), p_type, current_bt->get_root_node_id());
		_rebuild_view();
	}

public:
	virtual String get_plugin_name() const override { return "HybridBehaviorTree"; }
	virtual bool handles(Object *p_object) const override { return Object::cast_to<HybridBehaviorTree>(p_object) != nullptr; }

	virtual void edit(Object *p_object) override {
		current_bt = Object::cast_to<HybridBehaviorTree>(p_object);
		_rebuild_view();
	}

	virtual void make_visible(bool p_visible) override {
		if (bottom_btn) {
			bottom_btn->set_visible(p_visible);
		}
		if (p_visible) {
			_rebuild_view();
		}
	}

	HybridBTEditorPlugin() {
		panel = memnew(VBoxContainer);
		panel->set_custom_minimum_size(Size2(0, 180));

		HBoxContainer *bar = memnew(HBoxContainer);
		panel->add_child(bar);

		status_label = memnew(Label);
		status_label->set_text("HybridBehaviorTree Visual Editor");
		status_label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		bar->add_child(status_label);

		Button *btn_sel = memnew(Button);
		btn_sel->set_text("+ Selector");
		btn_sel->connect(SceneStringName(pressed), callable_mp(this, &HybridBTEditorPlugin::_add_quick_node).bind(int(HybridBehaviorTree::BT_SELECTOR), String("Selector")));
		bar->add_child(btn_sel);

		Button *btn_seq = memnew(Button);
		btn_seq->set_text("+ Sequence");
		btn_seq->connect(SceneStringName(pressed), callable_mp(this, &HybridBTEditorPlugin::_add_quick_node).bind(int(HybridBehaviorTree::BT_SEQUENCE), String("Sequence")));
		bar->add_child(btn_seq);

		Button *btn_act = memnew(Button);
		btn_act->set_text("+ Action");
		btn_act->connect(SceneStringName(pressed), callable_mp(this, &HybridBTEditorPlugin::_add_quick_node).bind(int(HybridBehaviorTree::BT_ACTION), String("Action")));
		bar->add_child(btn_act);

		Button *btn_ref = memnew(Button);
		btn_ref->set_text("Refresh");
		btn_ref->connect(SceneStringName(pressed), callable_mp(this, &HybridBTEditorPlugin::_rebuild_view));
		bar->add_child(btn_ref);

		tree_view = memnew(Tree);
		tree_view->set_v_size_flags(Control::SIZE_EXPAND_FILL);
		panel->add_child(tree_view);

		bottom_btn = add_control_to_bottom_panel(panel, "Hybrid BT");
		if (bottom_btn) {
			bottom_btn->set_visible(false);
		}
	}
};
#endif // TOOLS_ENABLED

void initialize_hybrid_ai_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(HybridBehaviorTree);
		GDREGISTER_CLASS(HybridHSM);
		GDREGISTER_CLASS(HybridSquadDirector);
		GDREGISTER_CLASS(HybridUtilityAI);
		GDREGISTER_CLASS(HybridAIDebugger);
		GDREGISTER_CLASS(HybridGOAPPlanner);
		GDREGISTER_CLASS(HybridFactionBlackboard);
		GDREGISTER_CLASS(HybridAIReplayTimeline);
#ifndef _3D_DISABLED
		GDREGISTER_CLASS(HybridAISense3D);
		GDREGISTER_CLASS(HybridCrowdManager);
		GDREGISTER_CLASS(HybridNPCSchedule);
		GDREGISTER_CLASS(HybridNavLink3D);
		GDREGISTER_CLASS(HybridNavTileCache3D);
		GDREGISTER_CLASS(HybridOffscreenNPCSim);
		GDREGISTER_CLASS(HybridEQS);
		GDREGISTER_CLASS(HybridSmartObject3D);
		GDREGISTER_CLASS(HybridHPAStar);
#endif
	}
#ifdef TOOLS_ENABLED
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		EditorPlugins::add_by_type<HybridBTEditorPlugin>();
	}
#endif
}

void uninitialize_hybrid_ai_module(ModuleInitializationLevel p_level) {
	(void)p_level;
}
