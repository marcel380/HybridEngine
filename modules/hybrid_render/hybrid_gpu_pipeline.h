/**************************************************************************/
/*  hybrid_gpu_pipeline.h                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/object.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"
class MultiMeshInstance3D;
#endif

class Viewport;

// T006: Offline Binary/Driver-Versioned PSO & Shader Cache Manager eliminating subsequent-boot shader stutter.
class HybridPSOCacheManager : public Object {
	GDCLASS(HybridPSOCacheManager, Object);

private:
	struct DescriptorEntry {
		StringName key;
		String shader_hash;
		Dictionary pipeline_state;
	};

	static inline HybridPSOCacheManager *singleton = nullptr;

	String cache_path = "user://.hybrid_cache/pso_cache.hyps";
	HashMap<StringName, DescriptorEntry> descriptors;
	bool last_load_driver_matched = false;

	static String _compute_driver_fingerprint();

protected:
	static void _bind_methods();

public:
	static HybridPSOCacheManager *get_singleton() { return singleton; }

	void set_cache_path(const String &p_path) { cache_path = p_path; }
	String get_cache_path() const { return cache_path; }

	void record_shader_descriptor(const StringName &p_key, const String &p_shader_hash, const Dictionary &p_pipeline_state = Dictionary());
	bool has_descriptor(const StringName &p_key) const { return descriptors.has(p_key); }
	int get_descriptor_count() const { return int(descriptors.size()); }
	void clear_descriptors() { descriptors.clear(); }

	Error save_cache(const String &p_override_path = String()) const;
	Dictionary load_cache(const String &p_override_path = String());
	String get_driver_fingerprint() const { return _compute_driver_fingerprint(); }

	HybridPSOCacheManager();
	~HybridPSOCacheManager();
};

// T007: Dynamic Resolution Scaling Controller maintaining target FPS (e.g. 60 FPS on RX 580) in safe range 0.55..1.0.
class HybridDRSController : public Node {
	GDCLASS(HybridDRSController, Node);

private:
	static constexpr int MAX_WINDOW = 32;

	bool enabled = true;
	float target_fps = 60.0f;
	float min_scale = 0.55f;
	float max_scale = 1.0f;
	float current_scale = 1.0f;
	float step_down = 0.04f;
	float step_up = 0.02f;
	float headroom_ms = 1.2f;
	int window_size = 12;

	float history_ms[MAX_WINDOW] = {};
	int history_cursor = 0;
	int history_filled = 0;
	float avg_gpu_ms = 0.0f;
	int adjustment_count = 0;

	void _apply_scale_to_viewport();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled) { enabled = p_enabled; }
	bool is_enabled() const { return enabled; }

	void set_target_fps(float p_fps);
	float get_target_fps() const { return target_fps; }

	void set_scale_range(float p_min_scale, float p_max_scale);
	float get_min_scale() const { return min_scale; }
	float get_max_scale() const { return max_scale; }
	float get_current_scale() const { return current_scale; }

	float feed_gpu_frame_ms(float p_gpu_ms);
	void reset_scale();
	Dictionary get_stats() const;

	HybridDRSController() = default;
};

#ifndef _3D_DISABLED
// T009: GPU Vertex Animation Texture (VAT) & Pose-Buffer Crowd Skinning (100+ animated agents with minimal CPU overhead).
class HybridCrowdSkinning : public Node3D {
	GDCLASS(HybridCrowdSkinning, Node3D);

private:
	static Ref<Shader> shared_vat_shader;

	Ref<ImageTexture> vat_texture;
	Ref<ShaderMaterial> vat_material;
	MultiMeshInstance3D *crowd_mmi = nullptr;
	int vat_frame_count = 16;
	int vat_vertex_count = 0;
	int crowd_count = 0;
	float sim_time = 0.0f;

	LocalVector<Vector3> agent_positions;
	LocalVector<float> agent_phases;
	LocalVector<float> agent_speeds;

	static void _ensure_vat_shader();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	Ref<ImageTexture> bake_vat_from_mesh(const Ref<Mesh> &p_base_mesh, int p_frame_count = 16, float p_amplitude = 0.14f);
	Dictionary setup_crowd(int p_instance_count, const Ref<Mesh> &p_base_mesh, float p_area_radius = 25.0f);
	int step_crowd(float p_delta);

	Ref<ImageTexture> get_vat_texture() const { return vat_texture; }
	Ref<ShaderMaterial> get_vat_material() const { return vat_material; }
	int get_crowd_count() const { return crowd_count; }
	Dictionary get_stats() const;

	static void cleanup_shared_shader();

	HybridCrowdSkinning() = default;
};
#endif // _3D_DISABLED

// T010: Vulkan Device Lost Recovery Guard recording last pass/shader and applying safe fallback profile on relaunch.
class HybridDeviceRecovery : public Object {
	GDCLASS(HybridDeviceRecovery, Object);

private:
	static inline HybridDeviceRecovery *singleton = nullptr;

	String recovery_file = "user://.hybrid_recovery/device_lost.json";
	String last_render_pass = "init";
	String last_shader_name = "none";
	bool safe_mode_active = false;

protected:
	static void _bind_methods();

public:
	static HybridDeviceRecovery *get_singleton() { return singleton; }

	void set_recovery_file(const String &p_path) { recovery_file = p_path; }
	String get_recovery_file() const { return recovery_file; }

	void mark_render_pass(const String &p_pass_name, const String &p_shader_name = String());
	String get_last_render_pass() const { return last_render_pass; }
	String get_last_shader_name() const { return last_shader_name; }

	String report_device_lost(const String &p_reason, const Dictionary &p_context = Dictionary());
	bool has_pending_recovery() const;
	Dictionary read_recovery_record() const;
	Dictionary apply_safe_recovery_profile();
	void clear_recovery_marker();
	bool is_safe_mode_active() const { return safe_mode_active; }

	HybridDeviceRecovery();
	~HybridDeviceRecovery();
};
