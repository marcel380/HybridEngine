/**************************************************************************/
/*  hybrid_spring_bone_3d.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/local_vector.h"
#include "scene/3d/node_3d.h"

class Skeleton3D;

class HybridSpringBone3D : public Node3D {
	GDCLASS(HybridSpringBone3D, Node3D);

private:
	struct ChainJoint {
		int bone_idx = -1;
		String bone_name;
		Vector3 current_tip;
		Vector3 prev_tip;
		real_t bone_length = 0.2;
		Vector3 local_axis = Vector3(0, -1, 0);
		bool initialized = false;
	};

	struct SphereCollider {
		NodePath bone_or_node;
		Vector3 offset;
		float radius = 0.12f;
	};

	struct CapsuleCollider {
		NodePath bone_or_node;
		Vector3 start_offset;
		Vector3 end_offset;
		float radius = 0.10f;
	};

	bool enabled = true;
	NodePath skeleton_path;
	PackedStringArray bone_names;
	float stiffness = 1.4f;
	float drag = 0.35f;
	float gravity_power = 0.6f;
	Vector3 gravity_direction = Vector3(0.0f, -1.0f, 0.0f);
	float hit_radius = 0.04f;
	float wind_influence = 1.0f;
	Vector3 wind_velocity;
	int substeps = 2;
	float max_displacement = 2.0f;

	LocalVector<ChainJoint> joints;
	LocalVector<SphereCollider> sphere_colliders;
	LocalVector<CapsuleCollider> capsule_colliders;
	double wind_time = 0.0;

	Skeleton3D *_resolve_skeleton() const;
	void _rebuild_chain(Skeleton3D *p_skel);
	Vector3 _resolve_collider_world(const NodePath &p_path, const Vector3 &p_offset) const;
	Vector3 _apply_colliders(const Vector3 &p_tip) const;
	Vector3 _sample_wind() const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_en) { enabled = p_en; }
	bool is_enabled() const { return enabled; }

	void set_skeleton_path(const NodePath &p_path);
	NodePath get_skeleton_path() const { return skeleton_path; }

	void set_bone_names(const PackedStringArray &p_names);
	PackedStringArray get_bone_names() const { return bone_names; }

	void set_stiffness(float p_val) { stiffness = CLAMP(p_val, 0.01f, 20.0f); }
	float get_stiffness() const { return stiffness; }

	void set_drag(float p_val) { drag = CLAMP(p_val, 0.01f, 0.99f); }
	float get_drag() const { return drag; }

	void set_gravity_power(float p_val) { gravity_power = CLAMP(p_val, 0.0f, 20.0f); }
	float get_gravity_power() const { return gravity_power; }

	void set_gravity_direction(const Vector3 &p_dir) { gravity_direction = p_dir.length_squared() > real_t(1e-6) ? p_dir.normalized() : Vector3(0, -1, 0); }
	Vector3 get_gravity_direction() const { return gravity_direction; }

	void set_hit_radius(float p_r) { hit_radius = CLAMP(p_r, 0.005f, 1.0f); }
	float get_hit_radius() const { return hit_radius; }

	void set_wind_influence(float p_val) { wind_influence = CLAMP(p_val, 0.0f, 5.0f); }
	float get_wind_influence() const { return wind_influence; }

	void set_wind_velocity(const Vector3 &p_vel) { wind_velocity = p_vel; }
	Vector3 get_wind_velocity() const { return wind_velocity; }

	void set_substeps(int p_steps) { substeps = CLAMP(p_steps, 1, 8); }
	int get_substeps() const { return substeps; }

	void add_sphere_collider(const NodePath &p_target, const Vector3 &p_offset, float p_radius);
	void add_capsule_collider(const NodePath &p_target, const Vector3 &p_start, const Vector3 &p_end, float p_radius);
	void clear_colliders();

	void reset_simulation();
	void step_simulation(float p_delta);
	int get_joint_count() const { return int(joints.size()); }
	Vector3 get_joint_tip_position(int p_index) const;
	bool has_finite_state() const;

	HybridSpringBone3D() = default;
};

#endif // _3D_DISABLED
