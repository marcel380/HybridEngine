/**************************************************************************/
/*  hybrid_world_blueprint.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "hybrid_world_stamps.h"

#include "core/io/image.h"
#include "core/io/resource.h"
#include "core/templates/hash_map.h"
#include "core/variant/dictionary.h"
#include "core/variant/typed_array.h"

class HybridWorldRuleSet;

// HybridWorldStudio Phase 1-3: Master non-destructive open-world blueprint with Macro-Biomes, Stamps, Rivers, Roads, Settlements & Manual Deltas.
class HybridWorldBlueprint : public Resource {
	GDCLASS(HybridWorldBlueprint, Resource);

public:
	struct RiverSplineDef {
		StringName id;
		PackedVector3Array points;
		float width = 10.0f;
		float carve_depth = 3.0f;
		float waterfall_slope_deg = 28.0f;
		bool create_lake_at_end = false;
		float lake_radius = 24.0f;
	};

	struct RoadSplineDef {
		StringName id;
		PackedVector3Array points;
		float width = 7.0f;
		float flatten_shoulder = 4.0f;
		int paint_layer = 5;
		bool exclude_foliage = true;
	};

private:
	int world_size_meters = 4096; // 2048, 4096, 8192, or 16384 m.
	int chunk_size_meters = 128;  // 128 or 256 m.
	float sea_level = 0.0f;
	int world_seed = 4242;
	int biome_map_resolution = 256;
	bool erosion_enabled = false;
	int erosion_iterations = 10;

	Ref<Image> macro_biome_map; // FORMAT_R8: byte value = biome ID (0..15).
	HashMap<Vector2i, uint64_t> baked_chunk_hashes;

	Vector<Ref<HybridTerrainStamp>> terrain_stamps;
	Vector<Ref<HybridSettlementStamp>> settlements;
	Vector<RiverSplineDef> rivers;
	Vector<RoadSplineDef> roads;
	Ref<HybridWorldManualDelta> manual_delta;

	void _ensure_biome_map();
	void _ensure_manual_delta();
	static double _dist_to_polyline_xz(double p_wx, double p_wz, const PackedVector3Array &p_pts, float *r_interp_y = nullptr);

protected:
	static void _bind_methods();

public:
	void configure_world(int p_world_size_meters, int p_chunk_size_meters = 128, int p_seed = 4242, float p_sea_level = 0.0f);

	void set_world_size_meters(int p_size);
	int get_world_size_meters() const { return world_size_meters; }

	void set_chunk_size_meters(int p_size);
	int get_chunk_size_meters() const { return chunk_size_meters; }

	void set_sea_level(float p_level) { sea_level = p_level; }
	float get_sea_level() const { return sea_level; }

	void set_world_seed(int p_seed);
	int get_world_seed() const { return world_seed; }

	Vector2i get_chunk_grid_dims() const;
	int get_total_chunk_count() const;

	Ref<Image> get_macro_biome_map();
	void paint_biome_circle(const Vector2 &p_uv_center, float p_uv_radius, int p_biome_id);
	void paint_biome_chunk(const Vector2i &p_chunk_coord, int p_biome_id);
	int get_biome_at_uv(const Vector2 &p_uv) const;
	int get_biome_at_world(const Vector2 &p_world_xz) const;

	uint64_t compute_chunk_hash(const Vector2i &p_chunk_coord) const;
	bool is_chunk_dirty(const Vector2i &p_chunk_coord) const;
	TypedArray<Vector2i> get_dirty_chunks() const;
	void mark_chunk_clean(const Vector2i &p_chunk_coord, uint64_t p_hash);
	void mark_chunk_dirty(const Vector2i &p_chunk_coord);
	void invalidate_all_chunks();
	Dictionary get_summary() const;

	// Phase 2 & 3: Non-destructive stamps, rivers, roads, settlements, GPU erosion, and Layer 6 protected manual edits.
	void add_terrain_stamp(const Ref<HybridTerrainStamp> &p_stamp);
	bool remove_terrain_stamp(int p_index);
	int get_terrain_stamp_count() const { return terrain_stamps.size(); }
	Ref<HybridTerrainStamp> get_terrain_stamp(int p_index) const;

	void add_river_spline(const StringName &p_id, const PackedVector3Array &p_points, float p_width = 10.0f, float p_carve_depth = 3.0f, float p_waterfall_slope_deg = 28.0f, bool p_create_lake_at_end = false, float p_lake_radius = 24.0f);
	int get_river_count() const { return rivers.size(); }
	Array get_rivers() const;
	Array detect_waterfalls() const;

	void add_road_spline(const StringName &p_id, const PackedVector3Array &p_points, float p_width = 7.0f, float p_flatten_shoulder = 4.0f, bool p_exclude_foliage = true);
	int get_road_count() const { return roads.size(); }
	Array get_roads() const;
	bool is_point_on_road(const Vector2 &p_world_xz, float p_extra_margin = 0.0f) const;

	void add_settlement_stamp(const Ref<HybridSettlementStamp> &p_settlement);
	int get_settlement_count() const { return settlements.size(); }
	Ref<HybridSettlementStamp> get_settlement_stamp(int p_index) const;
	PackedVector3Array build_settlement_connector_road(int p_settlement_index) const;

	Ref<HybridWorldManualDelta> get_manual_delta();
	void set_erosion_enabled(bool p_enabled);
	bool is_erosion_enabled() const { return erosion_enabled; }
	void set_erosion_iterations(int p_iters) { erosion_iterations = CLAMP(p_iters, 1, 64); }
	int get_erosion_iterations() const { return erosion_iterations; }

	float evaluate_composite_height(double p_wx, double p_wz, float p_base_biome_height) const;

	HybridWorldBlueprint();
};
