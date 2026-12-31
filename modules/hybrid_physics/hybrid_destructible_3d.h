/**************************************************************************/
/*  hybrid_destructible_3d.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/local_vector.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

class RigidBody3D;

class HybridDestructible3D : public Node3D {
	GDCLASS(HybridDestructible3D, Node3D);

private:
	struct FragmentSlot {
		ObjectID body_id;
		float age = 0.0f;
		float lifetime = 6.0f;
	};

	static LocalVector<FragmentSlot> global_active_fragments;
	static inline int global_fragment_limit = 64;

	float max_health = 50.0f;
	float current_health = 50.0f;
	float impact_velocity_threshold = 6.0f;
	int fragment_count = 8;
	float fragment_lifetime = 5.0f;
	float radial_impulse = 7.5f;
	Vector3 object_extents = Vector3(1.2f, 1.2f, 1.2f);
	Ref<Material> fragment_material;
	Ref<Material> interior_material;
	bool use_voronoi_fracture = true;
	bool support_graph_enabled = false;
	int voronoi_seed = 42;
	float fracture_budget_ms = 2.0f;
	Array prefractured_cells;
	bool fractured = false;

	static void _enforce_global_fragment_limit();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_max_health(float p_hp) { max_health = MAX(1.0f, p_hp); current_health = MIN(current_health, max_health); }
	float get_max_health() const { return max_health; }
	float get_current_health() const { return current_health; }

	void set_fragment_count(int p_count) { fragment_count = CLAMP(p_count, 2, 32); }
	int get_fragment_count() const { return fragment_count; }

	void set_fragment_lifetime(float p_sec) { fragment_lifetime = MAX(0.5f, p_sec); }
	float get_fragment_lifetime() const { return fragment_lifetime; }

	void set_radial_impulse(float p_imp) { radial_impulse = MAX(0.0f, p_imp); }
	float get_radial_impulse() const { return radial_impulse; }

	void set_object_extents(const Vector3 &p_ext) { object_extents = p_ext; }
	Vector3 get_object_extents() const { return object_extents; }

	void set_fragment_material(const Ref<Material> &p_mat) { fragment_material = p_mat; }
	Ref<Material> get_fragment_material() const { return fragment_material; }

	void set_interior_material(const Ref<Material> &p_mat) { interior_material = p_mat; }
	Ref<Material> get_interior_material() const { return interior_material; }

	void set_use_voronoi_fracture(bool p_use) { use_voronoi_fracture = p_use; }
	bool is_using_voronoi_fracture() const { return use_voronoi_fracture; }

	void set_support_graph_enabled(bool p_en) { support_graph_enabled = p_en; }
	bool is_support_graph_enabled() const { return support_graph_enabled; }

	void set_voronoi_seed(int p_seed) { voronoi_seed = p_seed; }
	int get_voronoi_seed() const { return voronoi_seed; }

	void set_fracture_budget_ms(float p_ms) { fracture_budget_ms = CLAMP(p_ms, 0.2f, 16.0f); }
	float get_fracture_budget_ms() const { return fracture_budget_ms; }

	Array prefracture();
	Array get_prefractured_cells() const { return prefractured_cells; }

	static void set_global_fragment_limit(int p_limit) { global_fragment_limit = CLAMP(p_limit, 4, 512); }
	static int get_global_fragment_limit() { return global_fragment_limit; }
	static int get_global_active_fragment_count();
	static void step_global_fragments(float p_delta);
	static void cleanup_all_fragments();

	bool apply_damage(float p_amount, const Vector3 &p_impact_point = Vector3());
	bool fracture(const Vector3 &p_impact_point = Vector3());
	bool is_fractured() const { return fractured; }
	void reset_intact();

	HybridDestructible3D() = default;
};

#endif // _3D_DISABLED
