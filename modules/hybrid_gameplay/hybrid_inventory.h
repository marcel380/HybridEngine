/**************************************************************************/
/*  hybrid_inventory.h                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

// #63: Modular Inventory (slots + weight), Auto-Stacking, Category Filters, Equipment Sockets & Crafting Recipes.
class HybridInventory : public Node {
	GDCLASS(HybridInventory, Node);

private:
	struct ItemStack {
		StringName item_id;
		int count = 0;
		int max_stack = 99;
		float unit_weight = 0.5f;
		StringName category = SNAME("General");
		Dictionary metadata;
	};

	struct EquipmentBinding {
		StringName item_id;
		StringName socket_name;
	};

	struct CraftingRecipe {
		StringName id;
		Dictionary ingredients; // item_id -> count
		StringName output_item_id;
		int output_count = 1;
		StringName output_category = SNAME("Crafted");
	};

	int max_slots = 40;
	float max_weight = 150.0f;
	LocalVector<ItemStack> stacks;
	HashMap<StringName, EquipmentBinding> equipped;
	HashMap<StringName, CraftingRecipe> recipes;

protected:
	static void _bind_methods();

public:
	void set_max_slots(int p_slots) { max_slots = MAX(1, p_slots); }
	int get_max_slots() const { return max_slots; }

	void set_max_weight(float p_weight) { max_weight = MAX(0.0f, p_weight); }
	float get_max_weight() const { return max_weight; }
	float get_current_weight() const;
	int get_used_slot_count() const { return int(stacks.size()); }

	bool add_item(const StringName &p_item_id, int p_count = 1, const StringName &p_category = SNAME("General"), float p_unit_weight = 0.5f, int p_max_stack = 99, const Dictionary &p_meta = Dictionary());
	bool remove_item(const StringName &p_item_id, int p_count = 1);
	int get_item_count(const StringName &p_item_id) const;
	Array get_items_by_category(const StringName &p_category) const;

	bool equip_item(const StringName &p_equip_slot, const StringName &p_item_id, const StringName &p_socket_name = StringName());
	void unequip_slot(const StringName &p_equip_slot);
	Dictionary get_equipped_slot(const StringName &p_equip_slot) const;

	void register_recipe(const StringName &p_recipe_id, const Dictionary &p_ingredients, const StringName &p_output_item, int p_output_count = 1, const StringName &p_output_category = SNAME("Crafted"));
	bool can_craft(const StringName &p_recipe_id) const;
	bool craft_recipe(const StringName &p_recipe_id);

	HybridInventory() = default;
};
