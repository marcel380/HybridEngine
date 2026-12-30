/**************************************************************************/
/*  hybrid_light_lod_manager.cpp                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_light_lod_manager.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/main/viewport.h"

namespace hybrid_light_lod_detail {

struct LightSortItem {
	ObjectID id;
	Light3D *light = nullptr;
	Node3D *halo = nullptr;
	float dist = 0.0f;
	float weighted_dist = 0.0f;
	real_t base_energy = 1.0;
	bool orig_shadow = false;
	bool operator<(const LightSortItem &p_o) const {
		return weighted_dist < p_o.weighted_dist;
	}
};

} // namespace hybrid_light_lod_detail

void HybridLightLODManager::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (auto_collect_children) {
				collect_lights_from(this);
			}
			if (!Engine::get_singleton()->is_editor_hint()) {
				set_process(true);
			}
		} break;
		case NOTIFICATION_PROCESS: {
			if (enabled && !Engine::get_singleton()->is_editor_hint()) {
				Vector3 cam_pos = get_global_position();
				if (get_viewport() && get_viewport()->get_camera_3d()) {
					cam_pos = get_viewport()->get_camera_3d()->get_global_position();
				}
				update_lights(cam_pos);
			}
		} break;
	}
}

void HybridLightLODManager::register_light(Light3D *p_light, Node3D *p_optional_halo, float p_priority) {
	ERR_FAIL_NULL(p_light);
	// Never hijack DirectionalLight3D sun/moon lights.
	if (Object::cast_to<DirectionalLight3D>(p_light)) {
		return;
	}
	ManagedLight ml;
	ml.light_id = p_light->get_instance_id();
	ml.halo_id = p_optional_halo ? p_optional_halo->get_instance_id() : ObjectID();
	ml.base_energy = p_light->get_param(Light3D::PARAM_ENERGY);
	ml.orig_shadow = p_light->has_shadow();
	ml.priority = CLAMP(p_priority, 0.1f, 10.0f);
	lights[ml.light_id] = ml;
}

void HybridLightLODManager::unregister_light(Light3D *p_light) {
	if (!p_light) {
		return;
	}
	lights.erase(p_light->get_instance_id());
}

int HybridLightLODManager::collect_lights_from(Node *p_root) {
	ERR_FAIL_NULL_V(p_root, 0);
	int before = lights.size();
	Vector<Node *> stack;
	stack.push_back(p_root);
	while (!stack.is_empty()) {
		Node *n = stack[stack.size() - 1];
		stack.resize(stack.size() - 1);
		if (Light3D *l = Object::cast_to<Light3D>(n)) {
			if (!Object::cast_to<DirectionalLight3D>(l)) {
				register_light(l);
			}
		}
		for (int i = 0; i < n->get_child_count(); i++) {
			stack.push_back(n->get_child(i));
		}
	}
	return lights.size() - before;
}

void HybridLightLODManager::clear_lights() {
	lights.clear();
}

void HybridLightLODManager::update_lights(const Vector3 &p_camera_pos) {
	Vector<hybrid_light_lod_detail::LightSortItem> sorted;
	Vector<ObjectID> dead;

	for (const KeyValue<ObjectID, ManagedLight> &E : lights) {
		Light3D *l = Object::cast_to<Light3D>(ObjectDB::get_instance(E.key));
		if (!l || !l->is_inside_tree()) {
			dead.push_back(E.key);
			continue;
		}
		hybrid_light_lod_detail::LightSortItem item;
		item.id = E.key;
		item.light = l;
		item.halo = E.value.halo_id.is_valid() ? Object::cast_to<Node3D>(ObjectDB::get_instance(E.value.halo_id)) : nullptr;
		item.dist = float(l->get_global_position().distance_to(p_camera_pos));
		item.weighted_dist = item.dist / E.value.priority;
		item.base_energy = E.value.base_energy;
		item.orig_shadow = E.value.orig_shadow;
		sorted.push_back(item);
	}
	for (int i = 0; i < dead.size(); i++) {
		lights.erase(dead[i]);
	}

	sorted.sort();

	int shadows_used = 0;
	int active_used = 0;
	int halo_only = 0;

	for (int i = 0; i < sorted.size(); i++) {
		const hybrid_light_lod_detail::LightSortItem &it = sorted[i];
		if (it.dist >= cull_distance || active_used >= max_active_lights) {
			it.light->set_visible(false);
			it.light->set_shadow(false);
			if (it.halo) {
				it.halo->set_visible(true);
			}
			halo_only++;
			continue;
		}

		it.light->set_visible(true);
		active_used++;

		float atten = 1.0f;
		if (it.dist > fade_start_distance) {
			float denom = MAX(1.0f, cull_distance - fade_start_distance);
			atten = CLAMP(1.0f - (it.dist - fade_start_distance) / denom, 0.0f, 1.0f);
		}
		it.light->set_param(Light3D::PARAM_ENERGY, it.base_energy * real_t(atten));

		bool enable_shadow = it.orig_shadow && (it.dist <= shadow_distance) && (shadows_used < max_shadow_lights);
		it.light->set_shadow(enable_shadow);
		if (enable_shadow) {
			shadows_used++;
		}
		if (it.halo) {
			it.halo->set_visible(it.dist > shadow_distance * 0.8f);
		}
	}

	last_shadow_count = shadows_used;
	last_active_count = active_used;
	last_halo_only_count = halo_only;
}

Dictionary HybridLightLODManager::get_stats() const {
	Dictionary d;
	d["total_lights"] = lights.size();
	d["active_lights"] = last_active_count;
	d["shadow_lights"] = last_shadow_count;
	d["halo_only_lights"] = last_halo_only_count;
	return d;
}

void HybridLightLODManager::set_enabled(bool p_enabled) { enabled = p_enabled; }
void HybridLightLODManager::set_max_shadow_lights(int p_max) { max_shadow_lights = CLAMP(p_max, 0, 32); }
void HybridLightLODManager::set_max_active_lights(int p_max) { max_active_lights = CLAMP(p_max, 1, 256); }
void HybridLightLODManager::set_shadow_distance(float p_dist) { shadow_distance = MAX(4.0f, p_dist); }
void HybridLightLODManager::set_fade_start_distance(float p_dist) { fade_start_distance = MAX(shadow_distance, p_dist); }
void HybridLightLODManager::set_cull_distance(float p_dist) { cull_distance = MAX(fade_start_distance + 4.0f, p_dist); }
void HybridLightLODManager::set_auto_collect_children(bool p_auto) { auto_collect_children = p_auto; }

void HybridLightLODManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridLightLODManager::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridLightLODManager::is_enabled);
	ClassDB::bind_method(D_METHOD("set_max_shadow_lights", "max_shadows"), &HybridLightLODManager::set_max_shadow_lights);
	ClassDB::bind_method(D_METHOD("get_max_shadow_lights"), &HybridLightLODManager::get_max_shadow_lights);
	ClassDB::bind_method(D_METHOD("set_max_active_lights", "max_active"), &HybridLightLODManager::set_max_active_lights);
	ClassDB::bind_method(D_METHOD("get_max_active_lights"), &HybridLightLODManager::get_max_active_lights);
	ClassDB::bind_method(D_METHOD("set_shadow_distance", "distance"), &HybridLightLODManager::set_shadow_distance);
	ClassDB::bind_method(D_METHOD("get_shadow_distance"), &HybridLightLODManager::get_shadow_distance);
	ClassDB::bind_method(D_METHOD("set_fade_start_distance", "distance"), &HybridLightLODManager::set_fade_start_distance);
	ClassDB::bind_method(D_METHOD("get_fade_start_distance"), &HybridLightLODManager::get_fade_start_distance);
	ClassDB::bind_method(D_METHOD("set_cull_distance", "distance"), &HybridLightLODManager::set_cull_distance);
	ClassDB::bind_method(D_METHOD("get_cull_distance"), &HybridLightLODManager::get_cull_distance);
	ClassDB::bind_method(D_METHOD("set_auto_collect_children", "auto_collect"), &HybridLightLODManager::set_auto_collect_children);
	ClassDB::bind_method(D_METHOD("is_auto_collecting_children"), &HybridLightLODManager::is_auto_collecting_children);

	ClassDB::bind_method(D_METHOD("register_light", "light", "optional_halo", "priority"), &HybridLightLODManager::register_light, DEFVAL(Variant()), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("unregister_light", "light"), &HybridLightLODManager::unregister_light);
	ClassDB::bind_method(D_METHOD("collect_lights_from", "root"), &HybridLightLODManager::collect_lights_from);
	ClassDB::bind_method(D_METHOD("clear_lights"), &HybridLightLODManager::clear_lights);
	ClassDB::bind_method(D_METHOD("update_lights", "camera_pos"), &HybridLightLODManager::update_lights);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridLightLODManager::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_shadow_lights", PROPERTY_HINT_RANGE, "0,32,1"), "set_max_shadow_lights", "get_max_shadow_lights");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_active_lights", PROPERTY_HINT_RANGE, "1,256,1"), "set_max_active_lights", "get_max_active_lights");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shadow_distance", PROPERTY_HINT_RANGE, "4.0,300.0,1.0,suffix:m"), "set_shadow_distance", "get_shadow_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fade_start_distance", PROPERTY_HINT_RANGE, "8.0,500.0,1.0,suffix:m"), "set_fade_start_distance", "get_fade_start_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cull_distance", PROPERTY_HINT_RANGE, "12.0,1000.0,1.0,suffix:m"), "set_cull_distance", "get_cull_distance");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_collect_children"), "set_auto_collect_children", "is_auto_collecting_children");
}

#endif // _3D_DISABLED
