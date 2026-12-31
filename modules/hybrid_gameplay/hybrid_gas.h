/**************************************************************************/
/*  hybrid_gas.h                                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"
#include "core/templates/local_vector.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

// #62: Gameplay Attribute Set with base values, stackable/timed modifiers (buffs/debuffs) & clamping.
class HybridAttributeSet : public Node {
	GDCLASS(HybridAttributeSet, Node);

private:
	struct Modifier {
		StringName id;
		StringName attribute;
		float add_value = 0.0f;
		float mult_value = 1.0f;
		float remaining_sec = -1.0f; // < 0 means permanent until removed
	};

	struct AttrDef {
		float base_value = 0.0f;
		float min_value = -1e9f;
		float max_value = 1e9f;
	};

	HashMap<StringName, AttrDef> attributes;
	LocalVector<Modifier> modifiers;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void define_attribute(const StringName &p_name, float p_base_value, float p_min_val = 0.0f, float p_max_val = 100000.0f);
	void set_base_value(const StringName &p_name, float p_val);
	float get_base_value(const StringName &p_name) const;
	float get_value(const StringName &p_name) const;
	bool modify_base_value(const StringName &p_name, float p_delta);

	void add_modifier(const StringName &p_mod_id, const StringName &p_attribute, float p_add = 0.0f, float p_mult = 1.0f, float p_duration_sec = -1.0f);
	bool remove_modifier(const StringName &p_mod_id);
	int get_modifier_count() const { return int(modifiers.size()); }
	void step_modifiers(float p_delta);

	void set_serialized_attributes(const Dictionary &p_data);
	Dictionary get_serialized_attributes() const;

	HybridAttributeSet() = default;
};

// #62: Gameplay Ability System with gameplay tags, resource costs & cooldowns.
class HybridAbilitySystem : public Node {
	GDCLASS(HybridAbilitySystem, Node);

private:
	struct AbilityDef {
		StringName id;
		StringName cost_attribute;
		float cost_amount = 0.0f;
		float cooldown_sec = 0.0f;
		PackedStringArray required_tags;
		PackedStringArray blocked_tags;
		PackedStringArray granted_tags;
	};

	NodePath attribute_set_path;
	HashMap<StringName, AbilityDef> abilities;
	HashMap<StringName, float> active_cooldowns;
	HashSet<StringName> gameplay_tags;

	HybridAttributeSet *_resolve_attributes() const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_attribute_set_path(const NodePath &p_path) { attribute_set_path = p_path; }
	NodePath get_attribute_set_path() const { return attribute_set_path; }

	void add_tag(const StringName &p_tag);
	void remove_tag(const StringName &p_tag);
	bool has_tag(const StringName &p_tag) const { return gameplay_tags.has(p_tag); }

	void register_ability(const StringName &p_id, const StringName &p_cost_attr = StringName(), float p_cost_amount = 0.0f, float p_cooldown_sec = 0.0f, const PackedStringArray &p_req_tags = PackedStringArray(), const PackedStringArray &p_blocked_tags = PackedStringArray());
	bool can_activate_ability(const StringName &p_id) const;
	bool try_activate_ability(const StringName &p_id);
	float get_cooldown_remaining(const StringName &p_id) const;
	void step_cooldowns(float p_delta);

	HybridAbilitySystem() = default;
};
