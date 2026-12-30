/**************************************************************************/
/*  hybrid_water_3d.cpp                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_water_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/object.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/area_3d.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/physics_body_3d.h"
#include "scene/3d/physics/rigid_body_3d.h"
#include "scene/gui/color_rect.h"
#include "scene/main/canvas_layer.h"
#include "scene/main/viewport.h"

namespace {

// 4 smooth long-wavelength Gerstner swells for vertex displacement + CPU buoyancy
// (wavelengths stay well above mesh spacing -> ZERO triangular/cubic mesh facets!).
// Fine waves and capillary ripples are evaluated analytically PER PIXEL in fragment().
constexpr int GERSTNER_WAVE_COUNT = 4;
constexpr float WAVE_ANGLE_OFFSETS[GERSTNER_WAVE_COUNT] = { 0.0f, 0.46f, -0.63f, 1.18f };
constexpr float WAVE_AMP_WEIGHTS[GERSTNER_WAVE_COUNT] = { 0.42f, 0.28f, 0.19f, 0.11f };
constexpr float WAVE_FREQ_MULTS[GERSTNER_WAVE_COUNT] = { 0.72f, 1.03f, 1.41f, 1.87f };
constexpr float WAVE_SPEED_MULTS[GERSTNER_WAVE_COUNT] = { 0.92f, 1.08f, 1.24f, 1.42f };

// Built-in Forward+ / Vulkan / D3D12 silky liquid water shader:
// - Smooth 4-swell Gerstner vertex displacement (zero polygonal/cubic faceting)
// - Per-pixel C-infinity analytical normals (4 Gerstner swells + 10 rotated smooth capillary wavelets + 32 interactive contact ripples — ZERO grid value-noise!)
// - Zero white foam by default (no white halo on collisions, crests, or wakes)
// - True RGB Beer-Lambert volumetric depth absorption, anti-bleed refraction, soft aquamarine caustics, and Snell's Window from below.
static const char *HYBRID_WATER_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode blend_mix, depth_draw_always, cull_disabled, diffuse_burley, specular_schlick_ggx;

uniform sampler2D depth_texture : hint_depth_texture, repeat_disable, filter_nearest;
uniform sampler2D screen_texture : hint_screen_texture, repeat_disable, filter_linear_mipmap;

uniform float u_time = 0.0;
uniform float u_wind_speed = 6.5;
uniform vec2 u_wind_dir = vec2(0.82, 0.57);
uniform float u_wave_height = 0.38;
uniform float u_choppiness = 0.55;
uniform float u_wave_freq = 0.22;

uniform vec3 u_shallow_color : source_color = vec3(0.025, 0.23, 0.28);
uniform vec3 u_deep_color : source_color = vec3(0.005, 0.032, 0.078);
uniform vec3 u_foam_color : source_color = vec3(0.75, 0.88, 0.94);
uniform float u_clarity = 0.34;
uniform float u_refraction_strength = 0.038;
uniform float u_roughness = 0.065;
uniform float u_metallic = 0.05;
uniform float u_fresnel_power = 4.6;
uniform float u_sss_strength = 0.32;

uniform float u_shore_foam_depth = 0.0;
uniform float u_crest_foam_threshold = 0.95;
uniform float u_foam_intensity = 0.0;
uniform float u_caustics_strength = 0.16;

// HybridWater3D v2: Flowmaps & River Current advection (zero white foam!)
uniform vec2 u_flow_velocity = vec2(0.0, 0.0);
uniform float u_flow_strength = 1.0;
uniform sampler2D u_flow_map : filter_linear, repeat_enable;
uniform bool u_has_flow_map = false;
uniform vec2 u_water_size = vec2(64.0, 64.0);

uniform vec4 u_ripple_pos_time[32];
uniform vec4 u_ripple_params[32];

varying vec3 v_world_pos;
varying vec2 v_base_xz;
varying float v_wave_crest;

vec2 rot2(vec2 v, float a) {
	float c = cos(a);
	float s = sin(a);
	return vec2(v.x * c - v.y * s, v.x * s + v.y * c);
}

// Smooth C-infinity trigonometric caustics (no square noise lattice!)
float smooth_caustics(vec2 xz, float t) {
	float s1 = sin(xz.x * 1.45 + xz.y * 0.85 + t * 1.35);
	float s2 = sin(xz.x * -0.95 + xz.y * 1.62 - t * 1.12);
	float s3 = sin(xz.x * 0.62 - xz.y * 1.28 + t * 0.94);
	float s4 = sin(xz.x * 2.15 + xz.y * 1.75 - t * 1.68);
	float v = abs(s1 + s2) * 0.5 + abs(s3 + s4) * 0.5;
	return pow(clamp(1.0 - v * 0.58, 0.0, 1.0), 3.2);
}

// Evaluates exact smooth analytical gradient of the 4 Gerstner swells + 10 rotated liquid capillary wavelets.
vec2 eval_liquid_gradient(vec2 xz, vec2 wdir, float t, float wind_factor, float base_amp, float dist_aa) {
	float angles[4] = { 0.0, 0.46, -0.63, 1.18 };
	float weights[4] = { 0.42, 0.28, 0.19, 0.11 };
	float fmults[4] = { 0.72, 1.03, 1.41, 1.87 };
	float smults[4] = { 0.92, 1.08, 1.24, 1.42 };

	vec2 grad = vec2(0.0);
	for (int i = 0; i < 4; i++) {
		vec2 dir = rot2(wdir, angles[i]);
		float k = max(u_wave_freq * fmults[i], 0.01);
		float amp = base_amp * weights[i];
		float speed = sqrt(9.81 * k) * smults[i] * wind_factor * 0.42;
		float phase = dot(dir, xz) * k - t * speed;
		grad += dir * (amp * k * cos(phase));
	}

	// 10 C-infinity rotated capillary liquid wavelets (domain-warped smoothly by macro swells — ZERO grid artifacts!)
	vec2 warped_xz = xz + grad * 0.85;
	float cap_strength = clamp(0.055 + u_wind_speed * 0.008, 0.04, 0.19) * (0.22 + 0.78 * dist_aa);
	float cap_angles[10] = { 0.21, -0.34, 0.79, -1.07, 1.43, -1.69, 2.04, -2.38, 0.52, -0.88 };
	float cap_freqs[10]  = { 1.15,  1.58, 2.07,  2.69, 3.41,  4.28, 5.37,  6.72, 8.35, 10.4 };
	float cap_amps[10]   = { 0.22,  0.19, 0.16,  0.13, 0.10,  0.08, 0.06,  0.045, 0.032, 0.022 };

	for (int j = 0; j < 10; j++) {
		vec2 cdir = rot2(wdir, cap_angles[j]);
		float ck = cap_freqs[j];
		float cspeed = sqrt(9.81 * ck) * (0.36 + u_wind_speed * 0.032);
		// Fade out finest wavelets with camera distance for silky-clean horizon
		float freq_aa = (j >= 6) ? dist_aa : (0.35 + 0.65 * dist_aa);
		float cphase = dot(cdir, warped_xz) * ck - t * cspeed + float(j) * 1.7;
		// Steepened organic wave profile: exp(sin) derivative gives smooth rounded troughs & natural liquid crests
		float s = sin(cphase);
		float c = cos(cphase);
		float slope = c * exp(s * 0.45 - 0.25);
		grad += cdir * (cap_amps[j] * ck * slope * cap_strength * freq_aa * 0.28);
	}

	return grad;
}

// Evaluates exact smooth analytical gradient of the 32 interactive contact ripples per pixel!
vec2 eval_ripples_gradient(vec2 xz, float t) {
	vec2 rip_grad = vec2(0.0);
	for (int i = 0; i < 32; i++) {
		vec4 rp = u_ripple_params[i];
		if (rp.w < 0.5) {
			continue;
		}
		vec4 pt = u_ripple_pos_time[i];
		float age = t - pt.z;
		if (age < 0.0 || age > 8.0) {
			continue;
		}
		vec2 diff = xz - pt.xy;
		float dist = length(diff);
		if (dist < 0.001) {
			continue;
		}
		float speed = rp.y;
		float decay = rp.z;
		float ring_r = age * speed;
		float band = max(rp.x * (0.85 + age * 0.38), 0.45);
		float delta_r = dist - ring_r;
		float env = exp(-age * decay) * exp(-(delta_r * delta_r) / (band * band));
		if (env < 0.002) {
			continue;
		}
		float k_rip = 3.4 / max(rp.x, 0.65);
		float ph = delta_r * k_rip;
		float dh_dr = sin(ph) * k_rip * pt.w * env;
		rip_grad += (diff / dist) * dh_dr;
	}
	// Smoothly bound ripple normal slopes so collisions create organic liquid rings without white sky-glare spikes.
	float g_len = length(rip_grad);
	if (g_len > 0.0001) {
		rip_grad *= (1.0 / (1.0 + g_len * 1.45));
	}
	return rip_grad;
}

void vertex() {
	vec3 world_base = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	v_base_xz = world_base.xz;
	vec2 wdir = length(u_wind_dir) > 0.001 ? normalize(u_wind_dir) : vec2(1.0, 0.0);
	float wind_factor = clamp(0.28 + u_wind_speed * 0.115, 0.18, 3.2);
	float base_amp = u_wave_height * clamp(0.28 + u_wind_speed * 0.105, 0.16, 2.4);

	float angles[4] = { 0.0, 0.46, -0.63, 1.18 };
	float weights[4] = { 0.42, 0.28, 0.19, 0.11 };
	float fmults[4] = { 0.72, 1.03, 1.41, 1.87 };
	float smults[4] = { 0.92, 1.08, 1.24, 1.42 };

	vec3 disp = vec3(0.0);
	float crest_acc = 0.0;

	for (int i = 0; i < 4; i++) {
		vec2 dir = rot2(wdir, angles[i]);
		float k = max(u_wave_freq * fmults[i], 0.01);
		float amp = base_amp * weights[i];
		float speed = sqrt(9.81 * k) * smults[i] * wind_factor * 0.42;
		float phase = dot(dir, world_base.xz) * k - u_time * speed;
		float s = sin(phase);
		float c = cos(phase);

		float horiz = min(amp * u_choppiness * 0.36, 0.22 / k);
		disp.x += dir.x * horiz * c;
		disp.z += dir.y * horiz * c;
		disp.y += amp * s;
		crest_acc += max(s, 0.0) * weights[i];
	}

	// Interactive contact ripples & wakes (smooth Gaussian-windowed circular wave rings)
	float rip_y = 0.0;
	for (int i = 0; i < 32; i++) {
		vec4 rp = u_ripple_params[i];
		if (rp.w < 0.5) {
			continue;
		}
		vec4 pt = u_ripple_pos_time[i];
		float age = u_time - pt.z;
		if (age < 0.0 || age > 8.0) {
			continue;
		}
		float dist = length(world_base.xz - pt.xy);
		float ring_r = age * rp.y;
		float band = max(rp.x * (0.85 + age * 0.38), 0.45);
		float delta_r = dist - ring_r;
		float env = exp(-age * rp.z) * exp(-(delta_r * delta_r) / (band * band));
		if (env < 0.002) {
			continue;
		}
		float k_rip = 3.4 / max(rp.x, 0.65);
		rip_y += -cos(delta_r * k_rip) * pt.w * env;
	}

	// Smooth C-infinity soft-clamp on vertex ripple height prevents triangular polygon spikes on heavy collisions!
	float soft_rip_y = rip_y / (1.0 + abs(rip_y) * 4.5);
	disp.y += soft_rip_y;
	VERTEX += (inverse(MODEL_MATRIX) * vec4(disp, 0.0)).xyz;
	// Keep base plane up-normal for clean tangent basis; exact C-infinity surface normal is computed per pixel in fragment()!
	NORMAL = vec3(0.0, 1.0, 0.0);

	v_world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	v_wave_crest = crest_acc;
}

void fragment() {
	vec2 wdir = length(u_wind_dir) > 0.001 ? normalize(u_wind_dir) : vec2(1.0, 0.0);
	float wind_factor = clamp(0.28 + u_wind_speed * 0.115, 0.18, 3.2);
	float base_amp = u_wave_height * clamp(0.28 + u_wind_speed * 0.105, 0.16, 2.4);
	float cam_dist = length(CAMERA_POSITION_WORLD - v_world_pos);
	float dist_aa = 1.0 - smoothstep(18.0, 88.0, cam_dist);

	// Exact C-infinity per-pixel liquid normal (completely eliminates triangular/cubic facets!)
	vec2 flow_vec = u_flow_velocity * u_flow_strength;
	if (u_has_flow_map) {
		vec2 fm_uv = fract(v_world_pos.xz / max(u_water_size, vec2(1.0)) + vec2(0.5));
		vec2 fm_dir = texture(u_flow_map, fm_uv).rg * 2.0 - vec2(1.0);
		flow_vec += fm_dir * (2.5 * u_flow_strength);
	}
	vec2 advected_xz = v_world_pos.xz - flow_vec * u_time * 0.45;
	vec2 total_grad = eval_liquid_gradient(advected_xz, wdir, u_time, wind_factor, base_amp, dist_aa);
	total_grad += eval_ripples_gradient(v_world_pos.xz, u_time);

	vec3 world_n = normalize(vec3(-total_grad.x, 1.0, -total_grad.y));
	if (!FRONT_FACING) {
		world_n = -world_n;
	}
	NORMAL = normalize((VIEW_MATRIX * vec4(world_n, 0.0)).xyz);

	// Depth reconstruction (Godot 4.x Forward+ Vulkan/D3D12)
	float raw_depth = texture(depth_texture, SCREEN_UV).r;
	vec4 bg_view = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, raw_depth, 1.0);
	bg_view.xyz /= bg_view.w;
	float scene_depth = -bg_view.z;
	float water_depth = -VERTEX.z;
	float depth_diff = max(scene_depth - water_depth, 0.0);

	// Silky screen-space refraction with foreground anti-bleed guard
	vec2 refr_offset = total_grad * u_refraction_strength * clamp(depth_diff * 0.65, 0.0, 1.0);
	vec2 refr_uv = clamp(SCREEN_UV + refr_offset, vec2(0.002), vec2(0.998));
	float refr_raw_depth = texture(depth_texture, refr_uv).r;
	vec4 refr_view = INV_PROJECTION_MATRIX * vec4(refr_uv * 2.0 - 1.0, refr_raw_depth, 1.0);
	refr_view.xyz /= refr_view.w;
	float refr_depth_diff = -refr_view.z - water_depth;
	if (refr_depth_diff < 0.0) {
		refr_uv = SCREEN_UV;
		refr_depth_diff = depth_diff;
	}
	vec3 refracted_bg = texture(screen_texture, refr_uv).rgb;

	// True 3D spectral Beer-Lambert depth absorption (deep aquatic gradient — NEVER blows out to white!)
	float safe_depth = max(refr_depth_diff, 0.0);
	float clarity = max(u_clarity, 0.05);
	vec3 spectral_trans = exp(-safe_depth * vec3(0.88, 0.34, 0.20) * clarity * 1.65);
	float depth_t = 1.0 - exp(-safe_depth * clarity * 0.72);

	// Subtle tinted underwater caustics (modulated by bed luminance so collisions NEVER turn white!)
	float caust = smooth_caustics(v_world_pos.xz + total_grad * 0.9, u_time);
	float shallow_caust_mask = smoothstep(0.05, 0.45, safe_depth) * exp(-safe_depth * 0.38) * u_caustics_strength;
	vec3 lit_bed = refracted_bg * (vec3(1.0) + vec3(0.18, 0.42, 0.48) * caust * shallow_caust_mask);

	// Rich deep volumetric water color + spectral transmitted lakebed
	vec3 volume_col = mix(u_shallow_color, u_deep_color, clamp(depth_t, 0.0, 1.0));
	vec3 transmitted = lit_bed * spectral_trans;
	vec3 under_color = transmitted + volume_col * (vec3(1.0) - spectral_trans);

	// Physically balanced Fresnel & gentle emerald SSS on wave crests
	float ndv = clamp(dot(NORMAL, normalize(VIEW)), 0.0, 1.0);
	float fresnel = clamp(0.02 + 0.98 * pow(1.0 - ndv, u_fresnel_power), 0.0, 1.0);
	vec3 sss_glow = u_shallow_color * (0.75 * u_sss_strength * clamp(v_wave_crest, 0.0, 1.0) * (1.0 - ndv * 0.45));

	// Optional foam ONLY if user explicitly raises u_foam_intensity > 0 in Inspector (0.0 by default = ZERO white!)
	float total_foam = 0.0;
	if (FRONT_FACING && u_foam_intensity > 0.001) {
		float shore_band = (u_shore_foam_depth > 0.01) ? (1.0 - smoothstep(0.0, u_shore_foam_depth, depth_diff)) : 0.0;
		float crest_f = smoothstep(u_crest_foam_threshold, u_crest_foam_threshold + 0.25, v_wave_crest) * clamp((u_wind_speed - 10.0) * 0.06, 0.0, 0.6);
		total_foam = clamp((shore_band * 0.35 + crest_f) * u_foam_intensity, 0.0, 0.45);
	}

	// Put already-lit transmitted underwater refraction in EMISSION (prevents double-lighting into white on collisions!),
	// while ALBEDO stays dark deep-water scattering so PBR adds ONLY clean sky/SSR reflections & realistic specular glints.
	float aa_roughness = mix(max(u_roughness, 0.14), max(u_roughness, 0.085), dist_aa);

	if (FRONT_FACING) {
		vec3 refracted_term = (under_color + sss_glow) * (1.0 - fresnel * 0.58) * (1.0 - total_foam);
		EMISSION = refracted_term;
		ALBEDO = mix(u_deep_color * 0.42 + u_shallow_color * 0.12, u_foam_color, total_foam);
		METALLIC = mix(u_metallic, 0.0, total_foam);
		ROUGHNESS = mix(aa_roughness, 0.65, total_foam);
		SPECULAR = mix(0.36, 0.20, total_foam);
		// Seamless thin contact feathering -> ZERO white halo and ZERO sharp edge on colliding bodies!
		ALPHA = clamp(smoothstep(0.0, 0.06, depth_diff), 0.0, 1.0);
	} else {
		// Looking UP from underwater: pure liquid Snell's Window with zero double-lighting
		float snell_window = smoothstep(0.28, 0.72, ndv);
		EMISSION = mix(u_deep_color * 0.85, refracted_bg * vec3(0.48, 0.82, 0.92), snell_window * 0.86);
		ALBEDO = u_deep_color * 0.22;
		METALLIC = 0.0;
		ROUGHNESS = 0.12;
		SPECULAR = 0.20;
		ALPHA = 0.96;
	}
}
)GLSL";

// Built-in full-screen volumetric underwater immersion shader (activates automatically
// whenever the active Camera3D goes below the live wave surface inside water bounds).
static const char *HYBRID_UNDERWATER_SHADER_CODE = R"GLSL(
shader_type canvas_item;

uniform sampler2D screen_tex : hint_screen_texture, repeat_disable, filter_linear_mipmap;
uniform float u_time = 0.0;
uniform float u_submersion = 0.5;
uniform float u_fog_density = 0.11;
uniform vec3 u_tint : source_color = vec3(0.03, 0.24, 0.30);

float hash21(vec2 p) {
	p = fract(p * vec2(127.1, 311.7));
	p += dot(p, p + 34.23);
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
	// Gentle underwater refractive wobble
	vec2 wave_uv = SCREEN_UV;
	wave_uv.x += sin(SCREEN_UV.y * 16.0 + u_time * 2.4) * 0.0022;
	wave_uv.y += cos(SCREEN_UV.x * 13.0 - u_time * 1.9) * 0.0018;
	vec3 scene_col = texture(screen_tex, clamp(wave_uv, vec2(0.002), vec2(0.998))).rgb;

	// Depth-driven volumetric absorption + downward depth darkening
	float depth_dark = clamp(exp(-u_submersion * 0.22), 0.38, 1.0);
	float fog_amt = clamp(0.28 + u_submersion * u_fog_density * 1.15, 0.26, 0.72);
	vec3 absorbed = scene_col * vec3(0.58, 0.90, 0.96) * depth_dark;

	// Subtle sunlit volumetric shafts near the top of the screen
	float shaft = vnoise(vec2(SCREEN_UV.x * 7.5 + sin(u_time * 0.35) * 0.6, SCREEN_UV.y * 1.2 - u_time * 0.15));
	float ray_mask = (1.0 - smoothstep(0.0, 0.78, SCREEN_UV.y)) * pow(shaft, 3.0) * 0.22 * depth_dark;

	// Soft aquatic vignette for authentic underwater depth feel
	float vig = length((SCREEN_UV - vec2(0.5)) * vec2(1.2, 1.0));
	float vig_dark = 1.0 - smoothstep(0.35, 0.95, vig) * 0.32;

	vec3 water_fog = u_tint * depth_dark;
	vec3 out_col = mix(absorbed, water_fog, fog_amt) * vig_dark + vec3(0.24, 0.62, 0.72) * ray_mask;
	COLOR = vec4(out_col, 1.0);
}
)GLSL";

} // namespace

HybridWater3D::HybridWater3D() {
	gpu_ripple_pos_time.resize(MAX_RIPPLES);
	gpu_ripple_params.resize(MAX_RIPPLES);
	for (int i = 0; i < MAX_RIPPLES; i++) {
		gpu_ripple_pos_time.set(i, Vector4(0.0f, 0.0f, -1000.0f, 0.0f));
		gpu_ripple_params.set(i, Vector4(1.0f, 3.0f, 1.0f, 0.0f));
	}

	water_shader.instantiate();
	water_shader->set_code(HYBRID_WATER_SHADER_CODE);

	water_material.instantiate();
	water_material->set_shader(water_shader);

	underwater_shader.instantiate();
	underwater_shader->set_code(HYBRID_UNDERWATER_SHADER_CODE);

	underwater_material.instantiate();
	underwater_material->set_shader(underwater_shader);

	plane_mesh.instantiate();
	box_shape.instantiate();

	_ensure_internal_nodes();
	_update_mesh_and_collider();
	_sync_shader_parameters();
	_upload_ripples_to_shader();
}

HybridWater3D::~HybridWater3D() {
}

void HybridWater3D::_ensure_internal_nodes() {
	if (!mesh_instance) {
		mesh_instance = memnew(MeshInstance3D);
		mesh_instance->set_name("_HybridWaterMesh");
		mesh_instance->set_mesh(plane_mesh);
		mesh_instance->set_surface_override_material(0, water_material);
		mesh_instance->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		add_child(mesh_instance, false, INTERNAL_MODE_FRONT);
	}

	if (!contact_area) {
		contact_area = memnew(Area3D);
		contact_area->set_name("_HybridWaterContactArea");
		contact_area->set_monitoring(true);
		contact_area->set_monitorable(false);
		contact_area->set_collision_layer(0);
		contact_area->set_collision_mask(detection_collision_mask);

		contact_shape_node = memnew(CollisionShape3D);
		contact_shape_node->set_name("_HybridWaterContactShape");
		contact_shape_node->set_shape(box_shape);
		contact_area->add_child(contact_shape_node);

		contact_area->connect(SNAME("body_entered"), callable_mp(this, &HybridWater3D::_on_area_body_entered));
		contact_area->connect(SNAME("body_exited"), callable_mp(this, &HybridWater3D::_on_area_body_exited));
		add_child(contact_area, false, INTERNAL_MODE_FRONT);
	}

	if (!underwater_layer) {
		underwater_layer = memnew(CanvasLayer);
		underwater_layer->set_name("_HybridUnderwaterLayer");
		underwater_layer->set_layer(5);
		underwater_layer->set_visible(false);

		underwater_rect = memnew(ColorRect);
		underwater_rect->set_name("_HybridUnderwaterRect");
		underwater_rect->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
		underwater_rect->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
		underwater_rect->set_material(underwater_material);
		underwater_layer->add_child(underwater_rect);

		add_child(underwater_layer, false, INTERNAL_MODE_FRONT);
	}
}

void HybridWater3D::_update_mesh_and_collider() {
	if (plane_mesh.is_valid()) {
		plane_mesh->set_size(water_size);
		plane_mesh->set_subdivide_width(mesh_subdivisions);
		plane_mesh->set_subdivide_depth(mesh_subdivisions);
	}
	if (box_shape.is_valid() && contact_shape_node) {
		const float top_margin = MAX(wave_height * 2.5f + 1.5f, 2.0f);
		const float total_h = detection_depth + top_margin;
		box_shape->set_size(Vector3(water_size.x, total_h, water_size.y));
		contact_shape_node->set_position(Vector3(0.0f, top_margin - total_h * 0.5f, 0.0f));
	}
	if (contact_area) {
		contact_area->set_collision_mask(detection_collision_mask);
	}
}

void HybridWater3D::_sync_shader_parameters() {
	if (water_material.is_null()) {
		return;
	}
	Vector2 dir = wind_direction.length_squared() > 0.0001f ? wind_direction.normalized() : Vector2(1.0f, 0.0f);
	water_material->set_shader_parameter(SNAME("u_time"), float(water_time));
	water_material->set_shader_parameter(SNAME("u_wind_speed"), wind_speed);
	water_material->set_shader_parameter(SNAME("u_wind_dir"), dir);
	water_material->set_shader_parameter(SNAME("u_wave_height"), wave_height);
	water_material->set_shader_parameter(SNAME("u_choppiness"), wave_choppiness);
	water_material->set_shader_parameter(SNAME("u_wave_freq"), wave_frequency);

	water_material->set_shader_parameter(SNAME("u_shallow_color"), shallow_color);
	water_material->set_shader_parameter(SNAME("u_deep_color"), deep_color);
	water_material->set_shader_parameter(SNAME("u_foam_color"), foam_color);
	water_material->set_shader_parameter(SNAME("u_clarity"), water_clarity);
	water_material->set_shader_parameter(SNAME("u_refraction_strength"), refraction_strength);
	water_material->set_shader_parameter(SNAME("u_roughness"), roughness);
	water_material->set_shader_parameter(SNAME("u_metallic"), metallic);
	water_material->set_shader_parameter(SNAME("u_fresnel_power"), fresnel_power);
	water_material->set_shader_parameter(SNAME("u_sss_strength"), sss_strength);

	water_material->set_shader_parameter(SNAME("u_shore_foam_depth"), shore_foam_depth);
	water_material->set_shader_parameter(SNAME("u_crest_foam_threshold"), crest_foam_threshold);
	water_material->set_shader_parameter(SNAME("u_foam_intensity"), foam_intensity);
	water_material->set_shader_parameter(SNAME("u_caustics_strength"), caustics_strength);
	water_material->set_shader_parameter(SNAME("u_flow_velocity"), flow_velocity);
	water_material->set_shader_parameter(SNAME("u_flow_strength"), flow_strength);
	water_material->set_shader_parameter(SNAME("u_has_flow_map"), flow_map.is_valid());
	if (flow_map.is_valid()) {
		water_material->set_shader_parameter(SNAME("u_flow_map"), flow_map);
	}
	water_material->set_shader_parameter(SNAME("u_water_size"), water_size);

	if (underwater_material.is_valid()) {
		underwater_material->set_shader_parameter(SNAME("u_fog_density"), underwater_fog_density);
		underwater_material->set_shader_parameter(SNAME("u_tint"), underwater_tint);
	}
}

void HybridWater3D::_upload_ripples_to_shader() {
	if (water_material.is_null()) {
		return;
	}
	for (int i = 0; i < MAX_RIPPLES; i++) {
		const RippleEntry &r = ripples[i];
		gpu_ripple_pos_time.set(i, Vector4(r.world_xz.x, r.world_xz.y, r.birth_time, r.strength));
		gpu_ripple_params.set(i, Vector4(r.radius, r.speed, r.decay, r.active ? 1.0f : 0.0f));
	}
	water_material->set_shader_parameter(SNAME("u_ripple_pos_time"), gpu_ripple_pos_time);
	water_material->set_shader_parameter(SNAME("u_ripple_params"), gpu_ripple_params);
	ripples_dirty = false;
}

void HybridWater3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_internal_nodes();
			_update_mesh_and_collider();
			_sync_shader_parameters();
			_upload_ripples_to_shader();
			set_process(true);
			set_physics_process(true);
		} break;

		case NOTIFICATION_PROCESS: {
			const double dt = get_process_delta_time();
			water_time += dt * double(time_scale);
			if (water_material.is_valid()) {
				water_material->set_shader_parameter(SNAME("u_time"), float(water_time));
				if (ripples_dirty) {
					_upload_ripples_to_shader();
				}
			}
			_update_underwater_overlay();
		} break;

		case NOTIFICATION_PHYSICS_PROCESS: {
			if (Engine::get_singleton() && Engine::get_singleton()->is_editor_hint()) {
				return;
			}
			_step_water_interactions(get_physics_process_delta_time());
		} break;
	}
}

void HybridWater3D::_update_underwater_overlay() {
	if (!underwater_layer) {
		return;
	}
	if (!underwater_effect_enabled || !is_visible_in_tree() || (Engine::get_singleton() && Engine::get_singleton()->is_editor_hint())) {
		camera_underwater = false;
		underwater_layer->set_visible(false);
		return;
	}
	Viewport *vp = get_viewport();
	Camera3D *cam = vp ? vp->get_camera_3d() : nullptr;
	if (!cam) {
		camera_underwater = false;
		underwater_layer->set_visible(false);
		return;
	}
	const Vector3 cam_pos = cam->get_global_position();
	const Vector3 local_cam = to_local(cam_pos);
	const bool inside_xz = Math::abs(local_cam.x) <= water_size.x * 0.5f && Math::abs(local_cam.z) <= water_size.y * 0.5f;
	if (!inside_xz) {
		camera_underwater = false;
		underwater_layer->set_visible(false);
		return;
	}
	const float surf_y = get_water_height_at(cam_pos);
	const float base_y = get_global_position().y;
	const float submersion = surf_y - cam_pos.y;
	const bool now_under = submersion > 0.02f && cam_pos.y >= (base_y - detection_depth - 2.0f);
	camera_underwater = now_under;
	underwater_layer->set_visible(now_under);
	if (now_under && underwater_material.is_valid()) {
		underwater_material->set_shader_parameter(SNAME("u_time"), float(water_time));
		underwater_material->set_shader_parameter(SNAME("u_submersion"), submersion);
		underwater_material->set_shader_parameter(SNAME("u_fog_density"), underwater_fog_density);
		underwater_material->set_shader_parameter(SNAME("u_tint"), underwater_tint);
	}
}


void HybridWater3D::_on_area_body_entered(Node3D *p_body) {
	if (!p_body || !Object::cast_to<PhysicsBody3D>(p_body)) {
		return;
	}
	const ObjectID id = p_body->get_instance_id();
	TrackedBody tb;
	tb.last_pos = p_body->get_global_position();
	tb.dist_accum = 0.0f;
	tb.initialized = true;
	tracked_bodies[id] = tb;

	float impact_speed = 0.0f;
	if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(p_body)) {
		impact_speed = rb->get_linear_velocity().length();
	} else if (CharacterBody3D *cb = Object::cast_to<CharacterBody3D>(p_body)) {
		impact_speed = cb->get_velocity().length();
	}

	const Vector3 pos = p_body->get_global_position();
	if (interactive_ripples_enabled) {
		const float str = CLAMP(ripple_strength * (0.35f + impact_speed * 0.06f), 0.06f, 0.32f);
		const float rad = CLAMP(1.15f + impact_speed * 0.09f, 0.9f, 2.8f);
		add_ripple(pos, str, rad);
	}
	emit_signal(SNAME("body_splashed"), p_body, impact_speed, pos);
}

void HybridWater3D::_on_area_body_exited(Node3D *p_body) {
	if (!p_body) {
		return;
	}
	tracked_bodies.erase(p_body->get_instance_id());
	emit_signal(SNAME("body_exited_water"), p_body);
}

void HybridWater3D::_step_water_interactions(double p_delta) {
	if (tracked_bodies.is_empty()) {
		return;
	}

	Vector<ObjectID> stale_ids;
	for (KeyValue<ObjectID, TrackedBody> &E : tracked_bodies) {
		Object *obj = ObjectDB::get_instance(E.key);
		Node3D *node = Object::cast_to<Node3D>(obj);
		if (!node || !node->is_inside_tree()) {
			stale_ids.push_back(E.key);
			continue;
		}

		const Vector3 pos = node->get_global_position();
		const float surface_y = get_water_height_at(pos);
		const float submergence = surface_y - pos.y;

		// 1. Interactive wake & surface deformation for CharacterBody3D, RigidBody3D, or any PhysicsBody3D
		if (interactive_ripples_enabled && submergence > -1.2f && submergence < 3.5f) {
			Vector3 delta_p = pos - E.value.last_pos;
			float horiz_move = Vector2(delta_p.x, delta_p.z).length();
			E.value.dist_accum += horiz_move;
			if (E.value.dist_accum >= MAX(wake_spawn_distance, 0.15f)) {
				E.value.dist_accum = 0.0f;
				float speed_est = (p_delta > 0.0001) ? float(horiz_move / p_delta) : 2.0f;
				float wake_str = CLAMP(ripple_strength * (0.28f + speed_est * 0.04f), 0.04f, 0.22f);
				add_ripple(Vector3(pos.x, surface_y, pos.z), wake_str, 1.15f);
			}
		}
		E.value.last_pos = pos;

		// 2. Native Archimedes buoyancy & hydrodynamic drag for RigidBody3D
		if (buoyancy_enabled && submergence > 0.0f) {
			if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(node)) {
				const float mass = MAX(float(rb->get_mass()), 0.01f);
				const float submerged_factor = CLAMP(submergence, 0.0f, 2.5f);
				const Vector3 surf_normal = get_water_normal_at(pos);

				// Upward Archimedes buoyant force aligned slightly with wave slope so bodies ride waves naturally.
				const Vector3 buoy_dir = (Vector3(0.0f, 1.0f, 0.0f) * 0.82f + surf_normal * 0.18f).normalized();
				const Vector3 buoy_force = buoy_dir * (mass * buoyancy_strength * submerged_factor);
				rb->apply_central_force(buoy_force);

				// Hydrodynamic linear & angular drag (relative to live river current velocity in v2!)
				const Vector3 cur_flow = get_flow_velocity_at(pos);
				const Vector3 rel_vel = rb->get_linear_velocity() - cur_flow;
				const Vector3 drag_force = -rel_vel * (mass * water_drag * CLAMP(submerged_factor, 0.25f, 1.5f));
				rb->apply_central_force(drag_force);

				const Vector3 ang_vel = rb->get_angular_velocity();
				if (ang_vel.length_squared() > 0.0001f) {
					const float damp = CLAMP(1.0f - water_angular_drag * float(p_delta), 0.0f, 1.0f);
					rb->set_angular_velocity(ang_vel * damp);
				}
			}
		}
	}

	for (const ObjectID &id : stale_ids) {
		tracked_bodies.erase(id);
	}
}

float HybridWater3D::_eval_gerstner_height_and_slope(const Vector2 &p_world_xz, double p_time, Vector2 &r_grad) const {
	Vector2 wdir = wind_direction.length_squared() > 0.0001f ? wind_direction.normalized() : Vector2(1.0f, 0.0f);
	const float wind_factor = CLAMP(0.28f + wind_speed * 0.115f, 0.18f, 3.2f);
	const float base_amp = wave_height * CLAMP(0.28f + wind_speed * 0.105f, 0.16f, 2.4f);

	float y = 0.0f;
	r_grad = Vector2();

	for (int i = 0; i < GERSTNER_WAVE_COUNT; i++) {
		const float ca = Math::cos(WAVE_ANGLE_OFFSETS[i]);
		const float sa = Math::sin(WAVE_ANGLE_OFFSETS[i]);
		const Vector2 dir(wdir.x * ca - wdir.y * sa, wdir.x * sa + wdir.y * ca);

		const float k = MAX(wave_frequency * WAVE_FREQ_MULTS[i], 0.01f);
		const float amp = base_amp * WAVE_AMP_WEIGHTS[i];
		const float speed = Math::sqrt(9.81f * k) * WAVE_SPEED_MULTS[i] * wind_factor * 0.42f;
		const float phase = dir.dot(p_world_xz) * k - float(p_time) * speed;

		y += amp * Math::sin(phase);
		r_grad += dir * (amp * k * Math::cos(phase));
	}
	return y;
}

float HybridWater3D::_eval_ripples_height_and_slope(const Vector2 &p_world_xz, double p_time, Vector2 &r_grad) const {
	float y = 0.0f;
	r_grad = Vector2();
	for (int i = 0; i < MAX_RIPPLES; i++) {
		const RippleEntry &r = ripples[i];
		if (!r.active) {
			continue;
		}
		const float age = float(p_time) - r.birth_time;
		if (age < 0.0f || age > 8.0f) {
			continue;
		}
		const Vector2 diff = p_world_xz - r.world_xz;
		const float dist = diff.length();
		const float ring_r = age * r.speed;
		const float band = MAX(r.radius * (0.85f + age * 0.38f), 0.45f);
		const float delta_r = dist - ring_r;
		const float env = Math::exp(-age * r.decay) * Math::exp(-(delta_r * delta_r) / (band * band));
		if (env < 0.002f) {
			continue;
		}
		const float k_rip = 3.4f / MAX(r.radius, 0.65f);
		const float ph = delta_r * k_rip;
		y += -Math::cos(ph) * r.strength * env;
		if (dist > 0.001f) {
			const float dh_dr = Math::sin(ph) * k_rip * r.strength * env;
			r_grad += (diff / dist) * dh_dr;
		}
	}
	return y;
}

void HybridWater3D::add_ripple(const Vector3 &p_world_pos, float p_strength, float p_radius) {
	RippleEntry &slot = ripples[ripple_cursor];
	ripple_cursor = (ripple_cursor + 1) % MAX_RIPPLES;

	slot.world_xz = Vector2(p_world_pos.x, p_world_pos.z);
	slot.birth_time = float(water_time);
	slot.strength = CLAMP(p_strength, 0.01f, 2.5f);
	slot.radius = CLAMP(p_radius, 0.25f, 8.0f);
	slot.speed = ripple_speed;
	slot.decay = ripple_decay;
	slot.active = true;
	ripples_dirty = true;
}

void HybridWater3D::clear_ripples() {
	for (int i = 0; i < MAX_RIPPLES; i++) {
		ripples[i].active = false;
		ripples[i].strength = 0.0f;
		ripples[i].birth_time = -1000.0f;
	}
	ripple_cursor = 0;
	ripples_dirty = true;
	_upload_ripples_to_shader();
}

void HybridWater3D::_on_floating_origin_shifted(const Vector3 &p_delta) {
	Vector2 shift_xz(float(p_delta.x), float(p_delta.z));
	for (int i = 0; i < MAX_RIPPLES; i++) {
		if (ripples[i].active) {
			ripples[i].world_xz -= shift_xz;
		}
	}
	for (KeyValue<ObjectID, TrackedBody> &E : tracked_bodies) {
		E.value.last_pos -= p_delta;
	}
	ripples_dirty = true;
	_upload_ripples_to_shader();
}

float HybridWater3D::get_water_height_at(const Vector3 &p_world_pos) const {
	const float base_y = float(is_inside_tree() ? get_global_position().y : get_position().y);
	const Vector2 xz(float(p_world_pos.x), float(p_world_pos.z));
	Vector2 g_grad;
	Vector2 r_grad;
	const float gy = _eval_gerstner_height_and_slope(xz, water_time, g_grad);
	const float ry = interactive_ripples_enabled ? _eval_ripples_height_and_slope(xz, water_time, r_grad) : 0.0f;
	return base_y + gy + ry;
}

Vector3 HybridWater3D::get_water_normal_at(const Vector3 &p_world_pos) const {
	const Vector2 xz(p_world_pos.x, p_world_pos.z);
	Vector2 g_grad;
	Vector2 r_grad;
	_eval_gerstner_height_and_slope(xz, water_time, g_grad);
	if (interactive_ripples_enabled) {
		_eval_ripples_height_and_slope(xz, water_time, r_grad);
	}
	const Vector2 total = g_grad + r_grad;
	return Vector3(-total.x, 1.0f, -total.y).normalized();
}

bool HybridWater3D::is_point_underwater(const Vector3 &p_world_pos) const {
	return p_world_pos.y < get_water_height_at(p_world_pos);
}

TypedArray<Node3D> HybridWater3D::get_overlapping_water_bodies() const {
	if (contact_area && contact_area->is_inside_tree()) {
		return contact_area->get_overlapping_bodies();
	}
	return TypedArray<Node3D>();
}

void HybridWater3D::apply_weather_preset(int p_preset) {
	switch (p_preset) {
		case PRESET_CALM_LAKE:
			wind_speed = 2.2f;
			wave_height = 0.12f;
			wave_choppiness = 0.22f;
			wave_frequency = 0.24f;
			shallow_color = Color(0.025f, 0.21f, 0.25f);
			deep_color = Color(0.004f, 0.028f, 0.068f);
			underwater_tint = Color(0.018f, 0.16f, 0.22f);
			water_clarity = 0.36f;
			roughness = 0.045f;
			shore_foam_depth = 0.0f;
			foam_intensity = 0.0f;
			caustics_strength = 0.14f;
			sss_strength = 0.20f;
			break;
		case PRESET_BREEZY_COAST:
			wind_speed = 7.2f;
			wave_height = 0.36f;
			wave_choppiness = 0.48f;
			wave_frequency = 0.20f;
			shallow_color = Color(0.022f, 0.24f, 0.30f);
			deep_color = Color(0.005f, 0.036f, 0.088f);
			underwater_tint = Color(0.02f, 0.20f, 0.27f);
			water_clarity = 0.32f;
			roughness = 0.065f;
			shore_foam_depth = 0.0f;
			foam_intensity = 0.0f;
			caustics_strength = 0.16f;
			sss_strength = 0.32f;
			break;
		case PRESET_STORMY_OCEAN:
			wind_speed = 18.0f;
			wave_height = 1.05f;
			wave_choppiness = 0.78f;
			wave_frequency = 0.14f;
			shallow_color = Color(0.025f, 0.12f, 0.17f);
			deep_color = Color(0.004f, 0.018f, 0.048f);
			underwater_tint = Color(0.015f, 0.09f, 0.14f);
			water_clarity = 0.56f;
			roughness = 0.11f;
			shore_foam_depth = 0.0f;
			foam_intensity = 0.0f;
			caustics_strength = 0.08f;
			sss_strength = 0.38f;
			break;
		case PRESET_TROPICAL_LAGOON:
			wind_speed = 4.0f;
			wave_height = 0.20f;
			wave_choppiness = 0.30f;
			wave_frequency = 0.22f;
			shallow_color = Color(0.03f, 0.42f, 0.46f);
			deep_color = Color(0.008f, 0.11f, 0.24f);
			underwater_tint = Color(0.025f, 0.30f, 0.36f);
			water_clarity = 0.18f;
			roughness = 0.055f;
			shore_foam_depth = 0.0f;
			foam_intensity = 0.0f;
			caustics_strength = 0.22f;
			sss_strength = 0.42f;
			break;
		default:
			break;
	}
	_update_mesh_and_collider();
	_sync_shader_parameters();
}

// Property Setters
void HybridWater3D::set_water_size(const Vector2 &p_size) {
	water_size = Vector2(MAX(p_size.x, 1.0f), MAX(p_size.y, 1.0f));
	_update_mesh_and_collider();
}

void HybridWater3D::set_mesh_subdivisions(int p_subdivisions) {
	mesh_subdivisions = CLAMP(p_subdivisions, 4, 256);
	_update_mesh_and_collider();
}

void HybridWater3D::set_detection_depth(float p_depth) {
	detection_depth = MAX(p_depth, 0.5f);
	_update_mesh_and_collider();
}

void HybridWater3D::set_detection_collision_mask(uint32_t p_mask) {
	detection_collision_mask = p_mask;
	if (contact_area) {
		contact_area->set_collision_mask(p_mask);
	}
}

void HybridWater3D::set_wind_speed(float p_speed) {
	wind_speed = CLAMP(p_speed, 0.0f, 35.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_wind_direction(const Vector2 &p_dir) {
	wind_direction = p_dir.length_squared() > 0.0001f ? p_dir.normalized() : Vector2(1.0f, 0.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_wave_height(float p_height) {
	wave_height = CLAMP(p_height, 0.0f, 5.0f);
	_update_mesh_and_collider();
	_sync_shader_parameters();
}

void HybridWater3D::set_wave_choppiness(float p_choppiness) {
	wave_choppiness = CLAMP(p_choppiness, 0.0f, 1.2f);
	_sync_shader_parameters();
}

void HybridWater3D::set_wave_frequency(float p_frequency) {
	wave_frequency = CLAMP(p_frequency, 0.02f, 2.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_time_scale(float p_scale) {
	time_scale = CLAMP(p_scale, 0.0f, 5.0f);
}

void HybridWater3D::set_shallow_color(const Color &p_color) {
	shallow_color = p_color;
	_sync_shader_parameters();
}

void HybridWater3D::set_deep_color(const Color &p_color) {
	deep_color = p_color;
	_sync_shader_parameters();
}

void HybridWater3D::set_foam_color(const Color &p_color) {
	foam_color = p_color;
	_sync_shader_parameters();
}

void HybridWater3D::set_water_clarity(float p_clarity) {
	water_clarity = CLAMP(p_clarity, 0.05f, 3.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_refraction_strength(float p_strength) {
	refraction_strength = CLAMP(p_strength, 0.0f, 0.2f);
	_sync_shader_parameters();
}

void HybridWater3D::set_roughness(float p_roughness) {
	roughness = CLAMP(p_roughness, 0.0f, 1.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_metallic(float p_metallic) {
	metallic = CLAMP(p_metallic, 0.0f, 1.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_fresnel_power(float p_power) {
	fresnel_power = CLAMP(p_power, 1.0f, 10.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_sss_strength(float p_strength) {
	sss_strength = CLAMP(p_strength, 0.0f, 2.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_shore_foam_depth(float p_depth) {
	shore_foam_depth = CLAMP(p_depth, 0.0f, 5.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_crest_foam_threshold(float p_threshold) {
	crest_foam_threshold = CLAMP(p_threshold, 0.05f, 1.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_foam_intensity(float p_intensity) {
	foam_intensity = CLAMP(p_intensity, 0.0f, 2.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_caustics_strength(float p_strength) {
	caustics_strength = CLAMP(p_strength, 0.0f, 2.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_underwater_effect_enabled(bool p_enabled) {
	underwater_effect_enabled = p_enabled;
	if (!p_enabled && underwater_layer) {
		camera_underwater = false;
		underwater_layer->set_visible(false);
	}
}

void HybridWater3D::set_underwater_fog_density(float p_density) {
	underwater_fog_density = CLAMP(p_density, 0.01f, 1.5f);
	_sync_shader_parameters();
}

void HybridWater3D::set_underwater_tint(const Color &p_tint) {
	underwater_tint = p_tint;
	_sync_shader_parameters();
}

void HybridWater3D::set_interactive_ripples_enabled(bool p_enabled) {
	interactive_ripples_enabled = p_enabled;
	if (!p_enabled) {
		clear_ripples();
	}
}

void HybridWater3D::set_ripple_strength(float p_strength) {
	ripple_strength = CLAMP(p_strength, 0.0f, 2.0f);
}

void HybridWater3D::set_ripple_speed(float p_speed) {
	ripple_speed = CLAMP(p_speed, 0.2f, 15.0f);
}

void HybridWater3D::set_ripple_decay(float p_decay) {
	ripple_decay = CLAMP(p_decay, 0.1f, 5.0f);
}

void HybridWater3D::set_wake_spawn_distance(float p_dist) {
	wake_spawn_distance = CLAMP(p_dist, 0.15f, 5.0f);
}

void HybridWater3D::set_buoyancy_enabled(bool p_enabled) {
	buoyancy_enabled = p_enabled;
}

void HybridWater3D::set_buoyancy_strength(float p_strength) {
	buoyancy_strength = CLAMP(p_strength, 0.0f, 100.0f);
}

void HybridWater3D::set_water_drag(float p_drag) {
	water_drag = CLAMP(p_drag, 0.0f, 20.0f);
}

void HybridWater3D::set_water_angular_drag(float p_drag) {
	water_angular_drag = CLAMP(p_drag, 0.0f, 20.0f);
}

void HybridWater3D::set_flow_velocity(const Vector2 &p_velocity) {
	flow_velocity = p_velocity;
	_sync_shader_parameters();
}

void HybridWater3D::set_flow_strength(float p_strength) {
	flow_strength = CLAMP(p_strength, 0.0f, 10.0f);
	_sync_shader_parameters();
}

void HybridWater3D::set_flow_map(const Ref<Texture2D> &p_tex) {
	flow_map = p_tex;
	_sync_shader_parameters();
}

Vector3 HybridWater3D::get_flow_velocity_at(const Vector3 &p_world_pos) const {
	Vector2 flow = flow_velocity * flow_strength;
	if (flow_map.is_valid()) {
		Ref<Image> img = flow_map->get_image();
		if (img.is_valid() && !img->is_empty()) {
			Vector3 local = is_inside_tree() ? to_local(p_world_pos) : p_world_pos;
			float u = Math::fposmod(float(local.x) / MAX(1.0f, water_size.x) + 0.5f, 1.0f);
			float v = Math::fposmod(float(local.z) / MAX(1.0f, water_size.y) + 0.5f, 1.0f);
			int px = CLAMP(int(u * float(img->get_width() - 1)), 0, img->get_width() - 1);
			int py = CLAMP(int(v * float(img->get_height() - 1)), 0, img->get_height() - 1);
			Color c = img->get_pixel(px, py);
			flow += Vector2(c.r * 2.0f - 1.0f, c.g * 2.0f - 1.0f) * (2.5f * flow_strength);
		}
	}
	return Vector3(flow.x, 0.0f, flow.y);
}

void HybridWater3D::_bind_methods() {
	// Dimensions & Mesh
	ClassDB::bind_method(D_METHOD("set_water_size", "size"), &HybridWater3D::set_water_size);
	ClassDB::bind_method(D_METHOD("get_water_size"), &HybridWater3D::get_water_size);
	ClassDB::bind_method(D_METHOD("set_mesh_subdivisions", "subdivisions"), &HybridWater3D::set_mesh_subdivisions);
	ClassDB::bind_method(D_METHOD("get_mesh_subdivisions"), &HybridWater3D::get_mesh_subdivisions);
	ClassDB::bind_method(D_METHOD("set_detection_depth", "depth"), &HybridWater3D::set_detection_depth);
	ClassDB::bind_method(D_METHOD("get_detection_depth"), &HybridWater3D::get_detection_depth);
	ClassDB::bind_method(D_METHOD("set_detection_collision_mask", "mask"), &HybridWater3D::set_detection_collision_mask);
	ClassDB::bind_method(D_METHOD("get_detection_collision_mask"), &HybridWater3D::get_detection_collision_mask);

	// Wind & Waves
	ClassDB::bind_method(D_METHOD("set_wind_speed", "speed"), &HybridWater3D::set_wind_speed);
	ClassDB::bind_method(D_METHOD("get_wind_speed"), &HybridWater3D::get_wind_speed);
	ClassDB::bind_method(D_METHOD("set_wind_direction", "direction"), &HybridWater3D::set_wind_direction);
	ClassDB::bind_method(D_METHOD("get_wind_direction"), &HybridWater3D::get_wind_direction);
	ClassDB::bind_method(D_METHOD("set_wave_height", "height"), &HybridWater3D::set_wave_height);
	ClassDB::bind_method(D_METHOD("get_wave_height"), &HybridWater3D::get_wave_height);
	ClassDB::bind_method(D_METHOD("set_wave_choppiness", "choppiness"), &HybridWater3D::set_wave_choppiness);
	ClassDB::bind_method(D_METHOD("get_wave_choppiness"), &HybridWater3D::get_wave_choppiness);
	ClassDB::bind_method(D_METHOD("set_wave_frequency", "frequency"), &HybridWater3D::set_wave_frequency);
	ClassDB::bind_method(D_METHOD("get_wave_frequency"), &HybridWater3D::get_wave_frequency);
	ClassDB::bind_method(D_METHOD("set_time_scale", "scale"), &HybridWater3D::set_time_scale);
	ClassDB::bind_method(D_METHOD("get_time_scale"), &HybridWater3D::get_time_scale);

	// Optics & Shading
	ClassDB::bind_method(D_METHOD("set_shallow_color", "color"), &HybridWater3D::set_shallow_color);
	ClassDB::bind_method(D_METHOD("get_shallow_color"), &HybridWater3D::get_shallow_color);
	ClassDB::bind_method(D_METHOD("set_deep_color", "color"), &HybridWater3D::set_deep_color);
	ClassDB::bind_method(D_METHOD("get_deep_color"), &HybridWater3D::get_deep_color);
	ClassDB::bind_method(D_METHOD("set_foam_color", "color"), &HybridWater3D::set_foam_color);
	ClassDB::bind_method(D_METHOD("get_foam_color"), &HybridWater3D::get_foam_color);
	ClassDB::bind_method(D_METHOD("set_water_clarity", "clarity"), &HybridWater3D::set_water_clarity);
	ClassDB::bind_method(D_METHOD("get_water_clarity"), &HybridWater3D::get_water_clarity);
	ClassDB::bind_method(D_METHOD("set_refraction_strength", "strength"), &HybridWater3D::set_refraction_strength);
	ClassDB::bind_method(D_METHOD("get_refraction_strength"), &HybridWater3D::get_refraction_strength);
	ClassDB::bind_method(D_METHOD("set_roughness", "roughness"), &HybridWater3D::set_roughness);
	ClassDB::bind_method(D_METHOD("get_roughness"), &HybridWater3D::get_roughness);
	ClassDB::bind_method(D_METHOD("set_metallic", "metallic"), &HybridWater3D::set_metallic);
	ClassDB::bind_method(D_METHOD("get_metallic"), &HybridWater3D::get_metallic);
	ClassDB::bind_method(D_METHOD("set_fresnel_power", "power"), &HybridWater3D::set_fresnel_power);
	ClassDB::bind_method(D_METHOD("get_fresnel_power"), &HybridWater3D::get_fresnel_power);
	ClassDB::bind_method(D_METHOD("set_sss_strength", "strength"), &HybridWater3D::set_sss_strength);
	ClassDB::bind_method(D_METHOD("get_sss_strength"), &HybridWater3D::get_sss_strength);

	// Foam & Caustics
	ClassDB::bind_method(D_METHOD("set_shore_foam_depth", "depth"), &HybridWater3D::set_shore_foam_depth);
	ClassDB::bind_method(D_METHOD("get_shore_foam_depth"), &HybridWater3D::get_shore_foam_depth);
	ClassDB::bind_method(D_METHOD("set_crest_foam_threshold", "threshold"), &HybridWater3D::set_crest_foam_threshold);
	ClassDB::bind_method(D_METHOD("get_crest_foam_threshold"), &HybridWater3D::get_crest_foam_threshold);
	ClassDB::bind_method(D_METHOD("set_foam_intensity", "intensity"), &HybridWater3D::set_foam_intensity);
	ClassDB::bind_method(D_METHOD("get_foam_intensity"), &HybridWater3D::get_foam_intensity);
	ClassDB::bind_method(D_METHOD("set_caustics_strength", "strength"), &HybridWater3D::set_caustics_strength);
	ClassDB::bind_method(D_METHOD("get_caustics_strength"), &HybridWater3D::get_caustics_strength);

	// Underwater Volume
	ClassDB::bind_method(D_METHOD("set_underwater_effect_enabled", "enabled"), &HybridWater3D::set_underwater_effect_enabled);
	ClassDB::bind_method(D_METHOD("is_underwater_effect_enabled"), &HybridWater3D::is_underwater_effect_enabled);
	ClassDB::bind_method(D_METHOD("set_underwater_fog_density", "density"), &HybridWater3D::set_underwater_fog_density);
	ClassDB::bind_method(D_METHOD("get_underwater_fog_density"), &HybridWater3D::get_underwater_fog_density);
	ClassDB::bind_method(D_METHOD("set_underwater_tint", "tint"), &HybridWater3D::set_underwater_tint);
	ClassDB::bind_method(D_METHOD("get_underwater_tint"), &HybridWater3D::get_underwater_tint);
	ClassDB::bind_method(D_METHOD("is_camera_underwater"), &HybridWater3D::is_camera_underwater);

	// Interactive Deformation
	ClassDB::bind_method(D_METHOD("set_interactive_ripples_enabled", "enabled"), &HybridWater3D::set_interactive_ripples_enabled);
	ClassDB::bind_method(D_METHOD("is_interactive_ripples_enabled"), &HybridWater3D::is_interactive_ripples_enabled);
	ClassDB::bind_method(D_METHOD("set_ripple_strength", "strength"), &HybridWater3D::set_ripple_strength);
	ClassDB::bind_method(D_METHOD("get_ripple_strength"), &HybridWater3D::get_ripple_strength);
	ClassDB::bind_method(D_METHOD("set_ripple_speed", "speed"), &HybridWater3D::set_ripple_speed);
	ClassDB::bind_method(D_METHOD("get_ripple_speed"), &HybridWater3D::get_ripple_speed);
	ClassDB::bind_method(D_METHOD("set_ripple_decay", "decay"), &HybridWater3D::set_ripple_decay);
	ClassDB::bind_method(D_METHOD("get_ripple_decay"), &HybridWater3D::get_ripple_decay);
	ClassDB::bind_method(D_METHOD("set_wake_spawn_distance", "distance"), &HybridWater3D::set_wake_spawn_distance);
	ClassDB::bind_method(D_METHOD("get_wake_spawn_distance"), &HybridWater3D::get_wake_spawn_distance);

	// Buoyancy & Physics
	ClassDB::bind_method(D_METHOD("set_buoyancy_enabled", "enabled"), &HybridWater3D::set_buoyancy_enabled);
	ClassDB::bind_method(D_METHOD("is_buoyancy_enabled"), &HybridWater3D::is_buoyancy_enabled);
	ClassDB::bind_method(D_METHOD("set_buoyancy_strength", "strength"), &HybridWater3D::set_buoyancy_strength);
	ClassDB::bind_method(D_METHOD("get_buoyancy_strength"), &HybridWater3D::get_buoyancy_strength);
	ClassDB::bind_method(D_METHOD("set_water_drag", "drag"), &HybridWater3D::set_water_drag);
	ClassDB::bind_method(D_METHOD("get_water_drag"), &HybridWater3D::get_water_drag);
	ClassDB::bind_method(D_METHOD("set_water_angular_drag", "drag"), &HybridWater3D::set_water_angular_drag);
	ClassDB::bind_method(D_METHOD("get_water_angular_drag"), &HybridWater3D::get_water_angular_drag);

	ClassDB::bind_method(D_METHOD("set_flow_velocity", "velocity"), &HybridWater3D::set_flow_velocity);
	ClassDB::bind_method(D_METHOD("get_flow_velocity"), &HybridWater3D::get_flow_velocity);
	ClassDB::bind_method(D_METHOD("set_flow_strength", "strength"), &HybridWater3D::set_flow_strength);
	ClassDB::bind_method(D_METHOD("get_flow_strength"), &HybridWater3D::get_flow_strength);
	ClassDB::bind_method(D_METHOD("set_flow_map", "flow_map"), &HybridWater3D::set_flow_map);
	ClassDB::bind_method(D_METHOD("get_flow_map"), &HybridWater3D::get_flow_map);
	ClassDB::bind_method(D_METHOD("get_flow_velocity_at", "world_position"), &HybridWater3D::get_flow_velocity_at);

	// Runtime API
	ClassDB::bind_method(D_METHOD("apply_weather_preset", "preset"), &HybridWater3D::apply_weather_preset);
	ClassDB::bind_method(D_METHOD("add_ripple", "world_position", "strength", "radius"), &HybridWater3D::add_ripple, DEFVAL(0.35f), DEFVAL(1.1f));
	ClassDB::bind_method(D_METHOD("clear_ripples"), &HybridWater3D::clear_ripples);
	ClassDB::bind_method(D_METHOD("get_water_height_at", "world_position"), &HybridWater3D::get_water_height_at);
	ClassDB::bind_method(D_METHOD("get_water_normal_at", "world_position"), &HybridWater3D::get_water_normal_at);
	ClassDB::bind_method(D_METHOD("is_point_underwater", "world_position"), &HybridWater3D::is_point_underwater);
	ClassDB::bind_method(D_METHOD("get_overlapping_water_bodies"), &HybridWater3D::get_overlapping_water_bodies);
	ClassDB::bind_method(D_METHOD("get_water_time"), &HybridWater3D::get_water_time);
	ClassDB::bind_method(D_METHOD("get_water_material"), &HybridWater3D::get_water_material);
	ClassDB::bind_method(D_METHOD("_on_floating_origin_shifted", "delta"), &HybridWater3D::_on_floating_origin_shifted);

	ADD_GROUP("Water Mesh", "");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "water_size", PROPERTY_HINT_NONE, "suffix:m"), "set_water_size", "get_water_size");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "mesh_subdivisions", PROPERTY_HINT_RANGE, "8,256,4"), "set_mesh_subdivisions", "get_mesh_subdivisions");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "detection_depth", PROPERTY_HINT_RANGE, "0.5,64.0,0.5,suffix:m"), "set_detection_depth", "get_detection_depth");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "detection_collision_mask", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_detection_collision_mask", "get_detection_collision_mask");

	ADD_GROUP("Wind & Waves", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wind_speed", PROPERTY_HINT_RANGE, "0.0,35.0,0.1,suffix:m/s"), "set_wind_speed", "get_wind_speed");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "wind_direction"), "set_wind_direction", "get_wind_direction");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wave_height", PROPERTY_HINT_RANGE, "0.0,4.0,0.01,suffix:m"), "set_wave_height", "get_wave_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wave_choppiness", PROPERTY_HINT_RANGE, "0.0,1.2,0.01"), "set_wave_choppiness", "get_wave_choppiness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wave_frequency", PROPERTY_HINT_RANGE, "0.02,1.5,0.01"), "set_wave_frequency", "get_wave_frequency");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "time_scale", PROPERTY_HINT_RANGE, "0.0,4.0,0.05"), "set_time_scale", "get_time_scale");

	ADD_GROUP("Optics & Shading", "");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "shallow_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_shallow_color", "get_shallow_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "deep_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_deep_color", "get_deep_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "foam_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_foam_color", "get_foam_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "water_clarity", PROPERTY_HINT_RANGE, "0.05,2.5,0.01"), "set_water_clarity", "get_water_clarity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "refraction_strength", PROPERTY_HINT_RANGE, "0.0,0.15,0.002"), "set_refraction_strength", "get_refraction_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "roughness", PROPERTY_HINT_RANGE, "0.0,1.0,0.005"), "set_roughness", "get_roughness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "metallic", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_metallic", "get_metallic");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fresnel_power", PROPERTY_HINT_RANGE, "1.0,10.0,0.1"), "set_fresnel_power", "get_fresnel_power");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sss_strength", PROPERTY_HINT_RANGE, "0.0,2.0,0.02"), "set_sss_strength", "get_sss_strength");

	ADD_GROUP("Foam & Caustics", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shore_foam_depth", PROPERTY_HINT_RANGE, "0.05,4.0,0.05,suffix:m"), "set_shore_foam_depth", "get_shore_foam_depth");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "crest_foam_threshold", PROPERTY_HINT_RANGE, "0.05,1.0,0.01"), "set_crest_foam_threshold", "get_crest_foam_threshold");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "foam_intensity", PROPERTY_HINT_RANGE, "0.0,2.0,0.02"), "set_foam_intensity", "get_foam_intensity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "caustics_strength", PROPERTY_HINT_RANGE, "0.0,1.5,0.02"), "set_caustics_strength", "get_caustics_strength");

	ADD_GROUP("Underwater Volume", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "underwater_effect_enabled"), "set_underwater_effect_enabled", "is_underwater_effect_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "underwater_fog_density", PROPERTY_HINT_RANGE, "0.01,1.0,0.01"), "set_underwater_fog_density", "get_underwater_fog_density");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "underwater_tint", PROPERTY_HINT_COLOR_NO_ALPHA), "set_underwater_tint", "get_underwater_tint");

	ADD_GROUP("Interactive Deformation", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "interactive_ripples_enabled"), "set_interactive_ripples_enabled", "is_interactive_ripples_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ripple_strength", PROPERTY_HINT_RANGE, "0.0,2.0,0.02"), "set_ripple_strength", "get_ripple_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ripple_speed", PROPERTY_HINT_RANGE, "0.5,12.0,0.1,suffix:m/s"), "set_ripple_speed", "get_ripple_speed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ripple_decay", PROPERTY_HINT_RANGE, "0.1,4.0,0.05"), "set_ripple_decay", "get_ripple_decay");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wake_spawn_distance", PROPERTY_HINT_RANGE, "0.15,4.0,0.05,suffix:m"), "set_wake_spawn_distance", "get_wake_spawn_distance");

	ADD_GROUP("Buoyancy & Physics", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "buoyancy_enabled"), "set_buoyancy_enabled", "is_buoyancy_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "buoyancy_strength", PROPERTY_HINT_RANGE, "0.0,60.0,0.5"), "set_buoyancy_strength", "get_buoyancy_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "water_drag", PROPERTY_HINT_RANGE, "0.0,15.0,0.1"), "set_water_drag", "get_water_drag");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "water_angular_drag", PROPERTY_HINT_RANGE, "0.0,15.0,0.1"), "set_water_angular_drag", "get_water_angular_drag");

	ADD_GROUP("River Flow & Flowmaps (v2)", "");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "flow_velocity"), "set_flow_velocity", "get_flow_velocity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "flow_strength", PROPERTY_HINT_RANGE, "0.0,10.0,0.05"), "set_flow_strength", "get_flow_strength");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "flow_map", PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"), "set_flow_map", "get_flow_map");

	ADD_SIGNAL(MethodInfo("body_splashed",
			PropertyInfo(Variant::OBJECT, "body", PROPERTY_HINT_RESOURCE_TYPE, "Node3D"),
			PropertyInfo(Variant::FLOAT, "impact_speed"),
			PropertyInfo(Variant::VECTOR3, "position")));
	ADD_SIGNAL(MethodInfo("body_exited_water",
			PropertyInfo(Variant::OBJECT, "body", PROPERTY_HINT_RESOURCE_TYPE, "Node3D")));

	BIND_ENUM_CONSTANT(PRESET_CALM_LAKE);
	BIND_ENUM_CONSTANT(PRESET_BREEZY_COAST);
	BIND_ENUM_CONSTANT(PRESET_STORMY_OCEAN);
	BIND_ENUM_CONSTANT(PRESET_TROPICAL_LAGOON);
}

#endif // _3D_DISABLED
