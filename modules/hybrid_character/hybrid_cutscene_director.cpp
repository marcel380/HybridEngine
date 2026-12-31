/**************************************************************************/
/*  hybrid_cutscene_director.cpp                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_cutscene_director.h"

#ifndef _3D_DISABLED

#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"

void HybridCutsceneDirector::clear_timeline() {
	timeline.clear();
	camera_spline.clear();
	playing = false;
	paused = false;
	current_time = 0.0f;
	duration = 0.0f;
}

void HybridCutsceneDirector::clear_camera_spline() {
	camera_spline.clear();
}

void HybridCutsceneDirector::add_camera_spline_point(float p_time_sec, const Vector3 &p_pos, const Vector3 &p_look_target, float p_fov_deg) {
	SplineKey k;
	k.time_sec = MAX(0.0f, p_time_sec);
	k.position = p_pos;
	k.look_target = p_look_target;
	k.fov_deg = CLAMP(p_fov_deg, 15.0f, 130.0f);
	camera_spline.push_back(k);
	camera_spline.sort();
	duration = MAX(duration, k.time_sec);
}

Vector3 HybridCutsceneDirector::_catmull_rom(const Vector3 &p0, const Vector3 &p1, const Vector3 &p2, const Vector3 &p3, float p_t) {
	const float t = CLAMP(p_t, 0.0f, 1.0f);
	const float t2 = t * t;
	const float t3 = t2 * t;
	return (p1 * real_t(2.0f) +
				   (p2 - p0) * real_t(t) +
				   (p0 * real_t(2.0f) - p1 * real_t(5.0f) + p2 * real_t(4.0f) - p3) * real_t(t2) +
				   (-p0 + p1 * real_t(3.0f) - p2 * real_t(3.0f) + p3) * real_t(t3)) *
			real_t(0.5f);
}

Vector3 HybridCutsceneDirector::_eval_spline_pos(float p_t) const {
	const int n = camera_spline.size();
	if (n == 0) {
		return Vector3();
	}
	if (n == 1 || p_t <= camera_spline[0].time_sec) {
		return camera_spline[0].position;
	}
	if (p_t >= camera_spline[n - 1].time_sec) {
		return camera_spline[n - 1].position;
	}
	int seg = 0;
	for (int i = 0; i + 1 < n; i++) {
		if (p_t >= camera_spline[i].time_sec && p_t <= camera_spline[i + 1].time_sec) {
			seg = i;
			break;
		}
	}
	float span = MAX(1e-4f, camera_spline[seg + 1].time_sec - camera_spline[seg].time_sec);
	float u = CLAMP((p_t - camera_spline[seg].time_sec) / span, 0.0f, 1.0f);
	const Vector3 &p0 = camera_spline[MAX(0, seg - 1)].position;
	const Vector3 &p1 = camera_spline[seg].position;
	const Vector3 &p2 = camera_spline[seg + 1].position;
	const Vector3 &p3 = camera_spline[MIN(n - 1, seg + 2)].position;
	return _catmull_rom(p0, p1, p2, p3, u);
}

Vector3 HybridCutsceneDirector::_eval_spline_target(float p_t) const {
	const int n = camera_spline.size();
	if (n == 0) {
		return Vector3();
	}
	if (n == 1 || p_t <= camera_spline[0].time_sec) {
		return camera_spline[0].look_target;
	}
	if (p_t >= camera_spline[n - 1].time_sec) {
		return camera_spline[n - 1].look_target;
	}
	int seg = 0;
	for (int i = 0; i + 1 < n; i++) {
		if (p_t >= camera_spline[i].time_sec && p_t <= camera_spline[i + 1].time_sec) {
			seg = i;
			break;
		}
	}
	float span = MAX(1e-4f, camera_spline[seg + 1].time_sec - camera_spline[seg].time_sec);
	float u = CLAMP((p_t - camera_spline[seg].time_sec) / span, 0.0f, 1.0f);
	const Vector3 &p0 = camera_spline[MAX(0, seg - 1)].look_target;
	const Vector3 &p1 = camera_spline[seg].look_target;
	const Vector3 &p2 = camera_spline[seg + 1].look_target;
	const Vector3 &p3 = camera_spline[MIN(n - 1, seg + 2)].look_target;
	return _catmull_rom(p0, p1, p2, p3, u);
}

float HybridCutsceneDirector::_eval_spline_fov(float p_t) const {
	const int n = camera_spline.size();
	if (n == 0) {
		return 70.0f;
	}
	if (n == 1 || p_t <= camera_spline[0].time_sec) {
		return camera_spline[0].fov_deg;
	}
	if (p_t >= camera_spline[n - 1].time_sec) {
		return camera_spline[n - 1].fov_deg;
	}
	for (int i = 0; i + 1 < n; i++) {
		if (p_t >= camera_spline[i].time_sec && p_t <= camera_spline[i + 1].time_sec) {
			float span = MAX(1e-4f, camera_spline[i + 1].time_sec - camera_spline[i].time_sec);
			float u = CLAMP((p_t - camera_spline[i].time_sec) / span, 0.0f, 1.0f);
			return Math::lerp(camera_spline[i].fov_deg, camera_spline[i + 1].fov_deg, u);
		}
	}
	return camera_spline[n - 1].fov_deg;
}

Dictionary HybridCutsceneDirector::sample_camera_spline(float p_time_sec) const {
	Dictionary out;
	out["valid"] = !camera_spline.is_empty();
	if (camera_spline.is_empty()) {
		return out;
	}
	Vector3 pos = _eval_spline_pos(p_time_sec);
	Vector3 tgt = _eval_spline_target(p_time_sec + look_ahead_seconds);
	float fov = _eval_spline_fov(p_time_sec);

	Transform3D xf;
	xf.origin = pos;
	Vector3 dir = tgt - pos;
	if (dir.length_squared() > real_t(1e-5)) {
		Vector3 up = (Math::abs(dir.normalized().y) > real_t(0.98)) ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
		xf = xf.looking_at(tgt, up);
		// Rule-of-thirds framing angular offset.
		if (!rule_of_thirds_offset.is_zero_approx()) {
			float yaw_off = Math::deg_to_rad(fov * 0.5f * float(rule_of_thirds_offset.x));
			float pitch_off = Math::deg_to_rad(fov * 0.35f * float(rule_of_thirds_offset.y));
			xf.basis = xf.basis * Basis(Vector3(0, 1, 0), yaw_off) * Basis(Vector3(1, 0, 0), pitch_off);
		}
	}

	// Smooth physical handoff toward return_camera_rig_path in final handoff_blend_seconds.
	if (handoff_blend_seconds > 0.01f && duration > 0.01f && p_time_sec >= duration - handoff_blend_seconds && is_inside_tree() && !return_camera_rig_path.is_empty()) {
		if (Node3D *rig = Object::cast_to<Node3D>(get_node_or_null(return_camera_rig_path))) {
			float bt = CLAMP((p_time_sec - (duration - handoff_blend_seconds)) / handoff_blend_seconds, 0.0f, 1.0f);
			bt = bt * bt * (3.0f - 2.0f * bt);
			Transform3D rig_xf = rig->get_global_transform();
			xf.origin = xf.origin.lerp(rig_xf.origin, real_t(bt));
			Quaternion q_from = xf.basis.get_rotation_quaternion();
			Quaternion q_to = rig_xf.basis.get_rotation_quaternion();
			xf.basis = Basis(q_from.slerp(q_to, real_t(bt)));
		}
	}

	out["position"] = xf.origin;
	out["look_target"] = tgt;
	out["fov"] = fov;
	out["transform"] = xf;
	return out;
}

void HybridCutsceneDirector::add_cue(float p_time_sec, const StringName &p_cue_type, const Dictionary &p_payload) {
	CutsceneCue c;
	c.time_sec = MAX(0.0f, p_time_sec);
	c.cue_type = p_cue_type;
	c.payload = p_payload;
	timeline.push_back(c);
	timeline.sort();
	duration = MAX(duration, c.time_sec + 0.1f);
}

void HybridCutsceneDirector::add_camera_cut(float p_time_sec, const NodePath &p_camera_path) {
	Dictionary d;
	d["camera_path"] = p_camera_path;
	add_cue(p_time_sec, SNAME("camera_cut"), d);
}

void HybridCutsceneDirector::add_dialogue_cue(float p_time_sec, const String &p_speaker, const String &p_text) {
	Dictionary d;
	d["speaker"] = p_speaker;
	d["text"] = p_text;
	add_cue(p_time_sec, SNAME("dialogue"), d);
}

void HybridCutsceneDirector::add_ui_wipe_transition(float p_time_sec, const String &p_style, float p_duration) {
	Dictionary d;
	d["style"] = p_style;
	d["duration"] = p_duration;
	add_cue(p_time_sec, SNAME("ui_wipe"), d);
}

void HybridCutsceneDirector::play() {
	current_time = 0.0f;
	paused = false;
	playing = true;
	for (int i = 0; i < timeline.size(); i++) {
		timeline.write[i].fired = false;
	}
	set_process(true);
	emit_signal(SNAME("cutscene_started"));
}

void HybridCutsceneDirector::set_paused(bool p_paused) {
	paused = p_paused;
}

void HybridCutsceneDirector::skip_cutscene() {
	if (!playing || !skippable) {
		return;
	}
	playing = false;
	current_time = duration;
	set_process(false);
	emit_signal(SNAME("cutscene_skipped"));
	emit_signal(SNAME("cutscene_finished"));
}

void HybridCutsceneDirector::step_cutscene(float p_delta) {
	if (!playing || paused) {
		return;
	}
	current_time += MAX(0.0f, p_delta);
	if (!camera_spline.is_empty() && is_inside_tree() && !spline_camera_path.is_empty()) {
		if (Camera3D *scam = Object::cast_to<Camera3D>(get_node_or_null(spline_camera_path))) {
			Dictionary sp = sample_camera_spline(current_time);
			if (bool(sp.get("valid", false))) {
				scam->set_global_transform(sp["transform"]);
				scam->set_fov(float(sp["fov"]));
			}
		}
	}
	for (int i = 0; i < timeline.size(); i++) {
		if (!timeline[i].fired && timeline[i].time_sec <= current_time) {
			timeline.write[i].fired = true;
			const CutsceneCue &cue = timeline[i];
			if (cue.cue_type == SNAME("camera_cut") && is_inside_tree()) {
				NodePath cp = cue.payload.get("camera_path", NodePath());
				if (Camera3D *cam = Object::cast_to<Camera3D>(get_node_or_null(cp))) {
					cam->make_current();
				}
			}
			emit_signal(SNAME("cue_triggered"), cue.cue_type, cue.payload);
		}
	}
	if (current_time >= duration) {
		playing = false;
		set_process(false);
		emit_signal(SNAME("cutscene_finished"));
	}
}

void HybridCutsceneDirector::_notification(int p_what) {
	if (p_what == NOTIFICATION_PROCESS && playing && !paused) {
		step_cutscene(float(get_process_delta_time()));
	}
}

void HybridCutsceneDirector::_bind_methods() {
	ClassDB::bind_method(D_METHOD("clear_timeline"), &HybridCutsceneDirector::clear_timeline);
	ClassDB::bind_method(D_METHOD("add_cue", "time_sec", "cue_type", "payload"), &HybridCutsceneDirector::add_cue);
	ClassDB::bind_method(D_METHOD("add_camera_cut", "time_sec", "camera_path"), &HybridCutsceneDirector::add_camera_cut);
	ClassDB::bind_method(D_METHOD("add_dialogue_cue", "time_sec", "speaker", "text"), &HybridCutsceneDirector::add_dialogue_cue);
	ClassDB::bind_method(D_METHOD("add_ui_wipe_transition", "time_sec", "style", "duration"), &HybridCutsceneDirector::add_ui_wipe_transition, DEFVAL("persona_slash"), DEFVAL(0.35f));
	ClassDB::bind_method(D_METHOD("clear_camera_spline"), &HybridCutsceneDirector::clear_camera_spline);
	ClassDB::bind_method(D_METHOD("add_camera_spline_point", "time_sec", "position", "look_target", "fov_deg"), &HybridCutsceneDirector::add_camera_spline_point, DEFVAL(70.0f));
	ClassDB::bind_method(D_METHOD("set_spline_camera_path", "path"), &HybridCutsceneDirector::set_spline_camera_path);
	ClassDB::bind_method(D_METHOD("get_spline_camera_path"), &HybridCutsceneDirector::get_spline_camera_path);
	ClassDB::bind_method(D_METHOD("set_return_camera_rig_path", "path"), &HybridCutsceneDirector::set_return_camera_rig_path);
	ClassDB::bind_method(D_METHOD("get_return_camera_rig_path"), &HybridCutsceneDirector::get_return_camera_rig_path);
	ClassDB::bind_method(D_METHOD("set_rule_of_thirds_offset", "offset"), &HybridCutsceneDirector::set_rule_of_thirds_offset);
	ClassDB::bind_method(D_METHOD("get_rule_of_thirds_offset"), &HybridCutsceneDirector::get_rule_of_thirds_offset);
	ClassDB::bind_method(D_METHOD("set_look_ahead_seconds", "seconds"), &HybridCutsceneDirector::set_look_ahead_seconds);
	ClassDB::bind_method(D_METHOD("get_look_ahead_seconds"), &HybridCutsceneDirector::get_look_ahead_seconds);
	ClassDB::bind_method(D_METHOD("set_handoff_blend_seconds", "seconds"), &HybridCutsceneDirector::set_handoff_blend_seconds);
	ClassDB::bind_method(D_METHOD("get_handoff_blend_seconds"), &HybridCutsceneDirector::get_handoff_blend_seconds);
	ClassDB::bind_method(D_METHOD("sample_camera_spline", "time_sec"), &HybridCutsceneDirector::sample_camera_spline);
	ClassDB::bind_method(D_METHOD("play"), &HybridCutsceneDirector::play);
	ClassDB::bind_method(D_METHOD("set_paused", "paused"), &HybridCutsceneDirector::set_paused);
	ClassDB::bind_method(D_METHOD("is_paused"), &HybridCutsceneDirector::is_paused);
	ClassDB::bind_method(D_METHOD("is_playing"), &HybridCutsceneDirector::is_playing);
	ClassDB::bind_method(D_METHOD("skip_cutscene"), &HybridCutsceneDirector::skip_cutscene);
	ClassDB::bind_method(D_METHOD("step_cutscene", "delta"), &HybridCutsceneDirector::step_cutscene);
	ClassDB::bind_method(D_METHOD("get_current_time"), &HybridCutsceneDirector::get_current_time);
	ClassDB::bind_method(D_METHOD("get_duration"), &HybridCutsceneDirector::get_duration);
	ClassDB::bind_method(D_METHOD("get_cue_count"), &HybridCutsceneDirector::get_cue_count);

	ADD_SIGNAL(MethodInfo("cutscene_started"));
	ADD_SIGNAL(MethodInfo("cue_triggered", PropertyInfo(Variant::STRING_NAME, "cue_type"), PropertyInfo(Variant::DICTIONARY, "payload")));
	ADD_SIGNAL(MethodInfo("cutscene_skipped"));
	ADD_SIGNAL(MethodInfo("cutscene_finished"));
}

#endif // _3D_DISABLED
