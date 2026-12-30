/**************************************************************************/
/*  hybrid_spawner_zone_3d.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_spawner_zone_3d.h"

#ifndef _3D_DISABLED

#include "hybrid_biome_volume_3d.h"

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"
#include "scene/main/viewport.h"

HybridSpawnerZone3D::~HybridSpawnerZone3D() {
	global_active_count = MAX(0, global_active_count - spawned_entities.size());
	spawned_entities.clear();
}

float HybridSpawnerZone3D::_randf() {
	rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
	return float((rng_state >> 32) & 0xFFFFFF) / float(0x1000000);
}

void HybridSpawnerZone3D::_prune_dead_entities() {
	for (int i = spawned_entities.size() - 1; i >= 0; i--) {
		Node *n = Object::cast_to<Node>(ObjectDB::get_instance(spawned_entities[i]));
		if (!n || !n->is_inside_tree()) {
			spawned_entities.remove_at(i);
			global_active_count = MAX(0, global_active_count - 1);
		}
	}
}

void HybridSpawnerZone3D::_despawn_far_entities(const Vector3 &p_ref_pos) {
	real_t despawn_sq = real_t(despawn_radius) * real_t(despawn_radius);
	for (int i = spawned_entities.size() - 1; i >= 0; i--) {
		Node3D *n3d = Object::cast_to<Node3D>(ObjectDB::get_instance(spawned_entities[i]));
		if (!n3d || !n3d->is_inside_tree()) {
			spawned_entities.remove_at(i);
			global_active_count = MAX(0, global_active_count - 1);
			continue;
		}
		if (n3d->get_global_position().distance_squared_to(p_ref_pos) > despawn_sq) {
			n3d->queue_free();
			spawned_entities.remove_at(i);
			global_active_count = MAX(0, global_active_count - 1);
			emit_signal(SNAME("entity_despawned"), spawned_entities.size());
		}
	}
}

Node *HybridSpawnerZone3D::_find_sky_weather() const {
	if (!sky_weather_path.is_empty() && is_inside_tree()) {
		return get_node_or_null(sky_weather_path);
	}
	if (is_inside_tree() && get_parent()) {
		Node *p = get_parent();
		for (int i = 0; i < p->get_child_count(); i++) {
			if (p->get_child(i)->is_class("HybridSkyWeather3D")) {
				return p->get_child(i);
			}
		}
	}
	return nullptr;
}

Node *HybridSpawnerZone3D::_find_terrain() const {
	if (!terrain_path.is_empty() && is_inside_tree()) {
		return get_node_or_null(terrain_path);
	}
	if (is_inside_tree() && get_parent()) {
		Node *p = get_parent();
		for (int i = 0; i < p->get_child_count(); i++) {
			if (p->get_child(i)->is_class("HybridTerrain3D")) {
				return p->get_child(i);
			}
		}
	}
	return nullptr;
}

void HybridSpawnerZone3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				set_process(true);
			}
		} break;
		case NOTIFICATION_PROCESS: {
			if (!enabled || Engine::get_singleton()->is_editor_hint()) {
				return;
			}
			_prune_dead_entities();
			Vector3 ref_pos = get_global_position();
			if (get_viewport() && get_viewport()->get_camera_3d()) {
				ref_pos = get_viewport()->get_camera_3d()->get_global_position();
			}
			_despawn_far_entities(ref_pos);

			spawn_timer += get_process_delta_time();
			if (spawn_timer >= double(spawn_interval_sec)) {
				spawn_timer = 0.0;
				try_spawn_one();
			}
		} break;
	}
}

bool HybridSpawnerZone3D::evaluate_conditions(const String &p_biome, float p_hour, int p_weather) const {
	if (!enabled) {
		return false;
	}
	// Time window (supports wrap-around like 20.0 -> 5.0 for nocturnal spawns!).
	float h = Math::fposmod(p_hour, 24.0f);
	bool time_ok = (min_hour <= max_hour)
			? (h >= min_hour && h <= max_hour)
			: (h >= min_hour || h <= max_hour);
	if (!time_ok) {
		return false;
	}

	if (!allowed_biomes.is_empty()) {
		bool biome_ok = false;
		for (int i = 0; i < allowed_biomes.size(); i++) {
			if (allowed_biomes[i] == p_biome) {
				biome_ok = true;
				break;
			}
		}
		if (!biome_ok) {
			return false;
		}
	}

	if (!allowed_weathers.is_empty()) {
		bool weather_ok = false;
		for (int i = 0; i < allowed_weathers.size(); i++) {
			if (allowed_weathers[i] == p_weather) {
				weather_ok = true;
				break;
			}
		}
		if (!weather_ok) {
			return false;
		}
	}
	return true;
}

Node3D *HybridSpawnerZone3D::try_spawn_one() {
	_prune_dead_entities();
	if (!enabled || spawn_scene.is_null() || !is_inside_tree()) {
		return nullptr;
	}
	if (spawned_entities.size() >= max_active_entities || global_active_count >= global_entity_cap) {
		return nullptr;
	}

	Vector3 zone_pos = get_global_position();
	Dictionary biome_info = HybridBiomeVolume3D::evaluate_blend_at(zone_pos);
	String biome = String(biome_info.get("biome_name", "Default"));
	float hour = 12.0f;
	int weather = 0;
	if (Node *sw = _find_sky_weather()) {
		if (sw->has_method(SNAME("get_time_of_day"))) {
			hour = float(sw->call(SNAME("get_time_of_day")));
		}
		if (sw->has_method(SNAME("get_weather"))) {
			weather = int(sw->call(SNAME("get_weather")));
		}
	}
	if (!evaluate_conditions(biome, hour, weather)) {
		return nullptr;
	}

	Vector3 cam_pos = zone_pos;
	bool has_cam = false;
	if (get_viewport() && get_viewport()->get_camera_3d()) {
		cam_pos = get_viewport()->get_camera_3d()->get_global_position();
		has_cam = true;
	}

	Vector3 spawn_pos = zone_pos;
	for (int attempt = 0; attempt < 8; attempt++) {
		float ang = _randf() * float(Math::TAU);
		float rad = Math::sqrt(_randf()) * spawn_radius;
		Vector3 candidate = zone_pos + Vector3(Math::cos(ang) * rad, 0.0f, Math::sin(ang) * rad);
		if (has_cam && candidate.distance_to(cam_pos) < real_t(min_player_distance)) {
			continue;
		}
		if (Node *t = _find_terrain()) {
			if (t->has_method(SNAME("get_height_at"))) {
				candidate.y = real_t(float(t->call(SNAME("get_height_at"), candidate)));
			}
		}
		spawn_pos = candidate;
		break;
	}

	Node *inst = spawn_scene->instantiate();
	Node3D *n3d = Object::cast_to<Node3D>(inst);
	if (!n3d) {
		if (inst) {
			memdelete(inst);
		}
		return nullptr;
	}

	add_child(n3d);
	n3d->set_global_position(spawn_pos);
	spawned_entities.push_back(n3d->get_instance_id());
	global_active_count++;
	emit_signal(SNAME("entity_spawned"), n3d);
	return n3d;
}

void HybridSpawnerZone3D::despawn_all() {
	for (int i = 0; i < spawned_entities.size(); i++) {
		Node *n = Object::cast_to<Node>(ObjectDB::get_instance(spawned_entities[i]));
		if (n) {
			n->queue_free();
		}
	}
	global_active_count = MAX(0, global_active_count - spawned_entities.size());
	spawned_entities.clear();
}

int HybridSpawnerZone3D::get_active_entity_count() const {
	int alive = 0;
	for (int i = 0; i < spawned_entities.size(); i++) {
		Node *n = Object::cast_to<Node>(ObjectDB::get_instance(spawned_entities[i]));
		if (n && n->is_inside_tree()) {
			alive++;
		}
	}
	return alive;
}

void HybridSpawnerZone3D::set_enabled(bool p_enabled) { enabled = p_enabled; }
void HybridSpawnerZone3D::set_spawn_scene(const Ref<PackedScene> &p_scene) { spawn_scene = p_scene; }
void HybridSpawnerZone3D::set_allowed_biomes(const PackedStringArray &p_biomes) { allowed_biomes = p_biomes; }
void HybridSpawnerZone3D::set_allowed_weathers(const PackedInt32Array &p_weathers) { allowed_weathers = p_weathers; }
void HybridSpawnerZone3D::set_min_hour(float p_hour) { min_hour = CLAMP(p_hour, 0.0f, 24.0f); }
void HybridSpawnerZone3D::set_max_hour(float p_hour) { max_hour = CLAMP(p_hour, 0.0f, 24.0f); }
void HybridSpawnerZone3D::set_max_active_entities(int p_max) { max_active_entities = CLAMP(p_max, 0, 512); }
void HybridSpawnerZone3D::set_spawn_radius(float p_radius) { spawn_radius = MAX(1.0f, p_radius); }
void HybridSpawnerZone3D::set_min_player_distance(float p_dist) { min_player_distance = MAX(0.0f, p_dist); }
void HybridSpawnerZone3D::set_despawn_radius(float p_radius) { despawn_radius = MAX(spawn_radius + 4.0f, p_radius); }
void HybridSpawnerZone3D::set_spawn_interval_sec(float p_sec) { spawn_interval_sec = MAX(0.1f, p_sec); }
void HybridSpawnerZone3D::set_global_entity_cap(int p_cap) { global_entity_cap = CLAMP(p_cap, 1, 4096); }
void HybridSpawnerZone3D::set_sky_weather_path(const NodePath &p_path) { sky_weather_path = p_path; }
void HybridSpawnerZone3D::set_terrain_path(const NodePath &p_path) { terrain_path = p_path; }

void HybridSpawnerZone3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridSpawnerZone3D::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridSpawnerZone3D::is_enabled);
	ClassDB::bind_method(D_METHOD("set_spawn_scene", "scene"), &HybridSpawnerZone3D::set_spawn_scene);
	ClassDB::bind_method(D_METHOD("get_spawn_scene"), &HybridSpawnerZone3D::get_spawn_scene);
	ClassDB::bind_method(D_METHOD("set_allowed_biomes", "biomes"), &HybridSpawnerZone3D::set_allowed_biomes);
	ClassDB::bind_method(D_METHOD("get_allowed_biomes"), &HybridSpawnerZone3D::get_allowed_biomes);
	ClassDB::bind_method(D_METHOD("set_allowed_weathers", "weathers"), &HybridSpawnerZone3D::set_allowed_weathers);
	ClassDB::bind_method(D_METHOD("get_allowed_weathers"), &HybridSpawnerZone3D::get_allowed_weathers);
	ClassDB::bind_method(D_METHOD("set_min_hour", "hour"), &HybridSpawnerZone3D::set_min_hour);
	ClassDB::bind_method(D_METHOD("get_min_hour"), &HybridSpawnerZone3D::get_min_hour);
	ClassDB::bind_method(D_METHOD("set_max_hour", "hour"), &HybridSpawnerZone3D::set_max_hour);
	ClassDB::bind_method(D_METHOD("get_max_hour"), &HybridSpawnerZone3D::get_max_hour);
	ClassDB::bind_method(D_METHOD("set_max_active_entities", "max_count"), &HybridSpawnerZone3D::set_max_active_entities);
	ClassDB::bind_method(D_METHOD("get_max_active_entities"), &HybridSpawnerZone3D::get_max_active_entities);
	ClassDB::bind_method(D_METHOD("set_spawn_radius", "radius"), &HybridSpawnerZone3D::set_spawn_radius);
	ClassDB::bind_method(D_METHOD("get_spawn_radius"), &HybridSpawnerZone3D::get_spawn_radius);
	ClassDB::bind_method(D_METHOD("set_min_player_distance", "distance"), &HybridSpawnerZone3D::set_min_player_distance);
	ClassDB::bind_method(D_METHOD("get_min_player_distance"), &HybridSpawnerZone3D::get_min_player_distance);
	ClassDB::bind_method(D_METHOD("set_despawn_radius", "radius"), &HybridSpawnerZone3D::set_despawn_radius);
	ClassDB::bind_method(D_METHOD("get_despawn_radius"), &HybridSpawnerZone3D::get_despawn_radius);
	ClassDB::bind_method(D_METHOD("set_spawn_interval_sec", "seconds"), &HybridSpawnerZone3D::set_spawn_interval_sec);
	ClassDB::bind_method(D_METHOD("get_spawn_interval_sec"), &HybridSpawnerZone3D::get_spawn_interval_sec);
	ClassDB::bind_method(D_METHOD("set_global_entity_cap", "cap"), &HybridSpawnerZone3D::set_global_entity_cap);
	ClassDB::bind_method(D_METHOD("get_global_entity_cap"), &HybridSpawnerZone3D::get_global_entity_cap);
	ClassDB::bind_method(D_METHOD("set_sky_weather_path", "path"), &HybridSpawnerZone3D::set_sky_weather_path);
	ClassDB::bind_method(D_METHOD("get_sky_weather_path"), &HybridSpawnerZone3D::get_sky_weather_path);
	ClassDB::bind_method(D_METHOD("set_terrain_path", "path"), &HybridSpawnerZone3D::set_terrain_path);
	ClassDB::bind_method(D_METHOD("get_terrain_path"), &HybridSpawnerZone3D::get_terrain_path);

	ClassDB::bind_method(D_METHOD("evaluate_conditions", "biome", "hour", "weather"), &HybridSpawnerZone3D::evaluate_conditions);
	ClassDB::bind_method(D_METHOD("try_spawn_one"), &HybridSpawnerZone3D::try_spawn_one);
	ClassDB::bind_method(D_METHOD("despawn_all"), &HybridSpawnerZone3D::despawn_all);
	ClassDB::bind_method(D_METHOD("get_active_entity_count"), &HybridSpawnerZone3D::get_active_entity_count);
	ClassDB::bind_static_method("HybridSpawnerZone3D", D_METHOD("get_global_active_entity_count"), &HybridSpawnerZone3D::get_global_active_entity_count);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "spawn_scene", PROPERTY_HINT_RESOURCE_TYPE, "PackedScene"), "set_spawn_scene", "get_spawn_scene");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "allowed_biomes"), "set_allowed_biomes", "get_allowed_biomes");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_INT32_ARRAY, "allowed_weathers"), "set_allowed_weathers", "get_allowed_weathers");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "min_hour", PROPERTY_HINT_RANGE, "0.0,24.0,0.25,suffix:h"), "set_min_hour", "get_min_hour");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_hour", PROPERTY_HINT_RANGE, "0.0,24.0,0.25,suffix:h"), "set_max_hour", "get_max_hour");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_active_entities", PROPERTY_HINT_RANGE, "0,512,1"), "set_max_active_entities", "get_max_active_entities");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "spawn_radius", PROPERTY_HINT_RANGE, "1.0,500.0,1.0,suffix:m"), "set_spawn_radius", "get_spawn_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "min_player_distance", PROPERTY_HINT_RANGE, "0.0,200.0,1.0,suffix:m"), "set_min_player_distance", "get_min_player_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "despawn_radius", PROPERTY_HINT_RANGE, "8.0,2000.0,4.0,suffix:m"), "set_despawn_radius", "get_despawn_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "spawn_interval_sec", PROPERTY_HINT_RANGE, "0.1,60.0,0.1,suffix:s"), "set_spawn_interval_sec", "get_spawn_interval_sec");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "global_entity_cap", PROPERTY_HINT_RANGE, "1,4096,1"), "set_global_entity_cap", "get_global_entity_cap");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "sky_weather_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HybridSkyWeather3D"), "set_sky_weather_path", "get_sky_weather_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "terrain_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HybridTerrain3D"), "set_terrain_path", "get_terrain_path");

	ADD_SIGNAL(MethodInfo("entity_spawned", PropertyInfo(Variant::OBJECT, "entity", PROPERTY_HINT_NODE_TYPE, "Node3D")));
	ADD_SIGNAL(MethodInfo("entity_despawned", PropertyInfo(Variant::INT, "remaining")));
}

#endif // _3D_DISABLED
