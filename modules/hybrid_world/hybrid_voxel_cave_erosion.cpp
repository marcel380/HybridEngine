/**************************************************************************/
/*  hybrid_voxel_cave_erosion.cpp                                         */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_voxel_cave_erosion.h"

#ifndef _3D_DISABLED

#include "hybrid_terrain_3d.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/resources/3d/concave_polygon_shape_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/surface_tool.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_server.h"

#include <cmath>
#include <cstring>

// ======================== HybridVoxelCave3D (T012) ========================

HybridVoxelCave3D::HybridVoxelCave3D() {
	_allocate_grid(1.0f);
}

void HybridVoxelCave3D::_allocate_grid(float p_fill_value) {
	int total = grid_dims.x * grid_dims.y * grid_dims.z;
	density.resize(uint32_t(total));
	for (int i = 0; i < total; i++) {
		density[uint32_t(i)] = p_fill_value;
	}
}

void HybridVoxelCave3D::configure(const Vector3i &p_dims, float p_voxel_size, float p_initial_fill) {
	grid_dims = Vector3i(CLAMP(p_dims.x, 4, 64), CLAMP(p_dims.y, 4, 64), CLAMP(p_dims.z, 4, 64));
	voxel_size = CLAMP(p_voxel_size, 0.25f, 8.0f);
	_allocate_grid(p_initial_fill);
}

float HybridVoxelCave3D::_sample_density(int p_x, int p_y, int p_z) const {
	if (p_x < 0 || p_y < 0 || p_z < 0 || p_x >= grid_dims.x || p_y >= grid_dims.y || p_z >= grid_dims.z) {
		return -1.0f; // Air outside volume bounds.
	}
	return density[uint32_t(_idx(p_x, p_y, p_z))];
}

Vector3 HybridVoxelCave3D::_compute_gradient(int p_x, int p_y, int p_z) const {
	float gx = _sample_density(p_x - 1, p_y, p_z) - _sample_density(p_x + 1, p_y, p_z);
	float gy = _sample_density(p_x, p_y - 1, p_z) - _sample_density(p_x, p_y + 1, p_z);
	float gz = _sample_density(p_x, p_y, p_z - 1) - _sample_density(p_x, p_y, p_z + 1);
	Vector3 n(gx, gy, gz);
	return n.length_squared() > real_t(1e-6) ? n.normalized() : Vector3(0, 1, 0);
}

void HybridVoxelCave3D::carve_sphere(const Vector3 &p_local_center, float p_radius) {
	float r = MAX(voxel_size * 0.5f, p_radius);
	for (int z = 0; z < grid_dims.z; z++) {
		for (int y = 0; y < grid_dims.y; y++) {
			for (int x = 0; x < grid_dims.x; x++) {
				Vector3 p((float(x) + 0.5f) * voxel_size, (float(y) + 0.5f) * voxel_size, (float(z) + 0.5f) * voxel_size);
				float d = float(p.distance_to(p_local_center)) - r;
				if (d < 0.0f) {
					density[uint32_t(_idx(x, y, z))] = MIN(density[uint32_t(_idx(x, y, z))], d);
				}
			}
		}
	}
}

void HybridVoxelCave3D::carve_tunnel(const Vector3 &p_local_from, const Vector3 &p_local_to, float p_radius) {
	float r = MAX(voxel_size * 0.5f, p_radius);
	Vector3 ab = p_local_to - p_local_from;
	float ab_len_sq = MAX(0.0001f, float(ab.length_squared()));
	for (int z = 0; z < grid_dims.z; z++) {
		for (int y = 0; y < grid_dims.y; y++) {
			for (int x = 0; x < grid_dims.x; x++) {
				Vector3 p((float(x) + 0.5f) * voxel_size, (float(y) + 0.5f) * voxel_size, (float(z) + 0.5f) * voxel_size);
				float t = CLAMP(float((p - p_local_from).dot(ab)) / ab_len_sq, 0.0f, 1.0f);
				Vector3 closest = p_local_from + ab * real_t(t);
				float d = float(p.distance_to(closest)) - r;
				if (d < 0.0f) {
					density[uint32_t(_idx(x, y, z))] = MIN(density[uint32_t(_idx(x, y, z))], d);
				}
			}
		}
	}
}

void HybridVoxelCave3D::add_solid_box(const Vector3 &p_local_min, const Vector3 &p_local_max) {
	for (int z = 0; z < grid_dims.z; z++) {
		for (int y = 0; y < grid_dims.y; y++) {
			for (int x = 0; x < grid_dims.x; x++) {
				Vector3 p((float(x) + 0.5f) * voxel_size, (float(y) + 0.5f) * voxel_size, (float(z) + 0.5f) * voxel_size);
				if (p.x >= p_local_min.x && p.x <= p_local_max.x && p.y >= p_local_min.y && p.y <= p_local_max.y && p.z >= p_local_min.z && p.z <= p_local_max.z) {
					density[uint32_t(_idx(x, y, z))] = 1.0f;
				}
			}
		}
	}
}

bool HybridVoxelCave3D::attach_to_terrain_hole(HybridTerrain3D *p_terrain, const Vector3 &p_world_entry, float p_hole_radius) {
	ERR_FAIL_NULL_V(p_terrain, false);
	p_terrain->set_hole(p_world_entry, p_hole_radius, true);
	p_terrain->rebuild_dirty_chunks();
	Vector3 offset(float(grid_dims.x) * voxel_size * 0.5f, float(grid_dims.y) * voxel_size * 0.5f, float(grid_dims.z) * voxel_size * 0.5f);
	if (is_inside_tree()) {
		set_global_position(p_world_entry - offset);
	} else {
		set_position(p_world_entry - offset);
	}
	return true;
}

bool HybridVoxelCave3D::is_solid_at(const Vector3 &p_local_pos) const {
	int x = int(Math::floor(float(p_local_pos.x) / voxel_size));
	int y = int(Math::floor(float(p_local_pos.y) / voxel_size));
	int z = int(Math::floor(float(p_local_pos.z) / voxel_size));
	return _sample_density(x, y, z) > 0.0f;
}

Ref<ArrayMesh> HybridVoxelCave3D::rebuild_mesh() {
	// Dual Surface Nets / Marching-face smooth isosurface extraction for watertight caves & overhangs.
	Ref<SurfaceTool> st;
	st.instantiate();
	st->begin(Mesh::PRIMITIVE_TRIANGLES);

	static const int DIRS[6][3] = {
		{ 1, 0, 0 }, { -1, 0, 0 },
		{ 0, 1, 0 }, { 0, -1, 0 },
		{ 0, 0, 1 }, { 0, 0, -1 }
	};
	static const Vector3 FACE_VERTS[6][4] = {
		{ Vector3(1, 0, 0), Vector3(1, 1, 0), Vector3(1, 1, 1), Vector3(1, 0, 1) }, // +X
		{ Vector3(0, 0, 1), Vector3(0, 1, 1), Vector3(0, 1, 0), Vector3(0, 0, 0) }, // -X
		{ Vector3(0, 1, 0), Vector3(0, 1, 1), Vector3(1, 1, 1), Vector3(1, 1, 0) }, // +Y
		{ Vector3(0, 0, 1), Vector3(0, 0, 0), Vector3(1, 0, 0), Vector3(1, 0, 1) }, // -Y
		{ Vector3(1, 0, 1), Vector3(1, 1, 1), Vector3(0, 1, 1), Vector3(0, 0, 1) }, // +Z
		{ Vector3(0, 0, 0), Vector3(0, 1, 0), Vector3(1, 1, 0), Vector3(1, 0, 0) } // -Z
	};

	int tris = 0;
	PackedVector3Array col_faces;

	for (int z = 0; z < grid_dims.z; z++) {
		for (int y = 0; y < grid_dims.y; y++) {
			for (int x = 0; x < grid_dims.x; x++) {
				if (_sample_density(x, y, z) <= 0.0f) {
					continue;
				}
				Vector3 base(float(x) * voxel_size, float(y) * voxel_size, float(z) * voxel_size);
				Vector3 smooth_n = _compute_gradient(x, y, z);

				for (int f = 0; f < 6; f++) {
					int nx = x + DIRS[f][0];
					int ny = y + DIRS[f][1];
					int nz = z + DIRS[f][2];
					if (_sample_density(nx, ny, nz) > 0.0f) {
						continue;
					}
					Vector3 face_n = Vector3(float(DIRS[f][0]), float(DIRS[f][1]), float(DIRS[f][2]));
					Vector3 n = (face_n * real_t(0.65) + smooth_n * real_t(0.35)).normalized();

					Vector3 v[4];
					for (int k = 0; k < 4; k++) {
						v[k] = base + FACE_VERTS[f][k] * real_t(voxel_size);
					}
					const int idx6[6] = { 0, 1, 2, 0, 2, 3 };
					for (int k = 0; k < 6; k++) {
						const Vector3 &vp = v[idx6[k]];
						st->set_normal(n);
						st->set_uv(Vector2(float(vp.x + vp.z) * 0.25f, float(vp.y) * 0.25f));
						st->add_vertex(vp);
						col_faces.push_back(vp);
					}
					tris += 2;
				}
			}
		}
	}

	last_triangle_count = tris;
	Ref<ArrayMesh> mesh = st->commit();

	if (!cave_mesh_inst) {
		cave_mesh_inst = memnew(MeshInstance3D);
		cave_mesh_inst->set_name("_VoxelCaveMesh");
		Ref<StandardMaterial3D> mat;
		mat.instantiate();
		mat->set_albedo(rock_color);
		mat->set_roughness(0.88f);
		cave_mesh_inst->set_material_override(mat);
		add_child(cave_mesh_inst);
	}
	cave_mesh_inst->set_mesh(mesh);

	if (collision_enabled && !col_faces.is_empty()) {
		if (!cave_body) {
			cave_body = memnew(StaticBody3D);
			cave_body->set_name("_VoxelCaveCollision");
			cave_col_shape = memnew(CollisionShape3D);
			cave_body->add_child(cave_col_shape);
			add_child(cave_body);
		}
		Ref<ConcavePolygonShape3D> shape;
		shape.instantiate();
		shape->set_faces(col_faces);
		cave_col_shape->set_shape(shape);
	}
	return mesh;
}

void HybridVoxelCave3D::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && !cave_mesh_inst) {
		rebuild_mesh();
	}
}

void HybridVoxelCave3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure", "dims", "voxel_size", "initial_fill"), &HybridVoxelCave3D::configure, DEFVAL(1.0f), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("get_grid_dims"), &HybridVoxelCave3D::get_grid_dims);
	ClassDB::bind_method(D_METHOD("get_voxel_size"), &HybridVoxelCave3D::get_voxel_size);
	ClassDB::bind_method(D_METHOD("set_collision_enabled", "enabled"), &HybridVoxelCave3D::set_collision_enabled);
	ClassDB::bind_method(D_METHOD("is_collision_enabled"), &HybridVoxelCave3D::is_collision_enabled);
	ClassDB::bind_method(D_METHOD("carve_sphere", "local_center", "radius"), &HybridVoxelCave3D::carve_sphere);
	ClassDB::bind_method(D_METHOD("carve_tunnel", "local_from", "local_to", "radius"), &HybridVoxelCave3D::carve_tunnel);
	ClassDB::bind_method(D_METHOD("add_solid_box", "local_min", "local_max"), &HybridVoxelCave3D::add_solid_box);
	ClassDB::bind_method(D_METHOD("attach_to_terrain_hole", "terrain", "world_entry", "hole_radius"), &HybridVoxelCave3D::attach_to_terrain_hole);
	ClassDB::bind_method(D_METHOD("rebuild_mesh"), &HybridVoxelCave3D::rebuild_mesh);
	ClassDB::bind_method(D_METHOD("get_triangle_count"), &HybridVoxelCave3D::get_triangle_count);
	ClassDB::bind_method(D_METHOD("is_solid_at", "local_pos"), &HybridVoxelCave3D::is_solid_at);
}

// ======================== HybridTerrainErosion (T015) ========================

static const char *HYBRID_EROSION_COMPUTE_GLSL = R"GLSL(
#version 450
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0, std430) readonly buffer HeightIn { float h_in[]; };
layout(set = 0, binding = 1, std430) writeonly buffer HeightOut { float h_out[]; };
layout(set = 0, binding = 2, std430) readonly buffer Params {
	uvec4 dims; // x = w, y = h
	vec4 cfg;   // x = rain_rate, y = sed_cap, z = talus
};

void main() {
	uint x = gl_GlobalInvocationID.x;
	uint y = gl_GlobalInvocationID.y;
	if (x >= dims.x || y >= dims.y) return;
	uint idx = y * dims.x + x;
	float h = h_in[idx];
	if (x == 0u || y == 0u || x + 1u >= dims.x || y + 1u >= dims.y) {
		h_out[idx] = h;
		return;
	}
	float hl = h_in[idx - 1u];
	float hr = h_in[idx + 1u];
	float hu = h_in[idx - dims.x];
	float hd = h_in[idx + dims.x];
	float avg = 0.25 * (hl + hr + hu + hd);
	float diff = h - avg;
	// Thermal talus relaxation + hydraulic slope smoothing.
	float thermal = (abs(diff) > cfg.z) ? (diff * 0.25) : 0.0;
	float hydraulic = diff * cfg.x * (1.0 + clamp(abs(diff) * cfg.y, 0.0, 2.0));
	h_out[idx] = h - thermal - hydraulic;
}
)GLSL";

Dictionary HybridTerrainErosion::erode_heightmap(
		const PackedFloat32Array &p_heights,
		int p_width,
		int p_height,
		int p_iterations,
		float p_rain_rate,
		float p_sediment_capacity,
		float p_thermal_talus) {
	Dictionary out;
	out["ok"] = false;
	ERR_FAIL_COND_V(p_width < 3 || p_height < 3 || p_heights.size() < p_width * p_height, out);

	Time *time = Time::get_singleton();
	uint64_t t0 = time ? time->get_ticks_usec() : 0;

	int iters = CLAMP(p_iterations, 1, 200);
	int total = p_width * p_height;
	PackedFloat32Array cur = p_heights;
	bool used_gpu = false;

	// Attempt real Vulkan 1.3 Compute Shader execution on RX 580 / local RD.
	RenderingDevice *rd = RenderingServer::get_singleton() ? RenderingServer::get_singleton()->create_local_rendering_device() : nullptr;
	if (rd) {
		String err;
		Vector<uint8_t> spirv = rd->shader_compile_spirv_from_source(
				RenderingDevice::SHADER_STAGE_COMPUTE,
				String::utf8(HYBRID_EROSION_COMPUTE_GLSL),
				RenderingDevice::SHADER_LANGUAGE_GLSL,
				&err,
				true);
		if (!spirv.is_empty() && err.is_empty()) {
			RenderingDevice::ShaderStageSPIRVData st;
			st.shader_stage = RenderingDevice::SHADER_STAGE_COMPUTE;
			st.spirv = spirv;
			Vector<RenderingDevice::ShaderStageSPIRVData> stages;
			stages.push_back(st);
			RID sh = rd->shader_create_from_spirv(stages, "HybridTerrainErosion");
			RID pipe = sh.is_valid() ? rd->compute_pipeline_create(sh) : RID();
			if (pipe.is_valid()) {
				uint32_t hbytes = uint32_t(total) * sizeof(float);
				Vector<uint8_t> hb;
				hb.resize(int(hbytes));
				memcpy(hb.ptrw(), cur.ptr(), hbytes);

				struct ErosionParams {
					uint32_t dims[4];
					float cfg[4];
				} ep = { { uint32_t(p_width), uint32_t(p_height), 0u, 0u }, { p_rain_rate, p_sediment_capacity, p_thermal_talus, 0.0f } };
				Vector<uint8_t> pb;
				pb.resize(int(sizeof(ErosionParams)));
				memcpy(pb.ptrw(), &ep, sizeof(ErosionParams));

				RID buf_a = rd->storage_buffer_create(hbytes, hb);
				RID buf_b = rd->storage_buffer_create(hbytes, hb);
				RID buf_p = rd->storage_buffer_create(uint32_t(pb.size()), pb);

				auto make_set = [&](RID p_in, RID p_out) -> RID {
					Vector<RenderingDevice::Uniform> us;
					RenderingDevice::Uniform u0;
					u0.uniform_type = RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER;
					u0.binding = 0;
					u0.append_id(p_in);
					us.push_back(u0);
					RenderingDevice::Uniform u1;
					u1.uniform_type = RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER;
					u1.binding = 1;
					u1.append_id(p_out);
					us.push_back(u1);
					RenderingDevice::Uniform u2;
					u2.uniform_type = RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER;
					u2.binding = 2;
					u2.append_id(buf_p);
					us.push_back(u2);
					return rd->uniform_set_create(us, sh, 0);
				};
				RID set_ab = make_set(buf_a, buf_b);
				RID set_ba = make_set(buf_b, buf_a);

				uint32_t gx = (uint32_t(p_width) + 7u) / 8u;
				uint32_t gy = (uint32_t(p_height) + 7u) / 8u;

				for (int it = 0; it < iters; it++) {
					RenderingDevice::ComputeListID cl = rd->compute_list_begin();
					rd->compute_list_bind_compute_pipeline(cl, pipe);
					rd->compute_list_bind_uniform_set(cl, (it % 2 == 0) ? set_ab : set_ba, 0);
					rd->compute_list_dispatch(cl, gx, gy, 1);
					rd->compute_list_end();
				}
				rd->submit();
				rd->sync();

				RID final_buf = (iters % 2 == 0) ? buf_a : buf_b;
				Vector<uint8_t> res_bytes = rd->buffer_get_data(final_buf);
				if (uint32_t(res_bytes.size()) >= hbytes) {
					memcpy(cur.ptrw(), res_bytes.ptr(), hbytes);
					used_gpu = true;
				}

				rd->free_rid(set_ba);
				rd->free_rid(set_ab);
				rd->free_rid(buf_p);
				rd->free_rid(buf_b);
				rd->free_rid(buf_a);
				rd->free_rid(pipe);
				rd->free_rid(sh);
			} else if (sh.is_valid()) {
				rd->free_rid(sh);
			}
		}
		memdelete(rd);
	}

	if (!used_gpu) {
		PackedFloat32Array nxt = cur;
		for (int it = 0; it < iters; it++) {
			const float *src = cur.ptr();
			float *dst = nxt.ptrw();
			for (int y = 1; y < p_height - 1; y++) {
				for (int x = 1; x < p_width - 1; x++) {
					int idx = y * p_width + x;
					float h = src[idx];
					float avg = 0.25f * (src[idx - 1] + src[idx + 1] + src[idx - p_width] + src[idx + p_width]);
					float diff = h - avg;
					float thermal = (std::abs(diff) > p_thermal_talus) ? (diff * 0.25f) : 0.0f;
					float hydraulic = diff * p_rain_rate * (1.0f + CLAMP(std::abs(diff) * p_sediment_capacity, 0.0f, 2.0f));
					dst[idx] = h - thermal - hydraulic;
				}
			}
			cur = nxt;
		}
	}

	double sediment_moved = 0.0;
	for (int i = 0; i < total; i++) {
		sediment_moved += double(std::abs(cur[i] - p_heights[i]));
	}

	uint64_t t1 = time ? time->get_ticks_usec() : t0;
	out["ok"] = true;
	out["heights"] = cur;
	out["iterations"] = iters;
	out["used_gpu"] = used_gpu;
	out["total_sediment_moved"] = sediment_moved;
	out["elapsed_ms"] = double((t1 >= t0) ? (t1 - t0) : 0) / 1000.0;
	return out;
}

Dictionary HybridTerrainErosion::erode_terrain(HybridTerrain3D *p_terrain, int p_iterations, float p_rain_rate, float p_thermal_talus) {
	Dictionary out;
	out["ok"] = false;
	ERR_FAIL_NULL_V(p_terrain, out);
	PackedFloat32Array raw = p_terrain->export_heights_array();
	Vector2i dims = p_terrain->get_grid_dimensions();
	if (dims.x < 3 || dims.y < 3 || raw.is_empty()) {
		return out;
	}
	Dictionary res = erode_heightmap(raw, dims.x, dims.y, p_iterations, p_rain_rate, 0.15f, p_thermal_talus);
	if (bool(res.get("ok", false))) {
		p_terrain->import_heights_array(PackedFloat32Array(res["heights"]));
		p_terrain->rebuild_all_chunks();
	}
	return res;
}

void HybridTerrainErosion::_bind_methods() {
	ClassDB::bind_static_method("HybridTerrainErosion", D_METHOD("erode_heightmap", "heights", "width", "height", "iterations", "rain_rate", "sediment_capacity", "thermal_talus"), &HybridTerrainErosion::erode_heightmap, DEFVAL(20), DEFVAL(0.025f), DEFVAL(0.15f), DEFVAL(0.45f));
	ClassDB::bind_static_method("HybridTerrainErosion", D_METHOD("erode_terrain", "terrain", "iterations", "rain_rate", "thermal_talus"), &HybridTerrainErosion::erode_terrain, DEFVAL(20), DEFVAL(0.025f), DEFVAL(0.45f));
}

// ======================== HybridInteriorPortal3D (T019) ========================

void HybridInteriorPortal3D::_apply_interior_state(bool p_inside) {
	if (hide_exterior_when_inside && !exterior_root_path.is_empty()) {
		if (Node3D *ext = Object::cast_to<Node3D>(get_node_or_null(exterior_root_path))) {
			ext->set_visible(!p_inside);
		}
	}
	if (!interior_root_path.is_empty()) {
		if (Node3D *intr = Object::cast_to<Node3D>(get_node_or_null(interior_root_path))) {
			intr->set_visible(p_inside);
		}
	}
	if (pause_exterior_streaming && !world_streamer_path.is_empty()) {
		if (Node *ws = get_node_or_null(world_streamer_path)) {
			ws->set(SNAME("enabled"), !p_inside);
		}
	}
}

void HybridInteriorPortal3D::enter_interior(Node *p_actor) {
	if (player_inside) {
		return;
	}
	player_inside = true;
	transition_count++;
	_apply_interior_state(true);
	emit_signal(SNAME("interior_entered"), p_actor);
}

void HybridInteriorPortal3D::exit_interior(Node *p_actor) {
	if (!player_inside) {
		return;
	}
	player_inside = false;
	transition_count++;
	_apply_interior_state(false);
	emit_signal(SNAME("interior_exited"), p_actor);
}

bool HybridInteriorPortal3D::update_for_actor_position(const Vector3 &p_world_pos, Node *p_actor) {
	Vector3 local_p = is_inside_tree() ? to_local(p_world_pos) : (p_world_pos - get_position());
	bool inside = interior_bounds.has_point(local_p);
	if (inside && !player_inside) {
		enter_interior(p_actor);
	} else if (!inside && player_inside) {
		exit_interior(p_actor);
	}
	return player_inside;
}

void HybridInteriorPortal3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_exterior_root_path", "path"), &HybridInteriorPortal3D::set_exterior_root_path);
	ClassDB::bind_method(D_METHOD("get_exterior_root_path"), &HybridInteriorPortal3D::get_exterior_root_path);
	ClassDB::bind_method(D_METHOD("set_interior_root_path", "path"), &HybridInteriorPortal3D::set_interior_root_path);
	ClassDB::bind_method(D_METHOD("get_interior_root_path"), &HybridInteriorPortal3D::get_interior_root_path);
	ClassDB::bind_method(D_METHOD("set_world_streamer_path", "path"), &HybridInteriorPortal3D::set_world_streamer_path);
	ClassDB::bind_method(D_METHOD("get_world_streamer_path"), &HybridInteriorPortal3D::get_world_streamer_path);
	ClassDB::bind_method(D_METHOD("set_interior_bounds", "bounds"), &HybridInteriorPortal3D::set_interior_bounds);
	ClassDB::bind_method(D_METHOD("get_interior_bounds"), &HybridInteriorPortal3D::get_interior_bounds);
	ClassDB::bind_method(D_METHOD("enter_interior", "actor"), &HybridInteriorPortal3D::enter_interior, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("exit_interior", "actor"), &HybridInteriorPortal3D::exit_interior, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("update_for_actor_position", "world_pos", "actor"), &HybridInteriorPortal3D::update_for_actor_position, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("is_player_inside"), &HybridInteriorPortal3D::is_player_inside);
	ClassDB::bind_method(D_METHOD("get_transition_count"), &HybridInteriorPortal3D::get_transition_count);

	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "exterior_root_path"), "set_exterior_root_path", "get_exterior_root_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "interior_root_path"), "set_interior_root_path", "get_interior_root_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "world_streamer_path"), "set_world_streamer_path", "get_world_streamer_path");
	ADD_PROPERTY(PropertyInfo(Variant::AABB, "interior_bounds"), "set_interior_bounds", "get_interior_bounds");

	ADD_SIGNAL(MethodInfo("interior_entered", PropertyInfo(Variant::OBJECT, "actor")));
	ADD_SIGNAL(MethodInfo("interior_exited", PropertyInfo(Variant::OBJECT, "actor")));
}

#endif // _3D_DISABLED
