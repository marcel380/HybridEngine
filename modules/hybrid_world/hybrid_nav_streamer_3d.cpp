/**************************************************************************/
/*  hybrid_nav_streamer_3d.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_nav_streamer_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"
#include "scene/main/viewport.h"

#ifndef NAVIGATION_3D_DISABLED
#include "scene/3d/navigation/navigation_region_3d.h"
#include "servers/navigation_3d/navigation_server_3d.h"
#endif

HybridNavStreamer3D::~HybridNavStreamer3D() {
	clear_regions();
}

void HybridNavStreamer3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				set_process(true);
			}
		} break;
		case NOTIFICATION_PROCESS: {
			if (enabled && !Engine::get_singleton()->is_editor_hint()) {
				update_nav_chunks();
			}
		} break;
	}
}

Node3D *HybridNavStreamer3D::_resolve_target() const {
	if (!target_path.is_empty() && is_inside_tree()) {
		if (Node3D *n = Object::cast_to<Node3D>(get_node_or_null(target_path))) {
			return n;
		}
	}
	if (is_inside_tree() && get_viewport()) {
		return get_viewport()->get_camera_3d();
	}
	return nullptr;
}

Node *HybridNavStreamer3D::_resolve_geometry_root() const {
	if (!source_geometry_root_path.is_empty() && is_inside_tree()) {
		if (Node *n = get_node_or_null(source_geometry_root_path)) {
			return n;
		}
	}
	return get_parent();
}

void HybridNavStreamer3D::_on_chunk_bake_finished(const Vector3i &p_coord) {
#ifndef NAVIGATION_3D_DISABLED
	if (!nav_chunks.has(p_coord)) {
		return;
	}
	NavChunk &nc = nav_chunks[p_coord];
	nc.baking = false;
	nc.ready = true;
	if (nc.region && nc.navmesh.is_valid()) {
		nc.region->set_navigation_mesh(nc.navmesh);
	}
	emit_signal(SNAME("nav_chunk_ready"), p_coord);
#endif
}

void HybridNavStreamer3D::update_nav_chunks() {
#ifndef NAVIGATION_3D_DISABLED
	if (!is_inside_tree()) {
		return;
	}
	Node3D *target = _resolve_target();
	Vector3 pos = target ? target->get_global_position() : get_global_position();
	Vector3i center(
			int(Math::floor(double(pos.x) / double(chunk_size))),
			0,
			int(Math::floor(double(pos.z) / double(chunk_size))));

	// 1. Remove out-of-range regions.
	Vector<Vector3i> to_remove;
	int baking_now = 0;
	for (const KeyValue<Vector3i, NavChunk> &E : nav_chunks) {
		if (E.value.baking) {
			baking_now++;
		}
		int d = MAX(Math::abs(E.key.x - center.x), Math::abs(E.key.z - center.z));
		if (d > active_radius_chunks + 1 && !E.value.baking) {
			to_remove.push_back(E.key);
		}
	}
	for (int i = 0; i < to_remove.size(); i++) {
		NavChunk nc = nav_chunks[to_remove[i]];
		if (nc.region) {
			nc.region->queue_free();
		}
		nav_chunks.erase(to_remove[i]);
		emit_signal(SNAME("nav_chunk_unloaded"), to_remove[i]);
	}

	// 2. Create / async-bake chunks in active radius.
	NavigationServer3D *ns = NavigationServer3D::get_singleton();
	Node *geo_root = _resolve_geometry_root();

	for (int dz = -active_radius_chunks; dz <= active_radius_chunks; dz++) {
		for (int dx = -active_radius_chunks; dx <= active_radius_chunks; dx++) {
			Vector3i coord = center + Vector3i(dx, 0, dz);
			if (nav_chunks.has(coord)) {
				continue;
			}
			NavChunk nc;
			nc.coord = coord;
			nc.region = memnew(NavigationRegion3D);
			nc.region->set_name(vformat("_NavChunk_%d_%d", coord.x, coord.z));
			add_child(nc.region);

			if (prebaked_navmeshes.has(coord)) {
				nc.navmesh = prebaked_navmeshes[coord];
				nc.region->set_navigation_mesh(nc.navmesh);
				nc.ready = true;
				nav_chunks[coord] = nc;
				emit_signal(SNAME("nav_chunk_ready"), coord);
			} else if (ns && geo_root && baking_now < max_concurrent_bakes) {
				nc.navmesh.instantiate();
				nc.navmesh->set_agent_radius(agent_radius);
				nc.navmesh->set_agent_height(agent_height);
				nc.navmesh->set_agent_max_slope(agent_max_slope);
				Vector3 min_pt(real_t(coord.x) * chunk_size, real_t(-256.0), real_t(coord.z) * chunk_size);
				nc.navmesh->set_filter_baking_aabb(AABB(min_pt, Vector3(chunk_size, real_t(512.0), chunk_size)));

				nc.source_geo.instantiate();
				ns->parse_source_geometry_data(nc.navmesh, nc.source_geo, geo_root);
				nc.baking = true;
				nav_chunks[coord] = nc;
				baking_now++;

				Callable cb = callable_mp(this, &HybridNavStreamer3D::_on_chunk_bake_finished).bind(coord);
				ns->bake_from_source_geometry_data_async(nc.navmesh, nc.source_geo, cb);
			} else {
				nav_chunks[coord] = nc;
			}
		}
	}
#endif
}

#ifndef NAVIGATION_3D_DISABLED
void HybridNavStreamer3D::register_prebaked_navmesh(const Vector3i &p_coord, const Ref<NavigationMesh> &p_mesh) {
	prebaked_navmeshes[p_coord] = p_mesh;
}
#endif

int HybridNavStreamer3D::get_active_region_count() const {
#ifndef NAVIGATION_3D_DISABLED
	return nav_chunks.size();
#else
	return 0;
#endif
}

int HybridNavStreamer3D::get_baking_count() const {
#ifndef NAVIGATION_3D_DISABLED
	int count = 0;
	for (const KeyValue<Vector3i, NavChunk> &E : nav_chunks) {
		if (E.value.baking) {
			count++;
		}
	}
	return count;
#else
	return 0;
#endif
}

void HybridNavStreamer3D::clear_regions() {
#ifndef NAVIGATION_3D_DISABLED
	for (KeyValue<Vector3i, NavChunk> &E : nav_chunks) {
		if (E.value.region && E.value.region->is_inside_tree()) {
			E.value.region->queue_free();
		}
	}
	nav_chunks.clear();
#endif
}

void HybridNavStreamer3D::set_enabled(bool p_enabled) { enabled = p_enabled; }
void HybridNavStreamer3D::set_chunk_size(real_t p_size) { chunk_size = MAX(real_t(16.0), p_size); }
void HybridNavStreamer3D::set_active_radius_chunks(int p_radius) { active_radius_chunks = CLAMP(p_radius, 0, 8); }
void HybridNavStreamer3D::set_agent_radius(float p_radius) { agent_radius = MAX(0.1f, p_radius); }
void HybridNavStreamer3D::set_agent_height(float p_height) { agent_height = MAX(0.2f, p_height); }
void HybridNavStreamer3D::set_agent_max_slope(float p_deg) { agent_max_slope = CLAMP(p_deg, 5.0f, 85.0f); }
void HybridNavStreamer3D::set_max_concurrent_bakes(int p_max) { max_concurrent_bakes = CLAMP(p_max, 1, 8); }
void HybridNavStreamer3D::set_target_path(const NodePath &p_path) { target_path = p_path; }
void HybridNavStreamer3D::set_source_geometry_root_path(const NodePath &p_path) { source_geometry_root_path = p_path; }

void HybridNavStreamer3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridNavStreamer3D::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridNavStreamer3D::is_enabled);
	ClassDB::bind_method(D_METHOD("set_chunk_size", "size"), &HybridNavStreamer3D::set_chunk_size);
	ClassDB::bind_method(D_METHOD("get_chunk_size"), &HybridNavStreamer3D::get_chunk_size);
	ClassDB::bind_method(D_METHOD("set_active_radius_chunks", "radius"), &HybridNavStreamer3D::set_active_radius_chunks);
	ClassDB::bind_method(D_METHOD("get_active_radius_chunks"), &HybridNavStreamer3D::get_active_radius_chunks);
	ClassDB::bind_method(D_METHOD("set_agent_radius", "radius"), &HybridNavStreamer3D::set_agent_radius);
	ClassDB::bind_method(D_METHOD("get_agent_radius"), &HybridNavStreamer3D::get_agent_radius);
	ClassDB::bind_method(D_METHOD("set_agent_height", "height"), &HybridNavStreamer3D::set_agent_height);
	ClassDB::bind_method(D_METHOD("get_agent_height"), &HybridNavStreamer3D::get_agent_height);
	ClassDB::bind_method(D_METHOD("set_agent_max_slope", "degrees"), &HybridNavStreamer3D::set_agent_max_slope);
	ClassDB::bind_method(D_METHOD("get_agent_max_slope"), &HybridNavStreamer3D::get_agent_max_slope);
	ClassDB::bind_method(D_METHOD("set_max_concurrent_bakes", "max_bakes"), &HybridNavStreamer3D::set_max_concurrent_bakes);
	ClassDB::bind_method(D_METHOD("get_max_concurrent_bakes"), &HybridNavStreamer3D::get_max_concurrent_bakes);
	ClassDB::bind_method(D_METHOD("set_target_path", "path"), &HybridNavStreamer3D::set_target_path);
	ClassDB::bind_method(D_METHOD("get_target_path"), &HybridNavStreamer3D::get_target_path);
	ClassDB::bind_method(D_METHOD("set_source_geometry_root_path", "path"), &HybridNavStreamer3D::set_source_geometry_root_path);
	ClassDB::bind_method(D_METHOD("get_source_geometry_root_path"), &HybridNavStreamer3D::get_source_geometry_root_path);

#ifndef NAVIGATION_3D_DISABLED
	ClassDB::bind_method(D_METHOD("register_prebaked_navmesh", "coord", "navmesh"), &HybridNavStreamer3D::register_prebaked_navmesh);
#endif
	ClassDB::bind_method(D_METHOD("update_nav_chunks"), &HybridNavStreamer3D::update_nav_chunks);
	ClassDB::bind_method(D_METHOD("get_active_region_count"), &HybridNavStreamer3D::get_active_region_count);
	ClassDB::bind_method(D_METHOD("get_baking_count"), &HybridNavStreamer3D::get_baking_count);
	ClassDB::bind_method(D_METHOD("clear_regions"), &HybridNavStreamer3D::clear_regions);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "chunk_size", PROPERTY_HINT_RANGE, "16.0,512.0,8.0,suffix:m"), "set_chunk_size", "get_chunk_size");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "active_radius_chunks", PROPERTY_HINT_RANGE, "0,8,1"), "set_active_radius_chunks", "get_active_radius_chunks");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "agent_radius", PROPERTY_HINT_RANGE, "0.1,8.0,0.05,suffix:m"), "set_agent_radius", "get_agent_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "agent_height", PROPERTY_HINT_RANGE, "0.2,12.0,0.1,suffix:m"), "set_agent_height", "get_agent_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "agent_max_slope", PROPERTY_HINT_RANGE, "5.0,85.0,1.0,suffix:deg"), "set_agent_max_slope", "get_agent_max_slope");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_concurrent_bakes", PROPERTY_HINT_RANGE, "1,8,1"), "set_max_concurrent_bakes", "get_max_concurrent_bakes");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "target_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_target_path", "get_target_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "source_geometry_root_path"), "set_source_geometry_root_path", "get_source_geometry_root_path");

	ADD_SIGNAL(MethodInfo("nav_chunk_ready", PropertyInfo(Variant::VECTOR3I, "coord")));
	ADD_SIGNAL(MethodInfo("nav_chunk_unloaded", PropertyInfo(Variant::VECTOR3I, "coord")));
}

#endif // _3D_DISABLED
