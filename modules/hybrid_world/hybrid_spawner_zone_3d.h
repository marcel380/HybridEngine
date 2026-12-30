/**************************************************************************/
/*  hybrid_spawner_zone_3d.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/vector.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/packed_scene.h"

class HybridSpawnerZone3D : public Node3D {
	GDCLASS(HybridSpawnerZone3D, Node3D);

private:
	bool enabled = true;
	Ref<PackedScene> spawn_scene;
	PackedStringArray allowed_biomes;
	PackedInt32Array allowed_weathers;
	float min_hour = 0.0f;
	float max_hour = 24.0f;
	int max_active_entities = 12;
	float spawn_radius = 36.0f;
	float min_player_distance = 12.0f;
	float despawn_radius = 96.0f;
	float spawn_interval_sec = 2.0f;
	int global_entity_cap = 256;
	NodePath sky_weather_path;
	NodePath terrain_path;

	static inline int global_active_count = 0;

	Vector<ObjectID> spawned_entities;
	double spawn_timer = 0.0;
	uint64_t rng_state = 123456789ULL;

	void _prune_dead_entities();
	void _despawn_far_entities(const Vector3 &p_ref_pos);
	Node *_find_sky_weather() const;
	Node *_find_terrain() const;
	float _randf();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	void set_spawn_scene(const Ref<PackedScene> &p_scene);
	Ref<PackedScene> get_spawn_scene() const { return spawn_scene; }

	void set_allowed_biomes(const PackedStringArray &p_biomes);
	PackedStringArray get_allowed_biomes() const { return allowed_biomes; }

	void set_allowed_weathers(const PackedInt32Array &p_weathers);
	PackedInt32Array get_allowed_weathers() const { return allowed_weathers; }

	void set_min_hour(float p_hour);
	float get_min_hour() const { return min_hour; }

	void set_max_hour(float p_hour);
	float get_max_hour() const { return max_hour; }

	void set_max_active_entities(int p_max);
	int get_max_active_entities() const { return max_active_entities; }

	void set_spawn_radius(float p_radius);
	float get_spawn_radius() const { return spawn_radius; }

	void set_min_player_distance(float p_dist);
	float get_min_player_distance() const { return min_player_distance; }

	void set_despawn_radius(float p_radius);
	float get_despawn_radius() const { return despawn_radius; }

	void set_spawn_interval_sec(float p_sec);
	float get_spawn_interval_sec() const { return spawn_interval_sec; }

	void set_global_entity_cap(int p_cap);
	int get_global_entity_cap() const { return global_entity_cap; }

	void set_sky_weather_path(const NodePath &p_path);
	NodePath get_sky_weather_path() const { return sky_weather_path; }

	void set_terrain_path(const NodePath &p_path);
	NodePath get_terrain_path() const { return terrain_path; }

	bool evaluate_conditions(const String &p_biome, float p_hour, int p_weather) const;
	Node3D *try_spawn_one();
	void despawn_all();
	int get_active_entity_count() const;
	static int get_global_active_entity_count() { return global_active_count; }

	HybridSpawnerZone3D() = default;
	~HybridSpawnerZone3D();
};

#endif // _3D_DISABLED
