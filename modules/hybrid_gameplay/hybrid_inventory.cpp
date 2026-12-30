/**************************************************************************/
/*  hybrid_inventory.cpp                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_inventory.h"

#include "core/object/class_db.h"

float HybridInventory::get_current_weight() const {
	float total = 0.0f;
	for (uint32_t i = 0; i < stacks.size(); i++) {
		total += float(stacks[i].count) * stacks[i].unit_weight;
	}
	return total;
}

bool HybridInventory::add_item(const StringName &p_item_id, int p_count, const StringName &p_category, float p_unit_weight, int p_max_stack, const Dictionary &p_meta) {
	if (p_item_id == StringName() || p_count <= 0) {
		return false;
	}
	float add_w = float(p_count) * MAX(0.0f, p_unit_weight);
	if (max_weight > 0.0f && get_current_weight() + add_w > max_weight + 0.001f) {
		return false;
	}

	int rem = p_count;
	int stack_cap = MAX(1, p_max_stack);

	// 1. Fill existing stacks first.
	for (uint32_t i = 0; i < stacks.size() && rem > 0; i++) {
		if (stacks[i].item_id == p_item_id && stacks[i].count < stacks[i].max_stack) {
			int add = MIN(rem, stacks[i].max_stack - stacks[i].count);
			stacks[i].count += add;
			rem -= add;
		}
	}

	// 2. Allocate new slots if needed.
	while (rem > 0) {
		if (int(stacks.size()) >= max_slots) {
			return false;
		}
		ItemStack st;
		st.item_id = p_item_id;
		st.max_stack = stack_cap;
		st.count = MIN(rem, stack_cap);
		st.unit_weight = MAX(0.0f, p_unit_weight);
		st.category = p_category;
		st.metadata = p_meta.duplicate(true);
		stacks.push_back(st);
		rem -= st.count;
	}

	emit_signal(SNAME("inventory_changed"), p_item_id, get_item_count(p_item_id));
	return true;
}

bool HybridInventory::remove_item(const StringName &p_item_id, int p_count) {
	if (p_count <= 0 || get_item_count(p_item_id) < p_count) {
		return false;
	}
	int rem = p_count;
	for (int i = int(stacks.size()) - 1; i >= 0 && rem > 0; i--) {
		if (stacks[uint32_t(i)].item_id == p_item_id) {
			int take = MIN(rem, stacks[uint32_t(i)].count);
			stacks[uint32_t(i)].count -= take;
			rem -= take;
			if (stacks[uint32_t(i)].count <= 0) {
				stacks.remove_at(uint32_t(i));
			}
		}
	}
	emit_signal(SNAME("inventory_changed"), p_item_id, get_item_count(p_item_id));
	return true;
}

int HybridInventory::get_item_count(const StringName &p_item_id) const {
	int total = 0;
	for (uint32_t i = 0; i < stacks.size(); i++) {
		if (stacks[i].item_id == p_item_id) {
			total += stacks[i].count;
		}
	}
	return total;
}

Array HybridInventory::get_items_by_category(const StringName &p_category) const {
	Array out;
	for (uint32_t i = 0; i < stacks.size(); i++) {
		if (p_category == StringName() || stacks[i].category == p_category) {
			Dictionary d;
			d["item_id"] = stacks[i].item_id;
			d["count"] = stacks[i].count;
			d["category"] = stacks[i].category;
			d["weight"] = float(stacks[i].count) * stacks[i].unit_weight;
			out.push_back(d);
		}
	}
	return out;
}

bool HybridInventory::equip_item(const StringName &p_equip_slot, const StringName &p_item_id, const StringName &p_socket_name) {
	if (p_equip_slot == StringName() || get_item_count(p_item_id) < 1) {
		return false;
	}
	EquipmentBinding eb;
	eb.item_id = p_item_id;
	eb.socket_name = p_socket_name;
	equipped[p_equip_slot] = eb;
	emit_signal(SNAME("equipment_changed"), p_equip_slot, p_item_id, p_socket_name);
	return true;
}

void HybridInventory::unequip_slot(const StringName &p_equip_slot) {
	if (equipped.erase(p_equip_slot)) {
		emit_signal(SNAME("equipment_changed"), p_equip_slot, StringName(), StringName());
	}
}

Dictionary HybridInventory::get_equipped_slot(const StringName &p_equip_slot) const {
	Dictionary out;
	if (equipped.has(p_equip_slot)) {
		out["item_id"] = equipped[p_equip_slot].item_id;
		out["socket_name"] = equipped[p_equip_slot].socket_name;
	}
	return out;
}

void HybridInventory::register_recipe(const StringName &p_recipe_id, const Dictionary &p_ingredients, const StringName &p_output_item, int p_output_count, const StringName &p_output_category) {
	ERR_FAIL_COND(p_recipe_id == StringName());
	CraftingRecipe r;
	r.id = p_recipe_id;
	r.ingredients = p_ingredients.duplicate(true);
	r.output_item_id = p_output_item;
	r.output_count = MAX(1, p_output_count);
	r.output_category = p_output_category;
	recipes[p_recipe_id] = r;
}

bool HybridInventory::can_craft(const StringName &p_recipe_id) const {
	if (!recipes.has(p_recipe_id)) {
		return false;
	}
	const CraftingRecipe &r = recipes[p_recipe_id];
	Array keys = r.ingredients.keys();
	for (int i = 0; i < keys.size(); i++) {
		StringName ing_id(keys[i]);
		int need = int(r.ingredients[keys[i]]);
		if (get_item_count(ing_id) < need) {
			return false;
		}
	}
	return true;
}

bool HybridInventory::craft_recipe(const StringName &p_recipe_id) {
	if (!can_craft(p_recipe_id)) {
		return false;
	}
	const CraftingRecipe &r = recipes[p_recipe_id];
	Array keys = r.ingredients.keys();
	for (int i = 0; i < keys.size(); i++) {
		remove_item(StringName(keys[i]), int(r.ingredients[keys[i]]));
	}
	return add_item(r.output_item_id, r.output_count, r.output_category);
}

void HybridInventory::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_max_slots", "slots"), &HybridInventory::set_max_slots);
	ClassDB::bind_method(D_METHOD("get_max_slots"), &HybridInventory::get_max_slots);
	ClassDB::bind_method(D_METHOD("set_max_weight", "weight"), &HybridInventory::set_max_weight);
	ClassDB::bind_method(D_METHOD("get_max_weight"), &HybridInventory::get_max_weight);
	ClassDB::bind_method(D_METHOD("get_current_weight"), &HybridInventory::get_current_weight);
	ClassDB::bind_method(D_METHOD("get_used_slot_count"), &HybridInventory::get_used_slot_count);
	ClassDB::bind_method(D_METHOD("add_item", "item_id", "count", "category", "unit_weight", "max_stack", "meta"), &HybridInventory::add_item, DEFVAL(1), DEFVAL(SNAME("General")), DEFVAL(0.5f), DEFVAL(99), DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("remove_item", "item_id", "count"), &HybridInventory::remove_item, DEFVAL(1));
	ClassDB::bind_method(D_METHOD("get_item_count", "item_id"), &HybridInventory::get_item_count);
	ClassDB::bind_method(D_METHOD("get_items_by_category", "category"), &HybridInventory::get_items_by_category, DEFVAL(StringName()));
	ClassDB::bind_method(D_METHOD("equip_item", "equip_slot", "item_id", "socket_name"), &HybridInventory::equip_item, DEFVAL(StringName()));
	ClassDB::bind_method(D_METHOD("unequip_slot", "equip_slot"), &HybridInventory::unequip_slot);
	ClassDB::bind_method(D_METHOD("get_equipped_slot", "equip_slot"), &HybridInventory::get_equipped_slot);
	ClassDB::bind_method(D_METHOD("register_recipe", "recipe_id", "ingredients", "output_item", "output_count", "output_category"), &HybridInventory::register_recipe, DEFVAL(1), DEFVAL(SNAME("Crafted")));
	ClassDB::bind_method(D_METHOD("can_craft", "recipe_id"), &HybridInventory::can_craft);
	ClassDB::bind_method(D_METHOD("craft_recipe", "recipe_id"), &HybridInventory::craft_recipe);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_slots", PROPERTY_HINT_RANGE, "1,500,1"), "set_max_slots", "get_max_slots");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_weight", PROPERTY_HINT_RANGE, "0.0,10000.0,1.0"), "set_max_weight", "get_max_weight");

	ADD_SIGNAL(MethodInfo("inventory_changed", PropertyInfo(Variant::STRING_NAME, "item_id"), PropertyInfo(Variant::INT, "new_count")));
	ADD_SIGNAL(MethodInfo("equipment_changed", PropertyInfo(Variant::STRING_NAME, "equip_slot"), PropertyInfo(Variant::STRING_NAME, "item_id"), PropertyInfo(Variant::STRING_NAME, "socket_name")));
}
