/**************************************************************************/
/*  hybrid_terrain_3d.cpp                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_terrain_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/io/compression.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/height_map_shape_3d.h"
#include "scene/resources/surface_tool.h"

namespace hybrid_terrain_detail {

static float hash21(float x, float z, int seed) {
	float n = Math::sin(x * 127.1f + z * 311.7f + float(seed) * 74.7f) * 43758.5453f;
	return n - Math::floor(n);
}

static float value_noise(float x, float z, int seed) {
	float ix = Math::floor(x);
	float iz = Math::floor(z);
	float fx = x - ix;
	float fz = z - iz;
	float ux = fx * fx * (3.0f - 2.0f * fx);
	float uz = fz * fz * (3.0f - 2.0f * fz);

	float a = hash21(ix, iz, seed);
	float b = hash21(ix + 1.0f, iz, seed);
	float c = hash21(ix, iz + 1.0f, seed);
	float d = hash21(ix + 1.0f, iz + 1.0f, seed);

	return Math::lerp(Math::lerp(a, b, ux), Math::lerp(c, d, ux), uz);
}

static float fbm_noise(float x, float z, int seed) {
	float v = 0.0f;
	float amp = 0.5f;
	float freq = 1.0f;
	for (int i = 0; i < 5; i++) {
		v += amp * value_noise(x * freq, z * freq, seed + i * 19);
		freq *= 2.03f;
		amp *= 0.5f;
	}
	return v;
}

static const char *HYBRID_TERRAIN_SHADER_CODE = R"GLSL(
shader_type spatial;
render_mode cull_back, diffuse_burley, specular_schlick_ggx;

uniform sampler2D u_splat_0 : filter_linear, repeat_disable;
uniform sampler2D u_splat_1 : filter_linear, repeat_disable;
uniform sampler2D u_splat_2 : filter_linear, repeat_disable;
uniform sampler2D u_splat_3 : filter_linear, repeat_disable;

uniform vec4 u_layer_colors[16];
uniform float u_layer_roughness[16];
uniform float u_uv_scale = 0.12;
uniform float u_triplanar_slope_start = 0.52;
uniform float u_triplanar_slope_end = 0.78;
uniform int u_rock_layer = 2;
uniform float u_wetness = 0.0;
uniform float u_snow_amount = 0.0;
uniform vec2 u_world_origin_xz = vec2(0.0);
uniform vec2 u_world_size_xz = vec2(256.0);

varying vec3 v_world_pos;
varying vec3 v_world_normal;
varying vec2 v_splat_uv;

float hash_p(vec2 p) {
	vec3 p3 = fract(vec3(p.xyx) * 0.1031);
	p3 += dot(p3, p3.yzx + 33.33);
	return fract((p3.x + p3.y) * p3.z);
}

float noise_p(vec2 p) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	vec2 u = f * f * (3.0 - 2.0 * f);
	return mix(
		mix(hash_p(i + vec2(0.0, 0.0)), hash_p(i + vec2(1.0, 0.0)), u.x),
		mix(hash_p(i + vec2(0.0, 1.0)), hash_p(i + vec2(1.0, 1.0)), u.x),
		u.y
	);
}

float fbm_detail(vec2 p) {
	float v = 0.0;
	v += 0.55 * noise_p(p);
	v += 0.30 * noise_p(p * 2.17 + vec2(13.4, 7.1));
	v += 0.15 * noise_p(p * 4.61 - vec2(5.2, 19.3));
	return v;
}

float triplanar_detail(vec3 wp, vec3 wn, float sc) {
	vec3 blend = pow(abs(wn), vec3(4.0));
	blend /= max(blend.x + blend.y + blend.z, 0.0001);
	float dx = fbm_detail(wp.zy * sc);
	float dy = fbm_detail(wp.xz * sc);
	float dz = fbm_detail(wp.xy * sc);
	return dx * blend.x + dy * blend.y + dz * blend.z;
}

void vertex() {
	vec4 wp = MODEL_MATRIX * vec4(VERTEX, 1.0);
	v_world_pos = wp.xyz;
	v_world_normal = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
	v_splat_uv = UV;
}

void fragment() {
	vec4 s0 = texture(u_splat_0, v_splat_uv);
	vec4 s1 = texture(u_splat_1, v_splat_uv);
	vec4 s2 = texture(u_splat_2, v_splat_uv);
	vec4 s3 = texture(u_splat_3, v_splat_uv);

	float w[16];
	w[0] = s0.r; w[1] = s0.g; w[2] = s0.b; w[3] = s0.a;
	w[4] = s1.r; w[5] = s1.g; w[6] = s1.b; w[7] = s1.a;
	w[8] = s2.r; w[9] = s2.g; w[10] = s2.b; w[11] = s2.a;
	w[12] = s3.r; w[13] = s3.g; w[14] = s3.b; w[15] = s3.a;

	float macro = fbm_detail(v_world_pos.xz * (u_uv_scale * 0.45));
	float micro = triplanar_detail(v_world_pos, v_world_normal, u_uv_scale * 3.8);

	// Height-contrast weighted blend across all 16 splat layers.
	vec3 col = vec3(0.0);
	float rough = 0.0;
	float wsum = 0.0001;
	for (int i = 0; i < 16; i++) {
		float wi = w[i];
		if (wi > 0.002) {
			float h_mod = 0.8 + 0.4 * fract(micro * 1.7 + float(i) * 0.37);
			float hw = wi * h_mod;
			col += u_layer_colors[i].rgb * hw;
			rough += u_layer_roughness[i] * hw;
			wsum += hw;
		}
	}
	col /= wsum;
	rough /= wsum;

	// Apply procedural multi-scale organic detail (prevents flat plastic look).
	col *= mix(0.78, 1.18, macro);
	col *= mix(0.88, 1.10, micro);

	// Triplanar steep cliff rock blending.
	vec3 wn = normalize(v_world_normal);
	float slope = 1.0 - clamp(wn.y, 0.0, 1.0);
	float cliff_mask = smoothstep(u_triplanar_slope_start, u_triplanar_slope_end, slope);
	int ridx = clamp(u_rock_layer, 0, 15);
	float rock_strata = triplanar_detail(v_world_pos * vec3(1.0, 2.2, 1.0), wn, u_uv_scale * 2.4);
	vec3 rock_col = u_layer_colors[ridx].rgb * mix(0.68, 1.24, rock_strata);
	col = mix(col, rock_col, cliff_mask);
	rough = mix(rough, u_layer_roughness[ridx], cliff_mask);

	// Weather snow accumulation on upward-facing surfaces.
	if (u_snow_amount > 0.001) {
		float snow_mask = smoothstep(0.45, 0.88, wn.y) * smoothstep(0.15, 0.75, u_snow_amount + (macro - 0.5) * 0.35);
		snow_mask = clamp(snow_mask * u_snow_amount * 1.35, 0.0, 1.0);
		col = mix(col, vec3(0.88, 0.92, 0.96), snow_mask);
		rough = mix(rough, 0.52, snow_mask);
	}

	// Weather wetness & specular puddles in low-slope depressions.
	if (u_wetness > 0.001) {
		float flat_mask = smoothstep(0.82, 0.98, wn.y);
		float puddle = smoothstep(0.58 - u_wetness * 0.25, 0.72, macro) * flat_mask * u_wetness;
		col *= mix(1.0, 0.58, u_wetness * 0.65 + puddle * 0.35);
		rough = mix(rough, 0.08, clamp(u_wetness * 0.45 + puddle * 0.85, 0.0, 0.95));
	}

	ALBEDO = col;
	ROUGHNESS = clamp(rough, 0.05, 0.98);
	METALLIC = 0.0;
	SPECULAR = mix(0.35, 0.75, u_wetness);
}
)GLSL";

} // namespace hybrid_terrain_detail

HybridTerrain3D::HybridTerrain3D() {
	_init_default_layers();
}

HybridTerrain3D::~HybridTerrain3D() {
	chunks.clear();
}

void HybridTerrain3D::_init_default_layers() {
	// Rich realistic outdoor palette across 16 default layers.
	const Color defaults[MAX_LAYERS] = {
		Color(0.22f, 0.39f, 0.16f), // 0: Meadow Grass
		Color(0.36f, 0.27f, 0.18f), // 1: Soil / Dirt
		Color(0.34f, 0.33f, 0.32f), // 2: Cliff Rock (default triplanar)
		Color(0.76f, 0.70f, 0.54f), // 3: Dry Sand
		Color(0.15f, 0.28f, 0.12f), // 4: Forest Moss
		Color(0.45f, 0.38f, 0.28f), // 5: Gravel / Road
		Color(0.88f, 0.91f, 0.95f), // 6: Alpine Snow
		Color(0.25f, 0.22f, 0.18f), // 7: Wet Mud
		Color(0.55f, 0.32f, 0.20f), // 8: Red Canyon Clay
		Color(0.30f, 0.36f, 0.22f), // 9: Dry Scrub
		Color(0.42f, 0.42f, 0.44f), // 10: Cobblestone
		Color(0.18f, 0.19f, 0.20f), // 11: Basalt / Volcanic
		Color(0.62f, 0.56f, 0.44f), // 12: Limestone
		Color(0.28f, 0.24f, 0.16f), // 13: Forest Floor
		Color(0.50f, 0.48f, 0.40f), // 14: Dry Grass
		Color(0.20f, 0.26f, 0.24f), // 15: Riverbed Slate
	};
	for (int i = 0; i < MAX_LAYERS; i++) {
		layer_colors[i] = defaults[i];
		layer_roughness[i] = (i == 6) ? 0.55f : ((i == 7) ? 0.35f : 0.86f);
	}
}

void HybridTerrain3D::_allocate_grid() {
	int step_verts = chunk_resolution - 1;
	grid_w = chunks_x * step_verts + 1;
	grid_d = chunks_z * step_verts + 1;
	int total = grid_w * grid_d;

	heights.resize(total);
	holes.resize(total);
	for (int i = 0; i < total; i++) {
		heights.write[i] = 0.0f;
		holes.write[i] = 0;
	}

	for (int s = 0; s < 4; s++) {
		splat_weights[s].resize(total * 4);
		uint8_t *wptr = splat_weights[s].ptrw();
		memset(wptr, 0, size_t(total) * 4);
		if (s == 0) {
			for (int i = 0; i < total; i++) {
				wptr[i * 4 + 0] = 255; // Layer 0 = 100% default.
			}
		}
	}
	splat_dirty = true;
}

void HybridTerrain3D::_ensure_shader_and_material() {
	if (terrain_shader.is_null()) {
		terrain_shader.instantiate();
		terrain_shader->set_code(hybrid_terrain_detail::HYBRID_TERRAIN_SHADER_CODE);
	}
	if (terrain_material.is_null()) {
		terrain_material.instantiate();
		terrain_material->set_shader(terrain_shader);
	}
	_sync_material_uniforms();
}

void HybridTerrain3D::_upload_splat_textures() {
	if (!splat_dirty || grid_w <= 0 || grid_d <= 0) {
		return;
	}
	_ensure_shader_and_material();
	for (int s = 0; s < 4; s++) {
		Ref<Image> img = Image::create_from_data(grid_w, grid_d, false, Image::FORMAT_RGBA8, splat_weights[s]);
		splat_images[s] = img;
		if (splat_textures[s].is_null() || splat_textures[s]->get_width() != grid_w || splat_textures[s]->get_height() != grid_d) {
			splat_textures[s] = ImageTexture::create_from_image(img);
		} else {
			splat_textures[s]->update(img);
		}
		terrain_material->set_shader_parameter(vformat("u_splat_%d", s), splat_textures[s]);
	}
	splat_dirty = false;
}

void HybridTerrain3D::_sync_material_uniforms() {
	if (terrain_material.is_null()) {
		return;
	}
	PackedColorArray cols;
	PackedFloat32Array roughs;
	cols.resize(MAX_LAYERS);
	roughs.resize(MAX_LAYERS);
	for (int i = 0; i < MAX_LAYERS; i++) {
		cols.set(i, layer_colors[i]);
		roughs.set(i, layer_roughness[i]);
	}
	terrain_material->set_shader_parameter("u_layer_colors", cols);
	terrain_material->set_shader_parameter("u_layer_roughness", roughs);
	terrain_material->set_shader_parameter("u_uv_scale", uv_scale);
	terrain_material->set_shader_parameter("u_triplanar_slope_start", triplanar_slope_start);
	terrain_material->set_shader_parameter("u_triplanar_slope_end", triplanar_slope_end);
	terrain_material->set_shader_parameter("u_rock_layer", rock_layer_index);
	terrain_material->set_shader_parameter("u_wetness", wetness);
	terrain_material->set_shader_parameter("u_snow_amount", snow_amount);
	terrain_material->set_shader_parameter("u_world_size_xz", Vector2(float(chunks_x * chunk_world_size), float(chunks_z * chunk_world_size)));
}

void HybridTerrain3D::_clear_chunk_nodes() {
	for (uint32_t i = 0; i < chunks.size(); i++) {
		if (chunks[i].mesh_instance) {
			chunks[i].mesh_instance->queue_free();
		}
		if (chunks[i].static_body) {
			chunks[i].static_body->queue_free();
		}
	}
	chunks.clear();
}

void HybridTerrain3D::_ensure_chunk_nodes() {
	int needed = chunks_x * chunks_z;
	if (int(chunks.size()) == needed) {
		return;
	}
	_clear_chunk_nodes();
	_ensure_shader_and_material();

	real_t total_w = real_t(chunks_x) * chunk_world_size;
	real_t total_d = real_t(chunks_z) * chunk_world_size;

	chunks.resize(needed);
	for (int cz = 0; cz < chunks_z; cz++) {
		for (int cx = 0; cx < chunks_x; cx++) {
			int idx = cz * chunks_x + cx;
			TerrainChunk &c = chunks[idx];
			c.cx = cx;
			c.cz = cz;
			c.dirty_mesh = true;
			c.dirty_collision = true;
			c.center_local = Vector3(
					-total_w * real_t(0.5) + (real_t(cx) + real_t(0.5)) * chunk_world_size,
					real_t(0.0),
					-total_d * real_t(0.5) + (real_t(cz) + real_t(0.5)) * chunk_world_size);

			MeshInstance3D *mi = memnew(MeshInstance3D);
			mi->set_name(vformat("_TerrainChunk_%d_%d", cx, cz));
			mi->set_material_override(terrain_material);
			add_child(mi);
			c.mesh_instance = mi;

			if (collision_enabled) {
				StaticBody3D *sb = memnew(StaticBody3D);
				sb->set_name(vformat("_TerrainCollider_%d_%d", cx, cz));
				sb->set_collision_layer(collision_layer);
				sb->set_collision_mask(collision_mask);
				sb->set_position(c.center_local);
				add_child(sb);

				CollisionShape3D *cs = memnew(CollisionShape3D);
				cs->set_name("Shape");
				sb->add_child(cs);

				c.static_body = sb;
				c.collision_shape = cs;
			}
		}
	}
}

float HybridTerrain3D::_sample_height_grid(int p_gx, int p_gz) const {
	int x = CLAMP(p_gx, 0, grid_w - 1);
	int z = CLAMP(p_gz, 0, grid_d - 1);
	return heights[_grid_index(x, z)];
}

Vector3 HybridTerrain3D::_compute_normal_grid(int p_gx, int p_gz) const {
	float cell_step = float(chunk_world_size) / float(chunk_resolution - 1);
	float hl = _sample_height_grid(p_gx - 1, p_gz);
	float hr = _sample_height_grid(p_gx + 1, p_gz);
	float hd = _sample_height_grid(p_gx, p_gz - 1);
	float hu = _sample_height_grid(p_gx, p_gz + 1);
	Vector3 n(hl - hr, 2.0f * cell_step, hd - hu);
	return n.normalized();
}

Ref<ArrayMesh> HybridTerrain3D::_build_chunk_lod_mesh(int p_cx, int p_cz, int p_lod) const {
	int step_verts = chunk_resolution - 1;
	int stride = 1 << CLAMP(p_lod, 0, LOD_COUNT - 1);
	while (stride > 1 && (step_verts % stride != 0)) {
		stride >>= 1;
	}
	int side = step_verts / stride + 1;
	int gx0 = p_cx * step_verts;
	int gz0 = p_cz * step_verts;

	real_t total_w = real_t(chunks_x) * chunk_world_size;
	real_t total_d = real_t(chunks_z) * chunk_world_size;
	real_t cell_step = chunk_world_size / real_t(step_verts);

	PackedVector3Array verts;
	PackedVector3Array norms;
	PackedVector2Array uvs;
	PackedInt32Array indices;

	verts.resize(side * side);
	norms.resize(side * side);
	uvs.resize(side * side);

	for (int lz = 0; lz < side; lz++) {
		int gz = gz0 + lz * stride;
		real_t wz = -total_d * real_t(0.5) + real_t(gz) * cell_step;
		float v_coord = float(gz) / float(MAX(1, grid_d - 1));
		for (int lx = 0; lx < side; lx++) {
			int gx = gx0 + lx * stride;
			real_t wx = -total_w * real_t(0.5) + real_t(gx) * cell_step;
			float u_coord = float(gx) / float(MAX(1, grid_w - 1));
			float hy = _sample_height_grid(gx, gz);
			int vi = lz * side + lx;
			verts.set(vi, Vector3(wx, real_t(hy), wz));
			norms.set(vi, _compute_normal_grid(gx, gz));
			uvs.set(vi, Vector2(u_coord, v_coord));
		}
	}

	indices.resize((side - 1) * (side - 1) * 6);
	int idx_write = 0;
	for (int lz = 0; lz < side - 1; lz++) {
		for (int lx = 0; lx < side - 1; lx++) {
			int gx = gx0 + lx * stride;
			int gz = gz0 + lz * stride;
			// Skip triangles if any corner is flagged as a cave/tunnel hole.
			if (holes[_grid_index(gx, gz)] || holes[_grid_index(MIN(gx + stride, grid_w - 1), gz)] ||
					holes[_grid_index(gx, MIN(gz + stride, grid_d - 1))] ||
					holes[_grid_index(MIN(gx + stride, grid_w - 1), MIN(gz + stride, grid_d - 1))]) {
				continue;
			}
			int i00 = lz * side + lx;
			int i10 = i00 + 1;
			int i01 = (lz + 1) * side + lx;
			int i11 = i01 + 1;

			indices.set(idx_write++, i00);
			indices.set(idx_write++, i10);
			indices.set(idx_write++, i01);

			indices.set(idx_write++, i10);
			indices.set(idx_write++, i11);
			indices.set(idx_write++, i01);
		}
	}
	indices.resize(idx_write);

	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	if (idx_write > 0) {
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = verts;
		arrays[Mesh::ARRAY_NORMAL] = norms;
		arrays[Mesh::ARRAY_TEX_UV] = uvs;
		arrays[Mesh::ARRAY_INDEX] = indices;
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	}
	return mesh;
}

void HybridTerrain3D::_rebuild_chunk(TerrainChunk &r_chunk) {
	if (r_chunk.dirty_mesh) {
		for (int lod = 0; lod < LOD_COUNT; lod++) {
			r_chunk.lod_meshes[lod] = _build_chunk_lod_mesh(r_chunk.cx, r_chunk.cz, lod);
		}
		if (r_chunk.mesh_instance) {
			r_chunk.mesh_instance->set_mesh(r_chunk.lod_meshes[CLAMP(r_chunk.current_lod, 0, LOD_COUNT - 1)]);
		}
		r_chunk.dirty_mesh = false;
	}

	if (r_chunk.dirty_collision && collision_enabled && r_chunk.collision_shape) {
		int step_verts = chunk_resolution - 1;
		int gx0 = r_chunk.cx * step_verts;
		int gz0 = r_chunk.cz * step_verts;
		real_t cell_step = chunk_world_size / real_t(step_verts);

		Vector<real_t> hdata;
		hdata.resize(chunk_resolution * chunk_resolution);
		for (int lz = 0; lz < chunk_resolution; lz++) {
			for (int lx = 0; lx < chunk_resolution; lx++) {
				int gx = gx0 + lx;
				int gz = gz0 + lz;
				float h = holes[_grid_index(gx, gz)] ? -10000.0f : _sample_height_grid(gx, gz);
				hdata.write[lz * chunk_resolution + lx] = real_t(h);
			}
		}

		if (r_chunk.heightmap_shape.is_null()) {
			r_chunk.heightmap_shape.instantiate();
		}
		r_chunk.heightmap_shape->set_map_width(chunk_resolution);
		r_chunk.heightmap_shape->set_map_depth(chunk_resolution);
		r_chunk.heightmap_shape->set_map_data(hdata);

		r_chunk.collision_shape->set_shape(r_chunk.heightmap_shape);
		r_chunk.collision_shape->set_scale(Vector3(cell_step, real_t(1.0), cell_step));
		r_chunk.dirty_collision = false;
	}
}

void HybridTerrain3D::_update_chunk_lods() {
	if (!is_inside_tree() || chunks.is_empty()) {
		return;
	}
	Viewport *vp = get_viewport();
	Camera3D *cam = vp ? vp->get_camera_3d() : nullptr;
	if (!cam) {
		return;
	}
	Vector3 cam_local = to_local(cam->get_global_position());
	for (uint32_t i = 0; i < chunks.size(); i++) {
		TerrainChunk &c = chunks[i];
		float dist = float(cam_local.distance_to(c.center_local));
		int desired_lod = (dist > lod2_distance) ? 2 : ((dist > lod1_distance) ? 1 : 0);
		if (desired_lod != c.current_lod) {
			c.current_lod = desired_lod;
			if (c.mesh_instance && c.lod_meshes[desired_lod].is_valid()) {
				c.mesh_instance->set_mesh(c.lod_meshes[desired_lod]);
			}
		}
	}
}

void HybridTerrain3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			add_to_group(SNAME("hybrid_floating_origin_listeners"));
			if (!initialized) {
				_allocate_grid();
				initialized = true;
			}
			_ensure_chunk_nodes();
			rebuild_dirty_chunks();
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			_update_chunk_lods();
		} break;
	}
}

void HybridTerrain3D::_on_floating_origin_shifted(const Vector3 &p_delta) {
	// Geometry & colliders are children of HybridTerrain3D and shift cleanly with it; keep uniform in sync.
	if (terrain_material.is_valid()) {
		Vector2 prev = terrain_material->get_shader_parameter("u_world_origin_xz");
		terrain_material->set_shader_parameter("u_world_origin_xz", prev - Vector2(float(p_delta.x), float(p_delta.z)));
	}
}

Vector2 HybridTerrain3D::_world_to_grid_f(const Vector3 &p_world_pos) const {
	Vector3 local = is_inside_tree() ? to_local(p_world_pos) : p_world_pos;
	real_t total_w = real_t(chunks_x) * chunk_world_size;
	real_t total_d = real_t(chunks_z) * chunk_world_size;
	real_t cell_step = chunk_world_size / real_t(chunk_resolution - 1);
	float gx = float((local.x + total_w * real_t(0.5)) / cell_step);
	float gz = float((local.z + total_d * real_t(0.5)) / cell_step);
	return Vector2(gx, gz);
}

void HybridTerrain3D::_mark_chunks_dirty_in_grid_rect(int p_min_x, int p_min_z, int p_max_x, int p_max_z) {
	int step_verts = chunk_resolution - 1;
	int cmin_x = CLAMP((p_min_x - 1) / step_verts, 0, chunks_x - 1);
	int cmax_x = CLAMP((p_max_x + 1) / step_verts, 0, chunks_x - 1);
	int cmin_z = CLAMP((p_min_z - 1) / step_verts, 0, chunks_z - 1);
	int cmax_z = CLAMP((p_max_z + 1) / step_verts, 0, chunks_z - 1);
	for (int cz = cmin_z; cz <= cmax_z; cz++) {
		for (int cx = cmin_x; cx <= cmax_x; cx++) {
			int idx = cz * chunks_x + cx;
			if (idx >= 0 && idx < int(chunks.size())) {
				chunks[idx].dirty_mesh = true;
				chunks[idx].dirty_collision = true;
			}
		}
	}
}

void HybridTerrain3D::generate_procedural_terrain(int p_seed, float p_amplitude, float p_frequency) {
	if (!initialized || grid_w <= 0) {
		_allocate_grid();
		initialized = true;
	}
	real_t total_w = real_t(chunks_x) * chunk_world_size;
	real_t total_d = real_t(chunks_z) * chunk_world_size;
	real_t cell_step = chunk_world_size / real_t(chunk_resolution - 1);

	for (int gz = 0; gz < grid_d; gz++) {
		float wz = float(-total_d * real_t(0.5) + real_t(gz) * cell_step);
		for (int gx = 0; gx < grid_w; gx++) {
			float wx = float(-total_w * real_t(0.5) + real_t(gx) * cell_step);
			float n = hybrid_terrain_detail::fbm_noise(wx * p_frequency, wz * p_frequency, p_seed);
			float ridge = 1.0f - Math::abs(hybrid_terrain_detail::value_noise(wx * p_frequency * 0.55f, wz * p_frequency * 0.55f, p_seed + 101) * 2.0f - 1.0f);
			float h = (n * 0.72f + ridge * ridge * 0.28f - 0.35f) * p_amplitude;
			int idx = _grid_index(gx, gz);
			heights.write[idx] = h;
			holes.write[idx] = 0;

			// Auto-paint elevation layers: 3=sand low, 0=grass mid, 1=dirt transition, 6=snow high peaks.
			uint8_t *s0 = splat_weights[0].ptrw();
			uint8_t *s1 = splat_weights[1].ptrw();
			float w_grass = 0.0f;
			float w_dirt = 0.0f;
			float w_rock = 0.0f;
			float w_sand = 0.0f;
			float w_snow = 0.0f;

			if (h < -p_amplitude * 0.05f) {
				w_sand = 0.85f;
				w_dirt = 0.15f;
			} else if (h < p_amplitude * 0.36f) {
				w_grass = 0.82f;
				w_dirt = 0.18f;
			} else if (h < p_amplitude * 0.55f) {
				w_dirt = 0.45f;
				w_rock = 0.40f;
				w_grass = 0.15f;
			} else {
				w_snow = 0.75f;
				w_rock = 0.25f;
			}

			s0[idx * 4 + 0] = uint8_t(CLAMP(w_grass * 255.0f, 0.0f, 255.0f));
			s0[idx * 4 + 1] = uint8_t(CLAMP(w_dirt * 255.0f, 0.0f, 255.0f));
			s0[idx * 4 + 2] = uint8_t(CLAMP(w_rock * 255.0f, 0.0f, 255.0f));
			s0[idx * 4 + 3] = uint8_t(CLAMP(w_sand * 255.0f, 0.0f, 255.0f));
			s1[idx * 4 + 2] = uint8_t(CLAMP(w_snow * 255.0f, 0.0f, 255.0f)); // Layer 6 = Alpine Snow.
		}
	}

	splat_dirty = true;
	rebuild_all_chunks();
}

void HybridTerrain3D::import_heightmap_image(const Ref<Image> &p_image, float p_height_scale) {
	ERR_FAIL_COND_MSG(p_image.is_null() || p_image->is_empty(), "HybridTerrain3D: heightmap image is null or empty.");
	if (!initialized || grid_w <= 0) {
		_allocate_grid();
		initialized = true;
	}
	height_scale = real_t(p_height_scale);
	int iw = p_image->get_width();
	int ih = p_image->get_height();
	for (int gz = 0; gz < grid_d; gz++) {
		int py = CLAMP(int(float(gz) / float(MAX(1, grid_d - 1)) * float(ih - 1)), 0, ih - 1);
		for (int gx = 0; gx < grid_w; gx++) {
			int px = CLAMP(int(float(gx) / float(MAX(1, grid_w - 1)) * float(iw - 1)), 0, iw - 1);
			Color c = p_image->get_pixel(px, py);
			heights.write[_grid_index(gx, gz)] = c.r * p_height_scale;
		}
	}
	rebuild_all_chunks();
}

void HybridTerrain3D::sculpt_raise_lower(const Vector3 &p_world_pos, float p_radius, float p_strength, float p_falloff) {
	if (!initialized || p_radius <= 0.01f) {
		return;
	}
	Vector2 gf = _world_to_grid_f(p_world_pos);
	float cell_step = float(chunk_world_size) / float(chunk_resolution - 1);
	float r_cells = p_radius / cell_step;
	int min_x = CLAMP(int(Math::floor(gf.x - r_cells)), 0, grid_w - 1);
	int max_x = CLAMP(int(Math::ceil(gf.x + r_cells)), 0, grid_w - 1);
	int min_z = CLAMP(int(Math::floor(gf.y - r_cells)), 0, grid_d - 1);
	int max_z = CLAMP(int(Math::ceil(gf.y + r_cells)), 0, grid_d - 1);

	for (int gz = min_z; gz <= max_z; gz++) {
		for (int gx = min_x; gx <= max_x; gx++) {
			float d = Vector2(float(gx) - gf.x, float(gz) - gf.y).length() / r_cells;
			if (d >= 1.0f) {
				continue;
			}
			float t = 1.0f - d;
			float w = Math::pow(t, MAX(0.25f, 1.0f + p_falloff * 2.0f));
			heights.write[_grid_index(gx, gz)] += p_strength * w;
		}
	}
	_mark_chunks_dirty_in_grid_rect(min_x, min_z, max_x, max_z);
}

void HybridTerrain3D::sculpt_smooth(const Vector3 &p_world_pos, float p_radius, float p_strength) {
	if (!initialized || p_radius <= 0.01f) {
		return;
	}
	Vector2 gf = _world_to_grid_f(p_world_pos);
	float cell_step = float(chunk_world_size) / float(chunk_resolution - 1);
	float r_cells = p_radius / cell_step;
	int min_x = CLAMP(int(Math::floor(gf.x - r_cells)), 1, grid_w - 2);
	int max_x = CLAMP(int(Math::ceil(gf.x + r_cells)), 1, grid_w - 2);
	int min_z = CLAMP(int(Math::floor(gf.y - r_cells)), 1, grid_d - 2);
	int max_z = CLAMP(int(Math::ceil(gf.y + r_cells)), 1, grid_d - 2);

	Vector<float> copy = heights;
	float str = CLAMP(p_strength, 0.0f, 1.0f);
	for (int gz = min_z; gz <= max_z; gz++) {
		for (int gx = min_x; gx <= max_x; gx++) {
			float d = Vector2(float(gx) - gf.x, float(gz) - gf.y).length() / r_cells;
			if (d >= 1.0f) {
				continue;
			}
			float avg = (copy[_grid_index(gx - 1, gz)] + copy[_grid_index(gx + 1, gz)] +
								copy[_grid_index(gx, gz - 1)] + copy[_grid_index(gx, gz + 1)] +
								copy[_grid_index(gx, gz)]) *
					0.2f;
			int idx = _grid_index(gx, gz);
			heights.write[idx] = Math::lerp(copy[idx], avg, str * (1.0f - d));
		}
	}
	_mark_chunks_dirty_in_grid_rect(min_x, min_z, max_x, max_z);
}

void HybridTerrain3D::sculpt_flatten(const Vector3 &p_world_pos, float p_radius, float p_target_height, float p_strength) {
	if (!initialized || p_radius <= 0.01f) {
		return;
	}
	Vector2 gf = _world_to_grid_f(p_world_pos);
	float cell_step = float(chunk_world_size) / float(chunk_resolution - 1);
	float r_cells = p_radius / cell_step;
	int min_x = CLAMP(int(Math::floor(gf.x - r_cells)), 0, grid_w - 1);
	int max_x = CLAMP(int(Math::ceil(gf.x + r_cells)), 0, grid_w - 1);
	int min_z = CLAMP(int(Math::floor(gf.y - r_cells)), 0, grid_d - 1);
	int max_z = CLAMP(int(Math::ceil(gf.y + r_cells)), 0, grid_d - 1);
	float str = CLAMP(p_strength, 0.0f, 1.0f);

	for (int gz = min_z; gz <= max_z; gz++) {
		for (int gx = min_x; gx <= max_x; gx++) {
			float d = Vector2(float(gx) - gf.x, float(gz) - gf.y).length() / r_cells;
			if (d >= 1.0f) {
				continue;
			}
			float w = (1.0f - d * d) * str;
			int idx = _grid_index(gx, gz);
			heights.write[idx] = Math::lerp(heights[idx], p_target_height, w);
		}
	}
	_mark_chunks_dirty_in_grid_rect(min_x, min_z, max_x, max_z);
}

void HybridTerrain3D::paint_layer(const Vector3 &p_world_pos, float p_radius, int p_layer_index, float p_strength) {
	if (!initialized || p_radius <= 0.01f) {
		return;
	}
	int layer = CLAMP(p_layer_index, 0, MAX_LAYERS - 1);
	Vector2 gf = _world_to_grid_f(p_world_pos);
	float cell_step = float(chunk_world_size) / float(chunk_resolution - 1);
	float r_cells = p_radius / cell_step;
	int min_x = CLAMP(int(Math::floor(gf.x - r_cells)), 0, grid_w - 1);
	int max_x = CLAMP(int(Math::ceil(gf.x + r_cells)), 0, grid_w - 1);
	int min_z = CLAMP(int(Math::floor(gf.y - r_cells)), 0, grid_d - 1);
	int max_z = CLAMP(int(Math::ceil(gf.y + r_cells)), 0, grid_d - 1);
	float str = CLAMP(p_strength, 0.0f, 1.0f);

	for (int gz = min_z; gz <= max_z; gz++) {
		for (int gx = min_x; gx <= max_x; gx++) {
			float d = Vector2(float(gx) - gf.x, float(gz) - gf.y).length() / r_cells;
			if (d >= 1.0f) {
				continue;
			}
			float alpha = (1.0f - d) * str;
			int idx = _grid_index(gx, gz);
			for (int s = 0; s < 4; s++) {
				uint8_t *wptr = splat_weights[s].ptrw();
				for (int c = 0; c < 4; c++) {
					int li = s * 4 + c;
					float cur = float(wptr[idx * 4 + c]) / 255.0f;
					float next = (li == layer) ? Math::lerp(cur, 1.0f, alpha) : cur * (1.0f - alpha);
					wptr[idx * 4 + c] = uint8_t(CLAMP(next * 255.0f, 0.0f, 255.0f));
				}
			}
		}
	}
	splat_dirty = true;
}

void HybridTerrain3D::set_hole(const Vector3 &p_world_pos, float p_radius, bool p_is_hole) {
	if (!initialized || p_radius <= 0.01f) {
		return;
	}
	Vector2 gf = _world_to_grid_f(p_world_pos);
	float cell_step = float(chunk_world_size) / float(chunk_resolution - 1);
	float r_cells = p_radius / cell_step;
	int min_x = CLAMP(int(Math::floor(gf.x - r_cells)), 0, grid_w - 1);
	int max_x = CLAMP(int(Math::ceil(gf.x + r_cells)), 0, grid_w - 1);
	int min_z = CLAMP(int(Math::floor(gf.y - r_cells)), 0, grid_d - 1);
	int max_z = CLAMP(int(Math::ceil(gf.y + r_cells)), 0, grid_d - 1);

	for (int gz = min_z; gz <= max_z; gz++) {
		for (int gx = min_x; gx <= max_x; gx++) {
			float d = Vector2(float(gx) - gf.x, float(gz) - gf.y).length();
			if (d <= r_cells) {
				holes.write[_grid_index(gx, gz)] = p_is_hole ? 1 : 0;
			}
		}
	}
	_mark_chunks_dirty_in_grid_rect(min_x, min_z, max_x, max_z);
}

float HybridTerrain3D::get_height_at(const Vector3 &p_world_pos) const {
	if (!initialized || grid_w <= 1 || grid_d <= 1) {
		return 0.0f;
	}
	Vector2 gf = _world_to_grid_f(p_world_pos);
	float gx = CLAMP(gf.x, 0.0f, float(grid_w - 1));
	float gz = CLAMP(gf.y, 0.0f, float(grid_d - 1));
	int x0 = int(Math::floor(gx));
	int z0 = int(Math::floor(gz));
	int x1 = MIN(x0 + 1, grid_w - 1);
	int z1 = MIN(z0 + 1, grid_d - 1);
	float tx = gx - float(x0);
	float tz = gz - float(z0);

	float h00 = _sample_height_grid(x0, z0);
	float h10 = _sample_height_grid(x1, z0);
	float h01 = _sample_height_grid(x0, z1);
	float h11 = _sample_height_grid(x1, z1);

	float h_local = Math::lerp(Math::lerp(h00, h10, tx), Math::lerp(h01, h11, tx), tz);
	return float(is_inside_tree() ? get_global_position().y : get_position().y) + h_local;
}

Vector3 HybridTerrain3D::get_normal_at(const Vector3 &p_world_pos) const {
	if (!initialized || grid_w <= 1 || grid_d <= 1) {
		return Vector3(0, 1, 0);
	}
	Vector2 gf = _world_to_grid_f(p_world_pos);
	int gx = CLAMP(int(Math::round(gf.x)), 0, grid_w - 1);
	int gz = CLAMP(int(Math::round(gf.y)), 0, grid_d - 1);
	return _compute_normal_grid(gx, gz);
}

bool HybridTerrain3D::is_hole_at(const Vector3 &p_world_pos) const {
	if (!initialized || grid_w <= 1 || grid_d <= 1) {
		return false;
	}
	Vector2 gf = _world_to_grid_f(p_world_pos);
	int gx = CLAMP(int(Math::round(gf.x)), 0, grid_w - 1);
	int gz = CLAMP(int(Math::round(gf.y)), 0, grid_d - 1);
	return holes[_grid_index(gx, gz)] != 0;
}

AABB HybridTerrain3D::get_world_bounds() const {
	real_t w = real_t(chunks_x) * chunk_world_size;
	real_t d = real_t(chunks_z) * chunk_world_size;
	Vector3 origin = is_inside_tree() ? get_global_position() : get_position();
	return AABB(origin + Vector3(-w * real_t(0.5), -height_scale, -d * real_t(0.5)), Vector3(w, height_scale * real_t(2.0), d));
}

void HybridTerrain3D::rebuild_dirty_chunks() {
	if (!initialized) {
		_allocate_grid();
		initialized = true;
	}
	_ensure_shader_and_material();
	_upload_splat_textures();
	if (is_inside_tree()) {
		_ensure_chunk_nodes();
		for (uint32_t i = 0; i < chunks.size(); i++) {
			if (chunks[i].dirty_mesh || chunks[i].dirty_collision) {
				_rebuild_chunk(chunks[i]);
			}
		}
	}
}

void HybridTerrain3D::rebuild_all_chunks() {
	for (uint32_t i = 0; i < chunks.size(); i++) {
		chunks[i].dirty_mesh = true;
		chunks[i].dirty_collision = true;
	}
	splat_dirty = true;
	rebuild_dirty_chunks();
}

void HybridTerrain3D::set_chunks_x(int p_count) {
	int v = CLAMP(p_count, 1, 32);
	if (v == chunks_x) {
		return;
	}
	chunks_x = v;
	initialized = false;
	if (is_inside_tree()) {
		_allocate_grid();
		initialized = true;
		_clear_chunk_nodes();
		rebuild_all_chunks();
	}
}

void HybridTerrain3D::set_chunks_z(int p_count) {
	int v = CLAMP(p_count, 1, 32);
	if (v == chunks_z) {
		return;
	}
	chunks_z = v;
	initialized = false;
	if (is_inside_tree()) {
		_allocate_grid();
		initialized = true;
		_clear_chunk_nodes();
		rebuild_all_chunks();
	}
}

void HybridTerrain3D::set_chunk_world_size(real_t p_size) {
	chunk_world_size = MAX(real_t(8.0), p_size);
	if (is_inside_tree()) {
		_clear_chunk_nodes();
		rebuild_all_chunks();
	}
}

void HybridTerrain3D::set_chunk_resolution(int p_res) {
	int v = CLAMP(p_res, 9, 129);
	if (v % 2 == 0) {
		v += 1;
	}
	if (v == chunk_resolution) {
		return;
	}
	chunk_resolution = v;
	initialized = false;
	if (is_inside_tree()) {
		_allocate_grid();
		initialized = true;
		_clear_chunk_nodes();
		rebuild_all_chunks();
	}
}

void HybridTerrain3D::set_height_scale(real_t p_scale) { height_scale = MAX(real_t(1.0), p_scale); }
void HybridTerrain3D::set_collision_enabled(bool p_enabled) { collision_enabled = p_enabled; }
void HybridTerrain3D::set_collision_layer(uint32_t p_layer) { collision_layer = p_layer; }
void HybridTerrain3D::set_collision_mask(uint32_t p_mask) { collision_mask = p_mask; }
void HybridTerrain3D::set_lod1_distance(float p_dist) { lod1_distance = MAX(16.0f, p_dist); }
void HybridTerrain3D::set_lod2_distance(float p_dist) { lod2_distance = MAX(lod1_distance + 16.0f, p_dist); }

void HybridTerrain3D::set_wetness(float p_wetness) {
	wetness = CLAMP(p_wetness, 0.0f, 1.0f);
	if (terrain_material.is_valid()) {
		terrain_material->set_shader_parameter("u_wetness", wetness);
	}
}

void HybridTerrain3D::set_snow_amount(float p_snow) {
	snow_amount = CLAMP(p_snow, 0.0f, 1.0f);
	if (terrain_material.is_valid()) {
		terrain_material->set_shader_parameter("u_snow_amount", snow_amount);
	}
}

void HybridTerrain3D::set_uv_scale(float p_scale) {
	uv_scale = MAX(0.005f, p_scale);
	if (terrain_material.is_valid()) {
		terrain_material->set_shader_parameter("u_uv_scale", uv_scale);
	}
}

void HybridTerrain3D::set_layer_color(int p_layer, const Color &p_color) {
	ERR_FAIL_INDEX(p_layer, MAX_LAYERS);
	layer_colors[p_layer] = p_color;
	_sync_material_uniforms();
}

Color HybridTerrain3D::get_layer_color(int p_layer) const {
	ERR_FAIL_INDEX_V(p_layer, MAX_LAYERS, Color());
	return layer_colors[p_layer];
}

void HybridTerrain3D::set_layer_roughness(int p_layer, float p_roughness) {
	ERR_FAIL_INDEX(p_layer, MAX_LAYERS);
	layer_roughness[p_layer] = CLAMP(p_roughness, 0.05f, 1.0f);
	_sync_material_uniforms();
}

float HybridTerrain3D::get_layer_roughness(int p_layer) const {
	ERR_FAIL_INDEX_V(p_layer, MAX_LAYERS, 0.85f);
	return layer_roughness[p_layer];
}

void HybridTerrain3D::set_layer_texture(int p_layer, const Ref<Texture2D> &p_texture) {
	ERR_FAIL_INDEX(p_layer, MAX_LAYERS);
	layer_textures[p_layer] = p_texture;
	layer_textures_dirty = true;
}

Ref<Texture2D> HybridTerrain3D::get_layer_texture(int p_layer) const {
	ERR_FAIL_INDEX_V(p_layer, MAX_LAYERS, Ref<Texture2D>());
	return layer_textures[p_layer];
}

// ======================== T011 GPU Clipmap with Geomorphing ========================

static const char *HYBRID_CLIPMAP_SHADER_CODE = R"GODOT(
shader_type spatial;
render_mode cull_back, diffuse_burley, specular_schlick_ggx;

uniform sampler2D u_heightmap : filter_linear, repeat_disable;
uniform vec2 u_world_size_xz = vec2(256.0, 256.0);
uniform float u_geomorph_blend = 0.25;
uniform float u_ring_scale = 1.0;
uniform float u_ring_outer = 128.0;
uniform vec4 u_grass_color : source_color = vec4(0.24, 0.48, 0.19, 1.0);
uniform vec4 u_rock_color : source_color = vec4(0.42, 0.40, 0.37, 1.0);
uniform vec4 u_snow_color : source_color = vec4(0.92, 0.94, 0.97, 1.0);

varying vec3 v_wpos;
varying vec3 v_wnorm;

float sample_h(vec2 xz) {
	vec2 uv = clamp((xz + u_world_size_xz * 0.5) / max(u_world_size_xz, vec2(1.0)), vec2(0.0), vec2(1.0));
	return textureLod(u_heightmap, uv, 0.0).r;
}

void vertex() {
	vec3 wp = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	// Geomorph factor smoothly blends fine vertex height with coarse neighbor average near ring outer edge.
	float dist_edge = max(abs(wp.x), abs(wp.z)) / max(1.0, u_ring_outer);
	float morph = smoothstep(1.0 - u_geomorph_blend, 1.0, dist_edge);
	float h_fine = sample_h(wp.xz);
	float h_coarse = 0.5 * (sample_h(wp.xz + vec2(u_ring_scale, 0.0)) + sample_h(wp.xz - vec2(u_ring_scale, 0.0)));
	float h = mix(h_fine, h_coarse, morph);
	VERTEX.y = h;
	wp.y = h;

	float eps = max(1.0, u_ring_scale);
	float hl = sample_h(wp.xz - vec2(eps, 0.0));
	float hr = sample_h(wp.xz + vec2(eps, 0.0));
	float hd = sample_h(wp.xz - vec2(0.0, eps));
	float hu = sample_h(wp.xz + vec2(0.0, eps));
	vec3 n = normalize(vec3(hl - hr, 2.0 * eps, hd - hu));
	NORMAL = n;
	v_wpos = wp;
	v_wnorm = n;
}

void fragment() {
	float slope = 1.0 - clamp(v_wnorm.y, 0.0, 1.0);
	vec3 col = mix(u_grass_color.rgb, u_rock_color.rgb, smoothstep(0.22, 0.55, slope));
	col = mix(col, u_snow_color.rgb, smoothstep(22.0, 38.0, v_wpos.y));
	ALBEDO = col;
	ROUGHNESS = 0.85;
}
)GODOT";

void HybridTerrain3D::_clear_clipmap_nodes() {
	for (uint32_t i = 0; i < clipmap_ring_nodes.size(); i++) {
		if (clipmap_ring_nodes[i]) {
			if (clipmap_ring_nodes[i]->get_parent() == this) {
				remove_child(clipmap_ring_nodes[i]);
			}
			memdelete(clipmap_ring_nodes[i]);
		}
	}
	clipmap_ring_nodes.clear();
	clipmap_total_vertices = 0;
}

void HybridTerrain3D::_upload_gpu_heightmap() {
	if (grid_w <= 0 || grid_d <= 0 || heights.is_empty()) {
		_allocate_grid();
	}
	Ref<Image> hm = Image::create_empty(grid_w, grid_d, false, Image::FORMAT_RF);
	for (int z = 0; z < grid_d; z++) {
		for (int x = 0; x < grid_w; x++) {
			float h = heights[_grid_index(x, z)];
			hm->set_pixel(x, z, Color(h, 0.0f, 0.0f, 1.0f));
		}
	}
	gpu_heightmap_texture = ImageTexture::create_from_image(hm);
}

void HybridTerrain3D::set_clipmap_enabled(bool p_enabled) {
	clipmap_enabled = p_enabled;
	if (clipmap_enabled) {
		rebuild_clipmap_rings();
	} else {
		_clear_clipmap_nodes();
	}
}

void HybridTerrain3D::set_clipmap_rings(int p_rings) {
	clipmap_rings = CLAMP(p_rings, 2, 6);
	if (clipmap_enabled) {
		rebuild_clipmap_rings();
	}
}

void HybridTerrain3D::rebuild_clipmap_rings() {
	_clear_clipmap_nodes();
	_upload_gpu_heightmap();

	if (clipmap_shader.is_null()) {
		clipmap_shader.instantiate();
		clipmap_shader->set_code(String::utf8(HYBRID_CLIPMAP_SHADER_CODE));
	}
	if (clipmap_material.is_null()) {
		clipmap_material.instantiate();
		clipmap_material->set_shader(clipmap_shader);
	}
	float world_w = float(chunks_x) * float(chunk_world_size);
	float world_d = float(chunks_z) * float(chunk_world_size);
	clipmap_material->set_shader_parameter(SNAME("u_heightmap"), gpu_heightmap_texture);
	clipmap_material->set_shader_parameter(SNAME("u_world_size_xz"), Vector2(world_w, world_d));
	clipmap_material->set_shader_parameter(SNAME("u_geomorph_blend"), geomorph_blend_width);

	// Hide standard chunk meshes while GPU clipmap rings are active so there is zero z-fighting.
	for (uint32_t i = 0; i < chunks.size(); i++) {
		if (chunks[i].mesh_instance) {
			chunks[i].mesh_instance->set_visible(false);
		}
	}

	const int ring_grid = 24; // 24x24 cells per concentric clipmap ring.
	const int half_n = ring_grid / 2;
	float base_step = MAX(1.0f, float(chunk_world_size) / 16.0f);

	for (int r = 0; r < clipmap_rings; r++) {
		float step = base_step * float(1 << r);
		int inner_hole = (r == 0) ? 0 : (half_n / 2);

		Ref<SurfaceTool> st;
		st.instantiate();
		st->begin(Mesh::PRIMITIVE_TRIANGLES);
		int vcount = 0;

		for (int gz = -half_n; gz < half_n; gz++) {
			for (int gx = -half_n; gx < half_n; gx++) {
				if (r > 0 && gx >= -inner_hole && gx < inner_hole && gz >= -inner_hole && gz < inner_hole) {
					continue; // Cut inner hollow covered by finer ring r-1.
				}
				float x0 = float(gx) * step;
				float z0 = float(gz) * step;
				float x1 = x0 + step;
				float z1 = z0 + step;
				Vector3 p00(x0, 0.0f, z0);
				Vector3 p10(x1, 0.0f, z0);
				Vector3 p01(x0, 0.0f, z1);
				Vector3 p11(x1, 0.0f, z1);
				st->set_normal(Vector3(0, 1, 0));
				st->add_vertex(p00);
				st->add_vertex(p10);
				st->add_vertex(p11);
				st->add_vertex(p00);
				st->add_vertex(p11);
				st->add_vertex(p01);
				vcount += 6;
			}
		}

		Ref<ArrayMesh> rmesh = st->commit();
		clipmap_total_vertices += vcount;

		Ref<ShaderMaterial> rmat = clipmap_material->duplicate();
		rmat->set_shader_parameter(SNAME("u_ring_scale"), step);
		rmat->set_shader_parameter(SNAME("u_ring_outer"), float(half_n) * step);

		MeshInstance3D *mi = memnew(MeshInstance3D);
		mi->set_name(vformat("_ClipmapRing_%d", r));
		mi->set_mesh(rmesh);
		mi->set_material_override(rmat);
		add_child(mi);
		clipmap_ring_nodes.push_back(mi);
	}
}

Dictionary HybridTerrain3D::get_clipmap_stats() const {
	Dictionary d;
	d["clipmap_enabled"] = clipmap_enabled;
	d["rings"] = int(clipmap_ring_nodes.size());
	d["vertex_count"] = clipmap_total_vertices;
	d["heightmap_size"] = Vector2i(grid_w, grid_d);
	d["geomorph_blend_width"] = geomorph_blend_width;
	return d;
}

// ======================== T013 Virtual Splatmap (64+ layers) ========================

void HybridTerrain3D::set_virtual_layer(int p_layer, const Color &p_color, float p_roughness) {
	ERR_FAIL_INDEX(p_layer, MAX_VIRTUAL_LAYERS);
	virtual_layer_colors[p_layer] = p_color;
	virtual_layer_roughness[p_layer] = CLAMP(p_roughness, 0.05f, 1.0f);
}

Color HybridTerrain3D::get_virtual_layer_color(int p_layer) const {
	ERR_FAIL_INDEX_V(p_layer, MAX_VIRTUAL_LAYERS, Color(0.5f, 0.5f, 0.5f, 1.0f));
	return virtual_layer_colors[p_layer];
}

Ref<ImageTexture> HybridTerrain3D::bake_virtual_splat_tile(int p_cx, int p_cz, int p_tile_res) {
	int res = CLAMP(p_tile_res, 16, 256);
	Ref<Image> tile = Image::create_empty(res, res, false, Image::FORMAT_RGBA8);
	int cell_verts = MAX(1, chunk_resolution - 1);
	for (int y = 0; y < res; y++) {
		for (int x = 0; x < res; x++) {
			int gx = CLAMP(p_cx * cell_verts + (x * cell_verts) / res, 0, MAX(0, grid_w - 1));
			int gz = CLAMP(p_cz * cell_verts + (y * cell_verts) / res, 0, MAX(0, grid_d - 1));
			float h = _sample_height_grid(gx, gz);
			Vector3 n = _compute_normal_grid(gx, gz);
			float slope = 1.0f - CLAMP(float(n.y), 0.0f, 1.0f);
			int layer_id = CLAMP(int(Math::abs(h) * 1.5f + slope * 32.0f) % MAX_VIRTUAL_LAYERS, 0, MAX_VIRTUAL_LAYERS - 1);
			Color c = virtual_layer_colors[layer_id];
			if (c.a <= 0.01f) {
				c = layer_colors[layer_id % MAX_LAYERS];
			}
			tile->set_pixel(x, y, Color(c.r, c.g, c.b, 1.0f));
		}
	}
	tile->generate_mipmaps();
	Ref<ImageTexture> tex = ImageTexture::create_from_image(tile);
	virtual_splat_cache[Vector2i(p_cx, p_cz)] = tex;
	return tex;
}

// ======================== T015/T016 Heightmap Export & Zstd Chunk Persistence ========================

PackedFloat32Array HybridTerrain3D::export_heights_array() const {
	PackedFloat32Array out;
	out.resize(heights.size());
	for (int i = 0; i < heights.size(); i++) {
		out.set(i, heights[i]);
	}
	return out;
}

void HybridTerrain3D::import_heights_array(const PackedFloat32Array &p_heights) {
	if (p_heights.size() != heights.size()) {
		return;
	}
	for (int i = 0; i < heights.size(); i++) {
		heights.write[i] = p_heights[i];
	}
	if (clipmap_enabled) {
		_upload_gpu_heightmap();
	}
}

Dictionary HybridTerrain3D::save_compressed_terrain_chunk(const String &p_path) const {
	Dictionary out;
	out["ok"] = false;
	if (heights.is_empty()) {
		return out;
	}
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	DirAccess::make_dir_recursive_absolute(abs.get_base_dir());

	int64_t raw_bytes = int64_t(heights.size()) * sizeof(float) + int64_t(holes.size());
	Vector<uint8_t> raw;
	raw.resize(int(raw_bytes));
	memcpy(raw.ptrw(), heights.ptr(), size_t(heights.size()) * sizeof(float));
	if (!holes.is_empty()) {
		memcpy(raw.ptrw() + size_t(heights.size()) * sizeof(float), holes.ptr(), size_t(holes.size()));
	}

	int64_t max_comp = Compression::get_max_compressed_buffer_size(raw_bytes, Compression::MODE_ZSTD);
	Vector<uint8_t> comp;
	comp.resize(int(max_comp));
	int64_t comp_len = Compression::compress(comp.ptrw(), raw.ptr(), raw_bytes, Compression::MODE_ZSTD);
	ERR_FAIL_COND_V(comp_len <= 0, out);

	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), out);
	f->store_32(0x43545948u); // "HYTC"
	f->store_32(uint32_t(grid_w));
	f->store_32(uint32_t(grid_d));
	f->store_32(uint32_t(raw_bytes));
	f->store_32(uint32_t(comp_len));
	f->store_buffer(comp.ptr(), uint64_t(comp_len));
	f->flush();

	out["ok"] = true;
	out["raw_bytes"] = raw_bytes;
	out["compressed_bytes"] = comp_len + 20;
	out["savings_pct"] = raw_bytes > 0 ? (1.0 - double(comp_len + 20) / double(raw_bytes)) * 100.0 : 0.0;
	return out;
}

bool HybridTerrain3D::load_compressed_terrain_chunk(const String &p_path) {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::READ);
	ERR_FAIL_COND_V(f.is_null() || f->get_length() < 20, false);
	if (f->get_32() != 0x43545948u) {
		return false;
	}
	int w = int(f->get_32());
	int d = int(f->get_32());
	uint32_t raw_len = f->get_32();
	uint32_t comp_len = f->get_32();
	if (w != grid_w || d != grid_d) {
		return false;
	}
	PackedByteArray comp = f->get_buffer(int64_t(comp_len));
	Vector<uint8_t> raw;
	raw.resize(int(raw_len));
	int64_t dec = Compression::decompress(raw.ptrw(), int64_t(raw_len), comp.ptr(), int64_t(comp.size()), Compression::MODE_ZSTD);
	ERR_FAIL_COND_V(dec != int64_t(raw_len), false);

	size_t hbytes = size_t(heights.size()) * sizeof(float);
	if (size_t(raw_len) < hbytes) {
		return false;
	}
	memcpy(heights.ptrw(), raw.ptr(), hbytes);
	if (size_t(raw_len) >= hbytes + size_t(holes.size()) && !holes.is_empty()) {
		memcpy(holes.ptrw(), raw.ptr() + hbytes, size_t(holes.size()));
	}
	rebuild_all_chunks();
	if (clipmap_enabled) {
		_upload_gpu_heightmap();
	}
	return true;
}

void HybridTerrain3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_chunks_x", "count"), &HybridTerrain3D::set_chunks_x);
	ClassDB::bind_method(D_METHOD("get_chunks_x"), &HybridTerrain3D::get_chunks_x);
	ClassDB::bind_method(D_METHOD("set_chunks_z", "count"), &HybridTerrain3D::set_chunks_z);
	ClassDB::bind_method(D_METHOD("get_chunks_z"), &HybridTerrain3D::get_chunks_z);
	ClassDB::bind_method(D_METHOD("set_chunk_world_size", "size"), &HybridTerrain3D::set_chunk_world_size);
	ClassDB::bind_method(D_METHOD("get_chunk_world_size"), &HybridTerrain3D::get_chunk_world_size);
	ClassDB::bind_method(D_METHOD("set_chunk_resolution", "resolution"), &HybridTerrain3D::set_chunk_resolution);
	ClassDB::bind_method(D_METHOD("get_chunk_resolution"), &HybridTerrain3D::get_chunk_resolution);
	ClassDB::bind_method(D_METHOD("set_height_scale", "scale"), &HybridTerrain3D::set_height_scale);
	ClassDB::bind_method(D_METHOD("get_height_scale"), &HybridTerrain3D::get_height_scale);
	ClassDB::bind_method(D_METHOD("set_collision_enabled", "enabled"), &HybridTerrain3D::set_collision_enabled);
	ClassDB::bind_method(D_METHOD("is_collision_enabled"), &HybridTerrain3D::is_collision_enabled);
	ClassDB::bind_method(D_METHOD("set_collision_layer", "layer"), &HybridTerrain3D::set_collision_layer);
	ClassDB::bind_method(D_METHOD("get_collision_layer"), &HybridTerrain3D::get_collision_layer);
	ClassDB::bind_method(D_METHOD("set_collision_mask", "mask"), &HybridTerrain3D::set_collision_mask);
	ClassDB::bind_method(D_METHOD("get_collision_mask"), &HybridTerrain3D::get_collision_mask);
	ClassDB::bind_method(D_METHOD("set_lod1_distance", "distance"), &HybridTerrain3D::set_lod1_distance);
	ClassDB::bind_method(D_METHOD("get_lod1_distance"), &HybridTerrain3D::get_lod1_distance);
	ClassDB::bind_method(D_METHOD("set_lod2_distance", "distance"), &HybridTerrain3D::set_lod2_distance);
	ClassDB::bind_method(D_METHOD("get_lod2_distance"), &HybridTerrain3D::get_lod2_distance);
	ClassDB::bind_method(D_METHOD("set_wetness", "wetness"), &HybridTerrain3D::set_wetness);
	ClassDB::bind_method(D_METHOD("get_wetness"), &HybridTerrain3D::get_wetness);
	ClassDB::bind_method(D_METHOD("set_snow_amount", "snow_amount"), &HybridTerrain3D::set_snow_amount);
	ClassDB::bind_method(D_METHOD("get_snow_amount"), &HybridTerrain3D::get_snow_amount);
	ClassDB::bind_method(D_METHOD("set_uv_scale", "scale"), &HybridTerrain3D::set_uv_scale);
	ClassDB::bind_method(D_METHOD("get_uv_scale"), &HybridTerrain3D::get_uv_scale);

	ClassDB::bind_method(D_METHOD("set_layer_color", "layer", "color"), &HybridTerrain3D::set_layer_color);
	ClassDB::bind_method(D_METHOD("get_layer_color", "layer"), &HybridTerrain3D::get_layer_color);
	ClassDB::bind_method(D_METHOD("set_layer_roughness", "layer", "roughness"), &HybridTerrain3D::set_layer_roughness);
	ClassDB::bind_method(D_METHOD("get_layer_roughness", "layer"), &HybridTerrain3D::get_layer_roughness);
	ClassDB::bind_method(D_METHOD("set_layer_texture", "layer", "texture"), &HybridTerrain3D::set_layer_texture);
	ClassDB::bind_method(D_METHOD("get_layer_texture", "layer"), &HybridTerrain3D::get_layer_texture);

	ClassDB::bind_method(D_METHOD("generate_procedural_terrain", "seed", "amplitude", "frequency"), &HybridTerrain3D::generate_procedural_terrain, DEFVAL(42), DEFVAL(26.0f), DEFVAL(0.012f));
	ClassDB::bind_method(D_METHOD("import_heightmap_image", "image", "height_scale"), &HybridTerrain3D::import_heightmap_image, DEFVAL(48.0f));

	ClassDB::bind_method(D_METHOD("sculpt_raise_lower", "world_pos", "radius", "strength", "falloff"), &HybridTerrain3D::sculpt_raise_lower, DEFVAL(0.5f));
	ClassDB::bind_method(D_METHOD("sculpt_smooth", "world_pos", "radius", "strength"), &HybridTerrain3D::sculpt_smooth, DEFVAL(0.5f));
	ClassDB::bind_method(D_METHOD("sculpt_flatten", "world_pos", "radius", "target_height", "strength"), &HybridTerrain3D::sculpt_flatten, DEFVAL(0.75f));
	ClassDB::bind_method(D_METHOD("paint_layer", "world_pos", "radius", "layer_index", "strength"), &HybridTerrain3D::paint_layer, DEFVAL(0.8f));
	ClassDB::bind_method(D_METHOD("set_hole", "world_pos", "radius", "is_hole"), &HybridTerrain3D::set_hole);

	ClassDB::bind_method(D_METHOD("get_height_at", "world_pos"), &HybridTerrain3D::get_height_at);
	ClassDB::bind_method(D_METHOD("get_normal_at", "world_pos"), &HybridTerrain3D::get_normal_at);
	ClassDB::bind_method(D_METHOD("is_hole_at", "world_pos"), &HybridTerrain3D::is_hole_at);
	ClassDB::bind_method(D_METHOD("get_world_bounds"), &HybridTerrain3D::get_world_bounds);
	ClassDB::bind_method(D_METHOD("get_chunk_count"), &HybridTerrain3D::get_chunk_count);
	ClassDB::bind_method(D_METHOD("get_terrain_material"), &HybridTerrain3D::get_terrain_material);
	ClassDB::bind_method(D_METHOD("rebuild_dirty_chunks"), &HybridTerrain3D::rebuild_dirty_chunks);
	ClassDB::bind_method(D_METHOD("rebuild_all_chunks"), &HybridTerrain3D::rebuild_all_chunks);
	ClassDB::bind_method(D_METHOD("set_clipmap_enabled", "enabled"), &HybridTerrain3D::set_clipmap_enabled);
	ClassDB::bind_method(D_METHOD("is_clipmap_enabled"), &HybridTerrain3D::is_clipmap_enabled);
	ClassDB::bind_method(D_METHOD("set_clipmap_rings", "rings"), &HybridTerrain3D::set_clipmap_rings);
	ClassDB::bind_method(D_METHOD("get_clipmap_rings"), &HybridTerrain3D::get_clipmap_rings);
	ClassDB::bind_method(D_METHOD("rebuild_clipmap_rings"), &HybridTerrain3D::rebuild_clipmap_rings);
	ClassDB::bind_method(D_METHOD("get_clipmap_stats"), &HybridTerrain3D::get_clipmap_stats);
	ClassDB::bind_method(D_METHOD("set_virtual_layer", "layer", "color", "roughness"), &HybridTerrain3D::set_virtual_layer, DEFVAL(0.8f));
	ClassDB::bind_method(D_METHOD("get_virtual_layer_color", "layer"), &HybridTerrain3D::get_virtual_layer_color);
	ClassDB::bind_method(D_METHOD("bake_virtual_splat_tile", "cx", "cz", "tile_res"), &HybridTerrain3D::bake_virtual_splat_tile, DEFVAL(64));
	ClassDB::bind_method(D_METHOD("get_virtual_splat_cache_count"), &HybridTerrain3D::get_virtual_splat_cache_count);
	ClassDB::bind_method(D_METHOD("get_grid_dimensions"), &HybridTerrain3D::get_grid_dimensions);
	ClassDB::bind_method(D_METHOD("export_heights_array"), &HybridTerrain3D::export_heights_array);
	ClassDB::bind_method(D_METHOD("import_heights_array", "heights"), &HybridTerrain3D::import_heights_array);
	ClassDB::bind_method(D_METHOD("save_compressed_terrain_chunk", "path"), &HybridTerrain3D::save_compressed_terrain_chunk);
	ClassDB::bind_method(D_METHOD("load_compressed_terrain_chunk", "path"), &HybridTerrain3D::load_compressed_terrain_chunk);
	ClassDB::bind_method(D_METHOD("_on_floating_origin_shifted", "delta"), &HybridTerrain3D::_on_floating_origin_shifted);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "clipmap_enabled"), "set_clipmap_enabled", "is_clipmap_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "clipmap_rings", PROPERTY_HINT_RANGE, "2,6,1"), "set_clipmap_rings", "get_clipmap_rings");

	ADD_PROPERTY(PropertyInfo(Variant::INT, "chunks_x", PROPERTY_HINT_RANGE, "1,32,1"), "set_chunks_x", "get_chunks_x");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "chunks_z", PROPERTY_HINT_RANGE, "1,32,1"), "set_chunks_z", "get_chunks_z");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "chunk_world_size", PROPERTY_HINT_RANGE, "8.0,512.0,8.0,suffix:m"), "set_chunk_world_size", "get_chunk_world_size");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "chunk_resolution", PROPERTY_HINT_RANGE, "9,129,2"), "set_chunk_resolution", "get_chunk_resolution");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "height_scale", PROPERTY_HINT_RANGE, "1.0,1024.0,1.0,suffix:m"), "set_height_scale", "get_height_scale");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "collision_enabled"), "set_collision_enabled", "is_collision_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "collision_layer", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_collision_layer", "get_collision_layer");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "collision_mask", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_collision_mask", "get_collision_mask");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "lod1_distance", PROPERTY_HINT_RANGE, "16.0,1000.0,4.0,suffix:m"), "set_lod1_distance", "get_lod1_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "lod2_distance", PROPERTY_HINT_RANGE, "32.0,2000.0,4.0,suffix:m"), "set_lod2_distance", "get_lod2_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wetness", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_wetness", "get_wetness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "snow_amount", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_snow_amount", "get_snow_amount");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "uv_scale", PROPERTY_HINT_RANGE, "0.01,2.0,0.01"), "set_uv_scale", "get_uv_scale");
}

#endif // _3D_DISABLED
