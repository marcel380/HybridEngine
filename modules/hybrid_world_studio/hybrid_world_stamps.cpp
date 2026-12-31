/**************************************************************************/
/*  hybrid_world_stamps.cpp                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_world_stamps.h"

#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"

#include <cmath>

// ======================== HybridTerrainStamp ========================

HybridTerrainStamp::HybridTerrainStamp() {
	_generate_preset_heightmap("Colina", 64);
}

PackedStringArray HybridTerrainStamp::get_preset_names() {
	return PackedStringArray({ "Cordillera", "Volcan", "Meseta", "Canon", "Crater", "Isla", "Colina", "Terraza" });
}

void HybridTerrainStamp::_generate_preset_heightmap(const String &p_preset_name, int p_res) {
	int res = CLAMP(p_res, 16, 256);
	heightmap = Image::create_empty(res, res, false, Image::FORMAT_RF);
	String key = p_preset_name.strip_edges().to_lower();

	for (int y = 0; y < res; y++) {
		float ny = ((float(y) + 0.5f) / float(res)) * 2.0f - 1.0f;
		for (int x = 0; x < res; x++) {
			float nx = ((float(x) + 0.5f) / float(res)) * 2.0f - 1.0f;
			float r = std::sqrt(nx * nx + ny * ny);
			float val = 0.0f;

			if (key == "volcan") {
				float cone = CLAMP(1.0f - r, 0.0f, 1.0f);
				float caldera = (r < 0.24f) ? (0.42f * (1.0f - r / 0.24f)) : 0.0f;
				val = CLAMP(std::pow(cone, 1.15f) - caldera, 0.0f, 1.0f);
			} else if (key == "meseta") {
				val = CLAMP(1.0f - Math::smoothstep(0.45f, 0.92f, r), 0.0f, 1.0f);
			} else if (key == "cordillera") {
				float ridge = CLAMP(1.0f - std::abs(ny) * 1.4f, 0.0f, 1.0f);
				float end_fade = CLAMP(1.0f - Math::smoothstep(0.65f, 1.0f, std::abs(nx)), 0.0f, 1.0f);
				float peak = 0.78f + 0.22f * std::sin(nx * 9.0f);
				val = CLAMP(ridge * end_fade * peak, 0.0f, 1.0f);
			} else if (key == "canon") {
				float trench = CLAMP(1.0f - std::abs(ny) * 2.2f, 0.0f, 1.0f);
				float end_fade = CLAMP(1.0f - Math::smoothstep(0.70f, 1.0f, std::abs(nx)), 0.0f, 1.0f);
				val = CLAMP(trench * end_fade, 0.0f, 1.0f);
			} else if (key == "crater") {
				float rim = std::exp(-Math::pow((r - 0.58f) / 0.14f, 2.0f)) * 0.45f;
				float bowl = (r < 0.55f) ? (0.85f * (1.0f - (r / 0.55f) * (r / 0.55f))) : 0.0f;
				val = CLAMP(0.5f + rim - bowl * 0.5f, 0.0f, 1.0f);
			} else if (key == "isla") {
				float coast = CLAMP(1.0f - Math::smoothstep(0.25f, 0.95f, r), 0.0f, 1.0f);
				float dome = std::pow(coast, 0.75f);
				val = CLAMP(dome, 0.0f, 1.0f);
			} else if (key == "terraza") {
				float raw = CLAMP(1.0f - r, 0.0f, 1.0f);
				val = std::floor(raw * 4.0f) / 4.0f;
			} else {
				// Colina (smooth bell hill).
				val = CLAMP(std::cos(MIN(r, 1.0f) * float(Math::PI) * 0.5f), 0.0f, 1.0f);
			}
			heightmap->set_pixel(x, y, Color(val, 0.0f, 0.0f, 1.0f));
		}
	}
}

Ref<HybridTerrainStamp> HybridTerrainStamp::create_preset(const String &p_preset_name, const Vector2 &p_world_xz, float p_radius, float p_height_scale) {
	Ref<HybridTerrainStamp> s;
	s.instantiate();
	s->stamp_name = p_preset_name;
	s->world_position_xz = p_world_xz;
	s->radius = MAX(4.0f, p_radius);
	s->height_scale = p_height_scale;
	String key = p_preset_name.strip_edges().to_lower();
	if (key == "canon") {
		s->blend_mode = BLEND_SUBTRACT;
	} else if (key == "meseta" || key == "terraza") {
		s->blend_mode = BLEND_MAX;
	} else {
		s->blend_mode = BLEND_ADD;
	}
	s->_generate_preset_heightmap(p_preset_name, 64);
	return s;
}

float HybridTerrainStamp::evaluate_on_height(double p_wx, double p_wz, float p_base_height) const {
	if (!enabled || heightmap.is_null() || heightmap->is_empty()) {
		return p_base_height;
	}
	double dx = p_wx - double(world_position_xz.x);
	double dz = p_wz - double(world_position_xz.y);
	double dist_sq = dx * dx + dz * dz;
	double r = double(radius);
	if (dist_sq >= r * r) {
		return p_base_height;
	}

	// Rotate local sample into stamp space.
	double rad = Math::deg_to_rad(double(-rotation_deg));
	double c = std::cos(rad);
	double s = std::sin(rad);
	double lx = (dx * c - dz * s) / r;
	double lz = (dx * s + dz * c) / r;

	double u = CLAMP(lx * 0.5 + 0.5, 0.0, 1.0);
	double v = CLAMP(lz * 0.5 + 0.5, 0.0, 1.0);
	int w = heightmap->get_width();
	int h = heightmap->get_height();
	int px = CLAMP(int(u * double(w - 1)), 0, w - 1);
	int py = CLAMP(int(v * double(h - 1)), 0, h - 1);
	float sample = heightmap->get_pixel(px, py).r;

	float norm_r = float(std::sqrt(dist_sq) / r);
	float mask = 1.0f - Math::smoothstep(1.0f - mask_falloff, 1.0f, norm_r);
	float target = sample * height_scale;

	switch (blend_mode) {
		case BLEND_ADD:
			return p_base_height + target * mask;
		case BLEND_SUBTRACT:
			return p_base_height - target * mask;
		case BLEND_FLATTEN:
			return Math::lerp(p_base_height, target, mask);
		case BLEND_SMOOTH:
			return Math::lerp(p_base_height, (p_base_height + target) * 0.5f, mask);
		case BLEND_MAX:
			return Math::lerp(p_base_height, MAX(p_base_height, target), mask);
		case BLEND_MIN:
			return Math::lerp(p_base_height, MIN(p_base_height, target), mask);
	}
	return p_base_height;
}

uint64_t HybridTerrainStamp::compute_stamp_hash() const {
	uint64_t h = 14695981039346656037ULL;
	auto mix = [&](uint64_t v) {
		h ^= v;
		h *= 1099511628211ULL;
	};
	mix(uint64_t(stamp_name.hash()));
	mix(uint64_t(int64_t(world_position_xz.x * 100.0f)));
	mix(uint64_t(int64_t(world_position_xz.y * 100.0f)));
	mix(uint64_t(int64_t(radius * 100.0f)));
	mix(uint64_t(int64_t(height_scale * 100.0f)));
	mix(uint64_t(int64_t(rotation_deg * 100.0f)));
	mix(uint64_t(blend_mode));
	mix(uint64_t(enabled ? 1 : 0));
	return h;
}

void HybridTerrainStamp::_bind_methods() {
	ClassDB::bind_static_method("HybridTerrainStamp", D_METHOD("get_preset_names"), &HybridTerrainStamp::get_preset_names);
	ClassDB::bind_static_method("HybridTerrainStamp", D_METHOD("create_preset", "preset_name", "world_xz", "radius", "height_scale"), &HybridTerrainStamp::create_preset, DEFVAL(Vector2()), DEFVAL(160.0f), DEFVAL(48.0f));
	ClassDB::bind_method(D_METHOD("set_stamp_name", "name"), &HybridTerrainStamp::set_stamp_name);
	ClassDB::bind_method(D_METHOD("get_stamp_name"), &HybridTerrainStamp::get_stamp_name);
	ClassDB::bind_method(D_METHOD("set_world_position_xz", "pos"), &HybridTerrainStamp::set_world_position_xz);
	ClassDB::bind_method(D_METHOD("get_world_position_xz"), &HybridTerrainStamp::get_world_position_xz);
	ClassDB::bind_method(D_METHOD("set_radius", "radius"), &HybridTerrainStamp::set_radius);
	ClassDB::bind_method(D_METHOD("get_radius"), &HybridTerrainStamp::get_radius);
	ClassDB::bind_method(D_METHOD("set_height_scale", "scale"), &HybridTerrainStamp::set_height_scale);
	ClassDB::bind_method(D_METHOD("get_height_scale"), &HybridTerrainStamp::get_height_scale);
	ClassDB::bind_method(D_METHOD("set_rotation_deg", "deg"), &HybridTerrainStamp::set_rotation_deg);
	ClassDB::bind_method(D_METHOD("get_rotation_deg"), &HybridTerrainStamp::get_rotation_deg);
	ClassDB::bind_method(D_METHOD("set_mask_falloff", "falloff"), &HybridTerrainStamp::set_mask_falloff);
	ClassDB::bind_method(D_METHOD("get_mask_falloff"), &HybridTerrainStamp::get_mask_falloff);
	ClassDB::bind_method(D_METHOD("set_blend_mode", "mode"), &HybridTerrainStamp::set_blend_mode);
	ClassDB::bind_method(D_METHOD("get_blend_mode"), &HybridTerrainStamp::get_blend_mode);
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridTerrainStamp::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridTerrainStamp::is_enabled);
	ClassDB::bind_method(D_METHOD("get_heightmap"), &HybridTerrainStamp::get_heightmap);
	ClassDB::bind_method(D_METHOD("evaluate_on_height", "wx", "wz", "base_height"), &HybridTerrainStamp::evaluate_on_height);

	ADD_PROPERTY(PropertyInfo(Variant::STRING, "stamp_name"), "set_stamp_name", "get_stamp_name");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "world_position_xz"), "set_world_position_xz", "get_world_position_xz");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "radius"), "set_radius", "get_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "height_scale"), "set_height_scale", "get_height_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rotation_deg"), "set_rotation_deg", "get_rotation_deg");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "blend_mode", PROPERTY_HINT_ENUM, "Add,Subtract,Flatten,Smooth,Max,Min"), "set_blend_mode", "get_blend_mode");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");

	BIND_ENUM_CONSTANT(BLEND_ADD);
	BIND_ENUM_CONSTANT(BLEND_SUBTRACT);
	BIND_ENUM_CONSTANT(BLEND_FLATTEN);
	BIND_ENUM_CONSTANT(BLEND_SMOOTH);
	BIND_ENUM_CONSTANT(BLEND_MAX);
	BIND_ENUM_CONSTANT(BLEND_MIN);
}

// ======================== HybridSettlementStamp ========================

float HybridSettlementStamp::evaluate_terrace_height(double p_wx, double p_wz, float p_base_height) const {
	double dx = p_wx - double(world_position_xz.x);
	double dz = p_wz - double(world_position_xz.y);
	double d = std::sqrt(dx * dx + dz * dz);
	double outer = double(terrace_radius + talus_width);
	if (d >= outer) {
		return p_base_height;
	}
	if (d <= double(terrace_radius)) {
		return target_elevation;
	}
	float t = float((d - double(terrace_radius)) / MAX(0.01, double(talus_width)));
	float smooth_t = t * t * (3.0f - 2.0f * t);
	return Math::lerp(target_elevation, p_base_height, smooth_t);
}

Dictionary HybridSettlementStamp::build_metadata() const {
	Dictionary d;
	d["name"] = settlement_name;
	d["type"] = int(settlement_type);
	d["world_pos"] = Vector3(world_position_xz.x, target_elevation, world_position_xz.y);
	d["terrace_radius"] = terrace_radius;
	d["talus_width"] = talus_width;
	d["auto_connect_road"] = auto_connect_road;
	d["fast_travel_pin"] = register_fast_travel_pin;
	d["building_count"] = building_count;
	d["spawn_volume_type"] = (settlement_type == SETTLEMENT_BOSS_ZONE) ? "HybridSpawnerZone3D" : "HybridCrowdManager";
	return d;
}

uint64_t HybridSettlementStamp::compute_hash() const {
	uint64_t h = 14695981039346656037ULL;
	auto mix = [&](uint64_t v) {
		h ^= v;
		h *= 1099511628211ULL;
	};
	mix(uint64_t(settlement_name.hash()));
	mix(uint64_t(settlement_type));
	mix(uint64_t(int64_t(world_position_xz.x * 100.0f)));
	mix(uint64_t(int64_t(world_position_xz.y * 100.0f)));
	mix(uint64_t(int64_t(terrace_radius * 100.0f)));
	mix(uint64_t(int64_t(target_elevation * 100.0f)));
	return h;
}

void HybridSettlementStamp::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_settlement_name", "name"), &HybridSettlementStamp::set_settlement_name);
	ClassDB::bind_method(D_METHOD("get_settlement_name"), &HybridSettlementStamp::get_settlement_name);
	ClassDB::bind_method(D_METHOD("set_settlement_type", "type"), &HybridSettlementStamp::set_settlement_type);
	ClassDB::bind_method(D_METHOD("get_settlement_type"), &HybridSettlementStamp::get_settlement_type);
	ClassDB::bind_method(D_METHOD("set_world_position_xz", "pos"), &HybridSettlementStamp::set_world_position_xz);
	ClassDB::bind_method(D_METHOD("get_world_position_xz"), &HybridSettlementStamp::get_world_position_xz);
	ClassDB::bind_method(D_METHOD("set_terrace_radius", "radius"), &HybridSettlementStamp::set_terrace_radius);
	ClassDB::bind_method(D_METHOD("get_terrace_radius"), &HybridSettlementStamp::get_terrace_radius);
	ClassDB::bind_method(D_METHOD("set_talus_width", "width"), &HybridSettlementStamp::set_talus_width);
	ClassDB::bind_method(D_METHOD("get_talus_width"), &HybridSettlementStamp::get_talus_width);
	ClassDB::bind_method(D_METHOD("set_target_elevation", "y"), &HybridSettlementStamp::set_target_elevation);
	ClassDB::bind_method(D_METHOD("get_target_elevation"), &HybridSettlementStamp::get_target_elevation);
	ClassDB::bind_method(D_METHOD("set_auto_connect_road", "enabled"), &HybridSettlementStamp::set_auto_connect_road);
	ClassDB::bind_method(D_METHOD("is_auto_connect_road"), &HybridSettlementStamp::is_auto_connect_road);
	ClassDB::bind_method(D_METHOD("set_register_fast_travel_pin", "enabled"), &HybridSettlementStamp::set_register_fast_travel_pin);
	ClassDB::bind_method(D_METHOD("is_register_fast_travel_pin"), &HybridSettlementStamp::is_register_fast_travel_pin);
	ClassDB::bind_method(D_METHOD("set_building_count", "count"), &HybridSettlementStamp::set_building_count);
	ClassDB::bind_method(D_METHOD("get_building_count"), &HybridSettlementStamp::get_building_count);
	ClassDB::bind_method(D_METHOD("evaluate_terrace_height", "wx", "wz", "base_height"), &HybridSettlementStamp::evaluate_terrace_height);
	ClassDB::bind_method(D_METHOD("build_metadata"), &HybridSettlementStamp::build_metadata);

	ADD_PROPERTY(PropertyInfo(Variant::STRING, "settlement_name"), "set_settlement_name", "get_settlement_name");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "settlement_type", PROPERTY_HINT_ENUM, "Village,City,Ruin,BossZone"), "set_settlement_type", "get_settlement_type");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "world_position_xz"), "set_world_position_xz", "get_world_position_xz");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "terrace_radius"), "set_terrace_radius", "get_terrace_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "talus_width"), "set_talus_width", "get_talus_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "target_elevation"), "set_target_elevation", "get_target_elevation");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_connect_road"), "set_auto_connect_road", "is_auto_connect_road");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "register_fast_travel_pin"), "set_register_fast_travel_pin", "is_register_fast_travel_pin");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "building_count"), "set_building_count", "get_building_count");

	BIND_ENUM_CONSTANT(SETTLEMENT_VILLAGE);
	BIND_ENUM_CONSTANT(SETTLEMENT_CITY);
	BIND_ENUM_CONSTANT(SETTLEMENT_RUIN);
	BIND_ENUM_CONSTANT(SETTLEMENT_BOSS_ZONE);
}

// ======================== HybridWorldManualDelta (Layer 6) ========================

void HybridWorldManualDelta::add_sculpt_delta(const Vector2 &p_world_xz, float p_radius, float p_delta_y) {
	SculptDelta d;
	d.world_xz = p_world_xz;
	d.radius = MAX(1.0f, p_radius);
	d.delta_y = p_delta_y;
	sculpt_deltas.push_back(d);
}

void HybridWorldManualDelta::add_manual_prop(const StringName &p_id, const String &p_scene_path, const Transform3D &p_transform) {
	ManualProp p;
	p.id = p_id;
	p.scene_path = p_scene_path;
	p.transform = p_transform;
	manual_props.push_back(p);
}

Array HybridWorldManualDelta::get_manual_props() const {
	Array out;
	for (int i = 0; i < manual_props.size(); i++) {
		Dictionary d;
		d["id"] = String(manual_props[i].id);
		d["scene_path"] = manual_props[i].scene_path;
		d["transform"] = manual_props[i].transform;
		out.push_back(d);
	}
	return out;
}

void HybridWorldManualDelta::add_deleted_foliage_spot(const Vector2 &p_world_xz, float p_radius) {
	DeletedFoliageSpot s;
	s.world_xz = p_world_xz;
	s.radius = MAX(0.5f, p_radius);
	deleted_foliage.push_back(s);
}

bool HybridWorldManualDelta::is_foliage_deleted_at(const Vector2 &p_world_xz) const {
	for (int i = 0; i < deleted_foliage.size(); i++) {
		if (p_world_xz.distance_squared_to(deleted_foliage[i].world_xz) <= real_t(deleted_foliage[i].radius * deleted_foliage[i].radius)) {
			return true;
		}
	}
	return false;
}

float HybridWorldManualDelta::evaluate_height_delta(double p_wx, double p_wz) const {
	float total = 0.0f;
	for (int i = 0; i < sculpt_deltas.size(); i++) {
		const SculptDelta &sd = sculpt_deltas[i];
		double dx = p_wx - double(sd.world_xz.x);
		double dz = p_wz - double(sd.world_xz.y);
		double r = double(sd.radius);
		double dsq = dx * dx + dz * dz;
		if (dsq < r * r) {
			float norm_d = float(std::sqrt(dsq) / r);
			float w = 1.0f - norm_d * norm_d * (3.0f - 2.0f * norm_d);
			total += sd.delta_y * w;
		}
	}
	return total;
}

uint64_t HybridWorldManualDelta::compute_hash_for_bounds(double p_min_x, double p_min_z, double p_max_x, double p_max_z) const {
	uint64_t h = 14695981039346656037ULL;
	auto mix = [&](uint64_t v) {
		h ^= v;
		h *= 1099511628211ULL;
	};
	for (int i = 0; i < sculpt_deltas.size(); i++) {
		const SculptDelta &sd = sculpt_deltas[i];
		if (double(sd.world_xz.x) + sd.radius >= p_min_x && double(sd.world_xz.x) - sd.radius <= p_max_x &&
				double(sd.world_xz.y) + sd.radius >= p_min_z && double(sd.world_xz.y) - sd.radius <= p_max_z) {
			mix(uint64_t(int64_t(sd.world_xz.x * 10.0f)));
			mix(uint64_t(int64_t(sd.world_xz.y * 10.0f)));
			mix(uint64_t(int64_t(sd.delta_y * 100.0f)));
		}
	}
	mix(uint64_t(manual_props.size()));
	mix(uint64_t(deleted_foliage.size()));
	return h;
}

void HybridWorldManualDelta::clear_all() {
	sculpt_deltas.clear();
	manual_props.clear();
	deleted_foliage.clear();
}

void HybridWorldManualDelta::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add_sculpt_delta", "world_xz", "radius", "delta_y"), &HybridWorldManualDelta::add_sculpt_delta);
	ClassDB::bind_method(D_METHOD("get_sculpt_delta_count"), &HybridWorldManualDelta::get_sculpt_delta_count);
	ClassDB::bind_method(D_METHOD("add_manual_prop", "id", "scene_path", "transform"), &HybridWorldManualDelta::add_manual_prop);
	ClassDB::bind_method(D_METHOD("get_manual_props"), &HybridWorldManualDelta::get_manual_props);
	ClassDB::bind_method(D_METHOD("get_manual_prop_count"), &HybridWorldManualDelta::get_manual_prop_count);
	ClassDB::bind_method(D_METHOD("add_deleted_foliage_spot", "world_xz", "radius"), &HybridWorldManualDelta::add_deleted_foliage_spot);
	ClassDB::bind_method(D_METHOD("is_foliage_deleted_at", "world_xz"), &HybridWorldManualDelta::is_foliage_deleted_at);
	ClassDB::bind_method(D_METHOD("get_deleted_foliage_count"), &HybridWorldManualDelta::get_deleted_foliage_count);
	ClassDB::bind_method(D_METHOD("evaluate_height_delta", "wx", "wz"), &HybridWorldManualDelta::evaluate_height_delta);
	ClassDB::bind_method(D_METHOD("clear_all"), &HybridWorldManualDelta::clear_all);
}

// ======================== HybridChunkLockManager (P063) ========================

bool HybridChunkLockManager::lock_chunk(const Vector2i &p_coord, const String &p_developer, const String &p_note) {
	ERR_FAIL_COND_V(p_developer.is_empty(), false);
	if (const LockRecord *existing = locks.getptr(p_coord)) {
		if (existing->owner != p_developer) {
			return false;
		}
	}
	LockRecord rec;
	rec.owner = p_developer;
	rec.timestamp = Time::get_singleton() ? int64_t(Time::get_singleton()->get_unix_time_from_system()) : int64_t(0);
	rec.note = p_note;
	locks[p_coord] = rec;
	return true;
}

bool HybridChunkLockManager::unlock_chunk(const Vector2i &p_coord, const String &p_developer, bool p_force) {
	const LockRecord *existing = locks.getptr(p_coord);
	if (!existing) {
		return true;
	}
	if (!p_force && existing->owner != p_developer) {
		return false;
	}
	locks.erase(p_coord);
	return true;
}

bool HybridChunkLockManager::is_chunk_locked(const Vector2i &p_coord) const {
	return locks.has(p_coord);
}

String HybridChunkLockManager::get_lock_owner(const Vector2i &p_coord) const {
	const LockRecord *existing = locks.getptr(p_coord);
	return existing ? existing->owner : String();
}

Dictionary HybridChunkLockManager::get_all_locks() const {
	Dictionary out;
	for (const KeyValue<Vector2i, LockRecord> &kv : locks) {
		Dictionary d;
		d["owner"] = kv.value.owner;
		d["timestamp"] = kv.value.timestamp;
		d["note"] = kv.value.note;
		out[vformat("%d,%d", kv.key.x, kv.key.y)] = d;
	}
	return out;
}

Error HybridChunkLockManager::save_locks(const String &p_path) const {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	DirAccess::make_dir_recursive_absolute(abs.get_base_dir());
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), ERR_CANT_CREATE);
	f->store_string(JSON::stringify(get_all_locks(), "\t"));
	f->flush();
	return OK;
}

Error HybridChunkLockManager::load_locks(const String &p_path) {
	String abs = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	Ref<FileAccess> f = FileAccess::open(abs, FileAccess::READ);
	if (f.is_null()) {
		return ERR_FILE_NOT_FOUND;
	}
	Variant parsed = JSON::parse_string(f->get_as_text());
	if (parsed.get_type() != Variant::DICTIONARY) {
		return ERR_PARSE_ERROR;
	}
	locks.clear();
	Dictionary root = parsed;
	Array keys = root.keys();
	for (int i = 0; i < keys.size(); i++) {
		Vector<String> parts = String(keys[i]).split(",");
		if (parts.size() != 2) {
			continue;
		}
		Vector2i c(parts[0].to_int(), parts[1].to_int());
		Dictionary d = root[keys[i]];
		LockRecord r;
		r.owner = String(d.get("owner", ""));
		r.timestamp = int64_t(d.get("timestamp", int64_t(0)));
		r.note = String(d.get("note", ""));
		if (!r.owner.is_empty()) {
			locks[c] = r;
		}
	}
	return OK;
}

void HybridChunkLockManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("lock_chunk", "coord", "developer", "note"), &HybridChunkLockManager::lock_chunk, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("unlock_chunk", "coord", "developer", "force"), &HybridChunkLockManager::unlock_chunk, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("is_chunk_locked", "coord"), &HybridChunkLockManager::is_chunk_locked);
	ClassDB::bind_method(D_METHOD("get_lock_owner", "coord"), &HybridChunkLockManager::get_lock_owner);
	ClassDB::bind_method(D_METHOD("get_all_locks"), &HybridChunkLockManager::get_all_locks);
	ClassDB::bind_method(D_METHOD("save_locks", "path"), &HybridChunkLockManager::save_locks, DEFVAL("res://.hybrid_chunk_locks.json"));
	ClassDB::bind_method(D_METHOD("load_locks", "path"), &HybridChunkLockManager::load_locks, DEFVAL("res://.hybrid_chunk_locks.json"));
}
