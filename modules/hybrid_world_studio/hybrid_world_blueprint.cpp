/**************************************************************************/
/*  hybrid_world_blueprint.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_world_blueprint.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

HybridWorldBlueprint::HybridWorldBlueprint() {
	_ensure_biome_map();
}

void HybridWorldBlueprint::_ensure_biome_map() {
	if (macro_biome_map.is_null() || macro_biome_map->is_empty()) {
		macro_biome_map = Image::create_empty(biome_map_resolution, biome_map_resolution, false, Image::FORMAT_R8);
		macro_biome_map->fill(Color(0.0f, 0.0f, 0.0f, 1.0f));
	}
}

void HybridWorldBlueprint::configure_world(int p_world_size_meters, int p_chunk_size_meters, int p_seed, float p_sea_level) {
	// Snap to valid world sizes (2km, 4km, 8km, 16km) or custom multiple of chunk size.
	chunk_size_meters = (p_chunk_size_meters >= 192) ? 256 : 128;
	world_size_meters = MAX(chunk_size_meters * 2, (p_world_size_meters / chunk_size_meters) * chunk_size_meters);
	world_seed = p_seed;
	sea_level = p_sea_level;
	biome_map_resolution = CLAMP(world_size_meters / 16, 128, 512);
	macro_biome_map.unref();
	_ensure_biome_map();
	invalidate_all_chunks();
}

void HybridWorldBlueprint::set_world_size_meters(int p_size) {
	int clamped = CLAMP(p_size, 512, 16384);
	if (clamped != world_size_meters) {
		world_size_meters = clamped;
		invalidate_all_chunks();
	}
}

void HybridWorldBlueprint::set_chunk_size_meters(int p_size) {
	int snapped = (p_size >= 192) ? 256 : 128;
	if (snapped != chunk_size_meters) {
		chunk_size_meters = snapped;
		invalidate_all_chunks();
	}
}

void HybridWorldBlueprint::set_world_seed(int p_seed) {
	if (p_seed != world_seed) {
		world_seed = p_seed;
		invalidate_all_chunks();
	}
}

Vector2i HybridWorldBlueprint::get_chunk_grid_dims() const {
	int side = MAX(1, world_size_meters / MAX(1, chunk_size_meters));
	return Vector2i(side, side);
}

int HybridWorldBlueprint::get_total_chunk_count() const {
	Vector2i d = get_chunk_grid_dims();
	return d.x * d.y;
}

Ref<Image> HybridWorldBlueprint::get_macro_biome_map() {
	_ensure_biome_map();
	return macro_biome_map;
}

void HybridWorldBlueprint::paint_biome_circle(const Vector2 &p_uv_center, float p_uv_radius, int p_biome_id) {
	_ensure_biome_map();
	int w = macro_biome_map->get_width();
	int h = macro_biome_map->get_height();
	uint8_t bid = uint8_t(CLAMP(p_biome_id, 0, 15));
	float r_sq = MAX(0.0001f, p_uv_radius * p_uv_radius);
	uint8_t *dst = macro_biome_map->ptrw();

	int min_x = CLAMP(int((p_uv_center.x - p_uv_radius) * float(w)) - 1, 0, w - 1);
	int max_x = CLAMP(int((p_uv_center.x + p_uv_radius) * float(w)) + 1, 0, w - 1);
	int min_y = CLAMP(int((p_uv_center.y - p_uv_radius) * float(h)) - 1, 0, h - 1);
	int max_y = CLAMP(int((p_uv_center.y + p_uv_radius) * float(h)) + 1, 0, h - 1);

	for (int py = min_y; py <= max_y; py++) {
		float v = (float(py) + 0.5f) / float(h);
		float dy = v - p_uv_center.y;
		for (int px = min_x; px <= max_x; px++) {
			float u = (float(px) + 0.5f) / float(w);
			float dx = u - p_uv_center.x;
			if (dx * dx + dy * dy <= r_sq) {
				dst[py * w + px] = bid;
			}
		}
	}
}

void HybridWorldBlueprint::paint_biome_chunk(const Vector2i &p_chunk_coord, int p_biome_id) {
	_ensure_biome_map();
	Vector2i dims = get_chunk_grid_dims();
	ERR_FAIL_COND(p_chunk_coord.x < 0 || p_chunk_coord.y < 0 || p_chunk_coord.x >= dims.x || p_chunk_coord.y >= dims.y);

	int w = macro_biome_map->get_width();
	int h = macro_biome_map->get_height();
	uint8_t bid = uint8_t(CLAMP(p_biome_id, 0, 15));
	uint8_t *dst = macro_biome_map->ptrw();

	int x0 = (p_chunk_coord.x * w) / dims.x;
	int x1 = ((p_chunk_coord.x + 1) * w) / dims.x;
	int y0 = (p_chunk_coord.y * h) / dims.y;
	int y1 = ((p_chunk_coord.y + 1) * h) / dims.y;
	for (int py = y0; py < y1; py++) {
		for (int px = x0; px < x1; px++) {
			dst[py * w + px] = bid;
		}
	}
}

int HybridWorldBlueprint::get_biome_at_uv(const Vector2 &p_uv) const {
	if (macro_biome_map.is_null() || macro_biome_map->is_empty()) {
		return 0;
	}
	int w = macro_biome_map->get_width();
	int h = macro_biome_map->get_height();
	int px = CLAMP(int(p_uv.x * float(w)), 0, w - 1);
	int py = CLAMP(int(p_uv.y * float(h)), 0, h - 1);
	return int(macro_biome_map->get_data()[py * w + px]);
}

int HybridWorldBlueprint::get_biome_at_world(const Vector2 &p_world_xz) const {
	float half = float(world_size_meters) * 0.5f;
	float u = CLAMP((float(p_world_xz.x) + half) / float(MAX(1, world_size_meters)), 0.0f, 1.0f);
	float v = CLAMP((float(p_world_xz.y) + half) / float(MAX(1, world_size_meters)), 0.0f, 1.0f);
	return get_biome_at_uv(Vector2(u, v));
}

uint64_t HybridWorldBlueprint::compute_chunk_hash(const Vector2i &p_chunk_coord) const {
	// FNV-1a 64-bit hash over world seed, chunk size, sea level, and biome pixels inside this chunk.
	uint64_t hash = 14695981039346656037ULL;
	auto mix64 = [&](uint64_t v) {
		hash ^= v;
		hash *= 1099511628211ULL;
	};
	mix64(uint64_t(world_seed));
	mix64(uint64_t(world_size_meters));
	mix64(uint64_t(chunk_size_meters));
	mix64(uint64_t(int(sea_level * 100.0f)));
	mix64(uint64_t(p_chunk_coord.x));
	mix64(uint64_t(p_chunk_coord.y));

	if (macro_biome_map.is_valid() && !macro_biome_map->is_empty()) {
		Vector2i dims = get_chunk_grid_dims();
		int w = macro_biome_map->get_width();
		int h = macro_biome_map->get_height();
		const uint8_t *src = macro_biome_map->get_data().ptr();
		int x0 = CLAMP((p_chunk_coord.x * w) / MAX(1, dims.x), 0, w - 1);
		int x1 = CLAMP(((p_chunk_coord.x + 1) * w) / MAX(1, dims.x), x0 + 1, w);
		int y0 = CLAMP((p_chunk_coord.y * h) / MAX(1, dims.y), 0, h - 1);
		int y1 = CLAMP(((p_chunk_coord.y + 1) * h) / MAX(1, dims.y), y0 + 1, h);
		for (int py = y0; py < y1; py++) {
			for (int px = x0; px < x1; px++) {
				mix64(uint64_t(src[py * w + px]));
			}
		}
	}
	return hash;
}

bool HybridWorldBlueprint::is_chunk_dirty(const Vector2i &p_chunk_coord) const {
	const uint64_t *stored = baked_chunk_hashes.getptr(p_chunk_coord);
	if (!stored) {
		return true;
	}
	return (*stored) != compute_chunk_hash(p_chunk_coord);
}

TypedArray<Vector2i> HybridWorldBlueprint::get_dirty_chunks() const {
	TypedArray<Vector2i> out;
	Vector2i dims = get_chunk_grid_dims();
	for (int cz = 0; cz < dims.y; cz++) {
		for (int cx = 0; cx < dims.x; cx++) {
			Vector2i c(cx, cz);
			if (is_chunk_dirty(c)) {
				out.push_back(c);
			}
		}
	}
	return out;
}

void HybridWorldBlueprint::mark_chunk_clean(const Vector2i &p_chunk_coord, uint64_t p_hash) {
	baked_chunk_hashes[p_chunk_coord] = p_hash;
}

void HybridWorldBlueprint::mark_chunk_dirty(const Vector2i &p_chunk_coord) {
	baked_chunk_hashes.erase(p_chunk_coord);
}

void HybridWorldBlueprint::invalidate_all_chunks() {
	baked_chunk_hashes.clear();
}

Dictionary HybridWorldBlueprint::get_summary() const {
	Vector2i dims = get_chunk_grid_dims();
	Dictionary d;
	d["world_size_meters"] = world_size_meters;
	d["chunk_size_meters"] = chunk_size_meters;
	d["grid_dims"] = dims;
	d["total_chunks"] = dims.x * dims.y;
	d["dirty_chunks"] = get_dirty_chunks().size();
	d["world_seed"] = world_seed;
	d["sea_level"] = sea_level;
	return d;
}

void HybridWorldBlueprint::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure_world", "world_size_meters", "chunk_size_meters", "seed", "sea_level"), &HybridWorldBlueprint::configure_world, DEFVAL(128), DEFVAL(4242), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("set_world_size_meters", "size"), &HybridWorldBlueprint::set_world_size_meters);
	ClassDB::bind_method(D_METHOD("get_world_size_meters"), &HybridWorldBlueprint::get_world_size_meters);
	ClassDB::bind_method(D_METHOD("set_chunk_size_meters", "size"), &HybridWorldBlueprint::set_chunk_size_meters);
	ClassDB::bind_method(D_METHOD("get_chunk_size_meters"), &HybridWorldBlueprint::get_chunk_size_meters);
	ClassDB::bind_method(D_METHOD("set_sea_level", "level"), &HybridWorldBlueprint::set_sea_level);
	ClassDB::bind_method(D_METHOD("get_sea_level"), &HybridWorldBlueprint::get_sea_level);
	ClassDB::bind_method(D_METHOD("set_world_seed", "seed"), &HybridWorldBlueprint::set_world_seed);
	ClassDB::bind_method(D_METHOD("get_world_seed"), &HybridWorldBlueprint::get_world_seed);
	ClassDB::bind_method(D_METHOD("get_chunk_grid_dims"), &HybridWorldBlueprint::get_chunk_grid_dims);
	ClassDB::bind_method(D_METHOD("get_total_chunk_count"), &HybridWorldBlueprint::get_total_chunk_count);
	ClassDB::bind_method(D_METHOD("get_macro_biome_map"), &HybridWorldBlueprint::get_macro_biome_map);
	ClassDB::bind_method(D_METHOD("paint_biome_circle", "uv_center", "uv_radius", "biome_id"), &HybridWorldBlueprint::paint_biome_circle);
	ClassDB::bind_method(D_METHOD("paint_biome_chunk", "chunk_coord", "biome_id"), &HybridWorldBlueprint::paint_biome_chunk);
	ClassDB::bind_method(D_METHOD("get_biome_at_uv", "uv"), &HybridWorldBlueprint::get_biome_at_uv);
	ClassDB::bind_method(D_METHOD("get_biome_at_world", "world_xz"), &HybridWorldBlueprint::get_biome_at_world);
	ClassDB::bind_method(D_METHOD("compute_chunk_hash", "chunk_coord"), &HybridWorldBlueprint::compute_chunk_hash);
	ClassDB::bind_method(D_METHOD("is_chunk_dirty", "chunk_coord"), &HybridWorldBlueprint::is_chunk_dirty);
	ClassDB::bind_method(D_METHOD("get_dirty_chunks"), &HybridWorldBlueprint::get_dirty_chunks);
	ClassDB::bind_method(D_METHOD("mark_chunk_dirty", "chunk_coord"), &HybridWorldBlueprint::mark_chunk_dirty);
	ClassDB::bind_method(D_METHOD("invalidate_all_chunks"), &HybridWorldBlueprint::invalidate_all_chunks);
	ClassDB::bind_method(D_METHOD("get_summary"), &HybridWorldBlueprint::get_summary);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "world_size_meters"), "set_world_size_meters", "get_world_size_meters");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "chunk_size_meters"), "set_chunk_size_meters", "get_chunk_size_meters");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sea_level"), "set_sea_level", "get_sea_level");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "world_seed"), "set_world_seed", "get_world_seed");
}
