/**************************************************************************/
/*  hybrid_post_fx_volume_3d.cpp                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_post_fx_volume_3d.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"

Vector<HybridPostFXVolume3D *> HybridPostFXVolume3D::active_volumes;
Ref<Shader> HybridPostFXVolume3D::post_fx_shader;

namespace hybrid_postfx_detail {

struct PostFXSort {
	HybridPostFXVolume3D *vol = nullptr;
	float weight = 0.0f;
	bool operator<(const PostFXSort &p_o) const { return vol->get_priority() < p_o.vol->get_priority(); }
};

static const char *SCREEN_POST_FX_SHADER = R"GLSL(
shader_type canvas_item;

uniform sampler2D screen_texture : hint_screen_texture, repeat_disable, filter_linear_mipmap;
uniform float u_vignette = 0.18;
uniform float u_chromatic_aberration = 0.0015;
uniform float u_motion_blur = 0.0;
uniform vec2 u_blur_dir = vec2(0.0, 0.0);

void fragment() {
	vec2 uv = SCREEN_UV;
	vec2 centered = uv - vec2(0.5);
	float r2 = dot(centered, centered);

	vec3 col;
	if (u_chromatic_aberration > 0.00005) {
		vec2 ca = centered * (u_chromatic_aberration * (0.5 + r2 * 2.5));
		col.r = texture(screen_texture, clamp(uv + ca, vec2(0.001), vec2(0.999))).r;
		col.g = texture(screen_texture, uv).g;
		col.b = texture(screen_texture, clamp(uv - ca, vec2(0.001), vec2(0.999))).b;
	} else {
		col = texture(screen_texture, uv).rgb;
	}

	if (u_motion_blur > 0.005) {
		vec2 dir = (length(u_blur_dir) > 0.0001) ? u_blur_dir : centered * 0.02;
		vec3 accum = col;
		for (int i = 1; i <= 4; i++) {
			float f = float(i) * 0.25 * u_motion_blur;
			accum += texture(screen_texture, clamp(uv + dir * f, vec2(0.001), vec2(0.999))).rgb;
			accum += texture(screen_texture, clamp(uv - dir * f, vec2(0.001), vec2(0.999))).rgb;
		}
		col = accum / 9.0;
	}

	float vig = 1.0 - smoothstep(0.18, 0.85, sqrt(r2)) * u_vignette;
	COLOR = vec4(col * vig, 1.0);
}
)GLSL";

} // namespace hybrid_postfx_detail

HybridPostFXVolume3D::~HybridPostFXVolume3D() {
	active_volumes.erase(this);
}

void HybridPostFXVolume3D::cleanup_shared_shader() {
	post_fx_shader.unref();
}

void HybridPostFXVolume3D::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		if (!active_volumes.has(this)) {
			active_volumes.push_back(this);
		}
	} else if (p_what == NOTIFICATION_EXIT_TREE) {
		active_volumes.erase(this);
	}
}

float HybridPostFXVolume3D::compute_weight_at(const Vector3 &p_world_pos) const {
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
	return t * t * (3.0f - 2.0f * t);
}

Dictionary HybridPostFXVolume3D::evaluate_blend_at(const Vector3 &p_world_pos) {
	Dictionary d;
	d["active_count"] = 0;
	Vector<hybrid_postfx_detail::PostFXSort> list;
	for (int i = 0; i < active_volumes.size(); i++) {
		HybridPostFXVolume3D *v = active_volumes[i];
		if (!v || !v->is_inside_tree()) {
			continue;
		}
		float w = v->compute_weight_at(p_world_pos);
		if (w > 0.0001f) {
			list.push_back({ v, w });
		}
	}
	if (list.is_empty()) {
		return d;
	}
	list.sort();

	HybridPostFXVolume3D *v0 = list[0].vol;
	float br = v0->brightness;
	float co = v0->contrast;
	float sa = v0->saturation;
	bool bl_en = v0->bloom_enabled;
	float bl_th = v0->bloom_threshold;
	float bl_in = v0->bloom_intensity;
	bool dof_en = v0->dof_enabled;
	float dof_far = v0->dof_far_distance;
	float dof_tr = v0->dof_far_transition;
	float dof_near = v0->dof_near_distance;
	float dof_amt = v0->dof_blur_amount;
	float vig = v0->vignette_strength;
	float ca = v0->chromatic_aberration;
	float mb = v0->motion_blur_strength;
	Ref<Texture> lut = v0->lut_texture;

	for (int i = 1; i < list.size(); i++) {
		HybridPostFXVolume3D *v = list[i].vol;
		float w = list[i].weight;
		br = Math::lerp(br, v->brightness, w);
		co = Math::lerp(co, v->contrast, w);
		sa = Math::lerp(sa, v->saturation, w);
		bl_th = Math::lerp(bl_th, v->bloom_threshold, w);
		bl_in = Math::lerp(bl_in, v->bloom_intensity, w);
		dof_far = Math::lerp(dof_far, v->dof_far_distance, w);
		dof_tr = Math::lerp(dof_tr, v->dof_far_transition, w);
		dof_near = Math::lerp(dof_near, v->dof_near_distance, w);
		dof_amt = Math::lerp(dof_amt, v->dof_blur_amount, w);
		vig = Math::lerp(vig, v->vignette_strength, w);
		ca = Math::lerp(ca, v->chromatic_aberration, w);
		mb = Math::lerp(mb, v->motion_blur_strength, w);
		if (w >= 0.5f) {
			bl_en = v->bloom_enabled;
			dof_en = v->dof_enabled;
			if (v->lut_texture.is_valid()) {
				lut = v->lut_texture;
			}
		}
	}

	d["active_count"] = list.size();
	d["brightness"] = br;
	d["contrast"] = co;
	d["saturation"] = sa;
	d["bloom_enabled"] = bl_en;
	d["bloom_threshold"] = bl_th;
	d["bloom_intensity"] = bl_in;
	d["dof_enabled"] = dof_en;
	d["dof_far_distance"] = dof_far;
	d["dof_far_transition"] = dof_tr;
	d["dof_near_distance"] = dof_near;
	d["dof_blur_amount"] = dof_amt;
	d["vignette_strength"] = vig;
	d["chromatic_aberration"] = ca;
	d["motion_blur_strength"] = mb;
	d["lut_texture"] = lut;
	return d;
}

Dictionary HybridPostFXVolume3D::apply_to_camera_and_environment(const Vector3 &p_world_pos, Camera3D *p_camera, const Ref<Environment> &p_env, const Ref<ShaderMaterial> &p_screen_overlay_mat) {
	Dictionary b = evaluate_blend_at(p_world_pos);
	if (int(b["active_count"]) == 0) {
		return b;
	}
	if (p_env.is_valid()) {
		p_env->set_adjustment_enabled(true);
		p_env->set_adjustment_brightness(float(b["brightness"]));
		p_env->set_adjustment_contrast(float(b["contrast"]));
		p_env->set_adjustment_saturation(float(b["saturation"]));
		Ref<Texture> lut = b["lut_texture"];
		if (lut.is_valid()) {
			p_env->set_adjustment_color_correction(lut);
		}
		p_env->set_glow_enabled(bool(b["bloom_enabled"]));
		p_env->set_glow_hdr_bleed_threshold(float(b["bloom_threshold"]));
		p_env->set_glow_intensity(float(b["bloom_intensity"]));
	}
	if (p_camera) {
		Ref<CameraAttributesPractical> attrs = p_camera->get_attributes();
		if (attrs.is_null() && bool(b["dof_enabled"])) {
			attrs.instantiate();
			p_camera->set_attributes(attrs);
		}
		if (attrs.is_valid()) {
			bool dof_on = bool(b["dof_enabled"]);
			attrs->set_dof_blur_far_enabled(dof_on);
			attrs->set_dof_blur_far_distance(float(b["dof_far_distance"]));
			attrs->set_dof_blur_far_transition(float(b["dof_far_transition"]));
			attrs->set_dof_blur_near_distance(float(b["dof_near_distance"]));
			attrs->set_dof_blur_amount(float(b["dof_blur_amount"]));
		}
	}
	if (p_screen_overlay_mat.is_valid()) {
		p_screen_overlay_mat->set_shader_parameter("u_vignette", float(b["vignette_strength"]));
		p_screen_overlay_mat->set_shader_parameter("u_chromatic_aberration", float(b["chromatic_aberration"]));
		p_screen_overlay_mat->set_shader_parameter("u_motion_blur", float(b["motion_blur_strength"]));
	}
	return b;
}

Ref<ShaderMaterial> HybridPostFXVolume3D::create_screen_post_fx_material() {
	if (post_fx_shader.is_null()) {
		post_fx_shader.instantiate();
		post_fx_shader->set_code(hybrid_postfx_detail::SCREEN_POST_FX_SHADER);
	}
	Ref<ShaderMaterial> mat;
	mat.instantiate();
	mat->set_shader(post_fx_shader);
	return mat;
}

void HybridPostFXVolume3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_priority", "priority"), &HybridPostFXVolume3D::set_priority);
	ClassDB::bind_method(D_METHOD("get_priority"), &HybridPostFXVolume3D::get_priority);
	ClassDB::bind_method(D_METHOD("set_extents", "extents"), &HybridPostFXVolume3D::set_extents);
	ClassDB::bind_method(D_METHOD("get_extents"), &HybridPostFXVolume3D::get_extents);
	ClassDB::bind_method(D_METHOD("set_blend_distance", "distance"), &HybridPostFXVolume3D::set_blend_distance);
	ClassDB::bind_method(D_METHOD("get_blend_distance"), &HybridPostFXVolume3D::get_blend_distance);
	ClassDB::bind_method(D_METHOD("set_is_global", "global"), &HybridPostFXVolume3D::set_is_global);
	ClassDB::bind_method(D_METHOD("get_is_global"), &HybridPostFXVolume3D::get_is_global);
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridPostFXVolume3D::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridPostFXVolume3D::is_enabled);
	ClassDB::bind_method(D_METHOD("set_lut_texture", "texture"), &HybridPostFXVolume3D::set_lut_texture);
	ClassDB::bind_method(D_METHOD("get_lut_texture"), &HybridPostFXVolume3D::get_lut_texture);
	ClassDB::bind_method(D_METHOD("set_brightness", "val"), &HybridPostFXVolume3D::set_brightness);
	ClassDB::bind_method(D_METHOD("get_brightness"), &HybridPostFXVolume3D::get_brightness);
	ClassDB::bind_method(D_METHOD("set_contrast", "val"), &HybridPostFXVolume3D::set_contrast);
	ClassDB::bind_method(D_METHOD("get_contrast"), &HybridPostFXVolume3D::get_contrast);
	ClassDB::bind_method(D_METHOD("set_saturation", "val"), &HybridPostFXVolume3D::set_saturation);
	ClassDB::bind_method(D_METHOD("get_saturation"), &HybridPostFXVolume3D::get_saturation);
	ClassDB::bind_method(D_METHOD("set_bloom_enabled", "enabled"), &HybridPostFXVolume3D::set_bloom_enabled);
	ClassDB::bind_method(D_METHOD("is_bloom_enabled"), &HybridPostFXVolume3D::is_bloom_enabled);
	ClassDB::bind_method(D_METHOD("set_bloom_threshold", "val"), &HybridPostFXVolume3D::set_bloom_threshold);
	ClassDB::bind_method(D_METHOD("get_bloom_threshold"), &HybridPostFXVolume3D::get_bloom_threshold);
	ClassDB::bind_method(D_METHOD("set_bloom_intensity", "val"), &HybridPostFXVolume3D::set_bloom_intensity);
	ClassDB::bind_method(D_METHOD("get_bloom_intensity"), &HybridPostFXVolume3D::get_bloom_intensity);
	ClassDB::bind_method(D_METHOD("set_dof_enabled", "enabled"), &HybridPostFXVolume3D::set_dof_enabled);
	ClassDB::bind_method(D_METHOD("is_dof_enabled"), &HybridPostFXVolume3D::is_dof_enabled);
	ClassDB::bind_method(D_METHOD("set_dof_far_distance", "val"), &HybridPostFXVolume3D::set_dof_far_distance);
	ClassDB::bind_method(D_METHOD("get_dof_far_distance"), &HybridPostFXVolume3D::get_dof_far_distance);
	ClassDB::bind_method(D_METHOD("set_dof_far_transition", "val"), &HybridPostFXVolume3D::set_dof_far_transition);
	ClassDB::bind_method(D_METHOD("get_dof_far_transition"), &HybridPostFXVolume3D::get_dof_far_transition);
	ClassDB::bind_method(D_METHOD("set_dof_near_distance", "val"), &HybridPostFXVolume3D::set_dof_near_distance);
	ClassDB::bind_method(D_METHOD("get_dof_near_distance"), &HybridPostFXVolume3D::get_dof_near_distance);
	ClassDB::bind_method(D_METHOD("set_dof_blur_amount", "val"), &HybridPostFXVolume3D::set_dof_blur_amount);
	ClassDB::bind_method(D_METHOD("get_dof_blur_amount"), &HybridPostFXVolume3D::get_dof_blur_amount);
	ClassDB::bind_method(D_METHOD("set_vignette_strength", "val"), &HybridPostFXVolume3D::set_vignette_strength);
	ClassDB::bind_method(D_METHOD("get_vignette_strength"), &HybridPostFXVolume3D::get_vignette_strength);
	ClassDB::bind_method(D_METHOD("set_chromatic_aberration", "val"), &HybridPostFXVolume3D::set_chromatic_aberration);
	ClassDB::bind_method(D_METHOD("get_chromatic_aberration"), &HybridPostFXVolume3D::get_chromatic_aberration);
	ClassDB::bind_method(D_METHOD("set_motion_blur_strength", "val"), &HybridPostFXVolume3D::set_motion_blur_strength);
	ClassDB::bind_method(D_METHOD("get_motion_blur_strength"), &HybridPostFXVolume3D::get_motion_blur_strength);
	ClassDB::bind_method(D_METHOD("compute_weight_at", "world_pos"), &HybridPostFXVolume3D::compute_weight_at);

	ClassDB::bind_static_method("HybridPostFXVolume3D", D_METHOD("evaluate_blend_at", "world_pos"), &HybridPostFXVolume3D::evaluate_blend_at);
	ClassDB::bind_static_method("HybridPostFXVolume3D", D_METHOD("apply_to_camera_and_environment", "world_pos", "camera", "environment", "screen_overlay_mat"), &HybridPostFXVolume3D::apply_to_camera_and_environment, DEFVAL(Ref<ShaderMaterial>()));
	ClassDB::bind_static_method("HybridPostFXVolume3D", D_METHOD("create_screen_post_fx_material"), &HybridPostFXVolume3D::create_screen_post_fx_material);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "priority"), "set_priority", "get_priority");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "extents"), "set_extents", "get_extents");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "blend_distance", PROPERTY_HINT_RANGE, "0.0,200.0,0.5,suffix:m"), "set_blend_distance", "get_blend_distance");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "is_global"), "set_is_global", "get_is_global");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "lut_texture", PROPERTY_HINT_RESOURCE_TYPE, "Texture"), "set_lut_texture", "get_lut_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "brightness", PROPERTY_HINT_RANGE, "0.2,2.5,0.02"), "set_brightness", "get_brightness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "contrast", PROPERTY_HINT_RANGE, "0.2,2.5,0.02"), "set_contrast", "get_contrast");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "saturation", PROPERTY_HINT_RANGE, "0.0,2.5,0.02"), "set_saturation", "get_saturation");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "bloom_enabled"), "set_bloom_enabled", "is_bloom_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bloom_threshold", PROPERTY_HINT_RANGE, "0.1,4.0,0.05"), "set_bloom_threshold", "get_bloom_threshold");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bloom_intensity", PROPERTY_HINT_RANGE, "0.0,2.0,0.02"), "set_bloom_intensity", "get_bloom_intensity");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "dof_enabled"), "set_dof_enabled", "is_dof_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "dof_far_distance", PROPERTY_HINT_RANGE, "0.5,200.0,0.5,suffix:m"), "set_dof_far_distance", "get_dof_far_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "dof_far_transition", PROPERTY_HINT_RANGE, "0.2,100.0,0.2,suffix:m"), "set_dof_far_transition", "get_dof_far_transition");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "dof_near_distance", PROPERTY_HINT_RANGE, "0.1,50.0,0.1,suffix:m"), "set_dof_near_distance", "get_dof_near_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "dof_blur_amount", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_dof_blur_amount", "get_dof_blur_amount");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "vignette_strength", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_vignette_strength", "get_vignette_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "chromatic_aberration", PROPERTY_HINT_RANGE, "0.0,0.02,0.0005"), "set_chromatic_aberration", "get_chromatic_aberration");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "motion_blur_strength", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_motion_blur_strength", "get_motion_blur_strength");
}

#endif // _3D_DISABLED
