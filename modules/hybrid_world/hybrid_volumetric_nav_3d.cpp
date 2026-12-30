/**************************************************************************/
/*  hybrid_volumetric_nav_3d.cpp                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_volumetric_nav_3d.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

#include <queue>
#include <vector>

namespace hybrid_volnav_detail {

struct OpenNode {
	int idx = 0;
	float f = 0.0f;
	bool operator>(const OpenNode &p_o) const {
		return f > p_o.f;
	}
};

} // namespace hybrid_volnav_detail

void HybridVolumetricNav3D::build_grid() {
	dim_x = CLAMP(int(Math::ceil(double(volume_bounds.size.x) / double(voxel_size))), 2, 128);
	dim_y = CLAMP(int(Math::ceil(double(volume_bounds.size.y) / double(voxel_size))), 2, 96);
	dim_z = CLAMP(int(Math::ceil(double(volume_bounds.size.z) / double(voxel_size))), 2, 128);

	int total = dim_x * dim_y * dim_z;
	grid.resize(total);
	memset(grid.ptrw(), 0, size_t(total));
	built = true;
}

void HybridVolumetricNav3D::clear_obstacles() {
	if (!built) {
		build_grid();
		return;
	}
	uint8_t *w = grid.ptrw();
	for (int i = 0; i < grid.size(); i++) {
		w[i] &= ~uint8_t(CELL_SOLID);
	}
}

Vector3i HybridVolumetricNav3D::_world_to_cell(const Vector3 &p_world_pos) const {
	Vector3 local = is_inside_tree() ? to_local(p_world_pos) : p_world_pos;
	Vector3 rel = local - volume_bounds.position;
	int x = CLAMP(int(Math::floor(double(rel.x) / double(voxel_size))), 0, MAX(0, dim_x - 1));
	int y = CLAMP(int(Math::floor(double(rel.y) / double(voxel_size))), 0, MAX(0, dim_y - 1));
	int z = CLAMP(int(Math::floor(double(rel.z) / double(voxel_size))), 0, MAX(0, dim_z - 1));
	return Vector3i(x, y, z);
}

Vector3 HybridVolumetricNav3D::_cell_to_world(const Vector3i &p_cell) const {
	Vector3 local = volume_bounds.position + Vector3(
													 (real_t(p_cell.x) + real_t(0.5)) * voxel_size,
													 (real_t(p_cell.y) + real_t(0.5)) * voxel_size,
													 (real_t(p_cell.z) + real_t(0.5)) * voxel_size);
	return is_inside_tree() ? to_global(local) : local;
}

bool HybridVolumetricNav3D::_is_cell_passable(int p_x, int p_y, int p_z, bool p_require_underwater) const {
	if (!_in_bounds(p_x, p_y, p_z)) {
		return false;
	}
	uint8_t flags = grid[_idx(p_x, p_y, p_z)];
	if (flags & CELL_SOLID) {
		return false;
	}
	if (p_require_underwater && !(flags & CELL_UNDERWATER)) {
		return false;
	}
	return true;
}

bool HybridVolumetricNav3D::_has_line_of_sight(const Vector3i &p_a, const Vector3i &p_b, bool p_require_underwater) const {
	Vector3 a(float(p_a.x) + 0.5f, float(p_a.y) + 0.5f, float(p_a.z) + 0.5f);
	Vector3 b(float(p_b.x) + 0.5f, float(p_b.y) + 0.5f, float(p_b.z) + 0.5f);
	Vector3 d = b - a;
	int steps = MAX(1, int(Math::ceil(double(d.length()) * 2.0)));
	for (int i = 1; i < steps; i++) {
		Vector3 p = a + d * (real_t(i) / real_t(steps));
		if (!_is_cell_passable(int(Math::floor(p.x)), int(Math::floor(p.y)), int(Math::floor(p.z)), p_require_underwater)) {
			return false;
		}
	}
	return true;
}

void HybridVolumetricNav3D::set_obstacle_aabb(const AABB &p_world_aabb, bool p_blocked) {
	if (!built) {
		build_grid();
	}
	Vector3i mn = _world_to_cell(p_world_aabb.position);
	Vector3i mx = _world_to_cell(p_world_aabb.position + p_world_aabb.size);
	uint8_t *w = grid.ptrw();
	for (int y = mn.y; y <= mx.y; y++) {
		for (int z = mn.z; z <= mx.z; z++) {
			for (int x = mn.x; x <= mx.x; x++) {
				int i = _idx(x, y, z);
				if (p_blocked) {
					w[i] |= CELL_SOLID;
				} else {
					w[i] &= ~uint8_t(CELL_SOLID);
				}
			}
		}
	}
}

void HybridVolumetricNav3D::mark_underwater_aabb(const AABB &p_world_aabb, bool p_underwater) {
	if (!built) {
		build_grid();
	}
	Vector3i mn = _world_to_cell(p_world_aabb.position);
	Vector3i mx = _world_to_cell(p_world_aabb.position + p_world_aabb.size);
	uint8_t *w = grid.ptrw();
	for (int y = mn.y; y <= mx.y; y++) {
		for (int z = mn.z; z <= mx.z; z++) {
			for (int x = mn.x; x <= mx.x; x++) {
				int i = _idx(x, y, z);
				if (p_underwater) {
					w[i] |= CELL_UNDERWATER;
				} else {
					w[i] &= ~uint8_t(CELL_UNDERWATER);
				}
			}
		}
	}
}

void HybridVolumetricNav3D::mark_water_node(Node3D *p_hybrid_water_node) {
	ERR_FAIL_NULL(p_hybrid_water_node);
	if (!built) {
		build_grid();
	}
	Vector2 sz(64.0f, 64.0f);
	float depth = 8.0f;
	if (p_hybrid_water_node->has_method(SNAME("get_water_size"))) {
		sz = Vector2(p_hybrid_water_node->call(SNAME("get_water_size")));
	}
	if (p_hybrid_water_node->has_method(SNAME("get_detection_depth"))) {
		depth = float(p_hybrid_water_node->call(SNAME("get_detection_depth")));
	}
	Vector3 wp = p_hybrid_water_node->is_inside_tree() ? p_hybrid_water_node->get_global_position() : p_hybrid_water_node->get_position();
	AABB water_box(wp - Vector3(sz.x * 0.5f, depth, sz.y * 0.5f), Vector3(sz.x, depth, sz.y));
	mark_underwater_aabb(water_box, true);
}

bool HybridVolumetricNav3D::is_point_navigable(const Vector3 &p_world_pos, bool p_require_underwater) const {
	if (!built) {
		return false;
	}
	Vector3i c = _world_to_cell(p_world_pos);
	return _is_cell_passable(c.x, c.y, c.z, p_require_underwater);
}

PackedVector3Array HybridVolumetricNav3D::find_path_3d(const Vector3 &p_start, const Vector3 &p_end, bool p_require_underwater, int p_max_iterations) const {
	PackedVector3Array path;
	if (!built || grid.is_empty()) {
		return path;
	}

	Vector3i s = _world_to_cell(p_start);
	Vector3i g = _world_to_cell(p_end);
	if (!_is_cell_passable(s.x, s.y, s.z, p_require_underwater) || !_is_cell_passable(g.x, g.y, g.z, p_require_underwater)) {
		return path;
	}
	if (s == g) {
		path.push_back(p_start);
		path.push_back(p_end);
		return path;
	}

	const int total = dim_x * dim_y * dim_z;
	std::vector<float> g_score(size_t(total), 1e30f);
	std::vector<int> came_from(size_t(total), -1);
	std::vector<uint8_t> closed(size_t(total), 0);

	auto heuristic = [&](int x, int y, int z) -> float {
		float dx = float(x - g.x);
		float dy = float(y - g.y);
		float dz = float(z - g.z);
		return Math::sqrt(dx * dx + dy * dy + dz * dz);
	};

	const int start_idx = _idx(s.x, s.y, s.z);
	const int goal_idx = _idx(g.x, g.y, g.z);

	std::priority_queue<hybrid_volnav_detail::OpenNode, std::vector<hybrid_volnav_detail::OpenNode>, std::greater<hybrid_volnav_detail::OpenNode>> open;
	g_score[size_t(start_idx)] = 0.0f;
	open.push({ start_idx, heuristic(s.x, s.y, s.z) });

	int iterations = 0;
	bool found = false;

	while (!open.empty() && iterations < p_max_iterations) {
		hybrid_volnav_detail::OpenNode cur = open.top();
		open.pop();
		if (closed[size_t(cur.idx)]) {
			continue;
		}
		closed[size_t(cur.idx)] = 1;
		iterations++;

		if (cur.idx == goal_idx) {
			found = true;
			break;
		}

		int cx = cur.idx % dim_x;
		int cz = (cur.idx / dim_x) % dim_z;
		int cy = cur.idx / (dim_x * dim_z);

		for (int dy = -1; dy <= 1; dy++) {
			for (int dz = -1; dz <= 1; dz++) {
				for (int dx = -1; dx <= 1; dx++) {
					if (dx == 0 && dy == 0 && dz == 0) {
						continue;
					}
					int manhattan = Math::abs(dx) + Math::abs(dy) + Math::abs(dz);
					if (!allow_diagonal && manhattan > 1) {
						continue;
					}
					int nx = cx + dx;
					int ny = cy + dy;
					int nz = cz + dz;
					if (!_is_cell_passable(nx, ny, nz, p_require_underwater)) {
						continue;
					}
					int nidx = _idx(nx, ny, nz);
					if (closed[size_t(nidx)]) {
						continue;
					}
					float step_cost = (manhattan == 1) ? 1.0f : ((manhattan == 2) ? 1.41421356f : 1.7320508f);
					float tentative = g_score[size_t(cur.idx)] + step_cost;
					if (tentative < g_score[size_t(nidx)]) {
						g_score[size_t(nidx)] = tentative;
						came_from[size_t(nidx)] = cur.idx;
						open.push({ nidx, tentative + heuristic(nx, ny, nz) });
					}
				}
			}
		}
	}

	if (!found) {
		return path;
	}

	// Reconstruct cell sequence.
	Vector<Vector3i> rev_cells;
	int cur = goal_idx;
	while (cur != -1) {
		int cx = cur % dim_x;
		int cz = (cur / dim_x) % dim_z;
		int cy = cur / (dim_x * dim_z);
		rev_cells.push_back(Vector3i(cx, cy, cz));
		cur = came_from[size_t(cur)];
	}
	rev_cells.reverse();

	// Optional line-of-sight string-pulling smoothing.
	Vector<Vector3i> final_cells;
	if (smooth_paths && rev_cells.size() > 2) {
		int anchor = 0;
		final_cells.push_back(rev_cells[0]);
		while (anchor < rev_cells.size() - 1) {
			int next = anchor + 1;
			for (int probe = rev_cells.size() - 1; probe > anchor + 1; probe--) {
				if (_has_line_of_sight(rev_cells[anchor], rev_cells[probe], p_require_underwater)) {
					next = probe;
					break;
				}
			}
			final_cells.push_back(rev_cells[next]);
			anchor = next;
		}
	} else {
		final_cells = rev_cells;
	}

	path.resize(final_cells.size());
	for (int i = 0; i < final_cells.size(); i++) {
		path.set(i, _cell_to_world(final_cells[i]));
	}
	if (path.size() >= 1) {
		path.set(0, p_start);
		path.set(path.size() - 1, p_end);
	}
	return path;
}

void HybridVolumetricNav3D::set_volume_bounds(const AABB &p_bounds) { volume_bounds = p_bounds; built = false; }
void HybridVolumetricNav3D::set_voxel_size(real_t p_size) { voxel_size = MAX(real_t(0.5), p_size); built = false; }
void HybridVolumetricNav3D::set_allow_diagonal(bool p_allow) { allow_diagonal = p_allow; }
void HybridVolumetricNav3D::set_smooth_paths(bool p_smooth) { smooth_paths = p_smooth; }

void HybridVolumetricNav3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_volume_bounds", "bounds"), &HybridVolumetricNav3D::set_volume_bounds);
	ClassDB::bind_method(D_METHOD("get_volume_bounds"), &HybridVolumetricNav3D::get_volume_bounds);
	ClassDB::bind_method(D_METHOD("set_voxel_size", "size"), &HybridVolumetricNav3D::set_voxel_size);
	ClassDB::bind_method(D_METHOD("get_voxel_size"), &HybridVolumetricNav3D::get_voxel_size);
	ClassDB::bind_method(D_METHOD("set_allow_diagonal", "allow"), &HybridVolumetricNav3D::set_allow_diagonal);
	ClassDB::bind_method(D_METHOD("is_diagonal_allowed"), &HybridVolumetricNav3D::is_diagonal_allowed);
	ClassDB::bind_method(D_METHOD("set_smooth_paths", "smooth"), &HybridVolumetricNav3D::set_smooth_paths);
	ClassDB::bind_method(D_METHOD("is_smooth_paths_enabled"), &HybridVolumetricNav3D::is_smooth_paths_enabled);

	ClassDB::bind_method(D_METHOD("build_grid"), &HybridVolumetricNav3D::build_grid);
	ClassDB::bind_method(D_METHOD("clear_obstacles"), &HybridVolumetricNav3D::clear_obstacles);
	ClassDB::bind_method(D_METHOD("set_obstacle_aabb", "world_aabb", "blocked"), &HybridVolumetricNav3D::set_obstacle_aabb, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("mark_underwater_aabb", "world_aabb", "underwater"), &HybridVolumetricNav3D::mark_underwater_aabb, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("mark_water_node", "hybrid_water_node"), &HybridVolumetricNav3D::mark_water_node);
	ClassDB::bind_method(D_METHOD("is_point_navigable", "world_pos", "require_underwater"), &HybridVolumetricNav3D::is_point_navigable, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("find_path_3d", "start", "end", "require_underwater", "max_iterations"), &HybridVolumetricNav3D::find_path_3d, DEFVAL(false), DEFVAL(16384));
	ClassDB::bind_method(D_METHOD("get_voxel_count"), &HybridVolumetricNav3D::get_voxel_count);
	ClassDB::bind_method(D_METHOD("get_grid_dimensions"), &HybridVolumetricNav3D::get_grid_dimensions);

	ADD_PROPERTY(PropertyInfo(Variant::AABB, "volume_bounds"), "set_volume_bounds", "get_volume_bounds");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "voxel_size", PROPERTY_HINT_RANGE, "0.5,32.0,0.5,suffix:m"), "set_voxel_size", "get_voxel_size");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "allow_diagonal"), "set_allow_diagonal", "is_diagonal_allowed");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "smooth_paths"), "set_smooth_paths", "is_smooth_paths_enabled");
}

#endif // _3D_DISABLED
