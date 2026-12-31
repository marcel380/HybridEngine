/**************************************************************************/
/*  hybrid_rpg_tools.cpp                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_rpg_tools.h"

#include "hybrid_gas.h"
#include "hybrid_inventory.h"
#include "hybrid_quest_manager.h"

#include "core/io/resource_saver.h"
#include "core/math/math_funcs.h"
#include "core/math/random_pcg.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h"
#include "scene/resources/packed_scene.h"

#ifndef _3D_DISABLED
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/resources/3d/capsule_shape_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#endif

// ============================================================================
// P036: HybridLootTable
// ============================================================================

void HybridLootTable::clear_entries() {
	entries.clear();
}

void HybridLootTable::add_entry(const StringName &p_item_id, float p_weight, int p_min_qty, int p_max_qty) {
	if (p_item_id == StringName() || p_weight <= 0.0f) {
		return;
	}
	LootEntry e;
	e.item_id = p_item_id;
	e.weight = p_weight;
	e.min_qty = MAX(1, p_min_qty);
	e.max_qty = MAX(e.min_qty, p_max_qty);
	entries.push_back(e);
}

bool HybridLootTable::remove_entry(int p_index) {
	if (p_index < 0 || p_index >= int(entries.size())) {
		return false;
	}
	entries.remove_at(uint32_t(p_index));
	return true;
}

float HybridLootTable::get_total_weight() const {
	float total = 0.0f;
	for (uint32_t i = 0; i < entries.size(); i++) {
		total += entries[i].weight;
	}
	return total;
}

Array HybridLootTable::get_entries() const {
	Array out;
	const float total = MAX(1e-6f, get_total_weight());
	for (uint32_t i = 0; i < entries.size(); i++) {
		Dictionary d;
		d["item_id"] = entries[i].item_id;
		d["weight"] = entries[i].weight;
		d["probability_pct"] = (entries[i].weight / total) * 100.0f;
		d["min_qty"] = entries[i].min_qty;
		d["max_qty"] = entries[i].max_qty;
		out.push_back(d);
	}
	return out;
}

Dictionary HybridLootTable::roll_once(uint64_t p_seed_override) const {
	Dictionary d;
	if (entries.is_empty()) {
		return d;
	}
	const float total = get_total_weight();
	if (total <= 0.0f) {
		return d;
	}
	RandomPCG rng(p_seed_override != 0 ? p_seed_override : Time::get_singleton()->get_ticks_usec());
	const float pick = rng.random(0.0f, total);
	float accum = 0.0f;
	uint32_t chosen = entries.size() - 1;
	for (uint32_t i = 0; i < entries.size(); i++) {
		accum += entries[i].weight;
		if (pick <= accum) {
			chosen = i;
			break;
		}
	}
	const LootEntry &e = entries[chosen];
	const int qty = e.min_qty == e.max_qty ? e.min_qty : rng.random(e.min_qty, e.max_qty);
	d["item_id"] = e.item_id;
	d["quantity"] = qty;
	return d;
}

Dictionary HybridLootTable::simulate_rolls(int p_roll_count, uint64_t p_seed) const {
	Dictionary result;
	const int rolls = CLAMP(p_roll_count, 1, 1000000);
	result["rolls"] = rolls;
	Dictionary breakdown;
	if (entries.is_empty()) {
		result["items"] = breakdown;
		result["max_error_pct"] = 0.0;
		result["within_tolerance"] = true;
		return result;
	}
	const float total = get_total_weight();
	LocalVector<int> drop_counts;
	LocalVector<int64_t> qty_sums;
	drop_counts.resize(entries.size());
	qty_sums.resize(entries.size());
	for (uint32_t i = 0; i < entries.size(); i++) {
		drop_counts[i] = 0;
		qty_sums[i] = 0;
	}

	RandomPCG rng(p_seed);
	for (int r = 0; r < rolls; r++) {
		const float pick = rng.random(0.0f, total);
		float accum = 0.0f;
		uint32_t chosen = entries.size() - 1;
		for (uint32_t i = 0; i < entries.size(); i++) {
			accum += entries[i].weight;
			if (pick <= accum) {
				chosen = i;
				break;
			}
		}
		const LootEntry &e = entries[chosen];
		drop_counts[chosen]++;
		const int qty = e.min_qty == e.max_qty ? e.min_qty : rng.random(e.min_qty, e.max_qty);
		qty_sums[chosen] += qty;
	}

	double max_err_pct = 0.0;
	for (uint32_t i = 0; i < entries.size(); i++) {
		const double expected_pct = (double(entries[i].weight) / double(total)) * 100.0;
		const double observed_pct = (double(drop_counts[i]) / double(rolls)) * 100.0;
		const double err_pct = Math::abs(observed_pct - expected_pct);
		max_err_pct = MAX(max_err_pct, err_pct);

		Dictionary item_stat;
		item_stat["drops"] = drop_counts[i];
		item_stat["total_qty"] = qty_sums[i];
		item_stat["expected_pct"] = expected_pct;
		item_stat["observed_pct"] = observed_pct;
		item_stat["abs_error_pct"] = err_pct;
		breakdown[entries[i].item_id] = item_stat;
	}

	result["items"] = breakdown;
	result["max_error_pct"] = max_err_pct;
	result["within_tolerance"] = max_err_pct < 2.0;
	return result;
}

void HybridLootTable::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear_entries"), &HybridLootTable::clear_entries);
	ClassDB::bind_method(D_METHOD("add_entry", "item_id", "weight", "min_qty", "max_qty"), &HybridLootTable::add_entry, DEFVAL(1.0f), DEFVAL(1), DEFVAL(1));
	ClassDB::bind_method(D_METHOD("remove_entry", "index"), &HybridLootTable::remove_entry);
	ClassDB::bind_method(D_METHOD("get_entry_count"), &HybridLootTable::get_entry_count);
	ClassDB::bind_method(D_METHOD("get_total_weight"), &HybridLootTable::get_total_weight);
	ClassDB::bind_method(D_METHOD("get_entries"), &HybridLootTable::get_entries);
	ClassDB::bind_method(D_METHOD("roll_once", "seed_override"), &HybridLootTable::roll_once, DEFVAL(uint64_t(0)));
	ClassDB::bind_method(D_METHOD("simulate_rolls", "roll_count", "seed"), &HybridLootTable::simulate_rolls, DEFVAL(10000), DEFVAL(uint64_t(1337)));
}

// ============================================================================
// P039: HybridShopInventory
// ============================================================================

void HybridShopInventory::clear() {
	catalog.clear();
	recipes.clear();
}

void HybridShopInventory::add_shop_item(const StringName &p_item_id, int p_buy_price, int p_sell_price, int p_daily_stock, const StringName &p_category) {
	if (p_item_id == StringName()) {
		return;
	}
	ShopItem s;
	s.item_id = p_item_id;
	s.buy_price = MAX(0, p_buy_price);
	s.sell_price = MAX(0, p_sell_price);
	s.daily_stock = MAX(0, p_daily_stock);
	s.current_stock = s.daily_stock;
	s.category = p_category;
	catalog[p_item_id] = s;
}

int HybridShopInventory::import_from_data_table(const Ref<HybridDataTable> &p_table) {
	if (p_table.is_null()) {
		return 0;
	}
	PackedStringArray ids = p_table->get_row_ids();
	int imported = 0;
	for (int i = 0; i < ids.size(); i++) {
		const StringName id = StringName(ids[i]);
		Dictionary row = p_table->get_row(id);
		const int buy_p = row.has("buy_price") ? int(row["buy_price"]) : (row.has("price") ? int(row["price"]) : 10);
		const int sell_p = row.has("sell_price") ? int(row["sell_price"]) : MAX(1, buy_p / 2);
		const int stock = row.has("daily_stock") ? int(row["daily_stock"]) : (row.has("stock") ? int(row["stock"]) : 10);
		const StringName cat = row.has("category") ? StringName(String(row["category"])) : SNAME("General");
		add_shop_item(id, buy_p, sell_p, stock, cat);
		imported++;
	}
	return imported;
}

void HybridShopInventory::reset_daily_stock() {
	for (KeyValue<StringName, ShopItem> &kv : catalog) {
		kv.value.current_stock = kv.value.daily_stock;
	}
}

int HybridShopInventory::get_stock(const StringName &p_item_id) const {
	const ShopItem *s = catalog.getptr(p_item_id);
	return s ? s->current_stock : 0;
}

Array HybridShopInventory::get_shop_catalog() const {
	Array out;
	for (const KeyValue<StringName, ShopItem> &kv : catalog) {
		Dictionary d;
		d["item_id"] = kv.value.item_id;
		d["buy_price"] = kv.value.buy_price;
		d["sell_price"] = kv.value.sell_price;
		d["daily_stock"] = kv.value.daily_stock;
		d["current_stock"] = kv.value.current_stock;
		d["category"] = kv.value.category;
		out.push_back(d);
	}
	return out;
}

Dictionary HybridShopInventory::buy_item(const StringName &p_item_id, int p_quantity, int p_buyer_gold, Node *p_inventory) {
	Dictionary res;
	res["success"] = false;
	res["remaining_gold"] = p_buyer_gold;
	res["total_cost"] = 0;

	ShopItem *s = catalog.getptr(p_item_id);
	if (!s || p_quantity <= 0) {
		res["error"] = "Invalid item or quantity";
		return res;
	}
	if (s->current_stock < p_quantity) {
		res["error"] = "Insufficient shop stock";
		res["stock_left"] = s->current_stock;
		return res;
	}
	const int total_cost = s->buy_price * p_quantity;
	if (p_buyer_gold < total_cost) {
		res["error"] = "Insufficient gold";
		res["total_cost"] = total_cost;
		res["stock_left"] = s->current_stock;
		return res;
	}
	if (p_inventory) {
		HybridInventory *inv = Object::cast_to<HybridInventory>(p_inventory);
		if (inv && !inv->add_item(p_item_id, p_quantity, s->category)) {
			res["error"] = "Buyer inventory full or overweight";
			return res;
		}
	}
	s->current_stock -= p_quantity;
	res["success"] = true;
	res["total_cost"] = total_cost;
	res["remaining_gold"] = p_buyer_gold - total_cost;
	res["stock_left"] = s->current_stock;
	return res;
}

Dictionary HybridShopInventory::sell_item(const StringName &p_item_id, int p_quantity, Node *p_inventory) {
	Dictionary res;
	res["success"] = false;
	res["gold_earned"] = 0;
	ShopItem *s = catalog.getptr(p_item_id);
	if (!s || p_quantity <= 0) {
		res["error"] = "Invalid item or quantity";
		return res;
	}
	if (p_inventory) {
		HybridInventory *inv = Object::cast_to<HybridInventory>(p_inventory);
		if (inv && !inv->remove_item(p_item_id, p_quantity)) {
			res["error"] = "Seller does not own enough items";
			return res;
		}
	}
	s->current_stock += p_quantity;
	res["success"] = true;
	res["gold_earned"] = s->sell_price * p_quantity;
	res["stock_left"] = s->current_stock;
	return res;
}

void HybridShopInventory::register_craft_recipe(const StringName &p_recipe_id, const Dictionary &p_ingredients, const StringName &p_output_item, int p_output_count, int p_craft_fee) {
	if (p_recipe_id == StringName() || p_output_item == StringName()) {
		return;
	}
	ShopRecipe r;
	r.id = p_recipe_id;
	r.ingredients = p_ingredients.duplicate();
	r.output_item = p_output_item;
	r.output_count = MAX(1, p_output_count);
	r.craft_fee = MAX(0, p_craft_fee);
	recipes[p_recipe_id] = r;
}

bool HybridShopInventory::can_craft(const StringName &p_recipe_id, int p_buyer_gold, Node *p_inventory) const {
	const ShopRecipe *r = recipes.getptr(p_recipe_id);
	if (!r || p_buyer_gold < r->craft_fee) {
		return false;
	}
	HybridInventory *inv = Object::cast_to<HybridInventory>(p_inventory);
	if (!inv) {
		return false;
	}
	Array ks = r->ingredients.keys();
	for (int i = 0; i < ks.size(); i++) {
		const StringName ing = StringName(String(ks[i]));
		const int need = int(r->ingredients[ks[i]]);
		if (inv->get_item_count(ing) < need) {
			return false;
		}
	}
	return true;
}

Dictionary HybridShopInventory::craft_item(const StringName &p_recipe_id, int p_buyer_gold, Node *p_inventory) {
	Dictionary res;
	res["success"] = false;
	res["remaining_gold"] = p_buyer_gold;
	const ShopRecipe *r = recipes.getptr(p_recipe_id);
	if (!r || !can_craft(p_recipe_id, p_buyer_gold, p_inventory)) {
		res["error"] = "Missing ingredients, gold, or invalid recipe";
		return res;
	}
	HybridInventory *inv = Object::cast_to<HybridInventory>(p_inventory);
	Array ks = r->ingredients.keys();
	for (int i = 0; i < ks.size(); i++) {
		const StringName ing = StringName(String(ks[i]));
		const int need = int(r->ingredients[ks[i]]);
		inv->remove_item(ing, need);
	}
	inv->add_item(r->output_item, r->output_count, SNAME("Crafted"));
	res["success"] = true;
	res["output_item"] = r->output_item;
	res["output_count"] = r->output_count;
	res["remaining_gold"] = p_buyer_gold - r->craft_fee;
	return res;
}

void HybridShopInventory::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear"), &HybridShopInventory::clear);
	ClassDB::bind_method(D_METHOD("add_shop_item", "item_id", "buy_price", "sell_price", "daily_stock", "category"), &HybridShopInventory::add_shop_item, DEFVAL(10), DEFVAL(5), DEFVAL(10), DEFVAL(SNAME("General")));
	ClassDB::bind_method(D_METHOD("import_from_data_table", "table"), &HybridShopInventory::import_from_data_table);
	ClassDB::bind_method(D_METHOD("reset_daily_stock"), &HybridShopInventory::reset_daily_stock);
	ClassDB::bind_method(D_METHOD("get_stock", "item_id"), &HybridShopInventory::get_stock);
	ClassDB::bind_method(D_METHOD("get_shop_catalog"), &HybridShopInventory::get_shop_catalog);
	ClassDB::bind_method(D_METHOD("buy_item", "item_id", "quantity", "buyer_gold", "inventory"), &HybridShopInventory::buy_item, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("sell_item", "item_id", "quantity", "inventory"), &HybridShopInventory::sell_item, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("register_craft_recipe", "recipe_id", "ingredients", "output_item", "output_count", "craft_fee"), &HybridShopInventory::register_craft_recipe, DEFVAL(1), DEFVAL(0));
	ClassDB::bind_method(D_METHOD("can_craft", "recipe_id", "buyer_gold", "inventory"), &HybridShopInventory::can_craft, DEFVAL(0), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("craft_item", "recipe_id", "buyer_gold", "inventory"), &HybridShopInventory::craft_item, DEFVAL(0), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("get_recipe_count"), &HybridShopInventory::get_recipe_count);
}

// ============================================================================
// P037: HybridEnemyWizard
// ============================================================================

Dictionary HybridEnemyWizard::create_enemy_scene(const String &p_enemy_name, float p_max_hp, float p_attack_damage, const Ref<HybridLootTable> &p_loot_table, const String &p_save_path) const {
	Dictionary res;
	res["success"] = false;
	const String clean_name = p_enemy_name.strip_edges().is_empty() ? String("HybridEnemy") : p_enemy_name.strip_edges();

#ifndef _3D_DISABLED
	CharacterBody3D *root = memnew(CharacterBody3D);
	root->set_name(clean_name);
	if (p_loot_table.is_valid()) {
		root->set_meta("hybrid_loot_table", p_loot_table);
	}

	PackedStringArray child_classes;

	MeshInstance3D *mesh_inst = memnew(MeshInstance3D);
	mesh_inst->set_name("Mesh");
	Ref<CapsuleMesh> cap_mesh;
	cap_mesh.instantiate();
	mesh_inst->set_mesh(cap_mesh);
	mesh_inst->set_position(Vector3(0.0, 1.0, 0.0));
	root->add_child(mesh_inst);
	mesh_inst->set_owner(root);
	child_classes.push_back("MeshInstance3D");

	CollisionShape3D *col = memnew(CollisionShape3D);
	col->set_name("CollisionShape3D");
	Ref<CapsuleShape3D> cap_shape;
	cap_shape.instantiate();
	col->set_shape(cap_shape);
	col->set_position(Vector3(0.0, 1.0, 0.0));
	root->add_child(col);
	col->set_owner(root);
	child_classes.push_back("CollisionShape3D");

	auto add_dynamic_child = [&](const StringName &p_cls, const String &p_node_name) -> Node * {
		if (!ClassDB::class_exists(p_cls)) {
			return nullptr;
		}
		Object *obj = ClassDB::instantiate(p_cls);
		Node *n = Object::cast_to<Node>(obj);
		if (!n) {
			if (obj) {
				memdelete(obj);
			}
			return nullptr;
		}
		n->set_name(p_node_name);
		root->add_child(n);
		n->set_owner(root);
		child_classes.push_back(String(p_cls));
		return n;
	};

	add_dynamic_child(SNAME("HybridHurtbox3D"), "Hurtbox");
	add_dynamic_child(SNAME("HybridAISense3D"), "AISense");
	add_dynamic_child(SNAME("HybridBehaviorTree"), "BehaviorTree");

	HybridAttributeSet *attrs = memnew(HybridAttributeSet);
	attrs->set_name("Attributes");
	attrs->define_attribute(SNAME("max_hp"), MAX(1.0f, p_max_hp), 1.0f, 100000.0f);
	attrs->define_attribute(SNAME("hp"), MAX(1.0f, p_max_hp), 0.0f, 100000.0f);
	attrs->define_attribute(SNAME("attack_damage"), MAX(1.0f, p_attack_damage), 0.0f, 100000.0f);
	root->add_child(attrs);
	attrs->set_owner(root);
	child_classes.push_back("HybridAttributeSet");

	Ref<PackedScene> packed;
	packed.instantiate();
	Error pack_err = packed->pack(root);
	memdelete(root);

	if (pack_err != OK) {
		res["error"] = vformat("Failed to pack enemy scene (err=%d)", int(pack_err));
		return res;
	}

	if (!p_save_path.is_empty()) {
		Error save_err = ResourceSaver::save(packed, p_save_path);
		if (save_err != OK) {
			res["error"] = vformat("Failed to save enemy scene to %s (err=%d)", p_save_path, int(save_err));
			return res;
		}
	}

	res["success"] = true;
	res["enemy_name"] = clean_name;
	res["save_path"] = p_save_path;
	res["node_count"] = child_classes.size() + 1;
	res["child_classes"] = child_classes;
	res["packed_scene"] = packed;
#else
	res["error"] = "3D disabled";
#endif
	return res;
}

void HybridEnemyWizard::_bind_methods() {
	ClassDB::bind_method(D_METHOD("create_enemy_scene", "enemy_name", "max_hp", "attack_damage", "loot_table", "save_path"), &HybridEnemyWizard::create_enemy_scene, DEFVAL(120.0f), DEFVAL(18.0f), DEFVAL(Ref<HybridLootTable>()), DEFVAL(String()));
}

// ============================================================================
// P040: HybridLiveGameInspector
// ============================================================================

void HybridLiveGameInspector::_collect_recursive(Node *p_node, Array &r_inventories, Array &r_quests, Array &r_attributes, Array &r_environment, int &r_visited) const {
	if (!p_node) {
		return;
	}
	r_visited++;
	const String cls = p_node->get_class();
	if (HybridInventory *inv = Object::cast_to<HybridInventory>(p_node)) {
		Dictionary d;
		d["name"] = String(inv->get_name());
		d["used_slots"] = inv->get_used_slot_count();
		d["weight"] = inv->get_current_weight();
		r_inventories.push_back(d);
	} else if (HybridQuestManager *qm = Object::cast_to<HybridQuestManager>(p_node)) {
		Dictionary d;
		d["name"] = String(qm->get_name());
		d["active_markers"] = qm->get_active_markers().size();
		r_quests.push_back(d);
	} else if (HybridAttributeSet *as = Object::cast_to<HybridAttributeSet>(p_node)) {
		Dictionary d;
		d["name"] = String(as->get_name());
		d["modifiers"] = as->get_modifier_count();
		r_attributes.push_back(d);
	} else if (cls == "HybridSkyWeather3D" || cls == "HybridCalendarSystem") {
		Dictionary d;
		d["name"] = String(p_node->get_name());
		d["class"] = cls;
		if (p_node->has_method("get_time_of_day")) {
			d["time_of_day"] = p_node->call("get_time_of_day");
		}
		if (p_node->has_method("get_weather_preset")) {
			d["weather_preset"] = p_node->call("get_weather_preset");
		}
		r_environment.push_back(d);
	}

	for (int i = 0; i < p_node->get_child_count(); i++) {
		_collect_recursive(p_node->get_child(i), r_inventories, r_quests, r_attributes, r_environment, r_visited);
	}
}

Dictionary HybridLiveGameInspector::inspect_world(Node *p_root) const {
	Node *root = p_root;
	if (!root && is_inside_tree()) {
		SceneTree *st = get_tree();
		if (st) {
			root = st->get_root();
		}
	}
	Array inventories;
	Array quests;
	Array attributes;
	Array environment;
	int visited = 0;
	_collect_recursive(root, inventories, quests, attributes, environment, visited);

	Dictionary out;
	out["node_count"] = visited;
	out["inventories"] = inventories;
	out["quests"] = quests;
	out["attributes"] = attributes;
	out["environment"] = environment;
	return out;
}

bool HybridLiveGameInspector::set_live_attribute(Node *p_attr_set, const StringName &p_attr_name, float p_value) const {
	HybridAttributeSet *as = Object::cast_to<HybridAttributeSet>(p_attr_set);
	if (!as) {
		return false;
	}
	as->set_base_value(p_attr_name, p_value);
	return true;
}

bool HybridLiveGameInspector::grant_live_item(Node *p_inventory, const StringName &p_item_id, int p_count) const {
	HybridInventory *inv = Object::cast_to<HybridInventory>(p_inventory);
	if (!inv) {
		return false;
	}
	return inv->add_item(p_item_id, MAX(1, p_count));
}

bool HybridLiveGameInspector::set_live_time_of_day(Node *p_sky_weather, float p_hour_24) const {
	if (!p_sky_weather || !p_sky_weather->has_method("set_time_of_day")) {
		return false;
	}
	p_sky_weather->call("set_time_of_day", CLAMP(p_hour_24, 0.0f, 24.0f));
	return true;
}

bool HybridLiveGameInspector::set_live_weather(Node *p_sky_weather, int p_weather_preset) const {
	if (!p_sky_weather || !p_sky_weather->has_method("set_weather_preset")) {
		return false;
	}
	p_sky_weather->call("set_weather_preset", p_weather_preset);
	return true;
}

int HybridLiveGameInspector::advance_live_quest(Node *p_quest_manager, int p_obj_type, const StringName &p_target_id, int p_delta) const {
	HybridQuestManager *qm = Object::cast_to<HybridQuestManager>(p_quest_manager);
	if (!qm) {
		return 0;
	}
	return qm->report_progress(p_obj_type, p_target_id, p_delta);
}

void HybridLiveGameInspector::_bind_methods() {
	ClassDB::bind_method(D_METHOD("inspect_world", "root"), &HybridLiveGameInspector::inspect_world, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("set_live_attribute", "attr_set", "attr_name", "value"), &HybridLiveGameInspector::set_live_attribute);
	ClassDB::bind_method(D_METHOD("grant_live_item", "inventory", "item_id", "count"), &HybridLiveGameInspector::grant_live_item, DEFVAL(1));
	ClassDB::bind_method(D_METHOD("set_live_time_of_day", "sky_weather", "hour_24"), &HybridLiveGameInspector::set_live_time_of_day);
	ClassDB::bind_method(D_METHOD("set_live_weather", "sky_weather", "weather_preset"), &HybridLiveGameInspector::set_live_weather);
	ClassDB::bind_method(D_METHOD("advance_live_quest", "quest_manager", "obj_type", "target_id", "delta"), &HybridLiveGameInspector::advance_live_quest, DEFVAL(1));
}
