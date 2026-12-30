/**************************************************************************/
/*  hybrid_terrain_3d.h                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/io/image.h"
#include "core/templates/local_vector.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"

class CollisionShape3D;
class HeightMapShape3D;
class MeshInstance3D;
class StaticBody3D;

class HybridTerrain3D : public Node3D {
	GDCLASS(HybridTerrain3D, Node3D);

public:
	static constexpr int MAX_LAYERS = 16;
	static constexpr int MAX_VIRTUAL_LAYERS = 64;
	static constexpr int LOD_COUNT = 3;

private:
	struct TerrainChunk {
		int cx = 0;
		int cz = 0;
		int current_lod = 0;
		bool dirty_mesh = true;
		bool dirty_collision = true;
		MeshInstance3D *mesh_instance = nullptr;
		Ref<ArrayMesh> lod_meshes[LOD_COUNT];
		StaticBody3D *static_body = nullptr;
		CollisionShape3D *collision_shape = nullptr;
		Ref<HeightMapShape3D> heightmap_shape;
		Vector3 center_local;
	};

	int chunks_x = 4;
	int chunks_z = 4;
	real_t chunk_world_size = 64.0;
	int chunk_resolution = 33; // Vertices per chunk side (must be 2^k + 1, e.g. 17, 33, 65).
	real_t height_scale = 48.0;
	bool collision_enabled = true;
	uint32_t collision_layer = 1;
	uint32_t collision_mask = 1;
	float lod1_distance = 120.0f;
	float lod2_distance = 260.0f;
	float triplanar_slope_start = 0.52f;
	float triplanar_slope_end = 0.78f;
	int rock_layer_index = 2;
	float uv_scale = 0.12f;

	// Weather coupling (driven by HybridSkyWeather3D or user code).
	float wetness = 0.0f;
	float snow_amount = 0.0f;

	// Global grid dimensions: grid_w = chunks_x * (chunk_resolution - 1) + 1.
	int grid_w = 0;
	int grid_d = 0;
	Vector<float> heights;
	Vector<uint8_t> holes; // 0 = solid, 1 = hole (cave/tunnel opening).
	Vector<uint8_t> splat_weights[4]; // 4 RGBA8 buffers = 16 smooth blendable layers.

	// 16 material layer definitions.
	Color layer_colors[MAX_LAYERS];
	float layer_roughness[MAX_LAYERS];
	Ref<Texture2D> layer_textures[MAX_LAYERS];
	bool splat_dirty = true;
	bool layer_textures_dirty = false;

	Ref<Image> splat_images[4];
	Ref<ImageTexture> splat_textures[4];
	Ref<ImageTextureLayered> albedo_texture_array;
	Ref<Shader> terrain_shader;
	Ref<ShaderMaterial> terrain_material;

	LocalVector<TerrainChunk> chunks;
	bool initialized = false;

	// T011: GPU Clipmap rings with geomorphing.
	bool clipmap_enabled = false;
	int clipmap_rings = 4;
	float geomorph_blend_width = 0.25f;
	Ref<ImageTexture> gpu_heightmap_texture;
	Ref<Shader> clipmap_shader;
	Ref<ShaderMaterial> clipmap_material;
	LocalVector<MeshInstance3D *> clipmap_ring_nodes;
	int clipmap_total_vertices = 0;

	// T013: Virtual Splatmap 64-layer palette + baked tile cache.
	Color virtual_layer_colors[MAX_VIRTUAL_LAYERS] = {};
	float virtual_layer_roughness[MAX_VIRTUAL_LAYERS] = {};
	HashMap<Vector2i, Ref<ImageTexture>> virtual_splat_cache;

	void _clear_clipmap_nodes();
	void _upload_gpu_heightmap();

	void _init_default_layers();
	void _allocate_grid();
	void _ensure_shader_and_material();
	void _upload_splat_textures();
	void _sync_material_uniforms();
	void _clear_chunk_nodes();
	void _ensure_chunk_nodes();
	Ref<ArrayMesh> _build_chunk_lod_mesh(int p_cx, int p_cz, int p_lod) const;
	void _rebuild_chunk(TerrainChunk &r_chunk);
	void _update_chunk_lods();

	_FORCE_INLINE_ int _grid_index(int p_gx, int p_gz) const {
		return p_gz * grid_w + p_gx;
	}
	float _sample_height_grid(int p_gx, int p_gz) const;
	Vector3 _compute_normal_grid(int p_gx, int p_gz) const;
	Vector2 _world_to_grid_f(const Vector3 &p_world_pos) const;
	void _mark_chunks_dirty_in_grid_rect(int p_min_x, int p_min_z, int p_max_x, int p_max_z);
	void _on_floating_origin_shifted(const Vector3 &p_delta);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_chunks_x(int p_count);
	int get_chunks_x() const { return chunks_x; }

	void set_chunks_z(int p_count);
	int get_chunks_z() const { return chunks_z; }

	void set_chunk_world_size(real_t p_size);
	real_t get_chunk_world_size() const { return chunk_world_size; }

	void set_chunk_resolution(int p_res);
	int get_chunk_resolution() const { return chunk_resolution; }

	void set_height_scale(real_t p_scale);
	real_t get_height_scale() const { return height_scale; }

	void set_collision_enabled(bool p_enabled);
	bool is_collision_enabled() const { return collision_enabled; }

	void set_collision_layer(uint32_t p_layer);
	uint32_t get_collision_layer() const { return collision_layer; }

	void set_collision_mask(uint32_t p_mask);
	uint32_t get_collision_mask() const { return collision_mask; }

	void set_lod1_distance(float p_dist);
	float get_lod1_distance() const { return lod1_distance; }

	void set_lod2_distance(float p_dist);
	float get_lod2_distance() const { return lod2_distance; }

	void set_wetness(float p_wetness);
	float get_wetness() const { return wetness; }

	void set_snow_amount(float p_snow);
	float get_snow_amount() const { return snow_amount; }

	void set_uv_scale(float p_scale);
	float get_uv_scale() const { return uv_scale; }

	// Layer configuration (up to 16 layers).
	void set_layer_color(int p_layer, const Color &p_color);
	Color get_layer_color(int p_layer) const;
	void set_layer_roughness(int p_layer, float p_roughness);
	float get_layer_roughness(int p_layer) const;
	void set_layer_texture(int p_layer, const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_layer_texture(int p_layer) const;

	// Generation & Import.
	void generate_procedural_terrain(int p_seed = 42, float p_amplitude = 26.0f, float p_frequency = 0.012f);
	void import_heightmap_image(const Ref<Image> &p_image, float p_height_scale = 48.0f);

	// Real-time / Editor Sculpting, Painting & Holes.
	void sculpt_raise_lower(const Vector3 &p_world_pos, float p_radius, float p_strength, float p_falloff = 0.5f);
	void sculpt_smooth(const Vector3 &p_world_pos, float p_radius, float p_strength = 0.5f);
	void sculpt_flatten(const Vector3 &p_world_pos, float p_radius, float p_target_height, float p_strength = 0.75f);
	void paint_layer(const Vector3 &p_world_pos, float p_radius, int p_layer_index, float p_strength = 0.8f);
	void set_hole(const Vector3 &p_world_pos, float p_radius, bool p_is_hole);

	// Queries & Rebuild.
	float get_height_at(const Vector3 &p_world_pos) const;
	Vector3 get_normal_at(const Vector3 &p_world_pos) const;
	bool is_hole_at(const Vector3 &p_world_pos) const;
	AABB get_world_bounds() const;
	int get_chunk_count() const { return int(chunks.size()); }
	Ref<ShaderMaterial> get_terrain_material() const { return terrain_material; }

	void rebuild_dirty_chunks();
	void rebuild_all_chunks();

	// T011: GPU Clipmap with Geomorphing.
	void set_clipmap_enabled(bool p_enabled);
	bool is_clipmap_enabled() const { return clipmap_enabled; }
	void set_clipmap_rings(int p_rings);
	int get_clipmap_rings() const { return clipmap_rings; }
	void rebuild_clipmap_rings();
	Dictionary get_clipmap_stats() const;

	// T013: Virtual Splatmap 64-layer palette & tile baking.
	void set_virtual_layer(int p_layer, const Color &p_color, float p_roughness = 0.8f);
	Color get_virtual_layer_color(int p_layer) const;
	Ref<ImageTexture> bake_virtual_splat_tile(int p_cx, int p_cz, int p_tile_res = 64);
	int get_virtual_splat_cache_count() const { return virtual_splat_cache.size(); }

	// T015/T016: Heightmap array access & Zstd compressed chunk persistence.
	Vector2i get_grid_dimensions() const { return Vector2i(grid_w, grid_d); }
	PackedFloat32Array export_heights_array() const;
	void import_heights_array(const PackedFloat32Array &p_heights);
	Dictionary save_compressed_terrain_chunk(const String &p_path) const;
	bool load_compressed_terrain_chunk(const String &p_path);

	HybridTerrain3D();
	~HybridTerrain3D();
};

#endif // _3D_DISABLED
