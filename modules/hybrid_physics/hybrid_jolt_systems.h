/**************************************************************************/
/*  hybrid_jolt_systems.h                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/io/image.h"
#include "core/object/ref_counted.h"
#include "core/object/worker_thread_pool.h"
#include "core/os/mutex.h"
#include "core/templates/hash_map.h"
#include "core/templates/vector.h"
#include "core/variant/array.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/3d/shape_3d.h"
#include "scene/resources/mesh.h"

class CollisionShape3D;
class RigidBody3D;

// T036: 100% Asynchronous Jolt Collision Builder (HeightMapShape3D & ConcavePolygonShape3D off main thread).
class HybridAsyncCollisionBuilder : public RefCounted {
	GDCLASS(HybridAsyncCollisionBuilder, RefCounted);

private:
	struct BuildJob {
		int request_id = 0;
		bool is_heightmap = false;
		WorkerThreadPool::TaskID task_id = WorkerThreadPool::INVALID_TASK_ID;
		bool worker_done = false;
		bool delivered = false;
		double build_ms = 0.0;

		// Heightmap input/output.
		Ref<Image> src_image;
		float height_scale = 1.0f;
		float height_offset = 0.0f;
		int map_w = 0;
		int map_d = 0;
		PackedFloat32Array height_data;

		// Concave mesh input/output.
		PackedVector3Array raw_faces;
		PackedVector3Array clean_faces;

		ObjectID target_collider_id;
		Ref<Shape3D> built_shape;
	};

	Mutex lock;
	int next_request_id = 1;
	int total_completed = 0;
	double last_build_ms = 0.0;
	HashMap<int, BuildJob *> jobs;

	static void _heightmap_worker(void *p_userdata);
	static void _concave_worker(void *p_userdata);

protected:
	static void _bind_methods();

public:
	int build_heightmap_async(const Ref<Image> &p_heightmap, float p_height_scale = 1.0f, float p_height_offset = 0.0f, CollisionShape3D *p_target_collider = nullptr);
	int build_concave_async(const Ref<Mesh> &p_mesh, CollisionShape3D *p_target_collider = nullptr);
	int poll_completed(int p_max_per_frame = 2);
	Ref<Shape3D> wait_for_shape(int p_request_id);
	bool is_ready(int p_request_id);
	Dictionary get_stats();
	void clear_completed();

	HybridAsyncCollisionBuilder() = default;
	~HybridAsyncCollisionBuilder();
};

// T037: Spatial Physics Islands synced with HybridWorldStreamer3D (clean hibernation & velocity restore).
class HybridPhysicsIslandManager : public Node3D {
	GDCLASS(HybridPhysicsIslandManager, Node3D);

private:
	struct TrackedBody {
		ObjectID body_id;
		Vector2i cell;
		bool hibernated = false;
		Vector3 saved_linear_vel;
		Vector3 saved_angular_vel;
		Transform3D saved_transform;
		bool orig_freeze = false;
	};

	float cell_size = 64.0f;
	int active_radius_cells = 2;
	Vector2i active_origin_cell;
	bool origin_initialized = false;
	HashMap<ObjectID, TrackedBody> bodies;

	Vector2i _world_to_cell(const Vector3 &p_pos) const;

protected:
	static void _bind_methods();

public:
	void set_cell_size(float p_size) { cell_size = MAX(4.0f, p_size); }
	float get_cell_size() const { return cell_size; }

	void set_active_radius_cells(int p_radius) { active_radius_cells = CLAMP(p_radius, 0, 16); }
	int get_active_radius_cells() const { return active_radius_cells; }

	void register_body(RigidBody3D *p_body);
	void unregister_body(RigidBody3D *p_body);
	void clear_bodies();
	Dictionary update_active_origin(const Vector3 &p_world_pos);
	bool is_body_hibernated(RigidBody3D *p_body) const;
	Dictionary get_stats() const;

	HybridPhysicsIslandManager() = default;
};

// T039: Adaptive Physics Sub-stepper (boosts substeps only during high-energy contacts).
class HybridAdaptivePhysicsStepper : public Node {
	GDCLASS(HybridAdaptivePhysicsStepper, Node);

private:
	bool enabled = true;
	int base_substeps = 1;
	int boost_substeps = 4;
	float energy_threshold = 45.0f;
	float cooldown_seconds = 0.75f;

	int current_substeps = 1;
	float boost_timer = 0.0f;
	float peak_energy_seen = 0.0f;
	int boost_activations = 0;
	int saved_engine_max_steps = 8;

	void _apply_substeps(int p_steps);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled) { enabled = p_enabled; }
	bool is_enabled() const { return enabled; }

	void set_base_substeps(int p_steps) { base_substeps = CLAMP(p_steps, 1, 8); }
	int get_base_substeps() const { return base_substeps; }

	void set_boost_substeps(int p_steps) { boost_substeps = CLAMP(p_steps, base_substeps, 16); }
	int get_boost_substeps() const { return boost_substeps; }

	void set_energy_threshold(float p_thresh) { energy_threshold = MAX(1.0f, p_thresh); }
	float get_energy_threshold() const { return energy_threshold; }

	void notify_high_energy_contact(float p_contact_energy);
	void evaluate_bodies(const Array &p_bodies);
	void step_adaptive(float p_delta);
	int get_current_substeps() const { return current_substeps; }
	Dictionary get_stats() const;

	HybridAdaptivePhysicsStepper() = default;
};

// T040: Deterministic Physics Debug Recorder & Replayer (captures initial state, forces, and per-tick poses).
class HybridPhysicsRecorder : public Node {
	GDCLASS(HybridPhysicsRecorder, Node);

private:
	struct BodySample {
		Transform3D transform;
		Vector3 linear_velocity;
		Vector3 angular_velocity;
		Vector3 applied_force;
	};

	struct RecordedFrame {
		float delta = 0.016f;
		Vector<BodySample> samples;
	};

	Vector<ObjectID> tracked_bodies;
	Vector<BodySample> initial_state;
	Vector<RecordedFrame> frames;
	bool recording = false;
	bool playing_back = false;
	int playback_cursor = 0;
	int max_frames = 1800;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void track_body(RigidBody3D *p_body);
	void clear_tracked_bodies();

	void start_recording();
	void stop_recording();
	bool is_recording() const { return recording; }
	void record_step(float p_delta, const Vector3 &p_external_force = Vector3());

	void start_playback();
	void stop_playback();
	bool is_playing_back() const { return playing_back; }
	bool step_playback();
	bool seek_frame(int p_frame_index);

	int get_recorded_frame_count() const { return frames.size(); }
	int get_playback_cursor() const { return playback_cursor; }
	Error save_recording_json(const String &p_path) const;
	Error load_recording_json(const String &p_path);
	Dictionary get_stats() const;

	HybridPhysicsRecorder() = default;
};

#endif // _3D_DISABLED
