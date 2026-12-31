/**************************************************************************/
/*  hybrid_combat_kit.h                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/hash_set.h"
#include "core/variant/dictionary.h"
#include "scene/3d/physics/area_3d.h"

class HybridHurtbox3D;

class HybridHitbox3D : public Area3D {
	GDCLASS(HybridHitbox3D, Area3D);

private:
	bool active = false;
	float damage = 25.0f;
	float knockback_force = 6.5f;
	float hitstop_seconds = 0.06f;
	float camera_shake_intensity = 0.45f;
	StringName element_tag = SNAME("Physical");
	int combo_index = 0;
	ObjectID owner_id;
	HashSet<ObjectID> hit_targets_this_swing;

	// T038: Continuous swept capsule / convex cast state to eliminate tunneling on fast swings.
	bool swept_detection_enabled = true;
	float sweep_radius = 0.08f;
	Vector3 sweep_tip_offset = Vector3(0.0f, 0.0f, -1.0f);
	Vector3 prev_base_pos;
	Vector3 prev_tip_pos;
	bool has_prev_sweep_pos = false;
	int swept_hits_this_swing = 0;

	void _on_area_entered(Area3D *p_area);
	static bool _segment_intersects_aabb(const Vector3 &p_from, const Vector3 &p_to, const AABB &p_aabb);
	static AABB _get_hurtbox_world_aabb(HybridHurtbox3D *p_hurtbox);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void begin_swing(int p_combo_index = 0, float p_damage = -1.0f);
	void end_swing();
	bool is_swing_active() const { return active; }

	void set_damage(float p_dmg) { damage = MAX(0.0f, p_dmg); }
	float get_damage() const { return damage; }

	void set_knockback_force(float p_kb) { knockback_force = MAX(0.0f, p_kb); }
	float get_knockback_force() const { return knockback_force; }

	void set_hitstop_seconds(float p_sec) { hitstop_seconds = CLAMP(p_sec, 0.0f, 0.5f); }
	float get_hitstop_seconds() const { return hitstop_seconds; }

	void set_camera_shake_intensity(float p_val) { camera_shake_intensity = CLAMP(p_val, 0.0f, 4.0f); }
	float get_camera_shake_intensity() const { return camera_shake_intensity; }

	void set_element_tag(const StringName &p_tag) { element_tag = p_tag; }
	StringName get_element_tag() const { return element_tag; }

	void set_combat_owner(Node *p_owner);
	bool try_hit_hurtbox(HybridHurtbox3D *p_hurtbox);
	int get_swing_hit_count() const { return hit_targets_this_swing.size(); }

	// T038: Continuous Swept Capsule / Convex Cast API.
	void set_swept_detection_enabled(bool p_enabled) { swept_detection_enabled = p_enabled; }
	bool is_swept_detection_enabled() const { return swept_detection_enabled; }
	void set_sweep_radius(float p_radius) { sweep_radius = CLAMP(p_radius, 0.005f, 4.0f); }
	float get_sweep_radius() const { return sweep_radius; }
	void set_sweep_tip_offset(const Vector3 &p_offset) { sweep_tip_offset = p_offset; }
	Vector3 get_sweep_tip_offset() const { return sweep_tip_offset; }
	int perform_swept_check(const Vector3 &p_from_pos, const Vector3 &p_to_pos, float p_radius = -1.0f, const Array &p_hurtboxes = Array());
	int get_swept_hit_count() const { return swept_hits_this_swing; }

	HybridHitbox3D() = default;
};

class HybridHurtbox3D : public Area3D {
	GDCLASS(HybridHurtbox3D, Area3D);

private:
	float invulnerable_timer = 0.0f;
	float damage_multiplier = 1.0f;
	ObjectID owner_id;
	float last_damage_taken = 0.0f;
	int total_hits_received = 0;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_invulnerable_for(float p_seconds);
	bool is_invulnerable() const { return invulnerable_timer > 0.0f; }

	void set_damage_multiplier(float p_mult) { damage_multiplier = MAX(0.0f, p_mult); }
	float get_damage_multiplier() const { return damage_multiplier; }

	void set_combat_owner(Node *p_owner);
	ObjectID get_combat_owner_id() const { return owner_id; }

	bool receive_hit(const Dictionary &p_hit_info);
	float get_last_damage_taken() const { return last_damage_taken; }
	int get_total_hits_received() const { return total_hits_received; }

	HybridHurtbox3D() = default;
};

class HybridCombatKit : public Node {
	GDCLASS(HybridCombatKit, Node);

private:
	float hitstop_remaining = 0.0f;
	float hitstop_time_scale = 0.04f;
	double saved_time_scale = 1.0;
	bool hitstop_active = false;
	int combo_step = 0;
	float combo_window_remaining = 0.0f;
	bool cancel_window_open = false;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void trigger_hitstop(float p_duration_sec = 0.06f, float p_time_scale = 0.04f);
	bool is_in_hitstop() const { return hitstop_active; }
	void step_combat(float p_delta);

	void open_combo_window(int p_step, float p_duration_sec = 0.55f, bool p_allow_cancel = true);
	bool can_chain_combo() const { return combo_window_remaining > 0.0f; }
	bool is_cancel_window_open() const { return cancel_window_open && combo_window_remaining > 0.0f; }
	int get_combo_step() const { return combo_step; }
	static int swept_capsule_hit_check(HybridHitbox3D *p_hitbox, const Vector3 &p_from_pos, const Vector3 &p_to_pos, float p_radius = 0.08f, const Array &p_hurtboxes = Array());

	HybridCombatKit() = default;
};

#endif // _3D_DISABLED
