/**************************************************************************/
/*  hybrid_voxel_cave_erosion.h                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "core/templates/local_vector.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"
#include "scene/3d/physics/area_3d.h"
#include "scene/resources/mesh.h"

class CollisionShape3D;
class HybridTerrain3D;
class MeshInstance3D;
class StaticBody3D;

// T012: Localized Voxel Cave & Overhang Generator (isosurface meshing + automatic Jolt collision + terrain hole coupling).
class HybridVoxelCave3D : public Node3D {
	GDCLASS(HybridVoxelCave3D, Node3D);

private:
	Vector3i grid_dims = Vector3i(24, 16, 24);
	float voxel_size = 1.0f;
	bool collision_enabled = true;
	Color rock_color = Color(0.36f, 0.34f, 0.32f, 1.0f);

	// Scalar field: > 0 = solid rock, <= 0 = empty air/tunnel.
	LocalVector<float> density;
	MeshInstance3D *cave_mesh_inst = nullptr;
	StaticBody3D *cave_body = nullptr;
	CollisionShape3D *cave_col_shape = nullptr;
	int last_triangle_count = 0;

	void _allocate_grid(float p_fill_value = 1.0f);
	_FORCE_INLINE_ int _idx(int p_x, int p_y, int p_z) const {
		return (p_z * grid_dims.y + p_y) * grid_dims.x + p_x;
	}
	float _sample_density(int p_x, int p_y, int p_z) const;
	Vector3 _compute_gradient(int p_x, int p_y, int p_z) const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void configure(const Vector3i &p_dims, float p_voxel_size = 1.0f, float p_initial_fill = 1.0f);
	Vector3i get_grid_dims() const { return grid_dims; }
	float get_voxel_size() const { return voxel_size; }

	void set_collision_enabled(bool p_enabled) { collision_enabled = p_enabled; }
	bool is_collision_enabled() const { return collision_enabled; }

	void carve_sphere(const Vector3 &p_local_center, float p_radius);
	void carve_tunnel(const Vector3 &p_local_from, const Vector3 &p_local_to, float p_radius);
	void add_solid_box(const Vector3 &p_local_min, const Vector3 &p_local_max);
	bool attach_to_terrain_hole(HybridTerrain3D *p_terrain, const Vector3 &p_world_entry, float p_hole_radius);

	Ref<ArrayMesh> rebuild_mesh();
	int get_triangle_count() const { return last_triangle_count; }
	bool is_solid_at(const Vector3 &p_local_pos) const;

	HybridVoxelCave3D();
};

// T015: Hydraulic & Thermal Terrain Erosion Simulator (Vulkan 1.3 Compute Shader with multithreaded/CPU fallback).
class HybridTerrainErosion : public RefCounted {
	GDCLASS(HybridTerrainErosion, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary erode_heightmap(
			const PackedFloat32Array &p_heights,
			int p_width,
			int p_height,
			int p_iterations = 20,
			float p_rain_rate = 0.025f,
			float p_sediment_capacity = 0.15f,
			float p_thermal_talus = 0.45f);

	static Dictionary erode_terrain(
			HybridTerrain3D *p_terrain,
			int p_iterations = 20,
			float p_rain_rate = 0.025f,
			float p_thermal_talus = 0.45f);

	HybridTerrainErosion() = default;
};

// T019: Seamless Interior Portal Volume hiding exterior & pausing world streaming without loading screens.
class HybridInteriorPortal3D : public Area3D {
	GDCLASS(HybridInteriorPortal3D, Area3D);

private:
	NodePath exterior_root_path;
	NodePath interior_root_path;
	NodePath world_streamer_path;
	AABB interior_bounds = AABB(Vector3(-12, -4, -12), Vector3(24, 12, 24));
	bool player_inside = false;
	bool pause_exterior_streaming = true;
	bool hide_exterior_when_inside = true;
	int transition_count = 0;

	void _apply_interior_state(bool p_inside);

protected:
	static void _bind_methods();

public:
	void set_exterior_root_path(const NodePath &p_path) { exterior_root_path = p_path; }
	NodePath get_exterior_root_path() const { return exterior_root_path; }

	void set_interior_root_path(const NodePath &p_path) { interior_root_path = p_path; }
	NodePath get_interior_root_path() const { return interior_root_path; }

	void set_world_streamer_path(const NodePath &p_path) { world_streamer_path = p_path; }
	NodePath get_world_streamer_path() const { return world_streamer_path; }

	void set_interior_bounds(const AABB &p_bounds) { interior_bounds = p_bounds; }
	AABB get_interior_bounds() const { return interior_bounds; }

	void enter_interior(Node *p_actor = nullptr);
	void exit_interior(Node *p_actor = nullptr);
	bool update_for_actor_position(const Vector3 &p_world_pos, Node *p_actor = nullptr);
	bool is_player_inside() const { return player_inside; }
	int get_transition_count() const { return transition_count; }

	HybridInteriorPortal3D() = default;
};

#endif // _3D_DISABLED
