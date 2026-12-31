/**************************************************************************/
/*  hybrid_shallow_water_3d.h                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/vector.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

class MeshInstance3D;
class RigidBody3D;

// T032: Localized 2.5D Shallow Water Equations (pipe-model) fluid simulator over terrain
// for breakable dams, divertible channels, and flowing lava pushing rigid bodies.
class HybridShallowWater3D : public Node3D {
	GDCLASS(HybridShallowWater3D, Node3D);

public:
	enum FluidPreset {
		FLUID_WATER = 0,
		FLUID_LAVA = 1,
		FLUID_MUD = 2,
	};

private:
	int grid_w = 48;
	int grid_h = 48;
	Vector2 world_size = Vector2(32.0f, 32.0f);
	FluidPreset fluid_preset = FLUID_WATER;
	float gravity = 9.81f;
	float viscosity_damping = 0.992f;
	float body_push_strength = 18.0f;
	bool auto_simulate = true;

	Vector<float> bed_height;
	Vector<float> fluid_depth;
	Vector<float> flux_l;
	Vector<float> flux_r;
	Vector<float> flux_t;
	Vector<float> flux_b;
	Vector<Vector2> velocity_xz;
	Vector<ObjectID> pushed_bodies;

	MeshInstance3D *mesh_instance = nullptr;
	Ref<ArrayMesh> surface_mesh;
	Ref<StandardMaterial3D> default_mat;
	double last_step_ms = 0.0;

	void _ensure_grid();
	void _update_mesh();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void configure_grid(int p_w, int p_h, const Vector2 &p_world_size);
	void set_fluid_preset(FluidPreset p_preset);
	FluidPreset get_fluid_preset() const { return fluid_preset; }

	void set_auto_simulate(bool p_auto) { auto_simulate = p_auto; }
	bool is_auto_simulating() const { return auto_simulate; }

	void set_sloped_bed(float p_slope_x, float p_slope_z, float p_base_y = 0.0f);
	bool load_terrain_heights(Node *p_terrain_node);
	void set_bed_box(const Vector2 &p_min_xz, const Vector2 &p_max_xz, float p_height);
	void add_fluid_volume(const Vector3 &p_world_pos, float p_radius, float p_depth);
	void clear_fluid();

	void register_pushed_body(RigidBody3D *p_body);
	void clear_pushed_bodies();

	void step_fluid(float p_delta);
	float get_fluid_depth_at(const Vector3 &p_world_pos) const;
	Vector3 get_fluid_velocity_at(const Vector3 &p_world_pos) const;
	float get_total_volume() const;
	Vector2 get_fluid_center_of_mass_xz() const;
	bool has_finite_state() const;
	Dictionary get_stats() const;

	HybridShallowWater3D();
};

VARIANT_ENUM_CAST(HybridShallowWater3D::FluidPreset);

#endif // _3D_DISABLED
