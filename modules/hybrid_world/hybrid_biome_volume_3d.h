/**************************************************************************/
/*  hybrid_biome_volume_3d.h                                              */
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

class HybridBiomeVolume3D : public Node3D {
	GDCLASS(HybridBiomeVolume3D, Node3D);

private:
	static Vector<HybridBiomeVolume3D *> active_volumes;

	String biome_name = "Temperate";
	int priority = 0;
	Vector3 extents = Vector3(64.0f, 32.0f, 64.0f);
	float blend_distance = 16.0f;
	bool is_global = false;
	bool enabled = true;

	// Atmosphere, lighting, LUT & audio blend targets.
	Color fog_color = Color(0.68f, 0.77f, 0.87f);
	float fog_density = 0.0012f;
	Color ambient_color = Color(0.32f, 0.42f, 0.56f);
	float ambient_energy = 0.85f;
	Color sun_tint = Color(1.0f, 0.96f, 0.90f);
	float wind_strength = 0.65f;
	int weather_override = -1; // -1 = do not override active weather.
	float lut_saturation = 1.05f;
	float lut_contrast = 1.02f;
	float audio_reverb_wet = 0.12f;
	String audio_ambience_bus = "Master";
	Dictionary custom_params;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_biome_name(const String &p_name);
	String get_biome_name() const { return biome_name; }

	void set_priority(int p_priority);
	int get_priority() const { return priority; }

	void set_extents(const Vector3 &p_extents);
	Vector3 get_extents() const { return extents; }

	void set_blend_distance(float p_dist);
	float get_blend_distance() const { return blend_distance; }

	void set_is_global(bool p_global);
	bool get_is_global() const { return is_global; }

	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	void set_fog_color(const Color &p_color);
	Color get_fog_color() const { return fog_color; }

	void set_fog_density(float p_density);
	float get_fog_density() const { return fog_density; }

	void set_ambient_color(const Color &p_color);
	Color get_ambient_color() const { return ambient_color; }

	void set_ambient_energy(float p_energy);
	float get_ambient_energy() const { return ambient_energy; }

	void set_sun_tint(const Color &p_tint);
	Color get_sun_tint() const { return sun_tint; }

	void set_wind_strength(float p_strength);
	float get_wind_strength() const { return wind_strength; }

	void set_weather_override(int p_weather);
	int get_weather_override() const { return weather_override; }

	void set_lut_saturation(float p_sat);
	float get_lut_saturation() const { return lut_saturation; }

	void set_lut_contrast(float p_contrast);
	float get_lut_contrast() const { return lut_contrast; }

	void set_audio_reverb_wet(float p_wet);
	float get_audio_reverb_wet() const { return audio_reverb_wet; }

	void set_audio_ambience_bus(const String &p_bus);
	String get_audio_ambience_bus() const { return audio_ambience_bus; }

	void set_custom_params(const Dictionary &p_params);
	Dictionary get_custom_params() const { return custom_params; }

	float compute_weight_at(const Vector3 &p_world_pos) const;

	static Dictionary evaluate_blend_at(const Vector3 &p_world_pos);
	static Dictionary apply_blended_environment(const Vector3 &p_world_pos, const Ref<Environment> &p_env, Node *p_sky_weather = nullptr);
	static int get_active_volume_count() { return active_volumes.size(); }

	HybridBiomeVolume3D() = default;
	~HybridBiomeVolume3D();
};

#endif // _3D_DISABLED
