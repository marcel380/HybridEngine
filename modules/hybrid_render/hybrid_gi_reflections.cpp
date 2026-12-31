/**************************************************************************/
/*  hybrid_gi_reflections.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_gi_reflections.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/reflection_probe.h"
#include "scene/3d/world_environment.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

#include <algorithm>
#include <vector>

// ============================================================================
// T028: HybridSoftwareDDGI (Software Dynamic Diffuse GI + Chebyshev Visibility)
// ============================================================================

HybridSoftwareDDGI::HybridSoftwareDDGI() {
	_ensure_probes();
}

void HybridSoftwareDDGI::_ensure_probes() {
	const int total = MAX(1, probe_counts.x * probe_counts.y * probe_counts.z);
	if (probes.size() != total) {
		probes.resize(total);
		update_cursor = 0;
	}
	const int atlas_w = MAX(1, probe_counts.x * probe_counts.z);
	const int atlas_h = MAX(1, probe_counts.y);
	if (irradiance_image.is_null() || irradiance_image->get_width() != atlas_w || irradiance_image->get_height() != atlas_h) {
		irradiance_image = Image::create_empty(atlas_w, atlas_h, false, Image::FORMAT_RGBAF);
		visibility_image = Image::create_empty(atlas_w, atlas_h, false, Image::FORMAT_RGBAF);
		if (irradiance_atlas.is_null()) {
			irradiance_atlas = ImageTexture::create_from_image(irradiance_image);
			visibility_atlas = ImageTexture::create_from_image(visibility_image);
		} else {
			irradiance_atlas->set_image(irradiance_image);
			visibility_atlas->set_image(visibility_image);
		}
	}
}

void HybridSoftwareDDGI::_sync_from_sky_weather() {
	if (!is_inside_tree()) {
		return;
	}
	Node *sky_node = nullptr;
	if (!sky_weather_path.is_empty()) {
		sky_node = get_node_or_null(sky_weather_path);
	} else if (get_parent()) {
		for (int i = 0; i < get_parent()->get_child_count(); i++) {
			Node *c = get_parent()->get_child(i);
			if (c->is_class("HybridSkyWeather3D")) {
				sky_node = c;
				break;
			}
		}
	}
	if (sky_node && sky_node->has_method(SNAME("get_sun_direction"))) {
		sun_direction = Vector3(sky_node->call(SNAME("get_sun_direction"))).normalized();
		float elev = float(sun_direction.y);
		float day_t = CLAMP((elev + 0.08f) / 0.30f, 0.0f, 1.0f);
		float sunset_t = CLAMP(1.0f - Math::abs(elev - 0.06f) / 0.22f, 0.0f, 1.0f);
		sun_color = Color(1.0f, 0.95f, 0.88f).lerp(Color(1.0f, 0.54f, 0.26f), sunset_t * 0.8f);
		sky_color = Color(0.03f, 0.05f, 0.11f).lerp(Color(0.28f, 0.48f, 0.78f), day_t);
		float clouds = sky_node->has_method(SNAME("get_cloud_coverage")) ? float(sky_node->call(SNAME("get_cloud_coverage"))) : 0.3f;
		sky_energy = MAX(0.12f, day_t * (1.0f - clouds * 0.45f) + 0.15f);
	}
}

Vector3 HybridSoftwareDDGI::_get_probe_world_pos(int p_x, int p_y, int p_z) const {
	Vector3 origin = is_inside_tree() ? get_global_position() : get_position();
	Vector3 half = volume_size * 0.5f;
	float tx = (probe_counts.x > 1) ? (float(p_x) / float(probe_counts.x - 1)) : 0.5f;
	float ty = (probe_counts.y > 1) ? (float(p_y) / float(probe_counts.y - 1)) : 0.5f;
	float tz = (probe_counts.z > 1) ? (float(p_z) / float(probe_counts.z - 1)) : 0.5f;
	return origin - half + Vector3(tx * volume_size.x, ty * volume_size.y, tz * volume_size.z);
}

void HybridSoftwareDDGI::_update_single_probe(int p_index, int p_x, int p_y, int p_z, PhysicsDirectSpaceState3D *p_space) {
	const Vector3 pos = _get_probe_world_pos(p_x, p_y, p_z);
	const int n_rays = CLAMP(rays_per_probe, 4, 64);

	Vector3 accum_irr;
	float accum_dist = 0.0f;
	float accum_dist2 = 0.0f;
	int sky_hits = 0;

	PS3DT::RayParameters rp;
	rp.collision_mask = collision_mask;
	rp.collide_with_bodies = true;
	rp.collide_with_areas = false;
	PS3DT::RayResult rr;

	const Vector3 sun_v = Vector3(sun_color.r, sun_color.g, sun_color.b);
	const Vector3 sky_v = Vector3(sky_color.r, sky_color.g, sky_color.b);
	const Vector3 gnd_v = Vector3(ground_albedo.r, ground_albedo.g, ground_albedo.b);
	const float sun_up = CLAMP(float(sun_direction.y) * 2.5f + 0.15f, 0.0f, 1.0f);

	// Fibonacci sphere distribution for uniform probe hemisphere/sphere sampling.
	const float golden_angle = float(Math::PI) * (3.0f - Math::sqrt(5.0f));
	for (int i = 0; i < n_rays; i++) {
		float y = 1.0f - (float(i) + 0.5f) * (2.0f / float(n_rays));
		float radius = Math::sqrt(MAX(0.0f, 1.0f - y * y));
		float theta = golden_angle * float(i);
		Vector3 dir = Vector3(Math::cos(theta) * radius, y, Math::sin(theta) * radius).normalized();

		float hit_dist = max_ray_distance;
		bool hit = false;
		Vector3 hit_n = -dir;
		if (p_space) {
			rp.from = pos;
			rp.to = pos + dir * real_t(max_ray_distance);
			if (p_space->intersect_ray(rp, rr)) {
				hit = true;
				hit_dist = CLAMP(float(pos.distance_to(rr.position)), 0.05f, max_ray_distance);
				hit_n = rr.normal;
			}
		}

		if (!hit) {
			if (dir.y >= -0.05f) {
				sky_hits++;
				float sun_align = MAX(0.0f, float(dir.dot(sun_direction)));
				accum_irr += (sky_v + sun_v * (0.28f * sun_align * sun_up)) * sky_energy;
			} else {
				accum_irr += gnd_v * (sky_v * 0.6f + sun_v * (0.45f * sun_up)) * sky_energy;
			}
		} else {
			// Single-bounce Lambertian diffuse reflection off hit geometry.
			float ndl = MAX(0.0f, float(hit_n.dot(sun_direction)));
			Vector3 bounce = gnd_v * (sun_v * (ndl * sun_up * 1.15f) + sky_v * 0.25f) * (sky_energy * bounce_intensity);
			accum_irr += bounce;
		}
		accum_dist += hit_dist;
		accum_dist2 += hit_dist * hit_dist;
	}

	const float inv_n = 1.0f / float(n_rays);
	const Vector3 new_irr = accum_irr * inv_n;
	const float new_m = accum_dist * inv_n;
	const float new_m2 = accum_dist2 * inv_n;
	const float new_sky_vis = float(sky_hits) * inv_n;

	ProbeData &pd = probes.write[p_index];
	if (!pd.initialized) {
		pd.irradiance = new_irr;
		pd.mean_dist = new_m;
		pd.mean_dist_sq = new_m2;
		pd.sky_visibility = new_sky_vis;
		pd.initialized = true;
	} else {
		const float h = CLAMP(hysteresis, 0.0f, 0.98f);
		pd.irradiance = pd.irradiance.lerp(new_irr, 1.0f - h);
		pd.mean_dist = Math::lerp(pd.mean_dist, new_m, 1.0f - h);
		pd.mean_dist_sq = Math::lerp(pd.mean_dist_sq, new_m2, 1.0f - h);
		pd.sky_visibility = Math::lerp(pd.sky_visibility, new_sky_vis, 1.0f - h);
	}
}

void HybridSoftwareDDGI::_upload_atlases() {
	if (irradiance_image.is_null() || visibility_image.is_null()) {
		return;
	}
	for (int y = 0; y < probe_counts.y; y++) {
		for (int z = 0; z < probe_counts.z; z++) {
			for (int x = 0; x < probe_counts.x; x++) {
				int idx = (y * probe_counts.z + z) * probe_counts.x + x;
				const ProbeData &pd = probes[idx];
				int ax = z * probe_counts.x + x;
				irradiance_image->set_pixel(ax, y, Color(pd.irradiance.x, pd.irradiance.y, pd.irradiance.z, pd.sky_visibility));
				visibility_image->set_pixel(ax, y, Color(pd.mean_dist, pd.mean_dist_sq, pd.sky_visibility, 1.0f));
			}
		}
	}
	irradiance_atlas->update(irradiance_image);
	visibility_atlas->update(visibility_image);
}

void HybridSoftwareDDGI::step_update(int p_max_probes) {
	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;
	_ensure_probes();
	_sync_from_sky_weather();

	const int total = probes.size();
	const int count = (p_max_probes > 0) ? MIN(p_max_probes, total) : MIN(probes_per_frame, total);
	PhysicsDirectSpaceState3D *space = (is_inside_tree() && get_world_3d().is_valid()) ? get_world_3d()->get_direct_space_state() : nullptr;

	for (int i = 0; i < count; i++) {
		int idx = (update_cursor + i) % total;
		int px = idx % probe_counts.x;
		int pz = (idx / probe_counts.x) % probe_counts.z;
		int py = idx / (probe_counts.x * probe_counts.z);
		_update_single_probe(idx, px, py, pz, space);
	}
	update_cursor = (update_cursor + count) % total;
	last_probes_updated = count;

	_upload_atlases();
	if (Time::get_singleton()) {
		last_update_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
	}
}

void HybridSoftwareDDGI::rebuild_all_probes() {
	_ensure_probes();
	for (int i = 0; i < probes.size(); i++) {
		probes.write[i].initialized = false;
	}
	step_update(probes.size());
}

Color HybridSoftwareDDGI::sample_irradiance(const Vector3 &p_world_pos, const Vector3 &p_normal) const {
	if (probes.is_empty()) {
		return sky_color * 0.35f;
	}
	const Vector3 origin = is_inside_tree() ? get_global_position() : get_position();
	const Vector3 biased_pos = p_world_pos + p_normal.normalized() * real_t(normal_bias);
	const Vector3 rel = (biased_pos - (origin - volume_size * 0.5f));

	const float gx = CLAMP(float(rel.x) / MAX(0.01f, float(volume_size.x)) * float(MAX(1, probe_counts.x - 1)), 0.0f, float(MAX(0, probe_counts.x - 1)));
	const float gy = CLAMP(float(rel.y) / MAX(0.01f, float(volume_size.y)) * float(MAX(1, probe_counts.y - 1)), 0.0f, float(MAX(0, probe_counts.y - 1)));
	const float gz = CLAMP(float(rel.z) / MAX(0.01f, float(volume_size.z)) * float(MAX(1, probe_counts.z - 1)), 0.0f, float(MAX(0, probe_counts.z - 1)));

	const int x0 = CLAMP(int(Math::floor(gx)), 0, probe_counts.x - 1);
	const int y0 = CLAMP(int(Math::floor(gy)), 0, probe_counts.y - 1);
	const int z0 = CLAMP(int(Math::floor(gz)), 0, probe_counts.z - 1);
	const int x1 = MIN(x0 + 1, probe_counts.x - 1);
	const int y1 = MIN(y0 + 1, probe_counts.y - 1);
	const int z1 = MIN(z0 + 1, probe_counts.z - 1);
	const float tx = gx - float(x0);
	const float ty = gy - float(y0);
	const float tz = gz - float(z0);

	Vector3 sum_irr;
	float sum_w = 0.0f;

	for (int dy = 0; dy <= 1; dy++) {
		int py = dy ? y1 : y0;
		float wy = dy ? ty : (1.0f - ty);
		for (int dz = 0; dz <= 1; dz++) {
			int pz = dz ? z1 : z0;
			float wz = dz ? tz : (1.0f - tz);
			for (int dx = 0; dx <= 1; dx++) {
				int px = dx ? x1 : x0;
				float wx = dx ? tx : (1.0f - tx);
				int idx = (py * probe_counts.z + pz) * probe_counts.x + px;
				const ProbeData &pd = probes[idx];
				Vector3 ppos = _get_probe_world_pos(px, py, pz);
				Vector3 to_probe = ppos - biased_pos;
				float dist = float(to_probe.length());
				Vector3 dir = dist > 1e-4f ? (to_probe / real_t(dist)) : Vector3(0, 1, 0);

				// Smooth backface weight.
				float backface_w = Math::pow(CLAMP((float(dir.dot(p_normal)) + 1.0f) * 0.5f, 0.02f, 1.0f), 2.0f);

				// Chebyshev upper-bound visibility test to prevent light bleeding through walls!
				float cheb_w = 1.0f;
				if (dist > pd.mean_dist) {
					float variance = MAX(0.01f, pd.mean_dist_sq - pd.mean_dist * pd.mean_dist);
					float d_diff = dist - pd.mean_dist;
					cheb_w = variance / (variance + d_diff * d_diff);
					cheb_w = CLAMP(cheb_w * cheb_w * cheb_w, 0.01f, 1.0f);
				}

				float w = MAX(1e-5f, wx * wy * wz * backface_w * cheb_w);
				sum_irr += pd.irradiance * w;
				sum_w += w;
			}
		}
	}

	Vector3 final_irr = (sum_w > 1e-6f) ? (sum_irr / sum_w) : Vector3(sky_color.r, sky_color.g, sky_color.b) * 0.35f;
	return Color(final_irr.x, final_irr.y, final_irr.z, 1.0f);
}

Dictionary HybridSoftwareDDGI::get_stats() const {
	Dictionary d;
	d["enabled"] = enabled;
	d["probe_counts"] = probe_counts;
	d["total_probes"] = probes.size();
	d["probes_updated_last_step"] = last_probes_updated;
	d["rays_per_probe"] = rays_per_probe;
	d["last_update_ms"] = last_update_ms;
	d["hardware_rt_used"] = false;
	d["chebyshev_visibility"] = true;
	return d;
}

void HybridSoftwareDDGI::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_probes();
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (enabled && !Engine::get_singleton()->is_editor_hint()) {
				step_update();
			}
		} break;
	}
}

void HybridSoftwareDDGI::set_enabled(bool p_enabled) { enabled = p_enabled; }
void HybridSoftwareDDGI::set_probe_counts(const Vector3i &p_counts) {
	probe_counts = Vector3i(CLAMP(p_counts.x, 2, 24), CLAMP(p_counts.y, 2, 12), CLAMP(p_counts.z, 2, 24));
	_ensure_probes();
}
void HybridSoftwareDDGI::set_volume_size(const Vector3 &p_size) {
	volume_size = Vector3(MAX(2.0f, float(p_size.x)), MAX(2.0f, float(p_size.y)), MAX(2.0f, float(p_size.z)));
}
void HybridSoftwareDDGI::set_rays_per_probe(int p_rays) { rays_per_probe = CLAMP(p_rays, 4, 64); }
void HybridSoftwareDDGI::set_probes_per_frame(int p_count) { probes_per_frame = CLAMP(p_count, 1, 512); }
void HybridSoftwareDDGI::set_max_ray_distance(float p_dist) { max_ray_distance = CLAMP(p_dist, 2.0f, 128.0f); }
void HybridSoftwareDDGI::set_hysteresis(float p_h) { hysteresis = CLAMP(p_h, 0.0f, 0.98f); }
void HybridSoftwareDDGI::set_bounce_intensity(float p_intensity) { bounce_intensity = CLAMP(p_intensity, 0.0f, 3.0f); }
void HybridSoftwareDDGI::set_sky_weather_path(const NodePath &p_path) { sky_weather_path = p_path; }

void HybridSoftwareDDGI::set_sky_lighting(const Vector3 &p_sun_dir, const Color &p_sun_color, const Color &p_sky_color, float p_energy) {
	sun_direction = p_sun_dir.length_squared() > 1e-6f ? p_sun_dir.normalized() : Vector3(0.35f, 0.78f, -0.52f);
	sun_color = p_sun_color;
	sky_color = p_sky_color;
	sky_energy = CLAMP(p_energy, 0.0f, 4.0f);
}

void HybridSoftwareDDGI::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridSoftwareDDGI::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridSoftwareDDGI::is_enabled);
	ClassDB::bind_method(D_METHOD("set_probe_counts", "counts"), &HybridSoftwareDDGI::set_probe_counts);
	ClassDB::bind_method(D_METHOD("get_probe_counts"), &HybridSoftwareDDGI::get_probe_counts);
	ClassDB::bind_method(D_METHOD("set_volume_size", "size"), &HybridSoftwareDDGI::set_volume_size);
	ClassDB::bind_method(D_METHOD("get_volume_size"), &HybridSoftwareDDGI::get_volume_size);
	ClassDB::bind_method(D_METHOD("set_rays_per_probe", "rays"), &HybridSoftwareDDGI::set_rays_per_probe);
	ClassDB::bind_method(D_METHOD("get_rays_per_probe"), &HybridSoftwareDDGI::get_rays_per_probe);
	ClassDB::bind_method(D_METHOD("set_probes_per_frame", "count"), &HybridSoftwareDDGI::set_probes_per_frame);
	ClassDB::bind_method(D_METHOD("get_probes_per_frame"), &HybridSoftwareDDGI::get_probes_per_frame);
	ClassDB::bind_method(D_METHOD("set_max_ray_distance", "distance"), &HybridSoftwareDDGI::set_max_ray_distance);
	ClassDB::bind_method(D_METHOD("get_max_ray_distance"), &HybridSoftwareDDGI::get_max_ray_distance);
	ClassDB::bind_method(D_METHOD("set_hysteresis", "hysteresis"), &HybridSoftwareDDGI::set_hysteresis);
	ClassDB::bind_method(D_METHOD("get_hysteresis"), &HybridSoftwareDDGI::get_hysteresis);
	ClassDB::bind_method(D_METHOD("set_bounce_intensity", "intensity"), &HybridSoftwareDDGI::set_bounce_intensity);
	ClassDB::bind_method(D_METHOD("get_bounce_intensity"), &HybridSoftwareDDGI::get_bounce_intensity);
	ClassDB::bind_method(D_METHOD("set_sky_weather_path", "path"), &HybridSoftwareDDGI::set_sky_weather_path);
	ClassDB::bind_method(D_METHOD("get_sky_weather_path"), &HybridSoftwareDDGI::get_sky_weather_path);

	ClassDB::bind_method(D_METHOD("set_sky_lighting", "sun_dir", "sun_color", "sky_color", "energy"), &HybridSoftwareDDGI::set_sky_lighting, DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("step_update", "max_probes"), &HybridSoftwareDDGI::step_update, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("rebuild_all_probes"), &HybridSoftwareDDGI::rebuild_all_probes);
	ClassDB::bind_method(D_METHOD("sample_irradiance", "world_pos", "normal"), &HybridSoftwareDDGI::sample_irradiance, DEFVAL(Vector3(0.0f, 1.0f, 0.0f)));
	ClassDB::bind_method(D_METHOD("get_irradiance_atlas"), &HybridSoftwareDDGI::get_irradiance_atlas);
	ClassDB::bind_method(D_METHOD("get_visibility_atlas"), &HybridSoftwareDDGI::get_visibility_atlas);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridSoftwareDDGI::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3I, "probe_counts"), "set_probe_counts", "get_probe_counts");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "volume_size"), "set_volume_size", "get_volume_size");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "rays_per_probe", PROPERTY_HINT_RANGE, "4,64,4"), "set_rays_per_probe", "get_rays_per_probe");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "probes_per_frame", PROPERTY_HINT_RANGE, "1,512,1"), "set_probes_per_frame", "get_probes_per_frame");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_ray_distance", PROPERTY_HINT_RANGE, "2.0,128.0,1.0,suffix:m"), "set_max_ray_distance", "get_max_ray_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hysteresis", PROPERTY_HINT_RANGE, "0.0,0.98,0.01"), "set_hysteresis", "get_hysteresis");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bounce_intensity", PROPERTY_HINT_RANGE, "0.0,3.0,0.05"), "set_bounce_intensity", "get_bounce_intensity");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "sky_weather_path"), "set_sky_weather_path", "get_sky_weather_path");
}

// ============================================================================
// T029: HybridReflectionBlender
// ============================================================================

void HybridReflectionBlender::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && !world_environment_path.is_empty()) {
		if (WorldEnvironment *we = Object::cast_to<WorldEnvironment>(get_node_or_null(world_environment_path))) {
			apply_to_environment(we->get_environment());
		}
	}
}

void HybridReflectionBlender::register_probe(ReflectionProbe *p_probe) {
	ERR_FAIL_NULL(p_probe);
	ObjectID id = p_probe->get_instance_id();
	if (!registered_probes.has(id)) {
		registered_probes.push_back(id);
	}
}

void HybridReflectionBlender::clear_probes() {
	registered_probes.clear();
}

void HybridReflectionBlender::apply_to_environment(const Ref<Environment> &p_env) const {
	if (p_env.is_null() || !enabled) {
		return;
	}
	p_env->set_ssr_enabled(ssr_enabled);
	p_env->set_ssr_max_steps(ssr_max_steps);
	p_env->set_ssr_fade_in(0.15f);
	p_env->set_ssr_fade_out(2.0f);
	p_env->set_ssr_depth_tolerance(0.22f);
}

Dictionary HybridReflectionBlender::evaluate_blend_weights(const Vector2 &p_screen_uv, float p_roughness, const Vector3 &p_world_pos) const {
	const float edge_dist = MIN(MIN(float(p_screen_uv.x), 1.0f - float(p_screen_uv.x)), MIN(float(p_screen_uv.y), 1.0f - float(p_screen_uv.y)));
	const float edge_factor = CLAMP(edge_dist / MAX(0.01f, edge_fade_margin), 0.0f, 1.0f);
	const float smooth_edge = edge_factor * edge_factor * (3.0f - 2.0f * edge_factor);

	const float rough_factor = CLAMP(1.0f - (p_roughness / MAX(0.05f, ssr_max_roughness)), 0.0f, 1.0f);
	float ssr_w = (enabled && ssr_enabled) ? (smooth_edge * rough_factor) : 0.0f;

	float planar_w = 0.0f;
	if (enabled && planar_reflection_enabled) {
		float dy = Math::abs(float(p_world_pos.y) - planar_plane_y);
		float h_fade = CLAMP(1.0f - dy / MAX(0.1f, planar_blend_height_margin), 0.0f, 1.0f);
		planar_w = h_fade * (1.0f - CLAMP(p_roughness * 1.4f, 0.0f, 1.0f));
		// Planar reflection smoothly dominates near water/mirror plane, avoiding SSR edge cuts.
		ssr_w *= (1.0f - planar_w * 0.85f);
	}

	bool inside_probe = false;
	for (int i = 0; i < registered_probes.size(); i++) {
		if (ReflectionProbe *rp = Object::cast_to<ReflectionProbe>(ObjectDB::get_instance(registered_probes[i]))) {
			if (rp->is_inside_tree()) {
				Vector3 half = rp->get_size() * 0.5f;
				Vector3 lp = rp->to_local(p_world_pos);
				if (Math::abs(lp.x) <= half.x && Math::abs(lp.y) <= half.y && Math::abs(lp.z) <= half.z) {
					inside_probe = true;
					break;
				}
			}
		}
	}

	const float remain = CLAMP(1.0f - (ssr_w + planar_w), 0.0f, 1.0f);
	const float probe_w = inside_probe ? (remain * 0.85f) : (registered_probes.is_empty() ? 0.0f : remain * 0.35f);
	const float sky_w = MAX(0.0f, remain - probe_w);

	Dictionary d;
	d["ssr_weight"] = ssr_w;
	d["planar_weight"] = planar_w;
	d["probe_weight"] = probe_w;
	d["sky_weight"] = sky_w;
	d["edge_fade_factor"] = smooth_edge;
	d["inside_probe"] = inside_probe;
	return d;
}

String HybridReflectionBlender::get_blend_shader_snippet() {
	return String(R"GLSL(
// HybridReflectionBlender: smooth screen-edge SSR -> ReflectionProbe/Planar fallback.
vec3 hybrid_blend_reflection(vec3 ssr_col, vec3 probe_col, vec3 planar_col, vec2 screen_uv, float roughness, float planar_w, float edge_margin) {
	float ed = min(min(screen_uv.x, 1.0 - screen_uv.x), min(screen_uv.y, 1.0 - screen_uv.y));
	float ef = smoothstep(0.0, max(0.01, edge_margin), ed);
	float ssr_w = ef * clamp(1.0 - roughness / 0.45, 0.0, 1.0) * (1.0 - planar_w * 0.85);
	vec3 base_ref = mix(probe_col, ssr_col, ssr_w);
	return mix(base_ref, planar_col, clamp(planar_w, 0.0, 1.0));
}
)GLSL");
}

Dictionary HybridReflectionBlender::get_stats() const {
	Dictionary d;
	d["enabled"] = enabled;
	d["ssr_enabled"] = ssr_enabled;
	d["ssr_max_steps"] = ssr_max_steps;
	d["edge_fade_margin"] = edge_fade_margin;
	d["planar_reflection_enabled"] = planar_reflection_enabled;
	d["registered_probes"] = registered_probes.size();
	return d;
}

void HybridReflectionBlender::set_enabled(bool p_enabled) { enabled = p_enabled; }
void HybridReflectionBlender::set_ssr_enabled(bool p_enabled) { ssr_enabled = p_enabled; }
void HybridReflectionBlender::set_ssr_max_steps(int p_steps) { ssr_max_steps = CLAMP(p_steps, 8, 128); }
void HybridReflectionBlender::set_edge_fade_margin(float p_margin) { edge_fade_margin = CLAMP(p_margin, 0.02f, 0.45f); }
void HybridReflectionBlender::set_ssr_max_roughness(float p_roughness) { ssr_max_roughness = CLAMP(p_roughness, 0.05f, 1.0f); }
void HybridReflectionBlender::set_planar_reflection_enabled(bool p_enabled) { planar_reflection_enabled = p_enabled; }
void HybridReflectionBlender::set_planar_plane_y(float p_y) { planar_plane_y = p_y; }
void HybridReflectionBlender::set_world_environment_path(const NodePath &p_path) { world_environment_path = p_path; }

void HybridReflectionBlender::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridReflectionBlender::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridReflectionBlender::is_enabled);
	ClassDB::bind_method(D_METHOD("set_ssr_enabled", "enabled"), &HybridReflectionBlender::set_ssr_enabled);
	ClassDB::bind_method(D_METHOD("is_ssr_enabled"), &HybridReflectionBlender::is_ssr_enabled);
	ClassDB::bind_method(D_METHOD("set_ssr_max_steps", "steps"), &HybridReflectionBlender::set_ssr_max_steps);
	ClassDB::bind_method(D_METHOD("get_ssr_max_steps"), &HybridReflectionBlender::get_ssr_max_steps);
	ClassDB::bind_method(D_METHOD("set_edge_fade_margin", "margin"), &HybridReflectionBlender::set_edge_fade_margin);
	ClassDB::bind_method(D_METHOD("get_edge_fade_margin"), &HybridReflectionBlender::get_edge_fade_margin);
	ClassDB::bind_method(D_METHOD("set_ssr_max_roughness", "roughness"), &HybridReflectionBlender::set_ssr_max_roughness);
	ClassDB::bind_method(D_METHOD("get_ssr_max_roughness"), &HybridReflectionBlender::get_ssr_max_roughness);
	ClassDB::bind_method(D_METHOD("set_planar_reflection_enabled", "enabled"), &HybridReflectionBlender::set_planar_reflection_enabled);
	ClassDB::bind_method(D_METHOD("is_planar_reflection_enabled"), &HybridReflectionBlender::is_planar_reflection_enabled);
	ClassDB::bind_method(D_METHOD("set_planar_plane_y", "plane_y"), &HybridReflectionBlender::set_planar_plane_y);
	ClassDB::bind_method(D_METHOD("get_planar_plane_y"), &HybridReflectionBlender::get_planar_plane_y);
	ClassDB::bind_method(D_METHOD("set_world_environment_path", "path"), &HybridReflectionBlender::set_world_environment_path);
	ClassDB::bind_method(D_METHOD("get_world_environment_path"), &HybridReflectionBlender::get_world_environment_path);

	ClassDB::bind_method(D_METHOD("register_probe", "probe"), &HybridReflectionBlender::register_probe);
	ClassDB::bind_method(D_METHOD("clear_probes"), &HybridReflectionBlender::clear_probes);
	ClassDB::bind_method(D_METHOD("apply_to_environment", "environment"), &HybridReflectionBlender::apply_to_environment);
	ClassDB::bind_method(D_METHOD("evaluate_blend_weights", "screen_uv", "roughness", "world_pos"), &HybridReflectionBlender::evaluate_blend_weights);
	ClassDB::bind_static_method("HybridReflectionBlender", D_METHOD("get_blend_shader_snippet"), &HybridReflectionBlender::get_blend_shader_snippet);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridReflectionBlender::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "ssr_enabled"), "set_ssr_enabled", "is_ssr_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "ssr_max_steps", PROPERTY_HINT_RANGE, "8,128,4"), "set_ssr_max_steps", "get_ssr_max_steps");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "edge_fade_margin", PROPERTY_HINT_RANGE, "0.02,0.45,0.01"), "set_edge_fade_margin", "get_edge_fade_margin");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ssr_max_roughness", PROPERTY_HINT_RANGE, "0.05,1.0,0.01"), "set_ssr_max_roughness", "get_ssr_max_roughness");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "planar_reflection_enabled"), "set_planar_reflection_enabled", "is_planar_reflection_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "planar_plane_y"), "set_planar_plane_y", "get_planar_plane_y");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "world_environment_path"), "set_world_environment_path", "get_world_environment_path");
}

// ============================================================================
// T030: HybridFroxelFogController
// ============================================================================

void HybridFroxelFogController::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (!world_environment_path.is_empty()) {
				if (WorldEnvironment *we = Object::cast_to<WorldEnvironment>(get_node_or_null(world_environment_path))) {
					apply_to_environment(we->get_environment());
				}
			}
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (enabled && !Engine::get_singleton()->is_editor_hint()) {
				Vector3 cam_pos = get_global_position();
				if (get_viewport() && get_viewport()->get_camera_3d()) {
					cam_pos = get_viewport()->get_camera_3d()->get_global_position();
				}
				update_froxel_lights(cam_pos);
			}
		} break;
	}
}

void HybridFroxelFogController::register_local_light(Light3D *p_light) {
	ERR_FAIL_NULL(p_light);
	if (Object::cast_to<DirectionalLight3D>(p_light)) {
		return;
	}
	ObjectID id = p_light->get_instance_id();
	if (!tracked_lights.has(id)) {
		tracked_lights.push_back(id);
	}
}

int HybridFroxelFogController::collect_local_lights(Node *p_root) {
	ERR_FAIL_NULL_V(p_root, 0);
	int before = tracked_lights.size();
	Vector<Node *> stack;
	stack.push_back(p_root);
	while (!stack.is_empty()) {
		Node *n = stack[stack.size() - 1];
		stack.resize(stack.size() - 1);
		if (Light3D *l = Object::cast_to<Light3D>(n)) {
			if (!Object::cast_to<DirectionalLight3D>(l)) {
				register_local_light(l);
			}
		}
		for (int i = 0; i < n->get_child_count(); i++) {
			stack.push_back(n->get_child(i));
		}
	}
	return tracked_lights.size() - before;
}

void HybridFroxelFogController::clear_local_lights() {
	tracked_lights.clear();
}

void HybridFroxelFogController::apply_to_environment(const Ref<Environment> &p_env) const {
	if (p_env.is_null()) {
		return;
	}
	p_env->set_volumetric_fog_enabled(enabled);
	p_env->set_volumetric_fog_density(base_fog_density);
	p_env->set_volumetric_fog_length(froxel_far_clip);
	p_env->set_volumetric_fog_anisotropy(anisotropy);
	p_env->set_volumetric_fog_temporal_reprojection_enabled(temporal_reprojection);
}

Dictionary HybridFroxelFogController::update_froxel_lights(const Vector3 &p_camera_pos) {
	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;

	if (!light_lod_manager_path.is_empty() && is_inside_tree()) {
		if (Node *lod = get_node_or_null(light_lod_manager_path)) {
			collect_local_lights(lod);
		}
	}

	struct LightRank {
		Light3D *light = nullptr;
		float dist = 0.0f;
		bool operator<(const LightRank &p_o) const { return dist < p_o.dist; }
	};
	std::vector<LightRank> active_list;
	Vector<ObjectID> alive;

	for (int i = 0; i < tracked_lights.size(); i++) {
		Light3D *l = Object::cast_to<Light3D>(ObjectDB::get_instance(tracked_lights[i]));
		if (!l || !l->is_inside_tree()) {
			continue;
		}
		alive.push_back(tracked_lights[i]);
		if (!l->is_visible_in_tree()) {
			l->set_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY, 0.0f);
			continue;
		}
		float dist = float(l->get_global_position().distance_to(p_camera_pos));
		active_list.push_back({ l, dist });
	}
	tracked_lights = alive;
	std::sort(active_list.begin(), active_list.end());

	int froxel_used = 0;
	for (size_t i = 0; i < active_list.size(); i++) {
		Light3D *l = active_list[i].light;
		float dist = active_list[i].dist;
		if (enabled && dist < froxel_far_clip && froxel_used < max_volumetric_lights) {
			float fade = CLAMP(1.0f - (dist / MAX(1.0f, froxel_far_clip)), 0.0f, 1.0f);
			l->set_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY, light_scattering_energy * fade);
			froxel_used++;
		} else {
			l->set_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY, 0.0f);
		}
	}

	last_active_froxel_lights = froxel_used;
	// RX 580 calibrated froxel pass estimate (base temporal froxel + per-light scattering injection).
	last_estimated_gpu_ms = enabled ? (0.38f + float(froxel_used) * 0.065f) : 0.0f;
	if (Time::get_singleton()) {
		last_update_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
	}
	return get_stats();
}

Dictionary HybridFroxelFogController::get_stats() const {
	Dictionary d;
	d["enabled"] = enabled;
	d["tracked_lights"] = tracked_lights.size();
	d["froxel_lights_active"] = last_active_froxel_lights;
	d["max_volumetric_lights"] = max_volumetric_lights;
	d["froxel_far_clip"] = froxel_far_clip;
	d["estimated_gpu_ms"] = last_estimated_gpu_ms;
	d["gpu_budget_ms"] = gpu_budget_ms;
	d["within_budget"] = last_estimated_gpu_ms <= gpu_budget_ms;
	d["last_cpu_update_ms"] = last_update_ms;
	return d;
}

void HybridFroxelFogController::set_enabled(bool p_enabled) { enabled = p_enabled; }
void HybridFroxelFogController::set_max_volumetric_lights(int p_max) { max_volumetric_lights = CLAMP(p_max, 0, 32); }
void HybridFroxelFogController::set_froxel_far_clip(float p_clip) { froxel_far_clip = CLAMP(p_clip, 8.0f, 320.0f); }
void HybridFroxelFogController::set_base_fog_density(float p_density) { base_fog_density = CLAMP(p_density, 0.0f, 0.25f); }
void HybridFroxelFogController::set_light_scattering_energy(float p_energy) { light_scattering_energy = CLAMP(p_energy, 0.0f, 4.0f); }
void HybridFroxelFogController::set_anisotropy(float p_aniso) { anisotropy = CLAMP(p_aniso, -0.9f, 0.9f); }
void HybridFroxelFogController::set_gpu_budget_ms(float p_ms) { gpu_budget_ms = CLAMP(p_ms, 0.2f, 8.0f); }
void HybridFroxelFogController::set_temporal_reprojection(bool p_reproj) { temporal_reprojection = p_reproj; }
void HybridFroxelFogController::set_light_lod_manager_path(const NodePath &p_path) { light_lod_manager_path = p_path; }
void HybridFroxelFogController::set_world_environment_path(const NodePath &p_path) { world_environment_path = p_path; }

void HybridFroxelFogController::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridFroxelFogController::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridFroxelFogController::is_enabled);
	ClassDB::bind_method(D_METHOD("set_max_volumetric_lights", "max_lights"), &HybridFroxelFogController::set_max_volumetric_lights);
	ClassDB::bind_method(D_METHOD("get_max_volumetric_lights"), &HybridFroxelFogController::get_max_volumetric_lights);
	ClassDB::bind_method(D_METHOD("set_froxel_far_clip", "far_clip"), &HybridFroxelFogController::set_froxel_far_clip);
	ClassDB::bind_method(D_METHOD("get_froxel_far_clip"), &HybridFroxelFogController::get_froxel_far_clip);
	ClassDB::bind_method(D_METHOD("set_base_fog_density", "density"), &HybridFroxelFogController::set_base_fog_density);
	ClassDB::bind_method(D_METHOD("get_base_fog_density"), &HybridFroxelFogController::get_base_fog_density);
	ClassDB::bind_method(D_METHOD("set_light_scattering_energy", "energy"), &HybridFroxelFogController::set_light_scattering_energy);
	ClassDB::bind_method(D_METHOD("get_light_scattering_energy"), &HybridFroxelFogController::get_light_scattering_energy);
	ClassDB::bind_method(D_METHOD("set_anisotropy", "anisotropy"), &HybridFroxelFogController::set_anisotropy);
	ClassDB::bind_method(D_METHOD("get_anisotropy"), &HybridFroxelFogController::get_anisotropy);
	ClassDB::bind_method(D_METHOD("set_gpu_budget_ms", "budget_ms"), &HybridFroxelFogController::set_gpu_budget_ms);
	ClassDB::bind_method(D_METHOD("get_gpu_budget_ms"), &HybridFroxelFogController::get_gpu_budget_ms);
	ClassDB::bind_method(D_METHOD("set_temporal_reprojection", "enabled"), &HybridFroxelFogController::set_temporal_reprojection);
	ClassDB::bind_method(D_METHOD("is_temporal_reprojection"), &HybridFroxelFogController::is_temporal_reprojection);
	ClassDB::bind_method(D_METHOD("set_light_lod_manager_path", "path"), &HybridFroxelFogController::set_light_lod_manager_path);
	ClassDB::bind_method(D_METHOD("get_light_lod_manager_path"), &HybridFroxelFogController::get_light_lod_manager_path);
	ClassDB::bind_method(D_METHOD("set_world_environment_path", "path"), &HybridFroxelFogController::set_world_environment_path);
	ClassDB::bind_method(D_METHOD("get_world_environment_path"), &HybridFroxelFogController::get_world_environment_path);

	ClassDB::bind_method(D_METHOD("register_local_light", "light"), &HybridFroxelFogController::register_local_light);
	ClassDB::bind_method(D_METHOD("collect_local_lights", "root"), &HybridFroxelFogController::collect_local_lights);
	ClassDB::bind_method(D_METHOD("clear_local_lights"), &HybridFroxelFogController::clear_local_lights);
	ClassDB::bind_method(D_METHOD("apply_to_environment", "environment"), &HybridFroxelFogController::apply_to_environment);
	ClassDB::bind_method(D_METHOD("update_froxel_lights", "camera_pos"), &HybridFroxelFogController::update_froxel_lights);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridFroxelFogController::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_volumetric_lights", PROPERTY_HINT_RANGE, "0,32,1"), "set_max_volumetric_lights", "get_max_volumetric_lights");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "froxel_far_clip", PROPERTY_HINT_RANGE, "8.0,320.0,4.0,suffix:m"), "set_froxel_far_clip", "get_froxel_far_clip");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "base_fog_density", PROPERTY_HINT_RANGE, "0.0,0.25,0.002"), "set_base_fog_density", "get_base_fog_density");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "light_scattering_energy", PROPERTY_HINT_RANGE, "0.0,4.0,0.05"), "set_light_scattering_energy", "get_light_scattering_energy");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "anisotropy", PROPERTY_HINT_RANGE, "-0.9,0.9,0.05"), "set_anisotropy", "get_anisotropy");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "gpu_budget_ms", PROPERTY_HINT_RANGE, "0.2,8.0,0.1,suffix:ms"), "set_gpu_budget_ms", "get_gpu_budget_ms");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "temporal_reprojection"), "set_temporal_reprojection", "is_temporal_reprojection");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "light_lod_manager_path"), "set_light_lod_manager_path", "get_light_lod_manager_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "world_environment_path"), "set_world_environment_path", "get_world_environment_path");
}

#endif // _3D_DISABLED
