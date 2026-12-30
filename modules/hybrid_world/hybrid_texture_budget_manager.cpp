/**************************************************************************/
/*  hybrid_texture_budget_manager.cpp                                     */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_texture_budget_manager.h"

#include "core/config/project_settings.h"
#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/main/window.h"
#include "servers/rendering/rendering_server.h"

#ifndef _3D_DISABLED
#include "scene/3d/camera_3d.h"
#include "scene/3d/node_3d.h"
#include "scene/3d/visual_instance_3d.h"
#endif // _3D_DISABLED

HybridTextureBudgetManager::HybridTextureBudgetManager() {
	singleton = this;
}

HybridTextureBudgetManager::~HybridTextureBudgetManager() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridTextureBudgetManager::_on_deferred_init() {
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting("hybrid_engine/world/texture_vram_budget_mb")) {
		int cfg = int(ProjectSettings::get_singleton()->get_setting("hybrid_engine/world/texture_vram_budget_mb", 6144));
		if (cfg >= 512) {
			budget_mb = cfg;
		}
	}
	_ensure_connected();
}

void HybridTextureBudgetManager::_ensure_connected() {
	if (tree_connected || !SceneTree::get_singleton()) {
		return;
	}
	SceneTree::get_singleton()->connect(SNAME("process_frame"), callable_mp(this, &HybridTextureBudgetManager::_on_process_frame));
	tree_connected = true;
}

void HybridTextureBudgetManager::_disconnect_signals() {
	if (tree_connected && SceneTree::get_singleton()) {
		Callable cb = callable_mp(this, &HybridTextureBudgetManager::_on_process_frame);
		if (SceneTree::get_singleton()->is_connected(SNAME("process_frame"), cb)) {
			SceneTree::get_singleton()->disconnect(SNAME("process_frame"), cb);
		}
		tree_connected = false;
	}
}

void HybridTextureBudgetManager::_on_process_frame() {
	if (!auto_manage || tracked_entries.is_empty()) {
		return;
	}
	update_accum += 0.016;
	if (update_accum < 0.25) {
		return;
	}
	update_accum = 0.0;

#ifndef _3D_DISABLED
	Vector3 cam_pos;
	if (SceneTree *tree = SceneTree::get_singleton()) {
		if (Viewport *vp = tree->get_root()) {
			if (Camera3D *cam = vp->get_camera_3d()) {
				cam_pos = cam->get_global_position();
			}
		}
	}
	update_budget(cam_pos);
#endif
}

void HybridTextureBudgetManager::set_budget_mb(int p_mb) {
	budget_mb = CLAMP(p_mb, 512, 65536);
}

void HybridTextureBudgetManager::set_auto_manage(bool p_enable) {
	auto_manage = p_enable;
}

void HybridTextureBudgetManager::set_far_distance(float p_dist) {
	far_distance_m = MAX(16.0f, p_dist);
}

void HybridTextureBudgetManager::register_tracked_node(Node3D *p_node, float p_priority, const String &p_deferred_texture_path) {
#ifndef _3D_DISABLED
	ERR_FAIL_NULL(p_node);
	_ensure_connected();
	TrackedEntry e;
	e.node_id = p_node->get_instance_id();
	e.priority = CLAMP(p_priority, 0.1f, 10.0f);
	e.deferred_texture_path = p_deferred_texture_path;
	if (GeometryInstance3D *gi = Object::cast_to<GeometryInstance3D>(p_node)) {
		e.orig_lod_bias = gi->get_lod_bias();
	}
	tracked_entries[e.node_id] = e;
#endif
}

void HybridTextureBudgetManager::unregister_tracked_node(Node3D *p_node) {
#ifndef _3D_DISABLED
	if (!p_node) {
		return;
	}
	tracked_entries.erase(p_node->get_instance_id());
#endif
}

void HybridTextureBudgetManager::clear_tracked_nodes() {
	tracked_entries.clear();
}

double HybridTextureBudgetManager::get_current_vram_mb() const {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!rs) {
		return 0.0;
	}
	uint64_t bytes = rs->get_rendering_info(RSE::RENDERING_INFO_VIDEO_MEM_USED);
	return double(bytes) / (1024.0 * 1024.0);
}

double HybridTextureBudgetManager::get_current_texture_mem_mb() const {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!rs) {
		return 0.0;
	}
	uint64_t bytes = rs->get_rendering_info(RSE::RENDERING_INFO_TEXTURE_MEM_USED);
	return double(bytes) / (1024.0 * 1024.0);
}

float HybridTextureBudgetManager::get_vram_pressure() const {
	double used = get_current_vram_mb();
	return CLAMP(float(used / double(MAX(1, budget_mb))), 0.0f, 2.0f);
}

void HybridTextureBudgetManager::update_budget(const Vector3 &p_camera_pos) {
	float pressure = get_vram_pressure();
	float global_scale = 1.0f;

	if (pressure >= hard_pressure_ratio) {
		current_recommended_mipmap_bias = 1.5f;
		global_scale = 0.45f;
	} else if (pressure >= soft_pressure_ratio) {
		float t = (pressure - soft_pressure_ratio) / MAX(0.01f, hard_pressure_ratio - soft_pressure_ratio);
		current_recommended_mipmap_bias = Math::lerp(0.25f, 1.5f, t);
		global_scale = Math::lerp(0.85f, 0.45f, t);
	} else {
		current_recommended_mipmap_bias = 0.0f;
		global_scale = 1.0f;
	}

#ifndef _3D_DISABLED
	Vector<ObjectID> dead_ids;
	for (KeyValue<ObjectID, TrackedEntry> &E : tracked_entries) {
		Node3D *n = Object::cast_to<Node3D>(ObjectDB::get_instance(E.key));
		if (!n || !n->is_inside_tree()) {
			dead_ids.push_back(E.key);
			continue;
		}
		TrackedEntry &entry = E.value;
		float dist = float(n->get_global_position().distance_to(p_camera_pos));
		entry.last_distance = dist;

		// Adjust GeometryInstance3D LOD bias based on camera distance, priority, and VRAM pressure.
		if (GeometryInstance3D *gi = Object::cast_to<GeometryInstance3D>(n)) {
			float dist_factor = CLAMP(1.0f - (dist / (far_distance_m * entry.priority)) * 0.65f, 0.25f, 1.0f);
			gi->set_lod_bias(CLAMP(entry.orig_lod_bias * dist_factor * global_scale, 0.1f, 4.0f));
		}

		// Kick off deferred texture load only when object enters active range and VRAM has headroom.
		if (!entry.deferred_texture_path.is_empty() && !entry.deferred_loaded &&
				dist <= far_distance_m * 0.75f && pressure < hard_pressure_ratio) {
			ResourceLoader::load_threaded_request(entry.deferred_texture_path, "Texture2D");
			entry.deferred_loaded = true;
		}
	}
	for (int i = 0; i < dead_ids.size(); i++) {
		tracked_entries.erase(dead_ids[i]);
	}
#endif
}

Dictionary HybridTextureBudgetManager::get_stats() const {
	Dictionary d;
	d["budget_mb"] = budget_mb;
	d["vram_used_mb"] = get_current_vram_mb();
	d["texture_mem_mb"] = get_current_texture_mem_mb();
	d["vram_pressure"] = get_vram_pressure();
	d["recommended_lod_bias"] = current_recommended_mipmap_bias;
	d["tracked_nodes"] = tracked_entries.size();
	return d;
}

void HybridTextureBudgetManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_budget_mb", "budget_mb"), &HybridTextureBudgetManager::set_budget_mb);
	ClassDB::bind_method(D_METHOD("get_budget_mb"), &HybridTextureBudgetManager::get_budget_mb);
	ClassDB::bind_method(D_METHOD("set_auto_manage", "enable"), &HybridTextureBudgetManager::set_auto_manage);
	ClassDB::bind_method(D_METHOD("is_auto_manage_enabled"), &HybridTextureBudgetManager::is_auto_manage_enabled);
	ClassDB::bind_method(D_METHOD("set_far_distance", "distance"), &HybridTextureBudgetManager::set_far_distance);
	ClassDB::bind_method(D_METHOD("get_far_distance"), &HybridTextureBudgetManager::get_far_distance);

	ClassDB::bind_method(D_METHOD("register_tracked_node", "node", "priority", "deferred_texture_path"), &HybridTextureBudgetManager::register_tracked_node, DEFVAL(1.0f), DEFVAL(""));
	ClassDB::bind_method(D_METHOD("unregister_tracked_node", "node"), &HybridTextureBudgetManager::unregister_tracked_node);
	ClassDB::bind_method(D_METHOD("clear_tracked_nodes"), &HybridTextureBudgetManager::clear_tracked_nodes);

	ClassDB::bind_method(D_METHOD("get_current_vram_mb"), &HybridTextureBudgetManager::get_current_vram_mb);
	ClassDB::bind_method(D_METHOD("get_current_texture_mem_mb"), &HybridTextureBudgetManager::get_current_texture_mem_mb);
	ClassDB::bind_method(D_METHOD("get_vram_pressure"), &HybridTextureBudgetManager::get_vram_pressure);
	ClassDB::bind_method(D_METHOD("get_recommended_lod_bias"), &HybridTextureBudgetManager::get_recommended_lod_bias);
	ClassDB::bind_method(D_METHOD("update_budget", "camera_pos"), &HybridTextureBudgetManager::update_budget);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridTextureBudgetManager::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "budget_mb", PROPERTY_HINT_RANGE, "512,32768,256,suffix:MB"), "set_budget_mb", "get_budget_mb");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_manage"), "set_auto_manage", "is_auto_manage_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "far_distance", PROPERTY_HINT_RANGE, "16.0,2000.0,8.0,suffix:m"), "set_far_distance", "get_far_distance");
}
