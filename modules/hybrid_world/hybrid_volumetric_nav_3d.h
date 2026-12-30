/**************************************************************************/
/*  hybrid_volumetric_nav_3d.h                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/vector.h"
#include "scene/3d/node_3d.h"

class HybridVolumetricNav3D : public Node3D {
	GDCLASS(HybridVolumetricNav3D, Node3D);

public:
	enum CellFlags : uint8_t {
		CELL_OPEN = 0,
		CELL_SOLID = 1 << 0,
		CELL_UNDERWATER = 1 << 1,
	};

private:
	AABB volume_bounds = AABB(Vector3(-64, -16, -64), Vector3(128, 64, 128));
	real_t voxel_size = 4.0;
	bool allow_diagonal = true;
	bool smooth_paths = true;

	int dim_x = 0;
	int dim_y = 0;
	int dim_z = 0;
	Vector<uint8_t> grid;
	bool built = false;

	_FORCE_INLINE_ int _idx(int p_x, int p_y, int p_z) const {
		return (p_y * dim_z + p_z) * dim_x + p_x;
	}
	_FORCE_INLINE_ bool _in_bounds(int p_x, int p_y, int p_z) const {
		return p_x >= 0 && p_x < dim_x && p_y >= 0 && p_y < dim_y && p_z >= 0 && p_z < dim_z;
	}
	Vector3i _world_to_cell(const Vector3 &p_world_pos) const;
	Vector3 _cell_to_world(const Vector3i &p_cell) const;
	bool _is_cell_passable(int p_x, int p_y, int p_z, bool p_require_underwater) const;
	bool _has_line_of_sight(const Vector3i &p_a, const Vector3i &p_b, bool p_require_underwater) const;

protected:
	static void _bind_methods();

public:
	void set_volume_bounds(const AABB &p_bounds);
	AABB get_volume_bounds() const { return volume_bounds; }

	void set_voxel_size(real_t p_size);
	real_t get_voxel_size() const { return voxel_size; }

	void set_allow_diagonal(bool p_allow);
	bool is_diagonal_allowed() const { return allow_diagonal; }

	void set_smooth_paths(bool p_smooth);
	bool is_smooth_paths_enabled() const { return smooth_paths; }

	void build_grid();
	void clear_obstacles();
	void set_obstacle_aabb(const AABB &p_world_aabb, bool p_blocked = true);
	void mark_underwater_aabb(const AABB &p_world_aabb, bool p_underwater = true);
	void mark_water_node(Node3D *p_hybrid_water_node);

	bool is_point_navigable(const Vector3 &p_world_pos, bool p_require_underwater = false) const;
	PackedVector3Array find_path_3d(const Vector3 &p_start, const Vector3 &p_end, bool p_require_underwater = false, int p_max_iterations = 16384) const;
	int get_voxel_count() const { return grid.size(); }
	Vector3i get_grid_dimensions() const { return Vector3i(dim_x, dim_y, dim_z); }

	HybridVolumetricNav3D() = default;
};

#endif // _3D_DISABLED
