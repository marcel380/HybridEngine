/**************************************************************************/
/*  hybrid_world_stamps.h                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/io/image.h"
#include "core/io/resource.h"
#include "core/templates/hash_map.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "core/variant/typed_array.h"

// HybridWorldStudio Phase 2: Reusable Non-Destructive Terrain Stamp with 8 procedural presets & 6 blend modes.
class HybridTerrainStamp : public Resource {
	GDCLASS(HybridTerrainStamp, Resource);

public:
	enum BlendMode {
		BLEND_ADD = 0,
		BLEND_SUBTRACT = 1,
		BLEND_FLATTEN = 2,
		BLEND_SMOOTH = 3,
		BLEND_MAX = 4,
		BLEND_MIN = 5,
	};

private:
	String stamp_name = "Volcan";
	Vector2 world_position_xz;
	float radius = 160.0f;
	float height_scale = 48.0f;
	float rotation_deg = 0.0f;
	float mask_falloff = 0.25f;
	BlendMode blend_mode = BLEND_ADD;
	bool enabled = true;
	Ref<Image> heightmap; // FORMAT_RF [0..1] normalized stamp height.

	void _generate_preset_heightmap(const String &p_preset_name, int p_res = 64);

protected:
	static void _bind_methods();

public:
	static PackedStringArray get_preset_names();
	static Ref<HybridTerrainStamp> create_preset(const String &p_preset_name, const Vector2 &p_world_xz = Vector2(), float p_radius = 160.0f, float p_height_scale = 48.0f);

	void set_stamp_name(const String &p_name) { stamp_name = p_name; }
	String get_stamp_name() const { return stamp_name; }

	void set_world_position_xz(const Vector2 &p_pos) { world_position_xz = p_pos; }
	Vector2 get_world_position_xz() const { return world_position_xz; }

	void set_radius(float p_radius) { radius = MAX(4.0f, p_radius); }
	float get_radius() const { return radius; }

	void set_height_scale(float p_scale) { height_scale = p_scale; }
	float get_height_scale() const { return height_scale; }

	void set_rotation_deg(float p_deg) { rotation_deg = p_deg; }
	float get_rotation_deg() const { return rotation_deg; }

	void set_mask_falloff(float p_falloff) { mask_falloff = CLAMP(p_falloff, 0.05f, 0.95f); }
	float get_mask_falloff() const { return mask_falloff; }

	void set_blend_mode(int p_mode) { blend_mode = BlendMode(CLAMP(p_mode, int(BLEND_ADD), int(BLEND_MIN))); }
	int get_blend_mode() const { return int(blend_mode); }

	void set_enabled(bool p_enabled) { enabled = p_enabled; }
	bool is_enabled() const { return enabled; }

	void set_heightmap(const Ref<Image> &p_img) { heightmap = p_img; }
	Ref<Image> get_heightmap() const { return heightmap; }

	float evaluate_on_height(double p_wx, double p_wz, float p_base_height) const;
	uint64_t compute_stamp_hash() const;

	HybridTerrainStamp();
};

VARIANT_ENUM_CAST(HybridTerrainStamp::BlendMode);

// HybridWorldStudio Phase 3: Settlement & POI Stamp (terrace flattening, road link, fast-travel pin, spawn volumes).
class HybridSettlementStamp : public Resource {
	GDCLASS(HybridSettlementStamp, Resource);

public:
	enum SettlementType {
		SETTLEMENT_VILLAGE = 0,
		SETTLEMENT_CITY = 1,
		SETTLEMENT_RUIN = 2,
		SETTLEMENT_BOSS_ZONE = 3,
	};

private:
	String settlement_name = "Aldea del Valle";
	SettlementType settlement_type = SETTLEMENT_VILLAGE;
	Vector2 world_position_xz;
	float terrace_radius = 42.0f;
	float talus_width = 18.0f;
	float target_elevation = 10.0f;
	bool auto_connect_road = true;
	bool register_fast_travel_pin = true;
	int building_count = 6;

protected:
	static void _bind_methods();

public:
	void set_settlement_name(const String &p_name) { settlement_name = p_name; }
	String get_settlement_name() const { return settlement_name; }

	void set_settlement_type(int p_type) { settlement_type = SettlementType(CLAMP(p_type, int(SETTLEMENT_VILLAGE), int(SETTLEMENT_BOSS_ZONE))); }
	int get_settlement_type() const { return int(settlement_type); }

	void set_world_position_xz(const Vector2 &p_pos) { world_position_xz = p_pos; }
	Vector2 get_world_position_xz() const { return world_position_xz; }

	void set_terrace_radius(float p_r) { terrace_radius = MAX(8.0f, p_r); }
	float get_terrace_radius() const { return terrace_radius; }

	void set_talus_width(float p_w) { talus_width = MAX(2.0f, p_w); }
	float get_talus_width() const { return talus_width; }

	void set_target_elevation(float p_y) { target_elevation = p_y; }
	float get_target_elevation() const { return target_elevation; }

	void set_auto_connect_road(bool p_en) { auto_connect_road = p_en; }
	bool is_auto_connect_road() const { return auto_connect_road; }

	void set_register_fast_travel_pin(bool p_en) { register_fast_travel_pin = p_en; }
	bool is_register_fast_travel_pin() const { return register_fast_travel_pin; }

	void set_building_count(int p_count) { building_count = CLAMP(p_count, 1, 64); }
	int get_building_count() const { return building_count; }

	float evaluate_terrace_height(double p_wx, double p_wz, float p_base_height) const;
	Dictionary build_metadata() const;
	uint64_t compute_hash() const;

	HybridSettlementStamp() = default;
};

VARIANT_ENUM_CAST(HybridSettlementStamp::SettlementType);

// HybridWorldStudio Phase 2 Layer 6: Protected Manual Edits (sculpt deltas, hand-placed props, deleted trees) never overwritten on rebuild.
class HybridWorldManualDelta : public Resource {
	GDCLASS(HybridWorldManualDelta, Resource);

private:
	struct SculptDelta {
		Vector2 world_xz;
		float radius = 8.0f;
		float delta_y = 0.0f;
	};

	struct ManualProp {
		StringName id;
		String scene_path;
		Transform3D transform;
	};

	struct DeletedFoliageSpot {
		Vector2 world_xz;
		float radius = 4.0f;
	};

	Vector<SculptDelta> sculpt_deltas;
	Vector<ManualProp> manual_props;
	Vector<DeletedFoliageSpot> deleted_foliage;

protected:
	static void _bind_methods();

public:
	void add_sculpt_delta(const Vector2 &p_world_xz, float p_radius, float p_delta_y);
	int get_sculpt_delta_count() const { return sculpt_deltas.size(); }

	void add_manual_prop(const StringName &p_id, const String &p_scene_path, const Transform3D &p_transform);
	Array get_manual_props() const;
	int get_manual_prop_count() const { return manual_props.size(); }

	void add_deleted_foliage_spot(const Vector2 &p_world_xz, float p_radius);
	bool is_foliage_deleted_at(const Vector2 &p_world_xz) const;
	int get_deleted_foliage_count() const { return deleted_foliage.size(); }

	float evaluate_height_delta(double p_wx, double p_wz) const;
	uint64_t compute_hash_for_bounds(double p_min_x, double p_min_z, double p_max_x, double p_max_z) const;
	void clear_all();

	HybridWorldManualDelta() = default;
};

// HybridWorldStudio Phase 3 + P063: Lightweight Team Chunk Lock Manager (.hybrid_chunk_locks.json).
class HybridChunkLockManager : public RefCounted {
	GDCLASS(HybridChunkLockManager, RefCounted);

private:
	struct LockRecord {
		String owner;
		int64_t timestamp = 0;
		String note;
	};

	HashMap<Vector2i, LockRecord> locks;

protected:
	static void _bind_methods();

public:
	bool lock_chunk(const Vector2i &p_coord, const String &p_developer, const String &p_note = String());
	bool unlock_chunk(const Vector2i &p_coord, const String &p_developer, bool p_force = false);
	bool is_chunk_locked(const Vector2i &p_coord) const;
	String get_lock_owner(const Vector2i &p_coord) const;
	Dictionary get_all_locks() const;
	Error save_locks(const String &p_path = "res://.hybrid_chunk_locks.json") const;
	Error load_locks(const String &p_path = "res://.hybrid_chunk_locks.json");

	HybridChunkLockManager() = default;
};
