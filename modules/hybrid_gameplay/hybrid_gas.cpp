/**************************************************************************/
/*  hybrid_gas.cpp                                                        */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_gas.h"

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

void HybridAttributeSet::define_attribute(const StringName &p_name, float p_base_value, float p_min_val, float p_max_val) {
	ERR_FAIL_COND(p_name == StringName());
	AttrDef d;
	d.min_value = p_min_val;
	d.max_value = MAX(p_min_val, p_max_val);
	d.base_value = CLAMP(p_base_value, d.min_value, d.max_value);
	attributes[p_name] = d;
}

void HybridAttributeSet::set_base_value(const StringName &p_name, float p_val) {
	if (!attributes.has(p_name)) {
		define_attribute(p_name, p_val);
		return;
	}
	AttrDef &d = attributes[p_name];
	float prev = get_value(p_name);
	d.base_value = CLAMP(p_val, d.min_value, d.max_value);
	float next = get_value(p_name);
	if (Math::abs(next - prev) > 1e-4f) {
		emit_signal(SNAME("attribute_changed"), p_name, prev, next);
	}
}

float HybridAttributeSet::get_base_value(const StringName &p_name) const {
	return attributes.has(p_name) ? attributes[p_name].base_value : 0.0f;
}

float HybridAttributeSet::get_value(const StringName &p_name) const {
	if (!attributes.has(p_name)) {
		return 0.0f;
	}
	const AttrDef &d = attributes[p_name];
	float add_sum = 0.0f;
	float mult_prod = 1.0f;
	for (uint32_t i = 0; i < modifiers.size(); i++) {
		if (modifiers[i].attribute == p_name) {
			add_sum += modifiers[i].add_value;
			mult_prod *= modifiers[i].mult_value;
		}
	}
	return CLAMP((d.base_value + add_sum) * mult_prod, d.min_value, d.max_value);
}

bool HybridAttributeSet::modify_base_value(const StringName &p_name, float p_delta) {
	if (!attributes.has(p_name)) {
		return false;
	}
	set_base_value(p_name, attributes[p_name].base_value + p_delta);
	return true;
}

void HybridAttributeSet::add_modifier(const StringName &p_mod_id, const StringName &p_attribute, float p_add, float p_mult, float p_duration_sec) {
	float prev = get_value(p_attribute);
	// Replace existing modifier with the same id to keep refresh semantics clean.
	for (uint32_t i = 0; i < modifiers.size(); i++) {
		if (modifiers[i].id == p_mod_id) {
			modifiers[i].attribute = p_attribute;
			modifiers[i].add_value = p_add;
			modifiers[i].mult_value = p_mult;
			modifiers[i].remaining_sec = p_duration_sec;
			emit_signal(SNAME("attribute_changed"), p_attribute, prev, get_value(p_attribute));
			return;
		}
	}
	Modifier m;
	m.id = p_mod_id;
	m.attribute = p_attribute;
	m.add_value = p_add;
	m.mult_value = p_mult;
	m.remaining_sec = p_duration_sec;
	modifiers.push_back(m);
	emit_signal(SNAME("attribute_changed"), p_attribute, prev, get_value(p_attribute));
}

bool HybridAttributeSet::remove_modifier(const StringName &p_mod_id) {
	for (uint32_t i = 0; i < modifiers.size(); i++) {
		if (modifiers[i].id == p_mod_id) {
			StringName attr = modifiers[i].attribute;
			float prev = get_value(attr);
			modifiers.remove_at(i);
			emit_signal(SNAME("attribute_changed"), attr, prev, get_value(attr));
			return true;
		}
	}
	return false;
}

void HybridAttributeSet::step_modifiers(float p_delta) {
	float dt = MAX(0.0f, p_delta);
	for (int i = int(modifiers.size()) - 1; i >= 0; i--) {
		if (modifiers[uint32_t(i)].remaining_sec > 0.0f) {
			modifiers[uint32_t(i)].remaining_sec -= dt;
			if (modifiers[uint32_t(i)].remaining_sec <= 0.0f) {
				StringName attr = modifiers[uint32_t(i)].attribute;
				float prev = get_value(attr);
				modifiers.remove_at(uint32_t(i));
				emit_signal(SNAME("attribute_changed"), attr, prev, get_value(attr));
			}
		}
	}
}

void HybridAttributeSet::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && !Engine::get_singleton()->is_editor_hint()) {
		set_process(true);
	} else if (p_what == NOTIFICATION_PROCESS && !Engine::get_singleton()->is_editor_hint()) {
		if (!modifiers.is_empty()) {
			step_modifiers(float(get_process_delta_time()));
		}
	}
}

void HybridAttributeSet::set_serialized_attributes(const Dictionary &p_data) {
	attributes.clear();
	Array ks = p_data.keys();
	for (int i = 0; i < ks.size(); i++) {
		StringName k = StringName(String(ks[i]));
		Variant v = p_data[ks[i]];
		if (v.get_type() == Variant::DICTIONARY) {
			Dictionary ad = v;
			define_attribute(k, float(ad.get("base", 0.0f)), float(ad.get("min", 0.0f)), float(ad.get("max", 100000.0f)));
		} else {
			define_attribute(k, float(v));
		}
	}
}

Dictionary HybridAttributeSet::get_serialized_attributes() const {
	Dictionary out;
	for (const KeyValue<StringName, AttrDef> &kv : attributes) {
		Dictionary ad;
		ad["base"] = kv.value.base_value;
		ad["min"] = kv.value.min_value;
		ad["max"] = kv.value.max_value;
		out[kv.key] = ad;
	}
	return out;
}

void HybridAttributeSet::_bind_methods() {
	ClassDB::bind_method(D_METHOD("define_attribute", "name", "base_value", "min_val", "max_val"), &HybridAttributeSet::define_attribute, DEFVAL(0.0f), DEFVAL(100000.0f));
	ClassDB::bind_method(D_METHOD("set_base_value", "name", "value"), &HybridAttributeSet::set_base_value);
	ClassDB::bind_method(D_METHOD("get_base_value", "name"), &HybridAttributeSet::get_base_value);
	ClassDB::bind_method(D_METHOD("get_value", "name"), &HybridAttributeSet::get_value);
	ClassDB::bind_method(D_METHOD("modify_base_value", "name", "delta"), &HybridAttributeSet::modify_base_value);
	ClassDB::bind_method(D_METHOD("add_modifier", "mod_id", "attribute", "add_val", "mult_val", "duration_sec"), &HybridAttributeSet::add_modifier, DEFVAL(0.0f), DEFVAL(1.0f), DEFVAL(-1.0f));
	ClassDB::bind_method(D_METHOD("remove_modifier", "mod_id"), &HybridAttributeSet::remove_modifier);
	ClassDB::bind_method(D_METHOD("get_modifier_count"), &HybridAttributeSet::get_modifier_count);
	ClassDB::bind_method(D_METHOD("step_modifiers", "delta"), &HybridAttributeSet::step_modifiers);
	ClassDB::bind_method(D_METHOD("set_serialized_attributes", "data"), &HybridAttributeSet::set_serialized_attributes);
	ClassDB::bind_method(D_METHOD("get_serialized_attributes"), &HybridAttributeSet::get_serialized_attributes);
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "serialized_attributes"), "set_serialized_attributes", "get_serialized_attributes");

	ADD_SIGNAL(MethodInfo("attribute_changed", PropertyInfo(Variant::STRING_NAME, "attribute"), PropertyInfo(Variant::FLOAT, "old_value"), PropertyInfo(Variant::FLOAT, "new_value")));
}

// ======================== HybridAbilitySystem ========================

HybridAttributeSet *HybridAbilitySystem::_resolve_attributes() const {
	if (!is_inside_tree()) {
		return nullptr;
	}
	if (!attribute_set_path.is_empty()) {
		return Object::cast_to<HybridAttributeSet>(get_node_or_null(attribute_set_path));
	}
	if (get_parent()) {
		for (int i = 0; i < get_parent()->get_child_count(); i++) {
			if (HybridAttributeSet *as = Object::cast_to<HybridAttributeSet>(get_parent()->get_child(i))) {
				return as;
			}
		}
	}
	return nullptr;
}

void HybridAbilitySystem::add_tag(const StringName &p_tag) {
	if (p_tag != StringName() && !gameplay_tags.has(p_tag)) {
		gameplay_tags.insert(p_tag);
		emit_signal(SNAME("tag_added"), p_tag);
	}
}

void HybridAbilitySystem::remove_tag(const StringName &p_tag) {
	if (gameplay_tags.erase(p_tag)) {
		emit_signal(SNAME("tag_removed"), p_tag);
	}
}

void HybridAbilitySystem::register_ability(const StringName &p_id, const StringName &p_cost_attr, float p_cost_amount, float p_cooldown_sec, const PackedStringArray &p_req_tags, const PackedStringArray &p_blocked_tags) {
	ERR_FAIL_COND(p_id == StringName());
	AbilityDef ab;
	ab.id = p_id;
	ab.cost_attribute = p_cost_attr;
	ab.cost_amount = MAX(0.0f, p_cost_amount);
	ab.cooldown_sec = MAX(0.0f, p_cooldown_sec);
	ab.required_tags = p_req_tags;
	ab.blocked_tags = p_blocked_tags;
	abilities[p_id] = ab;
}

bool HybridAbilitySystem::can_activate_ability(const StringName &p_id) const {
	if (!abilities.has(p_id)) {
		return false;
	}
	if (active_cooldowns.has(p_id) && active_cooldowns[p_id] > 0.0f) {
		return false;
	}
	const AbilityDef &ab = abilities[p_id];
	for (int i = 0; i < ab.required_tags.size(); i++) {
		if (!gameplay_tags.has(StringName(ab.required_tags[i]))) {
			return false;
		}
	}
	for (int i = 0; i < ab.blocked_tags.size(); i++) {
		if (gameplay_tags.has(StringName(ab.blocked_tags[i]))) {
			return false;
		}
	}
	if (ab.cost_attribute != StringName() && ab.cost_amount > 0.0f) {
		HybridAttributeSet *as = _resolve_attributes();
		if (!as || as->get_value(ab.cost_attribute) < ab.cost_amount) {
			return false;
		}
	}
	return true;
}

bool HybridAbilitySystem::try_activate_ability(const StringName &p_id) {
	if (!can_activate_ability(p_id)) {
		return false;
	}
	const AbilityDef &ab = abilities[p_id];
	if (ab.cost_attribute != StringName() && ab.cost_amount > 0.0f) {
		if (HybridAttributeSet *as = _resolve_attributes()) {
			as->modify_base_value(ab.cost_attribute, -ab.cost_amount);
		}
	}
	if (ab.cooldown_sec > 0.0f) {
		active_cooldowns[p_id] = ab.cooldown_sec;
	}
	emit_signal(SNAME("ability_activated"), p_id);
	return true;
}

float HybridAbilitySystem::get_cooldown_remaining(const StringName &p_id) const {
	return active_cooldowns.has(p_id) ? active_cooldowns[p_id] : 0.0f;
}

void HybridAbilitySystem::step_cooldowns(float p_delta) {
	float dt = MAX(0.0f, p_delta);
	Vector<StringName> done;
	for (KeyValue<StringName, float> &E : active_cooldowns) {
		E.value -= dt;
		if (E.value <= 0.0f) {
			done.push_back(E.key);
		}
	}
	for (int i = 0; i < done.size(); i++) {
		active_cooldowns.erase(done[i]);
	}
}

void HybridAbilitySystem::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && !Engine::get_singleton()->is_editor_hint()) {
		set_process(true);
	} else if (p_what == NOTIFICATION_PROCESS && !Engine::get_singleton()->is_editor_hint()) {
		if (!active_cooldowns.is_empty()) {
			step_cooldowns(float(get_process_delta_time()));
		}
	}
}

void HybridAbilitySystem::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_attribute_set_path", "path"), &HybridAbilitySystem::set_attribute_set_path);
	ClassDB::bind_method(D_METHOD("get_attribute_set_path"), &HybridAbilitySystem::get_attribute_set_path);
	ClassDB::bind_method(D_METHOD("add_tag", "tag"), &HybridAbilitySystem::add_tag);
	ClassDB::bind_method(D_METHOD("remove_tag", "tag"), &HybridAbilitySystem::remove_tag);
	ClassDB::bind_method(D_METHOD("has_tag", "tag"), &HybridAbilitySystem::has_tag);
	ClassDB::bind_method(D_METHOD("register_ability", "id", "cost_attr", "cost_amount", "cooldown_sec", "req_tags", "blocked_tags"), &HybridAbilitySystem::register_ability, DEFVAL(StringName()), DEFVAL(0.0f), DEFVAL(0.0f), DEFVAL(PackedStringArray()), DEFVAL(PackedStringArray()));
	ClassDB::bind_method(D_METHOD("can_activate_ability", "id"), &HybridAbilitySystem::can_activate_ability);
	ClassDB::bind_method(D_METHOD("try_activate_ability", "id"), &HybridAbilitySystem::try_activate_ability);
	ClassDB::bind_method(D_METHOD("get_cooldown_remaining", "id"), &HybridAbilitySystem::get_cooldown_remaining);
	ClassDB::bind_method(D_METHOD("step_cooldowns", "delta"), &HybridAbilitySystem::step_cooldowns);

	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "attribute_set_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HybridAttributeSet"), "set_attribute_set_path", "get_attribute_set_path");

	ADD_SIGNAL(MethodInfo("ability_activated", PropertyInfo(Variant::STRING_NAME, "ability_id")));
	ADD_SIGNAL(MethodInfo("tag_added", PropertyInfo(Variant::STRING_NAME, "tag")));
	ADD_SIGNAL(MethodInfo("tag_removed", PropertyInfo(Variant::STRING_NAME, "tag")));
}
