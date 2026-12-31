/**************************************************************************/
/*  hybrid_weather_fx.cpp                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_weather_fx.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/visual_instance_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/resources/material.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"
#include "servers/rendering/rendering_server.h"

// ============================================================================
// T023: HybridWeatherOcclusion
// ============================================================================

HybridWeatherOcclusion::HybridWeatherOcclusion() {
	_ensure_buffers();
}

void HybridWeatherOcclusion::_ensure_buffers() {
	const int total = map_resolution * map_resolution;
	if (roof_heights.size() != total) {
		roof_heights.resize(total);
		for (int i = 0; i < total; i++) {
			roof_heights.write[i] = -10000.0f;
		}
	}
	if (height_image.is_null() || height_image->get_width() != map_resolution || height_image->get_height() != map_resolution) {
		height_image = Image::create_empty(map_resolution, map_resolution, false, Image::FORMAT_RF);
		height_image->fill(Color(-10000.0f, 0.0f, 0.0f, 1.0f));
		if (height_texture.is_null()) {
			height_texture = ImageTexture::create_from_image(height_image);
		} else {
			height_texture->set_image(height_image);
		}
	}
}

void HybridWeatherOcclusion::_ensure_global_params() {
	if (global_params_ready) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!rs) {
		return;
	}
	static bool s_occ_globals_added = false;
	if (!s_occ_globals_added) {
		ProjectSettings *ps = ProjectSettings::get_singleton();
		auto ensure_param = [&](const StringName &p_name, RSE::GlobalShaderParameterType p_type, const Variant &p_val) {
			if (!ps || !ps->has_setting(String("shader_globals/") + String(p_name))) {
				rs->global_shader_parameter_add(p_name, p_type, p_val);
			}
		};
		ensure_param(SNAME("hybrid_weather_occ_center_size"), RSE::GLOBAL_VAR_TYPE_VEC4, Vector4(0.0f, 0.0f, coverage_size, max_height));
		ensure_param(SNAME("hybrid_weather_occ_enabled"), RSE::GLOBAL_VAR_TYPE_FLOAT, enabled ? 1.0f : 0.0f);
		s_occ_globals_added = true;
	}
	global_params_ready = true;
}

void HybridWeatherOcclusion::_rasterize_visual_aabbs(Node *p_root, float p_half_size, float p_cell_size) {
	if (!p_root) {
		return;
	}
	const float min_x = float(map_center_xz.x) - p_half_size;
	const float min_z = float(map_center_xz.y) - p_half_size;
	const float max_x = float(map_center_xz.x) + p_half_size;
	const float max_z = float(map_center_xz.y) + p_half_size;
	const float inv_cell = 1.0f / MAX(0.001f, p_cell_size);

	Vector<Node *> stack;
	stack.push_back(p_root);
	while (!stack.is_empty()) {
		Node *n = stack[stack.size() - 1];
		stack.resize(stack.size() - 1);

		if (n->has_meta(SNAME("hybrid_ignore_weather_occlusion"))) {
			continue;
		}
		if (n->is_class("HybridWater3D") || n->is_class("HybridSkyWeather3D") || n->is_class("GPUParticles3D") ||
				n->is_class("CPUParticles3D") || n->is_class("HybridFoliage3D")) {
			continue;
		}

		if (MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(n)) {
			if (mi->is_visible_in_tree() && mi->get_mesh().is_valid()) {
				AABB local_aabb = mi->get_aabb();
				if (local_aabb.size.length_squared() > 1e-6f) {
					AABB world_aabb = mi->get_global_transform().xform(local_aabb);
					const float ax0 = float(world_aabb.position.x);
					const float az0 = float(world_aabb.position.z);
					const float ax1 = float(world_aabb.position.x + world_aabb.size.x);
					const float az1 = float(world_aabb.position.z + world_aabb.size.z);
					const float top_y = float(world_aabb.position.y + world_aabb.size.y);

					if (ax1 >= min_x && ax0 <= max_x && az1 >= min_z && az0 <= max_z &&
							top_y >= min_height && top_y <= max_height) {
						int gx0 = CLAMP(int(Math::floor((ax0 - min_x) * inv_cell)), 0, map_resolution - 1);
						int gx1 = CLAMP(int(Math::floor((ax1 - min_x) * inv_cell)), 0, map_resolution - 1);
						int gz0 = CLAMP(int(Math::floor((az0 - min_z) * inv_cell)), 0, map_resolution - 1);
						int gz1 = CLAMP(int(Math::floor((az1 - min_z) * inv_cell)), 0, map_resolution - 1);
						for (int gz = gz0; gz <= gz1; gz++) {
							int row = gz * map_resolution;
							for (int gx = gx0; gx <= gx1; gx++) {
								float &cell_h = roof_heights.write[row + gx];
								if (top_y > cell_h) {
									cell_h = top_y;
								}
							}
						}
					}
				}
			}
		}

		const int cc = n->get_child_count();
		for (int i = 0; i < cc; i++) {
			stack.push_back(n->get_child(i));
		}
	}
}

void HybridWeatherOcclusion::_upload_texture() {
	if (height_image.is_null() || height_texture.is_null()) {
		return;
	}
	int sheltered = 0;
	for (int z = 0; z < map_resolution; z++) {
		int row = z * map_resolution;
		for (int x = 0; x < map_resolution; x++) {
			float h = roof_heights[row + x];
			if (h > min_height - 1.0f) {
				sheltered++;
			}
			height_image->set_pixel(x, z, Color(h, 0.0f, 0.0f, 1.0f));
		}
	}
	sheltered_cell_count = sheltered;
	height_texture->update(height_image);

	_ensure_global_params();
	if (RenderingServer *rs = RenderingServer::get_singleton(); rs && global_params_ready) {
		rs->global_shader_parameter_set(SNAME("hybrid_weather_occ_center_size"), Vector4(map_center_xz.x, map_center_xz.y, coverage_size, max_height));
		rs->global_shader_parameter_set(SNAME("hybrid_weather_occ_enabled"), enabled ? 1.0f : 0.0f);
	}
}

void HybridWeatherOcclusion::update_occlusion_map(const Vector3 &p_center) {
	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;
	_ensure_buffers();
	map_center_xz = Vector2(float(p_center.x), float(p_center.z));

	const int total = map_resolution * map_resolution;
	for (int i = 0; i < total; i++) {
		roof_heights.write[i] = -10000.0f;
	}

	const float half_size = coverage_size * 0.5f;
	const float cell_size = coverage_size / float(MAX(1, map_resolution));

	if (is_inside_tree()) {
		if (scan_visual_meshes) {
			Node *scan_root = get_tree() ? get_tree()->get_current_scene() : nullptr;
			if (!scan_root && get_parent()) {
				scan_root = get_parent();
			}
			_rasterize_visual_aabbs(scan_root, half_size, cell_size);
		}

		if (use_physics_raycasts && get_world_3d().is_valid()) {
			PhysicsDirectSpaceState3D *space = get_world_3d()->get_direct_space_state();
			if (space) {
				PS3DT::RayParameters rp;
				rp.collision_mask = collision_mask;
				rp.collide_with_bodies = true;
				rp.collide_with_areas = false;
				PS3DT::RayResult rr;

				for (int gz = 0; gz < map_resolution; gz++) {
					const real_t wz = real_t(map_center_xz.y - half_size + (float(gz) + 0.5f) * cell_size);
					int row = gz * map_resolution;
					for (int gx = 0; gx < map_resolution; gx++) {
						const real_t wx = real_t(map_center_xz.x - half_size + (float(gx) + 0.5f) * cell_size);
						rp.from = Vector3(wx, real_t(max_height), wz);
						rp.to = Vector3(wx, real_t(min_height), wz);
						if (space->intersect_ray(rp, rr)) {
							const float hit_y = float(rr.position.y);
							if (hit_y > roof_heights[row + gx]) {
								roof_heights.write[row + gx] = hit_y;
							}
						}
					}
				}
			}
		}
	}

	_upload_texture();
	if (Time::get_singleton()) {
		last_update_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
	}
}

float HybridWeatherOcclusion::get_roof_height_at(const Vector3 &p_world_pos) const {
	if (roof_heights.is_empty() || coverage_size <= 0.01f) {
		return -10000.0f;
	}
	const float half_size = coverage_size * 0.5f;
	const float u = (float(p_world_pos.x) - map_center_xz.x + half_size) / coverage_size;
	const float v = (float(p_world_pos.z) - map_center_xz.y + half_size) / coverage_size;
	if (u < 0.0f || u >= 1.0f || v < 0.0f || v >= 1.0f) {
		return -10000.0f;
	}
	const int gx = CLAMP(int(u * float(map_resolution)), 0, map_resolution - 1);
	const int gz = CLAMP(int(v * float(map_resolution)), 0, map_resolution - 1);
	return roof_heights[gz * map_resolution + gx];
}

float HybridWeatherOcclusion::get_occlusion_at(const Vector3 &p_world_pos) const {
	if (!enabled) {
		return 0.0f;
	}
	const float roof_y = get_roof_height_at(p_world_pos);
	return (roof_y > float(p_world_pos.y) + shelter_margin) ? 1.0f : 0.0f;
}

bool HybridWeatherOcclusion::is_point_sheltered(const Vector3 &p_world_pos) const {
	return get_occlusion_at(p_world_pos) > 0.5f;
}

Dictionary HybridWeatherOcclusion::get_stats() const {
	Dictionary d;
	d["enabled"] = enabled;
	d["map_resolution"] = map_resolution;
	d["coverage_size"] = coverage_size;
	d["center_xz"] = map_center_xz;
	d["sheltered_cells"] = sheltered_cell_count;
	d["total_cells"] = map_resolution * map_resolution;
	d["last_update_ms"] = last_update_ms;
	return d;
}

String HybridWeatherOcclusion::get_occluded_precipitation_shader_code() {
	return String(R"GLSL(
shader_type spatial;
render_mode blend_mix, unshaded, cull_disabled, depth_draw_opaque;

uniform sampler2D u_weather_occlusion_map : filter_nearest, repeat_disable;
uniform vec4 u_weather_occ_center_size = vec4(0.0, 0.0, 64.0, 80.0);
uniform vec4 u_precip_color : source_color = vec4(0.78, 0.86, 0.96, 0.55);

varying vec3 v_world_pos;

void vertex() {
	v_world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	vec2 uv = (v_world_pos.xz - u_weather_occ_center_size.xy) / max(u_weather_occ_center_size.z, 1.0) + vec2(0.5);
	if (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) {
		float roof_y = texture(u_weather_occlusion_map, uv).r;
		if (roof_y > v_world_pos.y + 0.15) {
			discard;
		}
	}
	ALBEDO = u_precip_color.rgb;
	ALPHA = u_precip_color.a;
}
)GLSL");
}

void HybridWeatherOcclusion::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_buffers();
			_ensure_global_params();
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (!enabled) {
				return;
			}
			frame_counter++;
			if (frame_counter < MAX(1, update_interval_frames)) {
				return;
			}
			frame_counter = 0;
			Vector3 center = get_global_position();
			if (auto_follow_camera && get_viewport() && get_viewport()->get_camera_3d()) {
				center = get_viewport()->get_camera_3d()->get_global_position();
			}
			update_occlusion_map(center);
		} break;
	}
}

void HybridWeatherOcclusion::set_enabled(bool p_enabled) { enabled = p_enabled; }
void HybridWeatherOcclusion::set_coverage_size(float p_size) { coverage_size = CLAMP(p_size, 8.0f, 512.0f); }
void HybridWeatherOcclusion::set_map_resolution(int p_res) {
	map_resolution = CLAMP(p_res, 16, 256);
	_ensure_buffers();
}
void HybridWeatherOcclusion::set_max_height(float p_height) { max_height = CLAMP(p_height, 5.0f, 1000.0f); }
void HybridWeatherOcclusion::set_min_height(float p_height) { min_height = CLAMP(p_height, -500.0f, max_height - 1.0f); }
void HybridWeatherOcclusion::set_collision_mask(uint32_t p_mask) { collision_mask = p_mask; }
void HybridWeatherOcclusion::set_scan_visual_meshes(bool p_scan) { scan_visual_meshes = p_scan; }
void HybridWeatherOcclusion::set_use_physics_raycasts(bool p_use) { use_physics_raycasts = p_use; }
void HybridWeatherOcclusion::set_auto_follow_camera(bool p_follow) { auto_follow_camera = p_follow; }
void HybridWeatherOcclusion::set_update_interval_frames(int p_frames) { update_interval_frames = CLAMP(p_frames, 1, 60); }

void HybridWeatherOcclusion::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridWeatherOcclusion::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridWeatherOcclusion::is_enabled);
	ClassDB::bind_method(D_METHOD("set_coverage_size", "size"), &HybridWeatherOcclusion::set_coverage_size);
	ClassDB::bind_method(D_METHOD("get_coverage_size"), &HybridWeatherOcclusion::get_coverage_size);
	ClassDB::bind_method(D_METHOD("set_map_resolution", "resolution"), &HybridWeatherOcclusion::set_map_resolution);
	ClassDB::bind_method(D_METHOD("get_map_resolution"), &HybridWeatherOcclusion::get_map_resolution);
	ClassDB::bind_method(D_METHOD("set_max_height", "height"), &HybridWeatherOcclusion::set_max_height);
	ClassDB::bind_method(D_METHOD("get_max_height"), &HybridWeatherOcclusion::get_max_height);
	ClassDB::bind_method(D_METHOD("set_min_height", "height"), &HybridWeatherOcclusion::set_min_height);
	ClassDB::bind_method(D_METHOD("get_min_height"), &HybridWeatherOcclusion::get_min_height);
	ClassDB::bind_method(D_METHOD("set_collision_mask", "mask"), &HybridWeatherOcclusion::set_collision_mask);
	ClassDB::bind_method(D_METHOD("get_collision_mask"), &HybridWeatherOcclusion::get_collision_mask);
	ClassDB::bind_method(D_METHOD("set_scan_visual_meshes", "scan"), &HybridWeatherOcclusion::set_scan_visual_meshes);
	ClassDB::bind_method(D_METHOD("is_scanning_visual_meshes"), &HybridWeatherOcclusion::is_scanning_visual_meshes);
	ClassDB::bind_method(D_METHOD("set_use_physics_raycasts", "use"), &HybridWeatherOcclusion::set_use_physics_raycasts);
	ClassDB::bind_method(D_METHOD("is_using_physics_raycasts"), &HybridWeatherOcclusion::is_using_physics_raycasts);
	ClassDB::bind_method(D_METHOD("set_auto_follow_camera", "follow"), &HybridWeatherOcclusion::set_auto_follow_camera);
	ClassDB::bind_method(D_METHOD("is_auto_following_camera"), &HybridWeatherOcclusion::is_auto_following_camera);
	ClassDB::bind_method(D_METHOD("set_update_interval_frames", "frames"), &HybridWeatherOcclusion::set_update_interval_frames);
	ClassDB::bind_method(D_METHOD("get_update_interval_frames"), &HybridWeatherOcclusion::get_update_interval_frames);

	ClassDB::bind_method(D_METHOD("update_occlusion_map", "center"), &HybridWeatherOcclusion::update_occlusion_map);
	ClassDB::bind_method(D_METHOD("get_roof_height_at", "world_pos"), &HybridWeatherOcclusion::get_roof_height_at);
	ClassDB::bind_method(D_METHOD("get_occlusion_at", "world_pos"), &HybridWeatherOcclusion::get_occlusion_at);
	ClassDB::bind_method(D_METHOD("is_point_sheltered", "world_pos"), &HybridWeatherOcclusion::is_point_sheltered);
	ClassDB::bind_method(D_METHOD("get_height_map_texture"), &HybridWeatherOcclusion::get_height_map_texture);
	ClassDB::bind_method(D_METHOD("get_map_center_xz"), &HybridWeatherOcclusion::get_map_center_xz);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridWeatherOcclusion::get_stats);
	ClassDB::bind_static_method("HybridWeatherOcclusion", D_METHOD("get_occluded_precipitation_shader_code"), &HybridWeatherOcclusion::get_occluded_precipitation_shader_code);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "coverage_size", PROPERTY_HINT_RANGE, "8.0,512.0,1.0,suffix:m"), "set_coverage_size", "get_coverage_size");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "map_resolution", PROPERTY_HINT_RANGE, "16,256,16"), "set_map_resolution", "get_map_resolution");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_height", PROPERTY_HINT_RANGE, "5.0,1000.0,1.0,suffix:m"), "set_max_height", "get_max_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "min_height", PROPERTY_HINT_RANGE, "-500.0,100.0,1.0,suffix:m"), "set_min_height", "get_min_height");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "collision_mask", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_collision_mask", "get_collision_mask");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "scan_visual_meshes"), "set_scan_visual_meshes", "is_scanning_visual_meshes");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_physics_raycasts"), "set_use_physics_raycasts", "is_using_physics_raycasts");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_follow_camera"), "set_auto_follow_camera", "is_auto_following_camera");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "update_interval_frames", PROPERTY_HINT_RANGE, "1,60,1"), "set_update_interval_frames", "get_update_interval_frames");
}

// ============================================================================
// T024: HybridSurfaceWeatherFX
// ============================================================================

HybridSurfaceWeatherFX::HybridSurfaceWeatherFX() {
	_ensure_buffers();
}

void HybridSurfaceWeatherFX::_ensure_buffers() {
	const int total = resolution * resolution;
	if (snow_ruts.size() != total) {
		snow_ruts.resize(total);
		puddle_wetness.resize(total);
		for (int i = 0; i < total; i++) {
			snow_ruts.write[i] = 0.0f;
			puddle_wetness.write[i] = 0.0f;
		}
	}
	if (fx_image.is_null() || fx_image->get_width() != resolution || fx_image->get_height() != resolution) {
		fx_image = Image::create_empty(resolution, resolution, false, Image::FORMAT_RGBA8);
		fx_image->fill(Color(0.0f, 0.0f, 0.0f, 1.0f));
		if (fx_texture.is_null()) {
			fx_texture = ImageTexture::create_from_image(fx_image);
		} else {
			fx_texture->set_image(fx_image);
		}
		dirty = true;
	}
}

float HybridSurfaceWeatherFX::_rand01() {
	rng_state = rng_state * 1664525u + 1013904223u;
	return float((rng_state >> 8) & 0x00FFFFFFu) / 16777216.0f;
}

void HybridSurfaceWeatherFX::recenter(const Vector3 &p_world_pos) {
	_ensure_buffers();
	Vector2 target_xz = Vector2(float(p_world_pos.x), float(p_world_pos.z));
	if (!center_initialized) {
		center_xz = target_xz;
		center_initialized = true;
		dirty = true;
		return;
	}
	const float cell = area_size / float(MAX(1, resolution));
	const int shift_x = int(Math::round((target_xz.x - center_xz.x) / cell));
	const int shift_z = int(Math::round((target_xz.y - center_xz.y) / cell));
	if (shift_x == 0 && shift_z == 0) {
		return;
	}
	center_xz += Vector2(float(shift_x) * cell, float(shift_z) * cell);

	Vector<float> new_ruts;
	Vector<float> new_wet;
	new_ruts.resize(resolution * resolution);
	new_wet.resize(resolution * resolution);
	for (int i = 0; i < resolution * resolution; i++) {
		new_ruts.write[i] = 0.0f;
		new_wet.write[i] = 0.0f;
	}
	for (int z = 0; z < resolution; z++) {
		int src_z = z + shift_z;
		if (src_z < 0 || src_z >= resolution) {
			continue;
		}
		for (int x = 0; x < resolution; x++) {
			int src_x = x + shift_x;
			if (src_x < 0 || src_x >= resolution) {
				continue;
			}
			int dst_i = z * resolution + x;
			int src_i = src_z * resolution + src_x;
			new_ruts.write[dst_i] = snow_ruts[src_i];
			new_wet.write[dst_i] = puddle_wetness[src_i];
		}
	}
	snow_ruts = new_ruts;
	puddle_wetness = new_wet;
	dirty = true;
}

void HybridSurfaceWeatherFX::clear_surface_fx() {
	_ensure_buffers();
	for (int i = 0; i < snow_ruts.size(); i++) {
		snow_ruts.write[i] = 0.0f;
		puddle_wetness.write[i] = 0.0f;
	}
	for (int i = 0; i < MAX_PUDDLE_RIPPLES; i++) {
		ripples[i].active = false;
	}
	dirty = true;
	_rebuild_texture();
}

void HybridSurfaceWeatherFX::stamp_footprint(const Vector3 &p_world_pos, float p_radius, float p_depth) {
	_ensure_buffers();
	if (!center_initialized) {
		recenter(p_world_pos);
	}
	const float half_area = area_size * 0.5f;
	const float cell = area_size / float(MAX(1, resolution));
	const float rad = MAX(cell * 0.75f, p_radius);
	const float depth = CLAMP(p_depth, 0.0f, 1.0f);

	const float lx = float(p_world_pos.x) - (center_xz.x - half_area);
	const float lz = float(p_world_pos.z) - (center_xz.y - half_area);
	const int gx0 = CLAMP(int(Math::floor((lx - rad) / cell)), 0, resolution - 1);
	const int gx1 = CLAMP(int(Math::ceil((lx + rad) / cell)), 0, resolution - 1);
	const int gz0 = CLAMP(int(Math::floor((lz - rad) / cell)), 0, resolution - 1);
	const int gz1 = CLAMP(int(Math::ceil((lz + rad) / cell)), 0, resolution - 1);

	for (int gz = gz0; gz <= gz1; gz++) {
		const float cz = (float(gz) + 0.5f) * cell;
		for (int gx = gx0; gx <= gx1; gx++) {
			const float cx = (float(gx) + 0.5f) * cell;
			const float dist = Math::sqrt((cx - lx) * (cx - lx) + (cz - lz) * (cz - lz));
			if (dist < rad) {
				float falloff = 1.0f - (dist / rad);
				falloff = falloff * falloff * (3.0f - 2.0f * falloff);
				int idx = gz * resolution + gx;
				snow_ruts.write[idx] = MAX(snow_ruts[idx], depth * falloff);
			}
		}
	}
	dirty = true;
}

void HybridSurfaceWeatherFX::stamp_trail_segment(const Vector3 &p_from, const Vector3 &p_to, float p_radius, float p_depth) {
	const float dist = float(p_from.distance_to(p_to));
	const int steps = MAX(1, int(Math::ceil(dist / MAX(0.15f, p_radius * 0.5f))));
	for (int i = 0; i <= steps; i++) {
		float t = float(i) / float(steps);
		stamp_footprint(p_from.lerp(p_to, real_t(t)), p_radius, p_depth);
	}
}

void HybridSurfaceWeatherFX::spawn_puddle_ripple(const Vector3 &p_world_pos, float p_strength, float p_max_radius) {
	PuddleRipple &r = ripples[ripple_cursor];
	ripple_cursor = (ripple_cursor + 1) % MAX_PUDDLE_RIPPLES;
	r.world_xz = Vector2(float(p_world_pos.x), float(p_world_pos.z));
	r.age = 0.0f;
	r.max_age = 1.35f;
	r.strength = CLAMP(p_strength, 0.05f, 1.0f);
	r.max_radius = CLAMP(p_max_radius, 0.35f, 4.0f);
	r.active = true;
	dirty = true;
}

void HybridSurfaceWeatherFX::_rebuild_texture() {
	if (fx_image.is_null() || fx_texture.is_null()) {
		return;
	}
	const float half_area = area_size * 0.5f;
	const float cell = area_size / float(MAX(1, resolution));

	for (int z = 0; z < resolution; z++) {
		const float wz = center_xz.y - half_area + (float(z) + 0.5f) * cell;
		const int row = z * resolution;
		for (int x = 0; x < resolution; x++) {
			const float wx = center_xz.x - half_area + (float(x) + 0.5f) * cell;
			float rip_val = 0.0f;
			for (int k = 0; k < MAX_PUDDLE_RIPPLES; k++) {
				const PuddleRipple &pr = ripples[k];
				if (!pr.active) {
					continue;
				}
				const float dx = wx - pr.world_xz.x;
				const float dz = wz - pr.world_xz.y;
				const float d2 = dx * dx + dz * dz;
				if (d2 > pr.max_radius * pr.max_radius) {
					continue;
				}
				const float d = Math::sqrt(d2);
				const float t = pr.age / MAX(0.05f, pr.max_age);
				const float ring_r = t * pr.max_radius;
				const float ring_w = 0.28f;
				const float delta = d - ring_r;
				const float ring = Math::exp(-(delta * delta) / (ring_w * ring_w)) * (1.0f - t) * pr.strength;
				rip_val = MAX(rip_val, ring);
			}
			const int idx = row + x;
			fx_image->set_pixel(x, z, Color(CLAMP(snow_ruts[idx], 0.0f, 1.0f), CLAMP(rip_val, 0.0f, 1.0f), CLAMP(puddle_wetness[idx], 0.0f, 1.0f), 1.0f));
		}
	}
	fx_texture->update(fx_image);
	dirty = false;
}

void HybridSurfaceWeatherFX::step_fx(float p_delta, float p_rain_intensity, float p_snow_intensity, Node *p_weather_occlusion) {
	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;
	_ensure_buffers();
	const float dt = CLAMP(p_delta, 0.0f, 0.25f);
	const HybridWeatherOcclusion *occ = Object::cast_to<HybridWeatherOcclusion>(p_weather_occlusion);

	// Advance active concentric puddle ripples.
	for (int i = 0; i < MAX_PUDDLE_RIPPLES; i++) {
		if (!ripples[i].active) {
			continue;
		}
		ripples[i].age += dt;
		if (ripples[i].age >= ripples[i].max_age) {
			ripples[i].active = false;
		}
		dirty = true;
	}

	// Update puddle wetness and snow track refilling.
	const float half_area = area_size * 0.5f;
	const float cell = area_size / float(MAX(1, resolution));
	const bool has_rain = p_rain_intensity > 0.05f;
	const bool has_snow = p_snow_intensity > 0.05f;

	if (has_rain || has_snow || puddle_dry_rate > 0.0f) {
		for (int z = 0; z < resolution; z++) {
			const float wz = center_xz.y - half_area + (float(z) + 0.5f) * cell;
			const int row = z * resolution;
			for (int x = 0; x < resolution; x++) {
				const int idx = row + x;
				bool sheltered = false;
				if (occ && occ->is_enabled()) {
					const float wx = center_xz.x - half_area + (float(x) + 0.5f) * cell;
					sheltered = occ->is_point_sheltered(Vector3(real_t(wx), real_t(get_global_position().y), real_t(wz)));
				}
				if (has_rain && !sheltered) {
					puddle_wetness.write[idx] = MIN(1.0f, puddle_wetness[idx] + dt * 0.25f * p_rain_intensity);
				} else if (puddle_wetness[idx] > 0.0f) {
					puddle_wetness.write[idx] = MAX(0.0f, puddle_wetness[idx] - dt * puddle_dry_rate);
				}
				if (has_snow && !sheltered && snow_ruts[idx] > 0.0f) {
					snow_ruts.write[idx] = MAX(0.0f, snow_ruts[idx] - dt * snow_refill_rate * p_snow_intensity);
				}
			}
		}
		dirty = true;
	}

	// Spawn random unsheltered raindrop puddle ripples.
	if (has_rain) {
		int spawns = CLAMP(int(Math::ceil(p_rain_intensity * 4.0f)), 1, 6);
		for (int i = 0; i < spawns; i++) {
			float rx = center_xz.x + (_rand01() - 0.5f) * area_size;
			float rz = center_xz.y + (_rand01() - 0.5f) * area_size;
			Vector3 rp = Vector3(real_t(rx), real_t(get_global_position().y), real_t(rz));
			if (!occ || !occ->is_point_sheltered(rp)) {
				spawn_puddle_ripple(rp, 0.5f + 0.5f * _rand01(), 0.9f + 0.7f * _rand01());
			}
		}
	}

	if (dirty) {
		_rebuild_texture();
	}
	if (Time::get_singleton()) {
		last_update_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
	}
}

Dictionary HybridSurfaceWeatherFX::sample_surface_fx_at(const Vector3 &p_world_pos) const {
	Dictionary d;
	const float half_area = area_size * 0.5f;
	const float u = (float(p_world_pos.x) - center_xz.x + half_area) / MAX(0.01f, area_size);
	const float v = (float(p_world_pos.z) - center_xz.y + half_area) / MAX(0.01f, area_size);
	const bool inside = (u >= 0.0f && u < 1.0f && v >= 0.0f && v < 1.0f);
	d["inside_area"] = inside;
	if (!inside || snow_ruts.is_empty()) {
		d["snow_depth"] = 0.0f;
		d["ripple"] = 0.0f;
		d["puddle_wetness"] = 0.0f;
		return d;
	}
	const int gx = CLAMP(int(u * float(resolution)), 0, resolution - 1);
	const int gz = CLAMP(int(v * float(resolution)), 0, resolution - 1);
	const int idx = gz * resolution + gx;
	float rip_val = 0.0f;
	for (int k = 0; k < MAX_PUDDLE_RIPPLES; k++) {
		const PuddleRipple &pr = ripples[k];
		if (!pr.active) {
			continue;
		}
		const float dx = float(p_world_pos.x) - pr.world_xz.x;
		const float dz = float(p_world_pos.z) - pr.world_xz.y;
		const float dist = Math::sqrt(dx * dx + dz * dz);
		const float t = pr.age / MAX(0.05f, pr.max_age);
		const float delta = dist - t * pr.max_radius;
		const float ring = Math::exp(-(delta * delta) / (0.28f * 0.28f)) * (1.0f - t) * pr.strength;
		rip_val = MAX(rip_val, ring);
	}
	d["snow_depth"] = snow_ruts[idx];
	d["ripple"] = rip_val;
	d["puddle_wetness"] = puddle_wetness[idx];
	return d;
}

void HybridSurfaceWeatherFX::apply_to_material(const Ref<ShaderMaterial> &p_material) const {
	if (p_material.is_null() || fx_texture.is_null()) {
		return;
	}
	p_material->set_shader_parameter(SNAME("u_surface_weather_fx_tex"), fx_texture);
	p_material->set_shader_parameter(SNAME("u_surface_weather_fx_center_size"), Vector3(center_xz.x, center_xz.y, area_size));
}

Dictionary HybridSurfaceWeatherFX::get_stats() const {
	int active_rips = 0;
	for (int i = 0; i < MAX_PUDDLE_RIPPLES; i++) {
		if (ripples[i].active) {
			active_rips++;
		}
	}
	Dictionary d;
	d["resolution"] = resolution;
	d["area_size"] = area_size;
	d["center_xz"] = center_xz;
	d["active_puddle_ripples"] = active_rips;
	d["last_update_ms"] = last_update_ms;
	return d;
}

void HybridSurfaceWeatherFX::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_buffers();
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (!enabled) {
				return;
			}
			if (auto_follow_camera && get_viewport() && get_viewport()->get_camera_3d()) {
				recenter(get_viewport()->get_camera_3d()->get_global_position());
			}
			if (dirty) {
				_rebuild_texture();
			}
		} break;
	}
}

void HybridSurfaceWeatherFX::set_enabled(bool p_enabled) { enabled = p_enabled; }
void HybridSurfaceWeatherFX::set_resolution(int p_res) {
	resolution = CLAMP(p_res, 32, 512);
	_ensure_buffers();
}
void HybridSurfaceWeatherFX::set_area_size(float p_size) { area_size = CLAMP(p_size, 8.0f, 128.0f); }
void HybridSurfaceWeatherFX::set_snow_refill_rate(float p_rate) { snow_refill_rate = CLAMP(p_rate, 0.0f, 1.0f); }
void HybridSurfaceWeatherFX::set_puddle_dry_rate(float p_rate) { puddle_dry_rate = CLAMP(p_rate, 0.0f, 1.0f); }
void HybridSurfaceWeatherFX::set_auto_follow_camera(bool p_follow) { auto_follow_camera = p_follow; }

void HybridSurfaceWeatherFX::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridSurfaceWeatherFX::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridSurfaceWeatherFX::is_enabled);
	ClassDB::bind_method(D_METHOD("set_resolution", "resolution"), &HybridSurfaceWeatherFX::set_resolution);
	ClassDB::bind_method(D_METHOD("get_resolution"), &HybridSurfaceWeatherFX::get_resolution);
	ClassDB::bind_method(D_METHOD("set_area_size", "area_size"), &HybridSurfaceWeatherFX::set_area_size);
	ClassDB::bind_method(D_METHOD("get_area_size"), &HybridSurfaceWeatherFX::get_area_size);
	ClassDB::bind_method(D_METHOD("set_snow_refill_rate", "rate"), &HybridSurfaceWeatherFX::set_snow_refill_rate);
	ClassDB::bind_method(D_METHOD("get_snow_refill_rate"), &HybridSurfaceWeatherFX::get_snow_refill_rate);
	ClassDB::bind_method(D_METHOD("set_puddle_dry_rate", "rate"), &HybridSurfaceWeatherFX::set_puddle_dry_rate);
	ClassDB::bind_method(D_METHOD("get_puddle_dry_rate"), &HybridSurfaceWeatherFX::get_puddle_dry_rate);
	ClassDB::bind_method(D_METHOD("set_auto_follow_camera", "follow"), &HybridSurfaceWeatherFX::set_auto_follow_camera);
	ClassDB::bind_method(D_METHOD("is_auto_following_camera"), &HybridSurfaceWeatherFX::is_auto_following_camera);

	ClassDB::bind_method(D_METHOD("recenter", "world_pos"), &HybridSurfaceWeatherFX::recenter);
	ClassDB::bind_method(D_METHOD("clear_surface_fx"), &HybridSurfaceWeatherFX::clear_surface_fx);
	ClassDB::bind_method(D_METHOD("stamp_footprint", "world_pos", "radius", "depth"), &HybridSurfaceWeatherFX::stamp_footprint, DEFVAL(0.38f), DEFVAL(0.9f));
	ClassDB::bind_method(D_METHOD("stamp_trail_segment", "from", "to", "radius", "depth"), &HybridSurfaceWeatherFX::stamp_trail_segment, DEFVAL(0.38f), DEFVAL(0.9f));
	ClassDB::bind_method(D_METHOD("spawn_puddle_ripple", "world_pos", "strength", "max_radius"), &HybridSurfaceWeatherFX::spawn_puddle_ripple, DEFVAL(1.0f), DEFVAL(1.35f));
	ClassDB::bind_method(D_METHOD("step_fx", "delta", "rain_intensity", "snow_intensity", "weather_occlusion"), &HybridSurfaceWeatherFX::step_fx, DEFVAL(0.0f), DEFVAL(0.0f), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("sample_surface_fx_at", "world_pos"), &HybridSurfaceWeatherFX::sample_surface_fx_at);
	ClassDB::bind_method(D_METHOD("get_surface_fx_texture"), &HybridSurfaceWeatherFX::get_surface_fx_texture);
	ClassDB::bind_method(D_METHOD("apply_to_material", "material"), &HybridSurfaceWeatherFX::apply_to_material);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridSurfaceWeatherFX::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "resolution", PROPERTY_HINT_RANGE, "32,512,32"), "set_resolution", "get_resolution");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "area_size", PROPERTY_HINT_RANGE, "8.0,128.0,1.0,suffix:m"), "set_area_size", "get_area_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "snow_refill_rate", PROPERTY_HINT_RANGE, "0.0,1.0,0.005"), "set_snow_refill_rate", "get_snow_refill_rate");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "puddle_dry_rate", PROPERTY_HINT_RANGE, "0.0,1.0,0.005"), "set_puddle_dry_rate", "get_puddle_dry_rate");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_follow_camera"), "set_auto_follow_camera", "is_auto_following_camera");
}

#endif // _3D_DISABLED
