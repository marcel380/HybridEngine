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

	// Formant-inspired vowel mapping (A/E/I/O/U).
	float tgt[5] = {
		energy * CLAMP(nm * 1.15f + nl * 0.35f, 0.0f, 1.0f), // aa
		energy * CLAMP(nm * 0.7f + nh * 0.8f, 0.0f, 1.0f),   // ee
		energy * CLAMP(nh * 1.35f, 0.0f, 1.0f),              // ih
		energy * CLAMP(nl * 0.85f + nm * 0.45f, 0.0f, 1.0f), // oh
		energy * CLAMP(nl * 1.35f, 0.0f, 1.0f),              // ou
	};
	for (int i = 0; i < 5; i++) {
		viseme_weights[i] = Math::lerp(viseme_weights[i], tgt[i], 0.45f);
	}
}

Dictionary HybridFacialController3D::get_viseme_weights() const {
	Dictionary d;
	d["aa"] = viseme_weights[0];
	d["ee"] = viseme_weights[1];
	d["ih"] = viseme_weights[2];
	d["oh"] = viseme_weights[3];
	d["ou"] = viseme_weights[4];
	return d;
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

	// 3. Optional real-time AudioServer bus peak Lip-Sync sampling.
	if (lip_sync_enabled && AudioServer::get_singleton() && audio_bus_index < AudioServer::get_singleton()->get_bus_count()) {
		float db_l = AudioServer::get_singleton()->get_bus_peak_volume_left_db(audio_bus_index, 0);
		float db_r = AudioServer::get_singleton()->get_bus_peak_volume_right_db(audio_bus_index, 0);
		float peak = Math::db_to_linear(MAX(db_l, db_r));
		if (peak > 0.01f) {
			update_lip_sync_from_envelope(peak, 0.35f, 0.45f, 0.20f);
		}
	}

	static const char *VISEME_NAMES[5] = { "aa", "ee", "ih", "oh", "ou" };
	for (int i = 0; i < 5; i++) {
		_apply_blendshape(mesh, StringName(VISEME_NAMES[i]), viseme_weights[i]);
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
	ClassDB::bind_method(D_METHOD("get_viseme_weights"), &HybridFacialController3D::get_viseme_weights);
	ClassDB::bind_method(D_METHOD("step_facial", "delta"), &HybridFacialController3D::step_facial);

	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "face_mesh_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "MeshInstance3D"), "set_face_mesh_path", "get_face_mesh_path");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_blink_enabled"), "set_auto_blink_enabled", "is_auto_blink_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "lip_sync_enabled"), "set_lip_sync_enabled", "is_lip_sync_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "audio_bus_index", PROPERTY_HINT_RANGE, "0,16,1"), "set_audio_bus_index", "get_audio_bus_index");
}

#endif // _3D_DISABLED
