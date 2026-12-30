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
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/area_3d.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/physics_body_3d.h"
#include "scene/3d/physics/rigid_body_3d.h"

namespace {

// 8-wave organic Gerstner spectrum (irrational ratios + wide directional spread)
// shared 1:1 between CPU buoyancy and GPU vertex shader so water never looks grid-like.
constexpr int GERSTNER_WAVE_COUNT = 8;
constexpr float WAVE_ANGLE_OFFSETS[GERSTNER_WAVE_COUNT] = { 0.0f, 0.37f, -0.49f, 0.91f, -1.12f, 0.19f, -0.78f, 1.48f };
constexpr float WAVE_AMP_WEIGHTS[GERSTNER_WAVE_COUNT] = { 0.30f, 0.21f, 0.15f, 0.11f, 0.085f, 0.065f, 0.045f, 0.035f };
constexpr float WAVE_FREQ_MULTS[GERSTNER_WAVE_COUNT] = { 0.88f, 1.29f, 1.78f, 2.41f, 3.17f, 4.23f, 5.61f, 7.39f };
constexpr float WAVE_SPEED_MULTS[GERSTNER_WAVE_COUNT] = { 0.95f, 1.12f, 1.28f, 1.45f, 1.62f, 1.84f, 2.08f, 2.35f };

// Built-in Forward+ / Vulkan / D3D12 physically inspired water shader:
// - 4-wave Gerstner vertex displacement + analytical tangents/normals
// - 32-slot interactive expanding circular ripple/wake vertex & normal deformation
// - Screen-space refraction with foreground anti-bleed depth guard
// - Beer-Lambert depth absorption (shallow turquoise -> deep ocean)
// - Analytical multi-layer micro-ripples, shoreline & crest foam, caustics, and SSS glow.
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

uniform vec3 u_shallow_color : source_color = vec3(0.06, 0.34, 0.38);
uniform vec3 u_deep_color : source_color = vec3(0.015, 0.065, 0.13);
uniform vec3 u_foam_color : source_color = vec3(0.92, 0.96, 0.99);
uniform float u_clarity = 0.38;
uniform float u_refraction_strength = 0.032;
uniform float u_roughness = 0.045;
uniform float u_metallic = 0.08;
uniform float u_fresnel_power = 4.2;
uniform float u_sss_strength = 0.42;

uniform float u_shore_foam_depth = 0.85;
uniform float u_crest_foam_threshold = 0.55;
uniform float u_foam_intensity = 0.88;
uniform float u_caustics_strength = 0.32;

uniform vec4 u_ripple_pos_time[32];
uniform vec4 u_ripple_params[32];

varying vec3 v_world_pos;
varying float v_wave_crest;
varying float v_ripple_foam;

vec2 rot2(vec2 v, float a) {
	float c = cos(a);
	float s = sin(a);
	return vec2(v.x * c - v.y * s, v.x * s + v.y * c);
}

float hash21(vec2 p) {
	p = fract(p * vec2(123.34, 456.21));
	p += dot(p, p + 45.32);
	return fract(p.x * p.y);
}

float vnoise(vec2 p) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	vec2 u = f * f * (3.0 - 2.0 * f);
	float a = hash21(i);
	float b = hash21(i + vec2(1.0, 0.0));
	float c = hash21(i + vec2(0.0, 1.0));
	float d = hash21(i + vec2(1.0, 1.0));
	return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fbm2(vec2 p) {
	float v = 0.0;
	float amp = 0.5;
	mat2 m = mat2(vec2(0.8, 0.6), vec2(-0.6, 0.8));
	for (int i = 0; i < 3; i++) {
		v += amp * vnoise(p);
		p = m * p * 2.04;
		amp *= 0.5;
	}
	return v;
}

float caustics_pattern(vec2 xz, float t) {
	vec2 p1 = xz * 0.48 + vec2(t * 0.16, t * 0.11);
	vec2 p2 = xz * 0.63 - vec2(t * 0.13, -t * 0.19);
	float n1 = abs(vnoise(p1) * 2.0 - 1.0);
	float n2 = abs(vnoise(p2) * 2.0 - 1.0);
	float c = pow(1.0 - min(n1, n2), 5.0);
	return clamp(c, 0.0, 1.0);
}

void vertex() {
	vec3 world_base = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	vec2 wdir = length(u_wind_dir) > 0.001 ? normalize(u_wind_dir) : vec2(1.0, 0.0);
	float wind_factor = clamp(0.28 + u_wind_speed * 0.115, 0.18, 3.2);
	float base_amp = u_wave_height * clamp(0.28 + u_wind_speed * 0.105, 0.16, 2.4);

	float angles[8] = { 0.0, 0.37, -0.49, 0.91, -1.12, 0.19, -0.78, 1.48 };
	float weights[8] = { 0.30, 0.21, 0.15, 0.11, 0.085, 0.065, 0.045, 0.035 };
	float fmults[8] = { 0.88, 1.29, 1.78, 2.41, 3.17, 4.23, 5.61, 7.39 };
	float smults[8] = { 0.95, 1.12, 1.28, 1.45, 1.62, 1.84, 2.08, 2.35 };

	vec3 disp = vec3(0.0);
	vec2 grad = vec2(0.0);
	float crest_acc = 0.0;

	for (int i = 0; i < 8; i++) {
		vec2 dir = rot2(wdir, angles[i]);
		float k = max(u_wave_freq * fmults[i], 0.01);
		float amp = base_amp * weights[i];
		float speed = sqrt(9.81 * k) * smults[i] * wind_factor * 0.42;
		float phase = dot(dir, world_base.xz) * k - u_time * speed;
		float s = sin(phase);
		float c = cos(phase);

		float horiz = min(amp * u_choppiness * 0.42, 0.26 / k);

		disp.x += dir.x * horiz * c;
		disp.z += dir.y * horiz * c;
		disp.y += amp * s;

		grad += dir * (amp * k * c);
		crest_acc += max(s, 0.0) * weights[i] * (0.75 + 0.35 * float(i) / 7.0);
	}

	// Interactive contact ripples & wakes (32 slots)
	float rip_y = 0.0;
	vec2 rip_grad = vec2(0.0);
	float rip_foam = 0.0;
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
		vec2 diff = world_base.xz - pt.xy;
		float dist = length(diff);
		float speed = rp.y;
		float decay = rp.z;
		float ring_r = age * speed;
		float band = max(rp.x * (0.85 + age * 0.38), 0.45);
		float delta_r = dist - ring_r;
		float env = exp(-age * decay) * exp(-(delta_r * delta_r) / (band * band));
		if (env < 0.002) {
			continue;
		}
		float k_rip = 4.6 / max(rp.x, 0.45);
		float ph = delta_r * k_rip;
		float h_val = -cos(ph) * pt.w * env;
		rip_y += h_val;

		if (dist > 0.001) {
			float dh_dr = sin(ph) * k_rip * pt.w * env;
			rip_grad += (diff / dist) * dh_dr;
		}
		rip_foam += clamp(abs(h_val) * 3.8, 0.0, 1.0);
	}

	disp.y += rip_y;
	grad += rip_grad;

	VERTEX += (inverse(MODEL_MATRIX) * vec4(disp, 0.0)).xyz;
	vec3 world_n = normalize(vec3(-grad.x, 1.0, -grad.y));
	NORMAL = normalize((inverse(MODEL_MATRIX) * vec4(world_n, 0.0)).xyz);

	v_world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	v_wave_crest = crest_acc;
	v_ripple_foam = clamp(rip_foam, 0.0, 1.0);
}

void fragment() {
	vec2 wdir = length(u_wind_dir) > 0.001 ? normalize(u_wind_dir) : vec2(1.0, 0.0);
	float flow = u_time * (0.11 + u_wind_speed * 0.022);
	float cam_dist = length(CAMERA_POSITION_WORLD - v_world_pos);
	// Smoothly attenuate high-frequency micro-normals with distance to prevent distant pixel shimmering.
	float dist_aa = 1.0 - smoothstep(22.0, 95.0, cam_dist);

	// Domain-warped 3-layer organic micro-wave normals (zero grid repetition)
	vec2 warp = vec2(
		fbm2(v_world_pos.xz * 0.14 + wdir * (flow * 0.35)),
		fbm2(v_world_pos.xz * 0.14 - rot2(wdir, 1.15) * (flow * 0.29) + vec2(7.3, 4.1))
	) * 0.65;

	vec2 uv_a = v_world_pos.xz * 0.34 + warp + wdir * flow;
	vec2 uv_b = v_world_pos.xz * 0.78 - warp * 0.6 - rot2(wdir, 0.68) * (flow * 0.76);
	vec2 uv_c = v_world_pos.xz * 1.65 + rot2(wdir, -0.92) * (flow * 1.18);
	float eps = 0.09;
	float ha = fbm2(uv_a);
	float hax = fbm2(uv_a + vec2(eps, 0.0));
	float haz = fbm2(uv_a + vec2(0.0, eps));
	float hb = fbm2(uv_b);
	float hbx = fbm2(uv_b + vec2(eps, 0.0));
	float hbz = fbm2(uv_b + vec2(0.0, eps));
	float hc = fbm2(uv_c);
	float hcx = fbm2(uv_c + vec2(eps, 0.0));
	float hcz = fbm2(uv_c + vec2(0.0, eps));

	float detail_scale = clamp(0.14 + u_wind_speed * 0.020, 0.12, 0.52);
	vec2 grad_a = vec2(hax - ha, haz - ha) / eps;
	vec2 grad_b = vec2(hbx - hb, hbz - hb) / eps;
	vec2 grad_c = vec2(hcx - hc, hcz - hc) / eps;
	vec2 micro_grad = (grad_a * 0.52 + grad_b * 0.33 * (0.4 + 0.6 * dist_aa) + grad_c * 0.15 * dist_aa) * detail_scale;

	vec3 micro_n = normalize(vec3(-micro_grad.x, -micro_grad.y, 1.0));
	NORMAL_MAP = micro_n * 0.5 + 0.5;
	NORMAL_MAP_DEPTH = mix(0.32, 0.82, dist_aa);

	// Depth reconstruction (Godot 4.x Forward+ Vulkan/D3D12)
	float raw_depth = texture(depth_texture, SCREEN_UV).r;
	vec4 bg_view = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, raw_depth, 1.0);
	bg_view.xyz /= bg_view.w;
	float scene_depth = -bg_view.z;
	float water_depth = -VERTEX.z;
	float depth_diff = max(scene_depth - water_depth, 0.0);

	// Screen-space refraction with foreground anti-bleed guard
	vec2 refr_offset = micro_grad * u_refraction_strength * clamp(depth_diff * 0.75, 0.0, 1.0);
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

	// Underwater caustics in shallow water
	float caust = caustics_pattern(v_world_pos.xz + micro_grad * 1.4, u_time);
	float shallow_caust_mask = exp(-max(refr_depth_diff, 0.0) * 0.28) * u_caustics_strength;
	refracted_bg += vec3(0.75, 0.92, 1.0) * caust * shallow_caust_mask;

	// Beer-Lambert depth absorption
	float absorb = exp(-max(refr_depth_diff, 0.0) * max(u_clarity, 0.05));
	vec3 water_body = mix(u_deep_color, u_shallow_color, clamp(absorb, 0.0, 1.0));
	vec3 under_color = mix(water_body, refracted_bg * mix(vec3(1.0), u_shallow_color * 1.8, 1.0 - absorb), clamp(absorb * 0.92, 0.0, 1.0));

	// Schlick Fresnel reflection & thin-crest subsurface scattering (SSS)
	float ndv = clamp(dot(normalize(NORMAL), normalize(VIEW)), 0.0, 1.0);
	float fresnel = clamp(0.02 + 0.98 * pow(1.0 - ndv, u_fresnel_power), 0.0, 1.0);
	vec3 sss_glow = u_shallow_color * (1.8 * u_sss_strength * clamp(v_wave_crest, 0.0, 1.0) * (1.0 - ndv * 0.5));

	vec3 final_color = mix(under_color + sss_glow, water_body * 1.15, fresnel * 0.55);

	// Organic lacy shoreline foam + steep crest whitecaps + interactive wake foam
	float foam_n1 = fbm2(v_world_pos.xz * 0.95 + warp * 1.3 + wdir * (flow * 0.45));
	float foam_n2 = fbm2(v_world_pos.xz * 2.4 - rot2(wdir, 0.85) * (flow * 0.35));
	float foam_lace = foam_n1 * 0.65 + foam_n2 * 0.35;
	float shore_band = 1.0 - smoothstep(0.0, max(u_shore_foam_depth, 0.05), depth_diff);
	float shore_wave = sin(depth_diff * 7.5 - u_time * 2.4 + foam_n1 * 3.0) * 0.5 + 0.5;
	float shore_foam = smoothstep(0.28, 0.70, shore_band * (0.7 + 0.3 * shore_wave) + (foam_lace - 0.48) * 0.48) * shore_band;
	float crest_foam = smoothstep(u_crest_foam_threshold, u_crest_foam_threshold + 0.32, v_wave_crest + (foam_lace - 0.5) * 0.28) * clamp(u_wind_speed * 0.085, 0.0, 1.0);
	float wake_foam = smoothstep(0.16, 0.72, v_ripple_foam * (0.6 + foam_lace * 0.55));
	float total_foam = clamp((shore_foam + crest_foam * 0.85 + wake_foam) * u_foam_intensity, 0.0, 1.0);

	// Distance-stabilized roughness avoids specular pixel flicker far away
	float aa_roughness = mix(max(u_roughness, 0.14), u_roughness, dist_aa);

	ALBEDO = mix(final_color, u_foam_color, total_foam);
	METALLIC = mix(u_metallic, 0.0, total_foam);
	ROUGHNESS = mix(aa_roughness, 0.78, total_foam);
	SPECULAR = mix(0.95, 0.25, total_foam);
	ALPHA = clamp(smoothstep(0.0, 0.14, depth_diff) * 0.96 + total_foam * 0.9, 0.0, 1.0);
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
		} break;

		case NOTIFICATION_PHYSICS_PROCESS: {
			if (Engine::get_singleton() && Engine::get_singleton()->is_editor_hint()) {
				return;
			}
			_step_water_interactions(get_physics_process_delta_time());
		} break;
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
		const float str = CLAMP(ripple_strength * (0.65f + impact_speed * 0.14f), 0.12f, 1.35f);
		const float rad = CLAMP(0.95f + impact_speed * 0.08f, 0.7f, 2.6f);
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
				float wake_str = CLAMP(ripple_strength * (0.45f + speed_est * 0.06f), 0.10f, 0.95f);
				add_ripple(Vector3(pos.x, surface_y, pos.z), wake_str, 0.9f);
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

				// Hydrodynamic linear & angular drag
				const Vector3 vel = rb->get_linear_velocity();
				const Vector3 drag_force = -vel * (mass * water_drag * CLAMP(submerged_factor, 0.25f, 1.5f));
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
		const float k_rip = 4.6f / MAX(r.radius, 0.45f);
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

float HybridWater3D::get_water_height_at(const Vector3 &p_world_pos) const {
	const float base_y = is_inside_tree() ? get_global_position().y : get_position().y;
	const Vector2 xz(p_world_pos.x, p_world_pos.z);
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
			wave_height = 0.14f;
			wave_choppiness = 0.25f;
			wave_frequency = 0.26f;
			shallow_color = Color(0.06f, 0.28f, 0.30f);
			deep_color = Color(0.012f, 0.045f, 0.085f);
			water_clarity = 0.45f;
			roughness = 0.025f;
			foam_intensity = 0.55f;
			sss_strength = 0.25f;
			break;
		case PRESET_BREEZY_COAST:
			wind_speed = 7.5f;
			wave_height = 0.42f;
			wave_choppiness = 0.58f;
			wave_frequency = 0.21f;
			shallow_color = Color(0.05f, 0.36f, 0.40f);
			deep_color = Color(0.015f, 0.07f, 0.14f);
			water_clarity = 0.36f;
			roughness = 0.045f;
			foam_intensity = 0.88f;
			sss_strength = 0.45f;
			break;
		case PRESET_STORMY_OCEAN:
			wind_speed = 18.5f;
			wave_height = 1.15f;
			wave_choppiness = 0.92f;
			wave_frequency = 0.14f;
			shallow_color = Color(0.06f, 0.17f, 0.21f);
			deep_color = Color(0.01f, 0.03f, 0.065f);
			water_clarity = 0.68f;
			roughness = 0.09f;
			foam_intensity = 1.25f;
			crest_foam_threshold = 0.36f;
			sss_strength = 0.52f;
			break;
		case PRESET_TROPICAL_LAGOON:
			wind_speed = 4.2f;
			wave_height = 0.22f;
			wave_choppiness = 0.35f;
			wave_frequency = 0.24f;
			shallow_color = Color(0.08f, 0.66f, 0.64f);
			deep_color = Color(0.02f, 0.18f, 0.34f);
			water_clarity = 0.20f;
			roughness = 0.035f;
			foam_intensity = 0.75f;
			caustics_strength = 0.55f;
			sss_strength = 0.65f;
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
	shore_foam_depth = CLAMP(p_depth, 0.05f, 5.0f);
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
