/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "register_types.h"

#include "hybrid_core_systems.h"
#include "hybrid_data_table.h"
#include "hybrid_dialogue.h"
#include "hybrid_gas.h"
#include "hybrid_inventory.h"
#include "hybrid_net_persistence.h"
#include "hybrid_quest_manager.h"
#include "hybrid_rpg_tools.h"
#include "hybrid_save_system.h"
#include "hybrid_world_map_calendar.h"

#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"

#ifdef TOOLS_ENABLED
#include "editor/editor_interface.h"
#include "editor/plugins/editor_plugin.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/graph_edit.h"
#include "scene/gui/graph_node.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/spin_box.h"
#include "scene/gui/tab_container.h"
#include "scene/gui/text_edit.h"
#include "scene/gui/tree.h"
#include "scene/scene_string_names.h"

// P031-P040: Native Godot Editor RPG Studio bottom-panel dock (100% standard Godot EditorTheme controls).
class HybridRPGStudioPlugin : public EditorPlugin {
	GDCLASS(HybridRPGStudioPlugin, EditorPlugin);

private:
	TabContainer *tabs = nullptr;
	Button *bottom_btn = nullptr;

	// P031: DataTable Spreadsheet
	Ref<HybridDataTable> active_table;
	LineEdit *dt_search = nullptr;
	Tree *dt_tree = nullptr;
	Label *dt_status = nullptr;

	// P032: Dialogue GraphEdit + Live Simulator
	Ref<HybridDialogueGraph> active_dialogue;
	GraphEdit *dlg_graph = nullptr;
	Label *dlg_sim_label = nullptr;
	HybridDialogueRunner *dlg_runner = nullptr;

	// P033: Quest Editor
	HybridQuestManager *active_quest_mgr = nullptr;
	LineEdit *q_id_edit = nullptr;
	LineEdit *q_title_edit = nullptr;
	Tree *q_tree = nullptr;

	// P034: Ability Builder
	HybridAbilitySystem *active_abilities = nullptr;
	LineEdit *ab_id_edit = nullptr;
	SpinBox *ab_cost_spin = nullptr;
	SpinBox *ab_cd_spin = nullptr;
	SpinBox *ab_mult_spin = nullptr;
	Label *ab_preview = nullptr;

	// P035: Element Matrix
	Tree *elem_tree = nullptr;

	// P036: Loot Table + 10k Simulator
	Ref<HybridLootTable> active_loot;
	Tree *loot_tree = nullptr;
	Label *loot_sim_label = nullptr;

	// P037: Enemy Wizard
	LineEdit *en_name = nullptr;
	SpinBox *en_hp = nullptr;
	SpinBox *en_atk = nullptr;
	LineEdit *en_path = nullptr;
	Label *en_status = nullptr;

	// P038: NPC 24h Schedule
	Node *active_schedule = nullptr;
	Tree *sched_tree = nullptr;

	// P039: Shop & Crafting
	HybridShopInventory *active_shop = nullptr;
	Tree *shop_tree = nullptr;

	// P040: Live State Inspector
	TextEdit *live_output = nullptr;

	void _refresh_datatable() {
		if (!dt_tree) {
			return;
		}
		dt_tree->clear();
		if (active_table.is_null()) {
			if (dt_status) {
				dt_status->set_text("Select a HybridDataTable resource to edit rows, sort & export CSV/JSON.");
			}
			return;
		}
		const String filter = dt_search ? dt_search->get_text().strip_edges().to_lower() : String();
		PackedStringArray cols = active_table->get_columns();
		const int num_cols = MAX(1, cols.size());
		dt_tree->set_columns(num_cols);
		dt_tree->set_column_titles_visible(true);
		for (int c = 0; c < cols.size(); c++) {
			dt_tree->set_column_title(c, cols[c]);
		}
		TreeItem *root = dt_tree->create_item();
		dt_tree->set_hide_root(true);
		PackedStringArray ids = active_table->get_row_ids();
		int shown = 0;
		for (int i = 0; i < ids.size(); i++) {
			Dictionary row = active_table->get_row(StringName(ids[i]));
			bool match = filter.is_empty() || ids[i].to_lower().contains(filter);
			if (!match) {
				Array vals = row.values();
				for (int v = 0; v < vals.size(); v++) {
					if (String(vals[v]).to_lower().contains(filter)) {
						match = true;
						break;
					}
				}
			}
			if (!match) {
				continue;
			}
			TreeItem *it = dt_tree->create_item(root);
			for (int c = 0; c < cols.size(); c++) {
				it->set_text(c, String(row.get(cols[c], "")));
				it->set_editable(c, c > 0);
			}
			shown++;
		}
		if (dt_status) {
			dt_status->set_text(vformat("Rows: %d / %d", shown, ids.size()));
		}
	}

	void _refresh_dialogue() {
		if (!dlg_graph) {
			return;
		}
		dlg_graph->clear_connections();
		for (int i = dlg_graph->get_child_count() - 1; i >= 0; i--) {
			GraphNode *gn = Object::cast_to<GraphNode>(dlg_graph->get_child(i));
			if (gn) {
				dlg_graph->remove_child(gn);
				memdelete(gn);
			}
		}
		if (active_dialogue.is_null()) {
			return;
		}
		PackedStringArray ids = active_dialogue->get_node_ids();
		for (int i = 0; i < ids.size(); i++) {
			Dictionary info = active_dialogue->get_dialogue_node_info(StringName(ids[i]));
			GraphNode *gn = memnew(GraphNode);
			gn->set_name(ids[i]);
			gn->set_title(vformat("%s [%s]", String(info.get("speaker", "NPC")), String(info.get("expression", "Neutral"))));
			gn->set_position_offset(Vector2(real_t(i % 4) * real_t(260.0), real_t(i / 4) * real_t(150.0)));
			Label *lbl = memnew(Label);
			lbl->set_text(String(info.get("text", "")));
			gn->add_child(lbl);
			gn->set_slot(0, true, 0, Color(0.5f, 0.8f, 1.0f), true, 0, Color(0.5f, 1.0f, 0.6f));
			dlg_graph->add_child(gn);
		}
		for (int i = 0; i < ids.size(); i++) {
			Dictionary info = active_dialogue->get_dialogue_node_info(StringName(ids[i]));
			String next_id = String(info.get("next_node_id", ""));
			if (!next_id.is_empty() && dlg_graph->has_node(NodePath(next_id))) {
				dlg_graph->connect_node(StringName(ids[i]), 0, StringName(next_id), 0);
			}
		}
	}

	void _simulate_dialogue() {
		if (!dlg_sim_label) {
			return;
		}
		if (active_dialogue.is_null() || active_dialogue->get_node_count() == 0) {
			dlg_sim_label->set_text("No HybridDialogueGraph selected.");
			return;
		}
		if (!dlg_runner) {
			dlg_runner = memnew(HybridDialogueRunner);
			add_child(dlg_runner);
		}
		if (!dlg_runner->is_active()) {
			dlg_runner->start_dialogue(active_dialogue);
		} else {
			dlg_runner->advance();
		}
		Dictionary line = dlg_runner->get_current_line();
		if (line.is_empty()) {
			dlg_sim_label->set_text("[Simulation finished - click again to restart]");
		} else {
			dlg_sim_label->set_text(vformat("%s (%s): %s", String(line.get("speaker", "")), String(line.get("expression", "")), String(line.get("text", ""))));
		}
	}

	void _add_quick_quest() {
		if (!active_quest_mgr || !q_id_edit || !q_title_edit) {
			return;
		}
		const String qid = q_id_edit->get_text().strip_edges();
		const String title = q_title_edit->get_text().strip_edges();
		if (qid.is_empty()) {
			return;
		}
		active_quest_mgr->register_quest(StringName(qid), title.is_empty() ? qid : title, true);
		active_quest_mgr->start_quest(StringName(qid));
		if (q_tree) {
			TreeItem *root = q_tree->get_root() ? q_tree->get_root() : q_tree->create_item();
			TreeItem *it = q_tree->create_item(root);
			it->set_text(0, vformat("%s — %s [ACTIVE]", qid, title));
		}
	}

	void _preview_ability() {
		if (!ab_preview || !ab_cost_spin || !ab_cd_spin || !ab_mult_spin) {
			return;
		}
		const double cost = ab_cost_spin->get_value();
		const double cd = ab_cd_spin->get_value();
		const double mult = ab_mult_spin->get_value();
		const double est_dmg = 50.0 * mult;
		const double dps = cd > 0.05 ? est_dmg / cd : est_dmg;
		ab_preview->set_text(vformat("Est. Damage: %.1f | Cost: %.1f | CD: %.1fs | DPS: %.1f", est_dmg, cost, cd, dps));
		if (active_abilities && ab_id_edit && !ab_id_edit->get_text().strip_edges().is_empty()) {
			active_abilities->register_ability(StringName(ab_id_edit->get_text().strip_edges()), SNAME("mana"), float(cost), float(cd));
		}
	}

	void _refresh_element_matrix() {
		if (!elem_tree) {
			return;
		}
		elem_tree->clear();
		elem_tree->set_columns(4);
		elem_tree->set_column_titles_visible(true);
		elem_tree->set_column_title(0, "Attacker");
		elem_tree->set_column_title(1, "Defender");
		elem_tree->set_column_title(2, "Multiplier");
		elem_tree->set_column_title(3, "Reaction");
		TreeItem *root = elem_tree->create_item();
		elem_tree->set_hide_root(true);
		const char *names[4] = { "Fire", "Water", "Ice", "Lightning" };
		Object *es = Engine::get_singleton()->get_singleton_object("HybridElementSystem");
		for (int a = 0; a < 4; a++) {
			for (int d = 0; d < 4; d++) {
				if (a == d) {
					continue;
				}
				TreeItem *it = elem_tree->create_item(root);
				it->set_text(0, names[a]);
				it->set_text(1, names[d]);
				double mult = 1.0;
				String react = "None";
				if (es && es->has_method("get_reaction_multiplier")) {
					mult = double(es->call("get_reaction_multiplier", a + 1, d + 1));
				}
				if (es && es->has_method("get_reaction_name")) {
					react = String(es->call("get_reaction_name", a + 1, d + 1));
				}
				it->set_text(2, vformat("%.2fx", mult));
				it->set_text(3, react);
			}
		}
	}

	void _simulate_loot_10k() {
		if (!loot_sim_label) {
			return;
		}
		if (active_loot.is_null()) {
			active_loot.instantiate();
			active_loot->add_entry(SNAME("CommonHerb"), 70.0f, 1, 3);
			active_loot->add_entry(SNAME("RareGem"), 25.0f, 1, 1);
			active_loot->add_entry(SNAME("MythicBlade"), 5.0f, 1, 1);
		}
		Dictionary sim = active_loot->simulate_rolls(10000);
		loot_sim_label->set_text(vformat("10,000 rolls complete | Max Error: %.3f%% | Pass: %s", double(sim.get("max_error_pct", 0.0)), bool(sim.get("within_tolerance", false)) ? "YES" : "NO"));
		if (loot_tree) {
			loot_tree->clear();
			loot_tree->set_columns(4);
			loot_tree->set_column_titles_visible(true);
			loot_tree->set_column_title(0, "Item");
			loot_tree->set_column_title(1, "Drops");
			loot_tree->set_column_title(2, "Observed %");
			loot_tree->set_column_title(3, "Expected %");
			TreeItem *root = loot_tree->create_item();
			loot_tree->set_hide_root(true);
			Dictionary items = sim.get("items", Dictionary());
			Array ks = items.keys();
			for (int i = 0; i < ks.size(); i++) {
				Dictionary st = items[ks[i]];
				TreeItem *it = loot_tree->create_item(root);
				it->set_text(0, String(ks[i]));
				it->set_text(1, itos(int(st.get("drops", 0))));
				it->set_text(2, vformat("%.2f%%", double(st.get("observed_pct", 0.0))));
				it->set_text(3, vformat("%.2f%%", double(st.get("expected_pct", 0.0))));
			}
		}
	}

	void _generate_enemy_from_wizard() {
		if (!en_name || !en_hp || !en_atk || !en_path || !en_status) {
			return;
		}
		Ref<HybridEnemyWizard> wiz;
		wiz.instantiate();
		Dictionary r = wiz->create_enemy_scene(en_name->get_text(), float(en_hp->get_value()), float(en_atk->get_value()), active_loot, en_path->get_text().strip_edges());
		if (bool(r.get("success", false))) {
			en_status->set_text(vformat("Created %s (%d nodes)", String(r.get("enemy_name", "")), int(r.get("node_count", 0))));
		} else {
			en_status->set_text(vformat("Error: %s", String(r.get("error", "Unknown"))));
		}
	}

	void _refresh_live_inspector() {
		if (!live_output) {
			return;
		}
		Node *root = EditorInterface::get_singleton() ? EditorInterface::get_singleton()->get_edited_scene_root() : nullptr;
		HybridLiveGameInspector *insp = memnew(HybridLiveGameInspector);
		Dictionary snap = insp->inspect_world(root);
		memdelete(insp);
		live_output->set_text(vformat("Nodes scanned: %d\nInventories: %s\nQuests: %s\nAttributes: %s\nEnvironment: %s",
				int(snap.get("node_count", 0)),
				String(Variant(snap.get("inventories", Array()))),
				String(Variant(snap.get("quests", Array()))),
				String(Variant(snap.get("attributes", Array()))),
				String(Variant(snap.get("environment", Array())))));
	}

public:
	virtual String get_plugin_name() const override { return "HybridRPGStudio"; }
	virtual bool handles(Object *p_object) const override {
		return Object::cast_to<HybridDataTable>(p_object) != nullptr ||
				Object::cast_to<HybridDialogueGraph>(p_object) != nullptr ||
				Object::cast_to<HybridQuestManager>(p_object) != nullptr ||
				Object::cast_to<HybridAbilitySystem>(p_object) != nullptr ||
				Object::cast_to<HybridLootTable>(p_object) != nullptr ||
				Object::cast_to<HybridShopInventory>(p_object) != nullptr ||
				(p_object && p_object->get_class() == "HybridNPCSchedule");
	}

	virtual void edit(Object *p_object) override {
		if (HybridDataTable *t = Object::cast_to<HybridDataTable>(p_object)) {
			active_table = Ref<HybridDataTable>(t);
			_refresh_datatable();
			if (tabs) {
				tabs->set_current_tab(0);
			}
		} else if (HybridDialogueGraph *g = Object::cast_to<HybridDialogueGraph>(p_object)) {
			active_dialogue = Ref<HybridDialogueGraph>(g);
			_refresh_dialogue();
			if (tabs) {
				tabs->set_current_tab(1);
			}
		} else if (HybridQuestManager *q = Object::cast_to<HybridQuestManager>(p_object)) {
			active_quest_mgr = q;
			if (tabs) {
				tabs->set_current_tab(2);
			}
		} else if (HybridAbilitySystem *a = Object::cast_to<HybridAbilitySystem>(p_object)) {
			active_abilities = a;
			if (tabs) {
				tabs->set_current_tab(3);
			}
		} else if (HybridLootTable *l = Object::cast_to<HybridLootTable>(p_object)) {
			active_loot = Ref<HybridLootTable>(l);
			if (tabs) {
				tabs->set_current_tab(5);
			}
		} else if (HybridShopInventory *s = Object::cast_to<HybridShopInventory>(p_object)) {
			active_shop = s;
			if (tabs) {
				tabs->set_current_tab(8);
			}
		} else if (p_object && p_object->get_class() == "HybridNPCSchedule") {
			active_schedule = Object::cast_to<Node>(p_object);
			if (tabs) {
				tabs->set_current_tab(7);
			}
		}
	}

	virtual void make_visible(bool p_visible) override {
		if (bottom_btn) {
			bottom_btn->set_visible(p_visible);
		}
	}

	HybridRPGStudioPlugin() {
		tabs = memnew(TabContainer);
		tabs->set_custom_minimum_size(Size2(0, 220));

		// Tab 0: P031 DataTable
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("DataTable");
			HBoxContainer *hb = memnew(HBoxContainer);
			dt_search = memnew(LineEdit);
			dt_search->set_placeholder("Filter rows...");
			dt_search->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			hb->add_child(dt_search);
			Button *b_ref = memnew(Button);
			b_ref->set_text("Refresh");
			b_ref->connect(SceneStringName(pressed), callable_mp(this, &HybridRPGStudioPlugin::_refresh_datatable));
			hb->add_child(b_ref);
			dt_status = memnew(Label);
			hb->add_child(dt_status);
			vb->add_child(hb);
			dt_tree = memnew(Tree);
			dt_tree->set_v_size_flags(Control::SIZE_EXPAND_FILL);
			vb->add_child(dt_tree);
			tabs->add_child(vb);
		}

		// Tab 1: P032 Dialogue GraphEdit + Simulator
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("Dialogue");
			HBoxContainer *hb = memnew(HBoxContainer);
			Button *b_sim = memnew(Button);
			b_sim->set_text("Simulate Conversation");
			b_sim->connect(SceneStringName(pressed), callable_mp(this, &HybridRPGStudioPlugin::_simulate_dialogue));
			hb->add_child(b_sim);
			dlg_sim_label = memnew(Label);
			dlg_sim_label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			hb->add_child(dlg_sim_label);
			vb->add_child(hb);
			dlg_graph = memnew(GraphEdit);
			dlg_graph->set_v_size_flags(Control::SIZE_EXPAND_FILL);
			vb->add_child(dlg_graph);
			tabs->add_child(vb);
		}

		// Tab 2: P033 Quests
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("Quests");
			HBoxContainer *hb = memnew(HBoxContainer);
			q_id_edit = memnew(LineEdit);
			q_id_edit->set_placeholder("quest_id");
			hb->add_child(q_id_edit);
			q_title_edit = memnew(LineEdit);
			q_title_edit->set_placeholder("Quest Title");
			q_title_edit->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			hb->add_child(q_title_edit);
			Button *b_add = memnew(Button);
			b_add->set_text("+ Add Quest");
			b_add->connect(SceneStringName(pressed), callable_mp(this, &HybridRPGStudioPlugin::_add_quick_quest));
			hb->add_child(b_add);
			vb->add_child(hb);
			q_tree = memnew(Tree);
			q_tree->set_v_size_flags(Control::SIZE_EXPAND_FILL);
			vb->add_child(q_tree);
			tabs->add_child(vb);
		}

		// Tab 3: P034 Ability Builder
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("Abilities");
			HBoxContainer *hb = memnew(HBoxContainer);
			ab_id_edit = memnew(LineEdit);
			ab_id_edit->set_placeholder("ability_id");
			hb->add_child(ab_id_edit);
			ab_cost_spin = memnew(SpinBox);
			ab_cost_spin->set_prefix("Cost:");
			ab_cost_spin->set_value(20.0);
			hb->add_child(ab_cost_spin);
			ab_cd_spin = memnew(SpinBox);
			ab_cd_spin->set_prefix("CD:");
			ab_cd_spin->set_step(0.1);
			ab_cd_spin->set_value(4.0);
			hb->add_child(ab_cd_spin);
			ab_mult_spin = memnew(SpinBox);
			ab_mult_spin->set_prefix("Mult:");
			ab_mult_spin->set_step(0.1);
			ab_mult_spin->set_value(1.5);
			hb->add_child(ab_mult_spin);
			Button *b_calc = memnew(Button);
			b_calc->set_text("Preview / Register");
			b_calc->connect(SceneStringName(pressed), callable_mp(this, &HybridRPGStudioPlugin::_preview_ability));
			hb->add_child(b_calc);
			vb->add_child(hb);
			ab_preview = memnew(Label);
			vb->add_child(ab_preview);
			tabs->add_child(vb);
		}

		// Tab 4: P035 Element Matrix
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("Elements");
			Button *b_ref = memnew(Button);
			b_ref->set_text("Refresh Element Matrix");
			b_ref->connect(SceneStringName(pressed), callable_mp(this, &HybridRPGStudioPlugin::_refresh_element_matrix));
			vb->add_child(b_ref);
			elem_tree = memnew(Tree);
			elem_tree->set_v_size_flags(Control::SIZE_EXPAND_FILL);
			vb->add_child(elem_tree);
			tabs->add_child(vb);
		}

		// Tab 5: P036 Loot Simulator
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("Loot 10k");
			HBoxContainer *hb = memnew(HBoxContainer);
			Button *b_sim = memnew(Button);
			b_sim->set_text("Simulate 10,000 Rolls");
			b_sim->connect(SceneStringName(pressed), callable_mp(this, &HybridRPGStudioPlugin::_simulate_loot_10k));
			hb->add_child(b_sim);
			loot_sim_label = memnew(Label);
			loot_sim_label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			hb->add_child(loot_sim_label);
			vb->add_child(hb);
			loot_tree = memnew(Tree);
			loot_tree->set_v_size_flags(Control::SIZE_EXPAND_FILL);
			vb->add_child(loot_tree);
			tabs->add_child(vb);
		}

		// Tab 6: P037 Enemy Wizard
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("Enemy Wizard");
			HBoxContainer *hb = memnew(HBoxContainer);
			en_name = memnew(LineEdit);
			en_name->set_text("GoblinRaider");
			hb->add_child(en_name);
			en_hp = memnew(SpinBox);
			en_hp->set_prefix("HP:");
			en_hp->set_max(100000);
			en_hp->set_value(150);
			hb->add_child(en_hp);
			en_atk = memnew(SpinBox);
			en_atk->set_prefix("ATK:");
			en_atk->set_max(10000);
			en_atk->set_value(22);
			hb->add_child(en_atk);
			en_path = memnew(LineEdit);
			en_path->set_placeholder("res://enemies/goblin.tscn");
			en_path->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			hb->add_child(en_path);
			Button *b_gen = memnew(Button);
			b_gen->set_text("Create Enemy .tscn");
			b_gen->connect(SceneStringName(pressed), callable_mp(this, &HybridRPGStudioPlugin::_generate_enemy_from_wizard));
			hb->add_child(b_gen);
			vb->add_child(hb);
			en_status = memnew(Label);
			vb->add_child(en_status);
			tabs->add_child(vb);
		}

		// Tab 7: P038 NPC 24h Schedule
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("24h Schedule");
			sched_tree = memnew(Tree);
			sched_tree->set_columns(3);
			sched_tree->set_column_titles_visible(true);
			sched_tree->set_column_title(0, "Window (00-24h)");
			sched_tree->set_column_title(1, "Activity");
			sched_tree->set_column_title(2, "Rain Shelter");
			sched_tree->set_v_size_flags(Control::SIZE_EXPAND_FILL);
			vb->add_child(sched_tree);
			tabs->add_child(vb);
		}

		// Tab 8: P039 Shop & Crafting
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("Shop & Craft");
			shop_tree = memnew(Tree);
			shop_tree->set_columns(4);
			shop_tree->set_column_titles_visible(true);
			shop_tree->set_column_title(0, "Item ID");
			shop_tree->set_column_title(1, "Buy");
			shop_tree->set_column_title(2, "Sell");
			shop_tree->set_column_title(3, "Daily Stock");
			shop_tree->set_v_size_flags(Control::SIZE_EXPAND_FILL);
			vb->add_child(shop_tree);
			tabs->add_child(vb);
		}

		// Tab 9: P040 Live Game State Inspector
		{
			VBoxContainer *vb = memnew(VBoxContainer);
			vb->set_name("Live State");
			Button *b_scan = memnew(Button);
			b_scan->set_text("Inspect Scene / Runtime State");
			b_scan->connect(SceneStringName(pressed), callable_mp(this, &HybridRPGStudioPlugin::_refresh_live_inspector));
			vb->add_child(b_scan);
			live_output = memnew(TextEdit);
			live_output->set_editable(false);
			live_output->set_v_size_flags(Control::SIZE_EXPAND_FILL);
			vb->add_child(live_output);
			tabs->add_child(vb);
		}

		bottom_btn = add_control_to_bottom_panel(tabs, "Hybrid RPG Studio");
		if (bottom_btn) {
			bottom_btn->set_visible(false);
		}
	}
};
#endif // TOOLS_ENABLED

static HybridSaveSystem *hybrid_save_singleton = nullptr;
static HybridEventBus *hybrid_event_bus_singleton = nullptr;
static HybridInputManager *hybrid_input_singleton = nullptr;
static HybridLocalization *hybrid_localization_singleton = nullptr;

void initialize_hybrid_gameplay_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(HybridDataTable);
		GDREGISTER_CLASS(HybridSaveSystem);
		GDREGISTER_CLASS(HybridDialogueGraph);
		GDREGISTER_CLASS(HybridDialogueRunner);
		GDREGISTER_CLASS(HybridQuestManager);
		GDREGISTER_CLASS(HybridAttributeSet);
		GDREGISTER_CLASS(HybridAbilitySystem);
		GDREGISTER_CLASS(HybridInventory);
		GDREGISTER_CLASS(HybridWorldMapSystem);
		GDREGISTER_CLASS(HybridCalendarSystem);
		GDREGISTER_CLASS(HybridEventBus);
		GDREGISTER_CLASS(HybridInputManager);
		GDREGISTER_CLASS(HybridLocalization);
		GDREGISTER_CLASS(HybridCoopSession);
		GDREGISTER_CLASS(HybridLootTable);
		GDREGISTER_CLASS(HybridShopInventory);
		GDREGISTER_CLASS(HybridEnemyWizard);
		GDREGISTER_CLASS(HybridLiveGameInspector);
		GDREGISTER_CLASS(HybridNetLocomotion);
		GDREGISTER_CLASS(HybridNetCombat);
		GDREGISTER_CLASS(HybridBitPacker);
		GDREGISTER_CLASS(HybridNetTransport);
		GDREGISTER_CLASS(HybridWorldDeltaSave);
		GDREGISTER_CLASS(HybridWorldDB);
		GDREGISTER_CLASS(HybridMatchReplay);

		hybrid_save_singleton = memnew(HybridSaveSystem);
		Engine::get_singleton()->add_singleton(Engine::Singleton("HybridSaveSystem", hybrid_save_singleton));

		hybrid_event_bus_singleton = memnew(HybridEventBus);
		Engine::get_singleton()->add_singleton(Engine::Singleton("HybridEventBus", hybrid_event_bus_singleton));

		hybrid_input_singleton = memnew(HybridInputManager);
		Engine::get_singleton()->add_singleton(Engine::Singleton("HybridInputManager", hybrid_input_singleton));

		hybrid_localization_singleton = memnew(HybridLocalization);
		Engine::get_singleton()->add_singleton(Engine::Singleton("HybridLocalization", hybrid_localization_singleton));
	}
#ifdef TOOLS_ENABLED
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		EditorPlugins::add_by_type<HybridRPGStudioPlugin>();
	}
#endif
}

void uninitialize_hybrid_gameplay_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	if (hybrid_localization_singleton) {
		Engine::get_singleton()->remove_singleton("HybridLocalization");
		memdelete(hybrid_localization_singleton);
		hybrid_localization_singleton = nullptr;
	}
	if (hybrid_input_singleton) {
		Engine::get_singleton()->remove_singleton("HybridInputManager");
		memdelete(hybrid_input_singleton);
		hybrid_input_singleton = nullptr;
	}
	if (hybrid_event_bus_singleton) {
		Engine::get_singleton()->remove_singleton("HybridEventBus");
		memdelete(hybrid_event_bus_singleton);
		hybrid_event_bus_singleton = nullptr;
	}
	if (hybrid_save_singleton) {
		Engine::get_singleton()->remove_singleton("HybridSaveSystem");
		memdelete(hybrid_save_singleton);
		hybrid_save_singleton = nullptr;
	}
}
