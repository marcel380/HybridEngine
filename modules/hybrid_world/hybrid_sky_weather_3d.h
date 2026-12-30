/**************************************************************************/
/*  hybrid_sky_weather_3d.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "scene/3d/node_3d.h"
#include "scene/resources/environment.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"
#include "scene/resources/sky.h"

class DirectionalLight3D;
class GPUParticles3D;
class ParticleProcessMaterial;
class WorldEnvironment;

class HybridSkyWeather3D : public Node3D {
	GDCLASS(HybridSkyWeather3D, Node3D);

public:
	enum WeatherState {
		WEATHER_CLEAR = 0,
		WEATHER_CLOUDY = 1,
		WEATHER_RAIN = 2,
		WEATHER_STORM = 3,
		WEATHER_SNOW = 4,
		WEATHER_DENSE_FOG = 5,
	};

private:
	// Time of day & astronomy.
	float time_of_day = 10.5f; // 0.0 .. 24.0 hours
	float day_duration_seconds = 600.0f;
	bool auto_advance_time = false;
	float latitude_deg = 38.0f;
	float moon_phase = 0.65f; // 0 = new moon, 0.5 = half, 1.0 = full moon

	// Weather & transition state.
	WeatherState current_weather = WEATHER_CLEAR;
	WeatherState target_weather = WEATHER_CLEAR;
	float weather_transition_duration = 5.0f;
	float weather_transition_elapsed = 5.0f;

	// Live interpolated climate parameters.
	float cloud_coverage = 0.42f;
	float cloud_density = 0.72f;
	float cloud_altitude_min = 1200.0f;
	float cloud_altitude_max = 2600.0f;
	bool volumetric_clouds_enabled = true;
	bool cloud_temporal_reprojection = true;
	bool cloud_shadows_enabled = true;

	float rain_intensity = 0.0f;
	float snow_intensity = 0.0f;
	float fog_density = 0.0012f;
	float height_fog_density = 0.025f;
	float wetness = 0.0f;
	float snow_accumulation = 0.0f;
	Vector2 wind_direction = Vector2(0.85f, 0.52f);
	float wind_strength = 0.65f;
	Vector2 cloud_wind_offset;
	double weather_time = 0.0;
	uint32_t frame_counter = 0;

	// Transition start/end targets.
	struct WeatherProfile {
		float cloud_coverage = 0.35f;
		float cloud_density = 0.65f;
		float rain = 0.0f;
		float snow = 0.0f;
		float fog_density = 0.001f;
		float height_fog = 0.02f;
		float wind = 0.6f;
		float sun_atten = 1.0f;
	};
	WeatherProfile from_profile;
	WeatherProfile to_profile;
	float current_sun_atten = 1.0f;

	// Managed internal nodes.
	WorldEnvironment *world_env_node = nullptr;
	DirectionalLight3D *sun_light = nullptr;
	DirectionalLight3D *moon_light = nullptr;
	GPUParticles3D *precip_particles = nullptr;

	Ref<Shader> sky_shader;
	Ref<ShaderMaterial> sky_material;
	Ref<Sky> sky_resource;
	Ref<Environment> env_resource;
	Ref<ParticleProcessMaterial> precip_process_mat;
	Ref<StandardMaterial3D> precip_draw_mat;

	bool auto_sync_scene_world = true;
	bool global_params_registered = false;

	static WeatherProfile _get_profile_for_weather(WeatherState p_state);
	void _ensure_internal_nodes();
	void _ensure_global_shader_params();
	void _apply_profile_immediate(const WeatherProfile &p_p);
	void _update_atmosphere(double p_delta);
	void _sync_global_shader_params();
	void _sync_precipitation();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_time_of_day(float p_hours);
	float get_time_of_day() const { return time_of_day; }

	void set_day_duration_seconds(float p_seconds);
	float get_day_duration_seconds() const { return day_duration_seconds; }

	void set_auto_advance_time(bool p_auto);
	bool is_auto_advancing_time() const { return auto_advance_time; }

	void set_latitude_deg(float p_deg);
	float get_latitude_deg() const { return latitude_deg; }

	void set_moon_phase(float p_phase);
	float get_moon_phase() const { return moon_phase; }

	void set_weather(WeatherState p_state);
	WeatherState get_weather() const { return current_weather; }
	void transition_to_weather(int p_state, float p_duration_seconds = 5.0f);

	void set_volumetric_clouds_enabled(bool p_enabled);
	bool is_volumetric_clouds_enabled() const { return volumetric_clouds_enabled; }

	void set_cloud_temporal_reprojection(bool p_enabled);
	bool is_cloud_temporal_reprojection() const { return cloud_temporal_reprojection; }

	void set_cloud_shadows_enabled(bool p_enabled);
	bool is_cloud_shadows_enabled() const { return cloud_shadows_enabled; }

	void set_cloud_coverage(float p_coverage);
	float get_cloud_coverage() const { return cloud_coverage; }

	void set_cloud_density(float p_density);
	float get_cloud_density() const { return cloud_density; }

	void set_wind_direction(const Vector2 &p_dir);
	Vector2 get_wind_direction() const { return wind_direction; }

	void set_wind_strength(float p_strength);
	float get_wind_strength() const { return wind_strength; }

	void set_wetness(float p_wetness);
	float get_wetness() const { return wetness; }

	void set_snow_accumulation(float p_snow);
	float get_snow_accumulation() const { return snow_accumulation; }

	void set_auto_sync_scene_world(bool p_sync);
	bool is_auto_sync_scene_world() const { return auto_sync_scene_world; }

	Vector3 get_sun_direction() const;
	Vector3 get_moon_direction() const;
	float get_cloud_shadow_at(const Vector3 &p_world_pos) const;
	Ref<Environment> get_environment() const { return env_resource; }
	Ref<ShaderMaterial> get_sky_material() const { return sky_material; }

	void step_weather_now(double p_delta = 0.016);

	HybridSkyWeather3D();
	~HybridSkyWeather3D();
};

VARIANT_ENUM_CAST(HybridSkyWeather3D::WeatherState);

#endif // _3D_DISABLED
