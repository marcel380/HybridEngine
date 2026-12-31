/**************************************************************************/
/*  hybrid_jolt_systems.cpp                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_jolt_systems.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/rigid_body_3d.h"
#include "scene/resources/3d/concave_polygon_shape_3d.h"
#include "scene/resources/3d/height_map_shape_3d.h"

// ============================================================================
// T036: HybridAsyncCollisionBuilder
// ============================================================================

HybridAsyncCollisionBuilder::~HybridAsyncCollisionBuilder() {
	Vector<BuildJob *> to_delete;
	{
		MutexLock guard(lock);
		for (const KeyValue<int, BuildJob *> &E : jobs) {
			to_delete.push_back(E.value);
		}
		jobs.clear();
	}
	for (int i = 0; i < to_delete.size(); i++) {
		BuildJob *j = to_delete[i];
		if (j->task_id != WorkerThreadPool::INVALID_TASK_ID && WorkerThreadPool::get_singleton()) {
			WorkerThreadPool::get_singleton()->wait_for_task_completion(j->task_id);
			j->task_id = WorkerThreadPool::INVALID_TASK_ID;
		}
		memdelete(j);
	}
}

void HybridAsyncCollisionBuilder::_heightmap_worker(void *p_userdata) {
	BuildJob *job = static_cast<BuildJob *>(p_userdata);
	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;
	if (job->src_image.is_valid() && !job->src_image->is_empty()) {
		const int w = job->src_image->get_width();
		const int h = job->src_image->get_height();
		job->map_w = w;
		job->map_d = h;
		job->height_data.resize(w * h);
		for (int z = 0; z < h; z++) {
			const int row = z * w;
			for (int x = 0; x < w; x++) {
				float val = job->src_image->get_pixel(x, z).r * job->height_scale + job->height_offset;
				job->height_data.set(row + x, Math::is_finite(val) ? val : 0.0f);
			}
		}
	}
	if (Time::get_singleton()) {
		job->build_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
	}
	job->worker_done = true;
}

void HybridAsyncCollisionBuilder::_concave_worker(void *p_userdata) {
	BuildJob *job = static_cast<BuildJob *>(p_userdata);
	const uint64_t t0 = Time::get_singleton() ? Time::get_singleton()->get_ticks_usec() : 0;
	const int count = (job->raw_faces.size() / 3) * 3;
	PackedVector3Array valid;
	for (int i = 0; i < count; i += 3) {
		const Vector3 &a = job->raw_faces[i];
		const Vector3 &b = job->raw_faces[i + 1];
		const Vector3 &c = job->raw_faces[i + 2];
		if (!a.is_finite() || !b.is_finite() || !c.is_finite()) {
			continue;
		}
		// Skip degenerate zero-area triangles to keep Jolt BVH spotless.
		if ((b - a).cross(c - a).length_squared() > real_t(1e-10)) {
			valid.push_back(a);
			valid.push_back(b);
			valid.push_back(c);
		}
	}
	job->clean_faces = valid;
	if (Time::get_singleton()) {
		job->build_ms = double(Time::get_singleton()->get_ticks_usec() - t0) / 1000.0;
	}
	job->worker_done = true;
}

int HybridAsyncCollisionBuilder::build_heightmap_async(const Ref<Image> &p_heightmap, float p_height_scale, float p_height_offset, CollisionShape3D *p_target_collider) {
	ERR_FAIL_COND_V(p_heightmap.is_null() || p_heightmap->is_empty(), 0);
	BuildJob *job = memnew(BuildJob);
	job->is_heightmap = true;
	job->src_image = p_heightmap->duplicate();
	job->height_scale = p_height_scale;
	job->height_offset = p_height_offset;
	job->target_collider_id = p_target_collider ? p_target_collider->get_instance_id() : ObjectID();

	int req_id = 0;
	{
		MutexLock guard(lock);
		req_id = next_request_id++;
		job->request_id = req_id;
		jobs[req_id] = job;
	}

	if (WorkerThreadPool::get_singleton()) {
		job->task_id = WorkerThreadPool::get_singleton()->add_native_task(&HybridAsyncCollisionBuilder::_heightmap_worker, job, true, "HybridAsyncHeightMap");
	} else {
		_heightmap_worker(job);
	}
	return req_id;
}

int HybridAsyncCollisionBuilder::build_concave_async(const Ref<Mesh> &p_mesh, CollisionShape3D *p_target_collider) {
	ERR_FAIL_COND_V(p_mesh.is_null(), 0);
	BuildJob *job = memnew(BuildJob);
	job->is_heightmap = false;
	Vector<Face3> faces = p_mesh->get_faces();
	job->raw_faces.resize(faces.size() * 3);
	for (int fi = 0; fi < faces.size(); fi++) {
		job->raw_faces.set(fi * 3 + 0, faces[fi].vertex[0]);
		job->raw_faces.set(fi * 3 + 1, faces[fi].vertex[1]);
		job->raw_faces.set(fi * 3 + 2, faces[fi].vertex[2]);
	}
	job->target_collider_id = p_target_collider ? p_target_collider->get_instance_id() : ObjectID();

	int req_id = 0;
	{
		MutexLock guard(lock);
		req_id = next_request_id++;
		job->request_id = req_id;
		jobs[req_id] = job;
	}

	if (WorkerThreadPool::get_singleton()) {
		job->task_id = WorkerThreadPool::get_singleton()->add_native_task(&HybridAsyncCollisionBuilder::_concave_worker, job, true, "HybridAsyncConcave");
	} else {
		_concave_worker(job);
	}
	return req_id;
}

int HybridAsyncCollisionBuilder::poll_completed(int p_max_per_frame) {
	const int limit = MAX(1, p_max_per_frame);
	int delivered_now = 0;
	Vector<BuildJob *> ready_jobs;
	{
		MutexLock guard(lock);
		for (const KeyValue<int, BuildJob *> &E : jobs) {
			if (E.value->worker_done && !E.value->delivered) {
				ready_jobs.push_back(E.value);
				if (ready_jobs.size() >= limit) {
					break;
				}
			}
		}
	}

	for (int i = 0; i < ready_jobs.size(); i++) {
		BuildJob *j = ready_jobs[i];
		if (j->task_id != WorkerThreadPool::INVALID_TASK_ID && WorkerThreadPool::get_singleton()) {
			WorkerThreadPool::get_singleton()->wait_for_task_completion(j->task_id);
			j->task_id = WorkerThreadPool::INVALID_TASK_ID;
		}
		if (j->is_heightmap) {
			Ref<HeightMapShape3D> hm;
			hm.instantiate();
			hm->set_map_width(j->map_w);
			hm->set_map_depth(j->map_d);
			hm->set_map_data(j->height_data);
			j->built_shape = hm;
		} else {
			Ref<ConcavePolygonShape3D> cp;
			cp.instantiate();
			cp->set_faces(j->clean_faces);
			j->built_shape = cp;
		}
		if (j->target_collider_id.is_valid()) {
			if (CollisionShape3D *cs = Object::cast_to<CollisionShape3D>(ObjectDB::get_instance(j->target_collider_id))) {
				cs->set_shape(j->built_shape);
			}
		}
		j->delivered = true;
		last_build_ms = j->build_ms;
		total_completed++;
		delivered_now++;
		emit_signal(SNAME("shape_ready"), j->request_id, j->built_shape);
	}
	return delivered_now;
}

Ref<Shape3D> HybridAsyncCollisionBuilder::wait_for_shape(int p_request_id) {
	BuildJob *j = nullptr;
	{
		MutexLock guard(lock);
		if (!jobs.has(p_request_id)) {
			return Ref<Shape3D>();
		}
		j = jobs[p_request_id];
	}
	if (j->task_id != WorkerThreadPool::INVALID_TASK_ID && WorkerThreadPool::get_singleton()) {
		WorkerThreadPool::get_singleton()->wait_for_task_completion(j->task_id);
		j->task_id = WorkerThreadPool::INVALID_TASK_ID;
	}
	if (!j->delivered) {
		poll_completed(64);
	}
	return j->built_shape;
}

bool HybridAsyncCollisionBuilder::is_ready(int p_request_id) {
	MutexLock guard(lock);
	if (!jobs.has(p_request_id)) {
		return false;
	}
	return jobs[p_request_id]->worker_done;
}

Dictionary HybridAsyncCollisionBuilder::get_stats() {
	MutexLock guard(lock);
	int pending = 0;
	for (const KeyValue<int, BuildJob *> &E : jobs) {
		if (!E.value->delivered) {
			pending++;
		}
	}
	Dictionary d;
	d["pending_jobs"] = pending;
	d["total_completed"] = total_completed;
	d["last_build_ms"] = last_build_ms;
	return d;
}

void HybridAsyncCollisionBuilder::clear_completed() {
	MutexLock guard(lock);
	Vector<int> done_ids;
	for (const KeyValue<int, BuildJob *> &E : jobs) {
		if (E.value->delivered) {
			done_ids.push_back(E.key);
		}
	}
	for (int i = 0; i < done_ids.size(); i++) {
		BuildJob *j = jobs[done_ids[i]];
		jobs.erase(done_ids[i]);
		memdelete(j);
	}
}

void HybridAsyncCollisionBuilder::_bind_methods() {
	ClassDB::bind_method(D_METHOD("build_heightmap_async", "heightmap", "height_scale", "height_offset", "target_collider"), &HybridAsyncCollisionBuilder::build_heightmap_async, DEFVAL(1.0f), DEFVAL(0.0f), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("build_concave_async", "mesh", "target_collider"), &HybridAsyncCollisionBuilder::build_concave_async, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("poll_completed", "max_per_frame"), &HybridAsyncCollisionBuilder::poll_completed, DEFVAL(2));
	ClassDB::bind_method(D_METHOD("wait_for_shape", "request_id"), &HybridAsyncCollisionBuilder::wait_for_shape);
	ClassDB::bind_method(D_METHOD("is_ready", "request_id"), &HybridAsyncCollisionBuilder::is_ready);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridAsyncCollisionBuilder::get_stats);
	ClassDB::bind_method(D_METHOD("clear_completed"), &HybridAsyncCollisionBuilder::clear_completed);

	ADD_SIGNAL(MethodInfo("shape_ready", PropertyInfo(Variant::INT, "request_id"), PropertyInfo(Variant::OBJECT, "shape", PROPERTY_HINT_RESOURCE_TYPE, "Shape3D")));
}

// ============================================================================
// T037: HybridPhysicsIslandManager
// ============================================================================

Vector2i HybridPhysicsIslandManager::_world_to_cell(const Vector3 &p_pos) const {
	return Vector2i(int(Math::floor(float(p_pos.x) / cell_size)), int(Math::floor(float(p_pos.z) / cell_size)));
}

void HybridPhysicsIslandManager::register_body(RigidBody3D *p_body) {
	ERR_FAIL_NULL(p_body);
	TrackedBody tb;
	tb.body_id = p_body->get_instance_id();
	tb.saved_transform = p_body->is_inside_tree() ? p_body->get_global_transform() : p_body->get_transform();
	tb.cell = _world_to_cell(tb.saved_transform.origin);
	tb.orig_freeze = p_body->is_freeze_enabled();
	bodies[tb.body_id] = tb;
}

void HybridPhysicsIslandManager::unregister_body(RigidBody3D *p_body) {
	if (p_body) {
		bodies.erase(p_body->get_instance_id());
	}
}

void HybridPhysicsIslandManager::clear_bodies() {
	bodies.clear();
}

Dictionary HybridPhysicsIslandManager::update_active_origin(const Vector3 &p_world_pos) {
	active_origin_cell = _world_to_cell(p_world_pos);
	origin_initialized = true;

	int hibernated_now = 0;
	int woken_now = 0;
	Vector<ObjectID> dead;

	for (KeyValue<ObjectID, TrackedBody> &E : bodies) {
		RigidBody3D *rb = Object::cast_to<RigidBody3D>(ObjectDB::get_instance(E.key));
		if (!rb || !rb->is_inside_tree()) {
			dead.push_back(E.key);
			continue;
		}
		TrackedBody &tb = E.value;
		if (!tb.hibernated) {
			tb.cell = _world_to_cell(rb->get_global_position());
		}
		int dist_cells = MAX(Math::abs(tb.cell.x - active_origin_cell.x), Math::abs(tb.cell.y - active_origin_cell.y));
		bool should_hibernate = dist_cells > active_radius_cells;

		if (should_hibernate && !tb.hibernated) {
			tb.saved_transform = rb->get_global_transform();
			tb.saved_linear_vel = rb->get_linear_velocity();
			tb.saved_angular_vel = rb->get_angular_velocity();
			tb.orig_freeze = rb->is_freeze_enabled();
			rb->set_linear_velocity(Vector3());
			rb->set_angular_velocity(Vector3());
			rb->set_freeze_enabled(true);
			rb->set_sleeping(true);
			tb.hibernated = true;
			hibernated_now++;
		} else if (!should_hibernate && tb.hibernated) {
			rb->set_global_transform(tb.saved_transform);
			rb->set_freeze_enabled(tb.orig_freeze);
			rb->set_sleeping(false);
			rb->set_linear_velocity(tb.saved_linear_vel);
			rb->set_angular_velocity(tb.saved_angular_vel);
			tb.hibernated = false;
			woken_now++;
		}
	}

	for (int i = 0; i < dead.size(); i++) {
		bodies.erase(dead[i]);
	}

	Dictionary d = get_stats();
	d["hibernated_this_tick"] = hibernated_now;
	d["woken_this_tick"] = woken_now;
	return d;
}

bool HybridPhysicsIslandManager::is_body_hibernated(RigidBody3D *p_body) const {
	if (!p_body) {
		return false;
	}
	const TrackedBody *tb = bodies.getptr(p_body->get_instance_id());
	return tb ? tb->hibernated : false;
}

Dictionary HybridPhysicsIslandManager::get_stats() const {
	int active_cnt = 0;
	int hib_cnt = 0;
	for (const KeyValue<ObjectID, TrackedBody> &E : bodies) {
		if (E.value.hibernated) {
			hib_cnt++;
		} else {
			active_cnt++;
		}
	}
	Dictionary d;
	d["total_bodies"] = bodies.size();
	d["active_bodies"] = active_cnt;
	d["hibernated_bodies"] = hib_cnt;
	d["origin_cell"] = active_origin_cell;
	d["cell_size"] = cell_size;
	return d;
}

void HybridPhysicsIslandManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_cell_size", "size"), &HybridPhysicsIslandManager::set_cell_size);
	ClassDB::bind_method(D_METHOD("get_cell_size"), &HybridPhysicsIslandManager::get_cell_size);
	ClassDB::bind_method(D_METHOD("set_active_radius_cells", "radius"), &HybridPhysicsIslandManager::set_active_radius_cells);
	ClassDB::bind_method(D_METHOD("get_active_radius_cells"), &HybridPhysicsIslandManager::get_active_radius_cells);
	ClassDB::bind_method(D_METHOD("register_body", "body"), &HybridPhysicsIslandManager::register_body);
	ClassDB::bind_method(D_METHOD("unregister_body", "body"), &HybridPhysicsIslandManager::unregister_body);
	ClassDB::bind_method(D_METHOD("clear_bodies"), &HybridPhysicsIslandManager::clear_bodies);
	ClassDB::bind_method(D_METHOD("update_active_origin", "world_pos"), &HybridPhysicsIslandManager::update_active_origin);
	ClassDB::bind_method(D_METHOD("is_body_hibernated", "body"), &HybridPhysicsIslandManager::is_body_hibernated);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridPhysicsIslandManager::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cell_size", PROPERTY_HINT_RANGE, "4.0,512.0,4.0,suffix:m"), "set_cell_size", "get_cell_size");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "active_radius_cells", PROPERTY_HINT_RANGE, "0,16,1"), "set_active_radius_cells", "get_active_radius_cells");
}

// ============================================================================
// T039: HybridAdaptivePhysicsStepper
// ============================================================================

void HybridAdaptivePhysicsStepper::_apply_substeps(int p_steps) {
	current_substeps = CLAMP(p_steps, 1, 16);
	if (Engine::get_singleton()) {
		Engine::get_singleton()->set_max_physics_steps_per_frame(MAX(saved_engine_max_steps, current_substeps * 2));
	}
}

void HybridAdaptivePhysicsStepper::notify_high_energy_contact(float p_contact_energy) {
	if (!enabled) {
		return;
	}
	peak_energy_seen = MAX(peak_energy_seen, p_contact_energy);
	if (p_contact_energy >= energy_threshold) {
		if (current_substeps < boost_substeps) {
			boost_activations++;
		}
		boost_timer = cooldown_seconds;
		_apply_substeps(boost_substeps);
	}
}

void HybridAdaptivePhysicsStepper::evaluate_bodies(const Array &p_bodies) {
	if (!enabled) {
		return;
	}
	float max_ke = 0.0f;
	for (int i = 0; i < p_bodies.size(); i++) {
		if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(p_bodies[i])) {
			float v2 = float(rb->get_linear_velocity().length_squared());
			float ke = 0.5f * float(rb->get_mass()) * v2;
			max_ke = MAX(max_ke, ke);
		}
	}
	if (max_ke >= energy_threshold) {
		notify_high_energy_contact(max_ke);
	}
}

void HybridAdaptivePhysicsStepper::step_adaptive(float p_delta) {
	if (!enabled) {
		return;
	}
	if (boost_timer > 0.0f) {
		boost_timer = MAX(0.0f, boost_timer - MAX(0.0f, p_delta));
		if (boost_timer <= 0.0f) {
			_apply_substeps(base_substeps);
		}
	}
}

Dictionary HybridAdaptivePhysicsStepper::get_stats() const {
	Dictionary d;
	d["enabled"] = enabled;
	d["current_substeps"] = current_substeps;
	d["base_substeps"] = base_substeps;
	d["boost_substeps"] = boost_substeps;
	d["boost_active"] = boost_timer > 0.0f;
	d["peak_energy_seen"] = peak_energy_seen;
	d["boost_activations"] = boost_activations;
	return d;
}

void HybridAdaptivePhysicsStepper::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (Engine::get_singleton()) {
				saved_engine_max_steps = Engine::get_singleton()->get_max_physics_steps_per_frame();
			}
			_apply_substeps(base_substeps);
			set_physics_process(true);
		} break;
		case NOTIFICATION_PHYSICS_PROCESS: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				step_adaptive(float(get_physics_process_delta_time()));
			}
		} break;
		case NOTIFICATION_EXIT_TREE: {
			if (Engine::get_singleton()) {
				Engine::get_singleton()->set_max_physics_steps_per_frame(saved_engine_max_steps);
			}
		} break;
	}
}

void HybridAdaptivePhysicsStepper::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &HybridAdaptivePhysicsStepper::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HybridAdaptivePhysicsStepper::is_enabled);
	ClassDB::bind_method(D_METHOD("set_base_substeps", "steps"), &HybridAdaptivePhysicsStepper::set_base_substeps);
	ClassDB::bind_method(D_METHOD("get_base_substeps"), &HybridAdaptivePhysicsStepper::get_base_substeps);
	ClassDB::bind_method(D_METHOD("set_boost_substeps", "steps"), &HybridAdaptivePhysicsStepper::set_boost_substeps);
	ClassDB::bind_method(D_METHOD("get_boost_substeps"), &HybridAdaptivePhysicsStepper::get_boost_substeps);
	ClassDB::bind_method(D_METHOD("set_energy_threshold", "threshold"), &HybridAdaptivePhysicsStepper::set_energy_threshold);
	ClassDB::bind_method(D_METHOD("get_energy_threshold"), &HybridAdaptivePhysicsStepper::get_energy_threshold);
	ClassDB::bind_method(D_METHOD("notify_high_energy_contact", "contact_energy"), &HybridAdaptivePhysicsStepper::notify_high_energy_contact);
	ClassDB::bind_method(D_METHOD("evaluate_bodies", "bodies"), &HybridAdaptivePhysicsStepper::evaluate_bodies);
	ClassDB::bind_method(D_METHOD("step_adaptive", "delta"), &HybridAdaptivePhysicsStepper::step_adaptive);
	ClassDB::bind_method(D_METHOD("get_current_substeps"), &HybridAdaptivePhysicsStepper::get_current_substeps);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridAdaptivePhysicsStepper::get_stats);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "base_substeps", PROPERTY_HINT_RANGE, "1,8,1"), "set_base_substeps", "get_base_substeps");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "boost_substeps", PROPERTY_HINT_RANGE, "1,16,1"), "set_boost_substeps", "get_boost_substeps");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "energy_threshold", PROPERTY_HINT_RANGE, "1.0,10000.0,1.0"), "set_energy_threshold", "get_energy_threshold");
}

// ============================================================================
// T040: HybridPhysicsRecorder
// ============================================================================

void HybridPhysicsRecorder::track_body(RigidBody3D *p_body) {
	ERR_FAIL_NULL(p_body);
	ObjectID id = p_body->get_instance_id();
	if (!tracked_bodies.has(id)) {
		tracked_bodies.push_back(id);
	}
}

void HybridPhysicsRecorder::clear_tracked_bodies() {
	tracked_bodies.clear();
}

void HybridPhysicsRecorder::start_recording() {
	playing_back = false;
	recording = true;
	frames.clear();
	initial_state.resize(tracked_bodies.size());
	for (int i = 0; i < tracked_bodies.size(); i++) {
		BodySample s;
		if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(ObjectDB::get_instance(tracked_bodies[i]))) {
			s.transform = rb->is_inside_tree() ? rb->get_global_transform() : rb->get_transform();
			s.linear_velocity = rb->get_linear_velocity();
			s.angular_velocity = rb->get_angular_velocity();
		}
		initial_state.write[i] = s;
	}
}

void HybridPhysicsRecorder::stop_recording() {
	recording = false;
}

void HybridPhysicsRecorder::record_step(float p_delta, const Vector3 &p_external_force) {
	if (!recording || frames.size() >= max_frames) {
		return;
	}
	RecordedFrame rf;
	rf.delta = p_delta;
	rf.samples.resize(tracked_bodies.size());
	for (int i = 0; i < tracked_bodies.size(); i++) {
		BodySample s;
		s.applied_force = p_external_force;
		if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(ObjectDB::get_instance(tracked_bodies[i]))) {
			s.transform = rb->is_inside_tree() ? rb->get_global_transform() : rb->get_transform();
			s.linear_velocity = rb->get_linear_velocity();
			s.angular_velocity = rb->get_angular_velocity();
		}
		rf.samples.write[i] = s;
	}
	frames.push_back(rf);
}

void HybridPhysicsRecorder::start_playback() {
	recording = false;
	playing_back = !frames.is_empty();
	playback_cursor = 0;
	// Restore exact initial transforms & velocities before replaying.
	for (int i = 0; i < tracked_bodies.size() && i < initial_state.size(); i++) {
		if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(ObjectDB::get_instance(tracked_bodies[i]))) {
			if (rb->is_inside_tree()) {
				rb->set_global_transform(initial_state[i].transform);
			} else {
				rb->set_transform(initial_state[i].transform);
			}
			rb->set_linear_velocity(initial_state[i].linear_velocity);
			rb->set_angular_velocity(initial_state[i].angular_velocity);
		}
	}
}

void HybridPhysicsRecorder::stop_playback() {
	playing_back = false;
}

bool HybridPhysicsRecorder::seek_frame(int p_frame_index) {
	if (p_frame_index < 0 || p_frame_index >= frames.size()) {
		return false;
	}
	const RecordedFrame &rf = frames[p_frame_index];
	for (int i = 0; i < tracked_bodies.size() && i < rf.samples.size(); i++) {
		if (RigidBody3D *rb = Object::cast_to<RigidBody3D>(ObjectDB::get_instance(tracked_bodies[i]))) {
			const BodySample &s = rf.samples[i];
			if (rb->is_inside_tree()) {
				rb->set_global_transform(s.transform);
			} else {
				rb->set_transform(s.transform);
			}
			rb->set_linear_velocity(s.linear_velocity);
			rb->set_angular_velocity(s.angular_velocity);
		}
	}
	playback_cursor = p_frame_index;
	return true;
}

bool HybridPhysicsRecorder::step_playback() {
	if (!playing_back || playback_cursor >= frames.size()) {
		playing_back = false;
		return false;
	}
	bool ok = seek_frame(playback_cursor);
	playback_cursor++;
	if (playback_cursor >= frames.size()) {
		playing_back = false;
	}
	return ok;
}

static Dictionary _sample_to_dict(const Vector3 &p_pos, const Vector3 &p_vel, const Vector3 &p_ang, const Vector3 &p_force) {
	Dictionary d;
	d["pos"] = Array({ p_pos.x, p_pos.y, p_pos.z });
	d["vel"] = Array({ p_vel.x, p_vel.y, p_vel.z });
	d["ang"] = Array({ p_ang.x, p_ang.y, p_ang.z });
	d["force"] = Array({ p_force.x, p_force.y, p_force.z });
	return d;
}

static Vector3 _arr_to_vec3(const Array &p_a) {
	if (p_a.size() >= 3) {
		return Vector3(real_t(double(p_a[0])), real_t(double(p_a[1])), real_t(double(p_a[2])));
	}
	return Vector3();
}

Error HybridPhysicsRecorder::save_recording_json(const String &p_path) const {
	ERR_FAIL_COND_V(p_path.is_empty(), ERR_INVALID_PARAMETER);
	DirAccess::make_dir_recursive_absolute(p_path.get_base_dir());
	Dictionary root;
	Array init_arr;
	for (int i = 0; i < initial_state.size(); i++) {
		const BodySample &s = initial_state[i];
		init_arr.push_back(_sample_to_dict(s.transform.origin, s.linear_velocity, s.angular_velocity, s.applied_force));
	}
	root["initial_state"] = init_arr;
	Array frames_arr;
	for (int f = 0; f < frames.size(); f++) {
		Dictionary fd;
		fd["delta"] = frames[f].delta;
		Array sa;
		for (int b = 0; b < frames[f].samples.size(); b++) {
			const BodySample &s = frames[f].samples[b];
			sa.push_back(_sample_to_dict(s.transform.origin, s.linear_velocity, s.angular_velocity, s.applied_force));
		}
		fd["samples"] = sa;
		frames_arr.push_back(fd);
	}
	root["frames"] = frames_arr;

	Ref<FileAccess> fa = FileAccess::open(p_path, FileAccess::WRITE);
	ERR_FAIL_COND_V(fa.is_null(), ERR_CANT_CREATE);
	fa->store_string(JSON::stringify(root, "  "));
	fa->close();
	return OK;
}

Error HybridPhysicsRecorder::load_recording_json(const String &p_path) {
	ERR_FAIL_COND_V(!FileAccess::exists(p_path), ERR_FILE_NOT_FOUND);
	String text = FileAccess::get_file_as_string(p_path);
	Variant parsed = JSON::parse_string(text);
	ERR_FAIL_COND_V(parsed.get_type() != Variant::DICTIONARY, ERR_PARSE_ERROR);
	Dictionary root = parsed;

	initial_state.clear();
	Array init_arr = root.get("initial_state", Array());
	for (int i = 0; i < init_arr.size(); i++) {
		Dictionary sd = init_arr[i];
		BodySample s;
		s.transform.origin = _arr_to_vec3(sd.get("pos", Array()));
		s.linear_velocity = _arr_to_vec3(sd.get("vel", Array()));
		s.angular_velocity = _arr_to_vec3(sd.get("ang", Array()));
		s.applied_force = _arr_to_vec3(sd.get("force", Array()));
		initial_state.push_back(s);
	}

	frames.clear();
	Array frames_arr = root.get("frames", Array());
	for (int f = 0; f < frames_arr.size(); f++) {
		Dictionary fd = frames_arr[f];
		RecordedFrame rf;
		rf.delta = float(fd.get("delta", 0.016f));
		Array sa = fd.get("samples", Array());
		for (int b = 0; b < sa.size(); b++) {
			Dictionary sd = sa[b];
			BodySample s;
			s.transform.origin = _arr_to_vec3(sd.get("pos", Array()));
			s.linear_velocity = _arr_to_vec3(sd.get("vel", Array()));
			s.angular_velocity = _arr_to_vec3(sd.get("ang", Array()));
			s.applied_force = _arr_to_vec3(sd.get("force", Array()));
			rf.samples.push_back(s);
		}
		frames.push_back(rf);
	}
	playback_cursor = 0;
	return OK;
}

Dictionary HybridPhysicsRecorder::get_stats() const {
	Dictionary d;
	d["tracked_bodies"] = tracked_bodies.size();
	d["recorded_frames"] = frames.size();
	d["recording"] = recording;
	d["playing_back"] = playing_back;
	d["playback_cursor"] = playback_cursor;
	return d;
}

void HybridPhysicsRecorder::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			set_physics_process(true);
		} break;
		case NOTIFICATION_PHYSICS_PROCESS: {
			if (recording) {
				record_step(float(get_physics_process_delta_time()));
			} else if (playing_back) {
				step_playback();
			}
		} break;
	}
}

void HybridPhysicsRecorder::_bind_methods() {
	ClassDB::bind_method(D_METHOD("track_body", "body"), &HybridPhysicsRecorder::track_body);
	ClassDB::bind_method(D_METHOD("clear_tracked_bodies"), &HybridPhysicsRecorder::clear_tracked_bodies);
	ClassDB::bind_method(D_METHOD("start_recording"), &HybridPhysicsRecorder::start_recording);
	ClassDB::bind_method(D_METHOD("stop_recording"), &HybridPhysicsRecorder::stop_recording);
	ClassDB::bind_method(D_METHOD("is_recording"), &HybridPhysicsRecorder::is_recording);
	ClassDB::bind_method(D_METHOD("record_step", "delta", "external_force"), &HybridPhysicsRecorder::record_step, DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("start_playback"), &HybridPhysicsRecorder::start_playback);
	ClassDB::bind_method(D_METHOD("stop_playback"), &HybridPhysicsRecorder::stop_playback);
	ClassDB::bind_method(D_METHOD("is_playing_back"), &HybridPhysicsRecorder::is_playing_back);
	ClassDB::bind_method(D_METHOD("step_playback"), &HybridPhysicsRecorder::step_playback);
	ClassDB::bind_method(D_METHOD("seek_frame", "frame_index"), &HybridPhysicsRecorder::seek_frame);
	ClassDB::bind_method(D_METHOD("get_recorded_frame_count"), &HybridPhysicsRecorder::get_recorded_frame_count);
	ClassDB::bind_method(D_METHOD("get_playback_cursor"), &HybridPhysicsRecorder::get_playback_cursor);
	ClassDB::bind_method(D_METHOD("save_recording_json", "path"), &HybridPhysicsRecorder::save_recording_json);
	ClassDB::bind_method(D_METHOD("load_recording_json", "path"), &HybridPhysicsRecorder::load_recording_json);
	ClassDB::bind_method(D_METHOD("get_stats"), &HybridPhysicsRecorder::get_stats);
}

#endif // _3D_DISABLED
