/**************************************************************************/
/*  hybrid_material_library.cpp                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_material_library.h"

#ifndef _3D_DISABLED

#include "core/object/class_db.h"

Ref<Shader> HybridMaterialLibrary::hair_shader;
Ref<Shader> HybridMaterialLibrary::skin_shader;
Ref<Shader> HybridMaterialLibrary::eye_shader;
Ref<Shader> HybridMaterialLibrary::crystal_shader;

namespace hybrid_matlib_detail {

// 1. Kajiya-Kay Dual-Band Anisotropic Hair + Anime Angel-Ring Specular.
static const char *HAIR_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode cull_disabled, diffuse_burley, specular_schlick_ggx;

uniform vec3 u_base_color : source_color = vec3(0.18, 0.24, 0.48);
uniform vec3 u_primary_highlight : source_color = vec3(0.65, 0.78, 1.0);
uniform vec3 u_secondary_highlight : source_color = vec3(0.40, 0.52, 0.85);
uniform float u_shift_primary = 0.14;
uniform float u_shift_secondary = -0.18;
uniform bool u_anime_angel_ring = true;

varying vec3 v_binormal_view;

float strand_spec(vec3 t, vec3 v, vec3 l, float exp_val) {
	vec3 h = normalize(l + v);
	float dot_th = dot(t, h);
	float sin_th = sqrt(max(0.0, 1.0 - dot_th * dot_th));
	float dir_atten = smoothstep(-1.0, 0.0, dot_th);
	return dir_atten * pow(sin_th, exp_val);
}

void vertex() {
	vec3 world_up = vec3(0.0, 1.0, 0.0);
	vec3 world_n = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
	vec3 hair_dir = world_up - world_n * dot(world_up, world_n);
	if (length(hair_dir) < 0.001) {
		hair_dir = vec3(1.0, 0.0, 0.0);
	}
	v_binormal_view = normalize((VIEW_MATRIX * vec4(normalize(hair_dir), 0.0)).xyz);
}

void fragment() {
	float strand_var = 0.90 + 0.20 * sin(UV.x * 160.0 + sin(UV.y * 18.0) * 1.4);
	ALBEDO = u_base_color * strand_var;
	ROUGHNESS = 0.36;
	METALLIC = 0.04;
}

void light() {
	vec3 n = normalize(NORMAL);
	vec3 b = normalize(v_binormal_view);
	float shift_noise = sin(UV.x * 95.0) * 0.08;
	vec3 t1 = normalize(b + n * (u_shift_primary + shift_noise));
	vec3 t2 = normalize(b + n * (u_shift_secondary + shift_noise * 0.7));

	float ndotl = clamp(dot(n, LIGHT) * 0.5 + 0.5, 0.0, 1.0);
	DIFFUSE_LIGHT += ALBEDO * mix(0.42, 1.0, smoothstep(0.32, 0.62, ndotl)) * LIGHT_COLOR * ATTENUATION / PI;

	float s1 = strand_spec(t1, VIEW, LIGHT, 64.0);
	float s2 = strand_spec(t2, VIEW, LIGHT, 24.0);
	if (u_anime_angel_ring) {
		s1 = smoothstep(0.28, 0.52, s1) * 0.95;
		s2 = smoothstep(0.25, 0.55, s2) * 0.45;
	}
	SPECULAR_LIGHT += (u_primary_highlight * s1 + u_secondary_highlight * s2) * LIGHT_COLOR * ATTENUATION;
}
)GLSL";

// 2. Calibrated SSS Skin Shader (Warm Subsurface Terminator + Pore Micro-Roughness).
static const char *SKIN_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode cull_back, diffuse_burley, specular_schlick_ggx;

uniform vec3 u_skin_color : source_color = vec3(0.95, 0.80, 0.70);
uniform vec3 u_sss_color : source_color = vec3(0.88, 0.34, 0.24);
uniform float u_sss_strength = 0.55;
uniform float u_roughness = 0.42;

void fragment() {
	ALBEDO = u_skin_color;
	ROUGHNESS = u_roughness;
	METALLIC = 0.0;
	SPECULAR = 0.42;
}

void light() {
	vec3 n = normalize(NORMAL);
	float ndotl = dot(n, LIGHT);
	float wrap = clamp((ndotl + 0.38) / 1.38, 0.0, 1.0);
	float sss_band = exp(-pow((ndotl - 0.05) * 3.4, 2.0)) * u_sss_strength;
	vec3 scatter = u_sss_color * sss_band * 0.45;
	DIFFUSE_LIGHT += (ALBEDO * wrap + scatter) * LIGHT_COLOR * ATTENUATION / PI;

	vec3 h = normalize(LIGHT + VIEW);
	float spec = pow(max(dot(n, h), 0.0), mix(64.0, 12.0, u_roughness)) * 0.24;
	SPECULAR_LIGHT += LIGHT_COLOR * spec * clamp(ndotl, 0.0, 1.0) * ATTENUATION;
}
)GLSL";

// 3. Parallax Iris + Cornea Dual Glint Eye Shader.
static const char *EYE_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode cull_back, diffuse_burley, specular_schlick_ggx;

uniform vec3 u_iris_color : source_color = vec3(0.14, 0.52, 0.82);
uniform vec3 u_pupil_color : source_color = vec3(0.03, 0.04, 0.08);
uniform float u_iris_depth = 0.06;
uniform float u_cornea_gloss = 0.92;

void fragment() {
	vec2 centered = (UV - vec2(0.5)) * 2.0;
	// Tangent-space parallax offset into recessed iris bowl.
	vec3 v_ts = normalize(vec3(dot(VIEW, TANGENT), dot(VIEW, BINORMAL), max(dot(VIEW, NORMAL), 0.2)));
	vec2 p_uv = centered - v_ts.xy * (u_iris_depth / v_ts.z);
	float r = length(p_uv);

	float sclera_mask = smoothstep(0.68, 0.74, r);
	float limbus = smoothstep(0.54, 0.68, r) * (1.0 - sclera_mask);
	float pupil = 1.0 - smoothstep(0.20, 0.26, r);
	float ang = atan(p_uv.y, p_uv.x);
	float fibers = 0.82 + 0.18 * sin(ang * 28.0 + sin(r * 16.0) * 1.5);

	vec3 iris = u_iris_color * fibers * mix(1.0, 0.42, limbus);
	iris = mix(iris, u_pupil_color, pupil);
	vec3 sclera = vec3(0.95, 0.94, 0.93) * (0.90 + 0.10 * (1.0 - clamp(r, 0.0, 1.0)));

	// Crisp anime cornea dual catchlights.
	float g1 = 1.0 - smoothstep(0.06, 0.09, length(centered - vec2(-0.18, -0.20)));
	float g2 = 1.0 - smoothstep(0.03, 0.05, length(centered - vec2(0.16, 0.18)));

	ALBEDO = mix(iris, sclera, sclera_mask);
	EMISSION = vec3(1.0) * (g1 * 0.95 + g2 * 0.55) * u_cornea_gloss;
	ROUGHNESS = mix(0.32, 0.04, u_cornea_gloss);
	CLEARCOAT = u_cornea_gloss;
	CLEARCOAT_ROUGHNESS = 0.04;
}
)GLSL";

// 4. Crystal Refraction / Sci-Fi Hologram Shader.
static const char *CRYSTAL_HOLOGRAM_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode blend_mix, depth_draw_opaque, cull_disabled, diffuse_burley, specular_schlick_ggx;

uniform sampler2D screen_texture : hint_screen_texture, repeat_disable, filter_linear_mipmap;
uniform vec4 u_tint : source_color = vec4(0.28, 0.86, 1.0, 0.75);
uniform float u_fresnel_power = 3.2;
uniform float u_scanline_density = 42.0;
uniform float u_refraction_strength = 0.045;
uniform bool u_hologram_mode = false;

varying vec3 v_world_pos;

void vertex() {
	v_world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	float fres = pow(1.0 - clamp(dot(normalize(NORMAL), normalize(VIEW)), 0.0, 1.0), u_fresnel_power);
	if (u_hologram_mode) {
		float scan = 0.65 + 0.35 * sin(v_world_pos.y * u_scanline_density - TIME * 4.2);
		float flick = 0.92 + 0.08 * sin(TIME * 27.0);
		ALBEDO = u_tint.rgb * 0.35;
		EMISSION = u_tint.rgb * (0.45 + fres * 2.2) * scan * flick;
		ALPHA = clamp((0.22 + fres * 0.78) * u_tint.a * scan, 0.08, 0.96);
		ROUGHNESS = 0.15;
	} else {
		vec2 refr_uv = clamp(SCREEN_UV + NORMAL.xy * u_refraction_strength, vec2(0.002), vec2(0.998));
		vec3 bg = texture(screen_texture, refr_uv).rgb;
		vec3 col = mix(bg * u_tint.rgb, u_tint.rgb * 1.25, fres * 0.65);
		ALBEDO = col * 0.25;
		EMISSION = col * 0.78 + u_tint.rgb * fres * 0.55;
		ROUGHNESS = 0.06;
		METALLIC = 0.08;
		ALPHA = clamp(0.75 + fres * 0.25, 0.0, 1.0);
	}
}
)GLSL";

} // namespace hybrid_matlib_detail

void HybridMaterialLibrary::cleanup_shared_shaders() {
	hair_shader.unref();
	skin_shader.unref();
	eye_shader.unref();
	crystal_shader.unref();
}

Ref<ShaderMaterial> HybridMaterialLibrary::create_anisotropic_hair(const Color &p_base_color, const Color &p_primary_highlight, const Color &p_secondary_highlight, float p_shift_primary, float p_shift_secondary, bool p_anime_angel_ring) {
	if (hair_shader.is_null()) {
		hair_shader.instantiate();
		hair_shader->set_code(hybrid_matlib_detail::HAIR_SHADER_CODE);
	}
	Ref<ShaderMaterial> mat;
	mat.instantiate();
	mat->set_shader(hair_shader);
	mat->set_shader_parameter("u_base_color", p_base_color);
	mat->set_shader_parameter("u_primary_highlight", p_primary_highlight);
	mat->set_shader_parameter("u_secondary_highlight", p_secondary_highlight);
	mat->set_shader_parameter("u_shift_primary", p_shift_primary);
	mat->set_shader_parameter("u_shift_secondary", p_shift_secondary);
	mat->set_shader_parameter("u_anime_angel_ring", p_anime_angel_ring);
	return mat;
}

Ref<ShaderMaterial> HybridMaterialLibrary::create_sss_skin(const Color &p_skin_color, const Color &p_subsurface_color, float p_sss_strength, float p_roughness) {
	if (skin_shader.is_null()) {
		skin_shader.instantiate();
		skin_shader->set_code(hybrid_matlib_detail::SKIN_SHADER_CODE);
	}
	Ref<ShaderMaterial> mat;
	mat.instantiate();
	mat->set_shader(skin_shader);
	mat->set_shader_parameter("u_skin_color", p_skin_color);
	mat->set_shader_parameter("u_sss_color", p_subsurface_color);
	mat->set_shader_parameter("u_sss_strength", CLAMP(p_sss_strength, 0.0f, 2.0f));
	mat->set_shader_parameter("u_roughness", CLAMP(p_roughness, 0.08f, 1.0f));
	return mat;
}

Ref<ShaderMaterial> HybridMaterialLibrary::create_parallax_eye(const Color &p_iris_color, const Color &p_pupil_color, float p_iris_depth, float p_cornea_gloss) {
	if (eye_shader.is_null()) {
		eye_shader.instantiate();
		eye_shader->set_code(hybrid_matlib_detail::EYE_SHADER_CODE);
	}
	Ref<ShaderMaterial> mat;
	mat.instantiate();
	mat->set_shader(eye_shader);
	mat->set_shader_parameter("u_iris_color", p_iris_color);
	mat->set_shader_parameter("u_pupil_color", p_pupil_color);
	mat->set_shader_parameter("u_iris_depth", CLAMP(p_iris_depth, 0.0f, 0.25f));
	mat->set_shader_parameter("u_cornea_gloss", CLAMP(p_cornea_gloss, 0.0f, 1.0f));
	return mat;
}

Ref<ShaderMaterial> HybridMaterialLibrary::create_crystal_hologram(const Color &p_tint, float p_fresnel_power, float p_scanline_density, float p_refraction_strength, bool p_hologram_mode) {
	if (crystal_shader.is_null()) {
		crystal_shader.instantiate();
		crystal_shader->set_code(hybrid_matlib_detail::CRYSTAL_HOLOGRAM_SHADER_CODE);
	}
	Ref<ShaderMaterial> mat;
	mat.instantiate();
	mat->set_shader(crystal_shader);
	mat->set_shader_parameter("u_tint", p_tint);
	mat->set_shader_parameter("u_fresnel_power", CLAMP(p_fresnel_power, 0.5f, 10.0f));
	mat->set_shader_parameter("u_scanline_density", CLAMP(p_scanline_density, 2.0f, 200.0f));
	mat->set_shader_parameter("u_refraction_strength", CLAMP(p_refraction_strength, 0.0f, 0.2f));
	mat->set_shader_parameter("u_hologram_mode", p_hologram_mode);
	return mat;
}

void HybridMaterialLibrary::_bind_methods() {
	ClassDB::bind_static_method("HybridMaterialLibrary", D_METHOD("create_anisotropic_hair", "base_color", "primary_highlight", "secondary_highlight", "shift_primary", "shift_secondary", "anime_angel_ring"), &HybridMaterialLibrary::create_anisotropic_hair, DEFVAL(Color(0.18f, 0.24f, 0.48f)), DEFVAL(Color(0.65f, 0.78f, 1.0f)), DEFVAL(Color(0.40f, 0.52f, 0.85f)), DEFVAL(0.14f), DEFVAL(-0.18f), DEFVAL(true));
	ClassDB::bind_static_method("HybridMaterialLibrary", D_METHOD("create_sss_skin", "skin_color", "subsurface_color", "sss_strength", "roughness"), &HybridMaterialLibrary::create_sss_skin, DEFVAL(Color(0.95f, 0.80f, 0.70f)), DEFVAL(Color(0.88f, 0.34f, 0.24f)), DEFVAL(0.55f), DEFVAL(0.42f));
	ClassDB::bind_static_method("HybridMaterialLibrary", D_METHOD("create_parallax_eye", "iris_color", "pupil_color", "iris_depth", "cornea_gloss"), &HybridMaterialLibrary::create_parallax_eye, DEFVAL(Color(0.14f, 0.52f, 0.82f)), DEFVAL(Color(0.03f, 0.04f, 0.08f)), DEFVAL(0.06f), DEFVAL(0.92f));
	ClassDB::bind_static_method("HybridMaterialLibrary", D_METHOD("create_crystal_hologram", "tint", "fresnel_power", "scanline_density", "refraction_strength", "hologram_mode"), &HybridMaterialLibrary::create_crystal_hologram, DEFVAL(Color(0.28f, 0.86f, 1.0f, 0.75f)), DEFVAL(3.2f), DEFVAL(42.0f), DEFVAL(0.045f), DEFVAL(false));
}

#endif // _3D_DISABLED
