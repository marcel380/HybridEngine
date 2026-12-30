/**************************************************************************/
/*  hybrid_nav_streamer_3d.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/hash_map.h"
#include "core/variant/typed_array.h"
#include "scene/3d/node_3d.h"

#ifndef NAVIGATION_3D_DISABLED
#include "scene/resources/3d/navigation_mesh_source_geometry_data_3d.h"
#include "scene/resources/navigation_mesh.h"
class NavigationRegion3D;
#endif

class HybridNavStreamer3D : public Node3D {
	GDCLASS(HybridNavStreamer3D, Node3D);

private:
#ifndef NAVIGATION_3D_DISABLED
	struct NavChunk {
		Vector3i coord;
		NavigationRegion3D *region = nullptr;
		Ref<NavigationMesh> navmesh;
		Ref<NavigationMeshSourceGeometryData3D> source_geo;
		bool baking = false;
		bool ready = false;
	};
	HashMap<Vector3i, NavChunk> nav_chunks;
	HashMap<Vector3i, Ref<NavigationMesh>> prebaked_navmeshes;
#endif

	bool enabled = true;
	real_t chunk_size = 64.0;
	int active_radius_chunks = 1;
	float agent_radius = 0.5f;
	float agent_height = 1.8f;
	float agent_max_slope = 45.0f;
	int max_concurrent_bakes = 2;
	NodePath target_path;
	NodePath source_geometry_root_path;

	Node3D *_resolve_target() const;
	Node *_resolve_geometry_root() const;
	void _on_chunk_bake_finished(const Vector3i &p_coord);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	void set_chunk_size(real_t p_size);
	real_t get_chunk_size() const { return chunk_size; }

	void set_active_radius_chunks(int p_radius);
	int get_active_radius_chunks() const { return active_radius_chunks; }

	void set_agent_radius(float p_radius);
	float get_agent_radius() const { return agent_radius; }

	void set_agent_height(float p_height);
	float get_agent_height() const { return agent_height; }

	void set_agent_max_slope(float p_deg);
	float get_agent_max_slope() const { return agent_max_slope; }

	void set_max_concurrent_bakes(int p_max);
	int get_max_concurrent_bakes() const { return max_concurrent_bakes; }

	void set_target_path(const NodePath &p_path);
	NodePath get_target_path() const { return target_path; }

	void set_source_geometry_root_path(const NodePath &p_path);
	NodePath get_source_geometry_root_path() const { return source_geometry_root_path; }

#ifndef NAVIGATION_3D_DISABLED
	void register_prebaked_navmesh(const Vector3i &p_coord, const Ref<NavigationMesh> &p_mesh);
#endif
	void update_nav_chunks();
	int get_active_region_count() const;
	int get_baking_count() const;
	void clear_regions();

	HybridNavStreamer3D() = default;
	~HybridNavStreamer3D();
};

#endif // _3D_DISABLED
