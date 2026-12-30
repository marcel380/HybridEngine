/**************************************************************************/
/*  hybrid_world_ruleset.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_world_ruleset.h"

#include "core/object/class_db.h"

HybridWorldRuleSet::HybridWorldRuleSet() {
	_init_default_biomes();
}

void HybridWorldRuleSet::_init_default_biomes() {
	BiomeRule plains;
	plains.biome_id = 0;
	plains.name = "Emerald Plains";
	plains.height_base = 6.0f;
	plains.height_amplitude = 12.0f;
	plains.noise_frequency = 0.0020f;
	plains.foliage_density = 0.55f;
	plains.map_color = Color(0.34f, 0.68f, 0.30f, 1.0f);
	rules[0] = plains;

	BiomeRule forest;
	forest.biome_id = 1;
	forest.name = "Ancient Forest";
	forest.height_base = 12.0f;
	forest.height_amplitude = 22.0f;
	forest.noise_frequency = 0.0028f;
	forest.splat_flat_layer = 1;
	forest.foliage_density = 0.90f;
	forest.weather_profile = "misty";
	forest.ambient_audio_profile = "forest_birds";
	forest.map_color = Color(0.16f, 0.44f, 0.22f, 1.0f);
	rules[1] = forest;

	BiomeRule mountains;
	mountains.biome_id = 2;
	mountains.name = "Alpine Peaks";
	mountains.height_base = 34.0f;
	mountains.height_amplitude = 68.0f;
	mountains.noise_frequency = 0.0036f;
	mountains.splat_flat_layer = 2;
	mountains.splat_slope_layer = 2;
	mountains.foliage_density = 0.12f;
	mountains.foliage_max_slope_deg = 22.0f;
	mountains.weather_profile = "snow_wind";
	mountains.ambient_audio_profile = "mountain_gale";
	mountains.map_color = Color(0.68f, 0.70f, 0.74f, 1.0f);
	rules[2] = mountains;

	BiomeRule coast;
	coast.biome_id = 3;
	coast.name = "Golden Coast";
	coast.height_base = 1.5f;
	coast.height_amplitude = 4.5f;
	coast.noise_frequency = 0.0018f;
	coast.splat_flat_layer = 3;
	coast.foliage_density = 0.18f;
	coast.weather_profile = "coastal_breeze";
	coast.ambient_audio_profile = "ocean_waves";
	coast.map_color = Color(0.84f, 0.76f, 0.48f, 1.0f);
	rules[3] = coast;
}

void HybridWorldRuleSet::set_biome_rule(int p_biome_id, const Dictionary &p_rule) {
	int bid = CLAMP(p_biome_id, 0, 15);
	BiomeRule r = get_biome_rule_native(bid);
	r.biome_id = bid;
	if (p_rule.has("name")) {
		r.name = String(p_rule["name"]);
	}
	if (p_rule.has("height_base")) {
		r.height_base = float(p_rule["height_base"]);
	}
	if (p_rule.has("height_amplitude")) {
		r.height_amplitude = float(p_rule["height_amplitude"]);
	}
	if (p_rule.has("noise_frequency")) {
		r.noise_frequency = float(p_rule["noise_frequency"]);
	}
	if (p_rule.has("foliage_density")) {
		r.foliage_density = float(p_rule["foliage_density"]);
	}
	if (p_rule.has("foliage_max_slope_deg")) {
		r.foliage_max_slope_deg = float(p_rule["foliage_max_slope_deg"]);
	}
	if (p_rule.has("weather_profile")) {
		r.weather_profile = String(p_rule["weather_profile"]);
	}
	if (p_rule.has("ambient_audio_profile")) {
		r.ambient_audio_profile = String(p_rule["ambient_audio_profile"]);
	}
	if (p_rule.has("map_color")) {
		r.map_color = Color(p_rule["map_color"]);
	}
	rules[bid] = r;
}

HybridWorldRuleSet::BiomeRule HybridWorldRuleSet::get_biome_rule_native(int p_biome_id) const {
	if (const BiomeRule *ptr = rules.getptr(p_biome_id)) {
		return *ptr;
	}
	if (const BiomeRule *def = rules.getptr(0)) {
		return *def;
	}
	return BiomeRule();
}

Dictionary HybridWorldRuleSet::get_biome_rule(int p_biome_id) const {
	BiomeRule r = get_biome_rule_native(p_biome_id);
	Dictionary d;
	d["biome_id"] = r.biome_id;
	d["name"] = r.name;
	d["height_base"] = r.height_base;
	d["height_amplitude"] = r.height_amplitude;
	d["noise_frequency"] = r.noise_frequency;
	d["splat_flat_layer"] = r.splat_flat_layer;
	d["splat_slope_layer"] = r.splat_slope_layer;
	d["foliage_density"] = r.foliage_density;
	d["foliage_max_slope_deg"] = r.foliage_max_slope_deg;
	d["weather_profile"] = r.weather_profile;
	d["ambient_audio_profile"] = r.ambient_audio_profile;
	d["map_color"] = r.map_color;
	return d;
}

PackedInt32Array HybridWorldRuleSet::get_biome_ids() const {
	PackedInt32Array out;
	for (const KeyValue<int, BiomeRule> &kv : rules) {
		out.push_back(kv.key);
	}
	return out;
}

void HybridWorldRuleSet::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_biome_rule", "biome_id", "rule"), &HybridWorldRuleSet::set_biome_rule);
	ClassDB::bind_method(D_METHOD("get_biome_rule", "biome_id"), &HybridWorldRuleSet::get_biome_rule);
	ClassDB::bind_method(D_METHOD("get_biome_ids"), &HybridWorldRuleSet::get_biome_ids);
	ClassDB::bind_method(D_METHOD("get_biome_count"), &HybridWorldRuleSet::get_biome_count);
}
