/**************************************************************************/
/*  hybrid_active_ragdoll_3d.cpp                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_active_ragdoll_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/physics/physical_bone_3d.h"
#include "scene/3d/physics/physical_bone_simulator_3d.h"
#include "scene/3d/skeleton_3d.h"

Skeleton3D *HybridActiveRagdoll3D::_resolve_skeleton() const {
	if (!is_inside_tree()) {
		return nullptr;
	}
	if (!skeleton_path.is_empty()) {
		return Object::cast_to<Skeleton3D>(get_node_or_null(skeleton_path));
	}
	return Object::cast_to<Skeleton3D>(get_parent());
}

PhysicalBoneSimulator3D *HybridActiveRagdoll3D::_resolve_simulator() const {
	if (!is_inside_tree()) {
		return nullptr;
	}
	if (!simulator_path.is_empty()) {
		return Object::cast_to<PhysicalBoneSimulator3D>(get_node_or_null(simulator_path));
	}
	if (Skeleton3D *s = _resolve_skeleton()) {
		for (int i = 0; i < s->get_child_count(); i++) {
			if (PhysicalBoneSimulator3D *sim = Object::cast_to<PhysicalBoneSimulator3D>(s->get_child(i))) {
				return sim;
			}
		}
	}
	return nullptr;
}

void HybridActiveRagdoll3D::set_physics_weight(float p_weight) {
	physics_weight = CLAMP(p_weight, 0.0f, 1.0f);
	if (PhysicalBoneSimulator3D *sim = _resolve_simulator()) {
		sim->set_influence(physics_weight);
		if (physics_weight > 0.01f && !sim->is_simulating_physics()) {
			sim->physical_bones_start_simulation_on(TypedArray<StringName>());
		} else if (physics_weight <= 0.01f && sim->is_simulating_physics()) {
			sim->physical_bones_stop_simulation();
		}
	}
}

void HybridActiveRagdoll3D::trigger_hit_ragdoll(float p_weight) {
	recovering = false;
	set_physics_weight(CLAMP(p_weight, 0.1f, 1.0f));
}

void HybridActiveRagdoll3D::recover_to_animation(float p_duration) {
	recover_start_weight = physics_weight;
	recover_duration = MAX(0.05f, p_duration);
	recover_elapsed = 0.0f;
	recovering = true;
}

void HybridActiveRagdoll3D::step_ragdoll(float p_delta) {
	if (recovering) {
		recover_elapsed += p_delta;
		float t = CLAMP(recover_elapsed / recover_duration, 0.0f, 1.0f);
		set_physics_weight(Math::lerp(recover_start_weight, 0.0f, t * t * (3.0f - 2.0f * t)));
		if (t >= 1.0f) {
			recovering = false;
		}
	}

	if (physics_weight <= 0.01f || physics_weight >= 0.99f) {
		return;
	}

	// Active PD torque drive pulls PhysicalBone3D bodies smoothly toward animated Skeleton3D pose.
	Skeleton3D *skel = _resolve_skeleton();
	PhysicalBoneSimulator3D *sim = _resolve_simulator();
	if (!skel || !sim || !sim->is_simulating_physics()) {
		return;
	}

	float drive_gain = (1.0f - physics_weight) * pd_stiffness * p_delta;
	Transform3D skel_xf = skel->get_global_transform();
	for (int i = 0; i < sim->get_child_count(); i++) {
		PhysicalBone3D *pb = Object::cast_to<PhysicalBone3D>(sim->get_child(i));
		if (!pb) {
			continue;
		}
		int bidx = pb->get_bone_id();
		if (bidx < 0 || bidx >= skel->get_bone_count()) {
			continue;
		}
		Transform3D target_g = skel_xf * skel->get_bone_global_pose_no_override(bidx);
		Vector3 pos_err = target_g.origin - pb->get_global_position();
		Vector3 vel = pb->get_linear_velocity();
		Vector3 pd_impulse = (pos_err * real_t(drive_gain) - vel * real_t(pd_damping * p_delta)) * real_t(pb->get_mass());
		pb->apply_central_impulse(pd_impulse);
	}
}

void HybridActiveRagdoll3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				set_physics_process(true);
			}
		} break;
		case NOTIFICATION_PHYSICS_PROCESS: {
			step_ragdoll(float(get_physics_process_delta_time()));
		} break;
	}
}

void HybridActiveRagdoll3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_skeleton_path", "path"), &HybridActiveRagdoll3D::set_skeleton_path);
	ClassDB::bind_method(D_METHOD("get_skeleton_path"), &HybridActiveRagdoll3D::get_skeleton_path);
	ClassDB::bind_method(D_METHOD("set_simulator_path", "path"), &HybridActiveRagdoll3D::set_simulator_path);
	ClassDB::bind_method(D_METHOD("get_simulator_path"), &HybridActiveRagdoll3D::get_simulator_path);
	ClassDB::bind_method(D_METHOD("set_physics_weight", "weight"), &HybridActiveRagdoll3D::set_physics_weight);
	ClassDB::bind_method(D_METHOD("get_physics_weight"), &HybridActiveRagdoll3D::get_physics_weight);
	ClassDB::bind_method(D_METHOD("set_pd_stiffness", "stiffness"), &HybridActiveRagdoll3D::set_pd_stiffness);
	ClassDB::bind_method(D_METHOD("get_pd_stiffness"), &HybridActiveRagdoll3D::get_pd_stiffness);
	ClassDB::bind_method(D_METHOD("set_pd_damping", "damping"), &HybridActiveRagdoll3D::set_pd_damping);
	ClassDB::bind_method(D_METHOD("get_pd_damping"), &HybridActiveRagdoll3D::get_pd_damping);
	ClassDB::bind_method(D_METHOD("trigger_hit_ragdoll", "weight"), &HybridActiveRagdoll3D::trigger_hit_ragdoll, DEFVAL(0.85f));
	ClassDB::bind_method(D_METHOD("recover_to_animation", "duration"), &HybridActiveRagdoll3D::recover_to_animation, DEFVAL(0.8f));
	ClassDB::bind_method(D_METHOD("step_ragdoll", "delta"), &HybridActiveRagdoll3D::step_ragdoll);

	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "skeleton_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Skeleton3D"), "set_skeleton_path", "get_skeleton_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "simulator_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "PhysicalBoneSimulator3D"), "set_simulator_path", "get_simulator_path");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "physics_weight", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_physics_weight", "get_physics_weight");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "pd_stiffness", PROPERTY_HINT_RANGE, "1.0,1000.0,1.0"), "set_pd_stiffness", "get_pd_stiffness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "pd_damping", PROPERTY_HINT_RANGE, "0.1,200.0,0.5"), "set_pd_damping", "get_pd_damping");
}

#endif // _3D_DISABLED
