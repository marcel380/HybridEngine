/**************************************************************************/
/*  hybrid_rpg_tools.h                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "hybrid_data_table.h"

#include "core/object/ref_counted.h"
#include "core/io/resource.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

// P036: Weighted Loot Table Resource with deterministic 10,000-roll statistical simulator.
class HybridLootTable : public Resource {
	GDCLASS(HybridLootTable, Resource);

private:
	struct LootEntry {
		StringName item_id;
		float weight = 1.0f;
		int min_qty = 1;
		int max_qty = 1;
	};

	LocalVector<LootEntry> entries;

protected:
	static void _bind_methods();

public:
	void clear_entries();
	void add_entry(const StringName &p_item_id, float p_weight = 1.0f, int p_min_qty = 1, int p_max_qty = 1);
	bool remove_entry(int p_index);
	int get_entry_count() const { return int(entries.size()); }
	float get_total_weight() const;
	Array get_entries() const;

	Dictionary roll_once(uint64_t p_seed_override = 0) const;
	Dictionary simulate_rolls(int p_roll_count = 10000, uint64_t p_seed = 1337) const;

	HybridLootTable() = default;
};

// P039: Shop & Crafting Inventory linking HybridDataTable items, daily stock, buy/sell & recipes.
class HybridShopInventory : public Node {
	GDCLASS(HybridShopInventory, Node);

private:
	struct ShopItem {
		StringName item_id;
		int buy_price = 10;
		int sell_price = 5;
		int daily_stock = 10;
		int current_stock = 10;
		StringName category = SNAME("General");
	};

	struct ShopRecipe {
		StringName id;
		Dictionary ingredients;
		StringName output_item;
		int output_count = 1;
		int craft_fee = 0;
	};

	HashMap<StringName, ShopItem> catalog;
	HashMap<StringName, ShopRecipe> recipes;

protected:
	static void _bind_methods();

public:
	void clear();
	void add_shop_item(const StringName &p_item_id, int p_buy_price = 10, int p_sell_price = 5, int p_daily_stock = 10, const StringName &p_category = SNAME("General"));
	int import_from_data_table(const Ref<HybridDataTable> &p_table);
	void reset_daily_stock();
	int get_stock(const StringName &p_item_id) const;
	Array get_shop_catalog() const;

	Dictionary buy_item(const StringName &p_item_id, int p_quantity, int p_buyer_gold, Node *p_inventory = nullptr);
	Dictionary sell_item(const StringName &p_item_id, int p_quantity, Node *p_inventory = nullptr);

	void register_craft_recipe(const StringName &p_recipe_id, const Dictionary &p_ingredients, const StringName &p_output_item, int p_output_count = 1, int p_craft_fee = 0);
	bool can_craft(const StringName &p_recipe_id, int p_buyer_gold = 0, Node *p_inventory = nullptr) const;
	Dictionary craft_item(const StringName &p_recipe_id, int p_buyer_gold = 0, Node *p_inventory = nullptr);
	int get_recipe_count() const { return recipes.size(); }

	HybridShopInventory() = default;
};

// P037: 4-field 1-click Complete Enemy Scene Wizard (.tscn generator).
class HybridEnemyWizard : public RefCounted {
	GDCLASS(HybridEnemyWizard, RefCounted);

protected:
	static void _bind_methods();

public:
	Dictionary create_enemy_scene(const String &p_enemy_name, float p_max_hp = 120.0f, float p_attack_damage = 18.0f, const Ref<HybridLootTable> &p_loot_table = Ref<HybridLootTable>(), const String &p_save_path = String()) const;

	HybridEnemyWizard() = default;
};

// P040: Live Playtest Game State Inspector for Inventory, Quests, Attributes, Time & Weather.
class HybridLiveGameInspector : public Node {
	GDCLASS(HybridLiveGameInspector, Node);

private:
	void _collect_recursive(Node *p_node, Array &r_inventories, Array &r_quests, Array &r_attributes, Array &r_environment, int &r_visited) const;

protected:
	static void _bind_methods();

public:
	Dictionary inspect_world(Node *p_root = nullptr) const;
	bool set_live_attribute(Node *p_attr_set, const StringName &p_attr_name, float p_value) const;
	bool grant_live_item(Node *p_inventory, const StringName &p_item_id, int p_count = 1) const;
	bool set_live_time_of_day(Node *p_sky_weather, float p_hour_24) const;
	bool set_live_weather(Node *p_sky_weather, int p_weather_preset) const;
	int advance_live_quest(Node *p_quest_manager, int p_obj_type, const StringName &p_target_id, int p_delta = 1) const;

	HybridLiveGameInspector() = default;
};
