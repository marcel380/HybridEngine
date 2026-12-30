/**************************************************************************/
/*  hybrid_outline.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_outline.h"

#ifndef _3D_DISABLED

#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/3d/primitive_meshes.h"

Ref<Shader> HybridOutline::inverted_hull_shader;
Ref<Shader> HybridOutline::post_outline_shader;

namespace hybrid_outline_detail {

// Mode A: Inverted Hull with camera-distance compensation + vertex_color.r mask (thin on face, bold on silhouette).
static const char *HYBRID_OUTLINE_HULL_SHADER = R"GLSL(
shader_type spatial;
render_mode cull_front, unshaded, depth_draw_opaque;

uniform vec4 u_outline_color : source_color = vec4(0.08, 0.06, 0.10, 1.0);
uniform float u_width = 0.018;
uniform float u_distance_scale = 0.06;
uniform float u_max_width = 0.08;
uniform bool u_use_vertex_color_width = true;

void vertex() {
	vec3 world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	float cam_dist = length(CAMERA_POSITION_WORLD - world_pos);
	float dist_comp = clamp(u_width * (1.0 + cam_dist * u_distance_scale), u_width * 0.55, u_max_width);
	float vc_mask = u_use_vertex_color_width ? COLOR.r : 1.0;
	VERTEX += normalize(NORMAL) * (dist_comp * vc_mask);
}

void fragment() {
	ALBEDO = u_outline_color.rgb;
}
)GLSL";

// Mode B: Persona 5-style post-process depth + normal discontinuity outline (preserves sky cleanly).
static const char *HYBRID_OUTLINE_POST_SHADER = R"GLSL(
shader_type spatial;
render_mode unshaded, depth_test_disabled, depth_draw_never, cull_disabled, blend_mix;

uniform sampler2D depth_texture : hint_depth_texture, repeat_disable, filter_nearest;
uniform sampler2D normal_roughness_texture : hint_normal_roughness_texture, repeat_disable, filter_nearest;

uniform vec4 u_outline_color : source_color = vec4(0.05, 0.04, 0.07, 1.0);
uniform float u_depth_threshold = 0.0022;
uniform float u_normal_threshold = 0.35;
uniform float u_thickness = 1.25;
uniform float u_sky_depth_cutoff = 0.00015;

void vertex() {
	POSITION = vec4(VERTEX.xy * 2.0, 0.0, 1.0);
}

void fragment() {
	vec2 texel = (1.0 / VIEWPORT_SIZE) * u_thickness;
	float dc = texture(depth_texture, SCREEN_UV).r;

	// Skip sky pixels completely (reverse-Z depth near 0.0 = sky/far plane).
	if (dc <= u_sky_depth_cutoff) {
		discard;
	}

	float dl = texture(depth_texture, clamp(SCREEN_UV + vec2(-texel.x, 0.0), vec2(0.001), vec2(0.999))).r;
	float dr = texture(depth_texture, clamp(SCREEN_UV + vec2(texel.x, 0.0), vec2(0.001), vec2(0.999))).r;
	float du = texture(depth_texture, clamp(SCREEN_UV + vec2(0.0, -texel.y), vec2(0.001), vec2(0.999))).r;
	float dd = texture(depth_texture, clamp(SCREEN_UV + vec2(0.0, texel.y), vec2(0.001), vec2(0.999))).r;

	float depth_diff = max(max(abs(dc - dl), abs(dc - dr)), max(abs(dc - du), abs(dc - dd)));
	float depth_edge = smoothstep(u_depth_threshold, u_depth_threshold * 2.2, depth_diff);

	vec3 nc = texture(normal_roughness_texture, SCREEN_UV).xyz * 2.0 - 1.0;
	vec3 nl = texture(normal_roughness_texture, clamp(SCREEN_UV + vec2(-texel.x, 0.0), vec2(0.001), vec2(0.999))).xyz * 2.0 - 1.0;
	vec3 nr = texture(normal_roughness_texture, clamp(SCREEN_UV + vec2(texel.x, 0.0), vec2(0.001), vec2(0.999))).xyz * 2.0 - 1.0;
	vec3 nu = texture(normal_roughness_texture, clamp(SCREEN_UV + vec2(0.0, -texel.y), vec2(0.001), vec2(0.999))).xyz * 2.0 - 1.0;
	vec3 nd = texture(normal_roughness_texture, clamp(SCREEN_UV + vec2(0.0, texel.y), vec2(0.001), vec2(0.999))).xyz * 2.0 - 1.0;

	float n_diff = max(max(length(nc - nl), length(nc - nr)), max(length(nc - nu), length(nc - nd)));
	float normal_edge = smoothstep(u_normal_threshold, u_normal_threshold * 1.8, n_diff);

	float edge = max(depth_edge, normal_edge) * u_outline_color.a;
	if (edge <= 0.02) {
		discard;
	}
	ALBEDO = u_outline_color.rgb;
	ALPHA = clamp(edge, 0.0, 1.0);
}
)GLSL";

} // namespace hybrid_outline_detail

void HybridOutline::cleanup_shared_shaders() {
	inverted_hull_shader.unref();
	post_outline_shader.unref();
}

Ref<ShaderMaterial> HybridOutline::create_inverted_hull_material(const Color &p_color, float p_width, float p_distance_scale, float p_max_width, bool p_use_vertex_color_width) {
	if (inverted_hull_shader.is_null()) {
		inverted_hull_shader.instantiate();
		inverted_hull_shader->set_code(hybrid_outline_detail::HYBRID_OUTLINE_HULL_SHADER);
	}
	Ref<ShaderMaterial> mat;
	mat.instantiate();
	mat->set_shader(inverted_hull_shader);
	mat->set_shader_parameter("u_outline_color", p_color);
	mat->set_shader_parameter("u_width", MAX(0.001f, p_width));
	mat->set_shader_parameter("u_distance_scale", MAX(0.0f, p_distance_scale));
	mat->set_shader_parameter("u_max_width", MAX(p_width, p_max_width));
	mat->set_shader_parameter("u_use_vertex_color_width", p_use_vertex_color_width);
	return mat;
}

Ref<ShaderMaterial> HybridOutline::apply_inverted_hull_to_mesh(MeshInstance3D *p_mesh_instance, const Color &p_color, float p_width, float p_distance_scale, bool p_use_vertex_color_width) {
	ERR_FAIL_NULL_V(p_mesh_instance, Ref<ShaderMaterial>());
	Ref<ShaderMaterial> hull = create_inverted_hull_material(p_color, p_width, p_distance_scale, MAX(p_width * 4.0f, 0.08f), p_use_vertex_color_width);

	Ref<Material> base = p_mesh_instance->get_material_override();
	if (base.is_null() && p_mesh_instance->get_mesh().is_valid() && p_mesh_instance->get_mesh()->get_surface_count() > 0) {
		base = p_mesh_instance->get_active_material(0);
	}
	if (base.is_valid()) {
		base->set_next_pass(hull);
	} else {
		p_mesh_instance->set_material_overlay(hull);
	}
	return hull;
}

Ref<ShaderMaterial> HybridOutline::create_post_process_material(const Color &p_color, float p_depth_threshold, float p_normal_threshold, float p_thickness, float p_sky_depth_cutoff) {
	if (post_outline_shader.is_null()) {
		post_outline_shader.instantiate();
		post_outline_shader->set_code(hybrid_outline_detail::HYBRID_OUTLINE_POST_SHADER);
	}
	Ref<ShaderMaterial> mat;
	mat.instantiate();
	mat->set_shader(post_outline_shader);
	mat->set_shader_parameter("u_outline_color", p_color);
	mat->set_shader_parameter("u_depth_threshold", MAX(0.0001f, p_depth_threshold));
	mat->set_shader_parameter("u_normal_threshold", CLAMP(p_normal_threshold, 0.05f, 1.5f));
	mat->set_shader_parameter("u_thickness", CLAMP(p_thickness, 0.5f, 4.0f));
	mat->set_shader_parameter("u_sky_depth_cutoff", CLAMP(p_sky_depth_cutoff, 0.00001f, 0.01f));
	return mat;
}

MeshInstance3D *HybridOutline::create_post_process_overlay(Node3D *p_parent, const Color &p_color, float p_depth_threshold, float p_normal_threshold, float p_thickness) {
	ERR_FAIL_NULL_V(p_parent, nullptr);
	Ref<QuadMesh> quad;
	quad.instantiate();
	quad->set_size(Vector2(1.0f, 1.0f));
	quad->set_flip_faces(true);

	Ref<ShaderMaterial> mat = create_post_process_material(p_color, p_depth_threshold, p_normal_threshold, p_thickness);

	MeshInstance3D *mi = memnew(MeshInstance3D);
	mi->set_name("_HybridPostOutlineOverlay");
	mi->set_mesh(quad);
	mi->set_material_override(mat);
	mi->set_extra_cull_margin(16384.0f);
	mi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	p_parent->add_child(mi);
	return mi;
}

void HybridOutline::_bind_methods() {
	ClassDB::bind_static_method("HybridOutline", D_METHOD("create_inverted_hull_material", "color", "width", "distance_scale", "max_width", "use_vertex_color_width"), &HybridOutline::create_inverted_hull_material, DEFVAL(Color(0.08f, 0.06f, 0.10f, 1.0f)), DEFVAL(0.018f), DEFVAL(0.06f), DEFVAL(0.08f), DEFVAL(true));
	ClassDB::bind_static_method("HybridOutline", D_METHOD("apply_inverted_hull_to_mesh", "mesh_instance", "color", "width", "distance_scale", "use_vertex_color_width"), &HybridOutline::apply_inverted_hull_to_mesh, DEFVAL(Color(0.08f, 0.06f, 0.10f, 1.0f)), DEFVAL(0.018f), DEFVAL(0.06f), DEFVAL(true));
	ClassDB::bind_static_method("HybridOutline", D_METHOD("create_post_process_material", "color", "depth_threshold", "normal_threshold", "thickness", "sky_depth_cutoff"), &HybridOutline::create_post_process_material, DEFVAL(Color(0.05f, 0.04f, 0.07f, 1.0f)), DEFVAL(0.0022f), DEFVAL(0.35f), DEFVAL(1.25f), DEFVAL(0.00015f));
	ClassDB::bind_static_method("HybridOutline", D_METHOD("create_post_process_overlay", "parent", "color", "depth_threshold", "normal_threshold", "thickness"), &HybridOutline::create_post_process_overlay, DEFVAL(Color(0.05f, 0.04f, 0.07f, 1.0f)), DEFVAL(0.0022f), DEFVAL(0.35f), DEFVAL(1.25f));

	BIND_ENUM_CONSTANT(MODE_INVERTED_HULL);
	BIND_ENUM_CONSTANT(MODE_POST_PROCESS);
}

#endif // _3D_DISABLED
