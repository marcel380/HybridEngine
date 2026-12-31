/**************************************************************************/
/*  hybrid_spring_bone_3d.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/object/worker_thread_pool.h"
#include "core/templates/local_vector.h"
#include "core/templates/vector.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"

class Skeleton3D;
class HybridSpringBoneManager;

class HybridSpringBone3D : public Node3D {
	GDCLASS(HybridSpringBone3D, Node3D);
	friend class HybridSpringBoneManager;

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
	bool managed_by_batch = false;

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

	void set_managed_by_batch(bool p_managed) { managed_by_batch = p_managed; }
	bool is_managed_by_batch() const { return managed_by_batch; }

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

// T034: Contiguous SoA SIMD-friendly multithreaded batch simulator for dozens of HybridSpringBone3D chains.
class HybridSpringBoneManager : public Node3D {
	GDCLASS(HybridSpringBoneManager, Node3D);

private:
	struct ChainSpan {
		ObjectID node_id;
		int offset = 0;
		int count = 0;
		float stiffness = 1.4f;
		float drag = 0.35f;
		Vector3 gravity_f = Vector3(0.0f, -5.886f, 0.0f);
		Vector3 wind_f;
		int substeps = 2;
	};

	struct SoABuffers {
		Vector<float> cur_x, cur_y, cur_z;
		Vector<float> prev_x, prev_y, prev_z;
		Vector<float> head_x, head_y, head_z;
		Vector<float> rest_x, rest_y, rest_z;
		Vector<float> bone_len;
	};

	struct ParallelJobCtx {
		SoABuffers *soa = nullptr;
		const Vector<ChainSpan> *spans = nullptr;
		float dt = 0.016f;
	};

	bool enabled = true;
	bool multithreaded = true;
	Vector<ObjectID> registered_nodes;
	Vector<ChainSpan> spans;
	SoABuffers soa;
	double last_step_ms = 0.0;
	int synthetic_chain_count = 0;

	static void _step_chain_task(void *p_userdata, uint32_t p_chain_index);
	void _sync_registered_nodes_in();
	void _sync_registered_nodes_out();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled) { enabled = p_enabled; }
	bool is_enabled() const { return enabled; }

	void set_multithreaded(bool p_mt) { multithreaded = p_mt; }
	bool is_multithreaded() const { return multithreaded; }

	void register_spring_bone(HybridSpringBone3D *p_bone);
	void unregister_spring_bone(HybridSpringBone3D *p_bone);
	int collect_from_tree(Node *p_root);
	int add_synthetic_chain(int p_joint_count = 8, const Vector3 &p_root_pos = Vector3(), float p_bone_len = 0.18f, const Vector3 &p_wind = Vector3(3.0f, 0.0f, 1.0f));
	void clear_chains();

	void step_all_chains(float p_delta);
	bool has_all_finite_states() const;
	Dictionary get_stats() const;

	HybridSpringBoneManager() = default;
};

#endif // _3D_DISABLED
