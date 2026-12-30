/**************************************************************************/
/*  hybrid_waterfall_3d.cpp                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_waterfall_3d.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"

Ref<Shader> HybridWaterfall3D::waterfall_shader;

namespace hybrid_waterfall_detail {

// Vertical waterfall curtain with smooth C-infinity streaming streaks & localized plunge impact foam ONLY at drop/impact.
static const char *WATERFALL_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode blend_mix, depth_draw_always, cull_disabled, diffuse_burley, specular_schlick_ggx;

uniform vec4 u_water_color : source_color = vec4(0.08, 0.36, 0.44, 0.88);
uniform vec3 u_plunge_foam_color : source_color = vec3(0.84, 0.93, 0.98);
uniform float u_fall_speed = 4.2;
uniform float u_plunge_foam_height = 0.24;

void fragment() {
	float v_scroll = UV.y * 3.5 - TIME * u_fall_speed * 0.55;
	float s1 = sin(UV.x * 26.0 + sin(v_scroll * 4.5) * 0.9);
	float s2 = sin(UV.x * 48.0 - cos(v_scroll * 7.2) * 0.7);
	float streak = clamp((s1 * 0.5 + s2 * 0.5) * 0.5 + 0.5, 0.0, 1.0);

	// Plunge impact foam localized strictly to bottom waterfall drop & crest lip.
	float bottom_plunge = smoothstep(1.0 - u_plunge_foam_height, 1.0, UV.y);
	float top_lip = 1.0 - smoothstep(0.0, 0.09, UV.y);
	float foam = clamp(bottom_plunge * (0.65 + 0.35 * streak) + top_lip * 0.45 * streak + pow(streak, 4.0) * 0.25, 0.0, 1.0);

	float side_fade = smoothstep(0.0, 0.08, UV.x) * (1.0 - smoothstep(0.92, 1.0, UV.x));
	vec3 col = mix(u_water_color.rgb, u_plunge_foam_color, foam);

	ALBEDO = col;
	ROUGHNESS = mix(0.08, 0.45, foam);
	METALLIC = 0.04;
	ALPHA = clamp(mix(u_water_color.a, 0.96, foam) * side_fade, 0.0, 1.0);
}
)GLSL";

} // namespace hybrid_waterfall_detail

void HybridWaterfall3D::cleanup_shared_shader() {
	waterfall_shader.unref();
}

void HybridWaterfall3D::_sync_material() {
	if (waterfall_shader.is_null()) {
		waterfall_shader.instantiate();
		waterfall_shader->set_code(hybrid_waterfall_detail::WATERFALL_SHADER_CODE);
	}
	if (waterfall_material.is_null()) {
		waterfall_material.instantiate();
		waterfall_material->set_shader(waterfall_shader);
	}
	waterfall_material->set_shader_parameter("u_water_color", water_color);
	waterfall_material->set_shader_parameter("u_plunge_foam_color", plunge_foam_color);
	waterfall_material->set_shader_parameter("u_fall_speed", fall_speed);
	waterfall_material->set_shader_parameter("u_plunge_foam_height", plunge_foam_height);
}

void HybridWaterfall3D::_rebuild_mesh() {
	_sync_material();
	const int segs_x = 12;
	const int segs_y = 20;

	PackedVector3Array verts;
	PackedVector3Array norms;
	PackedVector2Array uvs;
	PackedInt32Array indices;

	verts.resize((segs_x + 1) * (segs_y + 1));
	norms.resize((segs_x + 1) * (segs_y + 1));
	uvs.resize((segs_x + 1) * (segs_y + 1));

	for (int iy = 0; iy <= segs_y; iy++) {
		float v = float(iy) / float(segs_y); // 0 = crest top, 1 = plunge base.
		float y = (1.0f - v) * height;
		// Parabolic waterfall arc bulging smoothly outward along +Z.
		float z = Math::sin(v * float(Math::PI) * 0.65f) * curve_bulge;
		for (int ix = 0; ix <= segs_x; ix++) {
			float u = float(ix) / float(segs_x);
			float x = (u - 0.5f) * width;
			int idx = iy * (segs_x + 1) + ix;
			verts.set(idx, Vector3(x, y, z));
			norms.set(idx, Vector3(0.0f, 0.25f, 0.968f).normalized());
			uvs.set(idx, Vector2(u, v));
		}
	}

	indices.resize(segs_x * segs_y * 6);
	int w = 0;
	for (int iy = 0; iy < segs_y; iy++) {
		for (int ix = 0; ix < segs_x; ix++) {
			int i00 = iy * (segs_x + 1) + ix;
			int i10 = i00 + 1;
			int i01 = (iy + 1) * (segs_x + 1) + ix;
			int i11 = i01 + 1;
			indices.set(w++, i00);
			indices.set(w++, i10);
			indices.set(w++, i01);
			indices.set(w++, i10);
			indices.set(w++, i11);
			indices.set(w++, i01);
		}
	}

	if (curtain_mesh.is_null()) {
		curtain_mesh.instantiate();
	}
	curtain_mesh->clear_surfaces();
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = verts;
	arrays[Mesh::ARRAY_NORMAL] = norms;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_INDEX] = indices;
	curtain_mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);

	if (is_inside_tree()) {
		if (!curtain_mesh_instance) {
			curtain_mesh_instance = memnew(MeshInstance3D);
			curtain_mesh_instance->set_name("_WaterfallCurtain");
			add_child(curtain_mesh_instance);
		}
		curtain_mesh_instance->set_mesh(curtain_mesh);
		curtain_mesh_instance->set_material_override(waterfall_material);
	}
}

void HybridWaterfall3D::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		_rebuild_mesh();
	}
}

void HybridWaterfall3D::set_width(float p_w) { width = MAX(0.5f, p_w); if (is_inside_tree()) { _rebuild_mesh(); } }
void HybridWaterfall3D::set_height(float p_h) { height = MAX(0.5f, p_h); if (is_inside_tree()) { _rebuild_mesh(); } }
void HybridWaterfall3D::set_curve_bulge(float p_bulge) { curve_bulge = CLAMP(p_bulge, 0.0f, 16.0f); if (is_inside_tree()) { _rebuild_mesh(); } }
void HybridWaterfall3D::set_fall_speed(float p_speed) { fall_speed = CLAMP(p_speed, 0.1f, 30.0f); _sync_material(); }
void HybridWaterfall3D::set_water_color(const Color &p_col) { water_color = p_col; _sync_material(); }
void HybridWaterfall3D::set_plunge_foam_color(const Color &p_col) { plunge_foam_color = p_col; _sync_material(); }
void HybridWaterfall3D::set_plunge_foam_height(float p_h) { plunge_foam_height = CLAMP(p_h, 0.0f, 0.6f); _sync_material(); }

void HybridWaterfall3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_width", "width"), &HybridWaterfall3D::set_width);
	ClassDB::bind_method(D_METHOD("get_width"), &HybridWaterfall3D::get_width);
	ClassDB::bind_method(D_METHOD("set_height", "height"), &HybridWaterfall3D::set_height);
	ClassDB::bind_method(D_METHOD("get_height"), &HybridWaterfall3D::get_height);
	ClassDB::bind_method(D_METHOD("set_curve_bulge", "bulge"), &HybridWaterfall3D::set_curve_bulge);
	ClassDB::bind_method(D_METHOD("get_curve_bulge"), &HybridWaterfall3D::get_curve_bulge);
	ClassDB::bind_method(D_METHOD("set_fall_speed", "speed"), &HybridWaterfall3D::set_fall_speed);
	ClassDB::bind_method(D_METHOD("get_fall_speed"), &HybridWaterfall3D::get_fall_speed);
	ClassDB::bind_method(D_METHOD("set_water_color", "color"), &HybridWaterfall3D::set_water_color);
	ClassDB::bind_method(D_METHOD("get_water_color"), &HybridWaterfall3D::get_water_color);
	ClassDB::bind_method(D_METHOD("set_plunge_foam_color", "color"), &HybridWaterfall3D::set_plunge_foam_color);
	ClassDB::bind_method(D_METHOD("get_plunge_foam_color"), &HybridWaterfall3D::get_plunge_foam_color);
	ClassDB::bind_method(D_METHOD("set_plunge_foam_height", "height"), &HybridWaterfall3D::set_plunge_foam_height);
	ClassDB::bind_method(D_METHOD("get_plunge_foam_height"), &HybridWaterfall3D::get_plunge_foam_height);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "width", PROPERTY_HINT_RANGE, "0.5,64.0,0.5,suffix:m"), "set_width", "get_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "height", PROPERTY_HINT_RANGE, "0.5,128.0,0.5,suffix:m"), "set_height", "get_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "curve_bulge", PROPERTY_HINT_RANGE, "0.0,16.0,0.1,suffix:m"), "set_curve_bulge", "get_curve_bulge");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fall_speed", PROPERTY_HINT_RANGE, "0.1,30.0,0.1"), "set_fall_speed", "get_fall_speed");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "water_color"), "set_water_color", "get_water_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "plunge_foam_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_plunge_foam_color", "get_plunge_foam_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "plunge_foam_height", PROPERTY_HINT_RANGE, "0.0,0.6,0.01"), "set_plunge_foam_height", "get_plunge_foam_height");
}

#endif // _3D_DISABLED
