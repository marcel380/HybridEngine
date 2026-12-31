/**************************************************************************/
/*  hybrid_learning_tools.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_learning_tools.h"
#include "hybrid_wizard_doctor.h"

#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/resource_saver.h"
#include "core/object/class_db.h"
#include "scene/main/node.h"
#include "scene/resources/packed_scene.h"
#include "scene/resources/shader.h"
#include "servers/rendering/rendering_server.h"

// ============================================================================
// P081: HybridSampleLauncher
// ============================================================================

PackedStringArray HybridSampleLauncher::get_supported_topics() {
	return PackedStringArray({ "Water", "Sky", "Terrain", "Toon", "Combat", "Dialogue", "AI", "Audio" });
}

String HybridSampleLauncher::get_sample_topic_for_class(const String &p_class_name) {
	if (p_class_name.is_empty()) {
		return String();
	}
	String low = p_class_name.to_lower();
	if (low.contains("water") || low.contains("shore") || low.contains("buoyancy") || low.contains("river")) {
		return "Water";
	}
	if (low.contains("sky") || low.contains("weather") || low.contains("atmosphere") || low.contains("froxel") || low.contains("ddgi") || low.contains("reflection")) {
		return "Sky";
	}
	if (low.contains("terrain") || low.contains("world") || low.contains("foliage") || low.contains("voxel") || low.contains("hlod") || low.contains("impostor") || low.contains("biome")) {
		return "Terrain";
	}
	if (low.contains("toon") || low.contains("outline") || low.contains("material") || low.contains("postfx") || low.contains("vfx") || low.contains("shader")) {
		return "Toon";
	}
	if (low.contains("combat") || low.contains("elemental") || low.contains("destructible") || low.contains("hitstop") || low.contains("locomotion") || low.contains("camera")) {
		return "Combat";
	}
	if (low.contains("dialogue") || low.contains("quest") || low.contains("inventory") || low.contains("save") || low.contains("data")) {
		return "Dialogue";
	}
	if (low.contains("behavior") || low.contains("squad") || low.contains("crowd") || low.contains("nav") || low.contains("schedule") || low.contains("ai") || low.contains("spawner")) {
		return "AI";
	}
	if (low.contains("audio") || low.contains("music") || low.contains("acoustic") || low.contains("soundscape")) {
		return "Audio";
	}
	if (p_class_name.begins_with("Hybrid")) {
		return "Water";
	}
	return String();
}

Node *HybridSampleLauncher::create_sample_for_class(const String &p_class_name) {
	String topic = get_sample_topic_for_class(p_class_name);
	if (topic.is_empty()) {
		return nullptr;
	}
	return HybridStarterKit::create_sample_scene(topic);
}

static void _set_owner_recursive(Node *p_node, Node *p_owner) {
	if (!p_node) {
		return;
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		Node *c = p_node->get_child(i);
		c->set_owner(p_owner);
		_set_owner_recursive(c, p_owner);
	}
}

String HybridSampleLauncher::save_sample_scene(const String &p_topic, const String &p_save_path) {
	String topic = p_topic.is_empty() ? String("Water") : p_topic;
	Node *root = HybridStarterKit::create_sample_scene(topic);
	if (!root) {
		return String();
	}
	_set_owner_recursive(root, root);

	Ref<PackedScene> packed;
	packed.instantiate();
	Error perr = packed->pack(root);
	memdelete(root);
	if (perr != OK) {
		return String();
	}

	String out_path = p_save_path;
	if (out_path.is_empty()) {
		DirAccess::make_dir_recursive_absolute("user://hybrid_samples");
		out_path = "user://hybrid_samples/sample_" + topic.to_lower() + ".tscn";
	} else {
		DirAccess::make_dir_recursive_absolute(out_path.get_base_dir());
	}
	Error serr = ResourceSaver::save(packed, out_path);
	return (serr == OK) ? out_path : String();
}

void HybridSampleLauncher::_bind_methods() {
	ClassDB::bind_static_method("HybridSampleLauncher", D_METHOD("get_supported_topics"), &HybridSampleLauncher::get_supported_topics);
	ClassDB::bind_static_method("HybridSampleLauncher", D_METHOD("get_sample_topic_for_class", "class_name"), &HybridSampleLauncher::get_sample_topic_for_class);
	ClassDB::bind_static_method("HybridSampleLauncher", D_METHOD("create_sample_for_class", "class_name"), &HybridSampleLauncher::create_sample_for_class);
	ClassDB::bind_static_method("HybridSampleLauncher", D_METHOD("save_sample_scene", "topic", "save_path"), &HybridSampleLauncher::save_sample_scene, DEFVAL(String()));
}

// ============================================================================
// P082: HybridCookbookRecipes
// ============================================================================

PackedStringArray HybridCookbookRecipes::get_recipe_names() {
	return PackedStringArray({ "navigable_river", "multi_phase_boss", "weather_with_roofs", "fft_ocean_with_boat" });
}

Dictionary HybridCookbookRecipes::get_recipe(const String &p_recipe_name) {
	Dictionary d;
	String key = p_recipe_name.strip_edges().to_lower();
	PackedStringArray steps;
	PackedStringArray nodes;

	if (key == "navigable_river") {
		d["title"] = "Navigable River with Current & Boat Buoyancy";
		nodes = PackedStringArray({ "HybridTerrain3D", "HybridSplineRiver3D", "HybridWater3D", "HybridBuoyancyBody3D" });
		steps.push_back("1. Add HybridTerrain3D (or bake via HybridWorldStudio) and carve the riverbed using a HybridSplineRiver3D path.");
		steps.push_back("2. Set HybridWater3D water_mode = WATER_MODE_CALM_LAKE_RIVER (keeps 0% artificial white foam on collisions).");
		steps.push_back("3. Assign flow_velocity or a painted flow_map texture matching the downstream direction.");
		steps.push_back("4. Attach HybridBuoyancyBody3D (or RigidBody3D) to your boat mesh and verify buoyancy_strength and water_drag.");
	} else if (key == "multi_phase_boss") {
		d["title"] = "Multi-Phase Boss Encounter with Dynamic Music";
		nodes = PackedStringArray({ "HybridCombatKit", "HybridSquadDirector", "HybridMusicDirector", "HybridFlowTrigger3D" });
		steps.push_back("1. Place a HybridFlowTrigger3D covering the boss arena to start combat on player entry.");
		steps.push_back("2. Configure HybridCombatKit hitboxes, posture/stagger thresholds, and phase HP transitions (e.g. 60% and 25%).");
		steps.push_back("3. Connect phase transition signals to HybridMusicDirector intensity layers for seamless musical escalation.");
		steps.push_back("4. Use HybridDebugConsole instant zone reset (P049) to iterate phase timings in seconds.");
	} else if (key == "weather_with_roofs") {
		d["title"] = "Day/Night Weather Cycle with 0% Rain Under Roofs";
		nodes = PackedStringArray({ "HybridSkyWeather3D", "HybridWeatherOcclusion", "HybridSurfaceWeatherFX", "HybridSoftwareDDGI" });
		steps.push_back("1. Add HybridSkyWeather3D with hillaire_atmosphere_enabled = true and volumetric_clouds_enabled = true.");
		steps.push_back("2. Add HybridWeatherOcclusion centered on the player/camera so roofs, bridges, and caves rasterize into the height map.");
		steps.push_back("3. Pair HybridSurfaceWeatherFX and pass the HybridWeatherOcclusion node to step_fx() so rain ripples only spawn outside.");
		steps.push_back("4. Optionally add HybridSoftwareDDGI linked to HybridSkyWeather3D for reactive software diffuse bounce without HW-RT.");
	} else if (key == "fft_ocean_with_boat") {
		d["title"] = "Deep Ocean FFT (JONSWAP) with Automatic Shore SDF & Boat";
		nodes = PackedStringArray({ "HybridWater3D", "HybridShoreSDF", "HybridBuoyancyBody3D", "HybridReflectionBlender" });
		steps.push_back("1. Set HybridWater3D water_mode = WATER_MODE_OCEAN_FFT, ocean_fetch_km = 80..150, and wave_height = 0.8..1.4.");
		steps.push_back("2. Create a HybridShoreSDF resource and call bake_from_terrain() or bake_from_heightmap(), then assign water.shore_sdf.");
		steps.push_back("3. Tune shore_wave_damping_distance (18 m) and ocean_foam_jacobian_threshold so crests and coastline breakers read naturally.");
		steps.push_back("4. Drop a RigidBody3D / HybridBuoyancyBody3D boat: get_water_height_at() automatically matches the live FFT swells.");
	} else {
		d["found"] = false;
		return d;
	}

	d["found"] = true;
	d["id"] = key;
	d["nodes"] = nodes;
	d["steps"] = steps;
	return d;
}

void HybridCookbookRecipes::_bind_methods() {
	ClassDB::bind_static_method("HybridCookbookRecipes", D_METHOD("get_recipe_names"), &HybridCookbookRecipes::get_recipe_names);
	ClassDB::bind_static_method("HybridCookbookRecipes", D_METHOD("get_recipe", "recipe_name"), &HybridCookbookRecipes::get_recipe);
}

// ============================================================================
// P084: HybridGPUBudgetGuide
// ============================================================================

PackedStringArray HybridGPUBudgetGuide::get_profile_names() {
	return PackedStringArray({ "RX_580_8GB", "STEAM_DECK_800P", "RTX_3060_PLUS" });
}

Dictionary HybridGPUBudgetGuide::get_profile(const String &p_profile_name) {
	Dictionary d;
	String key = p_profile_name.strip_edges().to_upper();
	Dictionary sub;

	if (key == "STEAM_DECK_800P") {
		d["profile"] = "STEAM_DECK_800P";
		d["target_resolution"] = Vector2i(1280, 800);
		d["target_fps"] = 40;
		d["frame_budget_ms"] = 25.0;
		d["vram_budget_mb"] = 4096.0;
		d["max_draw_calls"] = 1200;
		d["recommended_upscaler"] = "FSR 2.2 Balanced (0.59x)";
		d["allow_hw_rt"] = false;
		d["forbid_msaa4x_plus_sdfgi"] = true;
		sub["render"] = 13.0;
		sub["water"] = 2.0;
		sub["world"] = 3.5;
		sub["physics"] = 2.5;
		sub["ai"] = 2.0;
		sub["audio"] = 1.0;
	} else if (key == "RTX_3060_PLUS") {
		d["profile"] = "RTX_3060_PLUS";
		d["target_resolution"] = Vector2i(2560, 1440);
		d["target_fps"] = 60;
		d["frame_budget_ms"] = 16.6;
		d["vram_budget_mb"] = 8192.0;
		d["max_draw_calls"] = 3000;
		d["recommended_upscaler"] = "FSR 2.2 Quality (0.67x) or Native";
		d["allow_hw_rt"] = true;
		d["forbid_msaa4x_plus_sdfgi"] = false;
		sub["render"] = 9.0;
		sub["water"] = 1.8;
		sub["world"] = 2.2;
		sub["physics"] = 1.5;
		sub["ai"] = 1.2;
		sub["audio"] = 0.6;
	} else {
		// Default reference hardware: AMD Radeon RX 580 2048SP 8 GB.
		d["profile"] = "RX_580_8GB";
		d["target_resolution"] = Vector2i(1920, 1080);
		d["target_fps"] = 60;
		d["frame_budget_ms"] = 16.6;
		d["vram_budget_mb"] = 5632.0; // <= 5.5 GB safe ceiling on 8 GB VRAM.
		d["max_draw_calls"] = 1800;
		d["recommended_upscaler"] = "FSR 2.2 Quality (0.67x) + HybridDRSController";
		d["allow_hw_rt"] = false;
		d["forbid_msaa4x_plus_sdfgi"] = true;
		sub["render"] = 8.5;
		sub["water"] = 1.6;
		sub["world"] = 2.4;
		sub["physics"] = 1.8;
		sub["ai"] = 1.3;
		sub["audio"] = 0.7;
	}
	d["subsystem_budgets_ms"] = sub;
	return d;
}

String HybridGPUBudgetGuide::detect_recommended_profile() {
	if (RenderingServer *rs = RenderingServer::get_singleton()) {
		String gpu = rs->get_video_adapter_name().to_lower();
		if (gpu.contains("vangogh") || gpu.contains("custom gpu 0405") || gpu.contains("steam deck")) {
			return "STEAM_DECK_800P";
		}
		if (gpu.contains("rtx 30") || gpu.contains("rtx 40") || gpu.contains("rtx 50") || gpu.contains("rx 67") || gpu.contains("rx 68") || gpu.contains("rx 7")) {
			return "RTX_3060_PLUS";
		}
	}
	return "RX_580_8GB";
}

Dictionary HybridGPUBudgetGuide::evaluate_frame_against_profile(const String &p_profile_name, const Dictionary &p_measured_metrics) {
	Dictionary prof = get_profile(p_profile_name);
	Dictionary budgets = prof["subsystem_budgets_ms"];
	double frame_budget = double(prof["frame_budget_ms"]);
	double vram_budget = double(prof["vram_budget_mb"]);
	int max_dc = int(prof["max_draw_calls"]);

	double avg_ms = double(p_measured_metrics.get("avg_frame_ms", 0.0));
	double vram_mb = double(p_measured_metrics.get("vram_mb", 0.0));
	int draw_calls = int(p_measured_metrics.get("draw_calls", 0));

	PackedStringArray violations;
	if (avg_ms > frame_budget) {
		violations.push_back(vformat("Frame time %.2f ms exceeds %s budget (%.2f ms).", avg_ms, String(prof["profile"]), frame_budget));
	}
	if (vram_mb > vram_budget) {
		violations.push_back(vformat("VRAM %.1f MB exceeds safe ceiling %.0f MB.", vram_mb, vram_budget));
	}
	if (draw_calls > max_dc) {
		violations.push_back(vformat("Draw calls (%d) exceed target cap (%d).", draw_calls, max_dc));
	}

	Dictionary deltas;
	Array sub_keys = budgets.keys();
	for (int i = 0; i < sub_keys.size(); i++) {
		String k = String(sub_keys[i]);
		if (p_measured_metrics.has(k)) {
			double m = double(p_measured_metrics[k]);
			double b = double(budgets[k]);
			deltas[k] = m - b;
			if (m > b) {
				violations.push_back(vformat("Subsystem '%s' %.2f ms > %.2f ms budget.", k, m, b));
			}
		}
	}

	Dictionary res;
	res["profile"] = prof["profile"];
	res["within_budget"] = violations.is_empty();
	res["violations"] = violations;
	res["subsystem_deltas_ms"] = deltas;
	return res;
}

void HybridGPUBudgetGuide::_bind_methods() {
	ClassDB::bind_static_method("HybridGPUBudgetGuide", D_METHOD("get_profile_names"), &HybridGPUBudgetGuide::get_profile_names);
	ClassDB::bind_static_method("HybridGPUBudgetGuide", D_METHOD("get_profile", "profile_name"), &HybridGPUBudgetGuide::get_profile);
	ClassDB::bind_static_method("HybridGPUBudgetGuide", D_METHOD("detect_recommended_profile"), &HybridGPUBudgetGuide::detect_recommended_profile);
	ClassDB::bind_static_method("HybridGPUBudgetGuide", D_METHOD("evaluate_frame_against_profile", "profile_name", "measured_metrics"), &HybridGPUBudgetGuide::evaluate_frame_against_profile);
}

// ============================================================================
// P085: HybridShaderCookbook
// ============================================================================

namespace hybrid_cookbook_shaders {

static const char *SHADER_LAVA = R"GLSL(
// HybridShaderCookbook: Molten Flowing Lava with Cooling Basalt Crust
shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;

uniform vec2 u_flow_speed = vec2(0.08, 0.14);
uniform float u_scale = 3.5;
uniform vec3 u_crust_color : source_color = vec3(0.08, 0.06, 0.06);
uniform vec3 u_magma_color : source_color = vec3(1.0, 0.34, 0.04);
uniform float u_emission_strength = 4.2;

float hash21(vec2 p) {
	p = fract(p * vec2(127.1, 311.7));
	p += dot(p, p + 34.5);
	return fract(p.x * p.y);
}

float vnoise(vec2 p) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	vec2 u = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash21(i), hash21(i + vec2(1.0, 0.0)), u.x),
	           mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), u.x), u.y);
}

float fbm(vec2 p) {
	return 0.54 * vnoise(p) + 0.28 * vnoise(p * 2.07 + vec2(5.1, 2.3)) + 0.18 * vnoise(p * 4.19 - vec2(1.7, 6.4));
}

void fragment() {
	vec2 uv = UV * u_scale + u_flow_speed * TIME;
	float warp = fbm(uv * 1.4 - u_flow_speed * TIME * 0.5);
	float heat = fbm(uv + vec2(warp * 1.35, -warp * 1.1));
	float crack = smoothstep(0.42, 0.72, heat);
	ALBEDO = mix(u_crust_color, u_magma_color * 0.4, crack);
	ROUGHNESS = mix(0.88, 0.25, crack);
	EMISSION = mix(vec3(0.0), u_magma_color * (0.7 + 0.6 * crack), crack) * u_emission_strength;
}
)GLSL";

static const char *SHADER_REFRACTIVE_GLASS = R"GLSL(
// HybridShaderCookbook: Physically Inspired Refractive Crystal / Glass
shader_type spatial;
render_mode blend_mix, depth_draw_opaque, specular_schlick_ggx;

uniform sampler2D screen_tex : hint_screen_texture, repeat_disable, filter_linear_mipmap;
uniform vec3 u_tint : source_color = vec3(0.84, 0.94, 0.98);
uniform float u_ior_refraction = 0.035;
uniform float u_roughness = 0.04;
uniform float u_fresnel_power = 4.5;

void fragment() {
	float ndv = clamp(dot(normalize(NORMAL), normalize(VIEW)), 0.0, 1.0);
	float fresnel = clamp(0.04 + 0.96 * pow(1.0 - ndv, u_fresnel_power), 0.0, 1.0);
	vec2 refr_uv = clamp(SCREEN_UV - NORMAL.xy * u_ior_refraction, vec2(0.002), vec2(0.998));
	vec3 bg = texture(screen_tex, refr_uv).rgb * u_tint;
	ALBEDO = u_tint * 0.15;
	EMISSION = bg * (1.0 - fresnel * 0.75);
	ROUGHNESS = u_roughness;
	METALLIC = 0.05;
	SPECULAR = 0.65;
	ALPHA = clamp(0.22 + fresnel * 0.78, 0.0, 1.0);
}
)GLSL";

static const char *SHADER_MAGIC_PORTAL = R"GLSL(
// HybridShaderCookbook: Swirling Vortex Magic Portal
shader_type spatial;
render_mode blend_mix, unshaded, cull_disabled;

uniform vec3 u_core_color : source_color = vec3(0.18, 0.68, 1.0);
uniform vec3 u_rim_color : source_color = vec3(0.65, 0.25, 1.0);
uniform float u_swirl_speed = 2.2;
uniform float u_intensity = 3.0;

void fragment() {
	vec2 p = UV * 2.0 - vec2(1.0);
	float r = length(p);
	float ang = atan(p.y, p.x);
	float spiral = sin(ang * 5.0 + r * 12.0 - TIME * u_swirl_speed) * 0.5 + 0.5;
	float ring = smoothstep(0.98, 0.72, r) * smoothstep(0.12, 0.55, r);
	float mask = smoothstep(1.0, 0.78, r);
	vec3 col = mix(u_core_color, u_rim_color, smoothstep(0.25, 0.85, r));
	ALBEDO = col * (0.45 + 0.55 * spiral) * u_intensity;
	ALPHA = clamp(mask * (0.45 + 0.55 * ring + 0.25 * spiral), 0.0, 1.0);
}
)GLSL";

static const char *SHADER_SPARKLING_SNOW = R"GLSL(
// HybridShaderCookbook: Sparkling Snow with View-Dependent Micro-Glints & Cool SSS
shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;

uniform vec3 u_snow_albedo : source_color = vec3(0.93, 0.96, 0.99);
uniform vec3 u_sss_tint : source_color = vec3(0.55, 0.78, 0.96);
uniform float u_sparkle_density = 180.0;
uniform float u_sparkle_strength = 1.6;

float hash31(vec3 p) {
	p = fract(p * 0.1031);
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}

void fragment() {
	float ndv = clamp(dot(normalize(NORMAL), normalize(VIEW)), 0.0, 1.0);
	vec3 cell = floor(vec3(UV * u_sparkle_density, floor((VIEW.x + VIEW.y) * 14.0)));
	float glint = smoothstep(0.978, 0.998, hash31(cell)) * u_sparkle_strength;
	ALBEDO = mix(u_snow_albedo, u_sss_tint, (1.0 - ndv) * 0.18);
	ROUGHNESS = mix(0.68, 0.12, clamp(glint, 0.0, 1.0));
	EMISSION = vec3(0.95, 0.98, 1.0) * glint;
}
)GLSL";

static const char *SHADER_ENERGY_SHIELD = R"GLSL(
// HybridShaderCookbook: Hexagonal Fresnel Energy Shield with Intersection Glow
shader_type spatial;
render_mode blend_add, unshaded, cull_disabled, depth_draw_never;

uniform sampler2D depth_tex : hint_depth_texture, repeat_disable, filter_nearest;
uniform vec3 u_shield_color : source_color = vec3(0.15, 0.78, 1.0);
uniform float u_fresnel_power = 3.2;
uniform float u_pulse_speed = 2.4;

void fragment() {
	float ndv = clamp(dot(normalize(NORMAL), normalize(VIEW)), 0.0, 1.0);
	float rim = pow(1.0 - ndv, u_fresnel_power);
	float scan = 0.65 + 0.35 * sin(UV.y * 42.0 - TIME * u_pulse_speed);

	float raw_d = texture(depth_tex, SCREEN_UV).r;
	vec4 bg_v = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, raw_d, 1.0);
	bg_v.xyz /= bg_v.w;
	float inter = 1.0 - smoothstep(0.0, 0.65, max(-bg_v.z - (-VERTEX.z), 0.0));

	float energy = clamp(rim * 1.15 + inter * 1.35 + 0.08 * scan, 0.0, 2.0);
	ALBEDO = u_shield_color * energy * 1.4;
	ALPHA = clamp(energy * 0.75, 0.0, 0.95);
}
)GLSL";

static const char *SHADER_LOW_GROUND_FOG = R"GLSL(
// HybridShaderCookbook: Soft Rolling Low Ground Fog with Depth Feathering
shader_type spatial;
render_mode blend_mix, unshaded, cull_disabled, depth_draw_never;

uniform sampler2D depth_tex : hint_depth_texture, repeat_disable, filter_nearest;
uniform vec3 u_fog_color : source_color = vec3(0.76, 0.84, 0.92);
uniform float u_opacity = 0.42;
uniform vec2 u_drift_speed = vec2(0.03, 0.015);

float hash21(vec2 p) {
	p = fract(p * vec2(127.1, 311.7));
	p += dot(p, p + 34.5);
	return fract(p.x * p.y);
}

float vnoise(vec2 p) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	vec2 u = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash21(i), hash21(i + vec2(1.0, 0.0)), u.x),
	           mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), u.x), u.y);
}

void fragment() {
	float n1 = vnoise(UV * 4.5 + u_drift_speed * TIME);
	float n2 = vnoise(UV * 9.0 - u_drift_speed * TIME * 1.4);
	float mist = clamp(n1 * 0.65 + n2 * 0.35, 0.0, 1.0);
	float edge = smoothstep(0.0, 0.25, UV.x) * smoothstep(1.0, 0.75, UV.x) * smoothstep(0.0, 0.25, UV.y) * smoothstep(1.0, 0.75, UV.y);

	float raw_d = texture(depth_tex, SCREEN_UV).r;
	vec4 bg_v = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, raw_d, 1.0);
	bg_v.xyz /= bg_v.w;
	float soft_depth = smoothstep(0.0, 1.4, max(-bg_v.z - (-VERTEX.z), 0.0));

	ALBEDO = u_fog_color;
	ALPHA = clamp(mist * edge * soft_depth * u_opacity, 0.0, 0.85);
}
)GLSL";

} // namespace hybrid_cookbook_shaders

PackedStringArray HybridShaderCookbook::get_shader_names() {
	return PackedStringArray({ "lava", "refractive_glass", "magic_portal", "sparkling_snow", "energy_shield", "low_ground_fog" });
}

String HybridShaderCookbook::get_shader_description(const String &p_name) {
	String k = p_name.strip_edges().to_lower();
	if (k == "lava") {
		return "Molten flowing lava with domain-warped cooling basalt crust and emissive magma cracks.";
	}
	if (k == "refractive_glass") {
		return "Refractive crystal/glass with screen-space distortion, Fresnel reflection, and clean tint.";
	}
	if (k == "magic_portal") {
		return "Animated swirling vortex portal with dual-color energy rim and alpha mask.";
	}
	if (k == "sparkling_snow") {
		return "Sparkling snow surface with view-dependent micro-glints and subtle cool SSS.";
	}
	if (k == "energy_shield") {
		return "Additive Fresnel forcefield with depth-buffer geometry intersection rim highlight.";
	}
	if (k == "low_ground_fog") {
		return "Rolling low-lying ground mist with soft depth feathering and edge fade.";
	}
	return String();
}

String HybridShaderCookbook::get_shader_code(const String &p_name) {
	String k = p_name.strip_edges().to_lower();
	if (k == "lava") {
		return String(hybrid_cookbook_shaders::SHADER_LAVA);
	}
	if (k == "refractive_glass") {
		return String(hybrid_cookbook_shaders::SHADER_REFRACTIVE_GLASS);
	}
	if (k == "magic_portal") {
		return String(hybrid_cookbook_shaders::SHADER_MAGIC_PORTAL);
	}
	if (k == "sparkling_snow") {
		return String(hybrid_cookbook_shaders::SHADER_SPARKLING_SNOW);
	}
	if (k == "energy_shield") {
		return String(hybrid_cookbook_shaders::SHADER_ENERGY_SHIELD);
	}
	if (k == "low_ground_fog") {
		return String(hybrid_cookbook_shaders::SHADER_LOW_GROUND_FOG);
	}
	return String();
}

Ref<ShaderMaterial> HybridShaderCookbook::create_shader_material(const String &p_name) {
	String code = get_shader_code(p_name);
	if (code.is_empty()) {
		return Ref<ShaderMaterial>();
	}
	Ref<Shader> sh;
	sh.instantiate();
	sh->set_code(code);
	Ref<ShaderMaterial> mat;
	mat.instantiate();
	mat->set_shader(sh);
	return mat;
}

Error HybridShaderCookbook::save_shader_to_file(const String &p_name, const String &p_path) {
	String code = get_shader_code(p_name);
	ERR_FAIL_COND_V(code.is_empty(), ERR_INVALID_PARAMETER);
	ERR_FAIL_COND_V(p_path.is_empty(), ERR_INVALID_PARAMETER);
	DirAccess::make_dir_recursive_absolute(p_path.get_base_dir());
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);
	f->store_string(code);
	f->close();
	return OK;
}

void HybridShaderCookbook::_bind_methods() {
	ClassDB::bind_static_method("HybridShaderCookbook", D_METHOD("get_shader_names"), &HybridShaderCookbook::get_shader_names);
	ClassDB::bind_static_method("HybridShaderCookbook", D_METHOD("get_shader_description", "name"), &HybridShaderCookbook::get_shader_description);
	ClassDB::bind_static_method("HybridShaderCookbook", D_METHOD("get_shader_code", "name"), &HybridShaderCookbook::get_shader_code);
	ClassDB::bind_static_method("HybridShaderCookbook", D_METHOD("create_shader_material", "name"), &HybridShaderCookbook::create_shader_material);
	ClassDB::bind_static_method("HybridShaderCookbook", D_METHOD("save_shader_to_file", "name", "path"), &HybridShaderCookbook::save_shader_to_file);
}
