/**************************************************************************/
/*  hybrid_active_ragdoll_3d.h                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "scene/3d/node_3d.h"

class PhysicalBoneSimulator3D;
class Skeleton3D;

class HybridActiveRagdoll3D : public Node3D {
	GDCLASS(HybridActiveRagdoll3D, Node3D);

private:
	NodePath skeleton_path;
	NodePath simulator_path;
	float physics_weight = 0.0f; // 0 = pure animation, 1 = full ragdoll.
	float pd_stiffness = 140.0f;
	float pd_damping = 18.0f;
	bool recovering = false;
	float recover_duration = 0.8f;
	float recover_elapsed = 0.0f;
	float recover_start_weight = 1.0f;

	Skeleton3D *_resolve_skeleton() const;
	PhysicalBoneSimulator3D *_resolve_simulator() const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_skeleton_path(const NodePath &p_path) { skeleton_path = p_path; }
	NodePath get_skeleton_path() const { return skeleton_path; }

	void set_simulator_path(const NodePath &p_path) { simulator_path = p_path; }
	NodePath get_simulator_path() const { return simulator_path; }

	void set_physics_weight(float p_weight);
	float get_physics_weight() const { return physics_weight; }

	void set_pd_stiffness(float p_val) { pd_stiffness = CLAMP(p_val, 1.0f, 1000.0f); }
	float get_pd_stiffness() const { return pd_stiffness; }

	void set_pd_damping(float p_val) { pd_damping = CLAMP(p_val, 0.1f, 200.0f); }
	float get_pd_damping() const { return pd_damping; }

	void trigger_hit_ragdoll(float p_weight = 0.85f);
	void recover_to_animation(float p_duration = 0.8f);
	void step_ragdoll(float p_delta);

	HybridActiveRagdoll3D() = default;
};

#endif // _3D_DISABLED
