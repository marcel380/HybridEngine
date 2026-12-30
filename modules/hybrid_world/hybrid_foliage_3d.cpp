/**************************************************************************/
/*  hybrid_foliage_3d.cpp                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_foliage_3d.h"

#ifndef _3D_DISABLED

#include "hybrid_terrain_3d.h"

#include "core/math/math_funcs.h"
#include "core/math/random_number_generator.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/multimesh_instance_3d.h"
#include "scene/main/viewport.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_server.h"

#include <cmath>
#include <cstring>

namespace hybrid_foliage_detail {

static Ref<ArrayMesh> create_default_grass_clump_mesh() {
	// 3 crossed tapered grass blades per clump (18 triangles, lush from all angles, low vertex count).
	PackedVector3Array verts;
	PackedVector3Array norms;
	PackedVector2Array uvs;
	PackedInt32Array indices;

	const int blade_count = 3;
	const float angles[blade_count] = { 0.0f, 1.0472f, 2.0944f };
	const float offsets_x[blade_count] = { 0.0f, 0.08f, -0.08f };
	const float offsets_z[blade_count] = { 0.0f, -0.06f, 0.07f };

	for (int b = 0; b < blade_count; b++) {
		float ca = Math::cos(angles[b]);
		float sa = Math::sin(angles[b]);
		float hw0 = 0.09f;
		float hw1 = 0.055f;
		float h1 = 0.42f;
		float h2 = 0.85f;
		float bend = 0.12f;

		int base = verts.size();
		Vector3 right(ca, 0.0f, sa);
		Vector3 fwd(-sa, 0.0f, ca);
		Vector3 orig(offsets_x[b], 0.0f, offsets_z[b]);

		verts.push_back(orig - right * hw0);
		verts.push_back(orig + right * hw0);
		verts.push_back(orig - right * hw1 + Vector3(0, h1, 0) + fwd * (bend * 0.35f));
		verts.push_back(orig + right * hw1 + Vector3(0, h1, 0) + fwd * (bend * 0.35f));
		verts.push_back(orig + Vector3(0, h2, 0) + fwd * bend);

		for (int k = 0; k < 5; k++) {
			norms.push_back(Vector3(0.0f, 1.0f, 0.0f));
		}
		uvs.push_back(Vector2(0.0f, 0.0f));
		uvs.push_back(Vector2(1.0f, 0.0f));
		uvs.push_back(Vector2(0.15f, 0.5f));
		uvs.push_back(Vector2(0.85f, 0.5f));
		uvs.push_back(Vector2(0.5f, 1.0f));

		indices.push_back(base + 0);
		indices.push_back(base + 1);
		indices.push_back(base + 2);
		indices.push_back(base + 1);
		indices.push_back(base + 3);
		indices.push_back(base + 2);
		indices.push_back(base + 2);
		indices.push_back(base + 3);
		indices.push_back(base + 4);
	}

	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = verts;
	arrays[Mesh::ARRAY_NORMAL] = norms;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_INDEX] = indices;
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return mesh;
}

static const char *HYBRID_FOLIAGE_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode cull_disabled, diffuse_burley, specular_schlick_ggx;

uniform float u_time = 0.0;
uniform vec2 u_wind_dir = vec2(0.85, 0.52);
uniform float u_wind_strength = 0.65;
uniform float u_wind_freq = 1.8;
uniform float u_bend_strength = 1.15;
uniform vec3 u_base_color : source_color = vec3(0.16, 0.34, 0.11);
uniform vec3 u_tip_color : source_color = vec3(0.42, 0.62, 0.22);
uniform float u_cull_distance = 180.0;
uniform float u_fade_margin = 20.0;
uniform float u_wetness = 0.0;
uniform float u_snow_amount = 0.0;
uniform vec4 u_interactors[16];
uniform int u_interactor_count = 0;

varying float v_height_t;
varying vec3 v_inst_color;
varying float v_dist_fade;

void vertex() {
	v_height_t = clamp(UV.y, 0.0, 1.0);
	v_inst_color = COLOR.rgb;

	vec3 inst_origin = (MODEL_MATRIX * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
	vec3 world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	float cam_dist = length(CAMERA_POSITION_WORLD - inst_origin);
	v_dist_fade = 1.0 - smoothstep(max(1.0, u_cull_distance - u_fade_margin), u_cull_distance, cam_dist);

	// Scale blade smoothly to 0 at cull horizon to avoid hard pop-in.
	VERTEX *= max(v_dist_fade, 0.001);

	float flex = v_height_t * v_height_t;
	float phase = INSTANCE_CUSTOM.x * 6.28318 + dot(inst_origin.xz, u_wind_dir) * 0.28;
	float gust = sin(u_time * u_wind_freq + phase) + 0.45 * sin(u_time * (u_wind_freq * 2.13) + phase * 1.7);
	vec2 wdir = normalize(u_wind_dir + vec2(0.0001, 0.0));
	vec3 disp_world = vec3(wdir.x, -0.15, wdir.y) * (gust * 0.16 * u_wind_strength * flex);

	// 16-interactor dynamic bending (player, vehicles, creatures).
	for (int i = 0; i < 16; i++) {
		if (i >= u_interactor_count) {
			break;
		}
		vec4 inter = u_interactors[i];
		if (inter.w <= 0.01) {
			continue;
		}
		vec3 away = inst_origin - inter.xyz;
		float d = length(away.xz);
		if (d < inter.w && abs(away.y) < inter.w * 1.6) {
			float push = (1.0 - d / inter.w);
			push = push * push * u_bend_strength * flex;
			vec2 push_dir = (d > 0.001) ? (away.xz / d) : vec2(1.0, 0.0);
			disp_world.x += push_dir.x * push;
			disp_world.z += push_dir.y * push;
			disp_world.y -= push * 0.45;
		}
	}

	// Transform world displacement back into local vertex space.
	vec3 disp_local = (inverse(MODEL_MATRIX) * vec4(disp_world, 0.0)).xyz;
	VERTEX += disp_local;
}

void fragment() {
	if (v_dist_fade <= 0.02) {
		discard;
	}
	vec3 col = mix(u_base_color, u_tip_color, v_height_t) * v_inst_color;
	if (u_snow_amount > 0.01) {
		col = mix(col, vec3(0.88, 0.92, 0.96), clamp(u_snow_amount * v_height_t * 0.85, 0.0, 0.85));
	}
	col *= mix(1.0, 0.72, u_wetness);
	ALBEDO = col;
	ROUGHNESS = mix(0.72, 0.22, u_wetness);
	METALLIC = 0.0;
	BACKLIGHT = u_tip_color * 0.28;
}
)GLSL";

} // namespace hybrid_foliage_detail

HybridFoliage3D::HybridFoliage3D() {
	gpu_interactors.resize(MAX_INTERACTORS);
	for (int i = 0; i < MAX_INTERACTORS; i++) {
		gpu_interactors.set(i, Vector4(0, 0, 0, 0));
	}
}

HybridFoliage3D::~HybridFoliage3D() {
	cells.clear();
}

void HybridFoliage3D::_ensure_default_mesh_and_material() {
	if (default_grass_mesh.is_null()) {
		default_grass_mesh = hybrid_foliage_detail::create_default_grass_clump_mesh();
	}
	if (foliage_shader.is_null()) {
		foliage_shader.instantiate();
		foliage_shader->set_code(hybrid_foliage_detail::HYBRID_FOLIAGE_SHADER_CODE);
	}
	if (foliage_material.is_null()) {
		foliage_material.instantiate();
		foliage_material->set_shader(foliage_shader);
	}
	_sync_material_uniforms();
}

void HybridFoliage3D::_sync_material_uniforms() {
	if (foliage_material.is_null()) {
		return;
	}
	foliage_material->set_shader_parameter("u_wind_dir", wind_direction);
	foliage_material->set_shader_parameter("u_wind_strength", wind_strength);
	foliage_material->set_shader_parameter("u_wind_freq", wind_frequency);
	foliage_material->set_shader_parameter("u_bend_strength", bend_strength);
	foliage_material->set_shader_parameter("u_base_color", base_color);
	foliage_material->set_shader_parameter("u_tip_color", tip_color);
	foliage_material->set_shader_parameter("u_cull_distance", cull_distance);
	foliage_material->set_shader_parameter("u_fade_margin", fade_margin);
	foliage_material->set_shader_parameter("u_wetness", wetness);
	foliage_material->set_shader_parameter("u_snow_amount", snow_amount);
}

void HybridFoliage3D::_upload_interactors() {
	if (foliage_material.is_null()) {
		return;
	}
	int count = 0;
	for (int i = 0; i < registered_interactors.size() && count < MAX_INTERACTORS; i++) {
		Node3D *n = Object::cast_to<Node3D>(ObjectDB::get_instance(registered_interactors[i].node_id));
		if (n && n->is_inside_tree()) {
			Vector3 p = n->get_global_position();
			gpu_interactors.set(count++, Vector4(float(p.x), float(p.y), float(p.z), registered_interactors[i].radius));
		}
	}
	for (int i = 0; i < manual_interactors.size() && count < MAX_INTERACTORS; i++) {
		gpu_interactors.set(count++, manual_interactors[i]);
	}
	for (int i = count; i < MAX_INTERACTORS; i++) {
		gpu_interactors.set(i, Vector4(0, 0, 0, 0));
	}
	foliage_material->set_shader_parameter("u_interactors", gpu_interactors);
	foliage_material->set_shader_parameter("u_interactor_count", count);
}

void HybridFoliage3D::_rebuild_cell(FoliageCell &r_cell) {
	_ensure_default_mesh_and_material();
	Ref<Mesh> mesh_to_use = foliage_mesh.is_valid() ? foliage_mesh : Ref<Mesh>(default_grass_mesh);

	if (r_cell.multimesh.is_null()) {
		r_cell.multimesh.instantiate();
		r_cell.multimesh->set_transform_format(MultiMesh::TRANSFORM_3D);
		r_cell.multimesh->set_use_colors(true);
		r_cell.multimesh->set_use_custom_data(true);
	}
	r_cell.multimesh->set_mesh(mesh_to_use);

	int n = r_cell.items.size();
	r_cell.multimesh->set_instance_count(n);
	r_cell.multimesh->set_visible_instance_count(n);

	AABB bounds;
	for (int i = 0; i < n; i++) {
		const FoliageItem &it = r_cell.items[i];
		r_cell.multimesh->set_instance_transform(i, it.transform);
		r_cell.multimesh->set_instance_color(i, it.color);
		r_cell.multimesh->set_instance_custom_data(i, it.custom_data);
		if (i == 0) {
			bounds = AABB(it.transform.origin, Vector3(1, 1, 1));
		} else {
			bounds.expand_to(it.transform.origin);
		}
	}
	bounds.grow_by(real_t(2.0));
	r_cell.bounds_local = bounds;

	if (!r_cell.mmi && is_inside_tree()) {
		MultiMeshInstance3D *mmi = memnew(MultiMeshInstance3D);
		mmi->set_name(vformat("_FoliageCell_%d_%d", r_cell.coord.x, r_cell.coord.y));
		mmi->set_material_override(foliage_material);
		mmi->set_cast_shadows_setting(cast_shadows ? GeometryInstance3D::SHADOW_CASTING_SETTING_ON : GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		add_child(mmi);
		r_cell.mmi = mmi;
	}
	if (r_cell.mmi) {
		r_cell.mmi->set_multimesh(r_cell.multimesh);
		r_cell.mmi->set_custom_aabb(bounds);
		r_cell.mmi->set_cast_shadows_setting(cast_shadows ? GeometryInstance3D::SHADOW_CASTING_SETTING_ON : GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	}
	r_cell.dirty = false;
}

void HybridFoliage3D::_update_cell_culling_and_lod() {
	if (!is_inside_tree() || cells.is_empty()) {
		visible_cells = 0;
		return;
	}
	Viewport *vp = get_viewport();
	Camera3D *cam = vp ? vp->get_camera_3d() : nullptr;
	if (!cam) {
		visible_cells = cells.size();
		return;
	}

	Vector3 cam_pos = cam->get_global_position();
	int vis = 0;

	for (KeyValue<Vector2i, FoliageCell> &E : cells) {
		FoliageCell &cell = E.value;
		if (!cell.mmi || cell.multimesh.is_null()) {
			continue;
		}
		Vector3 cell_center_world = to_global(cell.bounds_local.get_center());
		float dist = float(cam_pos.distance_to(cell_center_world));
		float radius = float(cell.bounds_local.size.length() * real_t(0.5));

		if (dist - radius > cull_distance) {
			cell.mmi->set_visible(false);
			continue;
		}

		cell.mmi->set_visible(true);
		vis++;

		// Distance-based LOD density reduction (keeps far cells ultra-light on RX 580).
		int total = cell.items.size();
		if (dist > lod_distance && total > 8) {
			float t = CLAMP((dist - lod_distance) / MAX(1.0f, cull_distance - lod_distance), 0.0f, 1.0f);
			int visible_n = MAX(4, int(float(total) * Math::lerp(1.0f, 0.25f, t)));
			cell.multimesh->set_visible_instance_count(visible_n);
		} else {
			cell.multimesh->set_visible_instance_count(total);
		}
	}
	visible_cells = vis;
}

void HybridFoliage3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_default_mesh_and_material();
			rebuild_cells();
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			foliage_time += get_process_delta_time();
			if (foliage_material.is_valid()) {
				foliage_material->set_shader_parameter("u_time", float(foliage_time));
			}
			_upload_interactors();
			_update_cell_culling_and_lod();
		} break;
	}
}

void HybridFoliage3D::add_instance(const Transform3D &p_transform, const Color &p_color) {
	int cx = int(Math::floor(double(p_transform.origin.x) / double(cell_size)));
	int cz = int(Math::floor(double(p_transform.origin.z) / double(cell_size)));
	Vector2i key(cx, cz);

	FoliageCell &cell = cells[key];
	cell.coord = key;

	FoliageItem item;
	item.transform = p_transform;
	item.color = p_color;
	float h_phase = Math::fposmod(float(p_transform.origin.x * 0.37 + p_transform.origin.z * 0.71), 1.0f);
	item.custom_data = Color(h_phase, 1.0f, 0.0f, 1.0f);
	cell.items.push_back(item);
	cell.dirty = true;
	total_instances++;
}

void HybridFoliage3D::add_instances_bulk(const TypedArray<Transform3D> &p_transforms) {
	for (int i = 0; i < p_transforms.size(); i++) {
		add_instance(Transform3D(p_transforms[i]));
	}
	rebuild_cells();
}

int HybridFoliage3D::scatter_on_terrain(HybridTerrain3D *p_terrain, int p_count, int p_seed, float p_max_slope_deg, float p_min_height, float p_max_height, const Vector2 &p_scale_range) {
	ERR_FAIL_NULL_V(p_terrain, 0);
	clear_instances();

	AABB bounds = p_terrain->get_world_bounds();
	float min_ny = Math::cos(Math::deg_to_rad(CLAMP(p_max_slope_deg, 0.0f, 89.0f)));
	Ref<RandomNumberGenerator> rng;
	rng.instantiate();
	rng->set_seed(uint64_t(p_seed));

	int placed = 0;
	int attempts = p_count * 2;
	for (int i = 0; i < attempts && placed < p_count; i++) {
		real_t wx = bounds.position.x + real_t(rng->randf()) * bounds.size.x;
		real_t wz = bounds.position.z + real_t(rng->randf()) * bounds.size.z;
		Vector3 probe(wx, real_t(0.0), wz);
		if (p_terrain->is_hole_at(probe)) {
			continue;
		}
		float wy = p_terrain->get_height_at(probe);
		if (wy < p_min_height || wy > p_max_height) {
			continue;
		}
		Vector3 normal = p_terrain->get_normal_at(probe);
		if (normal.y < min_ny) {
			continue;
		}

		Vector3 world_p(wx, real_t(wy), wz);
		Vector3 local_p = is_inside_tree() ? to_local(world_p) : world_p;
		float yaw = rng->randf_range(0.0f, float(Math::TAU));
		float sc = rng->randf_range(p_scale_range.x, p_scale_range.y);
		Basis basis = Basis::from_euler(Vector3(0.0f, yaw, 0.0f)).scaled(Vector3(sc, sc, sc));

		float tint = rng->randf_range(0.84f, 1.16f);
		add_instance(Transform3D(basis, local_p), Color(tint, tint * rng->randf_range(0.95f, 1.06f), tint * 0.92f));
		placed++;
	}

	rebuild_cells();
	return placed;
}

void HybridFoliage3D::clear_instances() {
	for (KeyValue<Vector2i, FoliageCell> &E : cells) {
		if (E.value.mmi) {
			E.value.mmi->queue_free();
		}
	}
	cells.clear();
	total_instances = 0;
	visible_cells = 0;
}

void HybridFoliage3D::rebuild_cells() {
	for (KeyValue<Vector2i, FoliageCell> &E : cells) {
		if (E.value.dirty || (is_inside_tree() && !E.value.mmi)) {
			_rebuild_cell(E.value);
		}
	}
}

void HybridFoliage3D::register_interactor(Node3D *p_node, float p_radius) {
	ERR_FAIL_NULL(p_node);
	ObjectID id = p_node->get_instance_id();
	for (int i = 0; i < registered_interactors.size(); i++) {
		if (registered_interactors[i].node_id == id) {
			registered_interactors.write[i].radius = MAX(0.2f, p_radius);
			return;
		}
	}
	InteractorRef ref;
	ref.node_id = id;
	ref.radius = MAX(0.2f, p_radius);
	registered_interactors.push_back(ref);
}

void HybridFoliage3D::unregister_interactor(Node3D *p_node) {
	if (!p_node) {
		return;
	}
	ObjectID id = p_node->get_instance_id();
	for (int i = 0; i < registered_interactors.size(); i++) {
		if (registered_interactors[i].node_id == id) {
			registered_interactors.remove_at(i);
			return;
		}
	}
}

void HybridFoliage3D::set_interactors(const PackedVector4Array &p_interactors) {
	manual_interactors = p_interactors;
	_upload_interactors();
}

void HybridFoliage3D::set_foliage_mesh(const Ref<Mesh> &p_mesh) {
	foliage_mesh = p_mesh;
	for (KeyValue<Vector2i, FoliageCell> &E : cells) {
		E.value.dirty = true;
	}
	rebuild_cells();
}

void HybridFoliage3D::set_cell_size(real_t p_size) { cell_size = MAX(real_t(4.0), p_size); }
void HybridFoliage3D::set_cull_distance(float p_dist) { cull_distance = MAX(8.0f, p_dist); _sync_material_uniforms(); }
void HybridFoliage3D::set_lod_distance(float p_dist) { lod_distance = MAX(4.0f, p_dist); }
void HybridFoliage3D::set_fade_margin(float p_margin) { fade_margin = MAX(1.0f, p_margin); _sync_material_uniforms(); }
void HybridFoliage3D::set_cast_shadows(bool p_cast) { cast_shadows = p_cast; }
void HybridFoliage3D::set_wind_direction(const Vector2 &p_dir) { wind_direction = p_dir.length_squared() > 1e-6f ? p_dir.normalized() : Vector2(1, 0); _sync_material_uniforms(); }
void HybridFoliage3D::set_wind_strength(float p_strength) { wind_strength = CLAMP(p_strength, 0.0f, 5.0f); _sync_material_uniforms(); }
void HybridFoliage3D::set_wind_frequency(float p_freq) { wind_frequency = MAX(0.05f, p_freq); _sync_material_uniforms(); }
void HybridFoliage3D::set_bend_strength(float p_strength) { bend_strength = CLAMP(p_strength, 0.0f, 4.0f); _sync_material_uniforms(); }
void HybridFoliage3D::set_base_color(const Color &p_color) { base_color = p_color; _sync_material_uniforms(); }
void HybridFoliage3D::set_tip_color(const Color &p_color) { tip_color = p_color; _sync_material_uniforms(); }
void HybridFoliage3D::set_wetness(float p_wetness) { wetness = CLAMP(p_wetness, 0.0f, 1.0f); _sync_material_uniforms(); }
void HybridFoliage3D::set_snow_amount(float p_snow) { snow_amount = CLAMP(p_snow, 0.0f, 1.0f); _sync_material_uniforms(); }

static const char *HYBRID_FOLIAGE_SCATTER_GLSL = R"GLSL(
#version 450
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

layout(set = 0, binding = 0, std430) readonly buffer TerrainHeights { float heights[]; };
layout(set = 0, binding = 1, std430) readonly buffer Params {
	vec4 cam_radius;    // xyz = cam_pos, w = radius
	vec4 world_origin;  // xy = origin_xz, zw = size_xz
	uvec4 dims_seed;    // x = grid_w, y = grid_d, z = count, w = seed
	vec4 slope_scale;   // x = min_normal_y, y = min_scale, z = max_scale, w = cell_step
};
layout(set = 0, binding = 2, std430) writeonly buffer OutInstances {
	vec4 pos_scale[];   // xyz = world_pos, w = scale (<= 0 means culled/rejected)
};

float hash_u(uint n) {
	n = (n << 13u) ^ n;
	uint t = n * (n * n * 15731u + 789221u) + 1376312589u;
	return float(t & 0x0FFFFFFFu) / float(0x0FFFFFFFu);
}

float sample_grid(int gx, int gz) {
	int cx = clamp(gx, 0, int(dims_seed.x) - 1);
	int cz = clamp(gz, 0, int(dims_seed.y) - 1);
	return heights[cz * int(dims_seed.x) + cx];
}

void main() {
	uint idx = gl_GlobalInvocationID.x;
	if (idx >= dims_seed.z) return;
	uint base = idx * 3u + dims_seed.w * 7919u;
	float ang = hash_u(base + 0u) * 6.2831853;
	float r = sqrt(hash_u(base + 1u)) * cam_radius.w;
	float wx = cam_radius.x + cos(ang) * r;
	float wz = cam_radius.z + sin(ang) * r;

	vec2 uv = (vec2(wx, wz) - world_origin.xy) / max(world_origin.zw, vec2(1.0));
	if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
		pos_scale[idx] = vec4(0.0, 0.0, 0.0, -1.0);
		return;
	}
	int gx = int(uv.x * float(dims_seed.x - 1u));
	int gz = int(uv.y * float(dims_seed.y - 1u));
	float h = sample_grid(gx, gz);
	float hl = sample_grid(gx - 1, gz);
	float hr = sample_grid(gx + 1, gz);
	float hd = sample_grid(gx, gz - 1);
	float hu = sample_grid(gx, gz + 1);
	vec3 n = normalize(vec3(hl - hr, 2.0 * max(0.5, slope_scale.w), hd - hu));
	if (n.y < slope_scale.x) {
		pos_scale[idx] = vec4(0.0, 0.0, 0.0, -1.0);
		return;
	}
	float sc = mix(slope_scale.y, slope_scale.z, hash_u(base + 2u));
	pos_scale[idx] = vec4(wx, h, wz, sc);
}
)GLSL";

Dictionary HybridFoliage3D::scatter_compute_around_camera(HybridTerrain3D *p_terrain, const Vector3 &p_camera_pos, float p_radius, int p_candidate_count, float p_max_slope_deg, int p_seed) {
	Dictionary out;
	out["ok"] = false;
	ERR_FAIL_NULL_V(p_terrain, out);

	Time *time = Time::get_singleton();
	uint64_t t0 = time ? time->get_ticks_usec() : 0;

	int count = CLAMP(p_candidate_count, 64, 65536);
	Vector2i gdims = p_terrain->get_grid_dimensions();
	PackedFloat32Array h_arr = p_terrain->export_heights_array();
	AABB bounds = p_terrain->get_world_bounds();
	float min_ny = std::cos(Math::deg_to_rad(CLAMP(p_max_slope_deg, 5.0f, 80.0f)));
	float cell_step = float(bounds.size.x) / float(MAX(1, gdims.x - 1));

	Vector<Vector4> results;
	bool used_gpu = false;

	RenderingDevice *rd = (!h_arr.is_empty() && RenderingServer::get_singleton()) ? RenderingServer::get_singleton()->create_local_rendering_device() : nullptr;
	if (rd) {
		String err;
		Vector<uint8_t> spirv = rd->shader_compile_spirv_from_source(
				RenderingDevice::SHADER_STAGE_COMPUTE,
				String::utf8(HYBRID_FOLIAGE_SCATTER_GLSL),
				RenderingDevice::SHADER_LANGUAGE_GLSL,
				&err,
				true);
		if (!spirv.is_empty() && err.is_empty()) {
			RenderingDevice::ShaderStageSPIRVData st;
			st.shader_stage = RenderingDevice::SHADER_STAGE_COMPUTE;
			st.spirv = spirv;
			Vector<RenderingDevice::ShaderStageSPIRVData> stages;
			stages.push_back(st);
			RID sh = rd->shader_create_from_spirv(stages, "HybridFoliageComputeScatter");
			RID pipe = sh.is_valid() ? rd->compute_pipeline_create(sh) : RID();
			if (pipe.is_valid()) {
				uint32_t hbytes = uint32_t(h_arr.size()) * sizeof(float);
				Vector<uint8_t> hb;
				hb.resize(int(hbytes));
				memcpy(hb.ptrw(), h_arr.ptr(), hbytes);

				struct FoliageParams {
					float cam_radius[4];
					float world_origin[4];
					uint32_t dims_seed[4];
					float slope_scale[4];
				} fp = {
					{ float(p_camera_pos.x), float(p_camera_pos.y), float(p_camera_pos.z), MAX(2.0f, p_radius) },
					{ float(bounds.position.x), float(bounds.position.z), float(bounds.size.x), float(bounds.size.z) },
					{ uint32_t(gdims.x), uint32_t(gdims.y), uint32_t(count), uint32_t(p_seed) },
					{ min_ny, 0.75f, 1.35f, cell_step }
				};
				Vector<uint8_t> pb;
				pb.resize(int(sizeof(FoliageParams)));
				memcpy(pb.ptrw(), &fp, sizeof(FoliageParams));

				uint32_t obytes = uint32_t(count) * sizeof(float) * 4;
				RID buf_h = rd->storage_buffer_create(hbytes, hb);
				RID buf_p = rd->storage_buffer_create(uint32_t(pb.size()), pb);
				RID buf_o = rd->storage_buffer_create(obytes);

				Vector<RenderingDevice::Uniform> us;
				auto add_u = [&](uint32_t b, RID rid) {
					RenderingDevice::Uniform u;
					u.uniform_type = RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER;
					u.binding = b;
					u.append_id(rid);
					us.push_back(u);
				};
				add_u(0, buf_h);
				add_u(1, buf_p);
				add_u(2, buf_o);
				RID uset = rd->uniform_set_create(us, sh, 0);

				RenderingDevice::ComputeListID cl = rd->compute_list_begin();
				rd->compute_list_bind_compute_pipeline(cl, pipe);
				rd->compute_list_bind_uniform_set(cl, uset, 0);
				rd->compute_list_dispatch(cl, (uint32_t(count) + 63u) / 64u, 1, 1);
				rd->compute_list_end();

				rd->submit();
				rd->sync();

				Vector<uint8_t> out_b = rd->buffer_get_data(buf_o);
				if (uint32_t(out_b.size()) >= obytes) {
					results.resize(count);
					const float *pf = reinterpret_cast<const float *>(out_b.ptr());
					for (int i = 0; i < count; i++) {
						results.write[i] = Vector4(pf[i * 4 + 0], pf[i * 4 + 1], pf[i * 4 + 2], pf[i * 4 + 3]);
					}
					used_gpu = true;
				}

				rd->free_rid(uset);
				rd->free_rid(buf_o);
				rd->free_rid(buf_p);
				rd->free_rid(buf_h);
				rd->free_rid(pipe);
				rd->free_rid(sh);
			} else if (sh.is_valid()) {
				rd->free_rid(sh);
			}
		}
		memdelete(rd);
	}

	int spawned = 0;
	if (used_gpu) {
		for (int i = 0; i < results.size(); i++) {
			const Vector4 &v = results[i];
			if (v.w <= 0.0f) {
				continue;
			}
			Basis b(Vector3(0, 1, 0), float(i % 360) * 0.01745f);
			b.scale(Vector3(v.w, v.w, v.w));
			add_instance(Transform3D(b, Vector3(v.x, v.y, v.z)));
			spawned++;
		}
		rebuild_cells();
	} else {
		spawned = scatter_on_terrain(p_terrain, count, p_seed, p_max_slope_deg);
	}

	uint64_t t1 = time ? time->get_ticks_usec() : t0;
	last_scatter_used_gpu = used_gpu;
	last_scatter_ms = double((t1 >= t0) ? (t1 - t0) : 0) / 1000.0;

	out["ok"] = true;
	out["used_gpu_compute"] = used_gpu;
	out["spawned_count"] = spawned;
	out["elapsed_ms"] = last_scatter_ms;
	return out;
}

Dictionary HybridFoliage3D::get_compute_scatter_stats() const {
	Dictionary d;
	d["used_gpu_compute"] = last_scatter_used_gpu;
	d["last_scatter_ms"] = last_scatter_ms;
	d["total_instances"] = total_instances;
	d["cell_count"] = cells.size();
	return d;
}

void HybridFoliage3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_foliage_mesh", "mesh"), &HybridFoliage3D::set_foliage_mesh);
	ClassDB::bind_method(D_METHOD("get_foliage_mesh"), &HybridFoliage3D::get_foliage_mesh);
	ClassDB::bind_method(D_METHOD("set_cell_size", "size"), &HybridFoliage3D::set_cell_size);
	ClassDB::bind_method(D_METHOD("get_cell_size"), &HybridFoliage3D::get_cell_size);
	ClassDB::bind_method(D_METHOD("set_cull_distance", "distance"), &HybridFoliage3D::set_cull_distance);
	ClassDB::bind_method(D_METHOD("get_cull_distance"), &HybridFoliage3D::get_cull_distance);
	ClassDB::bind_method(D_METHOD("set_lod_distance", "distance"), &HybridFoliage3D::set_lod_distance);
	ClassDB::bind_method(D_METHOD("get_lod_distance"), &HybridFoliage3D::get_lod_distance);
	ClassDB::bind_method(D_METHOD("set_fade_margin", "margin"), &HybridFoliage3D::set_fade_margin);
	ClassDB::bind_method(D_METHOD("get_fade_margin"), &HybridFoliage3D::get_fade_margin);
	ClassDB::bind_method(D_METHOD("set_cast_shadows", "cast"), &HybridFoliage3D::set_cast_shadows);
	ClassDB::bind_method(D_METHOD("is_casting_shadows"), &HybridFoliage3D::is_casting_shadows);
	ClassDB::bind_method(D_METHOD("set_wind_direction", "direction"), &HybridFoliage3D::set_wind_direction);
	ClassDB::bind_method(D_METHOD("get_wind_direction"), &HybridFoliage3D::get_wind_direction);
	ClassDB::bind_method(D_METHOD("set_wind_strength", "strength"), &HybridFoliage3D::set_wind_strength);
	ClassDB::bind_method(D_METHOD("get_wind_strength"), &HybridFoliage3D::get_wind_strength);
	ClassDB::bind_method(D_METHOD("set_wind_frequency", "frequency"), &HybridFoliage3D::set_wind_frequency);
	ClassDB::bind_method(D_METHOD("get_wind_frequency"), &HybridFoliage3D::get_wind_frequency);
	ClassDB::bind_method(D_METHOD("set_bend_strength", "strength"), &HybridFoliage3D::set_bend_strength);
	ClassDB::bind_method(D_METHOD("get_bend_strength"), &HybridFoliage3D::get_bend_strength);
	ClassDB::bind_method(D_METHOD("set_base_color", "color"), &HybridFoliage3D::set_base_color);
	ClassDB::bind_method(D_METHOD("get_base_color"), &HybridFoliage3D::get_base_color);
	ClassDB::bind_method(D_METHOD("set_tip_color", "color"), &HybridFoliage3D::set_tip_color);
	ClassDB::bind_method(D_METHOD("get_tip_color"), &HybridFoliage3D::get_tip_color);
	ClassDB::bind_method(D_METHOD("set_wetness", "wetness"), &HybridFoliage3D::set_wetness);
	ClassDB::bind_method(D_METHOD("get_wetness"), &HybridFoliage3D::get_wetness);
	ClassDB::bind_method(D_METHOD("set_snow_amount", "snow_amount"), &HybridFoliage3D::set_snow_amount);
	ClassDB::bind_method(D_METHOD("get_snow_amount"), &HybridFoliage3D::get_snow_amount);

	ClassDB::bind_method(D_METHOD("add_instance", "transform", "color"), &HybridFoliage3D::add_instance, DEFVAL(Color(1, 1, 1, 1)));
	ClassDB::bind_method(D_METHOD("add_instances_bulk", "transforms"), &HybridFoliage3D::add_instances_bulk);
	ClassDB::bind_method(D_METHOD("scatter_on_terrain", "terrain", "count", "seed", "max_slope_deg", "min_height", "max_height", "scale_range"), &HybridFoliage3D::scatter_on_terrain, DEFVAL(10000), DEFVAL(1337), DEFVAL(32.0f), DEFVAL(-1000.0f), DEFVAL(1000.0f), DEFVAL(Vector2(0.75f, 1.35f)));
	ClassDB::bind_method(D_METHOD("scatter_compute_around_camera", "terrain", "camera_pos", "radius", "candidate_count", "max_slope_deg", "seed"), &HybridFoliage3D::scatter_compute_around_camera, DEFVAL(45.0f), DEFVAL(4096), DEFVAL(34.0f), DEFVAL(2026));
	ClassDB::bind_method(D_METHOD("get_compute_scatter_stats"), &HybridFoliage3D::get_compute_scatter_stats);
	ClassDB::bind_method(D_METHOD("clear_instances"), &HybridFoliage3D::clear_instances);
	ClassDB::bind_method(D_METHOD("rebuild_cells"), &HybridFoliage3D::rebuild_cells);

	ClassDB::bind_method(D_METHOD("register_interactor", "node", "radius"), &HybridFoliage3D::register_interactor, DEFVAL(1.6f));
	ClassDB::bind_method(D_METHOD("unregister_interactor", "node"), &HybridFoliage3D::unregister_interactor);
	ClassDB::bind_method(D_METHOD("set_interactors", "interactors"), &HybridFoliage3D::set_interactors);
	ClassDB::bind_method(D_METHOD("get_active_interactors"), &HybridFoliage3D::get_active_interactors);

	ClassDB::bind_method(D_METHOD("get_total_instance_count"), &HybridFoliage3D::get_total_instance_count);
	ClassDB::bind_method(D_METHOD("get_cell_count"), &HybridFoliage3D::get_cell_count);
	ClassDB::bind_method(D_METHOD("get_visible_cell_count"), &HybridFoliage3D::get_visible_cell_count);
	ClassDB::bind_method(D_METHOD("get_foliage_material"), &HybridFoliage3D::get_foliage_material);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "foliage_mesh", PROPERTY_HINT_RESOURCE_TYPE, "Mesh"), "set_foliage_mesh", "get_foliage_mesh");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cell_size", PROPERTY_HINT_RANGE, "4.0,256.0,4.0,suffix:m"), "set_cell_size", "get_cell_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cull_distance", PROPERTY_HINT_RANGE, "8.0,1000.0,4.0,suffix:m"), "set_cull_distance", "get_cull_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "lod_distance", PROPERTY_HINT_RANGE, "4.0,500.0,4.0,suffix:m"), "set_lod_distance", "get_lod_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fade_margin", PROPERTY_HINT_RANGE, "1.0,100.0,1.0,suffix:m"), "set_fade_margin", "get_fade_margin");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "cast_shadows"), "set_cast_shadows", "is_casting_shadows");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "wind_direction"), "set_wind_direction", "get_wind_direction");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wind_strength", PROPERTY_HINT_RANGE, "0.0,5.0,0.05"), "set_wind_strength", "get_wind_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wind_frequency", PROPERTY_HINT_RANGE, "0.05,8.0,0.05"), "set_wind_frequency", "get_wind_frequency");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bend_strength", PROPERTY_HINT_RANGE, "0.0,4.0,0.05"), "set_bend_strength", "get_bend_strength");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "base_color"), "set_base_color", "get_base_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "tip_color"), "set_tip_color", "get_tip_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wetness", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_wetness", "get_wetness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "snow_amount", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_snow_amount", "get_snow_amount");
}

#endif // _3D_DISABLED
