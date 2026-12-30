/**************************************************************************/
/*  hybrid_spline_3d.cpp                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_spline_3d.h"

#ifndef _3D_DISABLED

#include "hybrid_terrain_3d.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/resources/3d/concave_polygon_shape_3d.h"

namespace hybrid_spline_detail {

static const char *HYBRID_RIVER_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode blend_mix, depth_draw_always, cull_disabled, diffuse_burley, specular_schlick_ggx;

uniform vec3 u_shallow_color : source_color = vec3(0.05, 0.28, 0.34);
uniform vec3 u_deep_color : source_color = vec3(0.01, 0.08, 0.14);
uniform float u_flow_speed = 2.2;

varying vec2 v_uv;
varying vec2 v_flow_dir;

void vertex() {
	v_uv = UV;
	v_flow_dir = UV2;
}

void fragment() {
	float edge_t = abs(v_uv.x * 2.0 - 1.0);
	float depth_mask = clamp(1.0 - edge_t * edge_t, 0.0, 1.0);
	vec2 flow_uv = vec2(v_uv.x * 4.0, v_uv.y * 0.65 - TIME * u_flow_speed * 0.35);

	float w1 = sin(flow_uv.y * 9.0 + sin(flow_uv.x * 5.0) * 1.2);
	float w2 = cos(flow_uv.y * 14.5 - flow_uv.x * 7.2 + TIME * 1.6);
	float ripple = (w1 * 0.5 + w2 * 0.5) * 0.08;

	vec3 col = mix(u_shallow_color, u_deep_color, depth_mask);
	float bank_foam = smoothstep(0.78, 0.96, edge_t) * 0.25;
	col = mix(col, vec3(0.75, 0.88, 0.94), bank_foam);

	ALBEDO = col;
	ROUGHNESS = 0.08;
	METALLIC = 0.04;
	SPECULAR = 0.72;
	ALPHA = mix(0.68, 0.94, depth_mask);
	NORMAL = normalize(NORMAL + vec3(ripple, 0.0, ripple * 0.7));
}
)GLSL";

static Ref<ArrayMesh> build_ribbon_mesh(const Ref<Curve3D> &p_curve, float p_width, float p_spacing, float p_uv_tiling, float p_y_offset, bool p_encode_flow) {
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	if (p_curve.is_null()) {
		return mesh;
	}
	real_t length = p_curve->get_baked_length();
	if (length < real_t(0.5)) {
		return mesh;
	}
	int steps = MAX(2, int(Math::ceil(double(length) / double(MAX(0.25f, p_spacing)))));
	float half_w = p_width * 0.5f;

	PackedVector3Array verts;
	PackedVector3Array norms;
	PackedVector2Array uvs;
	PackedVector2Array uv2s;
	PackedInt32Array indices;

	verts.resize((steps + 1) * 2);
	norms.resize((steps + 1) * 2);
	uvs.resize((steps + 1) * 2);
	if (p_encode_flow) {
		uv2s.resize((steps + 1) * 2);
	}

	for (int i = 0; i <= steps; i++) {
		real_t dist = length * real_t(i) / real_t(steps);
		Vector3 pos = p_curve->sample_baked(dist);
		real_t d_next = MIN(length, dist + real_t(0.2));
		real_t d_prev = MAX(real_t(0.0), dist - real_t(0.2));
		Vector3 tan = (p_curve->sample_baked(d_next) - p_curve->sample_baked(d_prev));
		if (tan.length_squared() < real_t(1e-6)) {
			tan = Vector3(0, 0, -1);
		} else {
			tan.normalize();
		}
		Vector3 right = tan.cross(Vector3(0, 1, 0));
		if (right.length_squared() < real_t(1e-6)) {
			right = Vector3(1, 0, 0);
		} else {
			right.normalize();
		}
		Vector3 up = right.cross(tan).normalized();

		Vector3 left_v = pos - right * real_t(half_w) + up * real_t(p_y_offset);
		Vector3 right_v = pos + right * real_t(half_w) + up * real_t(p_y_offset);

		verts.set(i * 2 + 0, left_v);
		verts.set(i * 2 + 1, right_v);
		norms.set(i * 2 + 0, up);
		norms.set(i * 2 + 1, up);

		float v_coord = float(dist) * p_uv_tiling;
		uvs.set(i * 2 + 0, Vector2(0.0f, v_coord));
		uvs.set(i * 2 + 1, Vector2(1.0f, v_coord));

		if (p_encode_flow) {
			Vector2 f2(float(tan.x), float(tan.z));
			uv2s.set(i * 2 + 0, f2);
			uv2s.set(i * 2 + 1, f2);
		}
	}

	indices.resize(steps * 6);
	for (int i = 0; i < steps; i++) {
		int b = i * 2;
		indices.set(i * 6 + 0, b + 0);
		indices.set(i * 6 + 1, b + 1);
		indices.set(i * 6 + 2, b + 2);
		indices.set(i * 6 + 3, b + 1);
		indices.set(i * 6 + 4, b + 3);
		indices.set(i * 6 + 5, b + 2);
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = verts;
	arrays[Mesh::ARRAY_NORMAL] = norms;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	if (p_encode_flow) {
		arrays[Mesh::ARRAY_TEX_UV2] = uv2s;
	}
	arrays[Mesh::ARRAY_INDEX] = indices;
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return mesh;
}

} // namespace hybrid_spline_detail

// ======================== HybridSplineRoad3D ========================

void HybridSplineRoad3D::_ensure_default_material() {
	if (road_material.is_null()) {
		Ref<StandardMaterial3D> std;
		std.instantiate();
		std->set_albedo(Color(0.24f, 0.24f, 0.25f));
		std->set_roughness(0.84f);
		road_material = std;
	}
}

void HybridSplineRoad3D::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		if (get_curve().is_valid() && get_curve()->get_point_count() >= 2) {
			rebuild_road();
		}
	}
}

bool HybridSplineRoad3D::conform_to_terrain(HybridTerrain3D *p_terrain) {
	ERR_FAIL_NULL_V(p_terrain, false);
	Ref<Curve3D> c = get_curve();
	if (c.is_null() || c->get_point_count() < 2) {
		return false;
	}
	real_t length = c->get_baked_length();
	int steps = MAX(2, int(Math::ceil(double(length) / double(MAX(0.5f, sample_spacing)))));
	float flatten_r = road_width * 0.5f + shoulder_width;
	float paint_r = road_width * 0.58f;

	for (int i = 0; i <= steps; i++) {
		real_t dist = length * real_t(i) / real_t(steps);
		Vector3 local_p = c->sample_baked(dist);
		Vector3 world_p = is_inside_tree() ? to_global(local_p) : local_p;
		p_terrain->sculpt_flatten(world_p, flatten_r, float(world_p.y), 0.92f);
		p_terrain->paint_layer(world_p, paint_r, terrain_paint_layer, 0.95f);
	}
	p_terrain->rebuild_dirty_chunks();
	return true;
}

bool HybridSplineRoad3D::rebuild_road() {
	Ref<Curve3D> c = get_curve();
	if (c.is_null() || c->get_point_count() < 2) {
		return false;
	}

	if (!terrain_path.is_empty() && is_inside_tree()) {
		if (HybridTerrain3D *t = Object::cast_to<HybridTerrain3D>(get_node_or_null(terrain_path))) {
			conform_to_terrain(t);
		}
	}

	_ensure_default_material();
	road_mesh = hybrid_spline_detail::build_ribbon_mesh(c, road_width, sample_spacing, uv_tiling, height_offset, false);

	if (is_inside_tree()) {
		if (!road_mesh_instance) {
			road_mesh_instance = memnew(MeshInstance3D);
			road_mesh_instance->set_name("_RoadMesh");
			add_child(road_mesh_instance);
		}
		road_mesh_instance->set_mesh(road_mesh);
		road_mesh_instance->set_material_override(road_material);

		if (generate_collision && road_mesh->get_surface_count() > 0) {
			if (!road_static_body) {
				road_static_body = memnew(StaticBody3D);
				road_static_body->set_name("_RoadCollider");
				add_child(road_static_body);
			}
			for (int i = road_static_body->get_child_count() - 1; i >= 0; i--) {
				road_static_body->get_child(i)->queue_free();
			}
			Ref<ConcavePolygonShape3D> shape = road_mesh->create_trimesh_shape();
			if (shape.is_valid()) {
				CollisionShape3D *cs = memnew(CollisionShape3D);
				cs->set_shape(shape);
				road_static_body->add_child(cs);
			}
		}
	}
	return road_mesh->get_surface_count() > 0;
}

void HybridSplineRoad3D::set_road_width(float p_width) { road_width = MAX(0.5f, p_width); }
void HybridSplineRoad3D::set_shoulder_width(float p_width) { shoulder_width = MAX(0.0f, p_width); }
void HybridSplineRoad3D::set_sample_spacing(float p_spacing) { sample_spacing = MAX(0.25f, p_spacing); }
void HybridSplineRoad3D::set_height_offset(float p_offset) { height_offset = p_offset; }
void HybridSplineRoad3D::set_uv_tiling(float p_tiling) { uv_tiling = MAX(0.01f, p_tiling); }
void HybridSplineRoad3D::set_terrain_paint_layer(int p_layer) { terrain_paint_layer = CLAMP(p_layer, 0, 15); }
void HybridSplineRoad3D::set_generate_collision(bool p_gen) { generate_collision = p_gen; }
void HybridSplineRoad3D::set_terrain_path(const NodePath &p_path) { terrain_path = p_path; }
void HybridSplineRoad3D::set_road_material(const Ref<Material> &p_mat) { road_material = p_mat; }

void HybridSplineRoad3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_road_width", "width"), &HybridSplineRoad3D::set_road_width);
	ClassDB::bind_method(D_METHOD("get_road_width"), &HybridSplineRoad3D::get_road_width);
	ClassDB::bind_method(D_METHOD("set_shoulder_width", "width"), &HybridSplineRoad3D::set_shoulder_width);
	ClassDB::bind_method(D_METHOD("get_shoulder_width"), &HybridSplineRoad3D::get_shoulder_width);
	ClassDB::bind_method(D_METHOD("set_sample_spacing", "spacing"), &HybridSplineRoad3D::set_sample_spacing);
	ClassDB::bind_method(D_METHOD("get_sample_spacing"), &HybridSplineRoad3D::get_sample_spacing);
	ClassDB::bind_method(D_METHOD("set_height_offset", "offset"), &HybridSplineRoad3D::set_height_offset);
	ClassDB::bind_method(D_METHOD("get_height_offset"), &HybridSplineRoad3D::get_height_offset);
	ClassDB::bind_method(D_METHOD("set_uv_tiling", "tiling"), &HybridSplineRoad3D::set_uv_tiling);
	ClassDB::bind_method(D_METHOD("get_uv_tiling"), &HybridSplineRoad3D::get_uv_tiling);
	ClassDB::bind_method(D_METHOD("set_terrain_paint_layer", "layer"), &HybridSplineRoad3D::set_terrain_paint_layer);
	ClassDB::bind_method(D_METHOD("get_terrain_paint_layer"), &HybridSplineRoad3D::get_terrain_paint_layer);
	ClassDB::bind_method(D_METHOD("set_generate_collision", "enable"), &HybridSplineRoad3D::set_generate_collision);
	ClassDB::bind_method(D_METHOD("is_generating_collision"), &HybridSplineRoad3D::is_generating_collision);
	ClassDB::bind_method(D_METHOD("set_terrain_path", "path"), &HybridSplineRoad3D::set_terrain_path);
	ClassDB::bind_method(D_METHOD("get_terrain_path"), &HybridSplineRoad3D::get_terrain_path);
	ClassDB::bind_method(D_METHOD("set_road_material", "material"), &HybridSplineRoad3D::set_road_material);
	ClassDB::bind_method(D_METHOD("get_road_material"), &HybridSplineRoad3D::get_road_material);

	ClassDB::bind_method(D_METHOD("conform_to_terrain", "terrain"), &HybridSplineRoad3D::conform_to_terrain);
	ClassDB::bind_method(D_METHOD("rebuild_road"), &HybridSplineRoad3D::rebuild_road);
	ClassDB::bind_method(D_METHOD("get_generated_mesh"), &HybridSplineRoad3D::get_generated_mesh);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "road_width", PROPERTY_HINT_RANGE, "0.5,64.0,0.5,suffix:m"), "set_road_width", "get_road_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shoulder_width", PROPERTY_HINT_RANGE, "0.0,32.0,0.5,suffix:m"), "set_shoulder_width", "get_shoulder_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sample_spacing", PROPERTY_HINT_RANGE, "0.25,16.0,0.25,suffix:m"), "set_sample_spacing", "get_sample_spacing");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "height_offset", PROPERTY_HINT_RANGE, "-1.0,2.0,0.01,suffix:m"), "set_height_offset", "get_height_offset");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "uv_tiling", PROPERTY_HINT_RANGE, "0.01,4.0,0.01"), "set_uv_tiling", "get_uv_tiling");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "terrain_paint_layer", PROPERTY_HINT_RANGE, "0,15,1"), "set_terrain_paint_layer", "get_terrain_paint_layer");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "generate_collision"), "set_generate_collision", "is_generating_collision");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "terrain_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HybridTerrain3D"), "set_terrain_path", "get_terrain_path");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "road_material", PROPERTY_HINT_RESOURCE_TYPE, "Material"), "set_road_material", "get_road_material");
}

// ======================== HybridSplineRiver3D ========================

void HybridSplineRiver3D::_ensure_river_material() {
	if (river_shader.is_null()) {
		river_shader.instantiate();
		river_shader->set_code(hybrid_spline_detail::HYBRID_RIVER_SHADER_CODE);
	}
	if (river_material.is_null()) {
		river_material.instantiate();
		river_material->set_shader(river_shader);
	}
	river_material->set_shader_parameter("u_shallow_color", shallow_color);
	river_material->set_shader_parameter("u_deep_color", deep_color);
	river_material->set_shader_parameter("u_flow_speed", flow_speed);
}

void HybridSplineRiver3D::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		if (get_curve().is_valid() && get_curve()->get_point_count() >= 2) {
			rebuild_river();
		}
	}
}

bool HybridSplineRiver3D::carve_into_terrain(HybridTerrain3D *p_terrain) {
	ERR_FAIL_NULL_V(p_terrain, false);
	Ref<Curve3D> c = get_curve();
	if (c.is_null() || c->get_point_count() < 2) {
		return false;
	}
	real_t length = c->get_baked_length();
	int steps = MAX(2, int(Math::ceil(double(length) / double(MAX(0.5f, sample_spacing)))));
	float carve_r = river_width * 0.5f + bank_width;

	for (int i = 0; i <= steps; i++) {
		real_t dist = length * real_t(i) / real_t(steps);
		Vector3 local_p = c->sample_baked(dist);
		Vector3 world_p = is_inside_tree() ? to_global(local_p) : local_p;
		p_terrain->sculpt_flatten(world_p, carve_r, float(world_p.y) - carve_depth, 0.90f);
		p_terrain->paint_layer(world_p, river_width * 0.6f, riverbed_paint_layer, 0.92f);
	}
	p_terrain->rebuild_dirty_chunks();
	return true;
}

bool HybridSplineRiver3D::rebuild_river() {
	Ref<Curve3D> c = get_curve();
	if (c.is_null() || c->get_point_count() < 2) {
		return false;
	}
	if (!terrain_path.is_empty() && is_inside_tree()) {
		if (HybridTerrain3D *t = Object::cast_to<HybridTerrain3D>(get_node_or_null(terrain_path))) {
			carve_into_terrain(t);
		}
	}
	_ensure_river_material();
	river_mesh = hybrid_spline_detail::build_ribbon_mesh(c, river_width, sample_spacing, 0.15f, 0.0f, true);

	if (is_inside_tree()) {
		if (!river_mesh_instance) {
			river_mesh_instance = memnew(MeshInstance3D);
			river_mesh_instance->set_name("_RiverMesh");
			add_child(river_mesh_instance);
		}
		river_mesh_instance->set_mesh(river_mesh);
		river_mesh_instance->set_material_override(river_material);
	}
	return river_mesh->get_surface_count() > 0;
}

Vector3 HybridSplineRiver3D::get_flow_vector_at(const Vector3 &p_world_pos) const {
	Ref<Curve3D> c = get_curve();
	if (c.is_null() || c->get_point_count() < 2) {
		return Vector3();
	}
	Vector3 local_p = is_inside_tree() ? to_local(p_world_pos) : p_world_pos;
	real_t offset = c->get_closest_offset(local_p);
	real_t length = c->get_baked_length();
	Vector3 p0 = c->sample_baked(MAX(real_t(0.0), offset - real_t(0.25)));
	Vector3 p1 = c->sample_baked(MIN(length, offset + real_t(0.25)));
	Vector3 dir = p1 - p0;
	if (dir.length_squared() < real_t(1e-6)) {
		return Vector3();
	}
	dir.normalize();
	if (is_inside_tree()) {
		dir = get_global_transform().basis.xform(dir).normalized();
	}
	return dir * real_t(flow_speed);
}

void HybridSplineRiver3D::set_river_width(float p_width) { river_width = MAX(0.5f, p_width); }
void HybridSplineRiver3D::set_bank_width(float p_width) { bank_width = MAX(0.0f, p_width); }
void HybridSplineRiver3D::set_carve_depth(float p_depth) { carve_depth = MAX(0.1f, p_depth); }
void HybridSplineRiver3D::set_flow_speed(float p_speed) { flow_speed = CLAMP(p_speed, 0.0f, 30.0f); if (river_material.is_valid()) { river_material->set_shader_parameter("u_flow_speed", flow_speed); } }
void HybridSplineRiver3D::set_sample_spacing(float p_spacing) { sample_spacing = MAX(0.25f, p_spacing); }
void HybridSplineRiver3D::set_riverbed_paint_layer(int p_layer) { riverbed_paint_layer = CLAMP(p_layer, 0, 15); }
void HybridSplineRiver3D::set_shallow_color(const Color &p_color) { shallow_color = p_color; if (river_material.is_valid()) { river_material->set_shader_parameter("u_shallow_color", shallow_color); } }
void HybridSplineRiver3D::set_deep_color(const Color &p_color) { deep_color = p_color; if (river_material.is_valid()) { river_material->set_shader_parameter("u_deep_color", deep_color); } }
void HybridSplineRiver3D::set_terrain_path(const NodePath &p_path) { terrain_path = p_path; }

void HybridSplineRiver3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_river_width", "width"), &HybridSplineRiver3D::set_river_width);
	ClassDB::bind_method(D_METHOD("get_river_width"), &HybridSplineRiver3D::get_river_width);
	ClassDB::bind_method(D_METHOD("set_bank_width", "width"), &HybridSplineRiver3D::set_bank_width);
	ClassDB::bind_method(D_METHOD("get_bank_width"), &HybridSplineRiver3D::get_bank_width);
	ClassDB::bind_method(D_METHOD("set_carve_depth", "depth"), &HybridSplineRiver3D::set_carve_depth);
	ClassDB::bind_method(D_METHOD("get_carve_depth"), &HybridSplineRiver3D::get_carve_depth);
	ClassDB::bind_method(D_METHOD("set_flow_speed", "speed"), &HybridSplineRiver3D::set_flow_speed);
	ClassDB::bind_method(D_METHOD("get_flow_speed"), &HybridSplineRiver3D::get_flow_speed);
	ClassDB::bind_method(D_METHOD("set_sample_spacing", "spacing"), &HybridSplineRiver3D::set_sample_spacing);
	ClassDB::bind_method(D_METHOD("get_sample_spacing"), &HybridSplineRiver3D::get_sample_spacing);
	ClassDB::bind_method(D_METHOD("set_riverbed_paint_layer", "layer"), &HybridSplineRiver3D::set_riverbed_paint_layer);
	ClassDB::bind_method(D_METHOD("get_riverbed_paint_layer"), &HybridSplineRiver3D::get_riverbed_paint_layer);
	ClassDB::bind_method(D_METHOD("set_shallow_color", "color"), &HybridSplineRiver3D::set_shallow_color);
	ClassDB::bind_method(D_METHOD("get_shallow_color"), &HybridSplineRiver3D::get_shallow_color);
	ClassDB::bind_method(D_METHOD("set_deep_color", "color"), &HybridSplineRiver3D::set_deep_color);
	ClassDB::bind_method(D_METHOD("get_deep_color"), &HybridSplineRiver3D::get_deep_color);
	ClassDB::bind_method(D_METHOD("set_terrain_path", "path"), &HybridSplineRiver3D::set_terrain_path);
	ClassDB::bind_method(D_METHOD("get_terrain_path"), &HybridSplineRiver3D::get_terrain_path);

	ClassDB::bind_method(D_METHOD("carve_into_terrain", "terrain"), &HybridSplineRiver3D::carve_into_terrain);
	ClassDB::bind_method(D_METHOD("rebuild_river"), &HybridSplineRiver3D::rebuild_river);
	ClassDB::bind_method(D_METHOD("get_flow_vector_at", "world_pos"), &HybridSplineRiver3D::get_flow_vector_at);
	ClassDB::bind_method(D_METHOD("get_generated_mesh"), &HybridSplineRiver3D::get_generated_mesh);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "river_width", PROPERTY_HINT_RANGE, "0.5,128.0,0.5,suffix:m"), "set_river_width", "get_river_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bank_width", PROPERTY_HINT_RANGE, "0.0,64.0,0.5,suffix:m"), "set_bank_width", "get_bank_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "carve_depth", PROPERTY_HINT_RANGE, "0.1,32.0,0.1,suffix:m"), "set_carve_depth", "get_carve_depth");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "flow_speed", PROPERTY_HINT_RANGE, "0.0,30.0,0.1,suffix:m/s"), "set_flow_speed", "get_flow_speed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sample_spacing", PROPERTY_HINT_RANGE, "0.25,16.0,0.25,suffix:m"), "set_sample_spacing", "get_sample_spacing");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "riverbed_paint_layer", PROPERTY_HINT_RANGE, "0,15,1"), "set_riverbed_paint_layer", "get_riverbed_paint_layer");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "shallow_color"), "set_shallow_color", "get_shallow_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "deep_color"), "set_deep_color", "get_deep_color");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "terrain_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HybridTerrain3D"), "set_terrain_path", "get_terrain_path");
}

#endif // _3D_DISABLED
