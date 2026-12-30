/**************************************************************************/
/*  hybrid_tick_scheduler.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_tick_scheduler.h"

#include "core/config/project_settings.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/main/window.h"

#ifndef _3D_DISABLED
#include "scene/3d/camera_3d.h"
#include "scene/3d/node_3d.h"
#endif

HybridTickScheduler::HybridTickScheduler() {
	singleton = this;
}

HybridTickScheduler::~HybridTickScheduler() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void HybridTickScheduler::_on_deferred_init() {
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting("hybrid_engine/world/tick_scheduler_enabled")) {
		enabled = bool(ProjectSettings::get_singleton()->get_setting("hybrid_engine/world/tick_scheduler_enabled", true));
	}
	_ensure_connected();
}

void HybridTickScheduler::_ensure_connected() {
	if (tree_connected || !SceneTree::get_singleton()) {
		return;
	}
	SceneTree::get_singleton()->connect(SNAME("process_frame"), callable_mp(this, &HybridTickScheduler::_on_process_frame));
	last_frame_us = OS::get_singleton()->get_ticks_usec();
	tree_connected = true;
}

void HybridTickScheduler::_disconnect_signals() {
	if (tree_connected && SceneTree::get_singleton()) {
		Callable cb = callable_mp(this, &HybridTickScheduler::_on_process_frame);
		if (SceneTree::get_singleton()->is_connected(SNAME("process_frame"), cb)) {
			SceneTree::get_singleton()->disconnect(SNAME("process_frame"), cb);
		}
		tree_connected = false;
	}
}

void HybridTickScheduler::_on_process_frame() {
	uint64_t now = OS::get_singleton()->get_ticks_usec();
	double dt = (last_frame_us > 0) ? CLAMP(double(now - last_frame_us) / 1000000.0, 0.001, 0.1) : (1.0 / 60.0);
	last_frame_us = now;

	if (enabled && !entities.is_empty()) {
		step(dt);
	}
}

Vector3 HybridTickScheduler::_get_reference_position() const {
	if (use_manual_reference_pos) {
		return manual_reference_pos;
	}
#ifndef _3D_DISABLED
	if (SceneTree *tree = SceneTree::get_singleton()) {
		if (Viewport *vp = tree->get_root()) {
			if (Camera3D *cam = vp->get_camera_3d()) {
				return cam->get_global_position();
			}
		}
	}
#endif
	return Vector3();
}

HybridTickScheduler::TickTier HybridTickScheduler::_compute_tier(float p_distance, float p_priority) const {
	float eff = p_distance / MAX(0.1f, p_priority);
	if (eff <= near_distance) {
		return TIER_FULL_60HZ;
	}
	if (eff <= mid_distance) {
		return TIER_MEDIUM_20HZ;
	}
	if (eff <= far_distance) {
		return TIER_LOW_5HZ;
	}
	return TIER_SLEEPING;
}

double HybridTickScheduler::_tier_interval(TickTier p_tier) {
	switch (p_tier) {
		case TIER_FULL_60HZ:
			return 0.0;
		case TIER_MEDIUM_20HZ:
			return 1.0 / 20.0;
		case TIER_LOW_5HZ:
			return 1.0 / 5.0;
		case TIER_SLEEPING:
		default:
			return 1e9;
	}
}

float HybridTickScheduler::_tier_hz(TickTier p_tier) {
	switch (p_tier) {
		case TIER_FULL_60HZ:
			return 60.0f;
		case TIER_MEDIUM_20HZ:
			return 20.0f;
		case TIER_LOW_5HZ:
			return 5.0f;
		case TIER_SLEEPING:
		default:
			return 0.0f;
	}
}

void HybridTickScheduler::set_enabled(bool p_enabled) {
	enabled = p_enabled;
}

void HybridTickScheduler::set_tier_distances(float p_near, float p_mid, float p_far) {
	near_distance = MAX(4.0f, p_near);
	mid_distance = MAX(near_distance + 4.0f, p_mid);
	far_distance = MAX(mid_distance + 4.0f, p_far);
}

void HybridTickScheduler::set_reference_position(const Vector3 &p_pos) {
	manual_reference_pos = p_pos;
	use_manual_reference_pos = true;
}

void HybridTickScheduler::clear_manual_reference_position() {
	use_manual_reference_pos = false;
}

void HybridTickScheduler::register_entity(Node3D *p_node, const Callable &p_callback, float p_priority) {
#ifndef _3D_DISABLED
	ERR_FAIL_NULL(p_node);
	ERR_FAIL_COND(!p_callback.is_valid());
	_ensure_connected();
	ScheduledEntity e;
	e.node_id = p_node->get_instance_id();
	e.callback = p_callback;
	e.priority = CLAMP(p_priority, 0.1f, 10.0f);
	float dist = float(p_node->is_inside_tree() ? p_node->get_global_position().distance_to(_get_reference_position()) : p_node->get_position().distance_to(_get_reference_position()));
	e.tier = _compute_tier(dist, e.priority);
	entities[e.node_id] = e;
#endif
}

void HybridTickScheduler::unregister_entity(Node3D *p_node) {
#ifndef _3D_DISABLED
	if (!p_node) {
		return;
	}
	entities.erase(p_node->get_instance_id());
#endif
}

void HybridTickScheduler::clear_entities() {
	entities.clear();
}

int HybridTickScheduler::get_entity_tier(Node3D *p_node) const {
#ifndef _3D_DISABLED
	if (!p_node || !entities.has(p_node->get_instance_id())) {
		return int(TIER_SLEEPING);
	}
	return int(entities[p_node->get_instance_id()].tier);
#else
	return int(TIER_SLEEPING);
#endif
}

float HybridTickScheduler::get_entity_hz(Node3D *p_node) const {
	return _tier_hz(TickTier(get_entity_tier(p_node)));
}

int64_t HybridTickScheduler::get_entity_tick_count(Node3D *p_node) const {
#ifndef _3D_DISABLED
	if (!p_node || !entities.has(p_node->get_instance_id())) {
		return 0;
	}
	return entities[p_node->get_instance_id()].tick_count;
#else
	return 0;
#endif
}

int HybridTickScheduler::step(double p_delta) {
	if (!enabled || entities.is_empty()) {
		last_dispatched_count = 0;
		return 0;
	}
	Vector3 ref_pos = _get_reference_position();
	int dispatched = 0;
	Vector<ObjectID> dead_ids;

#ifndef _3D_DISABLED
	for (KeyValue<ObjectID, ScheduledEntity> &E : entities) {
		Node3D *n = Object::cast_to<Node3D>(ObjectDB::get_instance(E.key));
		if (!n) {
			dead_ids.push_back(E.key);
			continue;
		}
		ScheduledEntity &ent = E.value;
		Vector3 pos = n->is_inside_tree() ? n->get_global_position() : n->get_position();
		float dist = float(pos.distance_to(ref_pos));
		ent.tier = _compute_tier(dist, ent.priority);
		if (ent.tier == TIER_SLEEPING) {
			continue;
		}

		ent.accum_delta += p_delta;
		double interval = _tier_interval(ent.tier);
		if (interval <= 0.0 || ent.accum_delta >= interval - 1e-6) {
			double dt_pass = ent.accum_delta;
			ent.accum_delta = 0.0;
			ent.tick_count++;
			if (ent.callback.is_valid()) {
				ent.callback.call(dt_pass);
			}
			dispatched++;
		}
	}
#endif

	for (int i = 0; i < dead_ids.size(); i++) {
		entities.erase(dead_ids[i]);
	}
	last_dispatched_count = dispatched;
	return dispatched;
}

Dictionary HybridTickScheduler::get_stats() const {
	int t0 = 0, t1 = 0, t2 = 0, t3 = 0;
	for (const KeyValue<ObjectID, ScheduledEntity> &E : entities) {
		switch (E.value.tier) {
			case TIER_FULL_60HZ: t0++; break;
			case TIER_MEDIUM_20HZ: t1++; break;
			case TIER_LOW_5HZ: t2++; break;
			case TIER_SLEEPING: t3++; break;
		}
	}
	Dictionary d;
	d["total_entities"] = entities.size();
	d["tier_60hz"] = t0;
	d["tier_20hz"] = t1;
	d["tier_5hz"] = t2;
	d["tier_sleeping"] = t3;
	d["last_dispatched"] = last_dispatched_count;
	return d;
}

void HybridTickScheduler::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridTickScheduler::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridTickScheduler::is_enabled);
	ClassDB::bind_method(D_METHOD("set_tier_distances", "near", "mid", "far"), &HybridTickScheduler::set_tier_distances);
	ClassDB::bind_method(D_METHOD("get_near_distance"), &HybridTickScheduler::get_near_distance);
	ClassDB::bind_method(D_METHOD("get_mid_distance"), &HybridTickScheduler::get_mid_distance);
	ClassDB::bind_method(D_METHOD("get_far_distance"), &HybridTickScheduler::get_far_distance);
	ClassDB::bind_method(D_METHOD("set_reference_position", "pos"), &HybridTickScheduler::set_reference_position);
	ClassDB::bind_method(D_METHOD("clear_manual_reference_position"), &HybridTickScheduler::clear_manual_reference_position);

	ClassDB::bind_method(D_METHOD("register_entity", "node", "callback", "priority"), &HybridTickScheduler::register_entity, DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("unregister_entity", "node"), &HybridTickScheduler::unregister_entity);
	ClassDB::bind_method(D_METHOD("clear_entities"), &HybridTickScheduler::clear_entities);
	ClassDB::bind_method(D_METHOD("get_entity_tier", "node"), &HybridTickScheduler::get_entity_tier);
	ClassDB::bind_method(D_METHOD("get_entity_hz", "node"), &HybridTickScheduler::get_entity_hz);
	ClassDB::bind_method(D_METHOD("get_entity_tick_count", "node"), &HybridTickScheduler::get_entity_tick_count);
	ClassDB::bind_method(D_METHOD("get_registered_count"), &HybridTickScheduler::get_registered_count);
	ClassDB::bind_method(D_METHOD("step", "delta"), &HybridTickScheduler::step);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridTickScheduler::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");

	BIND_ENUM_CONSTANT(TIER_FULL_60HZ);
	BIND_ENUM_CONSTANT(TIER_MEDIUM_20HZ);
	BIND_ENUM_CONSTANT(TIER_LOW_5HZ);
	BIND_ENUM_CONSTANT(TIER_SLEEPING);
}
