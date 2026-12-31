/**************************************************************************/
/*  hybrid_shore_sdf.cpp                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_shore_sdf.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "scene/3d/node_3d.h"

#include <vector>

// Linear-time O(N) 1D Squared Euclidean Distance Transform (Felzenszwalb & Huttenlocher 2012).
void HybridShoreSDF::_edt_1d(const float *p_f, float *p_d, int p_n) {
	constexpr float INF_V = 1e20f;
	std::vector<int> v(size_t(p_n), 0);
	std::vector<float> z(size_t(p_n + 1), 0.0f);

	int k = 0;
	v[0] = 0;
	z[0] = -INF_V;
	z[1] = INF_V;

	for (int q = 1; q < p_n; q++) {
		float s = 0.0f;
		while (true) {
			int vk = v[size_t(k)];
			s = ((p_f[q] + float(q * q)) - (p_f[vk] + float(vk * vk))) / float(2 * (q - vk));
			if (s <= z[size_t(k)]) {
				k--;
				if (k < 0) {
					k = 0;
					break;
				}
			} else {
				break;
			}
		}
		k++;
		v[size_t(k)] = q;
		z[size_t(k)] = s;
		z[size_t(k + 1)] = INF_V;
	}

	k = 0;
	for (int q = 0; q < p_n; q++) {
		while (z[size_t(k + 1)] < float(q)) {
			k++;
		}
		int vk = v[size_t(k)];
		float diff = float(q - vk);
		p_d[q] = diff * diff + p_f[vk];
	}
}

void HybridShoreSDF::_compute_edt_2d(const Vector<uint8_t> &p_mask, int p_w, int p_h, Vector<float> &r_dist_cells) {
	constexpr float INF_V = 1e15f;
	const int total = p_w * p_h;
	std::vector<float> tmp(size_t(total), INF_V);
	std::vector<float> f_col(size_t(MAX(p_w, p_h)), 0.0f);
	std::vector<float> d_col(size_t(MAX(p_w, p_h)), 0.0f);

	// Transform along columns.
	for (int x = 0; x < p_w; x++) {
		for (int y = 0; y < p_h; y++) {
			f_col[size_t(y)] = p_mask[y * p_w + x] ? 0.0f : INF_V;
		}
		_edt_1d(f_col.data(), d_col.data(), p_h);
		for (int y = 0; y < p_h; y++) {
			tmp[size_t(y * p_w + x)] = d_col[size_t(y)];
		}
	}

	// Transform along rows.
	r_dist_cells.resize(total);
	for (int y = 0; y < p_h; y++) {
		const int row = y * p_w;
		for (int x = 0; x < p_w; x++) {
			f_col[size_t(x)] = tmp[size_t(row + x)];
		}
		_edt_1d(f_col.data(), d_col.data(), p_w);
		for (int x = 0; x < p_w; x++) {
			r_dist_cells.write[row + x] = Math::sqrt(MAX(0.0f, d_col[size_t(x)]));
		}
	}
}

void HybridShoreSDF::_upload_texture() {
	if (resolution <= 0 || sdf_meters.size() != resolution * resolution) {
		return;
	}
	if (sdf_image.is_null() || sdf_image->get_width() != resolution || sdf_image->get_height() != resolution) {
		sdf_image = Image::create_empty(resolution, resolution, false, Image::FORMAT_RF);
	}
	for (int y = 0; y < resolution; y++) {
		const int row = y * resolution;
		for (int x = 0; x < resolution; x++) {
			sdf_image->set_pixel(x, y, Color(sdf_meters[row + x], 0.0f, 0.0f, 1.0f));
		}
	}
	if (sdf_texture.is_null()) {
		sdf_texture = ImageTexture::create_from_image(sdf_image);
	} else {
		sdf_texture->set_image(sdf_image);
	}
}

bool HybridShoreSDF::bake_from_heightmap(const Ref<Image> &p_heightmap, const Vector2 &p_world_size, const Vector2 &p_world_origin, float p_water_level, float p_height_scale, float p_height_offset, int p_sdf_resolution) {
	ERR_FAIL_COND_V(p_heightmap.is_null() || p_heightmap->is_empty(), false);
	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;

	resolution = CLAMP(p_sdf_resolution, 16, 512);
	world_size = Vector2(MAX(1.0f, float(p_world_size.x)), MAX(1.0f, float(p_world_size.y)));
	world_origin = p_world_origin;
	water_level = p_water_level;

	const int total = resolution * resolution;
	Vector<uint8_t> land_mask;
	Vector<uint8_t> water_mask;
	land_mask.resize(total);
	water_mask.resize(total);

	const int hw = p_heightmap->get_width();
	const int hh = p_heightmap->get_height();
	bool any_land = false;
	bool any_water = false;

	for (int y = 0; y < resolution; y++) {
		const float v = (float(y) + 0.5f) / float(resolution);
		const int py = CLAMP(int(v * float(hh - 1)), 0, hh - 1);
		const int row = y * resolution;
		for (int x = 0; x < resolution; x++) {
			const float u = (float(x) + 0.5f) / float(resolution);
			const int px = CLAMP(int(u * float(hw - 1)), 0, hw - 1);
			const float h = p_heightmap->get_pixel(px, py).r * p_height_scale + p_height_offset;
			const bool is_land = h >= p_water_level;
			land_mask.write[row + x] = is_land ? 1 : 0;
			water_mask.write[row + x] = is_land ? 0 : 1;
			any_land |= is_land;
			any_water |= !is_land;
		}
	}

	sdf_meters.resize(total);
	const float cell_m = (world_size.x + world_size.y) * 0.5f / float(resolution);

	if (!any_land) {
		for (int i = 0; i < total; i++) {
			sdf_meters.write[i] = -max_distance;
		}
	} else if (!any_water) {
		for (int i = 0; i < total; i++) {
			sdf_meters.write[i] = max_distance;
		}
	} else {
		Vector<float> dist_to_land;
		Vector<float> dist_to_water;
		_compute_edt_2d(land_mask, resolution, resolution, dist_to_land);
		_compute_edt_2d(water_mask, resolution, resolution, dist_to_water);

		for (int i = 0; i < total; i++) {
			float signed_cells = land_mask[i] ? dist_to_water[i] : -dist_to_land[i];
			sdf_meters.write[i] = CLAMP(signed_cells * cell_m, -max_distance, max_distance);
		}
	}

	_upload_texture();
	if (Time::get_singleton()) {
		last_bake_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
	}
	return true;
}

bool HybridShoreSDF::bake_from_terrain(Node *p_terrain_node, float p_water_level, int p_sdf_resolution) {
	ERR_FAIL_NULL_V(p_terrain_node, false);
	if (!p_terrain_node->has_method(SNAME("get_height_at"))) {
		return false;
	}
	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;

	Vector2 tsize = Vector2(256.0f, 256.0f);
	if (p_terrain_node->has_method(SNAME("get_terrain_size"))) {
		Variant sv = p_terrain_node->call(SNAME("get_terrain_size"));
		if (sv.get_type() == Variant::VECTOR2) {
			tsize = sv;
		} else if (sv.get_type() == Variant::FLOAT || sv.get_type() == Variant::INT) {
			float s = float(sv);
			tsize = Vector2(s, s);
		}
	}
	Vector3 pos = Vector3();
	if (Node3D *n3 = Object::cast_to<Node3D>(p_terrain_node)) {
		pos = n3->is_inside_tree() ? n3->get_global_position() : n3->get_position();
	}
	Vector2 origin = Vector2(float(pos.x) - tsize.x * 0.5f, float(pos.z) - tsize.y * 0.5f);
	int res = CLAMP(p_sdf_resolution, 16, 256);

	Ref<Image> sampled = Image::create_empty(res, res, false, Image::FORMAT_RF);
	for (int y = 0; y < res; y++) {
		float wz = origin.y + (float(y) + 0.5f) / float(res) * tsize.y;
		for (int x = 0; x < res; x++) {
			float wx = origin.x + (float(x) + 0.5f) / float(res) * tsize.x;
			float h = float(p_terrain_node->call(SNAME("get_height_at"), Vector3(real_t(wx), 0.0, real_t(wz))));
			sampled->set_pixel(x, y, Color(h, 0.0f, 0.0f, 1.0f));
		}
	}
	bool ok = bake_from_heightmap(sampled, tsize, origin, p_water_level, 1.0f, 0.0f, res);
	if (Time::get_singleton()) {
		last_bake_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
	}
	return ok;
}

void HybridShoreSDF::bake_procedural_coast(const Vector2 &p_world_size, const Vector2 &p_world_origin, float p_coast_x, int p_sdf_resolution) {
	int res = CLAMP(p_sdf_resolution, 16, 256);
	Ref<Image> hm = Image::create_empty(res, res, false, Image::FORMAT_RF);
	for (int y = 0; y < res; y++) {
		float wz = p_world_origin.y + (float(y) + 0.5f) / float(res) * p_world_size.y;
		for (int x = 0; x < res; x++) {
			float wx = p_world_origin.x + (float(x) + 0.5f) / float(res) * p_world_size.x;
			float curve = Math::sin(wz * 0.06f) * 3.5f;
			float h = (wx - (p_coast_x + curve)) * 0.25f;
			hm->set_pixel(x, y, Color(h, 0.0f, 0.0f, 1.0f));
		}
	}
	bake_from_heightmap(hm, p_world_size, p_world_origin, 0.0f, 1.0f, 0.0f, res);
}

float HybridShoreSDF::get_signed_distance_at(const Vector3 &p_world_pos) const {
	if (sdf_meters.is_empty() || resolution <= 1) {
		return -max_distance;
	}
	const float u = (float(p_world_pos.x) - world_origin.x) / MAX(0.01f, world_size.x);
	const float v = (float(p_world_pos.z) - world_origin.y) / MAX(0.01f, world_size.y);
	const float fx = CLAMP(u * float(resolution - 1), 0.0f, float(resolution - 1));
	const float fy = CLAMP(v * float(resolution - 1), 0.0f, float(resolution - 1));
	const int x0 = int(Math::floor(fx));
	const int y0 = int(Math::floor(fy));
	const int x1 = MIN(x0 + 1, resolution - 1);
	const int y1 = MIN(y0 + 1, resolution - 1);
	const float tx = fx - float(x0);
	const float ty = fy - float(y0);

	const float s00 = sdf_meters[y0 * resolution + x0];
	const float s10 = sdf_meters[y0 * resolution + x1];
	const float s01 = sdf_meters[y1 * resolution + x0];
	const float s11 = sdf_meters[y1 * resolution + x1];
	return Math::lerp(Math::lerp(s00, s10, tx), Math::lerp(s01, s11, tx), ty);
}

float HybridShoreSDF::get_wave_attenuation_at(const Vector3 &p_world_pos, float p_damping_distance) const {
	const float sd = get_signed_distance_at(p_world_pos);
	if (sd >= 0.0f) {
		return 0.0f;
	}
	const float dist_from_shore = -sd;
	const float t = CLAMP(dist_from_shore / MAX(0.5f, p_damping_distance), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

float HybridShoreSDF::get_wet_sand_factor_at(const Vector3 &p_world_pos, float p_wet_band_m) const {
	const float sd = get_signed_distance_at(p_world_pos);
	if (sd < -1.0f) {
		return 1.0f;
	}
	const float t = CLAMP(1.0f - sd / MAX(0.25f, p_wet_band_m), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

Dictionary HybridShoreSDF::get_stats() const {
	Dictionary d;
	d["baked"] = is_baked();
	d["resolution"] = resolution;
	d["world_size"] = world_size;
	d["world_origin"] = world_origin;
	d["water_level"] = water_level;
	d["last_bake_ms"] = last_bake_ms;
	return d;
}

void HybridShoreSDF::_bind_methods() {
	ClassDB::bind_method(D_METHOD("bake_from_heightmap", "heightmap", "world_size", "world_origin", "water_level", "height_scale", "height_offset", "sdf_resolution"), &HybridShoreSDF::bake_from_heightmap, DEFVAL(0.0f), DEFVAL(1.0f), DEFVAL(0.0f), DEFVAL(128));
	ClassDB::bind_method(D_METHOD("bake_from_terrain", "terrain_node", "water_level", "sdf_resolution"), &HybridShoreSDF::bake_from_terrain, DEFVAL(0.0f), DEFVAL(128));
	ClassDB::bind_method(D_METHOD("bake_procedural_coast", "world_size", "world_origin", "coast_x", "sdf_resolution"), &HybridShoreSDF::bake_procedural_coast, DEFVAL(0.0f), DEFVAL(128));
	ClassDB::bind_method(D_METHOD("get_signed_distance_at", "world_pos"), &HybridShoreSDF::get_signed_distance_at);
	ClassDB::bind_method(D_METHOD("get_wave_attenuation_at", "world_pos", "damping_distance"), &HybridShoreSDF::get_wave_attenuation_at, DEFVAL(18.0f));
	ClassDB::bind_method(D_METHOD("get_wet_sand_factor_at", "world_pos", "wet_band_m"), &HybridShoreSDF::get_wet_sand_factor_at, DEFVAL(4.0f));
	ClassDB::bind_method(D_METHOD("get_sdf_texture"), &HybridShoreSDF::get_sdf_texture);
	ClassDB::bind_method(D_METHOD("get_world_size"), &HybridShoreSDF::get_world_size);
	ClassDB::bind_method(D_METHOD("get_world_origin"), &HybridShoreSDF::get_world_origin);
	ClassDB::bind_method(D_METHOD("get_resolution"), &HybridShoreSDF::get_resolution);
	ClassDB::bind_method(D_METHOD("get_water_level"), &HybridShoreSDF::get_water_level);
	ClassDB::bind_method(D_METHOD("is_baked"), &HybridShoreSDF::is_baked);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridShoreSDF::get_stats);
}

#endif // _3D_DISABLED
