/**************************************************************************/
/*  hybrid_cloth_rope_3d.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_cloth_rope_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/3d/physics/rigid_body_3d.h"

// ======================== HybridCloth3D (PBD) ========================

void HybridCloth3D::_rebuild_grid() {
	particles.resize(uint32_t(grid_w * grid_h));
	float dx = cloth_size.x / float(MAX(1, grid_w - 1));
	float dy = cloth_size.y / float(MAX(1, grid_h - 1));
	for (int y = 0; y < grid_h; y++) {
		for (int x = 0; x < grid_w; x++) {
			Particle &p = particles[uint32_t(y * grid_w + x)];
			p.pos = Vector3(float(x) * dx, -float(y) * dy, 0.0f);
			p.prev_pos = p.pos;
			p.pinned = (y == 0); // Top edge pinned by default (flag/banner).
		}
	}
	_update_mesh();
}

void HybridCloth3D::_update_mesh() {
	if (particles.is_empty()) {
		return;
	}
	if (cloth_mesh.is_null()) {
		cloth_mesh.instantiate();
	}
	PackedVector3Array verts;
	PackedVector3Array norms;
	PackedVector2Array uvs;
	PackedInt32Array indices;
	verts.resize(grid_w * grid_h);
	norms.resize(grid_w * grid_h);
	uvs.resize(grid_w * grid_h);

	for (int y = 0; y < grid_h; y++) {
		for (int x = 0; x < grid_w; x++) {
			int i = y * grid_w + x;
			verts.set(i, particles[uint32_t(i)].pos);
			norms.set(i, Vector3(0, 0, 1));
			uvs.set(i, Vector2(float(x) / float(MAX(1, grid_w - 1)), float(y) / float(MAX(1, grid_h - 1))));
		}
	}
	indices.resize((grid_w - 1) * (grid_h - 1) * 6);
	int w = 0;
	for (int y = 0; y < grid_h - 1; y++) {
		for (int x = 0; x < grid_w - 1; x++) {
			int i00 = y * grid_w + x;
			int i10 = i00 + 1;
			int i01 = (y + 1) * grid_w + x;
			int i11 = i01 + 1;
			indices.set(w++, i00);
			indices.set(w++, i10);
			indices.set(w++, i01);
			indices.set(w++, i10);
			indices.set(w++, i11);
			indices.set(w++, i01);
		}
	}
	cloth_mesh->clear_surfaces();
	Array arr;
	arr.resize(Mesh::ARRAY_MAX);
	arr[Mesh::ARRAY_VERTEX] = verts;
	arr[Mesh::ARRAY_NORMAL] = norms;
	arr[Mesh::ARRAY_TEX_UV] = uvs;
	arr[Mesh::ARRAY_INDEX] = indices;
	cloth_mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arr);

	if (is_inside_tree()) {
		if (!mesh_instance) {
			mesh_instance = memnew(MeshInstance3D);
			mesh_instance->set_name("_ClothMesh");
			add_child(mesh_instance);
		}
		mesh_instance->set_mesh(cloth_mesh);
		if (cloth_material.is_valid()) {
			mesh_instance->set_material_override(cloth_material);
		}
	}
}

void HybridCloth3D::step_cloth(float p_delta) {
	if (particles.is_empty()) {
		_rebuild_grid();
	}
	float dt = CLAMP(p_delta, 0.001f, 0.033f);
	sim_time += double(dt);

	float dx = cloth_size.x / float(MAX(1, grid_w - 1));
	float dy = cloth_size.y / float(MAX(1, grid_h - 1));

	// PBD Verlet prediction.
	for (int y = 0; y < grid_h; y++) {
		for (int x = 0; x < grid_w; x++) {
			Particle &p = particles[uint32_t(y * grid_w + x)];
			if (p.pinned) {
				continue;
			}
			Vector3 vel = (p.pos - p.prev_pos) * real_t(1.0f - damping);
			float flutter = 0.65f + 0.35f * Math::sin(float(sim_time) * 4.2f + float(x) * 0.7f + float(y) * 0.4f);
			Vector3 accel = Vector3(0.0f, -gravity, 0.0f) + wind_velocity * real_t(flutter);
			p.prev_pos = p.pos;
			p.pos += vel + accel * real_t(dt * dt);
		}
	}

	// Distance constraints (horizontal & vertical structural springs).
	auto solve_link = [&](int p_a, int p_b, float p_rest) {
		Particle &a = particles[uint32_t(p_a)];
		Particle &b = particles[uint32_t(p_b)];
		Vector3 d = b.pos - a.pos;
		float len = float(d.length());
		if (len < 1e-5f) {
			return;
		}
		Vector3 corr = d * real_t((len - p_rest) / len);
		if (a.pinned && !b.pinned) {
			b.pos -= corr;
		} else if (!a.pinned && b.pinned) {
			a.pos += corr;
		} else if (!a.pinned && !b.pinned) {
			a.pos += corr * real_t(0.5);
			b.pos -= corr * real_t(0.5);
		}
	};

	for (int iter = 0; iter < solver_iterations; iter++) {
		for (int y = 0; y < grid_h; y++) {
			for (int x = 0; x < grid_w; x++) {
				int idx = y * grid_w + x;
				if (x + 1 < grid_w) {
					solve_link(idx, idx + 1, dx);
				}
				if (y + 1 < grid_h) {
					solve_link(idx, idx + grid_w, dy);
				}
			}
		}
	}

	// T033: Bidirectional collision against CharacterBody3D & RigidBody3D with real reaction impulses.
	last_reaction_impulse = Vector3();
	if (is_inside_tree() && !dynamic_colliders.is_empty()) {
		for (uint32_t ci = 0; ci < dynamic_colliders.size(); ci++) {
			Node3D *body = Object::cast_to<Node3D>(ObjectDB::get_instance(dynamic_colliders[ci].body_id));
			if (!body || !body->is_inside_tree()) {
				continue;
			}
			const Vector3 center_local = to_local(body->get_global_position());
			const float rad = dynamic_colliders[ci].radius;
			Vector3 total_push_local;
			int hits = 0;
			for (uint32_t pi = 0; pi < particles.size(); pi++) {
				if (particles[pi].pinned) {
					continue;
				}
				Vector3 d = particles[pi].pos - center_local;
				float dist = float(d.length());
				if (dist < rad) {
					Vector3 n = (dist > 1e-4f) ? (d / real_t(dist)) : Vector3(0, 1, 0);
					float pen = rad - dist;
					particles[pi].pos += n * real_t(pen);
					total_push_local -= n * real_t(pen);
					hits++;
				}
			}
			if (hits > 0 && bidirectional_reaction > 0.0f) {
				Vector3 world_imp = (get_global_transform().basis.xform(total_push_local / real_t(dt))) * real_t(bidirectional_reaction * 0.12f);
				last_reaction_impulse += world_imp;
				if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(body)) {
					rb->apply_central_impulse(world_imp);
				} else if (CharacterBody3D *cb = Object::cast_to<CharacterBody3D>(body)) {
					cb->set_velocity(cb->get_velocity() + world_imp * real_t(0.08f));
				}
			}
		}
	}
	_update_mesh();
}

void HybridCloth3D::register_dynamic_collider(Node3D *p_body, float p_radius) {
	ERR_FAIL_NULL(p_body);
	dynamic_colliders.push_back({ p_body->get_instance_id(), MAX(0.05f, p_radius) });
}

void HybridCloth3D::clear_dynamic_colliders() {
	dynamic_colliders.clear();
}

void HybridCloth3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (particles.is_empty()) {
				_rebuild_grid();
			}
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				step_cloth(float(get_process_delta_time()));
			}
		} break;
	}
}

void HybridCloth3D::set_grid_dimensions(int p_w, int p_h) {
	grid_w = CLAMP(p_w, 2, 48);
	grid_h = CLAMP(p_h, 2, 48);
	_rebuild_grid();
}

void HybridCloth3D::set_particle_pinned(int p_x, int p_y, bool p_pinned) {
	if (p_x >= 0 && p_x < grid_w && p_y >= 0 && p_y < grid_h) {
		particles[uint32_t(p_y * grid_w + p_x)].pinned = p_pinned;
	}
}

Vector3 HybridCloth3D::get_particle_position(int p_index) const {
	ERR_FAIL_INDEX_V(p_index, int(particles.size()), Vector3());
	return particles[uint32_t(p_index)].pos;
}

bool HybridCloth3D::has_finite_state() const {
	for (uint32_t i = 0; i < particles.size(); i++) {
		if (!particles[i].pos.is_finite()) {
			return false;
		}
	}
	return true;
}

void HybridCloth3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_grid_dimensions", "width", "height"), &HybridCloth3D::set_grid_dimensions);
	ClassDB::bind_method(D_METHOD("set_cloth_size", "size"), &HybridCloth3D::set_cloth_size);
	ClassDB::bind_method(D_METHOD("get_cloth_size"), &HybridCloth3D::get_cloth_size);
	ClassDB::bind_method(D_METHOD("set_wind_velocity", "wind"), &HybridCloth3D::set_wind_velocity);
	ClassDB::bind_method(D_METHOD("get_wind_velocity"), &HybridCloth3D::get_wind_velocity);
	ClassDB::bind_method(D_METHOD("set_cloth_material", "material"), &HybridCloth3D::set_cloth_material);
	ClassDB::bind_method(D_METHOD("get_cloth_material"), &HybridCloth3D::get_cloth_material);
	ClassDB::bind_method(D_METHOD("set_particle_pinned", "x", "y", "pinned"), &HybridCloth3D::set_particle_pinned);
	ClassDB::bind_method(D_METHOD("register_dynamic_collider", "body", "radius"), &HybridCloth3D::register_dynamic_collider, DEFVAL(0.5f));
	ClassDB::bind_method(D_METHOD("clear_dynamic_colliders"), &HybridCloth3D::clear_dynamic_colliders);
	ClassDB::bind_method(D_METHOD("set_bidirectional_reaction", "strength"), &HybridCloth3D::set_bidirectional_reaction);
	ClassDB::bind_method(D_METHOD("get_bidirectional_reaction"), &HybridCloth3D::get_bidirectional_reaction);
	ClassDB::bind_method(D_METHOD("get_last_reaction_impulse"), &HybridCloth3D::get_last_reaction_impulse);
	ClassDB::bind_method(D_METHOD("step_cloth", "delta"), &HybridCloth3D::step_cloth);
	ClassDB::bind_method(D_METHOD("get_particle_position", "index"), &HybridCloth3D::get_particle_position);
	ClassDB::bind_method(D_METHOD("get_particle_count"), &HybridCloth3D::get_particle_count);
	ClassDB::bind_method(D_METHOD("has_finite_state"), &HybridCloth3D::has_finite_state);

	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "cloth_size"), "set_cloth_size", "get_cloth_size");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "wind_velocity"), "set_wind_velocity", "get_wind_velocity");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "cloth_material", PROPERTY_HINT_RESOURCE_TYPE, "Material"), "set_cloth_material", "get_cloth_material");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bidirectional_reaction", PROPERTY_HINT_RANGE, "0.0,4.0,0.05"), "set_bidirectional_reaction", "get_bidirectional_reaction");
}

// ======================== HybridRope3D (PBD) ========================

void HybridRope3D::_rebuild_rope() {
	int n = segment_count + 1;
	nodes.resize(uint32_t(n));
	float seg_len = rope_length / float(MAX(1, segment_count));
	for (int i = 0; i < n; i++) {
		nodes[uint32_t(i)].pos = Vector3(float(i) * seg_len, 0.0f, 0.0f);
		nodes[uint32_t(i)].prev_pos = nodes[uint32_t(i)].pos;
		nodes[uint32_t(i)].pinned = (i == 0 || i == n - 1);
	}
	_update_mesh();
}

void HybridRope3D::_update_mesh() {
	if (nodes.size() < 2) {
		return;
	}
	if (rope_mesh.is_null()) {
		rope_mesh.instantiate();
	}
	PackedVector3Array verts;
	verts.resize(int(nodes.size()));
	for (uint32_t i = 0; i < nodes.size(); i++) {
		verts.set(int(i), nodes[i].pos);
	}
	rope_mesh->clear_surfaces();
	Array arr;
	arr.resize(Mesh::ARRAY_MAX);
	arr[Mesh::ARRAY_VERTEX] = verts;
	rope_mesh->add_surface_from_arrays(Mesh::PRIMITIVE_LINE_STRIP, arr);

	if (is_inside_tree()) {
		if (!mesh_instance) {
			mesh_instance = memnew(MeshInstance3D);
			mesh_instance->set_name("_RopeMesh");
			add_child(mesh_instance);
		}
		mesh_instance->set_mesh(rope_mesh);
	}
}

void HybridRope3D::step_rope(float p_delta) {
	if (nodes.is_empty()) {
		_rebuild_rope();
	}
	float dt = CLAMP(p_delta, 0.001f, 0.033f);
	float seg_len = rope_length / float(MAX(1, segment_count));

	if (is_inside_tree()) {
		if (!start_anchor_path.is_empty()) {
			if (Node3D *a = Object::cast_to<Node3D>(get_node_or_null(start_anchor_path))) {
				nodes[0].pos = to_local(a->get_global_position());
				nodes[0].pinned = true;
			}
		}
		if (!end_anchor_path.is_empty()) {
			if (Node3D *b = Object::cast_to<Node3D>(get_node_or_null(end_anchor_path))) {
				nodes[nodes.size() - 1].pos = to_local(b->get_global_position());
				nodes[nodes.size() - 1].pinned = true;
			}
		}
	}

	for (uint32_t i = 0; i < nodes.size(); i++) {
		if (nodes[i].pinned) {
			continue;
		}
		Vector3 vel = (nodes[i].pos - nodes[i].prev_pos) * real_t(1.0f - damping);
		nodes[i].prev_pos = nodes[i].pos;
		nodes[i].pos += vel + Vector3(0.0f, -gravity * dt * dt, 0.0f);
	}

	// T033: Apply downward weight of suspended RigidBody3D payloads onto their attached rope nodes (bridge/crate sag!).
	last_reaction_impulse = Vector3();
	if (is_inside_tree()) {
		for (uint32_t si = 0; si < suspended_bodies.size(); si++) {
			int idx = suspended_bodies[si].node_index;
			if (idx < 0 || idx >= int(nodes.size()) || nodes[uint32_t(idx)].pinned) {
				continue;
			}
			if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(ObjectDB::get_instance(suspended_bodies[si].body_id))) {
				if (rb->is_inside_tree()) {
					float m = CLAMP(float(rb->get_mass()), 0.2f, 50.0f);
					nodes[uint32_t(idx)].pos += Vector3(0.0f, -gravity * MIN(m * 0.28f, 4.5f) * dt * dt, 0.0f);
				}
			}
		}
	}

	for (int iter = 0; iter < solver_iterations; iter++) {
		for (uint32_t i = 0; i + 1 < nodes.size(); i++) {
			RopeNode &a = nodes[i];
			RopeNode &b = nodes[i + 1];
			Vector3 d = b.pos - a.pos;
			float len = float(d.length());
			if (len < 1e-5f) {
				continue;
			}
			Vector3 corr = d * real_t((len - seg_len) / len);
			if (a.pinned && !b.pinned) {
				b.pos -= corr;
			} else if (!a.pinned && b.pinned) {
				a.pos += corr;
			} else if (!a.pinned && !b.pinned) {
				a.pos += corr * real_t(0.5);
				b.pos -= corr * real_t(0.5);
			}
		}
	}

	// T033: Bidirectional coupling back onto suspended RigidBody3D payloads & dynamic colliders!
	if (is_inside_tree()) {
		for (uint32_t si = 0; si < suspended_bodies.size(); si++) {
			int idx = suspended_bodies[si].node_index;
			if (idx < 0 || idx >= int(nodes.size())) {
				continue;
			}
			if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(ObjectDB::get_instance(suspended_bodies[si].body_id))) {
				if (!rb->is_inside_tree()) {
					continue;
				}
				Vector3 anchor_world = to_global(nodes[uint32_t(idx)].pos);
				Vector3 body_pos = rb->get_global_position();
				Vector3 delta_w = anchor_world - body_pos;
				float dist = float(delta_w.length());
				float slack = suspended_bodies[si].cable_slack;
				if (dist > slack + 1e-4f) {
					Vector3 pull_dir = delta_w / real_t(dist);
					float stretch = dist - slack;
					// Restoring tension impulse pulling suspended body upward/inward toward the taut rope!
					Vector3 tension_imp = pull_dir * real_t(stretch * float(rb->get_mass()) * 14.0f * bidirectional_reaction * dt);
					// Also damp excess velocity moving away from anchor.
					float away_v = float(rb->get_linear_velocity().dot(-pull_dir));
					if (away_v > 0.0f) {
						tension_imp += pull_dir * real_t(away_v * float(rb->get_mass()) * 0.45f * bidirectional_reaction);
					}
					rb->apply_central_impulse(tension_imp);
					last_reaction_impulse += tension_imp;
				}
			}
		}

		for (uint32_t ci = 0; ci < dynamic_colliders.size(); ci++) {
			Node3D *body = Object::cast_to<Node3D>(ObjectDB::get_instance(dynamic_colliders[ci].body_id));
			if (!body || !body->is_inside_tree()) {
				continue;
			}
			const Vector3 c_local = to_local(body->get_global_position());
			const float rad = dynamic_colliders[ci].radius;
			Vector3 push_sum;
			int hits = 0;
			for (uint32_t ni = 0; ni < nodes.size(); ni++) {
				if (nodes[ni].pinned) {
					continue;
				}
				Vector3 d = nodes[ni].pos - c_local;
				float dist = float(d.length());
				if (dist < rad) {
					Vector3 n = (dist > 1e-4f) ? (d / real_t(dist)) : Vector3(0, 1, 0);
					float pen = rad - dist;
					nodes[ni].pos += n * real_t(pen);
					push_sum -= n * real_t(pen);
					hits++;
				}
			}
			if (hits > 0 && bidirectional_reaction > 0.0f) {
				Vector3 imp = get_global_transform().basis.xform(push_sum / real_t(dt)) * real_t(bidirectional_reaction * 0.15f);
				last_reaction_impulse += imp;
				if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(body)) {
					rb->apply_central_impulse(imp);
				} else if (CharacterBody3D *cb = Object::cast_to<CharacterBody3D>(body)) {
					cb->set_velocity(cb->get_velocity() + imp * real_t(0.08f));
				}
			}
		}
	}
	_update_mesh();
}

void HybridRope3D::register_dynamic_collider(Node3D *p_body, float p_radius) {
	ERR_FAIL_NULL(p_body);
	dynamic_colliders.push_back({ p_body->get_instance_id(), MAX(0.05f, p_radius) });
}

void HybridRope3D::clear_dynamic_colliders() {
	dynamic_colliders.clear();
}

void HybridRope3D::attach_body_to_node(int p_node_index, Node3D *p_body, float p_slack) {
	ERR_FAIL_NULL(p_body);
	if (nodes.is_empty()) {
		_rebuild_rope();
	}
	int clamped = CLAMP(p_node_index, 0, int(nodes.size()) - 1);
	suspended_bodies.push_back({ clamped, p_body->get_instance_id(), MAX(0.0f, p_slack) });
}

void HybridRope3D::clear_attached_bodies() {
	suspended_bodies.clear();
}

void HybridRope3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (nodes.is_empty()) {
				_rebuild_rope();
			}
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				step_rope(float(get_process_delta_time()));
			}
		} break;
	}
}

Vector3 HybridRope3D::get_node_position(int p_index) const {
	ERR_FAIL_INDEX_V(p_index, int(nodes.size()), Vector3());
	return nodes[uint32_t(p_index)].pos;
}

bool HybridRope3D::has_finite_state() const {
	for (uint32_t i = 0; i < nodes.size(); i++) {
		if (!nodes[i].pos.is_finite()) {
			return false;
		}
	}
	return true;
}

void HybridRope3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_segment_count", "count"), &HybridRope3D::set_segment_count);
	ClassDB::bind_method(D_METHOD("get_segment_count"), &HybridRope3D::get_segment_count);
	ClassDB::bind_method(D_METHOD("set_rope_length", "length"), &HybridRope3D::set_rope_length);
	ClassDB::bind_method(D_METHOD("get_rope_length"), &HybridRope3D::get_rope_length);
	ClassDB::bind_method(D_METHOD("set_start_anchor_path", "path"), &HybridRope3D::set_start_anchor_path);
	ClassDB::bind_method(D_METHOD("get_start_anchor_path"), &HybridRope3D::get_start_anchor_path);
	ClassDB::bind_method(D_METHOD("set_end_anchor_path", "path"), &HybridRope3D::set_end_anchor_path);
	ClassDB::bind_method(D_METHOD("get_end_anchor_path"), &HybridRope3D::get_end_anchor_path);
	ClassDB::bind_method(D_METHOD("register_dynamic_collider", "body", "radius"), &HybridRope3D::register_dynamic_collider, DEFVAL(0.45f));
	ClassDB::bind_method(D_METHOD("clear_dynamic_colliders"), &HybridRope3D::clear_dynamic_colliders);
	ClassDB::bind_method(D_METHOD("attach_body_to_node", "node_index", "body", "slack"), &HybridRope3D::attach_body_to_node, DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("clear_attached_bodies"), &HybridRope3D::clear_attached_bodies);
	ClassDB::bind_method(D_METHOD("set_bidirectional_reaction", "strength"), &HybridRope3D::set_bidirectional_reaction);
	ClassDB::bind_method(D_METHOD("get_bidirectional_reaction"), &HybridRope3D::get_bidirectional_reaction);
	ClassDB::bind_method(D_METHOD("get_last_reaction_impulse"), &HybridRope3D::get_last_reaction_impulse);
	ClassDB::bind_method(D_METHOD("step_rope", "delta"), &HybridRope3D::step_rope);
	ClassDB::bind_method(D_METHOD("get_node_position", "index"), &HybridRope3D::get_node_position);
	ClassDB::bind_method(D_METHOD("get_node_count"), &HybridRope3D::get_node_count);
	ClassDB::bind_method(D_METHOD("has_finite_state"), &HybridRope3D::has_finite_state);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "segment_count", PROPERTY_HINT_RANGE, "2,64,1"), "set_segment_count", "get_segment_count");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rope_length", PROPERTY_HINT_RANGE, "0.5,128.0,0.25,suffix:m"), "set_rope_length", "get_rope_length");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "start_anchor_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_start_anchor_path", "get_start_anchor_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "end_anchor_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_end_anchor_path", "get_end_anchor_path");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bidirectional_reaction", PROPERTY_HINT_RANGE, "0.0,4.0,0.05"), "set_bidirectional_reaction", "get_bidirectional_reaction");
}

#endif // _3D_DISABLED
