/**************************************************************************/
/*  hybrid_element_system.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_element_system.h"

#include "core/object/class_db.h"

HybridElementSystem::HybridElementSystem() {
	if (!singleton) {
		singleton = this;
	}
	_init_default_reactions();
}

HybridElementSystem::~HybridElementSystem() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridElementSystem::_init_default_reactions() {
	reaction_matrix.clear();
	// Core systemic elemental chemistry matrix (#39).
	register_reaction(ELEMENT_PYRO, ELEMENT_HYDRO, SNAME("Vaporize"), 2.0f, 1.5f, 0.0f, 0.0f, false, false);
	register_reaction(ELEMENT_CRYO, ELEMENT_HYDRO, SNAME("Freeze"), 1.15f, 3.0f, 0.0f, 4.5f, true, false);
	register_reaction(ELEMENT_PYRO, ELEMENT_ELECTRO, SNAME("Overload"), 1.85f, 5.0f, 16.0f, 0.0f, false, true);
	register_reaction(ELEMENT_ELECTRO, ELEMENT_HYDRO, SNAME("ElectroCharged"), 1.45f, 6.0f, 0.0f, 0.0f, true, false);
	register_reaction(ELEMENT_PYRO, ELEMENT_DENDRO, SNAME("Burn"), 1.35f, 4.0f, 0.0f, 0.0f, false, true);
	register_reaction(ELEMENT_PYRO, ELEMENT_CRYO, SNAME("Melt"), 2.0f, 1.2f, 0.0f, 0.0f, false, false);
	register_reaction(ELEMENT_CRYO, ELEMENT_ELECTRO, SNAME("Superconduct"), 1.30f, 4.5f, 4.0f, 0.0f, false, false);
	register_reaction(ELEMENT_HYDRO, ELEMENT_DENDRO, SNAME("Bloom"), 1.50f, 3.5f, 5.0f, 0.0f, false, false);
	register_reaction(ELEMENT_ANEMO, ELEMENT_PYRO, SNAME("SwirlPyro"), 1.40f, 5.5f, 6.0f, 0.0f, false, true);
	register_reaction(ELEMENT_ANEMO, ELEMENT_HYDRO, SNAME("SwirlHydro"), 1.40f, 5.5f, 6.0f, 0.0f, true, false);
	register_reaction(ELEMENT_ANEMO, ELEMENT_CRYO, SNAME("SwirlCryo"), 1.40f, 5.5f, 6.0f, 2.0f, true, false);
	register_reaction(ELEMENT_ANEMO, ELEMENT_ELECTRO, SNAME("SwirlElectro"), 1.40f, 5.5f, 6.0f, 0.0f, true, false);
	register_reaction(ELEMENT_GEO, ELEMENT_PYRO, SNAME("Crystallize"), 1.15f, 2.0f, 0.0f, 0.0f, false, false);
	register_reaction(ELEMENT_GEO, ELEMENT_HYDRO, SNAME("Crystallize"), 1.15f, 2.0f, 0.0f, 0.0f, false, false);
	register_reaction(ELEMENT_GEO, ELEMENT_CRYO, SNAME("Crystallize"), 1.15f, 2.0f, 0.0f, 0.0f, false, false);
	register_reaction(ELEMENT_GEO, ELEMENT_ELECTRO, SNAME("Crystallize"), 1.15f, 2.0f, 0.0f, 0.0f, false, false);
}

void HybridElementSystem::register_reaction(int p_elem_a, int p_elem_b, const StringName &p_name, float p_damage_mult, float p_aoe_radius, float p_impulse, float p_freeze_sec, bool p_water_prop, bool p_grass_prop) {
	ReactionDef def;
	def.name = p_name;
	def.damage_multiplier = MAX(0.1f, p_damage_mult);
	def.aoe_radius = MAX(0.0f, p_aoe_radius);
	def.impulse_strength = MAX(0.0f, p_impulse);
	def.freeze_duration = MAX(0.0f, p_freeze_sec);
	def.propagates_to_water = p_water_prop;
	def.propagates_to_grass = p_grass_prop;
	reaction_matrix[_pair_key(p_elem_a, p_elem_b)] = def;
}

Dictionary HybridElementSystem::evaluate_reaction(int p_existing_elem, int p_incoming_elem, float p_base_damage, const Vector3 &p_world_pos) {
	Dictionary out;
	out["triggered"] = false;
	out["reaction_name"] = StringName();
	out["final_damage"] = p_base_damage;
	out["aoe_radius"] = 0.0f;
	out["impulse_strength"] = 0.0f;
	out["freeze_duration"] = 0.0f;
	out["propagates_to_water"] = false;
	out["propagates_to_grass"] = false;

	if (p_existing_elem == ELEMENT_NONE || p_incoming_elem == ELEMENT_NONE || p_existing_elem == p_incoming_elem) {
		return out;
	}
	uint32_t key = _pair_key(p_existing_elem, p_incoming_elem);
	if (!reaction_matrix.has(key)) {
		return out;
	}
	const ReactionDef &def = reaction_matrix[key];
	out["triggered"] = true;
	out["reaction_name"] = def.name;
	out["final_damage"] = p_base_damage * def.damage_multiplier;
	out["aoe_radius"] = def.aoe_radius;
	out["impulse_strength"] = def.impulse_strength;
	out["freeze_duration"] = def.freeze_duration;
	out["propagates_to_water"] = def.propagates_to_water;
	out["propagates_to_grass"] = def.propagates_to_grass;
	out["world_position"] = p_world_pos;

	emit_signal(SNAME("reaction_triggered"), def.name, out);
	return out;
}

String HybridElementSystem::get_element_name(int p_elem) {
	switch (p_elem) {
		case ELEMENT_PYRO: return "Pyro";
		case ELEMENT_HYDRO: return "Hydro";
		case ELEMENT_CRYO: return "Cryo";
		case ELEMENT_ELECTRO: return "Electro";
		case ELEMENT_ANEMO: return "Anemo";
		case ELEMENT_DENDRO: return "Dendro";
		case ELEMENT_GEO: return "Geo";
		default: return "None";
	}
}

void HybridElementSystem::_bind_methods() {
	ClassDB::bind_method(D_METHOD("register_reaction", "elem_a", "elem_b", "name", "damage_mult", "aoe_radius", "impulse", "freeze_sec", "water_prop", "grass_prop"), &HybridElementSystem::register_reaction, DEFVAL(1.5f), DEFVAL(0.0f), DEFVAL(0.0f), DEFVAL(0.0f), DEFVAL(false), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("evaluate_reaction", "existing_elem", "incoming_elem", "base_damage", "world_pos"), &HybridElementSystem::evaluate_reaction, DEFVAL(10.0f), DEFVAL(Vector3()));
	ClassDB::bind_static_method("HybridElementSystem", D_METHOD("get_element_name", "element"), &HybridElementSystem::get_element_name);

	BIND_ENUM_CONSTANT(ELEMENT_NONE);
	BIND_ENUM_CONSTANT(ELEMENT_PYRO);
	BIND_ENUM_CONSTANT(ELEMENT_HYDRO);
	BIND_ENUM_CONSTANT(ELEMENT_CRYO);
	BIND_ENUM_CONSTANT(ELEMENT_ELECTRO);
	BIND_ENUM_CONSTANT(ELEMENT_ANEMO);
	BIND_ENUM_CONSTANT(ELEMENT_DENDRO);
	BIND_ENUM_CONSTANT(ELEMENT_GEO);

	ADD_SIGNAL(MethodInfo("reaction_triggered", PropertyInfo(Variant::STRING_NAME, "reaction_name"), PropertyInfo(Variant::DICTIONARY, "details")));
}

#ifndef _3D_DISABLED
// ======================== HybridElementalBody ========================

void HybridElementalBody::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			float dt = float(get_process_delta_time());
			if (aura_remaining > 0.0f) {
				aura_remaining = MAX(0.0f, aura_remaining - dt);
				if (aura_remaining <= 0.0f) {
					active_element = HybridElementSystem::ELEMENT_NONE;
				}
			}
			if (frozen_remaining > 0.0f) {
				frozen_remaining = MAX(0.0f, frozen_remaining - dt);
			}
			if (burning_remaining > 0.0f) {
				burning_remaining = MAX(0.0f, burning_remaining - dt);
			}
		} break;
	}
}

Dictionary HybridElementalBody::apply_element(int p_element, float p_base_damage, float p_aura_duration) {
	Dictionary result;
	result["triggered"] = false;
	result["final_damage"] = p_base_damage;
	if (p_element == HybridElementSystem::ELEMENT_NONE) {
		return result;
	}
	HybridElementSystem *sys = HybridElementSystem::get_singleton();
	Vector3 wp = is_inside_tree() ? get_global_position() : get_position();

	if (active_element != HybridElementSystem::ELEMENT_NONE && active_element != p_element && sys) {
		result = sys->evaluate_reaction(active_element, p_element, p_base_damage, wp);
		if (bool(result.get("triggered", false))) {
			float fr = float(result.get("freeze_duration", 0.0f));
			if (fr > 0.0f) {
				frozen_remaining = MAX(frozen_remaining, fr);
			}
			if (bool(result.get("propagates_to_grass", false)) && flammable) {
				burning_remaining = MAX(burning_remaining, 5.0f);
			}
			active_element = HybridElementSystem::ELEMENT_NONE;
			aura_remaining = 0.0f;
			emit_signal(SNAME("elemental_reaction"), result["reaction_name"], result);
			return result;
		}
	}

	active_element = p_element;
	aura_remaining = MAX(0.5f, p_aura_duration);
	if (p_element == HybridElementSystem::ELEMENT_PYRO && flammable) {
		burning_remaining = MAX(burning_remaining, 5.0f);
	}
	return result;
}

void HybridElementalBody::clear_aura() {
	active_element = HybridElementSystem::ELEMENT_NONE;
	aura_remaining = 0.0f;
	frozen_remaining = 0.0f;
	burning_remaining = 0.0f;
}

void HybridElementalBody::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_conductive", "conductive"), &HybridElementalBody::set_conductive);
	ClassDB::bind_method(D_METHOD("is_conductive"), &HybridElementalBody::is_conductive);
	ClassDB::bind_method(D_METHOD("set_flammable", "flammable"), &HybridElementalBody::set_flammable);
	ClassDB::bind_method(D_METHOD("is_flammable"), &HybridElementalBody::is_flammable);
	ClassDB::bind_method(D_METHOD("get_active_element"), &HybridElementalBody::get_active_element);
	ClassDB::bind_method(D_METHOD("is_frozen"), &HybridElementalBody::is_frozen);
	ClassDB::bind_method(D_METHOD("is_burning"), &HybridElementalBody::is_burning);
	ClassDB::bind_method(D_METHOD("apply_element", "element", "base_damage", "aura_duration"), &HybridElementalBody::apply_element, DEFVAL(10.0f), DEFVAL(8.0f));
	ClassDB::bind_method(D_METHOD("clear_aura"), &HybridElementalBody::clear_aura);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "conductive"), "set_conductive", "is_conductive");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "flammable"), "set_flammable", "is_flammable");

	ADD_SIGNAL(MethodInfo("elemental_reaction", PropertyInfo(Variant::STRING_NAME, "reaction_name"), PropertyInfo(Variant::DICTIONARY, "details")));
}
#endif // _3D_DISABLED
