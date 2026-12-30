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
	playing = false;
	paused = false;
	current_time = 0.0f;
	duration = 0.0f;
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
