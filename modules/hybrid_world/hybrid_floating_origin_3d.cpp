/**************************************************************************/
/*  hybrid_floating_origin_3d.cpp                                         */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_floating_origin_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/cpu_particles_3d.h"
#include "scene/3d/gpu_particles_3d.h"
#include "scene/3d/physics/physics_body_3d.h"
#include "scene/3d/physics/rigid_body_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"

namespace hybrid_floating_origin_detail {

static bool is_descendant_of_any(Node *p_node, const HashSet<ObjectID> &p_roots) {
	Node *parent = p_node ? p_node->get_parent() : nullptr;
	while (parent) {
		if (p_roots.has(parent->get_instance_id())) {
			return true;
		}
		parent = parent->get_parent();
	}
	return false;
}

} // namespace hybrid_floating_origin_detail

HybridFloatingOrigin3D::HybridFloatingOrigin3D() {
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting("hybrid_engine/world/floating_origin_threshold")) {
		real_t cfg = real_t(double(ProjectSettings::get_singleton()->get_setting("hybrid_engine/world/floating_origin_threshold", 2048.0)));
		if (cfg >= 64.0) {
			shift_threshold = cfg;
		}
	}
}

HybridFloatingOrigin3D::~HybridFloatingOrigin3D() {
	registered_nodes.clear();
}

void HybridFloatingOrigin3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				set_physics_process(true);
			}
		} break;
		case NOTIFICATION_PHYSICS_PROCESS: {
			if (enabled && !Engine::get_singleton()->is_editor_hint()) {
				check_and_recenter();
			}
		} break;
	}
}

Node3D *HybridFloatingOrigin3D::_resolve_target() const {
	if (!target_path.is_empty() && is_inside_tree()) {
		Node *n = get_node_or_null(target_path);
		if (Node3D *n3d = Object::cast_to<Node3D>(n)) {
			return n3d;
		}
	}
	if (is_inside_tree() && get_viewport()) {
		return get_viewport()->get_camera_3d();
	}
	return nullptr;
}

void HybridFloatingOrigin3D::_collect_shift_roots(Node3D *p_target, Vector<Node3D *> &r_roots) const {
	HashSet<ObjectID> candidate_ids;
	Vector<Node3D *> candidates;

	auto add_candidate = [&](Node3D *p_n) {
		if (!p_n || p_n == this || !p_n->is_inside_tree()) {
			return;
		}
		ObjectID id = p_n->get_instance_id();
		if (!candidate_ids.has(id)) {
			candidate_ids.insert(id);
			candidates.push_back(p_n);
		}
	};

	if (p_target) {
		add_candidate(p_target);
	}

	for (const ObjectID &id : registered_nodes) {
		Object *obj = ObjectDB::get_instance(id);
		if (Node3D *n3d = Object::cast_to<Node3D>(obj)) {
			add_candidate(n3d);
		}
	}

	if (auto_discover_world_roots && get_parent()) {
		Node *parent = get_parent();
		int count = parent->get_child_count();
		for (int i = 0; i < count; i++) {
			Node3D *child = Object::cast_to<Node3D>(parent->get_child(i));
			if (child && child != this) {
				add_candidate(child);
			}
		}
	}

	// Keep only top-most roots so nested children are never double-shifted.
	for (int i = 0; i < candidates.size(); i++) {
		Node3D *n = candidates[i];
		if (!hybrid_floating_origin_detail::is_descendant_of_any(n, candidate_ids)) {
			r_roots.push_back(n);
		}
	}
}

void HybridFloatingOrigin3D::_shift_subtree_aux(Node *p_node, const Vector3 &p_delta) const {
	if (!p_node) {
		return;
	}

	// Preserve Jolt RigidBody3D stability and avoid physics interpolation streaks on origin rebase.
	if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(p_node)) {
		rb->reset_physics_interpolation();
	} else if (PhysicsBody3D *pb = Object::cast_to<PhysicsBody3D>(p_node)) {
		pb->reset_physics_interpolation();
	} else if (GPUParticles3D *gp = Object::cast_to<GPUParticles3D>(p_node)) {
		if (!gp->get_use_local_coordinates()) {
			gp->reset_physics_interpolation();
		}
	} else if (CPUParticles3D *cp = Object::cast_to<CPUParticles3D>(p_node)) {
		if (!cp->get_use_local_coordinates()) {
			cp->reset_physics_interpolation();
		}
	}

	// Notify custom Hybrid nodes (HybridTerrain3D, HybridWater3D, HybridWorldStreamer3D, etc.).
	if (p_node->has_method(SNAME("_on_floating_origin_shifted"))) {
		p_node->call(SNAME("_on_floating_origin_shifted"), p_delta);
	}

	int count = p_node->get_child_count();
	for (int i = 0; i < count; i++) {
		_shift_subtree_aux(p_node->get_child(i), p_delta);
	}
}

void HybridFloatingOrigin3D::_perform_shift(const Vector3 &p_delta, Node3D *p_target) {
	if (p_delta.is_zero_approx()) {
		return;
	}

	Vector<Node3D *> roots;
	_collect_shift_roots(p_target, roots);

	for (int i = 0; i < roots.size(); i++) {
		Node3D *root = roots[i];
		if (!root || !root->is_inside_tree()) {
			continue;
		}
		Transform3D xf = root->get_global_transform();
		xf.origin -= p_delta;
		root->set_global_transform(xf);
		root->reset_physics_interpolation();
		_shift_subtree_aux(root, p_delta);
	}

	// Notify any registered floating-origin listeners outside the shifted roots.
	if (SceneTree *tree = get_tree()) {
		Vector<Node *> listeners = tree->get_nodes_in_group(SNAME("hybrid_floating_origin_listeners"));
		HashSet<ObjectID> root_ids;
		for (int i = 0; i < roots.size(); i++) {
			root_ids.insert(roots[i]->get_instance_id());
		}
		for (int i = 0; i < listeners.size(); i++) {
			Node *n = listeners[i];
			if (!n || n == this) {
				continue;
			}
			if (root_ids.has(n->get_instance_id()) || hybrid_floating_origin_detail::is_descendant_of_any(n, root_ids)) {
				continue;
			}
			if (n->has_method(SNAME("_on_floating_origin_shifted"))) {
				n->call(SNAME("_on_floating_origin_shifted"), p_delta);
			}
		}
	}

	accum_offset_x += double(p_delta.x);
	accum_offset_y += double(p_delta.y);
	accum_offset_z += double(p_delta.z);
	shift_count++;

	emit_signal(SNAME("origin_shifted"), p_delta, get_origin_offset());
}

bool HybridFloatingOrigin3D::check_and_recenter() {
	Node3D *target = _resolve_target();
	if (!target) {
		return false;
	}

	Vector3 pos = target->get_global_position();
	real_t dist_sq = shift_y_axis ? pos.length_squared() : (pos.x * pos.x + pos.z * pos.z);
	if (dist_sq < shift_threshold * shift_threshold) {
		return false;
	}

	Vector3 delta(pos.x, shift_y_axis ? pos.y : real_t(0.0), pos.z);
	if (snap_to_grid > real_t(0.0)) {
		delta.x = Math::snapped(delta.x, snap_to_grid);
		if (shift_y_axis) {
			delta.y = Math::snapped(delta.y, snap_to_grid);
		}
		delta.z = Math::snapped(delta.z, snap_to_grid);
	}
	if (delta.is_zero_approx()) {
		return false;
	}

	_perform_shift(delta, target);
	return true;
}

void HybridFloatingOrigin3D::force_recenter() {
	Node3D *target = _resolve_target();
	if (!target) {
		return;
	}
	Vector3 pos = target->get_global_position();
	Vector3 delta(pos.x, shift_y_axis ? pos.y : real_t(0.0), pos.z);
	if (snap_to_grid > real_t(0.0)) {
		delta.x = Math::snapped(delta.x, snap_to_grid);
		if (shift_y_axis) {
			delta.y = Math::snapped(delta.y, snap_to_grid);
		}
		delta.z = Math::snapped(delta.z, snap_to_grid);
	}
	_perform_shift(delta, target);
}

void HybridFloatingOrigin3D::shift_world_by(const Vector3 &p_delta) {
	_perform_shift(p_delta, _resolve_target());
}

void HybridFloatingOrigin3D::set_enabled(bool p_enabled) {
	enabled = p_enabled;
}

void HybridFloatingOrigin3D::set_shift_threshold(real_t p_threshold) {
	shift_threshold = MAX(real_t(16.0), p_threshold);
}

void HybridFloatingOrigin3D::set_shift_y_axis(bool p_shift_y) {
	shift_y_axis = p_shift_y;
}

void HybridFloatingOrigin3D::set_auto_discover_world_roots(bool p_auto) {
	auto_discover_world_roots = p_auto;
}

void HybridFloatingOrigin3D::set_snap_to_grid(real_t p_grid) {
	snap_to_grid = MAX(real_t(0.0), p_grid);
}

void HybridFloatingOrigin3D::set_target_path(const NodePath &p_path) {
	target_path = p_path;
}

void HybridFloatingOrigin3D::register_node(Node3D *p_node) {
	ERR_FAIL_NULL(p_node);
	registered_nodes.insert(p_node->get_instance_id());
}

void HybridFloatingOrigin3D::unregister_node(Node3D *p_node) {
	if (!p_node) {
		return;
	}
	registered_nodes.erase(p_node->get_instance_id());
}

void HybridFloatingOrigin3D::clear_registered_nodes() {
	registered_nodes.clear();
}

TypedArray<Node3D> HybridFloatingOrigin3D::get_registered_nodes() const {
	TypedArray<Node3D> arr;
	for (const ObjectID &id : registered_nodes) {
		Object *obj = ObjectDB::get_instance(id);
		if (Node3D *n3d = Object::cast_to<Node3D>(obj)) {
			arr.push_back(n3d);
		}
	}
	return arr;
}

Vector3 HybridFloatingOrigin3D::get_origin_offset() const {
	return Vector3(real_t(accum_offset_x), real_t(accum_offset_y), real_t(accum_offset_z));
}

PackedFloat64Array HybridFloatingOrigin3D::get_origin_offset_double() const {
	PackedFloat64Array out;
	out.resize(3);
	out.set(0, accum_offset_x);
	out.set(1, accum_offset_y);
	out.set(2, accum_offset_z);
	return out;
}

Vector3 HybridFloatingOrigin3D::local_to_world_origin(const Vector3 &p_local_pos) const {
	return Vector3(
			real_t(double(p_local_pos.x) + accum_offset_x),
			real_t(double(p_local_pos.y) + accum_offset_y),
			real_t(double(p_local_pos.z) + accum_offset_z));
}

Vector3 HybridFloatingOrigin3D::world_to_local_origin(const Vector3 &p_world_pos) const {
	return Vector3(
			real_t(double(p_world_pos.x) - accum_offset_x),
			real_t(double(p_world_pos.y) - accum_offset_y),
			real_t(double(p_world_pos.z) - accum_offset_z));
}

void HybridFloatingOrigin3D::reset_origin_offset() {
	accum_offset_x = 0.0;
	accum_offset_y = 0.0;
	accum_offset_z = 0.0;
	shift_count = 0;
}

bool HybridFloatingOrigin3D::is_double_precision_build() {
#ifdef REAL_T_IS_DOUBLE
	return true;
#else
	return false;
#endif
}

void HybridFloatingOrigin3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridFloatingOrigin3D::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridFloatingOrigin3D::is_enabled);

	ClassDB::bind_method(D_METHOD("set_shift_threshold", "threshold"), &HybridFloatingOrigin3D::set_shift_threshold);
	ClassDB::bind_method(D_METHOD("get_shift_threshold"), &HybridFloatingOrigin3D::get_shift_threshold);

	ClassDB::bind_method(D_METHOD("set_shift_y_axis", "shift_y"), &HybridFloatingOrigin3D::set_shift_y_axis);
	ClassDB::bind_method(D_METHOD("is_shift_y_axis"), &HybridFloatingOrigin3D::is_shift_y_axis);

	ClassDB::bind_method(D_METHOD("set_auto_discover_world_roots", "auto_discover"), &HybridFloatingOrigin3D::set_auto_discover_world_roots);
	ClassDB::bind_method(D_METHOD("is_auto_discover_world_roots"), &HybridFloatingOrigin3D::is_auto_discover_world_roots);

	ClassDB::bind_method(D_METHOD("set_snap_to_grid", "grid_size"), &HybridFloatingOrigin3D::set_snap_to_grid);
	ClassDB::bind_method(D_METHOD("get_snap_to_grid"), &HybridFloatingOrigin3D::get_snap_to_grid);

	ClassDB::bind_method(D_METHOD("set_target_path", "target_path"), &HybridFloatingOrigin3D::set_target_path);
	ClassDB::bind_method(D_METHOD("get_target_path"), &HybridFloatingOrigin3D::get_target_path);

	ClassDB::bind_method(D_METHOD("register_node", "node"), &HybridFloatingOrigin3D::register_node);
	ClassDB::bind_method(D_METHOD("unregister_node", "node"), &HybridFloatingOrigin3D::unregister_node);
	ClassDB::bind_method(D_METHOD("clear_registered_nodes"), &HybridFloatingOrigin3D::clear_registered_nodes);
	ClassDB::bind_method(D_METHOD("get_registered_nodes"), &HybridFloatingOrigin3D::get_registered_nodes);

	ClassDB::bind_method(D_METHOD("check_and_recenter"), &HybridFloatingOrigin3D::check_and_recenter);
	ClassDB::bind_method(D_METHOD("force_recenter"), &HybridFloatingOrigin3D::force_recenter);
	ClassDB::bind_method(D_METHOD("shift_world_by", "delta"), &HybridFloatingOrigin3D::shift_world_by);

	ClassDB::bind_method(D_METHOD("get_origin_offset"), &HybridFloatingOrigin3D::get_origin_offset);
	ClassDB::bind_method(D_METHOD("get_origin_offset_double"), &HybridFloatingOrigin3D::get_origin_offset_double);
	ClassDB::bind_method(D_METHOD("local_to_world_origin", "local_pos"), &HybridFloatingOrigin3D::local_to_world_origin);
	ClassDB::bind_method(D_METHOD("world_to_local_origin", "world_pos"), &HybridFloatingOrigin3D::world_to_local_origin);
	ClassDB::bind_method(D_METHOD("get_shift_count"), &HybridFloatingOrigin3D::get_shift_count);
	ClassDB::bind_method(D_METHOD("reset_origin_offset"), &HybridFloatingOrigin3D::reset_origin_offset);
	ClassDB::bind_static_method("HybridFloatingOrigin3D", D_METHOD("is_double_precision_build"), &HybridFloatingOrigin3D::is_double_precision_build);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shift_threshold", PROPERTY_HINT_RANGE, "64.0,32768.0,16.0,or_greater,suffix:m"), "set_shift_threshold", "get_shift_threshold");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "shift_y_axis"), "set_shift_y_axis", "is_shift_y_axis");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_discover_world_roots"), "set_auto_discover_world_roots", "is_auto_discover_world_roots");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "snap_to_grid", PROPERTY_HINT_RANGE, "0.0,1024.0,1.0,or_greater,suffix:m"), "set_snap_to_grid", "get_snap_to_grid");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "target_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_target_path", "get_target_path");

	ADD_SIGNAL(MethodInfo("origin_shifted", PropertyInfo(Variant::VECTOR3, "delta"), PropertyInfo(Variant::VECTOR3, "total_offset")));
}

#endif // _3D_DISABLED
