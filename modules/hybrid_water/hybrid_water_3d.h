/**************************************************************************/
/*  hybrid_water_3d.h                                                     */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/hash_map.h"
#include "core/templates/vector.h"
#include "core/variant/dictionary.h"
#include "core/variant/typed_array.h"
#include "hybrid_shore_sdf.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/3d/box_shape_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

class Area3D;
class CanvasLayer;
class CollisionShape3D;
class ColorRect;
class MeshInstance3D;
class PhysicsBody3D;

class HybridWater3D : public Node3D {
	GDCLASS(HybridWater3D, Node3D);

public:
	static constexpr int MAX_RIPPLES = 32;

	enum WeatherPreset {
		PRESET_CALM_LAKE = 0,
		PRESET_BREEZY_COAST = 1,
		PRESET_STORMY_OCEAN = 2,
		PRESET_TROPICAL_LAGOON = 3,
	};

	enum WaterMode {
		WATER_MODE_CALM_LAKE_RIVER = 0,
		WATER_MODE_OCEAN_FFT = 1,
	};

private:
	struct RippleEntry {
		Vector2 world_xz;
		float birth_time = -1000.0f;
		float strength = 0.0f;
		float radius = 1.0f;
		float speed = 3.0f;
		float decay = 1.1f;
		bool active = false;
	};

	struct TrackedBody {
		Vector3 last_pos;
		float dist_accum = 0.0f;
		bool initialized = false;
	};

	// Internal scene children (auto-created, zero manual setup required).
	MeshInstance3D *mesh_instance = nullptr;
	Area3D *contact_area = nullptr;
	CollisionShape3D *contact_shape_node = nullptr;
	CanvasLayer *underwater_layer = nullptr;
	ColorRect *underwater_rect = nullptr;

	Ref<PlaneMesh> plane_mesh;
	Ref<BoxShape3D> box_shape;
	Ref<Shader> water_shader;
	Ref<ShaderMaterial> water_material;
	Ref<Shader> underwater_shader;
	Ref<ShaderMaterial> underwater_material;

	// Dimensions & mesh
	Vector2 water_size = Vector2(64.0f, 64.0f);
	int mesh_subdivisions = 96;
	float detection_depth = 8.0f;
	uint32_t detection_collision_mask = 1;

	// Wind & Gerstner waves
	float wind_speed = 6.5f;
	Vector2 wind_direction = Vector2(0.82f, 0.57f);
	float wave_height = 0.38f;
	float wave_choppiness = 0.55f;
	float wave_frequency = 0.22f;
	float time_scale = 1.0f;

	// Optics & Shading (pure liquid glass — zero chalky white)
	Color shallow_color = Color(0.025f, 0.23f, 0.28f, 1.0f);
	Color deep_color = Color(0.005f, 0.032f, 0.078f, 1.0f);
	Color foam_color = Color(0.75f, 0.88f, 0.94f, 1.0f);
	float water_clarity = 0.34f;
	float refraction_strength = 0.038f;
	float roughness = 0.065f;
	float metallic = 0.05f;
	float fresnel_power = 4.6f;
	float sss_strength = 0.32f;

	// Foam & Caustics (foam off by default — zero white on collision)
	float shore_foam_depth = 0.0f;
	float crest_foam_threshold = 0.95f;
	float foam_intensity = 0.0f;
	float caustics_strength = 0.16f;

	// Volumetric Underwater Immersion (when camera dives below wave surface)
	bool underwater_effect_enabled = true;
	float underwater_fog_density = 0.11f;
	Color underwater_tint = Color(0.03f, 0.24f, 0.30f, 1.0f);
	float underwater_caustics_strength = 0.55f;
	float underwater_god_rays_strength = 0.48f;
	Vector3 sun_direction = Vector3(0.35f, 0.78f, -0.52f);
	bool camera_underwater = false;

	// HybridWater3D v3: Ocean FFT / JONSWAP Spectrum & Shore SDF (T025 + T026)
	static constexpr int FFT_N = 64;
	WaterMode water_mode = WATER_MODE_CALM_LAKE_RIVER;
	float ocean_fetch_km = 80.0f;
	float ocean_patch_size = 96.0f;
	float ocean_peak_enhancement = 3.3f;
	float ocean_foam_jacobian_threshold = 0.38f;
	float ocean_foam_strength = 0.85f;
	float shore_wave_damping_distance = 18.0f;
	float shore_breaker_strength = 0.55f;
	Ref<HybridShoreSDF> shore_sdf;

	bool ocean_spectrum_dirty = true;
	double last_fft_step_ms = 0.0;
	Vector<Vector2> fft_h0; // Complex initial JONSWAP spectrum amplitudes (FFT_N * FFT_N).
	Vector<float> fft_omega; // Dispersion frequencies sqrt(g * |k|).
	Vector<Vector4> ocean_disp_cpu; // (dx, dy, dz, jacobian_foam) per grid cell.
	Ref<Image> ocean_disp_image;
	Ref<ImageTexture> ocean_disp_texture;

	// Interactive surface deformation (ripples / wakes)
	bool interactive_ripples_enabled = true;
	float ripple_strength = 0.32f;
	float ripple_speed = 3.4f;
	float ripple_decay = 0.95f;
	float wake_spawn_distance = 0.65f;

	// Native Buoyancy & Hydrodynamic Drag for RigidBody3D
	bool buoyancy_enabled = true;
	float buoyancy_strength = 22.0f;
	float water_drag = 2.4f;
	float water_angular_drag = 2.8f;

	// HybridWater3D v2: Flowmaps & River Current Velocity (#23)
	Vector2 flow_velocity = Vector2(0.0f, 0.0f);
	float flow_strength = 1.0f;
	Ref<Texture2D> flow_map;

	// Runtime simulation state
	double water_time = 0.0;
	int ripple_cursor = 0;
	RippleEntry ripples[MAX_RIPPLES];
	PackedVector4Array gpu_ripple_pos_time;
	PackedVector4Array gpu_ripple_params;
	bool ripples_dirty = true;
	HashMap<ObjectID, TrackedBody> tracked_bodies;

	void _ensure_internal_nodes();
	void _update_mesh_and_collider();
	void _sync_shader_parameters();
	void _upload_ripples_to_shader();
	void _update_underwater_overlay();
	void _build_jonswap_spectrum();
	void _step_ocean_fft(double p_time);
	Vector4 _sample_ocean_disp_cpu(const Vector2 &p_world_xz) const;
	void _on_area_body_entered(Node3D *p_body);
	void _on_area_body_exited(Node3D *p_body);
	void _step_water_interactions(double p_delta);

	// Exact CPU match of the 4-wave Gerstner + interactive ripple displacement.
	float _eval_gerstner_height_and_slope(const Vector2 &p_world_xz, double p_time, Vector2 &r_grad) const;
	float _eval_ripples_height_and_slope(const Vector2 &p_world_xz, double p_time, Vector2 &r_grad) const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	// Dimensions & Mesh
	void set_water_size(const Vector2 &p_size);
	Vector2 get_water_size() const { return water_size; }

	void set_mesh_subdivisions(int p_subdivisions);
	int get_mesh_subdivisions() const { return mesh_subdivisions; }

	void set_detection_depth(float p_depth);
	float get_detection_depth() const { return detection_depth; }

	void set_detection_collision_mask(uint32_t p_mask);
	uint32_t get_detection_collision_mask() const { return detection_collision_mask; }

	// Wind & Waves
	void set_wind_speed(float p_speed);
	float get_wind_speed() const { return wind_speed; }

	void set_wind_direction(const Vector2 &p_dir);
	Vector2 get_wind_direction() const { return wind_direction; }

	void set_wave_height(float p_height);
	float get_wave_height() const { return wave_height; }

	void set_wave_choppiness(float p_choppiness);
	float get_wave_choppiness() const { return wave_choppiness; }

	void set_wave_frequency(float p_frequency);
	float get_wave_frequency() const { return wave_frequency; }

	void set_time_scale(float p_scale);
	float get_time_scale() const { return time_scale; }

	// Optics & Shading
	void set_shallow_color(const Color &p_color);
	Color get_shallow_color() const { return shallow_color; }

	void set_deep_color(const Color &p_color);
	Color get_deep_color() const { return deep_color; }

	void set_foam_color(const Color &p_color);
	Color get_foam_color() const { return foam_color; }

	void set_water_clarity(float p_clarity);
	float get_water_clarity() const { return water_clarity; }

	void set_refraction_strength(float p_strength);
	float get_refraction_strength() const { return refraction_strength; }

	void set_roughness(float p_roughness);
	float get_roughness() const { return roughness; }

	void set_metallic(float p_metallic);
	float get_metallic() const { return metallic; }

	void set_fresnel_power(float p_power);
	float get_fresnel_power() const { return fresnel_power; }

	void set_sss_strength(float p_strength);
	float get_sss_strength() const { return sss_strength; }

	// Foam & Caustics
	void set_shore_foam_depth(float p_depth);
	float get_shore_foam_depth() const { return shore_foam_depth; }

	void set_crest_foam_threshold(float p_threshold);
	float get_crest_foam_threshold() const { return crest_foam_threshold; }

	void set_foam_intensity(float p_intensity);
	float get_foam_intensity() const { return foam_intensity; }

	void set_caustics_strength(float p_strength);
	float get_caustics_strength() const { return caustics_strength; }

	// Volumetric Underwater Immersion
	void set_underwater_effect_enabled(bool p_enabled);
	bool is_underwater_effect_enabled() const { return underwater_effect_enabled; }

	void set_underwater_fog_density(float p_density);
	float get_underwater_fog_density() const { return underwater_fog_density; }

	void set_underwater_tint(const Color &p_tint);
	Color get_underwater_tint() const { return underwater_tint; }

	void set_underwater_caustics_strength(float p_strength);
	float get_underwater_caustics_strength() const { return underwater_caustics_strength; }

	void set_underwater_god_rays_strength(float p_strength);
	float get_underwater_god_rays_strength() const { return underwater_god_rays_strength; }

	void set_sun_direction(const Vector3 &p_dir);
	Vector3 get_sun_direction() const { return sun_direction; }

	bool is_camera_underwater() const { return camera_underwater; }
	void force_update_underwater_state();

	// HybridWater3D v3: Ocean FFT / JONSWAP & Shore SDF (T025 + T026)
	void set_water_mode(WaterMode p_mode);
	WaterMode get_water_mode() const { return water_mode; }

	void set_ocean_fetch_km(float p_fetch_km);
	float get_ocean_fetch_km() const { return ocean_fetch_km; }

	void set_ocean_patch_size(float p_size);
	float get_ocean_patch_size() const { return ocean_patch_size; }

	void set_ocean_peak_enhancement(float p_gamma);
	float get_ocean_peak_enhancement() const { return ocean_peak_enhancement; }

	void set_ocean_foam_jacobian_threshold(float p_threshold);
	float get_ocean_foam_jacobian_threshold() const { return ocean_foam_jacobian_threshold; }

	void set_ocean_foam_strength(float p_strength);
	float get_ocean_foam_strength() const { return ocean_foam_strength; }

	void set_shore_sdf(const Ref<HybridShoreSDF> &p_sdf);
	Ref<HybridShoreSDF> get_shore_sdf() const { return shore_sdf; }

	void set_shore_wave_damping_distance(float p_dist);
	float get_shore_wave_damping_distance() const { return shore_wave_damping_distance; }

	void set_shore_breaker_strength(float p_strength);
	float get_shore_breaker_strength() const { return shore_breaker_strength; }

	Ref<ImageTexture> get_ocean_displacement_texture() const { return ocean_disp_texture; }
	void step_ocean_fft_now(double p_time = -1.0);
	Dictionary get_ocean_fft_stats() const;

	// Interactive Deformation
	void set_interactive_ripples_enabled(bool p_enabled);
	bool is_interactive_ripples_enabled() const { return interactive_ripples_enabled; }

	void set_ripple_strength(float p_strength);
	float get_ripple_strength() const { return ripple_strength; }

	void set_ripple_speed(float p_speed);
	float get_ripple_speed() const { return ripple_speed; }

	void set_ripple_decay(float p_decay);
	float get_ripple_decay() const { return ripple_decay; }

	void set_wake_spawn_distance(float p_dist);
	float get_wake_spawn_distance() const { return wake_spawn_distance; }

	// Buoyancy & Physics
	void set_buoyancy_enabled(bool p_enabled);
	bool is_buoyancy_enabled() const { return buoyancy_enabled; }

	void set_buoyancy_strength(float p_strength);
	float get_buoyancy_strength() const { return buoyancy_strength; }

	void set_water_drag(float p_drag);
	float get_water_drag() const { return water_drag; }

	void set_water_angular_drag(float p_drag);
	float get_water_angular_drag() const { return water_angular_drag; }

	// HybridWater3D v2: Flowmaps & Current Velocity
	void set_flow_velocity(const Vector2 &p_velocity);
	Vector2 get_flow_velocity() const { return flow_velocity; }

	void set_flow_strength(float p_strength);
	float get_flow_strength() const { return flow_strength; }

	void set_flow_map(const Ref<Texture2D> &p_tex);
	Ref<Texture2D> get_flow_map() const { return flow_map; }

	Vector3 get_flow_velocity_at(const Vector3 &p_world_pos) const;

	// Public Runtime API
	void apply_weather_preset(int p_preset);
	void add_ripple(const Vector3 &p_world_pos, float p_strength = 0.35f, float p_radius = 1.1f);
	void clear_ripples();
	float get_water_height_at(const Vector3 &p_world_pos) const;
	Vector3 get_water_normal_at(const Vector3 &p_world_pos) const;
	bool is_point_underwater(const Vector3 &p_world_pos) const;
	TypedArray<Node3D> get_overlapping_water_bodies() const;
	double get_water_time() const { return water_time; }
	Ref<ShaderMaterial> get_water_material() const { return water_material; }
	void _on_floating_origin_shifted(const Vector3 &p_delta);

	HybridWater3D();
	~HybridWater3D();
};

VARIANT_ENUM_CAST(HybridWater3D::WeatherPreset);
VARIANT_ENUM_CAST(HybridWater3D::WaterMode);

#endif // _3D_DISABLED
