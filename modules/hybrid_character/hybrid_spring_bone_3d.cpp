/**************************************************************************/
/*  hybrid_spring_bone_3d.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_spring_bone_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "scene/3d/skeleton_3d.h"
#include "servers/rendering/rendering_server.h"

Skeleton3D *HybridSpringBone3D::_resolve_skeleton() const {
	if (!is_inside_tree()) {
		return nullptr;
	}
	if (!skeleton_path.is_empty()) {
		if (Skeleton3D *s = Object::cast_to<Skeleton3D>(get_node_or_null(skeleton_path))) {
			return s;
		}
	}
	if (Skeleton3D *parent_s = Object::cast_to<Skeleton3D>(get_parent())) {
		return parent_s;
	}
	return nullptr;
}

void HybridSpringBone3D::_rebuild_chain(Skeleton3D *p_skel) {
	joints.clear();
	if (!p_skel || bone_names.is_empty()) {
		return;
	}
	Transform3D skel_xf = p_skel->get_global_transform();
	for (int i = 0; i < bone_names.size(); i++) {
		int idx = p_skel->find_bone(bone_names[i]);
		if (idx < 0) {
			continue;
		}
		ChainJoint j;
		j.bone_idx = idx;
		j.bone_name = bone_names[i];
		Transform3D bone_g = skel_xf * p_skel->get_bone_global_pose(idx);

		// Determine bone length from next bone in chain if available, else default 0.2m.
		Vector3 tip = bone_g.origin + bone_g.basis.xform(Vector3(0, -0.2f, 0));
		if (i + 1 < bone_names.size()) {
			int next_idx = p_skel->find_bone(bone_names[i + 1]);
			if (next_idx >= 0) {
				Transform3D next_g = skel_xf * p_skel->get_bone_global_pose(next_idx);
				Vector3 diff = next_g.origin - bone_g.origin;
				if (diff.length() > real_t(0.005)) {
					j.bone_length = diff.length();
					j.local_axis = bone_g.basis.xform_inv(diff.normalized()).normalized();
					tip = next_g.origin;
				}
			}
		}
		j.current_tip = tip;
		j.prev_tip = tip;
		j.initialized = true;
		joints.push_back(j);
	}
}

Vector3 HybridSpringBone3D::_resolve_collider_world(const NodePath &p_path, const Vector3 &p_offset) const {
	if (!p_path.is_empty() && is_inside_tree()) {
		if (Node3D *n = Object::cast_to<Node3D>(get_node_or_null(p_path))) {
			return n->get_global_transform().xform(p_offset);
		}
	}
	return is_inside_tree() ? get_global_transform().xform(p_offset) : p_offset;
}

Vector3 HybridSpringBone3D::_apply_colliders(const Vector3 &p_tip) const {
	Vector3 out = p_tip;
	for (uint32_t i = 0; i < sphere_colliders.size(); i++) {
		Vector3 c = _resolve_collider_world(sphere_colliders[i].bone_or_node, sphere_colliders[i].offset);
		real_t min_r = real_t(sphere_colliders[i].radius + hit_radius);
		Vector3 d = out - c;
		real_t dist = d.length();
		if (dist < min_r) {
			Vector3 push_dir = (dist > real_t(1e-5)) ? (d / dist) : Vector3(0, 1, 0);
			out = c + push_dir * min_r;
		}
	}
	for (uint32_t i = 0; i < capsule_colliders.size(); i++) {
		Vector3 a = _resolve_collider_world(capsule_colliders[i].bone_or_node, capsule_colliders[i].start_offset);
		Vector3 b = _resolve_collider_world(capsule_colliders[i].bone_or_node, capsule_colliders[i].end_offset);
		Vector3 ab = b - a;
		real_t ab_sq = ab.length_squared();
		real_t t = (ab_sq > real_t(1e-6)) ? CLAMP((out - a).dot(ab) / ab_sq, real_t(0.0), real_t(1.0)) : real_t(0.0);
		Vector3 closest = a + ab * t;
		real_t min_r = real_t(capsule_colliders[i].radius + hit_radius);
		Vector3 d = out - closest;
		real_t dist = d.length();
		if (dist < min_r) {
			Vector3 push_dir = (dist > real_t(1e-5)) ? (d / dist) : Vector3(0, 1, 0);
			out = closest + push_dir * min_r;
		}
	}
	return out;
}

Vector3 HybridSpringBone3D::_sample_wind() const {
	Vector3 w = wind_velocity;
	if (w.length_squared() > real_t(1e-6)) {
		float gust = 0.78f + 0.22f * Math::sin(float(wind_time) * 3.1f) + 0.12f * Math::cos(float(wind_time) * 5.7f);
		w *= real_t(gust * wind_influence);
	}
	// Hard-clamp aerodynamic acceleration to prevent instability even in extreme storms (>50m/s).
	real_t max_w = real_t(35.0);
	if (w.length_squared() > max_w * max_w) {
		w = w.normalized() * max_w;
	}
	return w;
}

void HybridSpringBone3D::step_simulation(float p_delta) {
	if (!enabled || p_delta <= 0.0f) {
		return;
	}
	Skeleton3D *skel = _resolve_skeleton();
	if (!skel) {
		return;
	}
	if (joints.is_empty() && !bone_names.is_empty()) {
		_rebuild_chain(skel);
	}
	if (joints.is_empty()) {
		return;
	}

	float clamped_dt = CLAMP(p_delta, 0.0005f, 0.05f);
	float sub_dt = clamped_dt / float(substeps);
	wind_time += double(clamped_dt);

	Transform3D skel_xf = skel->get_global_transform();
	Transform3D skel_inv = skel_xf.affine_inverse();
	Vector3 wind_f = _sample_wind();
	Vector3 grav_f = gravity_direction * real_t(gravity_power * 9.81f);

	for (int step = 0; step < substeps; step++) {
		for (uint32_t i = 0; i < joints.size(); i++) {
			ChainJoint &j = joints[i];
			if (j.bone_idx < 0 || j.bone_idx >= skel->get_bone_count()) {
				continue;
			}
			Transform3D bone_g = skel_xf * skel->get_bone_global_pose(j.bone_idx);
			Vector3 head = bone_g.origin;
			Vector3 rest_dir = bone_g.basis.xform(j.local_axis);
			if (!rest_dir.is_finite() || rest_dir.length_squared() < real_t(1e-6)) {
				rest_dir = Vector3(0, -1, 0);
			} else {
				rest_dir.normalize();
			}
			Vector3 rest_tip = head + rest_dir * j.bone_length;

			if (!j.initialized || !j.current_tip.is_finite() || !j.prev_tip.is_finite()) {
				j.current_tip = rest_tip;
				j.prev_tip = rest_tip;
				j.initialized = true;
			}

			// Stable Verlet integration with velocity damping & spring stiffness toward rest pose.
			Vector3 vel = (j.current_tip - j.prev_tip) * real_t(1.0f - drag);
			real_t max_step = real_t(0.5);
			if (vel.length_squared() > max_step * max_step) {
				vel = vel.normalized() * max_step;
			}
			Vector3 spring_force = (rest_tip - j.current_tip) * real_t(stiffness * 18.0f);
			Vector3 accel = spring_force + grav_f + wind_f;
			Vector3 next_tip = j.current_tip + vel + accel * real_t(sub_dt * sub_dt);

			// Collider push-out & strict bone-length projection.
			next_tip = _apply_colliders(next_tip);
			Vector3 dir = next_tip - head;
			if (!dir.is_finite() || dir.length_squared() < real_t(1e-8)) {
				dir = rest_dir;
			} else {
				dir.normalize();
			}
			next_tip = head + dir * j.bone_length;

			j.prev_tip = j.current_tip;
			j.current_tip = next_tip;

			// Apply resulting world-space orientation back to Skeleton3D bone pose.
			Quaternion delta_q(rest_dir, dir);
			if (delta_q.is_finite()) {
				Transform3D new_g = bone_g;
				new_g.basis = Basis(delta_q) * bone_g.basis;
				new_g.basis.orthonormalize();
				Transform3D skel_local = skel_inv * new_g;
				skel->set_bone_global_pose(j.bone_idx, skel_local);
			}
		}
	}
}

void HybridSpringBone3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (Skeleton3D *s = _resolve_skeleton()) {
				_rebuild_chain(s);
			}
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (enabled && !managed_by_batch && !Engine::get_singleton()->is_editor_hint()) {
				step_simulation(float(get_process_delta_time()));
			}
		} break;
	}
}

void HybridSpringBone3D::set_skeleton_path(const NodePath &p_path) {
	skeleton_path = p_path;
	if (is_inside_tree()) {
		_rebuild_chain(_resolve_skeleton());
	}
}

void HybridSpringBone3D::set_bone_names(const PackedStringArray &p_names) {
	bone_names = p_names;
	if (is_inside_tree()) {
		_rebuild_chain(_resolve_skeleton());
	}
}

void HybridSpringBone3D::add_sphere_collider(const NodePath &p_target, const Vector3 &p_offset, float p_radius) {
	sphere_colliders.push_back({ p_target, p_offset, MAX(0.01f, p_radius) });
}

void HybridSpringBone3D::add_capsule_collider(const NodePath &p_target, const Vector3 &p_start, const Vector3 &p_end, float p_radius) {
	capsule_colliders.push_back({ p_target, p_start, p_end, MAX(0.01f, p_radius) });
}

void HybridSpringBone3D::clear_colliders() {
	sphere_colliders.clear();
	capsule_colliders.clear();
}

void HybridSpringBone3D::reset_simulation() {
	_rebuild_chain(_resolve_skeleton());
}

Vector3 HybridSpringBone3D::get_joint_tip_position(int p_index) const {
	ERR_FAIL_INDEX_V(p_index, int(joints.size()), Vector3());
	return joints[uint32_t(p_index)].current_tip;
}

bool HybridSpringBone3D::has_finite_state() const {
	for (uint32_t i = 0; i < joints.size(); i++) {
		if (!joints[i].current_tip.is_finite() || !joints[i].prev_tip.is_finite()) {
			return false;
		}
	}
	return true;
}

void HybridSpringBone3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridSpringBone3D::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridSpringBone3D::is_enabled);
	ClassDB::bind_method(D_METHOD("set_skeleton_path", "path"), &HybridSpringBone3D::set_skeleton_path);
	ClassDB::bind_method(D_METHOD("get_skeleton_path"), &HybridSpringBone3D::get_skeleton_path);
	ClassDB::bind_method(D_METHOD("set_bone_names", "names"), &HybridSpringBone3D::set_bone_names);
	ClassDB::bind_method(D_METHOD("get_bone_names"), &HybridSpringBone3D::get_bone_names);
	ClassDB::bind_method(D_METHOD("set_stiffness", "stiffness"), &HybridSpringBone3D::set_stiffness);
	ClassDB::bind_method(D_METHOD("get_stiffness"), &HybridSpringBone3D::get_stiffness);
	ClassDB::bind_method(D_METHOD("set_drag", "drag"), &HybridSpringBone3D::set_drag);
	ClassDB::bind_method(D_METHOD("get_drag"), &HybridSpringBone3D::get_drag);
	ClassDB::bind_method(D_METHOD("set_gravity_power", "power"), &HybridSpringBone3D::set_gravity_power);
	ClassDB::bind_method(D_METHOD("get_gravity_power"), &HybridSpringBone3D::get_gravity_power);
	ClassDB::bind_method(D_METHOD("set_gravity_direction", "direction"), &HybridSpringBone3D::set_gravity_direction);
	ClassDB::bind_method(D_METHOD("get_gravity_direction"), &HybridSpringBone3D::get_gravity_direction);
	ClassDB::bind_method(D_METHOD("set_hit_radius", "radius"), &HybridSpringBone3D::set_hit_radius);
	ClassDB::bind_method(D_METHOD("get_hit_radius"), &HybridSpringBone3D::get_hit_radius);
	ClassDB::bind_method(D_METHOD("set_wind_influence", "influence"), &HybridSpringBone3D::set_wind_influence);
	ClassDB::bind_method(D_METHOD("get_wind_influence"), &HybridSpringBone3D::get_wind_influence);
	ClassDB::bind_method(D_METHOD("set_wind_velocity", "velocity"), &HybridSpringBone3D::set_wind_velocity);
	ClassDB::bind_method(D_METHOD("get_wind_velocity"), &HybridSpringBone3D::get_wind_velocity);
	ClassDB::bind_method(D_METHOD("set_substeps", "substeps"), &HybridSpringBone3D::set_substeps);
	ClassDB::bind_method(D_METHOD("get_substeps"), &HybridSpringBone3D::get_substeps);

	ClassDB::bind_method(D_METHOD("add_sphere_collider", "target", "offset", "radius"), &HybridSpringBone3D::add_sphere_collider);
	ClassDB::bind_method(D_METHOD("add_capsule_collider", "target", "start_offset", "end_offset", "radius"), &HybridSpringBone3D::add_capsule_collider);
	ClassDB::bind_method(D_METHOD("clear_colliders"), &HybridSpringBone3D::clear_colliders);
	ClassDB::bind_method(D_METHOD("reset_simulation"), &HybridSpringBone3D::reset_simulation);
	ClassDB::bind_method(D_METHOD("step_simulation", "delta"), &HybridSpringBone3D::step_simulation);
	ClassDB::bind_method(D_METHOD("get_joint_count"), &HybridSpringBone3D::get_joint_count);
	ClassDB::bind_method(D_METHOD("get_joint_tip_position", "index"), &HybridSpringBone3D::get_joint_tip_position);
	ClassDB::bind_method(D_METHOD("has_finite_state"), &HybridSpringBone3D::has_finite_state);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "skeleton_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Skeleton3D"), "set_skeleton_path", "get_skeleton_path");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "bone_names"), "set_bone_names", "get_bone_names");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "stiffness", PROPERTY_HINT_RANGE, "0.01,20.0,0.05"), "set_stiffness", "get_stiffness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "drag", PROPERTY_HINT_RANGE, "0.01,0.99,0.01"), "set_drag", "get_drag");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "gravity_power", PROPERTY_HINT_RANGE, "0.0,20.0,0.05"), "set_gravity_power", "get_gravity_power");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "gravity_direction"), "set_gravity_direction", "get_gravity_direction");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hit_radius", PROPERTY_HINT_RANGE, "0.005,1.0,0.005"), "set_hit_radius", "get_hit_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wind_influence", PROPERTY_HINT_RANGE, "0.0,5.0,0.05"), "set_wind_influence", "get_wind_influence");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "wind_velocity"), "set_wind_velocity", "get_wind_velocity");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "substeps", PROPERTY_HINT_RANGE, "1,8,1"), "set_substeps", "get_substeps");
}

// ============================================================================
// T034: HybridSpringBoneManager (SoA SIMD-Friendly Parallel Batch Simulator)
// ============================================================================

void HybridSpringBoneManager::_step_chain_task(void *p_userdata, uint32_t p_chain_index) {
	ParallelJobCtx *ctx = static_cast<ParallelJobCtx *>(p_userdata);
	const ChainSpan &sp = (*ctx->spans)[int(p_chain_index)];
	SoABuffers &b = *ctx->soa;

	const int start = sp.offset;
	const int end = start + sp.count;
	const int substeps = CLAMP(sp.substeps, 1, 8);
	const float sub_dt = CLAMP(ctx->dt, 0.0005f, 0.05f) / float(substeps);
	const float sub_dt2 = sub_dt * sub_dt;
	const float vel_keep = 1.0f - CLAMP(sp.drag, 0.01f, 0.99f);
	const float stiff_k = sp.stiffness * 18.0f;
	const float gx = float(sp.gravity_f.x) + float(sp.wind_f.x);
	const float gy = float(sp.gravity_f.y) + float(sp.wind_f.y);
	const float gz = float(sp.gravity_f.z) + float(sp.wind_f.z);

	float *cx = b.cur_x.ptrw();
	float *cy = b.cur_y.ptrw();
	float *cz = b.cur_z.ptrw();
	float *px = b.prev_x.ptrw();
	float *py = b.prev_y.ptrw();
	float *pz = b.prev_z.ptrw();
	float *hx = b.head_x.ptrw();
	float *hy = b.head_y.ptrw();
	float *hz = b.head_z.ptrw();
	const float *rx = b.rest_x.ptr();
	const float *ry = b.rest_y.ptr();
	const float *rz = b.rest_z.ptr();
	const float *blen = b.bone_len.ptr();

	for (int step = 0; step < substeps; step++) {
		for (int i = start; i < end; i++) {
			if (i > start && !sp.node_id.is_valid()) {
				// Chain continuity for synthetic SoA chains.
				hx[i] = cx[i - 1];
				hy[i] = cy[i - 1];
				hz[i] = cz[i - 1];
			}
			const float len = blen[i];
			const float rtx = hx[i] + rx[i] * len;
			const float rty = hy[i] + ry[i] * len;
			const float rtz = hz[i] + rz[i] * len;

			float vx = (cx[i] - px[i]) * vel_keep;
			float vy = (cy[i] - py[i]) * vel_keep;
			float vz = (cz[i] - pz[i]) * vel_keep;
			const float v2 = vx * vx + vy * vy + vz * vz;
			if (v2 > 0.25f) {
				const float s = 0.5f / Math::sqrt(v2);
				vx *= s;
				vy *= s;
				vz *= s;
			}

			const float ax = (rtx - cx[i]) * stiff_k + gx;
			const float ay = (rty - cy[i]) * stiff_k + gy;
			const float az = (rtz - cz[i]) * stiff_k + gz;

			float nx = cx[i] + vx + ax * sub_dt2;
			float ny = cy[i] + vy + ay * sub_dt2;
			float nz = cz[i] + vz + az * sub_dt2;

			float dx = nx - hx[i];
			float dy = ny - hy[i];
			float dz = nz - hz[i];
			float d2 = dx * dx + dy * dy + dz * dz;
			if (!Math::is_finite(d2) || d2 < 1e-8f) {
				dx = rx[i];
				dy = ry[i];
				dz = rz[i];
			} else {
				const float inv_d = 1.0f / Math::sqrt(d2);
				dx *= inv_d;
				dy *= inv_d;
				dz *= inv_d;
			}

			px[i] = cx[i];
			py[i] = cy[i];
			pz[i] = cz[i];
			cx[i] = hx[i] + dx * len;
			cy[i] = hy[i] + dy * len;
			cz[i] = hz[i] + dz * len;
		}
	}
}

void HybridSpringBoneManager::register_spring_bone(HybridSpringBone3D *p_bone) {
	ERR_FAIL_NULL(p_bone);
	ObjectID id = p_bone->get_instance_id();
	if (!registered_nodes.has(id)) {
		registered_nodes.push_back(id);
		p_bone->set_managed_by_batch(true);
	}
}

void HybridSpringBoneManager::unregister_spring_bone(HybridSpringBone3D *p_bone) {
	if (!p_bone) {
		return;
	}
	p_bone->set_managed_by_batch(false);
	registered_nodes.erase(p_bone->get_instance_id());
}

int HybridSpringBoneManager::collect_from_tree(Node *p_root) {
	ERR_FAIL_NULL_V(p_root, 0);
	int before = registered_nodes.size();
	Vector<Node *> stack;
	stack.push_back(p_root);
	while (!stack.is_empty()) {
		Node *n = stack[stack.size() - 1];
		stack.resize(stack.size() - 1);
		if (HybridSpringBone3D *sb = Object::cast_to<HybridSpringBone3D>(n)) {
			register_spring_bone(sb);
		}
		for (int i = 0; i < n->get_child_count(); i++) {
			stack.push_back(n->get_child(i));
		}
	}
	return registered_nodes.size() - before;
}

int HybridSpringBoneManager::add_synthetic_chain(int p_joint_count, const Vector3 &p_root_pos, float p_bone_len, const Vector3 &p_wind) {
	const int jc = CLAMP(p_joint_count, 1, 32);
	const float len = CLAMP(p_bone_len, 0.02f, 2.0f);
	ChainSpan sp;
	sp.node_id = ObjectID();
	sp.offset = soa.bone_len.size();
	sp.count = jc;
	sp.wind_f = p_wind;
	spans.push_back(sp);

	for (int i = 0; i < jc; i++) {
		float hy = float(p_root_pos.y) - float(i) * len;
		float ty = hy - len;
		soa.head_x.push_back(float(p_root_pos.x));
		soa.head_y.push_back(hy);
		soa.head_z.push_back(float(p_root_pos.z));
		soa.cur_x.push_back(float(p_root_pos.x));
		soa.cur_y.push_back(ty);
		soa.cur_z.push_back(float(p_root_pos.z));
		soa.prev_x.push_back(float(p_root_pos.x));
		soa.prev_y.push_back(ty);
		soa.prev_z.push_back(float(p_root_pos.z));
		soa.rest_x.push_back(0.0f);
		soa.rest_y.push_back(-1.0f);
		soa.rest_z.push_back(0.0f);
		soa.bone_len.push_back(len);
	}
	synthetic_chain_count++;
	return spans.size() - 1;
}

void HybridSpringBoneManager::clear_chains() {
	for (int i = 0; i < registered_nodes.size(); i++) {
		if (HybridSpringBone3D *sb = Object::cast_to<HybridSpringBone3D>(ObjectDB::get_instance(registered_nodes[i]))) {
			sb->set_managed_by_batch(false);
		}
	}
	registered_nodes.clear();
	spans.clear();
	soa.cur_x.clear();
	soa.cur_y.clear();
	soa.cur_z.clear();
	soa.prev_x.clear();
	soa.prev_y.clear();
	soa.prev_z.clear();
	soa.head_x.clear();
	soa.head_y.clear();
	soa.head_z.clear();
	soa.rest_x.clear();
	soa.rest_y.clear();
	soa.rest_z.clear();
	soa.bone_len.clear();
	synthetic_chain_count = 0;
}

void HybridSpringBoneManager::_sync_registered_nodes_in() {
	if (registered_nodes.is_empty()) {
		return;
	}
	// Strip previous node-backed spans while preserving synthetic spans at the front.
	int synth_joints = 0;
	int synth_spans = 0;
	for (int i = 0; i < spans.size(); i++) {
		if (!spans[i].node_id.is_valid()) {
			synth_spans++;
			synth_joints += spans[i].count;
		} else {
			break;
		}
	}
	spans.resize(synth_spans);
	soa.cur_x.resize(synth_joints);
	soa.cur_y.resize(synth_joints);
	soa.cur_z.resize(synth_joints);
	soa.prev_x.resize(synth_joints);
	soa.prev_y.resize(synth_joints);
	soa.prev_z.resize(synth_joints);
	soa.head_x.resize(synth_joints);
	soa.head_y.resize(synth_joints);
	soa.head_z.resize(synth_joints);
	soa.rest_x.resize(synth_joints);
	soa.rest_y.resize(synth_joints);
	soa.rest_z.resize(synth_joints);
	soa.bone_len.resize(synth_joints);

	for (int ni = 0; ni < registered_nodes.size(); ni++) {
		HybridSpringBone3D *sb = Object::cast_to<HybridSpringBone3D>(ObjectDB::get_instance(registered_nodes[ni]));
		if (!sb || !sb->is_enabled() || !sb->is_inside_tree()) {
			continue;
		}
		Skeleton3D *skel = sb->_resolve_skeleton();
		if (!skel) {
			continue;
		}
		if (sb->joints.is_empty() && !sb->bone_names.is_empty()) {
			sb->_rebuild_chain(skel);
		}
		if (sb->joints.is_empty()) {
			continue;
		}
		Transform3D skel_xf = skel->get_global_transform();
		ChainSpan sp;
		sp.node_id = registered_nodes[ni];
		sp.offset = soa.bone_len.size();
		sp.count = int(sb->joints.size());
		sp.stiffness = sb->stiffness;
		sp.drag = sb->drag;
		sp.gravity_f = sb->gravity_direction * real_t(sb->gravity_power * 9.81f);
		sp.wind_f = sb->_sample_wind();
		sp.substeps = sb->substeps;
		spans.push_back(sp);

		for (uint32_t ji = 0; ji < sb->joints.size(); ji++) {
			const HybridSpringBone3D::ChainJoint &j = sb->joints[ji];
			Transform3D bone_g = skel_xf * skel->get_bone_global_pose(j.bone_idx);
			Vector3 rest_dir = bone_g.basis.xform(j.local_axis);
			if (!rest_dir.is_finite() || rest_dir.length_squared() < real_t(1e-6)) {
				rest_dir = Vector3(0, -1, 0);
			} else {
				rest_dir.normalize();
			}
			soa.head_x.push_back(float(bone_g.origin.x));
			soa.head_y.push_back(float(bone_g.origin.y));
			soa.head_z.push_back(float(bone_g.origin.z));
			soa.cur_x.push_back(float(j.current_tip.x));
			soa.cur_y.push_back(float(j.current_tip.y));
			soa.cur_z.push_back(float(j.current_tip.z));
			soa.prev_x.push_back(float(j.prev_tip.x));
			soa.prev_y.push_back(float(j.prev_tip.y));
			soa.prev_z.push_back(float(j.prev_tip.z));
			soa.rest_x.push_back(float(rest_dir.x));
			soa.rest_y.push_back(float(rest_dir.y));
			soa.rest_z.push_back(float(rest_dir.z));
			soa.bone_len.push_back(float(j.bone_length));
		}
	}
}

void HybridSpringBoneManager::_sync_registered_nodes_out() {
	for (int si = 0; si < spans.size(); si++) {
		const ChainSpan &sp = spans[si];
		if (!sp.node_id.is_valid()) {
			continue;
		}
		HybridSpringBone3D *sb = Object::cast_to<HybridSpringBone3D>(ObjectDB::get_instance(sp.node_id));
		if (!sb || !sb->is_inside_tree()) {
			continue;
		}
		Skeleton3D *skel = sb->_resolve_skeleton();
		if (!skel) {
			continue;
		}
		Transform3D skel_xf = skel->get_global_transform();
		Transform3D skel_inv = skel_xf.affine_inverse();
		for (int k = 0; k < sp.count && k < int(sb->joints.size()); k++) {
			int idx = sp.offset + k;
			HybridSpringBone3D::ChainJoint &j = sb->joints[uint32_t(k)];
			j.prev_tip = Vector3(soa.prev_x[idx], soa.prev_y[idx], soa.prev_z[idx]);
			j.current_tip = sb->_apply_colliders(Vector3(soa.cur_x[idx], soa.cur_y[idx], soa.cur_z[idx]));

			Transform3D bone_g = skel_xf * skel->get_bone_global_pose(j.bone_idx);
			Vector3 rest_dir(soa.rest_x[idx], soa.rest_y[idx], soa.rest_z[idx]);
			Vector3 dir = (j.current_tip - bone_g.origin);
			if (dir.length_squared() > real_t(1e-8)) {
				dir.normalize();
				Quaternion dq(rest_dir, dir);
				if (dq.is_finite()) {
					Transform3D new_g = bone_g;
					new_g.basis = Basis(dq) * bone_g.basis;
					new_g.basis.orthonormalize();
					skel->set_bone_global_pose(j.bone_idx, skel_inv * new_g);
				}
			}
		}
	}
}

void HybridSpringBoneManager::step_all_chains(float p_delta) {
	if (!enabled || p_delta <= 0.0f) {
		return;
	}
	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;
	_sync_registered_nodes_in();
	if (spans.is_empty()) {
		last_step_ms = 0.0;
		return;
	}

	ParallelJobCtx ctx;
	ctx.soa = &soa;
	ctx.spans = &spans;
	ctx.dt = p_delta;

	if (multithreaded && spans.size() >= 4 && WorkerThreadPool::get_singleton()) {
		WorkerThreadPool::GroupID gid = WorkerThreadPool::get_singleton()->add_native_group_task(
				&HybridSpringBoneManager::_step_chain_task, &ctx, spans.size(), -1, true, "HybridSpringBoneBatch");
		WorkerThreadPool::get_singleton()->wait_for_group_task_completion(gid);
	} else {
		for (int i = 0; i < spans.size(); i++) {
			_step_chain_task(&ctx, uint32_t(i));
		}
	}

	_sync_registered_nodes_out();
	if (Time::get_singleton()) {
		last_step_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
	}
}

bool HybridSpringBoneManager::has_all_finite_states() const {
	for (int i = 0; i < soa.cur_x.size(); i++) {
		if (!Math::is_finite(soa.cur_x[i]) || !Math::is_finite(soa.cur_y[i]) || !Math::is_finite(soa.cur_z[i])) {
			return false;
		}
	}
	return true;
}

Dictionary HybridSpringBoneManager::get_stats() const {
	Dictionary d;
	d["chain_count"] = spans.size();
	d["registered_node_chains"] = registered_nodes.size();
	d["synthetic_chains"] = synthetic_chain_count;
	d["total_joints"] = soa.bone_len.size();
	d["multithreaded"] = multithreaded;
	d["all_finite"] = has_all_finite_states();
	d["last_step_ms"] = last_step_ms;
	return d;
}

void HybridSpringBoneManager::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			set_process(true);
		} break;
		case NOTIFICATION_PROCESS: {
			if (enabled && !Engine::get_singleton()->is_editor_hint()) {
				step_all_chains(float(get_process_delta_time()));
			}
		} break;
	}
}

void HybridSpringBoneManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridSpringBoneManager::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridSpringBoneManager::is_enabled);
	ClassDB::bind_method(D_METHOD("set_multithreaded", "multithreaded"), &HybridSpringBoneManager::set_multithreaded);
	ClassDB::bind_method(D_METHOD("is_multithreaded"), &HybridSpringBoneManager::is_multithreaded);
	ClassDB::bind_method(D_METHOD("register_spring_bone", "spring_bone"), &HybridSpringBoneManager::register_spring_bone);
	ClassDB::bind_method(D_METHOD("unregister_spring_bone", "spring_bone"), &HybridSpringBoneManager::unregister_spring_bone);
	ClassDB::bind_method(D_METHOD("collect_from_tree", "root"), &HybridSpringBoneManager::collect_from_tree);
	ClassDB::bind_method(D_METHOD("add_synthetic_chain", "joint_count", "root_pos", "bone_len", "wind"), &HybridSpringBoneManager::add_synthetic_chain, DEFVAL(8), DEFVAL(Vector3()), DEFVAL(0.18f), DEFVAL(Vector3(3.0f, 0.0f, 1.0f)));
	ClassDB::bind_method(D_METHOD("clear_chains"), &HybridSpringBoneManager::clear_chains);
	ClassDB::bind_method(D_METHOD("step_all_chains", "delta"), &HybridSpringBoneManager::step_all_chains);
	ClassDB::bind_method(D_METHOD("has_all_finite_states"), &HybridSpringBoneManager::has_all_finite_states);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridSpringBoneManager::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "multithreaded"), "set_multithreaded", "is_multithreaded");
}

#endif // _3D_DISABLED
