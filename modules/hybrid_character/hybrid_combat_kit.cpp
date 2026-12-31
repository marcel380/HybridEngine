/**************************************************************************/
/*  hybrid_combat_kit.cpp                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_combat_kit.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h"
#include "scene/resources/3d/box_shape_3d.h"
#include "scene/resources/3d/capsule_shape_3d.h"
#include "scene/resources/3d/sphere_shape_3d.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

// ======================== HybridHitbox3D ========================

void HybridHitbox3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			Callable cb = callable_mp(this, &HybridHitbox3D::_on_area_entered);
			if (!is_connected(SNAME("area_entered"), cb)) {
				connect(SNAME("area_entered"), cb);
			}
			set_monitoring(active);
			set_physics_process(true);
		} break;
		case NOTIFICATION_PHYSICS_PROCESS: {
			if (active && swept_detection_enabled && is_inside_tree()) {
				Transform3D xf = get_global_transform();
				Vector3 cur_base = xf.origin;
				Vector3 cur_tip = xf.xform(sweep_tip_offset);
				if (has_prev_sweep_pos) {
					perform_swept_check(prev_base_pos, cur_base, sweep_radius);
					if (!sweep_tip_offset.is_zero_approx()) {
						perform_swept_check(prev_tip_pos, cur_tip, sweep_radius);
					}
				}
				prev_base_pos = cur_base;
				prev_tip_pos = cur_tip;
				has_prev_sweep_pos = true;
			}
		} break;
	}
}

void HybridHitbox3D::_on_area_entered(Area3D *p_area) {
	if (!active || !p_area) {
		return;
	}
	if (HybridHurtbox3D *hb = Object::cast_to<HybridHurtbox3D>(p_area)) {
		try_hit_hurtbox(hb);
	}
}

void HybridHitbox3D::begin_swing(int p_combo_index, float p_damage) {
	combo_index = p_combo_index;
	if (p_damage >= 0.0f) {
		damage = p_damage;
	}
	hit_targets_this_swing.clear();
	swept_hits_this_swing = 0;
	active = true;
	set_monitoring(true);
	if (is_inside_tree()) {
		Transform3D xf = get_global_transform();
		prev_base_pos = xf.origin;
		prev_tip_pos = xf.xform(sweep_tip_offset);
		has_prev_sweep_pos = true;
	} else {
		has_prev_sweep_pos = false;
	}
}

void HybridHitbox3D::end_swing() {
	active = false;
	has_prev_sweep_pos = false;
	set_monitoring(false);
	hit_targets_this_swing.clear();
}

bool HybridHitbox3D::_segment_intersects_aabb(const Vector3 &p_from, const Vector3 &p_to, const AABB &p_aabb) {
	if (p_aabb.has_point(p_from) || p_aabb.has_point(p_to)) {
		return true;
	}
	Vector3 d = p_to - p_from;
	real_t tmin = real_t(0.0);
	real_t tmax = real_t(1.0);
	for (int axis = 0; axis < 3; axis++) {
		real_t bmin = p_aabb.position[axis];
		real_t bmax = p_aabb.position[axis] + p_aabb.size[axis];
		if (Math::abs(d[axis]) < real_t(1e-8)) {
			if (p_from[axis] < bmin || p_from[axis] > bmax) {
				return false;
			}
		} else {
			real_t inv_d = real_t(1.0) / d[axis];
			real_t t1 = (bmin - p_from[axis]) * inv_d;
			real_t t2 = (bmax - p_from[axis]) * inv_d;
			if (t1 > t2) {
				SWAP(t1, t2);
			}
			tmin = MAX(tmin, t1);
			tmax = MIN(tmax, t2);
			if (tmin > tmax) {
				return false;
			}
		}
	}
	return tmin <= tmax && tmax >= real_t(0.0) && tmin <= real_t(1.0);
}

AABB HybridHitbox3D::_get_hurtbox_world_aabb(HybridHurtbox3D *p_hurtbox) {
	Vector3 pos = p_hurtbox->is_inside_tree() ? p_hurtbox->get_global_position() : p_hurtbox->get_position();
	bool found = false;
	AABB world_box;
	for (int i = 0; i < p_hurtbox->get_child_count(); i++) {
		CollisionShape3D *cs = Object::cast_to<CollisionShape3D>(p_hurtbox->get_child(i));
		if (!cs || cs->is_disabled() || cs->get_shape().is_null()) {
			continue;
		}
		Vector3 ext(0.25f, 0.25f, 0.25f);
		if (Ref<BoxShape3D> bs = cs->get_shape(); bs.is_valid()) {
			ext = bs->get_size();
		} else if (Ref<SphereShape3D> ss = cs->get_shape(); ss.is_valid()) {
			float r = ss->get_radius() * 2.0f;
			ext = Vector3(r, r, r);
		} else if (Ref<CapsuleShape3D> cap = cs->get_shape(); cap.is_valid()) {
			float r = cap->get_radius() * 2.0f;
			ext = Vector3(r, cap->get_height(), r);
		}
		AABB local_bb(-ext * real_t(0.5), ext);
		Transform3D xf = cs->is_inside_tree() ? cs->get_global_transform() : Transform3D(Basis(), pos + cs->get_position());
		AABB wb = xf.xform(local_bb);
		if (!found) {
			world_box = wb;
			found = true;
		} else {
			world_box = world_box.merge(wb);
		}
	}
	if (!found) {
		world_box = AABB(pos - Vector3(0.15f, 0.15f, 0.15f), Vector3(0.3f, 0.3f, 0.3f));
	}
	return world_box;
}

int HybridHitbox3D::perform_swept_check(const Vector3 &p_from_pos, const Vector3 &p_to_pos, float p_radius, const Array &p_hurtboxes) {
	if (!active) {
		return 0;
	}
	const float rad = (p_radius > 0.0f) ? p_radius : sweep_radius;
	int hits_now = 0;

	// 1. Physics space swept ray/area query if inside World3D.
	if (is_inside_tree() && get_world_3d().is_valid()) {
		if (PhysicsDirectSpaceState3D *space = get_world_3d()->get_direct_space_state()) {
			PS3DT::RayParameters rp;
			rp.from = p_from_pos;
			rp.to = p_to_pos;
			rp.collide_with_areas = true;
			rp.collide_with_bodies = false;
			rp.hit_from_inside = true;
			rp.exclude.insert(get_rid());
			PS3DT::RayResult rr;
			if (space->intersect_ray(rp, rr)) {
				if (HybridHurtbox3D *hb = Object::cast_to<HybridHurtbox3D>(ObjectDB::get_instance(rr.collider_id))) {
					if (try_hit_hurtbox(hb)) {
						swept_hits_this_swing++;
						hits_now++;
					}
				}
			}
		}
	}

	// 2. Continuous analytical swept-capsule vs hurtbox AABB test (guarantees 0% tunneling on ultra-thin 0.05m hurtboxes!).
	Vector<HybridHurtbox3D *> candidates;
	if (!p_hurtboxes.is_empty()) {
		for (int i = 0; i < p_hurtboxes.size(); i++) {
			if (HybridHurtbox3D *hb = Object::cast_to<HybridHurtbox3D>(p_hurtboxes[i])) {
				candidates.push_back(hb);
			}
		}
	} else if (is_inside_tree() && get_tree()) {
		Node *scan_root = get_tree()->get_current_scene();
		if (!scan_root) {
			scan_root = get_tree()->get_root();
		}
		Vector<Node *> stack;
		if (scan_root) {
			stack.push_back(scan_root);
		}
		while (!stack.is_empty()) {
			Node *n = stack[stack.size() - 1];
			stack.resize(stack.size() - 1);
			if (HybridHurtbox3D *hb = Object::cast_to<HybridHurtbox3D>(n)) {
				candidates.push_back(hb);
			}
			for (int i = 0; i < n->get_child_count(); i++) {
				stack.push_back(n->get_child(i));
			}
		}
	}

	for (int i = 0; i < candidates.size(); i++) {
		HybridHurtbox3D *hb = candidates[i];
		AABB expanded = _get_hurtbox_world_aabb(hb).grow(real_t(rad));
		if (_segment_intersects_aabb(p_from_pos, p_to_pos, expanded)) {
			if (try_hit_hurtbox(hb)) {
				swept_hits_this_swing++;
				hits_now++;
			}
		}
	}
	return hits_now;
}

void HybridHitbox3D::set_combat_owner(Node *p_owner) {
	owner_id = p_owner ? p_owner->get_instance_id() : ObjectID();
}

bool HybridHitbox3D::try_hit_hurtbox(HybridHurtbox3D *p_hurtbox) {
	if (!active || !p_hurtbox) {
		return false;
	}
	if (owner_id.is_valid() && owner_id == p_hurtbox->get_combat_owner_id()) {
		return false; // Prevent self-hit.
	}
	ObjectID hid = p_hurtbox->get_instance_id();
	if (hit_targets_this_swing.has(hid)) {
		return false; // Single hit per swing guarantee!
	}
	if (p_hurtbox->is_invulnerable()) {
		return false;
	}

	Vector3 hit_dir = (p_hurtbox->get_global_position() - get_global_position());
	if (hit_dir.length_squared() < real_t(1e-5)) {
		hit_dir = Vector3(0, 0, -1);
	} else {
		hit_dir.normalize();
	}

	Dictionary info;
	info["damage"] = damage;
	info["knockback"] = hit_dir * real_t(knockback_force);
	info["hitstop_seconds"] = hitstop_seconds;
	info["camera_shake"] = camera_shake_intensity;
	info["element"] = element_tag;
	info["combo_index"] = combo_index;
	info["hit_position"] = p_hurtbox->get_global_position();

	if (p_hurtbox->receive_hit(info)) {
		hit_targets_this_swing.insert(hid);
		emit_signal(SNAME("hit_landed"), p_hurtbox, info);
		return true;
	}
	return false;
}

void HybridHitbox3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("begin_swing", "combo_index", "damage"), &HybridHitbox3D::begin_swing, DEFVAL(0), DEFVAL(-1.0f));
	ClassDB::bind_method(D_METHOD("end_swing"), &HybridHitbox3D::end_swing);
	ClassDB::bind_method(D_METHOD("is_swing_active"), &HybridHitbox3D::is_swing_active);
	ClassDB::bind_method(D_METHOD("set_damage", "damage"), &HybridHitbox3D::set_damage);
	ClassDB::bind_method(D_METHOD("get_damage"), &HybridHitbox3D::get_damage);
	ClassDB::bind_method(D_METHOD("set_knockback_force", "force"), &HybridHitbox3D::set_knockback_force);
	ClassDB::bind_method(D_METHOD("get_knockback_force"), &HybridHitbox3D::get_knockback_force);
	ClassDB::bind_method(D_METHOD("set_hitstop_seconds", "seconds"), &HybridHitbox3D::set_hitstop_seconds);
	ClassDB::bind_method(D_METHOD("get_hitstop_seconds"), &HybridHitbox3D::get_hitstop_seconds);
	ClassDB::bind_method(D_METHOD("set_camera_shake_intensity", "intensity"), &HybridHitbox3D::set_camera_shake_intensity);
	ClassDB::bind_method(D_METHOD("get_camera_shake_intensity"), &HybridHitbox3D::get_camera_shake_intensity);
	ClassDB::bind_method(D_METHOD("set_element_tag", "tag"), &HybridHitbox3D::set_element_tag);
	ClassDB::bind_method(D_METHOD("get_element_tag"), &HybridHitbox3D::get_element_tag);
	ClassDB::bind_method(D_METHOD("set_combat_owner", "owner"), &HybridHitbox3D::set_combat_owner);
	ClassDB::bind_method(D_METHOD("try_hit_hurtbox", "hurtbox"), &HybridHitbox3D::try_hit_hurtbox);
	ClassDB::bind_method(D_METHOD("get_swing_hit_count"), &HybridHitbox3D::get_swing_hit_count);
	ClassDB::bind_method(D_METHOD("set_swept_detection_enabled", "enabled"), &HybridHitbox3D::set_swept_detection_enabled);
	ClassDB::bind_method(D_METHOD("is_swept_detection_enabled"), &HybridHitbox3D::is_swept_detection_enabled);
	ClassDB::bind_method(D_METHOD("set_sweep_radius", "radius"), &HybridHitbox3D::set_sweep_radius);
	ClassDB::bind_method(D_METHOD("get_sweep_radius"), &HybridHitbox3D::get_sweep_radius);
	ClassDB::bind_method(D_METHOD("set_sweep_tip_offset", "offset"), &HybridHitbox3D::set_sweep_tip_offset);
	ClassDB::bind_method(D_METHOD("get_sweep_tip_offset"), &HybridHitbox3D::get_sweep_tip_offset);
	ClassDB::bind_method(D_METHOD("perform_swept_check", "from_pos", "to_pos", "radius", "hurtboxes"), &HybridHitbox3D::perform_swept_check, DEFVAL(-1.0f), DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("get_swept_hit_count"), &HybridHitbox3D::get_swept_hit_count);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "damage", PROPERTY_HINT_RANGE, "0.0,10000.0,1.0"), "set_damage", "get_damage");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "knockback_force", PROPERTY_HINT_RANGE, "0.0,100.0,0.5"), "set_knockback_force", "get_knockback_force");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hitstop_seconds", PROPERTY_HINT_RANGE, "0.0,0.5,0.01,suffix:s"), "set_hitstop_seconds", "get_hitstop_seconds");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "camera_shake_intensity", PROPERTY_HINT_RANGE, "0.0,4.0,0.05"), "set_camera_shake_intensity", "get_camera_shake_intensity");
	ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "element_tag"), "set_element_tag", "get_element_tag");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "swept_detection_enabled"), "set_swept_detection_enabled", "is_swept_detection_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sweep_radius", PROPERTY_HINT_RANGE, "0.005,4.0,0.005,suffix:m"), "set_sweep_radius", "get_sweep_radius");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "sweep_tip_offset"), "set_sweep_tip_offset", "get_sweep_tip_offset");

	ADD_SIGNAL(MethodInfo("hit_landed", PropertyInfo(Variant::OBJECT, "hurtbox", PROPERTY_HINT_NODE_TYPE, "HybridHurtbox3D"), PropertyInfo(Variant::DICTIONARY, "hit_info")));
}

// ======================== HybridHurtbox3D ========================

void HybridHurtbox3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (invulnerable_timer > 0.0f) {
				invulnerable_timer = MAX(0.0f, invulnerable_timer - float(get_process_delta_time()));
			}
		} break;
	}
}

void HybridHurtbox3D::set_invulnerable_for(float p_seconds) {
	invulnerable_timer = MAX(invulnerable_timer, MAX(0.0f, p_seconds));
}

void HybridHurtbox3D::set_combat_owner(Node *p_owner) {
	owner_id = p_owner ? p_owner->get_instance_id() : ObjectID();
}

bool HybridHurtbox3D::receive_hit(const Dictionary &p_hit_info) {
	if (is_invulnerable()) {
		return false;
	}
	float final_dmg = float(p_hit_info.get("damage", 0.0f)) * damage_multiplier;
	last_damage_taken = final_dmg;
	total_hits_received++;
	Dictionary out = p_hit_info.duplicate();
	out["final_damage"] = final_dmg;
	emit_signal(SNAME("damage_received"), final_dmg, out);
	return true;
}

void HybridHurtbox3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_invulnerable_for", "seconds"), &HybridHurtbox3D::set_invulnerable_for);
	ClassDB::bind_method(D_METHOD("is_invulnerable"), &HybridHurtbox3D::is_invulnerable);
	ClassDB::bind_method(D_METHOD("set_damage_multiplier", "multiplier"), &HybridHurtbox3D::set_damage_multiplier);
	ClassDB::bind_method(D_METHOD("get_damage_multiplier"), &HybridHurtbox3D::get_damage_multiplier);
	ClassDB::bind_method(D_METHOD("set_combat_owner", "owner"), &HybridHurtbox3D::set_combat_owner);
	ClassDB::bind_method(D_METHOD("receive_hit", "hit_info"), &HybridHurtbox3D::receive_hit);
	ClassDB::bind_method(D_METHOD("get_last_damage_taken"), &HybridHurtbox3D::get_last_damage_taken);
	ClassDB::bind_method(D_METHOD("get_total_hits_received"), &HybridHurtbox3D::get_total_hits_received);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "damage_multiplier", PROPERTY_HINT_RANGE, "0.0,10.0,0.05"), "set_damage_multiplier", "get_damage_multiplier");

	ADD_SIGNAL(MethodInfo("damage_received", PropertyInfo(Variant::FLOAT, "final_damage"), PropertyInfo(Variant::DICTIONARY, "hit_info")));
}

// ======================== HybridCombatKit ========================

void HybridCombatKit::trigger_hitstop(float p_duration_sec, float p_time_scale) {
	if (p_duration_sec <= 0.001f) {
		return;
	}
	if (!hitstop_active && Engine::get_singleton()) {
		saved_time_scale = Engine::get_singleton()->get_time_scale();
	}
	hitstop_remaining = MAX(hitstop_remaining, p_duration_sec);
	hitstop_time_scale = CLAMP(p_time_scale, 0.01f, 1.0f);
	hitstop_active = true;
	if (Engine::get_singleton()) {
		Engine::get_singleton()->set_time_scale(double(hitstop_time_scale));
	}
	emit_signal(SNAME("hitstop_started"), p_duration_sec);
}

void HybridCombatKit::open_combo_window(int p_step, float p_duration_sec, bool p_allow_cancel) {
	combo_step = p_step;
	combo_window_remaining = MAX(0.0f, p_duration_sec);
	cancel_window_open = p_allow_cancel;
}

void HybridCombatKit::step_combat(float p_delta) {
	if (hitstop_active) {
		// Use unscaled delta approximation so hitstop always finishes reliably!
		float unscaled_dt = (hitstop_time_scale > 0.001f) ? (p_delta / hitstop_time_scale) : p_delta;
		hitstop_remaining -= MIN(unscaled_dt, 0.05f);
		if (hitstop_remaining <= 0.0f) {
			hitstop_remaining = 0.0f;
			hitstop_active = false;
			if (Engine::get_singleton()) {
				Engine::get_singleton()->set_time_scale(saved_time_scale);
			}
			emit_signal(SNAME("hitstop_ended"));
		}
	}
	if (combo_window_remaining > 0.0f) {
		combo_window_remaining = MAX(0.0f, combo_window_remaining - p_delta);
		if (combo_window_remaining <= 0.0f) {
			cancel_window_open = false;
			combo_step = 0;
		}
	}
}

void HybridCombatKit::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			step_combat(float(get_process_delta_time()));
		} break;
		case NOTIFICATION_EXIT_TREE: {
			if (hitstop_active && Engine::get_singleton()) {
				Engine::get_singleton()->set_time_scale(saved_time_scale);
				hitstop_active = false;
			}
		} break;
	}
}

int HybridCombatKit::swept_capsule_hit_check(HybridHitbox3D *p_hitbox, const Vector3 &p_from_pos, const Vector3 &p_to_pos, float p_radius, const Array &p_hurtboxes) {
	ERR_FAIL_NULL_V(p_hitbox, 0);
	return p_hitbox->perform_swept_check(p_from_pos, p_to_pos, p_radius, p_hurtboxes);
}

void HybridCombatKit::_bind_methods() {
	ClassDB::bind_method(D_METHOD("trigger_hitstop", "duration_sec", "time_scale"), &HybridCombatKit::trigger_hitstop, DEFVAL(0.06f), DEFVAL(0.04f));
	ClassDB::bind_method(D_METHOD("is_in_hitstop"), &HybridCombatKit::is_in_hitstop);
	ClassDB::bind_method(D_METHOD("step_combat", "delta"), &HybridCombatKit::step_combat);
	ClassDB::bind_method(D_METHOD("open_combo_window", "step", "duration_sec", "allow_cancel"), &HybridCombatKit::open_combo_window, DEFVAL(0.55f), DEFVAL(true));
	ClassDB::bind_method(D_METHOD("can_chain_combo"), &HybridCombatKit::can_chain_combo);
	ClassDB::bind_method(D_METHOD("is_cancel_window_open"), &HybridCombatKit::is_cancel_window_open);
	ClassDB::bind_method(D_METHOD("get_combo_step"), &HybridCombatKit::get_combo_step);
	ClassDB::bind_static_method("HybridCombatKit", D_METHOD("swept_capsule_hit_check", "hitbox", "from_pos", "to_pos", "radius", "hurtboxes"), &HybridCombatKit::swept_capsule_hit_check, DEFVAL(0.08f), DEFVAL(Array()));

	ADD_SIGNAL(MethodInfo("hitstop_started", PropertyInfo(Variant::FLOAT, "duration")));
	ADD_SIGNAL(MethodInfo("hitstop_ended"));
}

#endif // _3D_DISABLED
