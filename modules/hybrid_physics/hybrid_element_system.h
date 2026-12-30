/**************************************************************************/
/*  hybrid_element_system.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/object.h"
#include "core/templates/hash_map.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"
#endif

class HybridElementSystem : public Object {
	GDCLASS(HybridElementSystem, Object);

public:
	enum ElementType {
		ELEMENT_NONE = 0,
		ELEMENT_PYRO = 1,
		ELEMENT_HYDRO = 2,
		ELEMENT_CRYO = 3,
		ELEMENT_ELECTRO = 4,
		ELEMENT_ANEMO = 5,
		ELEMENT_DENDRO = 6,
		ELEMENT_GEO = 7,
	};

private:
	struct ReactionDef {
		StringName name;
		float damage_multiplier = 1.5f;
		float aoe_radius = 0.0f;
		float impulse_strength = 0.0f;
		float freeze_duration = 0.0f;
		bool propagates_to_water = false;
		bool propagates_to_grass = false;
	};

	static inline HybridElementSystem *singleton = nullptr;
	HashMap<uint32_t, ReactionDef> reaction_matrix;

	static _FORCE_INLINE_ uint32_t _pair_key(int p_a, int p_b) {
		int lo = MIN(p_a, p_b);
		int hi = MAX(p_a, p_b);
		return uint32_t((lo << 8) | hi);
	}
	void _init_default_reactions();

protected:
	static void _bind_methods();

public:
	static HybridElementSystem *get_singleton() { return singleton; }

	void register_reaction(int p_elem_a, int p_elem_b, const StringName &p_name, float p_damage_mult = 1.5f, float p_aoe_radius = 0.0f, float p_impulse = 0.0f, float p_freeze_sec = 0.0f, bool p_water_prop = false, bool p_grass_prop = false);
	Dictionary evaluate_reaction(int p_existing_elem, int p_incoming_elem, float p_base_damage = 10.0f, const Vector3 &p_world_pos = Vector3());
	static String get_element_name(int p_elem);

	HybridElementSystem();
	~HybridElementSystem();
};

VARIANT_ENUM_CAST(HybridElementSystem::ElementType);

#ifndef _3D_DISABLED
class HybridElementalBody : public Node3D {
	GDCLASS(HybridElementalBody, Node3D);

private:
	int active_element = HybridElementSystem::ELEMENT_NONE;
	float aura_remaining = 0.0f;
	float frozen_remaining = 0.0f;
	float burning_remaining = 0.0f;
	bool conductive = false;
	bool flammable = false;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_conductive(bool p_c) { conductive = p_c; }
	bool is_conductive() const { return conductive; }

	void set_flammable(bool p_f) { flammable = p_f; }
	bool is_flammable() const { return flammable; }

	int get_active_element() const { return active_element; }
	bool is_frozen() const { return frozen_remaining > 0.0f; }
	bool is_burning() const { return burning_remaining > 0.0f; }

	Dictionary apply_element(int p_element, float p_base_damage = 10.0f, float p_aura_duration = 8.0f);
	void clear_aura();

	HybridElementalBody() = default;
};
#endif // _3D_DISABLED
