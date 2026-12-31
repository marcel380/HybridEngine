/**************************************************************************/
/*  hybrid_gi_reflections.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/vector.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/environment.h"
#include "scene/resources/image_texture.h"

class HybridLightLODManager;
class Light3D;
class ReflectionProbe;
class WorldEnvironment;

// T028: Software Dynamic Diffuse Global Illumination (DDGI) probe volume with Chebyshev visibility.
// Runs 100% in software/compute without VK_KHR_ray_query (RX 580 Polaris friendly).
class HybridSoftwareDDGI : public Node3D {
	GDCLASS(HybridSoftwareDDGI, Node3D);

private:
	struct ProbeData {
		Vector3 irradiance = Vector3(0.18f, 0.22f, 0.28f);
		float mean_dist = 16.0f;
		float mean_dist_sq = 256.0f;
		float sky_visibility = 1.0f;
		bool initialized = false;
	};

	bool enabled = true;
	Vector3i probe_counts = Vector3i(8, 4, 8);
	Vector3 volume_size = Vector3(64.0f, 16.0f, 64.0f);
	int rays_per_probe = 16;
	int probes_per_frame = 32;
	float max_ray_distance = 24.0f;
	float hysteresis = 0.85f;
	float normal_bias = 0.15f;
	float bounce_intensity = 0.72f;
	uint32_t collision_mask = 1;

	Vector3 sun_direction = Vector3(0.35f, 0.78f, -0.52f);
	Color sun_color = Color(1.0f, 0.94f, 0.84f);
	Color sky_color = Color(0.28f, 0.48f, 0.78f);
	Color ground_albedo = Color(0.22f, 0.26f, 0.18f);
	float sky_energy = 1.0f;
	NodePath sky_weather_path;

	Vector<ProbeData> probes;
	int update_cursor = 0;
	int last_probes_updated = 0;
	double last_update_ms = 0.0;

	Ref<Image> irradiance_image;
	Ref<ImageTexture> irradiance_atlas;
	Ref<Image> visibility_image;
	Ref<ImageTexture> visibility_atlas;

	void _ensure_probes();
	void _sync_from_sky_weather();
	Vector3 _get_probe_world_pos(int p_x, int p_y, int p_z) const;
	void _update_single_probe(int p_index, int p_x, int p_y, int p_z, class PhysicsDirectSpaceState3D *p_space);
	void _upload_atlases();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	void set_probe_counts(const Vector3i &p_counts);
	Vector3i get_probe_counts() const { return probe_counts; }

	void set_volume_size(const Vector3 &p_size);
	Vector3 get_volume_size() const { return volume_size; }

	void set_rays_per_probe(int p_rays);
	int get_rays_per_probe() const { return rays_per_probe; }

	void set_probes_per_frame(int p_count);
	int get_probes_per_frame() const { return probes_per_frame; }

	void set_max_ray_distance(float p_dist);
	float get_max_ray_distance() const { return max_ray_distance; }

	void set_hysteresis(float p_h);
	float get_hysteresis() const { return hysteresis; }

	void set_bounce_intensity(float p_intensity);
	float get_bounce_intensity() const { return bounce_intensity; }

	void set_sky_weather_path(const NodePath &p_path);
	NodePath get_sky_weather_path() const { return sky_weather_path; }

	void set_sky_lighting(const Vector3 &p_sun_dir, const Color &p_sun_color, const Color &p_sky_color, float p_energy = 1.0f);
	void step_update(int p_max_probes = -1);
	void rebuild_all_probes();
	Color sample_irradiance(const Vector3 &p_world_pos, const Vector3 &p_normal = Vector3(0.0f, 1.0f, 0.0f)) const;
	Ref<ImageTexture> get_irradiance_atlas() const { return irradiance_atlas; }
	Ref<ImageTexture> get_visibility_atlas() const { return visibility_atlas; }
	Dictionary get_stats() const;

	HybridSoftwareDDGI();
};

// T029: Hybrid Reflection Blender (SSR + ReflectionProbes + optional Planar Water/Mirror fallback with smooth screen-edge fade).
class HybridReflectionBlender : public Node3D {
	GDCLASS(HybridReflectionBlender, Node3D);

private:
	bool enabled = true;
	bool ssr_enabled = true;
	int ssr_max_steps = 48;
	float edge_fade_margin = 0.18f;
	float ssr_max_roughness = 0.45f;
	bool planar_reflection_enabled = false;
	float planar_plane_y = 0.0f;
	float planar_blend_height_margin = 1.5f;
	NodePath world_environment_path;

	Vector<ObjectID> registered_probes;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	void set_ssr_enabled(bool p_enabled);
	bool is_ssr_enabled() const { return ssr_enabled; }

	void set_ssr_max_steps(int p_steps);
	int get_ssr_max_steps() const { return ssr_max_steps; }

	void set_edge_fade_margin(float p_margin);
	float get_edge_fade_margin() const { return edge_fade_margin; }

	void set_ssr_max_roughness(float p_roughness);
	float get_ssr_max_roughness() const { return ssr_max_roughness; }

	void set_planar_reflection_enabled(bool p_enabled);
	bool is_planar_reflection_enabled() const { return planar_reflection_enabled; }

	void set_planar_plane_y(float p_y);
	float get_planar_plane_y() const { return planar_plane_y; }

	void set_world_environment_path(const NodePath &p_path);
	NodePath get_world_environment_path() const { return world_environment_path; }

	void register_probe(ReflectionProbe *p_probe);
	void clear_probes();
	void apply_to_environment(const Ref<Environment> &p_env) const;
	Dictionary evaluate_blend_weights(const Vector2 &p_screen_uv, float p_roughness, const Vector3 &p_world_pos) const;
	static String get_blend_shader_snippet();
	Dictionary get_stats() const;

	HybridReflectionBlender() = default;
};

// T030: Frustum Volumetric Fog (Froxel) Controller with local light budget integrated with HybridLightLODManager.
class HybridFroxelFogController : public Node3D {
	GDCLASS(HybridFroxelFogController, Node3D);

private:
	bool enabled = true;
	int max_volumetric_lights = 8;
	float froxel_far_clip = 96.0f;
	float base_fog_density = 0.015f;
	float light_scattering_energy = 1.0f;
	float anisotropy = 0.45f;
	float gpu_budget_ms = 1.1f;
	bool temporal_reprojection = true;

	NodePath light_lod_manager_path;
	NodePath world_environment_path;
	Vector<ObjectID> tracked_lights;

	int last_active_froxel_lights = 0;
	double last_update_ms = 0.0;
	float last_estimated_gpu_ms = 0.0f;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	void set_max_volumetric_lights(int p_max);
	int get_max_volumetric_lights() const { return max_volumetric_lights; }

	void set_froxel_far_clip(float p_clip);
	float get_froxel_far_clip() const { return froxel_far_clip; }

	void set_base_fog_density(float p_density);
	float get_base_fog_density() const { return base_fog_density; }

	void set_light_scattering_energy(float p_energy);
	float get_light_scattering_energy() const { return light_scattering_energy; }

	void set_anisotropy(float p_aniso);
	float get_anisotropy() const { return anisotropy; }

	void set_gpu_budget_ms(float p_ms);
	float get_gpu_budget_ms() const { return gpu_budget_ms; }

	void set_temporal_reprojection(bool p_reproj);
	bool is_temporal_reprojection() const { return temporal_reprojection; }

	void set_light_lod_manager_path(const NodePath &p_path);
	NodePath get_light_lod_manager_path() const { return light_lod_manager_path; }

	void set_world_environment_path(const NodePath &p_path);
	NodePath get_world_environment_path() const { return world_environment_path; }

	void register_local_light(Light3D *p_light);
	int collect_local_lights(Node *p_root);
	void clear_local_lights();
	void apply_to_environment(const Ref<Environment> &p_env) const;
	Dictionary update_froxel_lights(const Vector3 &p_camera_pos);
	Dictionary get_stats() const;

	HybridFroxelFogController() = default;
};

#endif // _3D_DISABLED
