/**************************************************************************/
/*  hybrid_meshlets.cpp                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_meshlets.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/templates/local_vector.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/main/viewport.h"

#include <algorithm>
#include <cmath>
#include <vector>

struct TriRecord {
	uint32_t i0 = 0;
	uint32_t i1 = 0;
	uint32_t i2 = 0;
	Vector3 centroid;
	uint64_t morton = 0;
};

static uint64_t _expand_bits_10(uint32_t p_v) {
	uint64_t x = p_v & 0x3FFu;
	x = (x | (x << 16)) & 0x030000FFu;
	x = (x | (x << 8)) & 0x0300F00Fu;
	x = (x | (x << 4)) & 0x030C30C3u;
	x = (x | (x << 2)) & 0x09249249u;
	return x;
}

static uint64_t _morton3d(const Vector3 &p_pos, const AABB &p_bounds) {
	Vector3 sz = p_bounds.size;
	float nx = sz.x > real_t(1e-5) ? CLAMP(float((p_pos.x - p_bounds.position.x) / sz.x), 0.0f, 1.0f) : 0.0f;
	float ny = sz.y > real_t(1e-5) ? CLAMP(float((p_pos.y - p_bounds.position.y) / sz.y), 0.0f, 1.0f) : 0.0f;
	float nz = sz.z > real_t(1e-5) ? CLAMP(float((p_pos.z - p_bounds.position.z) / sz.z), 0.0f, 1.0f) : 0.0f;
	uint32_t ix = uint32_t(nx * 1023.0f);
	uint32_t iy = uint32_t(ny * 1023.0f);
	uint32_t iz = uint32_t(nz * 1023.0f);
	return (_expand_bits_10(ix) << 2) | (_expand_bits_10(iy) << 1) | _expand_bits_10(iz);
}

Dictionary HybridMeshletBuilder::build_meshlets(const Ref<Mesh> &p_mesh, int p_max_triangles_per_meshlet) {
	Dictionary out;
	out["ok"] = false;
	ERR_FAIL_COND_V(p_mesh.is_null() || p_mesh->get_surface_count() == 0, out);

	int max_tris = CLAMP(p_max_triangles_per_meshlet, 16, 128);
	Array surf = p_mesh->surface_get_arrays(0);
	if (surf.size() <= Mesh::ARRAY_VERTEX) {
		return out;
	}
	PackedVector3Array verts = surf[Mesh::ARRAY_VERTEX];
	PackedVector3Array norms = surf[Mesh::ARRAY_NORMAL];
	PackedInt32Array indices = surf[Mesh::ARRAY_INDEX];
	if (verts.is_empty()) {
		return out;
	}

	int tri_count = indices.is_empty() ? (verts.size() / 3) : (indices.size() / 3);
	if (tri_count <= 0) {
		return out;
	}

	AABB bounds(verts[0], Vector3());
	for (int i = 1; i < verts.size(); i++) {
		bounds.expand_to(verts[i]);
	}

	std::vector<TriRecord> tris;
	tris.reserve(size_t(tri_count));
	for (int t = 0; t < tri_count; t++) {
		TriRecord r;
		if (indices.is_empty()) {
			r.i0 = uint32_t(t * 3 + 0);
			r.i1 = uint32_t(t * 3 + 1);
			r.i2 = uint32_t(t * 3 + 2);
		} else {
			r.i0 = uint32_t(indices[t * 3 + 0]);
			r.i1 = uint32_t(indices[t * 3 + 1]);
			r.i2 = uint32_t(indices[t * 3 + 2]);
		}
		if (int(r.i0) >= verts.size() || int(r.i1) >= verts.size() || int(r.i2) >= verts.size()) {
			continue;
		}
		r.centroid = (verts[int(r.i0)] + verts[int(r.i1)] + verts[int(r.i2)]) / real_t(3.0);
		r.morton = _morton3d(r.centroid, bounds);
		tris.push_back(r);
	}

	// Morton Z-order sort produces spatially coherent tight meshlet bounding spheres.
	std::sort(tris.begin(), tris.end(), [](const TriRecord &a, const TriRecord &b) {
		return a.morton < b.morton;
	});

	Array clusters;
	PackedVector3Array centers;
	PackedFloat32Array radii;
	PackedFloat32Array errors;

	int total_tris = int(tris.size());
	int meshlet_count = (total_tris + max_tris - 1) / max_tris;
	centers.resize(meshlet_count);
	radii.resize(meshlet_count);
	errors.resize(meshlet_count);

	for (int m = 0; m < meshlet_count; m++) {
		int start = m * max_tris;
		int end = MIN(total_tris, start + max_tris);
		int count = end - start;

		Vector3 c_sum;
		for (int i = start; i < end; i++) {
			c_sum += tris[size_t(i)].centroid;
		}
		Vector3 center = c_sum / real_t(MAX(1, count));

		float max_r_sq = 0.0f;
		float edge_sum = 0.0f;
		for (int i = start; i < end; i++) {
			const Vector3 &v0 = verts[int(tris[size_t(i)].i0)];
			const Vector3 &v1 = verts[int(tris[size_t(i)].i1)];
			const Vector3 &v2 = verts[int(tris[size_t(i)].i2)];
			max_r_sq = MAX(max_r_sq, float(center.distance_squared_to(v0)));
			max_r_sq = MAX(max_r_sq, float(center.distance_squared_to(v1)));
			max_r_sq = MAX(max_r_sq, float(center.distance_squared_to(v2)));
			edge_sum += float(v0.distance_to(v1) + v1.distance_to(v2) + v2.distance_to(v0)) / 3.0f;
		}
		float radius = std::sqrt(max_r_sq);
		float avg_edge = edge_sum / float(MAX(1, count));

		centers.write[m] = center;
		radii.write[m] = MAX(0.01f, radius);
		errors.write[m] = MAX(0.002f, avg_edge * 0.5f);

		Dictionary cl;
		cl["id"] = m;
		cl["triangle_offset"] = start;
		cl["triangle_count"] = count;
		cl["center"] = center;
		cl["radius"] = radii[m];
		cl["geometric_error"] = errors[m];
		clusters.push_back(cl);
	}

	out["ok"] = true;
	out["triangle_count"] = total_tris;
	out["vertex_count"] = verts.size();
	out["max_triangles_per_meshlet"] = max_tris;
	out["meshlet_count"] = meshlet_count;
	out["centers"] = centers;
	out["radii"] = radii;
	out["errors"] = errors;
	out["clusters"] = clusters;
	return out;
}

Dictionary HybridMeshletBuilder::select_visible_meshlets(
		const Dictionary &p_meshlet_data,
		const Vector3 &p_camera_pos,
		float p_fov_deg,
		float p_viewport_height_px,
		float p_max_pixel_error) {
	Dictionary out;
	PackedVector3Array centers = p_meshlet_data.get("centers", PackedVector3Array());
	PackedFloat32Array radii = p_meshlet_data.get("radii", PackedFloat32Array());
	PackedFloat32Array errors = p_meshlet_data.get("errors", PackedFloat32Array());

	int count = centers.size();
	float tan_half_fov = std::tan(Math::deg_to_rad(CLAMP(p_fov_deg, 15.0f, 140.0f) * 0.5f));
	float proj_scale = MAX(64.0f, p_viewport_height_px) / MAX(0.01f, 2.0f * tan_half_fov);

	PackedInt32Array lod0;
	PackedInt32Array lod1;
	PackedInt32Array lod2;
	int culled = 0;

	for (int i = 0; i < count; i++) {
		float dist = MAX(0.1f, float(p_camera_pos.distance_to(centers[i])) - radii[i]);
		float screen_radius_px = (radii[i] / dist) * proj_scale;
		if (screen_radius_px < 0.75f) {
			culled++;
			continue;
		}
		float screen_error_px = (errors[i] / dist) * proj_scale;
		if (screen_error_px >= p_max_pixel_error) {
			lod0.push_back(i);
		} else if (screen_error_px >= p_max_pixel_error * 0.35f) {
			lod1.push_back(i);
		} else {
			lod2.push_back(i);
		}
	}

	out["total_meshlets"] = count;
	out["visible_meshlets"] = lod0.size() + lod1.size() + lod2.size();
	out["culled_meshlets"] = culled;
	out["lod0_indices"] = lod0;
	out["lod1_indices"] = lod1;
	out["lod2_indices"] = lod2;
	out["dominant_lod"] = (!lod0.is_empty()) ? 0 : ((!lod1.is_empty()) ? 1 : 2);
	return out;
}

void HybridMeshletBuilder::_bind_methods() {
	ClassDB::bind_static_method("HybridMeshletBuilder", D_METHOD("build_meshlets", "mesh", "max_triangles_per_meshlet"), &HybridMeshletBuilder::build_meshlets, DEFVAL(64));
	ClassDB::bind_static_method("HybridMeshletBuilder", D_METHOD("select_visible_meshlets", "meshlet_data", "camera_pos", "fov_deg", "viewport_height_px", "max_pixel_error"), &HybridMeshletBuilder::select_visible_meshlets, DEFVAL(70.0f), DEFVAL(1080.0f), DEFVAL(1.5f));
}

// ======================== HybridMeshletInstance3D ========================

void HybridMeshletInstance3D::_rebuild_clusters() {
	if (source_mesh.is_null()) {
		meshlet_data.clear();
		return;
	}
	meshlet_data = HybridMeshletBuilder::build_meshlets(source_mesh, max_triangles_per_meshlet);
	if (is_inside_tree()) {
		if (!cluster_renderer) {
			cluster_renderer = memnew(MeshInstance3D);
			cluster_renderer->set_name("_MeshletClusterMesh");
			add_child(cluster_renderer);
		}
		cluster_renderer->set_mesh(source_mesh);
	}
}

void HybridMeshletInstance3D::set_source_mesh(const Ref<Mesh> &p_mesh) {
	source_mesh = p_mesh;
	_rebuild_clusters();
}

void HybridMeshletInstance3D::set_max_triangles_per_meshlet(int p_tris) {
	max_triangles_per_meshlet = CLAMP(p_tris, 16, 128);
	_rebuild_clusters();
}

void HybridMeshletInstance3D::set_max_pixel_error(float p_px) {
	max_pixel_error = CLAMP(p_px, 0.25f, 16.0f);
}

Dictionary HybridMeshletInstance3D::update_lod_for_camera_pos(const Vector3 &p_camera_pos, float p_fov_deg, float p_viewport_height_px) {
	Vector3 local_cam = is_inside_tree() ? to_local(p_camera_pos) : p_camera_pos;
	Dictionary sel = HybridMeshletBuilder::select_visible_meshlets(meshlet_data, local_cam, p_fov_deg, p_viewport_height_px, max_pixel_error);
	last_visible_meshlets = int(sel.get("visible_meshlets", 0));
	last_culled_meshlets = int(sel.get("culled_meshlets", 0));
	last_active_lod = int(sel.get("dominant_lod", 0));
	if (cluster_renderer) {
		cluster_renderer->set_visible(last_visible_meshlets > 0);
		cluster_renderer->set_lod_bias(last_active_lod == 0 ? 1.0f : (last_active_lod == 1 ? 0.65f : 0.35f));
	}
	return sel;
}

Dictionary HybridMeshletInstance3D::get_meshlet_stats() const {
	Dictionary d;
	d["triangle_count"] = int(meshlet_data.get("triangle_count", 0));
	d["meshlet_count"] = int(meshlet_data.get("meshlet_count", 0));
	d["visible_meshlets"] = last_visible_meshlets;
	d["culled_meshlets"] = last_culled_meshlets;
	d["active_lod"] = last_active_lod;
	return d;
}

void HybridMeshletInstance3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (source_mesh.is_valid()) {
				_rebuild_clusters();
			}
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (!auto_update_lod || meshlet_data.is_empty()) {
				return;
			}
			if (Viewport *vp = get_viewport()) {
				if (Camera3D *cam = vp->get_camera_3d()) {
					update_lod_for_camera_pos(cam->get_global_position(), cam->get_fov(), float(MAX(1, vp->get_visible_rect().size.y)));
				}
			}
		} break;
	}
}

void HybridMeshletInstance3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_source_mesh", "mesh"), &HybridMeshletInstance3D::set_source_mesh);
	ClassDB::bind_method(D_METHOD("get_source_mesh"), &HybridMeshletInstance3D::get_source_mesh);
	ClassDB::bind_method(D_METHOD("set_max_triangles_per_meshlet", "tris"), &HybridMeshletInstance3D::set_max_triangles_per_meshlet);
	ClassDB::bind_method(D_METHOD("get_max_triangles_per_meshlet"), &HybridMeshletInstance3D::get_max_triangles_per_meshlet);
	ClassDB::bind_method(D_METHOD("set_max_pixel_error", "px"), &HybridMeshletInstance3D::set_max_pixel_error);
	ClassDB::bind_method(D_METHOD("get_max_pixel_error"), &HybridMeshletInstance3D::get_max_pixel_error);
	ClassDB::bind_method(D_METHOD("set_auto_update_lod", "enabled"), &HybridMeshletInstance3D::set_auto_update_lod);
	ClassDB::bind_method(D_METHOD("is_auto_update_lod"), &HybridMeshletInstance3D::is_auto_update_lod);
	ClassDB::bind_method(D_METHOD("update_lod_for_camera_pos", "camera_pos", "fov_deg", "viewport_height_px"), &HybridMeshletInstance3D::update_lod_for_camera_pos, DEFVAL(70.0f), DEFVAL(1080.0f));
	ClassDB::bind_method(D_METHOD("get_meshlet_stats"), &HybridMeshletInstance3D::get_meshlet_stats);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "source_mesh", PROPERTY_HINT_RESOURCE_TYPE, "Mesh"), "set_source_mesh", "get_source_mesh");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_triangles_per_meshlet", PROPERTY_HINT_RANGE, "16,128,16"), "set_max_triangles_per_meshlet", "get_max_triangles_per_meshlet");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_pixel_error", PROPERTY_HINT_RANGE, "0.25,16.0,0.25"), "set_max_pixel_error", "get_max_pixel_error");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_update_lod"), "set_auto_update_lod", "is_auto_update_lod");
}

#endif // _3D_DISABLED
