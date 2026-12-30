/**************************************************************************/
/*  hybrid_physics_tools.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_physics_tools.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/physics/rigid_body_3d.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/control.h"
#include "scene/gui/label.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h"
#include "servers/physics_3d/physics_server_3d.h"

// ======================== HybridSmartCCD (#43) ========================

void HybridSmartCCD::register_body(RigidBody3D *p_body) {
	ERR_FAIL_NULL(p_body);
	ObjectID id = p_body->get_instance_id();
	if (!tracked_bodies.has(id)) {
		tracked_bodies.push_back(id);
	}
}

void HybridSmartCCD::unregister_body(RigidBody3D *p_body) {
	if (!p_body) {
		return;
	}
	tracked_bodies.erase(p_body->get_instance_id());
}

int HybridSmartCCD::update_ccd_states() {
	int enabled_now = 0;
	real_t thresh_sq = real_t(speed_threshold * speed_threshold);
	for (int i = tracked_bodies.size() - 1; i >= 0; i--) {
		RigidBody3D *rb = Object::cast_to<RigidBody3D>(ObjectDB::get_instance(tracked_bodies[i]));
		if (!rb) {
			tracked_bodies.remove_at(i);
			continue;
		}
		bool fast = rb->get_linear_velocity().length_squared() >= thresh_sq;
		if (fast) {
			rb->set_use_continuous_collision_detection(true);
			enabled_now++;
		} else if (auto_disable_below_threshold) {
			rb->set_use_continuous_collision_detection(false);
		}
	}
	active_ccd_count = enabled_now;
	return enabled_now;
}

void HybridSmartCCD::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				set_physics_process(true);
			}
		} break;
		case NOTIFICATION_PHYSICS_PROCESS: {
			update_ccd_states();
		} break;
	}
}

void HybridSmartCCD::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_speed_threshold", "speed"), &HybridSmartCCD::set_speed_threshold);
	ClassDB::bind_method(D_METHOD("get_speed_threshold"), &HybridSmartCCD::get_speed_threshold);
	ClassDB::bind_method(D_METHOD("register_body", "body"), &HybridSmartCCD::register_body);
	ClassDB::bind_method(D_METHOD("unregister_body", "body"), &HybridSmartCCD::unregister_body);
	ClassDB::bind_method(D_METHOD("update_ccd_states"), &HybridSmartCCD::update_ccd_states);
	ClassDB::bind_method(D_METHOD("get_active_ccd_count"), &HybridSmartCCD::get_active_ccd_count);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "speed_threshold", PROPERTY_HINT_RANGE, "1.0,200.0,1.0,suffix:m/s"), "set_speed_threshold", "get_speed_threshold");
}

// ======================== HybridGravityVolume3D (#44) ========================

Vector<HybridGravityVolume3D *> HybridGravityVolume3D::active_volumes;

HybridGravityVolume3D::~HybridGravityVolume3D() {
	active_volumes.erase(this);
}

void HybridGravityVolume3D::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		if (!active_volumes.has(this)) {
			active_volumes.push_back(this);
		}
	} else if (p_what == NOTIFICATION_EXIT_TREE) {
		active_volumes.erase(this);
	}
}

bool HybridGravityVolume3D::contains_point(const Vector3 &p_world_pos) const {
	if (!enabled) {
		return false;
	}
	Vector3 local = is_inside_tree() ? to_local(p_world_pos) : (p_world_pos - get_position());
	return Math::abs(local.x) <= extents.x && Math::abs(local.y) <= extents.y && Math::abs(local.z) <= extents.z;
}

Vector3 HybridGravityVolume3D::compute_gravity_vector(const Vector3 &p_world_pos) const {
	if (mode == GRAVITY_ZERO_G) {
		return Vector3();
	}
	if (mode == GRAVITY_SPHERICAL_ATTRACT) {
		Vector3 center = is_inside_tree() ? get_global_position() : get_position();
		Vector3 to_center = center - p_world_pos;
		if (to_center.length_squared() < real_t(1e-5)) {
			return Vector3(0, -gravity_strength, 0);
		}
		return to_center.normalized() * real_t(gravity_strength);
	}
	return gravity_direction * real_t(gravity_strength);
}

Vector3 HybridGravityVolume3D::evaluate_gravity_at(const Vector3 &p_world_pos, const Vector3 &p_default_gravity) {
	HybridGravityVolume3D *best = nullptr;
	for (int i = 0; i < active_volumes.size(); i++) {
		HybridGravityVolume3D *v = active_volumes[i];
		if (!v || !v->is_inside_tree() || !v->contains_point(p_world_pos)) {
			continue;
		}
		if (!best || v->get_priority() >= best->get_priority()) {
			best = v;
		}
	}
	return best ? best->compute_gravity_vector(p_world_pos) : p_default_gravity;
}

void HybridGravityVolume3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_mode", "mode"), &HybridGravityVolume3D::set_mode);
	ClassDB::bind_method(D_METHOD("get_mode"), &HybridGravityVolume3D::get_mode);
	ClassDB::bind_method(D_METHOD("set_priority", "priority"), &HybridGravityVolume3D::set_priority);
	ClassDB::bind_method(D_METHOD("get_priority"), &HybridGravityVolume3D::get_priority);
	ClassDB::bind_method(D_METHOD("set_extents", "extents"), &HybridGravityVolume3D::set_extents);
	ClassDB::bind_method(D_METHOD("get_extents"), &HybridGravityVolume3D::get_extents);
	ClassDB::bind_method(D_METHOD("set_gravity_strength", "strength"), &HybridGravityVolume3D::set_gravity_strength);
	ClassDB::bind_method(D_METHOD("get_gravity_strength"), &HybridGravityVolume3D::get_gravity_strength);
	ClassDB::bind_method(D_METHOD("set_gravity_direction", "direction"), &HybridGravityVolume3D::set_gravity_direction);
	ClassDB::bind_method(D_METHOD("get_gravity_direction"), &HybridGravityVolume3D::get_gravity_direction);
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridGravityVolume3D::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridGravityVolume3D::is_enabled);
	ClassDB::bind_method(D_METHOD("contains_point", "world_pos"), &HybridGravityVolume3D::contains_point);
	ClassDB::bind_method(D_METHOD("compute_gravity_vector", "world_pos"), &HybridGravityVolume3D::compute_gravity_vector);
	ClassDB::bind_static_method("HybridGravityVolume3D", D_METHOD("evaluate_gravity_at", "world_pos", "default_gravity"), &HybridGravityVolume3D::evaluate_gravity_at, DEFVAL(Vector3(0.0f, -9.81f, 0.0f)));

	ADD_PROPERTY(PropertyInfo(Variant::INT, "mode", PROPERTY_HINT_ENUM, "Directional,Spherical Attract,Zero-G"), "set_mode", "get_mode");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "priority"), "set_priority", "get_priority");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "extents"), "set_extents", "get_extents");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "gravity_strength", PROPERTY_HINT_RANGE, "0.0,60.0,0.1"), "set_gravity_strength", "get_gravity_strength");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "gravity_direction"), "set_gravity_direction", "get_gravity_direction");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");

	BIND_ENUM_CONSTANT(GRAVITY_DIRECTIONAL);
	BIND_ENUM_CONSTANT(GRAVITY_SPHERICAL_ATTRACT);
	BIND_ENUM_CONSTANT(GRAVITY_ZERO_G);
}

// ======================== HybridVHACDHelper (#46) ========================

Ref<MeshConvexDecompositionSettings> HybridVHACDHelper::create_settings_preset(int p_preset) {
	Ref<MeshConvexDecompositionSettings> s;
	s.instantiate();
	s->set_mode(MeshConvexDecompositionSettings::CONVEX_DECOMPOSITION_MODE_VOXEL);
	switch (p_preset) {
		case PRESET_LOW:
			s->set_max_convex_hulls(4);
			s->set_resolution(10000);
			s->set_max_concavity(0.18f);
			s->set_max_num_vertices_per_convex_hull(16);
			break;
		case PRESET_HIGH:
			s->set_max_convex_hulls(24);
			s->set_resolution(100000);
			s->set_max_concavity(0.025f);
			s->set_max_num_vertices_per_convex_hull(48);
			break;
		case PRESET_MEDIUM:
		default:
			s->set_max_convex_hulls(12);
			s->set_resolution(40000);
			s->set_max_concavity(0.07f);
			s->set_max_num_vertices_per_convex_hull(32);
			break;
	}
	return s;
}

TypedArray<Shape3D> HybridVHACDHelper::decompose_mesh(const Ref<Mesh> &p_mesh, int p_preset) {
	TypedArray<Shape3D> out;
	ERR_FAIL_COND_V(p_mesh.is_null(), out);
	Ref<MeshConvexDecompositionSettings> settings = create_settings_preset(p_preset);
	Vector<Ref<Shape3D>> shapes = p_mesh->convex_decompose(settings);
	for (int i = 0; i < shapes.size(); i++) {
		if (shapes[i].is_valid()) {
			out.push_back(shapes[i]);
		}
	}
	return out;
}

void HybridVHACDHelper::_bind_methods() {
	ClassDB::bind_static_method("HybridVHACDHelper", D_METHOD("create_settings_preset", "preset"), &HybridVHACDHelper::create_settings_preset, DEFVAL(int(PRESET_MEDIUM)));
	ClassDB::bind_static_method("HybridVHACDHelper", D_METHOD("decompose_mesh", "mesh", "preset"), &HybridVHACDHelper::decompose_mesh, DEFVAL(int(PRESET_MEDIUM)));

	BIND_ENUM_CONSTANT(PRESET_LOW);
	BIND_ENUM_CONSTANT(PRESET_MEDIUM);
	BIND_ENUM_CONSTANT(PRESET_HIGH);
}

// ======================== HybridPhysicsDebugger (#47) ========================

HybridPhysicsDebugger::HybridPhysicsDebugger() {
	set_layer(99);
}

void HybridPhysicsDebugger::_ensure_ui() {
	if (panel || !is_inside_tree()) {
		return;
	}
	panel = memnew(ColorRect);
	panel->set_name("_HybridPhysDebugPanel");
	panel->set_position(Vector2(12, 168));
	panel->set_size(Vector2(420, 118));
	panel->set_color(Color(0.06f, 0.04f, 0.10f, 0.80f));
	panel->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	add_child(panel);

	label = memnew(Label);
	label->set_position(Vector2(10, 8));
	label->set_size(Vector2(400, 102));
	label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	panel->add_child(label);
	panel->set_visible(overlay_visible);
}

void HybridPhysicsDebugger::_scan_scene_physics(Node *p_root, int &r_active_rb, int &r_sleep_rb, int &r_hitboxes, int &r_springbones, int &r_buoy_bodies) const {
	if (!p_root) {
		return;
	}
	if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(p_root)) {
		if (rb->is_sleeping() || rb->is_freeze_enabled()) {
			r_sleep_rb++;
		} else {
			r_active_rb++;
		}
		if (rb->is_class("HybridBuoyancyBody3D")) {
			r_buoy_bodies++;
		}
	} else if (p_root->is_class("HybridHitbox3D") || p_root->is_class("HybridHurtbox3D")) {
		r_hitboxes++;
	} else if (p_root->is_class("HybridSpringBone3D")) {
		r_springbones++;
	}
	for (int i = 0; i < p_root->get_child_count(); i++) {
		_scan_scene_physics(p_root->get_child(i), r_active_rb, r_sleep_rb, r_hitboxes, r_springbones, r_buoy_bodies);
	}
}

Dictionary HybridPhysicsDebugger::collect_snapshot() {
	int active_rb = 0, sleep_rb = 0, hitboxes = 0, springs = 0, buoy = 0;
	if (SceneTree *tree = SceneTree::get_singleton()) {
		_scan_scene_physics(tree->get_root(), active_rb, sleep_rb, hitboxes, springs, buoy);
	}
	int active_ps = PhysicsServer3D::get_singleton() ? PhysicsServer3D::get_singleton()->get_process_info(PS3DE::INFO_ACTIVE_OBJECTS) : 0;
	int pairs_ps = PhysicsServer3D::get_singleton() ? PhysicsServer3D::get_singleton()->get_process_info(PS3DE::INFO_COLLISION_PAIRS) : 0;

	Dictionary d;
	d["active_rigid_bodies"] = active_rb;
	d["sleeping_rigid_bodies"] = sleep_rb;
	d["combat_boxes"] = hitboxes;
	d["spring_bone_chains"] = springs;
	d["buoyancy_bodies"] = buoy;
	d["server_active_objects"] = active_ps;
	d["server_collision_pairs"] = pairs_ps;
	last_snapshot = d;

	if (label && overlay_visible) {
		label->set_text(vformat(
				"HYBRID 3.0 PHYSICS DEBUGGER\nRigidBodies Active: %d  |  Sleeping/Frozen: %d\nServer Active: %d  |  Collision Pairs: %d\nHit/Hurtboxes: %d  |  SpringBones: %d  |  Buoyancy: %d",
				active_rb, sleep_rb, active_ps, pairs_ps, hitboxes, springs, buoy));
	}
	return d;
}

void HybridPhysicsDebugger::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_ensure_ui();
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (!overlay_visible) {
				return;
			}
			refresh_accum += get_process_delta_time();
			if (refresh_accum >= 0.25) {
				refresh_accum = 0.0;
				collect_snapshot();
			}
		} break;
	}
}

void HybridPhysicsDebugger::set_overlay_visible(bool p_vis) {
	overlay_visible = p_vis;
	if (panel) {
		panel->set_visible(p_vis);
	}
	if (p_vis) {
		collect_snapshot();
	}
}

void HybridPhysicsDebugger::toggle() {
	set_overlay_visible(!overlay_visible);
}

void HybridPhysicsDebugger::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_overlay_visible", "visible"), &HybridPhysicsDebugger::set_overlay_visible);
	ClassDB::bind_method(D_METHOD("is_overlay_visible"), &HybridPhysicsDebugger::is_overlay_visible);
	ClassDB::bind_method(D_METHOD("toggle"), &HybridPhysicsDebugger::toggle);
	ClassDB::bind_method(D_METHOD("collect_snapshot"), &HybridPhysicsDebugger::collect_snapshot);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "overlay_visible"), "set_overlay_visible", "is_overlay_visible");
}

#endif // _3D_DISABLED
