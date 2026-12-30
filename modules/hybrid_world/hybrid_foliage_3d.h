/**************************************************************************/
/*  hybrid_foliage_3d.h                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/hash_map.h"
#include "core/variant/typed_array.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/multimesh.h"
#include "scene/resources/shader.h"

class HybridTerrain3D;
class MultiMeshInstance3D;

class HybridFoliage3D : public Node3D {
	GDCLASS(HybridFoliage3D, Node3D);

public:
	static constexpr int MAX_INTERACTORS = 16;

private:
	struct FoliageItem {
		Transform3D transform;
		Color color = Color(1, 1, 1, 1);
		Color custom_data = Color(0, 1, 0, 1);
	};

	struct FoliageCell {
		Vector2i coord;
		Vector<FoliageItem> items;
		AABB bounds_local;
		MultiMeshInstance3D *mmi = nullptr;
		Ref<MultiMesh> multimesh;
		bool dirty = true;
	};

	struct InteractorRef {
		ObjectID node_id;
		float radius = 1.6f;
	};

	Ref<Mesh> foliage_mesh;
	real_t cell_size = 32.0;
	float cull_distance = 180.0f;
	float lod_distance = 75.0f;
	float fade_margin = 20.0f;
	bool cast_shadows = false;

	// Wind & weather parameters.
	Vector2 wind_direction = Vector2(0.85f, 0.52f);
	float wind_strength = 0.65f;
	float wind_frequency = 1.8f;
	float bend_strength = 1.15f;
	Color base_color = Color(0.16f, 0.34f, 0.11f);
	Color tip_color = Color(0.42f, 0.62f, 0.22f);
	float wetness = 0.0f;
	float snow_amount = 0.0f;

	Ref<Shader> foliage_shader;
	Ref<ShaderMaterial> foliage_material;
	Ref<ArrayMesh> default_grass_mesh;

	HashMap<Vector2i, FoliageCell> cells;
	Vector<InteractorRef> registered_interactors;
	PackedVector4Array manual_interactors;
	PackedVector4Array gpu_interactors;
	int total_instances = 0;
	int visible_cells = 0;
	double foliage_time = 0.0;
	bool last_scatter_used_gpu = false;
	double last_scatter_ms = 0.0;

	void _ensure_default_mesh_and_material();
	void _sync_material_uniforms();
	void _upload_interactors();
	void _rebuild_cell(FoliageCell &r_cell);
	void _update_cell_culling_and_lod();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_foliage_mesh(const Ref<Mesh> &p_mesh);
	Ref<Mesh> get_foliage_mesh() const { return foliage_mesh; }

	void set_cell_size(real_t p_size);
	real_t get_cell_size() const { return cell_size; }

	void set_cull_distance(float p_dist);
	float get_cull_distance() const { return cull_distance; }

	void set_lod_distance(float p_dist);
	float get_lod_distance() const { return lod_distance; }

	void set_fade_margin(float p_margin);
	float get_fade_margin() const { return fade_margin; }

	void set_cast_shadows(bool p_cast);
	bool is_casting_shadows() const { return cast_shadows; }

	void set_wind_direction(const Vector2 &p_dir);
	Vector2 get_wind_direction() const { return wind_direction; }

	void set_wind_strength(float p_strength);
	float get_wind_strength() const { return wind_strength; }

	void set_wind_frequency(float p_freq);
	float get_wind_frequency() const { return wind_frequency; }

	void set_bend_strength(float p_strength);
	float get_bend_strength() const { return bend_strength; }

	void set_base_color(const Color &p_color);
	Color get_base_color() const { return base_color; }

	void set_tip_color(const Color &p_color);
	Color get_tip_color() const { return tip_color; }

	void set_wetness(float p_wetness);
	float get_wetness() const { return wetness; }

	void set_snow_amount(float p_snow);
	float get_snow_amount() const { return snow_amount; }

	void add_instance(const Transform3D &p_transform, const Color &p_color = Color(1, 1, 1, 1));
	void add_instances_bulk(const TypedArray<Transform3D> &p_transforms);
	int scatter_on_terrain(HybridTerrain3D *p_terrain, int p_count = 10000, int p_seed = 1337, float p_max_slope_deg = 32.0f, float p_min_height = -1000.0f, float p_max_height = 1000.0f, const Vector2 &p_scale_range = Vector2(0.75f, 1.35f));
	// T014: 100% GPU Compute Foliage Scatter around camera evaluating height, slope, biome mask, and distance.
	Dictionary scatter_compute_around_camera(HybridTerrain3D *p_terrain, const Vector3 &p_camera_pos, float p_radius = 45.0f, int p_candidate_count = 4096, float p_max_slope_deg = 34.0f, int p_seed = 2026);
	Dictionary get_compute_scatter_stats() const;
	void clear_instances();
	void rebuild_cells();

	void register_interactor(Node3D *p_node, float p_radius = 1.6f);
	void unregister_interactor(Node3D *p_node);
	void set_interactors(const PackedVector4Array &p_interactors);
	PackedVector4Array get_active_interactors() const { return gpu_interactors; }

	int get_total_instance_count() const { return total_instances; }
	int get_cell_count() const { return cells.size(); }
	int get_visible_cell_count() const { return visible_cells; }
	Ref<ShaderMaterial> get_foliage_material() const { return foliage_material; }

	HybridFoliage3D();
	~HybridFoliage3D();
};

#endif // _3D_DISABLED
