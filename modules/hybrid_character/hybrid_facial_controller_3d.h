/**************************************************************************/
/*  hybrid_facial_controller_3d.h                                         */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/hash_map.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"

class MeshInstance3D;

class HybridFacialController3D : public Node3D {
	GDCLASS(HybridFacialController3D, Node3D);

private:
	struct ExprTrack {
		StringName target_blendshape;
		float current_weight = 0.0f;
		float target_weight = 0.0f;
		float blend_speed = 8.0f;
	};

	NodePath face_mesh_path;
	bool auto_blink_enabled = true;
	float blink_interval_min = 2.6f;
	float blink_interval_max = 5.2f;
	float blink_timer = 3.2f;
	float blink_phase = 0.0f;
	bool blinking = false;

	// Lip-Sync visemes (T047: 8 phonetic groups: aa, ee, ih, oh, ou, mbp, fv, st + baked track).
	bool lip_sync_enabled = true;
	int audio_bus_index = 0;
	float lip_sync_gain = 4.5f;
	float coarticulation_smooth = 0.42f;
	float viseme_weights[8] = {}; // 0=aa, 1=ee, 2=ih, 3=oh, 4=ou, 5=mbp, 6=fv, 7=st
	Array baked_viseme_track;
	float baked_track_fps = 30.0f;
	float baked_track_time = 0.0f;
	bool playing_baked_track = false;

	// T048: Micro-saccadic eye movement, gaze tracking & contextual reflex blink on rapid head turn.
	bool eye_saccades_enabled = true;
	float saccade_timer = 0.6f;
	Vector2 eye_angles_deg;
	Vector2 eye_target_deg;
	Vector2 saccade_offset_deg;
	bool has_gaze_target = false;
	Vector3 gaze_world_target;
	float reflex_blink_deg_per_sec = 140.0f;
	Vector3 prev_head_euler_deg;
	bool head_rot_initialized = false;
	int reflex_blink_count = 0;

	HashMap<StringName, ExprTrack> expressions;
	uint64_t rng_state = 987654321ULL;

	MeshInstance3D *_resolve_face_mesh() const;
	void _apply_blendshape(MeshInstance3D *p_mesh, const StringName &p_name, float p_weight) const;
	float _randf();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_face_mesh_path(const NodePath &p_path) { face_mesh_path = p_path; }
	NodePath get_face_mesh_path() const { return face_mesh_path; }

	void set_auto_blink_enabled(bool p_en) { auto_blink_enabled = p_en; }
	bool is_auto_blink_enabled() const { return auto_blink_enabled; }

	void set_lip_sync_enabled(bool p_en) { lip_sync_enabled = p_en; }
	bool is_lip_sync_enabled() const { return lip_sync_enabled; }

	void set_audio_bus_index(int p_idx) { audio_bus_index = MAX(0, p_idx); }
	int get_audio_bus_index() const { return audio_bus_index; }

	void map_expression(const StringName &p_logical_name, const StringName &p_blendshape_name);
	void set_expression(const StringName &p_logical_name, float p_weight, float p_blend_time = 0.15f);
	float get_expression_weight(const StringName &p_logical_name) const;
	void clear_expressions();

	void update_lip_sync_from_envelope(float p_rms, float p_low_band = 0.3f, float p_mid_band = 0.5f, float p_high_band = 0.2f);
	Dictionary analyze_pcm_frame(const PackedFloat32Array &p_samples, float p_sample_rate = 44100.0f);
	Array bake_viseme_track(const PackedFloat32Array &p_pcm, float p_sample_rate = 44100.0f, float p_fps = 30.0f);
	void play_baked_viseme_track(const Array &p_track, float p_fps = 30.0f);
	Dictionary get_viseme_weights() const;

	// T048: Eye micro-saccades & contextual reflex blink API.
	void set_eye_saccades_enabled(bool p_en) { eye_saccades_enabled = p_en; }
	bool is_eye_saccades_enabled() const { return eye_saccades_enabled; }
	void set_gaze_target(bool p_enabled, const Vector3 &p_world_target = Vector3());
	void update_head_rotation(const Vector3 &p_head_euler_deg, float p_delta);
	Vector2 get_eye_angles_deg() const { return eye_angles_deg; }
	bool is_blinking() const { return blinking; }
	int get_reflex_blink_count() const { return reflex_blink_count; }

	void step_facial(float p_delta);

	HybridFacialController3D();
};

#endif // _3D_DISABLED
