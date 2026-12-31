/**************************************************************************/
/*  hybrid_facial_controller_3d.cpp                                       */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_facial_controller_3d.h"

#ifndef _3D_DISABLED

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"
#include "servers/audio/audio_server.h"

HybridFacialController3D::HybridFacialController3D() {
	// Default ARKit/VRM standard logical expression bindings.
	map_expression(SNAME("happy"), SNAME("happy"));
	map_expression(SNAME("angry"), SNAME("angry"));
	map_expression(SNAME("surprised"), SNAME("surprised"));
	map_expression(SNAME("sad"), SNAME("sad"));
	map_expression(SNAME("blink"), SNAME("blink"));
}

float HybridFacialController3D::_randf() {
	rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
	return float((rng_state >> 32) & 0xFFFFFF) / float(0x1000000);
}

MeshInstance3D *HybridFacialController3D::_resolve_face_mesh() const {
	if (!is_inside_tree()) {
		return nullptr;
	}
	if (!face_mesh_path.is_empty()) {
		return Object::cast_to<MeshInstance3D>(get_node_or_null(face_mesh_path));
	}
	return Object::cast_to<MeshInstance3D>(get_parent());
}

void HybridFacialController3D::_apply_blendshape(MeshInstance3D *p_mesh, const StringName &p_name, float p_weight) const {
	if (!p_mesh) {
		return;
	}
	int idx = p_mesh->find_blend_shape_by_name(p_name);
	if (idx >= 0) {
		p_mesh->set_blend_shape_value(idx, CLAMP(p_weight, 0.0f, 1.0f));
	}
}

void HybridFacialController3D::map_expression(const StringName &p_logical_name, const StringName &p_blendshape_name) {
	ExprTrack t;
	if (expressions.has(p_logical_name)) {
		t = expressions[p_logical_name];
	}
	t.target_blendshape = p_blendshape_name;
	expressions[p_logical_name] = t;
}

void HybridFacialController3D::set_expression(const StringName &p_logical_name, float p_weight, float p_blend_time) {
	if (!expressions.has(p_logical_name)) {
		map_expression(p_logical_name, p_logical_name);
	}
	ExprTrack &t = expressions[p_logical_name];
	t.target_weight = CLAMP(p_weight, 0.0f, 1.0f);
	t.blend_speed = (p_blend_time > 0.005f) ? (1.0f / p_blend_time) : 1000.0f;
}

float HybridFacialController3D::get_expression_weight(const StringName &p_logical_name) const {
	return expressions.has(p_logical_name) ? expressions[p_logical_name].current_weight : 0.0f;
}

void HybridFacialController3D::clear_expressions() {
	for (KeyValue<StringName, ExprTrack> &E : expressions) {
		E.value.target_weight = 0.0f;
	}
}

void HybridFacialController3D::update_lip_sync_from_envelope(float p_rms, float p_low_band, float p_mid_band, float p_high_band) {
	float energy = CLAMP(p_rms * lip_sync_gain, 0.0f, 1.0f);
	float sum = MAX(0.001f, p_low_band + p_mid_band + p_high_band);
	float nl = p_low_band / sum;
	float nm = p_mid_band / sum;
	float nh = p_high_band / sum;

	float tgt[8] = {
		energy * CLAMP(nm * 1.15f + nl * 0.35f, 0.0f, 1.0f), // aa
		energy * CLAMP(nm * 0.70f + nh * 0.80f, 0.0f, 1.0f), // ee
		energy * CLAMP(nh * 1.35f, 0.0f, 1.0f),              // ih
		energy * CLAMP(nl * 0.85f + nm * 0.45f, 0.0f, 1.0f), // oh
		energy * CLAMP(nl * 1.35f, 0.0f, 1.0f),              // ou
		(energy > 0.03f && energy < 0.18f) ? (1.0f - energy * 4.0f) : 0.0f, // mbp
		energy * CLAMP((nh - 0.55f) * 1.6f, 0.0f, 1.0f),     // fv
		energy * CLAMP((nh - 0.65f) * 1.8f, 0.0f, 1.0f),     // st
	};
	for (int i = 0; i < 8; i++) {
		viseme_weights[i] = Math::lerp(viseme_weights[i], tgt[i], coarticulation_smooth);
	}
}

Dictionary HybridFacialController3D::analyze_pcm_frame(const PackedFloat32Array &p_samples, float p_sample_rate) {
	const int n = p_samples.size();
	if (n <= 4 || p_sample_rate <= 1.0f) {
		return get_viseme_weights();
	}
	const float *ptr = p_samples.ptr();
	double sum_sq = 0.0;
	int zero_crossings = 0;

	// Real 3-band continuous crossover filterbank (Low <650Hz, Mid 650-2200Hz, High >2200Hz) — zero frequency notches!
	const float dt = 1.0f / p_sample_rate;
	const float rc_low = 1.0f / (2.0f * float(Math::PI) * 650.0f);
	const float rc_mid = 1.0f / (2.0f * float(Math::PI) * 2200.0f);
	const float a_low = dt / (rc_low + dt);
	const float a_mid = dt / (rc_mid + dt);
	float y_low = 0.0f;
	float y_mid = 0.0f;
	double e_low = 0.0;
	double e_mid = 0.0;
	double e_high = 0.0;

	for (int i = 0; i < n; i++) {
		const float x = ptr[i];
		sum_sq += double(x) * double(x);
		if (i > 0 && ((ptr[i - 1] >= 0.0f && x < 0.0f) || (ptr[i - 1] < 0.0f && x >= 0.0f))) {
			zero_crossings++;
		}
		y_low += a_low * (x - y_low);
		y_mid += a_mid * (x - y_mid);
		const float band_low = y_low;
		const float band_mid = y_mid - y_low;
		const float band_high = x - y_mid;
		e_low += double(band_low) * double(band_low);
		e_mid += double(band_mid) * double(band_mid);
		e_high += double(band_high) * double(band_high);
	}
	float rms = float(Math::sqrt(sum_sq / double(n)));
	float zcr_hz = (float(zero_crossings) * 0.5f * p_sample_rate) / float(n);

	float b_low = float(Math::sqrt(e_low / double(n)));
	float b_mid = float(Math::sqrt(e_mid / double(n)));
	float b_high = float(Math::sqrt(e_high / double(n)));
	float total_b = MAX(1e-5f, b_low + b_mid + b_high);
	float nl = b_low / total_b;
	float nm = b_mid / total_b;
	float nh = b_high / total_b;

	float energy = CLAMP(rms * lip_sync_gain, 0.0f, 1.0f);
	float tgt[8] = {};
	if (energy < 0.04f) {
		tgt[5] = 0.25f; // closed/bilabial rest (mbp)
	} else if (zcr_hz > 2600.0f) {
		// High ZCR sibilant (S/T) vs labiodental fricative (F/V).
		tgt[7] = CLAMP(energy * 1.15f, 0.0f, 1.0f); // st
		tgt[6] = CLAMP(energy * 0.45f, 0.0f, 1.0f); // fv
	} else if (zcr_hz > 1700.0f && nh > 0.45f) {
		tgt[6] = CLAMP(energy * 1.05f, 0.0f, 1.0f); // fv
		tgt[2] = CLAMP(energy * 0.65f, 0.0f, 1.0f); // ih
	} else {
		// Voiced vowel formant classification (A/E/I/O/U).
		tgt[0] = energy * CLAMP(nm * 1.30f + nl * 0.25f, 0.0f, 1.0f); // aa (strong F1/F2 mid)
		tgt[1] = energy * CLAMP(nm * 0.65f + nh * 0.85f, 0.0f, 1.0f); // ee
		tgt[2] = energy * CLAMP(nh * 1.45f, 0.0f, 1.0f);              // ih (high F2/F3)
		tgt[3] = energy * CLAMP(nl * 0.75f + nm * 0.55f, 0.0f, 1.0f); // oh
		tgt[4] = energy * CLAMP(nl * 1.45f, 0.0f, 1.0f);              // ou (strong low F1)
	}

	for (int i = 0; i < 8; i++) {
		viseme_weights[i] = Math::lerp(viseme_weights[i], tgt[i], coarticulation_smooth);
	}
	Dictionary out = get_viseme_weights();
	out["rms"] = rms;
	out["zcr_hz"] = zcr_hz;
	out["low_band"] = nl;
	out["mid_band"] = nm;
	out["high_band"] = nh;
	return out;
}

Array HybridFacialController3D::bake_viseme_track(const PackedFloat32Array &p_pcm, float p_sample_rate, float p_fps) {
	Array track;
	const float fps = CLAMP(p_fps, 5.0f, 120.0f);
	const int frame_len = MAX(16, int(p_sample_rate / fps));
	const int total = p_pcm.size();
	for (int offset = 0; offset + 8 < total; offset += frame_len) {
		int slice_len = MIN(frame_len, total - offset);
		PackedFloat32Array slice;
		slice.resize(slice_len);
		for (int i = 0; i < slice_len; i++) {
			slice.set(i, p_pcm[offset + i]);
		}
		Dictionary frame = analyze_pcm_frame(slice, p_sample_rate);
		frame["time_sec"] = float(offset) / MAX(1.0f, p_sample_rate);
		track.push_back(frame);
	}
	return track;
}

void HybridFacialController3D::play_baked_viseme_track(const Array &p_track, float p_fps) {
	baked_viseme_track = p_track;
	baked_track_fps = CLAMP(p_fps, 5.0f, 120.0f);
	baked_track_time = 0.0f;
	playing_baked_track = !p_track.is_empty();
}

Dictionary HybridFacialController3D::get_viseme_weights() const {
	Dictionary d;
	d["aa"] = viseme_weights[0];
	d["ee"] = viseme_weights[1];
	d["ih"] = viseme_weights[2];
	d["oh"] = viseme_weights[3];
	d["ou"] = viseme_weights[4];
	d["mbp"] = viseme_weights[5];
	d["fv"] = viseme_weights[6];
	d["st"] = viseme_weights[7];
	return d;
}

void HybridFacialController3D::set_gaze_target(bool p_enabled, const Vector3 &p_world_target) {
	has_gaze_target = p_enabled;
	gaze_world_target = p_world_target;
}

void HybridFacialController3D::update_head_rotation(const Vector3 &p_head_euler_deg, float p_delta) {
	if (!head_rot_initialized) {
		prev_head_euler_deg = p_head_euler_deg;
		head_rot_initialized = true;
		return;
	}
	float dt = MAX(0.002f, p_delta);
	float ang_vel = float(p_head_euler_deg.distance_to(prev_head_euler_deg)) / dt;
	prev_head_euler_deg = p_head_euler_deg;
	if (ang_vel >= reflex_blink_deg_per_sec && !blinking) {
		blinking = true;
		blink_phase = 0.0f;
		reflex_blink_count++;
	}
}

void HybridFacialController3D::step_facial(float p_delta) {
	MeshInstance3D *mesh = _resolve_face_mesh();

	// 1. Random natural auto-blink.
	if (auto_blink_enabled) {
		if (!blinking) {
			blink_timer -= p_delta;
			if (blink_timer <= 0.0f) {
				blinking = true;
				blink_phase = 0.0f;
			}
		} else {
			blink_phase += p_delta * 7.5f;
			float bw = Math::sin(CLAMP(blink_phase, 0.0f, float(Math::PI)));
			if (expressions.has(SNAME("blink"))) {
				expressions[SNAME("blink")].current_weight = bw;
			}
			if (blink_phase >= float(Math::PI)) {
				blinking = false;
				blink_timer = Math::lerp(blink_interval_min, blink_interval_max, _randf());
				if (expressions.has(SNAME("blink"))) {
					expressions[SNAME("blink")].current_weight = 0.0f;
				}
			}
		}
	}

	// 2. Smooth expression blending.
	for (KeyValue<StringName, ExprTrack> &E : expressions) {
		if (E.key == SNAME("blink") && blinking) {
			_apply_blendshape(mesh, E.value.target_blendshape, E.value.current_weight);
			continue;
		}
		float step = CLAMP(E.value.blend_speed * p_delta, 0.0f, 1.0f);
		E.value.current_weight = Math::lerp(E.value.current_weight, E.value.target_weight, step);
		_apply_blendshape(mesh, E.value.target_blendshape, E.value.current_weight);
	}

	// 3. Optional pre-baked viseme track playback or live AudioServer peak sampling.
	static const char *VISEME_NAMES[8] = { "aa", "ee", "ih", "oh", "ou", "mbp", "fv", "st" };
	if (playing_baked_track && !baked_viseme_track.is_empty()) {
		baked_track_time += MAX(0.0f, p_delta);
		int fidx = int(baked_track_time * baked_track_fps);
		if (fidx >= baked_viseme_track.size()) {
			playing_baked_track = false;
		} else {
			Dictionary fd = baked_viseme_track[fidx];
			for (int i = 0; i < 8; i++) {
				viseme_weights[i] = Math::lerp(viseme_weights[i], float(fd.get(VISEME_NAMES[i], 0.0f)), coarticulation_smooth);
			}
		}
	} else if (lip_sync_enabled && AudioServer::get_singleton() && audio_bus_index < AudioServer::get_singleton()->get_bus_count()) {
		float db_l = AudioServer::get_singleton()->get_bus_peak_volume_left_db(audio_bus_index, 0);
		float db_r = AudioServer::get_singleton()->get_bus_peak_volume_right_db(audio_bus_index, 0);
		float peak = Math::db_to_linear(MAX(db_l, db_r));
		if (peak > 0.01f) {
			update_lip_sync_from_envelope(peak, 0.35f, 0.45f, 0.20f);
		}
	}

	for (int i = 0; i < 8; i++) {
		_apply_blendshape(mesh, StringName(VISEME_NAMES[i]), viseme_weights[i]);
	}

	// 4. T048: Micro-saccadic eye movement + gaze tracking.
	if (eye_saccades_enabled) {
		saccade_timer -= MAX(0.0f, p_delta);
		if (saccade_timer <= 0.0f) {
			saccade_timer = Math::lerp(0.35f, 1.45f, _randf());
			saccade_offset_deg = Vector2((_randf() * 2.0f - 1.0f) * 3.8f, (_randf() * 2.0f - 1.0f) * 2.2f);
		}
		Vector2 base_gaze;
		if (has_gaze_target && is_inside_tree()) {
			Vector3 local_t = to_local(gaze_world_target);
			if (local_t.length_squared() > real_t(1e-5)) {
				local_t.normalize();
				base_gaze.x = CLAMP(Math::rad_to_deg(Math::atan2(float(local_t.x), float(-local_t.z))), -28.0f, 28.0f);
				base_gaze.y = CLAMP(Math::rad_to_deg(Math::asin(CLAMP(float(local_t.y), -1.0f, 1.0f))), -18.0f, 18.0f);
			}
		}
		eye_target_deg = base_gaze + saccade_offset_deg;
		eye_angles_deg = eye_angles_deg.lerp(eye_target_deg, CLAMP(p_delta * 24.0f, 0.05f, 1.0f));
		_apply_blendshape(mesh, SNAME("lookLeft"), CLAMP(-eye_angles_deg.x / 25.0f, 0.0f, 1.0f));
		_apply_blendshape(mesh, SNAME("lookRight"), CLAMP(eye_angles_deg.x / 25.0f, 0.0f, 1.0f));
		_apply_blendshape(mesh, SNAME("lookUp"), CLAMP(eye_angles_deg.y / 18.0f, 0.0f, 1.0f));
		_apply_blendshape(mesh, SNAME("lookDown"), CLAMP(-eye_angles_deg.y / 18.0f, 0.0f, 1.0f));
	}
}

void HybridFacialController3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				set_process(true);
			}
		} break;
		case NOTIFICATION_PROCESS: {
			step_facial(float(get_process_delta_time()));
		} break;
	}
}

void HybridFacialController3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_face_mesh_path", "path"), &HybridFacialController3D::set_face_mesh_path);
	ClassDB::bind_method(D_METHOD("get_face_mesh_path"), &HybridFacialController3D::get_face_mesh_path);
	ClassDB::bind_method(D_METHOD("set_auto_blink_enabled", "enabled"), &HybridFacialController3D::set_auto_blink_enabled);
	ClassDB::bind_method(D_METHOD("is_auto_blink_enabled"), &HybridFacialController3D::is_auto_blink_enabled);
	ClassDB::bind_method(D_METHOD("set_lip_sync_enabled", "enabled"), &HybridFacialController3D::set_lip_sync_enabled);
	ClassDB::bind_method(D_METHOD("is_lip_sync_enabled"), &HybridFacialController3D::is_lip_sync_enabled);
	ClassDB::bind_method(D_METHOD("set_audio_bus_index", "bus_index"), &HybridFacialController3D::set_audio_bus_index);
	ClassDB::bind_method(D_METHOD("get_audio_bus_index"), &HybridFacialController3D::get_audio_bus_index);

	ClassDB::bind_method(D_METHOD("map_expression", "logical_name", "blendshape_name"), &HybridFacialController3D::map_expression);
	ClassDB::bind_method(D_METHOD("set_expression", "logical_name", "weight", "blend_time"), &HybridFacialController3D::set_expression, DEFVAL(0.15f));
	ClassDB::bind_method(D_METHOD("get_expression_weight", "logical_name"), &HybridFacialController3D::get_expression_weight);
	ClassDB::bind_method(D_METHOD("clear_expressions"), &HybridFacialController3D::clear_expressions);
	ClassDB::bind_method(D_METHOD("update_lip_sync_from_envelope", "rms", "low_band", "mid_band", "high_band"), &HybridFacialController3D::update_lip_sync_from_envelope, DEFVAL(0.3f), DEFVAL(0.5f), DEFVAL(0.2f));
	ClassDB::bind_method(D_METHOD("analyze_pcm_frame", "samples", "sample_rate"), &HybridFacialController3D::analyze_pcm_frame, DEFVAL(44100.0f));
	ClassDB::bind_method(D_METHOD("bake_viseme_track", "pcm", "sample_rate", "fps"), &HybridFacialController3D::bake_viseme_track, DEFVAL(44100.0f), DEFVAL(30.0f));
	ClassDB::bind_method(D_METHOD("play_baked_viseme_track", "track", "fps"), &HybridFacialController3D::play_baked_viseme_track, DEFVAL(30.0f));
	ClassDB::bind_method(D_METHOD("get_viseme_weights"), &HybridFacialController3D::get_viseme_weights);
	ClassDB::bind_method(D_METHOD("set_eye_saccades_enabled", "enabled"), &HybridFacialController3D::set_eye_saccades_enabled);
	ClassDB::bind_method(D_METHOD("is_eye_saccades_enabled"), &HybridFacialController3D::is_eye_saccades_enabled);
	ClassDB::bind_method(D_METHOD("set_gaze_target", "enabled", "world_target"), &HybridFacialController3D::set_gaze_target, DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("update_head_rotation", "head_euler_deg", "delta"), &HybridFacialController3D::update_head_rotation);
	ClassDB::bind_method(D_METHOD("get_eye_angles_deg"), &HybridFacialController3D::get_eye_angles_deg);
	ClassDB::bind_method(D_METHOD("is_blinking"), &HybridFacialController3D::is_blinking);
	ClassDB::bind_method(D_METHOD("get_reflex_blink_count"), &HybridFacialController3D::get_reflex_blink_count);
	ClassDB::bind_method(D_METHOD("step_facial", "delta"), &HybridFacialController3D::step_facial);

	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "face_mesh_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "MeshInstance3D"), "set_face_mesh_path", "get_face_mesh_path");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_blink_enabled"), "set_auto_blink_enabled", "is_auto_blink_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "lip_sync_enabled"), "set_lip_sync_enabled", "is_lip_sync_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "audio_bus_index", PROPERTY_HINT_RANGE, "0,16,1"), "set_audio_bus_index", "get_audio_bus_index");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "eye_saccades_enabled"), "set_eye_saccades_enabled", "is_eye_saccades_enabled");
}

#endif // _3D_DISABLED
