/**************************************************************************/
/*  hybrid_destructible_3d.cpp                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_destructible_3d.h"
#include "hybrid_voronoi_fracture.h"

#ifndef _3D_DISABLED

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/rigid_body_3d.h"
#include "scene/resources/3d/box_shape_3d.h"
#include "scene/resources/3d/convex_polygon_shape_3d.h"
#include "scene/resources/3d/primitive_meshes.h"

LocalVector<HybridDestructible3D::FragmentSlot> HybridDestructible3D::global_active_fragments;

void HybridDestructible3D::_enforce_global_fragment_limit() {
	// Prune already-freed entries first.
	uint32_t w = 0;
	for (uint32_t i = 0; i < global_active_fragments.size(); i++) {
		if (ObjectDB::get_instance(global_active_fragments[i].body_id) != nullptr) {
			global_active_fragments[w++] = global_active_fragments[i];
		}
	}
	global_active_fragments.resize(w);

	// Evict oldest fragments cleanly when exceeding global_fragment_limit.
	while (int(global_active_fragments.size()) >= global_fragment_limit) {
		Object *obj = ObjectDB::get_instance(global_active_fragments[0].body_id);
		if (Node *n = Object::cast_to<Node>(obj)) {
			if (n->is_inside_tree()) {
				n->queue_free();
			} else {
				memdelete(n);
			}
		}
		global_active_fragments.remove_at(0);
	}
}

void HybridDestructible3D::step_global_fragments(float p_delta) {
	uint32_t w = 0;
	for (uint32_t i = 0; i < global_active_fragments.size(); i++) {
		FragmentSlot slot = global_active_fragments[i];
		Node *n = Object::cast_to<Node>(ObjectDB::get_instance(slot.body_id));
		if (!n) {
			continue;
		}
		slot.age += p_delta;
		if (slot.age >= slot.lifetime) {
			if (n->is_inside_tree()) {
				n->queue_free();
			} else {
				memdelete(n);
			}
			continue;
		}
		global_active_fragments[w++] = slot;
	}
	global_active_fragments.resize(w);
}

void HybridDestructible3D::cleanup_all_fragments() {
	for (uint32_t i = 0; i < global_active_fragments.size(); i++) {
		if (Node *n = Object::cast_to<Node>(ObjectDB::get_instance(global_active_fragments[i].body_id))) {
			if (n->is_inside_tree()) {
				n->queue_free();
			} else {
				memdelete(n);
			}
		}
	}
	global_active_fragments.clear();
}

int HybridDestructible3D::get_global_active_fragment_count() {
	int alive = 0;
	for (uint32_t i = 0; i < global_active_fragments.size(); i++) {
		if (ObjectDB::get_instance(global_active_fragments[i].body_id) != nullptr) {
			alive++;
		}
	}
	return alive;
}

void HybridDestructible3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (!global_active_fragments.is_empty()) {
				step_global_fragments(float(get_process_delta_time()));
			}
		} break;
	}
}

bool HybridDestructible3D::apply_damage(float p_amount, const Vector3 &p_impact_point) {
	if (fractured || p_amount <= 0.0f) {
		return false;
	}
	current_health = MAX(0.0f, current_health - p_amount);
	if (current_health <= 0.0f) {
		return fracture(p_impact_point);
	}
	return false;
}

Array HybridDestructible3D::prefracture() {
	prefractured_cells = HybridVoronoiFracturer::fracture_box(object_extents, fragment_count, voronoi_seed);
	return prefractured_cells;
}

bool HybridDestructible3D::fracture(const Vector3 &p_impact_point) {
	if (fractured || !is_inside_tree()) {
		return false;
	}
	fractured = true;
	Node *spawn_parent = get_parent() ? get_parent() : static_cast<Node *>(this);
	Vector3 center = get_global_position();
	Vector3 impact = p_impact_point.is_zero_approx() ? center : p_impact_point;

	// Hide intact children.
	for (int i = 0; i < get_child_count(); i++) {
		if (Node3D *c = Object::cast_to<Node3D>(get_child(i))) {
			c->set_visible(false);
		}
	}

	if (use_voronoi_fracture) {
		if (prefractured_cells.is_empty()) {
			prefracture();
		}
		int spawned = 0;
		const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;
		for (int i = 0; i < prefractured_cells.size(); i++) {
			if (i >= 4 && Time::get_singleton()) {
				double elapsed_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
				if (elapsed_ms > double(fracture_budget_ms) * 2.5) {
					break;
				}
			}
			_enforce_global_fragment_limit();
			Dictionary cd = prefractured_cells[i];
			Ref<ArrayMesh> cmesh = cd.get("mesh", Ref<ArrayMesh>());
			if (cmesh.is_null()) {
				continue;
			}
			Vector3 com = cd.get("center_of_mass", Vector3());
			float vol = MAX(0.02f, float(cd.get("volume", 0.1f)));
			bool grounded = bool(cd.get("grounded", false));
			PackedVector3Array hull_pts = cd.get("hull_points", PackedVector3Array());

			RigidBody3D *frag = memnew(RigidBody3D);
			frag->set_name(vformat("_HybridVoronoiFrag_%d", i));
			frag->set_mass(CLAMP(vol * 24.0f, 0.25f, 40.0f));

			MeshInstance3D *mi = memnew(MeshInstance3D);
			mi->set_mesh(cmesh);
			if (fragment_material.is_valid()) {
				mi->set_material_override(fragment_material);
			}
			frag->add_child(mi);

			CollisionShape3D *cs = memnew(CollisionShape3D);
			if (hull_pts.size() >= 4) {
				Ref<ConvexPolygonShape3D> cps;
				cps.instantiate();
				cps->set_points(hull_pts);
				cs->set_shape(cps);
			} else {
				Ref<BoxShape3D> bs;
				bs.instantiate();
				bs->set_size(object_extents * real_t(0.25));
				cs->set_shape(bs);
			}
			frag->add_child(cs);

			spawn_parent->add_child(frag);
			Vector3 world_pos = center + com;
			frag->set_global_position(world_pos);

			float dist_imp = float(world_pos.distance_to(impact));
			if (support_graph_enabled && grounded && dist_imp > float(object_extents.length()) * 0.45f) {
				frag->set_freeze_enabled(true);
			} else {
				Vector3 blast_dir = (world_pos - impact);
				if (blast_dir.length_squared() < real_t(1e-4)) {
					blast_dir = Vector3(0.2f, 1.0f, 0.2f);
				}
				blast_dir.normalize();
				frag->apply_central_impulse((blast_dir + Vector3(0, 0.35f, 0)).normalized() * real_t(radial_impulse));
			}

			global_active_fragments.push_back({ frag->get_instance_id(), 0.0f, fragment_lifetime });
			spawned++;
		}
		emit_signal(SNAME("fractured"), spawned);
		return spawned > 0;
	}

	Vector3 frag_size = object_extents * real_t(0.42f);
	Ref<BoxMesh> bm;
	bm.instantiate();
	bm->set_size(frag_size);
	Ref<BoxShape3D> bs;
	bs.instantiate();
	bs->set_size(frag_size);

	for (int i = 0; i < fragment_count; i++) {
		_enforce_global_fragment_limit();

		float ang = float(i) * (float(Math::TAU) / float(MAX(1, fragment_count)));
		float layer_y = ((i % 2 == 0) ? 0.28f : -0.22f) * float(object_extents.y);
		Vector3 offset(Math::cos(ang) * float(object_extents.x) * 0.32f, layer_y, Math::sin(ang) * float(object_extents.z) * 0.32f);

		RigidBody3D *frag = memnew(RigidBody3D);
		frag->set_name(vformat("_HybridFrag_%d", i));
		frag->set_mass(1.5f);

		MeshInstance3D *mi = memnew(MeshInstance3D);
		mi->set_mesh(bm);
		if (fragment_material.is_valid()) {
			mi->set_material_override(fragment_material);
		}
		frag->add_child(mi);

		CollisionShape3D *cs = memnew(CollisionShape3D);
		cs->set_shape(bs);
		frag->add_child(cs);

		spawn_parent->add_child(frag);
		frag->set_global_position(center + offset);

		Vector3 blast_dir = (center + offset - impact);
		if (blast_dir.length_squared() < real_t(1e-4)) {
			blast_dir = Vector3(Math::cos(ang), 0.6f, Math::sin(ang));
		}
		blast_dir.normalize();
		frag->apply_central_impulse((blast_dir + Vector3(0, 0.35f, 0)).normalized() * real_t(radial_impulse));

		global_active_fragments.push_back({ frag->get_instance_id(), 0.0f, fragment_lifetime });
	}

	emit_signal(SNAME("fractured"), fragment_count);
	return true;
}

void HybridDestructible3D::reset_intact() {
	fractured = false;
	current_health = max_health;
	for (int i = 0; i < get_child_count(); i++) {
		if (Node3D *c = Object::cast_to<Node3D>(get_child(i))) {
			c->set_visible(true);
		}
	}
}

void HybridDestructible3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_max_health", "hp"), &HybridDestructible3D::set_max_health);
	ClassDB::bind_method(D_METHOD("get_max_health"), &HybridDestructible3D::get_max_health);
	ClassDB::bind_method(D_METHOD("get_current_health"), &HybridDestructible3D::get_current_health);
	ClassDB::bind_method(D_METHOD("set_fragment_count", "count"), &HybridDestructible3D::set_fragment_count);
	ClassDB::bind_method(D_METHOD("get_fragment_count"), &HybridDestructible3D::get_fragment_count);
	ClassDB::bind_method(D_METHOD("set_fragment_lifetime", "seconds"), &HybridDestructible3D::set_fragment_lifetime);
	ClassDB::bind_method(D_METHOD("get_fragment_lifetime"), &HybridDestructible3D::get_fragment_lifetime);
	ClassDB::bind_method(D_METHOD("set_radial_impulse", "impulse"), &HybridDestructible3D::set_radial_impulse);
	ClassDB::bind_method(D_METHOD("get_radial_impulse"), &HybridDestructible3D::get_radial_impulse);
	ClassDB::bind_method(D_METHOD("set_object_extents", "extents"), &HybridDestructible3D::set_object_extents);
	ClassDB::bind_method(D_METHOD("get_object_extents"), &HybridDestructible3D::get_object_extents);
	ClassDB::bind_method(D_METHOD("set_fragment_material", "material"), &HybridDestructible3D::set_fragment_material);
	ClassDB::bind_method(D_METHOD("get_fragment_material"), &HybridDestructible3D::get_fragment_material);
	ClassDB::bind_method(D_METHOD("set_interior_material", "material"), &HybridDestructible3D::set_interior_material);
	ClassDB::bind_method(D_METHOD("get_interior_material"), &HybridDestructible3D::get_interior_material);
	ClassDB::bind_method(D_METHOD("set_use_voronoi_fracture", "enabled"), &HybridDestructible3D::set_use_voronoi_fracture);
	ClassDB::bind_method(D_METHOD("is_using_voronoi_fracture"), &HybridDestructible3D::is_using_voronoi_fracture);
	ClassDB::bind_method(D_METHOD("set_support_graph_enabled", "enabled"), &HybridDestructible3D::set_support_graph_enabled);
	ClassDB::bind_method(D_METHOD("is_support_graph_enabled"), &HybridDestructible3D::is_support_graph_enabled);
	ClassDB::bind_method(D_METHOD("set_voronoi_seed", "seed"), &HybridDestructible3D::set_voronoi_seed);
	ClassDB::bind_method(D_METHOD("get_voronoi_seed"), &HybridDestructible3D::get_voronoi_seed);
	ClassDB::bind_method(D_METHOD("set_fracture_budget_ms", "budget_ms"), &HybridDestructible3D::set_fracture_budget_ms);
	ClassDB::bind_method(D_METHOD("get_fracture_budget_ms"), &HybridDestructible3D::get_fracture_budget_ms);
	ClassDB::bind_method(D_METHOD("prefracture"), &HybridDestructible3D::prefracture);
	ClassDB::bind_method(D_METHOD("get_prefractured_cells"), &HybridDestructible3D::get_prefractured_cells);

	ClassDB::bind_static_method("HybridDestructible3D", D_METHOD("set_global_fragment_limit", "limit"), &HybridDestructible3D::set_global_fragment_limit);
	ClassDB::bind_static_method("HybridDestructible3D", D_METHOD("get_global_fragment_limit"), &HybridDestructible3D::get_global_fragment_limit);
	ClassDB::bind_static_method("HybridDestructible3D", D_METHOD("get_global_active_fragment_count"), &HybridDestructible3D::get_global_active_fragment_count);
	ClassDB::bind_static_method("HybridDestructible3D", D_METHOD("step_global_fragments", "delta"), &HybridDestructible3D::step_global_fragments);
	ClassDB::bind_static_method("HybridDestructible3D", D_METHOD("cleanup_all_fragments"), &HybridDestructible3D::cleanup_all_fragments);

	ClassDB::bind_method(D_METHOD("apply_damage", "amount", "impact_point"), &HybridDestructible3D::apply_damage, DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("fracture", "impact_point"), &HybridDestructible3D::fracture, DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("is_fractured"), &HybridDestructible3D::is_fractured);
	ClassDB::bind_method(D_METHOD("reset_intact"), &HybridDestructible3D::reset_intact);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_health", PROPERTY_HINT_RANGE, "1.0,10000.0,1.0"), "set_max_health", "get_max_health");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "fragment_count", PROPERTY_HINT_RANGE, "2,32,1"), "set_fragment_count", "get_fragment_count");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fragment_lifetime", PROPERTY_HINT_RANGE, "0.5,60.0,0.5,suffix:s"), "set_fragment_lifetime", "get_fragment_lifetime");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "radial_impulse", PROPERTY_HINT_RANGE, "0.0,80.0,0.5"), "set_radial_impulse", "get_radial_impulse");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "object_extents"), "set_object_extents", "get_object_extents");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "fragment_material", PROPERTY_HINT_RESOURCE_TYPE, "Material"), "set_fragment_material", "get_fragment_material");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "interior_material", PROPERTY_HINT_RESOURCE_TYPE, "Material"), "set_interior_material", "get_interior_material");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_voronoi_fracture"), "set_use_voronoi_fracture", "is_using_voronoi_fracture");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "support_graph_enabled"), "set_support_graph_enabled", "is_support_graph_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "voronoi_seed"), "set_voronoi_seed", "get_voronoi_seed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fracture_budget_ms", PROPERTY_HINT_RANGE, "0.2,16.0,0.2,suffix:ms"), "set_fracture_budget_ms", "get_fracture_budget_ms");

	ADD_SIGNAL(MethodInfo("fractured", PropertyInfo(Variant::INT, "fragment_count")));
}

#endif // _3D_DISABLED
