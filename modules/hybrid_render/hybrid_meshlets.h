/**************************************************************************/
/*  hybrid_meshlets.h                                                     */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/ref_counted.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/mesh.h"

class MeshInstance3D;

// T002: Lightweight Virtual Geometry / Meshlet Builder (64-128 tri clusters + screen-space error LOD, RX 580 compatible).
class HybridMeshletBuilder : public RefCounted {
	GDCLASS(HybridMeshletBuilder, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary build_meshlets(const Ref<Mesh> &p_mesh, int p_max_triangles_per_meshlet = 64);
	static Dictionary select_visible_meshlets(
			const Dictionary &p_meshlet_data,
			const Vector3 &p_camera_pos,
			float p_fov_deg = 70.0f,
			float p_viewport_height_px = 1080.0f,
			float p_max_pixel_error = 1.5f);

	HybridMeshletBuilder() = default;
};

// T002: Runtime Meshlet Instance rendering clustered multi-surface LODs dynamically selected by projected screen error.
class HybridMeshletInstance3D : public Node3D {
	GDCLASS(HybridMeshletInstance3D, Node3D);

private:
	Ref<Mesh> source_mesh;
	int max_triangles_per_meshlet = 64;
	float max_pixel_error = 1.5f;
	bool auto_update_lod = true;

	Dictionary meshlet_data;
	MeshInstance3D *cluster_renderer = nullptr;
	int last_visible_meshlets = 0;
	int last_culled_meshlets = 0;
	int last_active_lod = 0;

	void _rebuild_clusters();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_source_mesh(const Ref<Mesh> &p_mesh);
	Ref<Mesh> get_source_mesh() const { return source_mesh; }

	void set_max_triangles_per_meshlet(int p_tris);
	int get_max_triangles_per_meshlet() const { return max_triangles_per_meshlet; }

	void set_max_pixel_error(float p_px);
	float get_max_pixel_error() const { return max_pixel_error; }

	void set_auto_update_lod(bool p_enable) { auto_update_lod = p_enable; }
	bool is_auto_update_lod() const { return auto_update_lod; }

	Dictionary update_lod_for_camera_pos(const Vector3 &p_camera_pos, float p_fov_deg = 70.0f, float p_viewport_height_px = 1080.0f);
	Dictionary get_meshlet_stats() const;

	HybridMeshletInstance3D() = default;
};

#endif // _3D_DISABLED
