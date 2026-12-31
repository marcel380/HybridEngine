/**************************************************************************/
/*  hybrid_voronoi_fracture.cpp                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_voronoi_fracture.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"

#include <algorithm>
#include <vector>

HybridVoronoiFracturer::ConvexCell HybridVoronoiFracturer::_make_box_cell(const Vector3 &p_min, const Vector3 &p_max) {
	ConvexCell c;
	Vector3 v000(p_min.x, p_min.y, p_min.z);
	Vector3 v100(p_max.x, p_min.y, p_min.z);
	Vector3 v110(p_max.x, p_max.y, p_min.z);
	Vector3 v010(p_min.x, p_max.y, p_min.z);
	Vector3 v001(p_min.x, p_min.y, p_max.z);
	Vector3 v101(p_max.x, p_min.y, p_max.z);
	Vector3 v111(p_max.x, p_max.y, p_max.z);
	Vector3 v011(p_min.x, p_max.y, p_max.z);

	auto add_quad = [&](const Vector3 &a, const Vector3 &b, const Vector3 &d, const Vector3 &e, const Vector3 &n) {
		PolyFace f;
		f.verts.push_back(a);
		f.verts.push_back(b);
		f.verts.push_back(d);
		f.verts.push_back(e);
		f.normal = n;
		f.is_interior = false;
		f.neighbor_cell = -1;
		c.faces.push_back(f);
	};

	// Counter-clockwise winding viewed from outside (+normal).
	add_quad(v100, v110, v111, v101, Vector3(1, 0, 0));   // +X
	add_quad(v001, v011, v010, v000, Vector3(-1, 0, 0));  // -X
	add_quad(v010, v011, v111, v110, Vector3(0, 1, 0));   // +Y
	add_quad(v001, v000, v100, v101, Vector3(0, -1, 0));  // -Y
	add_quad(v001, v101, v111, v011, Vector3(0, 0, 1));   // +Z
	add_quad(v100, v000, v010, v110, Vector3(0, 0, -1));  // -Z
	return c;
}

void HybridVoronoiFracturer::_clip_cell_by_plane(ConvexCell &r_cell, const Vector3 &p_point, const Vector3 &p_normal, int p_neighbor_idx) {
	constexpr real_t EPS = real_t(1e-5);
	Vector<PolyFace> out_faces;
	Vector<Vector3> cap_points;

	// Half-space kept: (x - p_point).dot(p_normal) <= 0.
	bool clipped_any = false;

	for (int fi = 0; fi < r_cell.faces.size(); fi++) {
		const PolyFace &face = r_cell.faces[fi];
		const int n = face.verts.size();
		if (n < 3) {
			continue;
		}
		Vector<Vector3> clipped;
		for (int i = 0; i < n; i++) {
			const Vector3 &a = face.verts[i];
			const Vector3 &b = face.verts[(i + 1) % n];
			real_t da = (a - p_point).dot(p_normal);
			real_t db = (b - p_point).dot(p_normal);
			bool a_in = da <= EPS;
			bool b_in = db <= EPS;

			if (a_in) {
				clipped.push_back(a);
			} else {
				clipped_any = true;
			}

			if (a_in != b_in) {
				real_t denom = da - db;
				real_t t = (Math::abs(denom) > real_t(1e-8)) ? CLAMP(da / denom, real_t(0.0), real_t(1.0)) : real_t(0.5);
				Vector3 hit = a.lerp(b, t);
				clipped.push_back(hit);
				cap_points.push_back(hit);
				clipped_any = true;
			}
		}

		// Deduplicate consecutive near-identical vertices.
		Vector<Vector3> clean;
		for (int i = 0; i < clipped.size(); i++) {
			const Vector3 &cur = clipped[i];
			const Vector3 &prev = clipped[(i + clipped.size() - 1) % clipped.size()];
			if (cur.distance_squared_to(prev) > real_t(1e-10)) {
				clean.push_back(cur);
			}
		}
		if (clean.size() >= 3) {
			PolyFace nf;
			nf.verts = clean;
			nf.normal = face.normal;
			nf.is_interior = face.is_interior;
			nf.neighbor_cell = face.neighbor_cell;
			out_faces.push_back(nf);
		}
	}

	if (!clipped_any) {
		return;
	}

	// Deduplicate cap intersection points and sort cyclically around their centroid to form the interior cut face.
	Vector<Vector3> unique_cap;
	for (int i = 0; i < cap_points.size(); i++) {
		bool dup = false;
		for (int j = 0; j < unique_cap.size(); j++) {
			if (cap_points[i].distance_squared_to(unique_cap[j]) < real_t(1e-8)) {
				dup = true;
				break;
			}
		}
		if (!dup) {
			unique_cap.push_back(cap_points[i]);
		}
	}

	if (unique_cap.size() >= 3) {
		Vector3 centroid;
		for (int i = 0; i < unique_cap.size(); i++) {
			centroid += unique_cap[i];
		}
		centroid /= real_t(unique_cap.size());

		Vector3 ref_up = (Math::abs(p_normal.y) < real_t(0.9)) ? Vector3(0, 1, 0) : Vector3(1, 0, 0);
		Vector3 tangent = ref_up.cross(p_normal).normalized();
		Vector3 bitangent = p_normal.cross(tangent).normalized();

		struct AngPt {
			Vector3 pt;
			float angle = 0.0f;
			bool operator<(const AngPt &p_o) const { return angle < p_o.angle; }
		};
		std::vector<AngPt> sorted;
		sorted.reserve(size_t(unique_cap.size()));
		for (int i = 0; i < unique_cap.size(); i++) {
			Vector3 d = unique_cap[i] - centroid;
			float ang = Math::atan2(float(d.dot(bitangent)), float(d.dot(tangent)));
			sorted.push_back({ unique_cap[i], ang });
		}
		std::sort(sorted.begin(), sorted.end());

		PolyFace cap;
		cap.normal = p_normal;
		cap.is_interior = true;
		cap.neighbor_cell = p_neighbor_idx;
		for (size_t i = 0; i < sorted.size(); i++) {
			cap.verts.push_back(sorted[i].pt);
		}
		// Ensure outward normal matches p_normal via winding check.
		if (cap.verts.size() >= 3) {
			Vector3 w_n = (cap.verts[1] - cap.verts[0]).cross(cap.verts[2] - cap.verts[0]);
			if (w_n.dot(p_normal) < real_t(0.0)) {
				cap.verts.reverse();
			}
			out_faces.push_back(cap);
		}
	}

	r_cell.faces = out_faces;
}

void HybridVoronoiFracturer::_compute_mass_properties(ConvexCell &r_cell) {
	double total_vol = 0.0;
	Vector3 weighted_com;
	r_cell.neighbors.clear();

	for (int fi = 0; fi < r_cell.faces.size(); fi++) {
		const PolyFace &f = r_cell.faces[fi];
		if (f.neighbor_cell >= 0 && !r_cell.neighbors.has(f.neighbor_cell)) {
			r_cell.neighbors.push_back(f.neighbor_cell);
		}
		if (f.verts.size() < 3) {
			continue;
		}
		const Vector3 &v0 = f.verts[0];
		for (int i = 1; i + 1 < f.verts.size(); i++) {
			const Vector3 &v1 = f.verts[i];
			const Vector3 &v2 = f.verts[i + 1];
			// Ensure triangle normal agrees with face outward normal.
			Vector3 tri_n = (v1 - v0).cross(v2 - v0);
			Vector3 a = v0;
			Vector3 b = (tri_n.dot(f.normal) >= real_t(0.0)) ? v1 : v2;
			Vector3 c = (tri_n.dot(f.normal) >= real_t(0.0)) ? v2 : v1;
			double tet_vol = double(a.dot(b.cross(c))) / 6.0;
			total_vol += tet_vol;
			weighted_com += (a + b + c) * real_t(tet_vol * 0.25);
		}
	}

	if (total_vol < 0.0) {
		total_vol = -total_vol;
		weighted_com = -weighted_com;
	}
	r_cell.volume = float(total_vol);
	if (total_vol > 1e-8) {
		r_cell.center_of_mass = weighted_com / real_t(total_vol);
	} else {
		Vector3 avg;
		int cnt = 0;
		for (int fi = 0; fi < r_cell.faces.size(); fi++) {
			for (int vi = 0; vi < r_cell.faces[fi].verts.size(); vi++) {
				avg += r_cell.faces[fi].verts[vi];
				cnt++;
			}
		}
		r_cell.center_of_mass = (cnt > 0) ? (avg / real_t(cnt)) : Vector3();
	}
}

Ref<ArrayMesh> HybridVoronoiFracturer::_build_cell_mesh(const ConvexCell &p_cell, const Vector3 &p_extents, int &r_interior_faces) {
	PackedVector3Array verts;
	PackedVector3Array norms;
	PackedVector2Array uvs;
	r_interior_faces = 0;

	const Vector3 com = p_cell.center_of_mass;
	const float inv_x = 1.0f / MAX(0.01f, float(p_extents.x));
	const float inv_y = 1.0f / MAX(0.01f, float(p_extents.y));
	const float inv_z = 1.0f / MAX(0.01f, float(p_extents.z));

	for (int fi = 0; fi < p_cell.faces.size(); fi++) {
		const PolyFace &f = p_cell.faces[fi];
		if (f.verts.size() < 3) {
			continue;
		}
		if (f.is_interior) {
			r_interior_faces++;
		}
		Vector3 n = f.normal.normalized();
		Vector3 ref_up = (Math::abs(n.y) < real_t(0.9)) ? Vector3(0, 1, 0) : Vector3(1, 0, 0);
		Vector3 u_axis = ref_up.cross(n).normalized();
		Vector3 v_axis = n.cross(u_axis).normalized();

		auto make_uv = [&](const Vector3 &p_v) -> Vector2 {
			if (f.is_interior) {
				return Vector2(float(p_v.dot(u_axis)) * 0.5f + 0.5f, float(p_v.dot(v_axis)) * 0.5f + 0.5f);
			}
			// Box-projected exterior UV.
			if (Math::abs(n.x) > real_t(0.5)) {
				return Vector2(float(p_v.z) * inv_z + 0.5f, float(p_v.y) * inv_y + 0.5f);
			}
			if (Math::abs(n.y) > real_t(0.5)) {
				return Vector2(float(p_v.x) * inv_x + 0.5f, float(p_v.z) * inv_z + 0.5f);
			}
			return Vector2(float(p_v.x) * inv_x + 0.5f, float(p_v.y) * inv_y + 0.5f);
		};

		const Vector3 &v0 = f.verts[0];
		for (int i = 1; i + 1 < f.verts.size(); i++) {
			const Vector3 &v1 = f.verts[i];
			const Vector3 &v2 = f.verts[i + 1];
			Vector3 tri_n = (v1 - v0).cross(v2 - v0);
			// Godot front-face winding is clockwise when viewed from outside (+normal).
			Vector3 a = v0;
			Vector3 b = (tri_n.dot(n) >= real_t(0.0)) ? v2 : v1;
			Vector3 c = (tri_n.dot(n) >= real_t(0.0)) ? v1 : v2;

			verts.push_back(a - com);
			verts.push_back(b - com);
			verts.push_back(c - com);
			norms.push_back(n);
			norms.push_back(n);
			norms.push_back(n);
			uvs.push_back(make_uv(a));
			uvs.push_back(make_uv(b));
			uvs.push_back(make_uv(c));
		}
	}

	Ref<ArrayMesh> mesh;
	if (!verts.is_empty()) {
		mesh.instantiate();
		Array arr;
		arr.resize(Mesh::ARRAY_MAX);
		arr[Mesh::ARRAY_VERTEX] = verts;
		arr[Mesh::ARRAY_NORMAL] = norms;
		arr[Mesh::ARRAY_TEX_UV] = uvs;
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arr);
	}
	return mesh;
}

Array HybridVoronoiFracturer::fracture_box(const Vector3 &p_extents, int p_cell_count, int p_seed, float p_ground_band) {
	Array result;
	const int count = CLAMP(p_cell_count, 2, 64);
	const Vector3 ext(MAX(real_t(0.1), p_extents.x), MAX(real_t(0.1), p_extents.y), MAX(real_t(0.1), p_extents.z));
	const Vector3 half = ext * real_t(0.5);
	const Vector3 bmin = -half;
	const Vector3 bmax = half;

	// Deterministic stratified jittered Voronoi seeds inside the box so all cells are well-shaped and non-degenerate.
	uint32_t rng = uint32_t(p_seed) * 747796405u + 2891336453u;
	auto rand01 = [&]() -> float {
		rng = rng * 1664525u + 1013904223u;
		return float((rng >> 8) & 0x00FFFFFFu) / 16777216.0f;
	};

	Vector<Vector3> seeds;
	seeds.resize(count);
	int nx = MAX(1, int(Math::round(Math::pow(float(count), 1.0f / 3.0f))));
	int ny = MAX(1, int(Math::round(Math::sqrt(float(count) / float(nx)))));
	int nz = MAX(1, (count + nx * ny - 1) / (nx * ny));
	int si = 0;
	for (int iz = 0; iz < nz && si < count; iz++) {
		for (int iy = 0; iy < ny && si < count; iy++) {
			for (int ix = 0; ix < nx && si < count; ix++) {
				float fx = (float(ix) + 0.15f + 0.70f * rand01()) / float(nx);
				float fy = (float(iy) + 0.15f + 0.70f * rand01()) / float(ny);
				float fz = (float(iz) + 0.15f + 0.70f * rand01()) / float(nz);
				seeds.write[si++] = Vector3(
						Math::lerp(bmin.x, bmax.x, real_t(fx)),
						Math::lerp(bmin.y, bmax.y, real_t(fy)),
						Math::lerp(bmin.z, bmax.z, real_t(fz)));
			}
		}
	}

	const real_t ground_y_thresh = bmin.y + real_t(MAX(0.01f, p_ground_band) * float(ext.y));

	for (int i = 0; i < count; i++) {
		ConvexCell cell = _make_box_cell(bmin, bmax);
		for (int j = 0; j < count; j++) {
			if (i == j) {
				continue;
			}
			Vector3 diff = seeds[j] - seeds[i];
			if (diff.length_squared() < real_t(1e-8)) {
				continue;
			}
			Vector3 mid = (seeds[i] + seeds[j]) * real_t(0.5);
			Vector3 n = diff.normalized();
			_clip_cell_by_plane(cell, mid, n, j);
			if (cell.faces.is_empty()) {
				break;
			}
		}
		if (cell.faces.is_empty()) {
			continue;
		}
		_compute_mass_properties(cell);
		if (cell.volume <= 1e-6f || !cell.center_of_mass.is_finite()) {
			continue;
		}

		// Determine if this cell touches the ground anchor band & collect unique recentered hull points.
		PackedVector3Array hull_pts;
		bool touches_ground = false;
		for (int fi = 0; fi < cell.faces.size(); fi++) {
			for (int vi = 0; vi < cell.faces[fi].verts.size(); vi++) {
				const Vector3 &vp = cell.faces[fi].verts[vi];
				if (vp.y <= ground_y_thresh) {
					touches_ground = true;
				}
				Vector3 local_p = vp - cell.center_of_mass;
				bool dup = false;
				for (int hi = 0; hi < hull_pts.size(); hi++) {
					if (hull_pts[hi].distance_squared_to(local_p) < real_t(1e-7)) {
						dup = true;
						break;
					}
				}
				if (!dup) {
					hull_pts.push_back(local_p);
				}
			}
		}

		int interior_faces = 0;
		Ref<ArrayMesh> mesh = _build_cell_mesh(cell, ext, interior_faces);
		if (mesh.is_null()) {
			continue;
		}

		PackedInt32Array nb;
		for (int ni = 0; ni < cell.neighbors.size(); ni++) {
			nb.push_back(cell.neighbors[ni]);
		}

		Dictionary d;
		d["cell_index"] = i;
		d["mesh"] = mesh;
		d["center_of_mass"] = cell.center_of_mass;
		d["volume"] = cell.volume;
		d["grounded"] = touches_ground;
		d["neighbors"] = nb;
		d["hull_points"] = hull_pts;
		d["interior_face_count"] = interior_faces;
		result.push_back(d);
	}
	return result;
}

Array HybridVoronoiFracturer::fracture_mesh(const Ref<Mesh> &p_mesh, int p_cell_count, int p_seed, float p_ground_band) {
	if (p_mesh.is_null()) {
		return fracture_box(Vector3(1.0f, 1.0f, 1.0f), p_cell_count, p_seed, p_ground_band);
	}
	AABB aabb = p_mesh->get_aabb();
	Vector3 ext = aabb.size;
	if (ext.length_squared() < real_t(1e-4)) {
		ext = Vector3(1.0f, 1.0f, 1.0f);
	}
	return fracture_box(ext, p_cell_count, p_seed, p_ground_band);
}

PackedInt32Array HybridVoronoiFracturer::evaluate_unsupported_cells(const Array &p_cells, const PackedInt32Array &p_broken_indices) {
	const int n = p_cells.size();
	if (n == 0) {
		return PackedInt32Array();
	}
	Vector<uint8_t> broken;
	Vector<uint8_t> supported;
	broken.resize(n);
	supported.resize(n);
	for (int i = 0; i < n; i++) {
		broken.write[i] = 0;
		supported.write[i] = 0;
	}
	// Map cell_index -> array slot.
	for (int bi = 0; bi < p_broken_indices.size(); bi++) {
		int target = p_broken_indices[bi];
		for (int i = 0; i < n; i++) {
			Dictionary d = p_cells[i];
			if (int(d.get("cell_index", i)) == target) {
				broken.write[i] = 1;
				break;
			}
		}
	}

	// BFS from all intact grounded cells across intact neighbor edges.
	Vector<int> queue;
	for (int i = 0; i < n; i++) {
		if (broken[i]) {
			continue;
		}
		Dictionary d = p_cells[i];
		if (bool(d.get("grounded", false))) {
			supported.write[i] = 1;
			queue.push_back(i);
		}
	}

	int qh = 0;
	while (qh < queue.size()) {
		int cur = queue[qh++];
		Dictionary cd = p_cells[cur];
		PackedInt32Array nbs = cd.get("neighbors", PackedInt32Array());
		for (int ni = 0; ni < nbs.size(); ni++) {
			int nb_id = nbs[ni];
			for (int j = 0; j < n; j++) {
				if (broken[j] || supported[j]) {
					continue;
				}
				Dictionary jd = p_cells[j];
				if (int(jd.get("cell_index", j)) == nb_id) {
					supported.write[j] = 1;
					queue.push_back(j);
					break;
				}
			}
		}
	}

	PackedInt32Array unsupported;
	for (int i = 0; i < n; i++) {
		if (!broken[i] && !supported[i]) {
			Dictionary d = p_cells[i];
			unsupported.push_back(int(d.get("cell_index", i)));
		}
	}
	return unsupported;
}

void HybridVoronoiFracturer::_bind_methods() {
	ClassDB::bind_static_method("HybridVoronoiFracturer", D_METHOD("fracture_box", "extents", "cell_count", "seed", "ground_band"), &HybridVoronoiFracturer::fracture_box, DEFVAL(16), DEFVAL(42), DEFVAL(0.08f));
	ClassDB::bind_static_method("HybridVoronoiFracturer", D_METHOD("fracture_mesh", "mesh", "cell_count", "seed", "ground_band"), &HybridVoronoiFracturer::fracture_mesh, DEFVAL(16), DEFVAL(42), DEFVAL(0.08f));
	ClassDB::bind_static_method("HybridVoronoiFracturer", D_METHOD("evaluate_unsupported_cells", "cells", "broken_indices"), &HybridVoronoiFracturer::evaluate_unsupported_cells);
}

#endif // _3D_DISABLED
