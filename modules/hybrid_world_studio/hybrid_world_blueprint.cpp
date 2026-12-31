/**************************************************************************/
/*  hybrid_world_blueprint.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_world_blueprint.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

#include <cmath>

HybridWorldBlueprint::HybridWorldBlueprint() {
	_ensure_biome_map();
	_ensure_manual_delta();
}

void HybridWorldBlueprint::_ensure_manual_delta() {
	if (manual_delta.is_null()) {
		manual_delta.instantiate();
	}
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

	// Include hashes of intersecting stamps, settlements, rivers, roads, erosion flag, and Layer 6 manual deltas.
	double chunk_m = double(chunk_size_meters);
	double half_w = double(world_size_meters) * 0.5;
	double min_x = -half_w + double(p_chunk_coord.x) * chunk_m;
	double min_z = -half_w + double(p_chunk_coord.y) * chunk_m;
	double max_x = min_x + chunk_m;
	double max_z = min_z + chunk_m;

	mix64(uint64_t(erosion_enabled ? erosion_iterations : 0));
	for (int i = 0; i < terrain_stamps.size(); i++) {
		const Ref<HybridTerrainStamp> &st = terrain_stamps[i];
		if (st.is_valid()) {
			Vector2 p = st->get_world_position_xz();
			double r = double(st->get_radius());
			if (double(p.x) + r >= min_x && double(p.x) - r <= max_x && double(p.y) + r >= min_z && double(p.y) - r <= max_z) {
				mix64(st->compute_stamp_hash());
			}
		}
	}
	for (int i = 0; i < settlements.size(); i++) {
		const Ref<HybridSettlementStamp> &se = settlements[i];
		if (se.is_valid()) {
			Vector2 p = se->get_world_position_xz();
			double r = double(se->get_terrace_radius() + se->get_talus_width());
			if (double(p.x) + r >= min_x && double(p.x) - r <= max_x && double(p.y) + r >= min_z && double(p.y) - r <= max_z) {
				mix64(se->compute_hash());
			}
		}
	}
	mix64(uint64_t(rivers.size()));
	mix64(uint64_t(roads.size()));
	if (manual_delta.is_valid()) {
		mix64(manual_delta->compute_hash_for_bounds(min_x, min_z, max_x, max_z));
	}
	return hash;
}

double HybridWorldBlueprint::_dist_to_polyline_xz(double p_wx, double p_wz, const PackedVector3Array &p_pts, float *r_interp_y) {
	double best_d_sq = 1e18;
	float best_y = 0.0f;
	for (int i = 0; i < p_pts.size() - 1; i++) {
		double ax = double(p_pts[i].x), az = double(p_pts[i].z);
		double bx = double(p_pts[i + 1].x), bz = double(p_pts[i + 1].z);
		double abx = bx - ax, abz = bz - az;
		double ab_sq = MAX(1e-6, abx * abx + abz * abz);
		double t = CLAMP(((p_wx - ax) * abx + (p_wz - az) * abz) / ab_sq, 0.0, 1.0);
		double cx = ax + abx * t;
		double cz = az + abz * t;
		double dsq = (p_wx - cx) * (p_wx - cx) + (p_wz - cz) * (p_wz - cz);
		if (dsq < best_d_sq) {
			best_d_sq = dsq;
			best_y = Math::lerp(float(p_pts[i].y), float(p_pts[i + 1].y), float(t));
		}
	}
	if (r_interp_y) {
		*r_interp_y = best_y;
	}
	return std::sqrt(best_d_sq);
}

void HybridWorldBlueprint::add_terrain_stamp(const Ref<HybridTerrainStamp> &p_stamp) {
	ERR_FAIL_COND(p_stamp.is_null());
	terrain_stamps.push_back(p_stamp);
}

bool HybridWorldBlueprint::remove_terrain_stamp(int p_index) {
	ERR_FAIL_INDEX_V(p_index, terrain_stamps.size(), false);
	terrain_stamps.remove_at(p_index);
	return true;
}

Ref<HybridTerrainStamp> HybridWorldBlueprint::get_terrain_stamp(int p_index) const {
	ERR_FAIL_INDEX_V(p_index, terrain_stamps.size(), Ref<HybridTerrainStamp>());
	return terrain_stamps[p_index];
}

void HybridWorldBlueprint::add_river_spline(const StringName &p_id, const PackedVector3Array &p_points, float p_width, float p_carve_depth, float p_waterfall_slope_deg, bool p_create_lake_at_end, float p_lake_radius) {
	ERR_FAIL_COND(p_points.size() < 2);
	RiverSplineDef r;
	r.id = p_id;
	r.points = p_points;
	r.width = MAX(2.0f, p_width);
	r.carve_depth = MAX(0.5f, p_carve_depth);
	r.waterfall_slope_deg = CLAMP(p_waterfall_slope_deg, 10.0f, 80.0f);
	r.create_lake_at_end = p_create_lake_at_end;
	r.lake_radius = MAX(6.0f, p_lake_radius);
	rivers.push_back(r);
}

Array HybridWorldBlueprint::get_rivers() const {
	Array out;
	for (int i = 0; i < rivers.size(); i++) {
		Dictionary d;
		d["id"] = String(rivers[i].id);
		d["points"] = rivers[i].points;
		d["width"] = rivers[i].width;
		d["carve_depth"] = rivers[i].carve_depth;
		d["waterfall_slope_deg"] = rivers[i].waterfall_slope_deg;
		d["create_lake_at_end"] = rivers[i].create_lake_at_end;
		d["lake_radius"] = rivers[i].lake_radius;
		out.push_back(d);
	}
	return out;
}

Array HybridWorldBlueprint::detect_waterfalls() const {
	Array out;
	for (int r = 0; r < rivers.size(); r++) {
		const RiverSplineDef &rv = rivers[r];
		for (int i = 0; i < rv.points.size() - 1; i++) {
			Vector3 a = rv.points[i];
			Vector3 b = rv.points[i + 1];
			double drop = double(a.y - b.y);
			double horiz = std::sqrt(double(b.x - a.x) * double(b.x - a.x) + double(b.z - a.z) * double(b.z - a.z));
			if (drop > 0.5 && horiz > 0.01) {
				float slope_deg = float(Math::rad_to_deg(std::atan2(drop, horiz)));
				if (slope_deg >= rv.waterfall_slope_deg) {
					Dictionary wf;
					wf["river_id"] = String(rv.id);
					wf["top"] = a;
					wf["bottom"] = b;
					wf["height"] = float(drop);
					wf["width"] = rv.width;
					wf["slope_deg"] = slope_deg;
					out.push_back(wf);
				}
			}
		}
	}
	return out;
}

void HybridWorldBlueprint::add_road_spline(const StringName &p_id, const PackedVector3Array &p_points, float p_width, float p_flatten_shoulder, bool p_exclude_foliage) {
	ERR_FAIL_COND(p_points.size() < 2);
	RoadSplineDef rd;
	rd.id = p_id;
	rd.points = p_points;
	rd.width = MAX(2.0f, p_width);
	rd.flatten_shoulder = MAX(1.0f, p_flatten_shoulder);
	rd.exclude_foliage = p_exclude_foliage;
	roads.push_back(rd);
}

Array HybridWorldBlueprint::get_roads() const {
	Array out;
	for (int i = 0; i < roads.size(); i++) {
		Dictionary d;
		d["id"] = String(roads[i].id);
		d["points"] = roads[i].points;
		d["width"] = roads[i].width;
		d["flatten_shoulder"] = roads[i].flatten_shoulder;
		d["exclude_foliage"] = roads[i].exclude_foliage;
		out.push_back(d);
	}
	return out;
}

bool HybridWorldBlueprint::is_point_on_road(const Vector2 &p_world_xz, float p_extra_margin) const {
	for (int i = 0; i < roads.size(); i++) {
		if (!roads[i].exclude_foliage) {
			continue;
		}
		double d = _dist_to_polyline_xz(double(p_world_xz.x), double(p_world_xz.y), roads[i].points);
		if (d <= double(roads[i].width * 0.5f + p_extra_margin)) {
			return true;
		}
	}
	return false;
}

void HybridWorldBlueprint::add_settlement_stamp(const Ref<HybridSettlementStamp> &p_settlement) {
	ERR_FAIL_COND(p_settlement.is_null());
	settlements.push_back(p_settlement);
	// Phase 3: Automatically append a connector road from the settlement to the nearest road spline when requested.
	if (p_settlement->is_auto_connect_road() && !roads.is_empty()) {
		PackedVector3Array link = build_settlement_connector_road(settlements.size() - 1);
		if (link.size() >= 2) {
			add_road_spline(StringName("link_" + p_settlement->get_settlement_name()), link, 5.0f, 3.0f, true);
		}
	}
}

Ref<HybridSettlementStamp> HybridWorldBlueprint::get_settlement_stamp(int p_index) const {
	ERR_FAIL_INDEX_V(p_index, settlements.size(), Ref<HybridSettlementStamp>());
	return settlements[p_index];
}

PackedVector3Array HybridWorldBlueprint::build_settlement_connector_road(int p_settlement_index) const {
	PackedVector3Array out;
	ERR_FAIL_INDEX_V(p_settlement_index, settlements.size(), out);
	const Ref<HybridSettlementStamp> &se = settlements[p_settlement_index];
	if (se.is_null() || roads.is_empty()) {
		return out;
	}
	Vector2 sp = se->get_world_position_xz();
	Vector3 start_pt(sp.x, se->get_target_elevation(), sp.y);
	Vector3 best_pt = start_pt;
	double best_dsq = 1e18;

	for (int r = 0; r < roads.size(); r++) {
		const PackedVector3Array &pts = roads[r].points;
		for (int i = 0; i < pts.size() - 1; i++) {
			double ax = double(pts[i].x), az = double(pts[i].z);
			double bx = double(pts[i + 1].x), bz = double(pts[i + 1].z);
			double abx = bx - ax, abz = bz - az;
			double ab_sq = MAX(1e-6, abx * abx + abz * abz);
			double t = CLAMP(((double(sp.x) - ax) * abx + (double(sp.y) - az) * abz) / ab_sq, 0.0, 1.0);
			double cx = ax + abx * t;
			double cz = az + abz * t;
			double dsq = (double(sp.x) - cx) * (double(sp.x) - cx) + (double(sp.y) - cz) * (double(sp.y) - cz);
			if (dsq < best_dsq) {
				best_dsq = dsq;
				best_pt = Vector3(real_t(cx), Math::lerp(pts[i].y, pts[i + 1].y, real_t(t)), real_t(cz));
			}
		}
	}
	if (best_dsq < 1e17 && best_dsq > 1.0) {
		out.push_back(start_pt);
		out.push_back((start_pt + best_pt) * real_t(0.5));
		out.push_back(best_pt);
	}
	return out;
}

Ref<HybridWorldManualDelta> HybridWorldBlueprint::get_manual_delta() {
	_ensure_manual_delta();
	return manual_delta;
}

void HybridWorldBlueprint::set_erosion_enabled(bool p_enabled) {
	if (erosion_enabled != p_enabled) {
		erosion_enabled = p_enabled;
		invalidate_all_chunks();
	}
}

float HybridWorldBlueprint::evaluate_composite_height(double p_wx, double p_wz, float p_base_biome_height) const {
	float h = p_base_biome_height;

	// Layer 2: Non-destructive terrain stamps.
	for (int i = 0; i < terrain_stamps.size(); i++) {
		if (terrain_stamps[i].is_valid()) {
			h = terrain_stamps[i]->evaluate_on_height(p_wx, p_wz, h);
		}
	}

	// Layer 3: Riverbed carving & end-lake depressions.
	for (int i = 0; i < rivers.size(); i++) {
		const RiverSplineDef &rv = rivers[i];
		double d = _dist_to_polyline_xz(p_wx, p_wz, rv.points);
		double bank = double(rv.width * 0.5f + 4.0f);
		if (d < bank) {
			float t = float(d / bank);
			float carve_w = 1.0f - t * t * (3.0f - 2.0f * t);
			h -= rv.carve_depth * carve_w;
		}
		if (rv.create_lake_at_end && !rv.points.is_empty()) {
			Vector3 end_p = rv.points[rv.points.size() - 1];
			double ld = std::sqrt((p_wx - double(end_p.x)) * (p_wx - double(end_p.x)) + (p_wz - double(end_p.z)) * (p_wz - double(end_p.z)));
			if (ld < double(rv.lake_radius)) {
				float lt = float(ld / double(rv.lake_radius));
				float lw = 1.0f - lt * lt;
				h -= rv.carve_depth * 1.35f * lw;
			}
		}
	}

	// Layer 4: Road corridor smooth flattening.
	for (int i = 0; i < roads.size(); i++) {
		const RoadSplineDef &rd = roads[i];
		float road_y = h;
		double d = _dist_to_polyline_xz(p_wx, p_wz, rd.points, &road_y);
		double half_w = double(rd.width * 0.5f);
		double total_w = half_w + double(rd.flatten_shoulder);
		if (d < total_w) {
			if (d <= half_w) {
				h = road_y;
			} else {
				float t = float((d - half_w) / MAX(0.01, double(rd.flatten_shoulder)));
				h = Math::lerp(road_y, h, t * t * (3.0f - 2.0f * t));
			}
		}
	}

	// Layer 5: Settlement terrace flattening with smooth talus.
	for (int i = 0; i < settlements.size(); i++) {
		if (settlements[i].is_valid()) {
			h = settlements[i]->evaluate_terrace_height(p_wx, p_wz, h);
		}
	}

	// Layer 6: Protected manual edits (NEVER overwritten by seed/stamp changes).
	if (manual_delta.is_valid()) {
		h += manual_delta->evaluate_height_delta(p_wx, p_wz);
	}
	return h;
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

	ClassDB::bind_method(D_METHOD("add_terrain_stamp", "stamp"), &HybridWorldBlueprint::add_terrain_stamp);
	ClassDB::bind_method(D_METHOD("remove_terrain_stamp", "index"), &HybridWorldBlueprint::remove_terrain_stamp);
	ClassDB::bind_method(D_METHOD("get_terrain_stamp_count"), &HybridWorldBlueprint::get_terrain_stamp_count);
	ClassDB::bind_method(D_METHOD("get_terrain_stamp", "index"), &HybridWorldBlueprint::get_terrain_stamp);
	ClassDB::bind_method(D_METHOD("add_river_spline", "id", "points", "width", "carve_depth", "waterfall_slope_deg", "create_lake_at_end", "lake_radius"), &HybridWorldBlueprint::add_river_spline, DEFVAL(10.0f), DEFVAL(3.0f), DEFVAL(28.0f), DEFVAL(false), DEFVAL(24.0f));
	ClassDB::bind_method(D_METHOD("get_river_count"), &HybridWorldBlueprint::get_river_count);
	ClassDB::bind_method(D_METHOD("get_rivers"), &HybridWorldBlueprint::get_rivers);
	ClassDB::bind_method(D_METHOD("detect_waterfalls"), &HybridWorldBlueprint::detect_waterfalls);
	ClassDB::bind_method(D_METHOD("add_road_spline", "id", "points", "width", "flatten_shoulder", "exclude_foliage"), &HybridWorldBlueprint::add_road_spline, DEFVAL(7.0f), DEFVAL(4.0f), DEFVAL(true));
	ClassDB::bind_method(D_METHOD("get_road_count"), &HybridWorldBlueprint::get_road_count);
	ClassDB::bind_method(D_METHOD("get_roads"), &HybridWorldBlueprint::get_roads);
	ClassDB::bind_method(D_METHOD("is_point_on_road", "world_xz", "extra_margin"), &HybridWorldBlueprint::is_point_on_road, DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("add_settlement_stamp", "settlement"), &HybridWorldBlueprint::add_settlement_stamp);
	ClassDB::bind_method(D_METHOD("get_settlement_count"), &HybridWorldBlueprint::get_settlement_count);
	ClassDB::bind_method(D_METHOD("get_settlement_stamp", "index"), &HybridWorldBlueprint::get_settlement_stamp);
	ClassDB::bind_method(D_METHOD("build_settlement_connector_road", "settlement_index"), &HybridWorldBlueprint::build_settlement_connector_road);
	ClassDB::bind_method(D_METHOD("get_manual_delta"), &HybridWorldBlueprint::get_manual_delta);
	ClassDB::bind_method(D_METHOD("set_erosion_enabled", "enabled"), &HybridWorldBlueprint::set_erosion_enabled);
	ClassDB::bind_method(D_METHOD("is_erosion_enabled"), &HybridWorldBlueprint::is_erosion_enabled);
	ClassDB::bind_method(D_METHOD("set_erosion_iterations", "iterations"), &HybridWorldBlueprint::set_erosion_iterations);
	ClassDB::bind_method(D_METHOD("get_erosion_iterations"), &HybridWorldBlueprint::get_erosion_iterations);
	ClassDB::bind_method(D_METHOD("evaluate_composite_height", "wx", "wz", "base_biome_height"), &HybridWorldBlueprint::evaluate_composite_height);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "erosion_enabled"), "set_erosion_enabled", "is_erosion_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "erosion_iterations", PROPERTY_HINT_RANGE, "1,64,1"), "set_erosion_iterations", "get_erosion_iterations");

	ADD_PROPERTY(PropertyInfo(Variant::INT, "world_size_meters"), "set_world_size_meters", "get_world_size_meters");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "chunk_size_meters"), "set_chunk_size_meters", "get_chunk_size_meters");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sea_level"), "set_sea_level", "get_sea_level");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "world_seed"), "set_world_seed", "get_world_seed");
}
