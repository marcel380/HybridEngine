/**************************************************************************/
/*  hybrid_shore_sdf.h                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/io/image.h"
#include "core/io/resource.h"
#include "core/templates/vector.h"
#include "core/variant/dictionary.h"
#include "scene/resources/image_texture.h"

class Node;

// T026: Automatic 2D Euclidean Signed Distance Field (SDF) of the shoreline baked from
// heightmaps or HybridTerrain3D. Negative = underwater distance to shore, Positive = inland distance.
class HybridShoreSDF : public Resource {
	GDCLASS(HybridShoreSDF, Resource);

private:
	int resolution = 128;
	Vector2 world_size = Vector2(256.0f, 256.0f);
	Vector2 world_origin = Vector2(-128.0f, -128.0f);
	float water_level = 0.0f;
	float max_distance = 64.0f;
	double last_bake_ms = 0.0;

	Vector<float> sdf_meters;
	Ref<Image> sdf_image;
	Ref<ImageTexture> sdf_texture;

	static void _edt_1d(const float *p_f, float *p_d, int p_n);
	static void _compute_edt_2d(const Vector<uint8_t> &p_mask, int p_w, int p_h, Vector<float> &r_dist_cells);
	void _upload_texture();

protected:
	static void _bind_methods();

public:
	bool bake_from_heightmap(const Ref<Image> &p_heightmap, const Vector2 &p_world_size, const Vector2 &p_world_origin, float p_water_level = 0.0f, float p_height_scale = 1.0f, float p_height_offset = 0.0f, int p_sdf_resolution = 128);
	bool bake_from_terrain(Node *p_terrain_node, float p_water_level = 0.0f, int p_sdf_resolution = 128);
	void bake_procedural_coast(const Vector2 &p_world_size, const Vector2 &p_world_origin, float p_coast_x = 0.0f, int p_sdf_resolution = 128);

	float get_signed_distance_at(const Vector3 &p_world_pos) const;
	float get_wave_attenuation_at(const Vector3 &p_world_pos, float p_damping_distance = 18.0f) const;
	float get_wet_sand_factor_at(const Vector3 &p_world_pos, float p_wet_band_m = 4.0f) const;

	Ref<ImageTexture> get_sdf_texture() const { return sdf_texture; }
	Vector2 get_world_size() const { return world_size; }
	Vector2 get_world_origin() const { return world_origin; }
	int get_resolution() const { return resolution; }
	float get_water_level() const { return water_level; }
	bool is_baked() const { return !sdf_meters.is_empty(); }
	Dictionary get_stats() const;

	HybridShoreSDF() = default;
};

#endif // _3D_DISABLED
