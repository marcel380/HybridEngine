/**************************************************************************/
/*  hybrid_world_streamer_3d.h                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/hash_map.h"
#include "core/variant/callable.h"
#include "core/variant/dictionary.h"
#include "core/variant/typed_array.h"
#include "scene/3d/node_3d.h"

class RigidBody3D;

class HybridWorldStreamer3D : public Node3D {
	GDCLASS(HybridWorldStreamer3D, Node3D);

public:
	enum ChunkState {
		CHUNK_UNLOADED = 0,
		CHUNK_QUEUED = 1,
		CHUNK_LOADING = 2,
		CHUNK_LOADED = 3,
	};

private:
	struct ChunkEntry {
		Vector3i coord;
		String scene_path;
		ChunkState state = CHUNK_UNLOADED;
		Node3D *instance = nullptr;
		float priority_score = 0.0f;
	};

	struct HibernatedBody {
		Transform3D saved_transform;
		Vector3 saved_linear_velocity;
		Vector3 saved_angular_velocity;
		int orig_freeze_mode = 0;
		bool orig_freeze = false;
		bool hibernated = false;
	};

	bool enabled = true;
	real_t chunk_size = 128.0;
	bool stream_y_axis = false;
	int load_radius_chunks = 2;
	int unload_radius_chunks = 3;
	real_t physics_active_radius = 192.0;
	float frame_budget_ms = 2.5f;
	bool prefetch_enabled = true;
	float prefetch_lookahead_seconds = 2.5f;
	bool physics_streaming_enabled = true;
	int max_concurrent_loads = 4;
	NodePath target_path;
	String manifest_path;

	Callable procedural_generator;
	HashMap<Vector3i, ChunkEntry> chunks;
	HashMap<ObjectID, HibernatedBody> tracked_bodies;

	// Viewer motion tracking for predictive prefetch (#8).
	Vector3 last_viewer_pos;
	Vector3 viewer_velocity;
	bool has_last_viewer_pos = false;
	Vector3 origin_offset;

	// Telemetry.
	double last_step_ms = 0.0;
	int last_loaded_this_step = 0;
	int last_unloaded_this_step = 0;

	Node3D *_resolve_target() const;
	Vector3 _get_viewer_forward(Node3D *p_target) const;
	void _collect_rigid_bodies(Node *p_root);
	void _step_physics_streaming(const Vector3 &p_viewer_pos);
	void _on_floating_origin_shifted(const Vector3 &p_delta);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	void set_chunk_size(real_t p_size);
	real_t get_chunk_size() const { return chunk_size; }

	void set_stream_y_axis(bool p_enable);
	bool is_stream_y_axis() const { return stream_y_axis; }

	void set_load_radius_chunks(int p_radius);
	int get_load_radius_chunks() const { return load_radius_chunks; }

	void set_unload_radius_chunks(int p_radius);
	int get_unload_radius_chunks() const { return unload_radius_chunks; }

	void set_physics_active_radius(real_t p_radius);
	real_t get_physics_active_radius() const { return physics_active_radius; }

	void set_frame_budget_ms(float p_ms);
	float get_frame_budget_ms() const { return frame_budget_ms; }

	void set_prefetch_enabled(bool p_enable);
	bool is_prefetch_enabled() const { return prefetch_enabled; }

	void set_prefetch_lookahead_seconds(float p_seconds);
	float get_prefetch_lookahead_seconds() const { return prefetch_lookahead_seconds; }

	void set_physics_streaming_enabled(bool p_enable);
	bool is_physics_streaming_enabled() const { return physics_streaming_enabled; }

	void set_max_concurrent_loads(int p_max);
	int get_max_concurrent_loads() const { return max_concurrent_loads; }

	void set_target_path(const NodePath &p_path);
	NodePath get_target_path() const { return target_path; }

	void set_manifest_path(const String &p_path);
	String get_manifest_path() const { return manifest_path; }

	void register_chunk(const Vector3i &p_coord, const String &p_scene_path);
	void unregister_chunk(const Vector3i &p_coord);
	void clear_chunks();
	void set_chunk_generator(const Callable &p_callable);
	Callable get_chunk_generator() const { return procedural_generator; }

	Error load_manifest(const String &p_path);
	Error save_manifest(const String &p_path) const;
	// T016: Zstd-compressed manifest persistence (>= 50% disk reduction).
	Dictionary save_manifest_compressed(const String &p_path) const;
	Error load_manifest_compressed(const String &p_path);

	void register_physics_body(RigidBody3D *p_body);
	void unregister_physics_body(RigidBody3D *p_body);
	int get_hibernated_body_count() const;

	Vector3i world_to_chunk(const Vector3 &p_world_pos) const;
	Vector3 chunk_to_world_center(const Vector3i &p_coord) const;
	bool is_chunk_loaded(const Vector3i &p_coord) const;
	TypedArray<Vector3i> get_loaded_chunks() const;
	TypedArray<Vector3i> get_loading_chunks() const;

	void step_streaming(double p_delta);
	void update_streaming_now();
	Dictionary get_stats() const;

	HybridWorldStreamer3D();
	~HybridWorldStreamer3D();
};

VARIANT_ENUM_CAST(HybridWorldStreamer3D::ChunkState);

#endif // _3D_DISABLED
