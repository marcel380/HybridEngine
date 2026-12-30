/**************************************************************************/
/*  hybrid_world_blueprint.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/io/image.h"
#include "core/io/resource.h"
#include "core/templates/hash_map.h"
#include "core/variant/dictionary.h"
#include "core/variant/typed_array.h"

// HybridWorldStudio Phase 1 MVP: Master non-destructive open-world blueprint with Macro-Biome map & dirty chunk hashes.
class HybridWorldBlueprint : public Resource {
	GDCLASS(HybridWorldBlueprint, Resource);

private:
	int world_size_meters = 4096; // 2048, 4096, 8192, or 16384 m.
	int chunk_size_meters = 128;  // 128 or 256 m.
	float sea_level = 0.0f;
	int world_seed = 4242;
	int biome_map_resolution = 256;

	Ref<Image> macro_biome_map; // FORMAT_R8: byte value = biome ID (0..15).
	HashMap<Vector2i, uint64_t> baked_chunk_hashes;

	void _ensure_biome_map();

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

	HybridWorldBlueprint();
};
