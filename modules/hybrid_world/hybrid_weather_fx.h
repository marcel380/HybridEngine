/**************************************************************************/
/*  hybrid_weather_fx.h                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/vector.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/image_texture.h"

class ShaderMaterial;

// T023: Lightweight top-down orthographic weather occlusion depth map centered on the player/camera.
// Guarantees 0% rain or snow penetrating roofs, bridges, or cave ceilings.
class HybridWeatherOcclusion : public Node3D {
	GDCLASS(HybridWeatherOcclusion, Node3D);

private:
	bool enabled = true;
	float coverage_size = 64.0f;
	int map_resolution = 64;
	float max_height = 80.0f;
	float min_height = -20.0f;
	uint32_t collision_mask = 1;
	bool scan_visual_meshes = true;
	bool use_physics_raycasts = true;
	bool auto_follow_camera = true;
	int update_interval_frames = 2;
	float shelter_margin = 0.15f;

	Vector2 map_center_xz;
	Vector<float> roof_heights;
	Ref<Image> height_image;
	Ref<ImageTexture> height_texture;
	bool global_params_ready = false;
	int frame_counter = 0;
	int sheltered_cell_count = 0;
	double last_update_ms = 0.0;

	void _ensure_buffers();
	void _ensure_global_params();
	void _rasterize_visual_aabbs(Node *p_root, float p_half_size, float p_cell_size);
	void _upload_texture();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	void set_coverage_size(float p_size);
	float get_coverage_size() const { return coverage_size; }

	void set_map_resolution(int p_res);
	int get_map_resolution() const { return map_resolution; }

	void set_max_height(float p_height);
	float get_max_height() const { return max_height; }

	void set_min_height(float p_height);
	float get_min_height() const { return min_height; }

	void set_collision_mask(uint32_t p_mask);
	uint32_t get_collision_mask() const { return collision_mask; }

	void set_scan_visual_meshes(bool p_scan);
	bool is_scanning_visual_meshes() const { return scan_visual_meshes; }

	void set_use_physics_raycasts(bool p_use);
	bool is_using_physics_raycasts() const { return use_physics_raycasts; }

	void set_auto_follow_camera(bool p_follow);
	bool is_auto_following_camera() const { return auto_follow_camera; }

	void set_update_interval_frames(int p_frames);
	int get_update_interval_frames() const { return update_interval_frames; }

	void update_occlusion_map(const Vector3 &p_center);
	float get_roof_height_at(const Vector3 &p_world_pos) const;
	float get_occlusion_at(const Vector3 &p_world_pos) const;
	bool is_point_sheltered(const Vector3 &p_world_pos) const;
	Ref<ImageTexture> get_height_map_texture() const { return height_texture; }
	Vector2 get_map_center_xz() const { return map_center_xz; }
	Dictionary get_stats() const;
	static String get_occluded_precipitation_shader_code();

	HybridWeatherOcclusion();
};

// T024: Sliding player-centered surface weather FX render-target (persistent snow/mud ruts & raindrop puddle ripples).
class HybridSurfaceWeatherFX : public Node3D {
	GDCLASS(HybridSurfaceWeatherFX, Node3D);

private:
	static constexpr int MAX_PUDDLE_RIPPLES = 48;

	struct PuddleRipple {
		Vector2 world_xz;
		float age = 0.0f;
		float max_age = 1.6f;
		float strength = 0.0f;
		float max_radius = 1.2f;
		bool active = false;
	};

	bool enabled = true;
	int resolution = 128;
	float area_size = 32.0f;
	float snow_refill_rate = 0.03f;
	float puddle_dry_rate = 0.02f;
	bool auto_follow_camera = true;

	Vector2 center_xz;
	bool center_initialized = false;
	Vector<float> snow_ruts;
	Vector<float> puddle_wetness;
	PuddleRipple ripples[MAX_PUDDLE_RIPPLES];
	int ripple_cursor = 0;
	uint32_t rng_state = 0x51a7c3d1u;

	Ref<Image> fx_image;
	Ref<ImageTexture> fx_texture;
	bool dirty = true;
	double last_update_ms = 0.0;

	void _ensure_buffers();
	float _rand01();
	void _rebuild_texture();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	void set_resolution(int p_res);
	int get_resolution() const { return resolution; }

	void set_area_size(float p_size);
	float get_area_size() const { return area_size; }

	void set_snow_refill_rate(float p_rate);
	float get_snow_refill_rate() const { return snow_refill_rate; }

	void set_puddle_dry_rate(float p_rate);
	float get_puddle_dry_rate() const { return puddle_dry_rate; }

	void set_auto_follow_camera(bool p_follow);
	bool is_auto_following_camera() const { return auto_follow_camera; }

	void recenter(const Vector3 &p_world_pos);
	void clear_surface_fx();
	void stamp_footprint(const Vector3 &p_world_pos, float p_radius = 0.38f, float p_depth = 0.9f);
	void stamp_trail_segment(const Vector3 &p_from, const Vector3 &p_to, float p_radius = 0.38f, float p_depth = 0.9f);
	void spawn_puddle_ripple(const Vector3 &p_world_pos, float p_strength = 1.0f, float p_max_radius = 1.35f);
	void step_fx(float p_delta, float p_rain_intensity = 0.0f, float p_snow_intensity = 0.0f, Node *p_weather_occlusion = nullptr);
	Dictionary sample_surface_fx_at(const Vector3 &p_world_pos) const;
	Ref<ImageTexture> get_surface_fx_texture() const { return fx_texture; }
	void apply_to_material(const Ref<ShaderMaterial> &p_material) const;
	Dictionary get_stats() const;

	HybridSurfaceWeatherFX();
};

#endif // _3D_DISABLED
