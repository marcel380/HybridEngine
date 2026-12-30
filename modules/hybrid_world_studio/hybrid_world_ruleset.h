/**************************************************************************/
/*  hybrid_world_ruleset.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/io/resource.h"
#include "core/templates/hash_map.h"
#include "core/variant/dictionary.h"

// HybridWorldStudio Phase 1 MVP: Human-readable biome rules (relief, auto-textures, foliage recipes, weather/audio).
class HybridWorldRuleSet : public Resource {
	GDCLASS(HybridWorldRuleSet, Resource);

public:
	struct BiomeRule {
		int biome_id = 0;
		String name = "Plains";
		float height_base = 4.0f;
		float height_amplitude = 14.0f;
		float noise_frequency = 0.0022f;
		int splat_flat_layer = 0;
		int splat_slope_layer = 2;
		float foliage_density = 0.45f; // Instances per 100 m^2.
		float foliage_max_slope_deg = 32.0f;
		String weather_profile = "clear";
		String ambient_audio_profile = "wind_plains";
		Color map_color = Color(0.32f, 0.64f, 0.28f, 1.0f);
	};

private:
	HashMap<int, BiomeRule> rules;

	void _init_default_biomes();

protected:
	static void _bind_methods();

public:
	void set_biome_rule(int p_biome_id, const Dictionary &p_rule);
	Dictionary get_biome_rule(int p_biome_id) const;
	BiomeRule get_biome_rule_native(int p_biome_id) const;
	PackedInt32Array get_biome_ids() const;
	int get_biome_count() const { return rules.size(); }

	HybridWorldRuleSet();
};
