/**************************************************************************/
/*  hybrid_toon_material.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_toon_material.h"

#ifndef _3D_DISABLED

#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

Ref<Shader> HybridToonMaterial::shared_toon_shader;

namespace hybrid_toon_detail {

// Anime Cel + SDF Face Shadow + Depth-Based Rim + Hybrid PBR Switch (Vulkan 1.3 Forward+ safe).
static const char *HYBRID_TOON_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode cull_back, diffuse_toon, specular_toon;

uniform sampler2D depth_texture : hint_depth_texture, repeat_disable, filter_nearest;

uniform vec4 u_albedo_color : source_color = vec4(0.95, 0.90, 0.86, 1.0);
uniform sampler2D u_albedo_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform bool u_has_albedo_tex = false;

uniform vec3 u_shadow_tint : source_color = vec3(0.56, 0.50, 0.64);
uniform float u_shadow_threshold = 0.08;
uniform float u_shadow_smoothness = 0.045;
uniform float u_pbr_blend = 0.0;
uniform float u_roughness = 0.45;
uniform float u_metallic = 0.0;

uniform vec3 u_specular_color : source_color = vec3(1.0, 0.98, 0.95);
uniform float u_specular_size = 0.16;
uniform float u_specular_smoothness = 0.05;
uniform float u_specular_intensity = 0.45;

uniform bool u_rim_enabled = true;
uniform vec3 u_rim_color : source_color = vec3(1.0, 0.96, 0.88);
uniform float u_rim_width = 0.35;
uniform float u_rim_intensity = 0.55;
uniform float u_rim_depth_threshold = 0.0025;

uniform bool u_sdf_face_enabled = false;
uniform sampler2D u_sdf_face_map : filter_linear, repeat_disable;
uniform bool u_has_sdf_face_map = false;
uniform vec3 u_face_forward = vec3(0.0, 0.0, 1.0);
uniform vec3 u_face_right = vec3(1.0, 0.0, 0.0);
uniform float u_sdf_smoothness = 0.04;

varying vec2 v_uv;
varying vec3 v_world_forward;
varying vec3 v_world_right;

void vertex() {
	v_uv = UV;
	v_world_forward = normalize((MODEL_MATRIX * vec4(u_face_forward, 0.0)).xyz);
	v_world_right = normalize((MODEL_MATRIX * vec4(u_face_right, 0.0)).xyz);
}

void fragment() {
	vec4 base = u_albedo_color;
	if (u_has_albedo_tex) {
		base *= texture(u_albedo_tex, UV);
	}
	ALBEDO = base.rgb;
	ROUGHNESS = u_roughness;
	METALLIC = u_metallic * u_pbr_blend;
}

void light() {
	vec3 n = normalize(NORMAL);
	vec3 l = normalize(LIGHT);
	vec3 v = normalize(VIEW);
	float ndotl = dot(n, l);

	float lit_factor = 0.0;
	if (u_sdf_face_enabled && u_has_sdf_face_map) {
		// Genshin-style directional SDF face shadow lookup (no broken nose/cheek shadows).
		vec3 light_world = normalize((INV_VIEW_MATRIX * vec4(l, 0.0)).xyz);
		vec2 fwd_xz = normalize(v_world_forward.xz + vec2(0.0001, 0.0));
		vec2 right_xz = normalize(v_world_right.xz + vec2(0.0001, 0.0));
		vec2 l_xz = normalize(light_world.xz + vec2(0.0001, 0.0));

		float f_dot = dot(fwd_xz, l_xz);
		float r_dot = dot(right_xz, l_xz);
		vec2 sdf_uv = vec2((r_dot < 0.0) ? (1.0 - v_uv.x) : v_uv.x, v_uv.y);
		float sdf_val = texture(u_sdf_face_map, sdf_uv).r;
		// Map f_dot in [-1, 1] -> [0, 1] threshold: 1.0 when light is directly in front, 0.0 behind.
		float angle_thresh = clamp(0.5 - f_dot * 0.5, 0.0, 1.0);
		lit_factor = smoothstep(angle_thresh - u_sdf_smoothness, angle_thresh + u_sdf_smoothness, sdf_val);
	} else {
		float cel = smoothstep(u_shadow_threshold - u_shadow_smoothness, u_shadow_threshold + u_shadow_smoothness, ndotl);
		float pbr_lambert = clamp(ndotl, 0.0, 1.0);
		lit_factor = mix(cel, pbr_lambert, u_pbr_blend);
	}

	float atten_band = mix(smoothstep(0.15, 0.45, ATTENUATION), ATTENUATION, u_pbr_blend);
	lit_factor *= atten_band;

	vec3 lit_col = mix(u_shadow_tint, vec3(1.0), lit_factor);
	DIFFUSE_LIGHT += ALBEDO * lit_col * LIGHT_COLOR / PI;

	// Stylized crisp specular band (or smooth GGX-like highlight when pbr_blend > 0).
	vec3 h = normalize(l + v);
	float ndoth = max(dot(n, h), 0.0);
	float spec_thresh = 1.0 - clamp(u_specular_size, 0.01, 0.95);
	float cel_spec = smoothstep(spec_thresh - u_specular_smoothness, spec_thresh + u_specular_smoothness, ndoth);
	float pbr_spec = pow(ndoth, mix(96.0, 8.0, u_roughness));
	float spec_val = mix(cel_spec, pbr_spec, u_pbr_blend) * u_specular_intensity * lit_factor;
	SPECULAR_LIGHT += u_specular_color * LIGHT_COLOR * spec_val;

	// Depth-based screen-space anime rim light (crisp constant-pixel silhouette edge).
	if (u_rim_enabled && u_rim_intensity > 0.001) {
		float fresnel = pow(1.0 - clamp(dot(n, v), 0.0, 1.0), mix(5.0, 1.8, clamp(u_rim_width, 0.0, 1.0)));
		vec2 rim_offset = n.xy * (0.0035 * (0.4 + u_rim_width));
		vec2 sample_uv = clamp(SCREEN_UV + rim_offset, vec2(0.001), vec2(0.999));
		float d_center = texture(depth_texture, SCREEN_UV).r;
		float d_edge = texture(depth_texture, sample_uv).r;
		float depth_rim = smoothstep(u_rim_depth_threshold, u_rim_depth_threshold * 4.0, abs(d_center - d_edge));
		float rim_mask = max(depth_rim, fresnel * 0.65) * clamp(0.35 + 0.65 * lit_factor, 0.0, 1.0);
		SPECULAR_LIGHT += u_rim_color * LIGHT_COLOR * (rim_mask * u_rim_intensity * 0.55);
	}
}
)GLSL";

} // namespace hybrid_toon_detail

HybridToonMaterial::HybridToonMaterial() {
	_ensure_shader();
	_sync_all_parameters();
}

void HybridToonMaterial::cleanup_shared_shader() {
	shared_toon_shader.unref();
}

void HybridToonMaterial::_ensure_shader() {
	if (shared_toon_shader.is_null()) {
		shared_toon_shader.instantiate();
		shared_toon_shader->set_code(hybrid_toon_detail::HYBRID_TOON_SHADER_CODE);
	}
	if (get_shader() != shared_toon_shader) {
		set_shader(shared_toon_shader);
	}
}

void HybridToonMaterial::_sync_all_parameters() {
	set_shader_parameter("u_albedo_color", albedo_color);
	set_shader_parameter("u_has_albedo_tex", albedo_texture.is_valid());
	if (albedo_texture.is_valid()) {
		set_shader_parameter("u_albedo_tex", albedo_texture);
	}
	set_shader_parameter("u_shadow_tint", shadow_tint);
	set_shader_parameter("u_shadow_threshold", shadow_threshold);
	set_shader_parameter("u_shadow_smoothness", shadow_smoothness);
	set_shader_parameter("u_pbr_blend", pbr_blend);
	set_shader_parameter("u_roughness", roughness);
	set_shader_parameter("u_metallic", metallic);

	set_shader_parameter("u_specular_color", specular_color);
	set_shader_parameter("u_specular_size", specular_size);
	set_shader_parameter("u_specular_smoothness", specular_smoothness);
	set_shader_parameter("u_specular_intensity", specular_intensity);

	set_shader_parameter("u_rim_enabled", rim_enabled);
	set_shader_parameter("u_rim_color", rim_color);
	set_shader_parameter("u_rim_width", rim_width);
	set_shader_parameter("u_rim_intensity", rim_intensity);
	set_shader_parameter("u_rim_depth_threshold", rim_depth_threshold);

	set_shader_parameter("u_sdf_face_enabled", sdf_face_enabled);
	set_shader_parameter("u_has_sdf_face_map", sdf_face_map.is_valid());
	if (sdf_face_map.is_valid()) {
		set_shader_parameter("u_sdf_face_map", sdf_face_map);
	}
	set_shader_parameter("u_face_forward", face_forward);
	set_shader_parameter("u_face_right", face_right);
	set_shader_parameter("u_sdf_smoothness", sdf_smoothness);
}

Ref<ImageTexture> HybridToonMaterial::create_procedural_sdf_face_map(int p_size) {
	int sz = CLAMP(p_size, 32, 1024);
	Ref<Image> img = Image::create_empty(sz, sz, false, Image::FORMAT_L8);
	// Smooth anime face SDF shadow progression (bright cheek & nose bridge sweep without jagged artifacts).
	for (int y = 0; y < sz; y++) {
		float v = float(y) / float(sz - 1); // 0 = top forehead, 1 = chin.
		float chin_taper = Math::sin(CLAMP(v, 0.0f, 1.0f) * float(Math::PI));
		for (int x = 0; x < sz; x++) {
			float u = float(x) / float(sz - 1); // 0 = left edge, 1 = right edge.
			float nose_curve = 0.08f * Math::exp(-Math::pow((v - 0.56f) * 5.2f, 2.0f));
			float brow_curve = 0.05f * Math::exp(-Math::pow((v - 0.30f) * 7.0f, 2.0f));
			float val = CLAMP(u * (0.85f + 0.15f * chin_taper) + nose_curve - brow_curve, 0.0f, 1.0f);
			img->set_pixel(x, y, Color(val, val, val, 1.0f));
		}
	}
	return ImageTexture::create_from_image(img);
}

void HybridToonMaterial::set_albedo_color(const Color &p_color) { albedo_color = p_color; set_shader_parameter("u_albedo_color", albedo_color); }
void HybridToonMaterial::set_albedo_texture(const Ref<Texture2D> &p_tex) { albedo_texture = p_tex; set_shader_parameter("u_has_albedo_tex", p_tex.is_valid()); if (p_tex.is_valid()) { set_shader_parameter("u_albedo_tex", p_tex); } }
void HybridToonMaterial::set_shadow_tint(const Color &p_color) { shadow_tint = p_color; set_shader_parameter("u_shadow_tint", shadow_tint); }
void HybridToonMaterial::set_shadow_threshold(float p_val) { shadow_threshold = CLAMP(p_val, -1.0f, 1.0f); set_shader_parameter("u_shadow_threshold", shadow_threshold); }
void HybridToonMaterial::set_shadow_smoothness(float p_val) { shadow_smoothness = CLAMP(p_val, 0.001f, 0.5f); set_shader_parameter("u_shadow_smoothness", shadow_smoothness); }
void HybridToonMaterial::set_pbr_blend(float p_val) { pbr_blend = CLAMP(p_val, 0.0f, 1.0f); set_shader_parameter("u_pbr_blend", pbr_blend); }
void HybridToonMaterial::set_roughness(float p_val) { roughness = CLAMP(p_val, 0.04f, 1.0f); set_shader_parameter("u_roughness", roughness); }
void HybridToonMaterial::set_metallic(float p_val) { metallic = CLAMP(p_val, 0.0f, 1.0f); set_shader_parameter("u_metallic", metallic); }
void HybridToonMaterial::set_specular_color(const Color &p_color) { specular_color = p_color; set_shader_parameter("u_specular_color", specular_color); }
void HybridToonMaterial::set_specular_size(float p_val) { specular_size = CLAMP(p_val, 0.01f, 0.95f); set_shader_parameter("u_specular_size", specular_size); }
void HybridToonMaterial::set_specular_smoothness(float p_val) { specular_smoothness = CLAMP(p_val, 0.001f, 0.5f); set_shader_parameter("u_specular_smoothness", specular_smoothness); }
void HybridToonMaterial::set_specular_intensity(float p_val) { specular_intensity = CLAMP(p_val, 0.0f, 3.0f); set_shader_parameter("u_specular_intensity", specular_intensity); }
void HybridToonMaterial::set_rim_enabled(bool p_enabled) { rim_enabled = p_enabled; set_shader_parameter("u_rim_enabled", rim_enabled); }
void HybridToonMaterial::set_rim_color(const Color &p_color) { rim_color = p_color; set_shader_parameter("u_rim_color", rim_color); }
void HybridToonMaterial::set_rim_width(float p_val) { rim_width = CLAMP(p_val, 0.01f, 1.0f); set_shader_parameter("u_rim_width", rim_width); }
void HybridToonMaterial::set_rim_intensity(float p_val) { rim_intensity = CLAMP(p_val, 0.0f, 3.0f); set_shader_parameter("u_rim_intensity", rim_intensity); }
void HybridToonMaterial::set_rim_depth_threshold(float p_val) { rim_depth_threshold = CLAMP(p_val, 0.0001f, 0.1f); set_shader_parameter("u_rim_depth_threshold", rim_depth_threshold); }
void HybridToonMaterial::set_sdf_face_enabled(bool p_enabled) { sdf_face_enabled = p_enabled; set_shader_parameter("u_sdf_face_enabled", sdf_face_enabled); }
void HybridToonMaterial::set_sdf_face_map(const Ref<Texture2D> &p_tex) { sdf_face_map = p_tex; set_shader_parameter("u_has_sdf_face_map", p_tex.is_valid()); if (p_tex.is_valid()) { set_shader_parameter("u_sdf_face_map", p_tex); } }
void HybridToonMaterial::set_face_forward(const Vector3 &p_dir) { face_forward = p_dir.length_squared() > 1e-6f ? p_dir.normalized() : Vector3(0, 0, 1); set_shader_parameter("u_face_forward", face_forward); }
void HybridToonMaterial::set_face_right(const Vector3 &p_dir) { face_right = p_dir.length_squared() > 1e-6f ? p_dir.normalized() : Vector3(1, 0, 0); set_shader_parameter("u_face_right", face_right); }
void HybridToonMaterial::set_sdf_smoothness(float p_val) { sdf_smoothness = CLAMP(p_val, 0.001f, 0.35f); set_shader_parameter("u_sdf_smoothness", sdf_smoothness); }

void HybridToonMaterial::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_albedo_color", "color"), &HybridToonMaterial::set_albedo_color);
	ClassDB::bind_method(D_METHOD("get_albedo_color"), &HybridToonMaterial::get_albedo_color);
	ClassDB::bind_method(D_METHOD("set_albedo_texture", "texture"), &HybridToonMaterial::set_albedo_texture);
	ClassDB::bind_method(D_METHOD("get_albedo_texture"), &HybridToonMaterial::get_albedo_texture);
	ClassDB::bind_method(D_METHOD("set_shadow_tint", "color"), &HybridToonMaterial::set_shadow_tint);
	ClassDB::bind_method(D_METHOD("get_shadow_tint"), &HybridToonMaterial::get_shadow_tint);
	ClassDB::bind_method(D_METHOD("set_shadow_threshold", "threshold"), &HybridToonMaterial::set_shadow_threshold);
	ClassDB::bind_method(D_METHOD("get_shadow_threshold"), &HybridToonMaterial::get_shadow_threshold);
	ClassDB::bind_method(D_METHOD("set_shadow_smoothness", "smoothness"), &HybridToonMaterial::set_shadow_smoothness);
	ClassDB::bind_method(D_METHOD("get_shadow_smoothness"), &HybridToonMaterial::get_shadow_smoothness);
	ClassDB::bind_method(D_METHOD("set_pbr_blend", "blend"), &HybridToonMaterial::set_pbr_blend);
	ClassDB::bind_method(D_METHOD("get_pbr_blend"), &HybridToonMaterial::get_pbr_blend);
	ClassDB::bind_method(D_METHOD("set_roughness", "roughness"), &HybridToonMaterial::set_roughness);
	ClassDB::bind_method(D_METHOD("get_roughness"), &HybridToonMaterial::get_roughness);
	ClassDB::bind_method(D_METHOD("set_metallic", "metallic"), &HybridToonMaterial::set_metallic);
	ClassDB::bind_method(D_METHOD("get_metallic"), &HybridToonMaterial::get_metallic);
	ClassDB::bind_method(D_METHOD("set_specular_color", "color"), &HybridToonMaterial::set_specular_color);
	ClassDB::bind_method(D_METHOD("get_specular_color"), &HybridToonMaterial::get_specular_color);
	ClassDB::bind_method(D_METHOD("set_specular_size", "size"), &HybridToonMaterial::set_specular_size);
	ClassDB::bind_method(D_METHOD("get_specular_size"), &HybridToonMaterial::get_specular_size);
	ClassDB::bind_method(D_METHOD("set_specular_smoothness", "smoothness"), &HybridToonMaterial::set_specular_smoothness);
	ClassDB::bind_method(D_METHOD("get_specular_smoothness"), &HybridToonMaterial::get_specular_smoothness);
	ClassDB::bind_method(D_METHOD("set_specular_intensity", "intensity"), &HybridToonMaterial::set_specular_intensity);
	ClassDB::bind_method(D_METHOD("get_specular_intensity"), &HybridToonMaterial::get_specular_intensity);
	ClassDB::bind_method(D_METHOD("set_rim_enabled", "enabled"), &HybridToonMaterial::set_rim_enabled);
	ClassDB::bind_method(D_METHOD("is_rim_enabled"), &HybridToonMaterial::is_rim_enabled);
	ClassDB::bind_method(D_METHOD("set_rim_color", "color"), &HybridToonMaterial::set_rim_color);
	ClassDB::bind_method(D_METHOD("get_rim_color"), &HybridToonMaterial::get_rim_color);
	ClassDB::bind_method(D_METHOD("set_rim_width", "width"), &HybridToonMaterial::set_rim_width);
	ClassDB::bind_method(D_METHOD("get_rim_width"), &HybridToonMaterial::get_rim_width);
	ClassDB::bind_method(D_METHOD("set_rim_intensity", "intensity"), &HybridToonMaterial::set_rim_intensity);
	ClassDB::bind_method(D_METHOD("get_rim_intensity"), &HybridToonMaterial::get_rim_intensity);
	ClassDB::bind_method(D_METHOD("set_rim_depth_threshold", "threshold"), &HybridToonMaterial::set_rim_depth_threshold);
	ClassDB::bind_method(D_METHOD("get_rim_depth_threshold"), &HybridToonMaterial::get_rim_depth_threshold);
	ClassDB::bind_method(D_METHOD("set_sdf_face_enabled", "enabled"), &HybridToonMaterial::set_sdf_face_enabled);
	ClassDB::bind_method(D_METHOD("is_sdf_face_enabled"), &HybridToonMaterial::is_sdf_face_enabled);
	ClassDB::bind_method(D_METHOD("set_sdf_face_map", "texture"), &HybridToonMaterial::set_sdf_face_map);
	ClassDB::bind_method(D_METHOD("get_sdf_face_map"), &HybridToonMaterial::get_sdf_face_map);
	ClassDB::bind_method(D_METHOD("set_face_forward", "direction"), &HybridToonMaterial::set_face_forward);
	ClassDB::bind_method(D_METHOD("get_face_forward"), &HybridToonMaterial::get_face_forward);
	ClassDB::bind_method(D_METHOD("set_face_right", "direction"), &HybridToonMaterial::set_face_right);
	ClassDB::bind_method(D_METHOD("get_face_right"), &HybridToonMaterial::get_face_right);
	ClassDB::bind_method(D_METHOD("set_sdf_smoothness", "smoothness"), &HybridToonMaterial::set_sdf_smoothness);
	ClassDB::bind_method(D_METHOD("get_sdf_smoothness"), &HybridToonMaterial::get_sdf_smoothness);

	ClassDB::bind_static_method("HybridToonMaterial", D_METHOD("create_procedural_sdf_face_map", "size"), &HybridToonMaterial::create_procedural_sdf_face_map, DEFVAL(256));

	ADD_GROUP("Anime Cel Base", "");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "albedo_color"), "set_albedo_color", "get_albedo_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "albedo_texture", PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"), "set_albedo_texture", "get_albedo_texture");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "shadow_tint", PROPERTY_HINT_COLOR_NO_ALPHA), "set_shadow_tint", "get_shadow_tint");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shadow_threshold", PROPERTY_HINT_RANGE, "-1.0,1.0,0.01"), "set_shadow_threshold", "get_shadow_threshold");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shadow_smoothness", PROPERTY_HINT_RANGE, "0.001,0.5,0.002"), "set_shadow_smoothness", "get_shadow_smoothness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "pbr_blend", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_pbr_blend", "get_pbr_blend");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "roughness", PROPERTY_HINT_RANGE, "0.04,1.0,0.01"), "set_roughness", "get_roughness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "metallic", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_metallic", "get_metallic");

	ADD_GROUP("Stylized Specular & Depth Rim", "");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "specular_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_specular_color", "get_specular_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "specular_size", PROPERTY_HINT_RANGE, "0.01,0.95,0.01"), "set_specular_size", "get_specular_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "specular_smoothness", PROPERTY_HINT_RANGE, "0.001,0.5,0.002"), "set_specular_smoothness", "get_specular_smoothness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "specular_intensity", PROPERTY_HINT_RANGE, "0.0,3.0,0.02"), "set_specular_intensity", "get_specular_intensity");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "rim_enabled"), "set_rim_enabled", "is_rim_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "rim_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_rim_color", "get_rim_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rim_width", PROPERTY_HINT_RANGE, "0.01,1.0,0.01"), "set_rim_width", "get_rim_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rim_intensity", PROPERTY_HINT_RANGE, "0.0,3.0,0.02"), "set_rim_intensity", "get_rim_intensity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rim_depth_threshold", PROPERTY_HINT_RANGE, "0.0001,0.1,0.0005"), "set_rim_depth_threshold", "get_rim_depth_threshold");

	ADD_GROUP("SDF Face Shadows", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "sdf_face_enabled"), "set_sdf_face_enabled", "is_sdf_face_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sdf_face_map", PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"), "set_sdf_face_map", "get_sdf_face_map");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "face_forward"), "set_face_forward", "get_face_forward");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "face_right"), "set_face_right", "get_face_right");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sdf_smoothness", PROPERTY_HINT_RANGE, "0.001,0.35,0.002"), "set_sdf_smoothness", "get_sdf_smoothness");
}

#endif // _3D_DISABLED
