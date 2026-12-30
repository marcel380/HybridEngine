/**************************************************************************/
/*  hybrid_biome_volume_3d.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_biome_volume_3d.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

Vector<HybridBiomeVolume3D *> HybridBiomeVolume3D::active_volumes;

HybridBiomeVolume3D::~HybridBiomeVolume3D() {
	active_volumes.erase(this);
}

void HybridBiomeVolume3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (!active_volumes.has(this)) {
				active_volumes.push_back(this);
			}
		} break;
		case NOTIFICATION_EXIT_TREE: {
			active_volumes.erase(this);
		} break;
	}
}

float HybridBiomeVolume3D::compute_weight_at(const Vector3 &p_world_pos) const {
	if (!enabled) {
		return 0.0f;
	}
	if (is_global) {
		return 1.0f;
	}
	Vector3 local = is_inside_tree() ? to_local(p_world_pos) : (p_world_pos - get_position());
	Vector3 q(
			MAX(real_t(0.0), Math::abs(local.x) - extents.x),
			MAX(real_t(0.0), Math::abs(local.y) - extents.y),
			MAX(real_t(0.0), Math::abs(local.z) - extents.z));
	float dist = float(q.length());
	if (dist <= 0.0001f) {
		return 1.0f;
	}
	if (blend_distance <= 0.001f || dist >= blend_distance) {
		return 0.0f;
	}
	float t = 1.0f - (dist / blend_distance);
	// Smoothstep Hermite curve for natural visual transitions.
	return t * t * (3.0f - 2.0f * t);
}

namespace hybrid_biome_detail {

struct VolumeEntry {
	HybridBiomeVolume3D *vol = nullptr;
	float weight = 0.0f;
	bool operator<(const VolumeEntry &p_o) const {
		return vol->get_priority() < p_o.vol->get_priority();
	}
};

} // namespace hybrid_biome_detail

Dictionary HybridBiomeVolume3D::evaluate_blend_at(const Vector3 &p_world_pos) {
	Dictionary out;
	out["biome_name"] = "Default";
	out["active_count"] = 0;
	out["fog_color"] = Color(0.68f, 0.77f, 0.87f);
	out["fog_density"] = 0.0012f;
	out["ambient_color"] = Color(0.32f, 0.42f, 0.56f);
	out["ambient_energy"] = 0.85f;
	out["sun_tint"] = Color(1.0f, 0.96f, 0.90f);
	out["wind_strength"] = 0.65f;
	out["weather_override"] = -1;
	out["lut_saturation"] = 1.0f;
	out["lut_contrast"] = 1.0f;
	out["audio_reverb_wet"] = 0.1f;
	out["audio_ambience_bus"] = "Master";

	Vector<hybrid_biome_detail::VolumeEntry> contributing;
	for (int i = 0; i < active_volumes.size(); i++) {
		HybridBiomeVolume3D *v = active_volumes[i];
		if (!v || !v->is_inside_tree()) {
			continue;
		}
		float w = v->compute_weight_at(p_world_pos);
		if (w > 0.0001f) {
			hybrid_biome_detail::VolumeEntry ve;
			ve.vol = v;
			ve.weight = w;
			contributing.push_back(ve);
		}
	}

	if (contributing.is_empty()) {
		return out;
	}

	// Sort ascending by priority so higher-priority volumes blend over lower-priority ones cleanly.
	contributing.sort();

	Color fog_col = contributing[0].vol->get_fog_color();
	float fog_den = contributing[0].vol->get_fog_density();
	Color amb_col = contributing[0].vol->get_ambient_color();
	float amb_en = contributing[0].vol->get_ambient_energy();
	Color sun_t = contributing[0].vol->get_sun_tint();
	float wind = contributing[0].vol->get_wind_strength();
	float sat = contributing[0].vol->get_lut_saturation();
	float con = contributing[0].vol->get_lut_contrast();
	float rev = contributing[0].vol->get_audio_reverb_wet();
	String dom_name = contributing[0].vol->get_biome_name();
	String bus = contributing[0].vol->get_audio_ambience_bus();
	int weather_ov = contributing[0].vol->get_weather_override();

	for (int i = 1; i < contributing.size(); i++) {
		HybridBiomeVolume3D *v = contributing[i].vol;
		float w = contributing[i].weight;
		fog_col = fog_col.lerp(v->get_fog_color(), w);
		fog_den = Math::lerp(fog_den, v->get_fog_density(), w);
		amb_col = amb_col.lerp(v->get_ambient_color(), w);
		amb_en = Math::lerp(amb_en, v->get_ambient_energy(), w);
		sun_t = sun_t.lerp(v->get_sun_tint(), w);
		wind = Math::lerp(wind, v->get_wind_strength(), w);
		sat = Math::lerp(sat, v->get_lut_saturation(), w);
		con = Math::lerp(con, v->get_lut_contrast(), w);
		rev = Math::lerp(rev, v->get_audio_reverb_wet(), w);
		if (w >= 0.5f) {
			dom_name = v->get_biome_name();
			bus = v->get_audio_ambience_bus();
			if (v->get_weather_override() >= 0) {
				weather_ov = v->get_weather_override();
			}
		}
	}

	out["biome_name"] = dom_name;
	out["active_count"] = contributing.size();
	out["fog_color"] = fog_col;
	out["fog_density"] = fog_den;
	out["ambient_color"] = amb_col;
	out["ambient_energy"] = amb_en;
	out["sun_tint"] = sun_t;
	out["wind_strength"] = wind;
	out["weather_override"] = weather_ov;
	out["lut_saturation"] = sat;
	out["lut_contrast"] = con;
	out["audio_reverb_wet"] = rev;
	out["audio_ambience_bus"] = bus;
	return out;
}

Dictionary HybridBiomeVolume3D::apply_blended_environment(const Vector3 &p_world_pos, const Ref<Environment> &p_env, Node *p_sky_weather) {
	Dictionary blend = evaluate_blend_at(p_world_pos);
	if (int(blend["active_count"]) == 0) {
		return blend;
	}
	if (p_env.is_valid()) {
		p_env->set_fog_enabled(true);
		p_env->set_fog_light_color(Color(blend["fog_color"]));
		p_env->set_fog_density(float(blend["fog_density"]));
		p_env->set_ambient_light_color(Color(blend["ambient_color"]));
		p_env->set_ambient_light_energy(float(blend["ambient_energy"]));
		p_env->set_adjustment_enabled(true);
		p_env->set_adjustment_saturation(float(blend["lut_saturation"]));
		p_env->set_adjustment_contrast(float(blend["lut_contrast"]));
	}
	if (p_sky_weather) {
		if (p_sky_weather->has_method(SNAME("set_wind_strength"))) {
			p_sky_weather->call(SNAME("set_wind_strength"), float(blend["wind_strength"]));
		}
		int w_ov = int(blend["weather_override"]);
		if (w_ov >= 0 && p_sky_weather->has_method(SNAME("transition_to_weather"))) {
			p_sky_weather->call(SNAME("transition_to_weather"), w_ov, 4.0f);
		}
	}
	return blend;
}

void HybridBiomeVolume3D::set_biome_name(const String &p_name) { biome_name = p_name; }
void HybridBiomeVolume3D::set_priority(int p_priority) { priority = p_priority; }
void HybridBiomeVolume3D::set_extents(const Vector3 &p_extents) { extents = Vector3(MAX(real_t(1.0), p_extents.x), MAX(real_t(1.0), p_extents.y), MAX(real_t(1.0), p_extents.z)); }
void HybridBiomeVolume3D::set_blend_distance(float p_dist) { blend_distance = MAX(0.0f, p_dist); }
void HybridBiomeVolume3D::set_is_global(bool p_global) { is_global = p_global; }
void HybridBiomeVolume3D::set_enabled(bool p_enabled) { enabled = p_enabled; }
void HybridBiomeVolume3D::set_fog_color(const Color &p_color) { fog_color = p_color; }
void HybridBiomeVolume3D::set_fog_density(float p_density) { fog_density = CLAMP(p_density, 0.0f, 0.5f); }
void HybridBiomeVolume3D::set_ambient_color(const Color &p_color) { ambient_color = p_color; }
void HybridBiomeVolume3D::set_ambient_energy(float p_energy) { ambient_energy = CLAMP(p_energy, 0.0f, 8.0f); }
void HybridBiomeVolume3D::set_sun_tint(const Color &p_tint) { sun_tint = p_tint; }
void HybridBiomeVolume3D::set_wind_strength(float p_strength) { wind_strength = CLAMP(p_strength, 0.0f, 5.0f); }
void HybridBiomeVolume3D::set_weather_override(int p_weather) { weather_override = p_weather; }
void HybridBiomeVolume3D::set_lut_saturation(float p_sat) { lut_saturation = CLAMP(p_sat, 0.0f, 2.5f); }
void HybridBiomeVolume3D::set_lut_contrast(float p_contrast) { lut_contrast = CLAMP(p_contrast, 0.2f, 2.5f); }
void HybridBiomeVolume3D::set_audio_reverb_wet(float p_wet) { audio_reverb_wet = CLAMP(p_wet, 0.0f, 1.0f); }
void HybridBiomeVolume3D::set_audio_ambience_bus(const String &p_bus) { audio_ambience_bus = p_bus; }
void HybridBiomeVolume3D::set_custom_params(const Dictionary &p_params) { custom_params = p_params; }

void HybridBiomeVolume3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_biome_name", "name"), &HybridBiomeVolume3D::set_biome_name);
	ClassDB::bind_method(D_METHOD("get_biome_name"), &HybridBiomeVolume3D::get_biome_name);
	ClassDB::bind_method(D_METHOD("set_priority", "priority"), &HybridBiomeVolume3D::set_priority);
	ClassDB::bind_method(D_METHOD("get_priority"), &HybridBiomeVolume3D::get_priority);
	ClassDB::bind_method(D_METHOD("set_extents", "extents"), &HybridBiomeVolume3D::set_extents);
	ClassDB::bind_method(D_METHOD("get_extents"), &HybridBiomeVolume3D::get_extents);
	ClassDB::bind_method(D_METHOD("set_blend_distance", "distance"), &HybridBiomeVolume3D::set_blend_distance);
	ClassDB::bind_method(D_METHOD("get_blend_distance"), &HybridBiomeVolume3D::get_blend_distance);
	ClassDB::bind_method(D_METHOD("set_is_global", "global"), &HybridBiomeVolume3D::set_is_global);
	ClassDB::bind_method(D_METHOD("get_is_global"), &HybridBiomeVolume3D::get_is_global);
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridBiomeVolume3D::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridBiomeVolume3D::is_enabled);
	ClassDB::bind_method(D_METHOD("set_fog_color", "color"), &HybridBiomeVolume3D::set_fog_color);
	ClassDB::bind_method(D_METHOD("get_fog_color"), &HybridBiomeVolume3D::get_fog_color);
	ClassDB::bind_method(D_METHOD("set_fog_density", "density"), &HybridBiomeVolume3D::set_fog_density);
	ClassDB::bind_method(D_METHOD("get_fog_density"), &HybridBiomeVolume3D::get_fog_density);
	ClassDB::bind_method(D_METHOD("set_ambient_color", "color"), &HybridBiomeVolume3D::set_ambient_color);
	ClassDB::bind_method(D_METHOD("get_ambient_color"), &HybridBiomeVolume3D::get_ambient_color);
	ClassDB::bind_method(D_METHOD("set_ambient_energy", "energy"), &HybridBiomeVolume3D::set_ambient_energy);
	ClassDB::bind_method(D_METHOD("get_ambient_energy"), &HybridBiomeVolume3D::get_ambient_energy);
	ClassDB::bind_method(D_METHOD("set_sun_tint", "tint"), &HybridBiomeVolume3D::set_sun_tint);
	ClassDB::bind_method(D_METHOD("get_sun_tint"), &HybridBiomeVolume3D::get_sun_tint);
	ClassDB::bind_method(D_METHOD("set_wind_strength", "strength"), &HybridBiomeVolume3D::set_wind_strength);
	ClassDB::bind_method(D_METHOD("get_wind_strength"), &HybridBiomeVolume3D::get_wind_strength);
	ClassDB::bind_method(D_METHOD("set_weather_override", "weather"), &HybridBiomeVolume3D::set_weather_override);
	ClassDB::bind_method(D_METHOD("get_weather_override"), &HybridBiomeVolume3D::get_weather_override);
	ClassDB::bind_method(D_METHOD("set_lut_saturation", "saturation"), &HybridBiomeVolume3D::set_lut_saturation);
	ClassDB::bind_method(D_METHOD("get_lut_saturation"), &HybridBiomeVolume3D::get_lut_saturation);
	ClassDB::bind_method(D_METHOD("set_lut_contrast", "contrast"), &HybridBiomeVolume3D::set_lut_contrast);
	ClassDB::bind_method(D_METHOD("get_lut_contrast"), &HybridBiomeVolume3D::get_lut_contrast);
	ClassDB::bind_method(D_METHOD("set_audio_reverb_wet", "wet"), &HybridBiomeVolume3D::set_audio_reverb_wet);
	ClassDB::bind_method(D_METHOD("get_audio_reverb_wet"), &HybridBiomeVolume3D::get_audio_reverb_wet);
	ClassDB::bind_method(D_METHOD("set_audio_ambience_bus", "bus"), &HybridBiomeVolume3D::set_audio_ambience_bus);
	ClassDB::bind_method(D_METHOD("get_audio_ambience_bus"), &HybridBiomeVolume3D::get_audio_ambience_bus);
	ClassDB::bind_method(D_METHOD("set_custom_params", "params"), &HybridBiomeVolume3D::set_custom_params);
	ClassDB::bind_method(D_METHOD("get_custom_params"), &HybridBiomeVolume3D::get_custom_params);
	ClassDB::bind_method(D_METHOD("compute_weight_at", "world_pos"), &HybridBiomeVolume3D::compute_weight_at);

	ClassDB::bind_static_method("HybridBiomeVolume3D", D_METHOD("evaluate_blend_at", "world_pos"), &HybridBiomeVolume3D::evaluate_blend_at);
	ClassDB::bind_static_method("HybridBiomeVolume3D", D_METHOD("apply_blended_environment", "world_pos", "environment", "sky_weather"), &HybridBiomeVolume3D::apply_blended_environment, DEFVAL(Variant()));
	ClassDB::bind_static_method("HybridBiomeVolume3D", D_METHOD("get_active_volume_count"), &HybridBiomeVolume3D::get_active_volume_count);

	ADD_PROPERTY(PropertyInfo(Variant::STRING, "biome_name"), "set_biome_name", "get_biome_name");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "priority"), "set_priority", "get_priority");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "extents"), "set_extents", "get_extents");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "blend_distance", PROPERTY_HINT_RANGE, "0.0,500.0,1.0,suffix:m"), "set_blend_distance", "get_blend_distance");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "is_global"), "set_is_global", "get_is_global");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "fog_color"), "set_fog_color", "get_fog_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fog_density", PROPERTY_HINT_RANGE, "0.0,0.2,0.0005"), "set_fog_density", "get_fog_density");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "ambient_color"), "set_ambient_color", "get_ambient_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ambient_energy", PROPERTY_HINT_RANGE, "0.0,4.0,0.05"), "set_ambient_energy", "get_ambient_energy");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "sun_tint"), "set_sun_tint", "get_sun_tint");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wind_strength", PROPERTY_HINT_RANGE, "0.0,5.0,0.05"), "set_wind_strength", "get_wind_strength");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "weather_override", PROPERTY_HINT_RANGE, "-1,5,1"), "set_weather_override", "get_weather_override");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "lut_saturation", PROPERTY_HINT_RANGE, "0.0,2.5,0.02"), "set_lut_saturation", "get_lut_saturation");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "lut_contrast", PROPERTY_HINT_RANGE, "0.2,2.5,0.02"), "set_lut_contrast", "get_lut_contrast");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "audio_reverb_wet", PROPERTY_HINT_RANGE, "0.0,1.0,0.02"), "set_audio_reverb_wet", "get_audio_reverb_wet");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "audio_ambience_bus"), "set_audio_ambience_bus", "get_audio_ambience_bus");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "custom_params"), "set_custom_params", "get_custom_params");
}

#endif // _3D_DISABLED
