/**************************************************************************/
/*  hybrid_cutscene_director.h                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/vector.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

class HybridCutsceneDirector : public Node {
	GDCLASS(HybridCutsceneDirector, Node);

private:
	struct CutsceneCue {
		float time_sec = 0.0f;
		StringName cue_type;
		Dictionary payload;
		bool fired = false;
		bool operator<(const CutsceneCue &p_o) const { return time_sec < p_o.time_sec; }
	};

	// T050: Catmull-Rom / Hermite spline camera keyframe.
	struct SplineKey {
		float time_sec = 0.0f;
		Vector3 position;
		Vector3 look_target;
		float fov_deg = 70.0f;
		bool operator<(const SplineKey &p_o) const { return time_sec < p_o.time_sec; }
	};

	Vector<CutsceneCue> timeline;
	Vector<SplineKey> camera_spline;
	NodePath spline_camera_path;
	NodePath return_camera_rig_path;
	Vector2 rule_of_thirds_offset = Vector2(0.0f, 0.0f);
	float look_ahead_seconds = 0.25f;
	float handoff_blend_seconds = 0.5f;
	bool playing = false;
	bool paused = false;
	float current_time = 0.0f;
	float duration = 0.0f;
	bool skippable = true;

	static Vector3 _catmull_rom(const Vector3 &p0, const Vector3 &p1, const Vector3 &p2, const Vector3 &p3, float p_t);
	Vector3 _eval_spline_pos(float p_t) const;
	Vector3 _eval_spline_target(float p_t) const;
	float _eval_spline_fov(float p_t) const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void clear_timeline();
	void add_cue(float p_time_sec, const StringName &p_cue_type, const Dictionary &p_payload);
	void add_camera_cut(float p_time_sec, const NodePath &p_camera_path);
	void add_dialogue_cue(float p_time_sec, const String &p_speaker, const String &p_text);
	void add_ui_wipe_transition(float p_time_sec, const String &p_style = "persona_slash", float p_duration = 0.35f);

	// T050: Hermite / Catmull-Rom Spline Cutscene Camera API.
	void clear_camera_spline();
	void add_camera_spline_point(float p_time_sec, const Vector3 &p_pos, const Vector3 &p_look_target, float p_fov_deg = 70.0f);
	void set_spline_camera_path(const NodePath &p_path) { spline_camera_path = p_path; }
	NodePath get_spline_camera_path() const { return spline_camera_path; }
	void set_return_camera_rig_path(const NodePath &p_path) { return_camera_rig_path = p_path; }
	NodePath get_return_camera_rig_path() const { return return_camera_rig_path; }
	void set_rule_of_thirds_offset(const Vector2 &p_offset) { rule_of_thirds_offset = Vector2(CLAMP(float(p_offset.x), -0.35f, 0.35f), CLAMP(float(p_offset.y), -0.35f, 0.35f)); }
	Vector2 get_rule_of_thirds_offset() const { return rule_of_thirds_offset; }
	void set_look_ahead_seconds(float p_sec) { look_ahead_seconds = CLAMP(p_sec, 0.0f, 2.0f); }
	float get_look_ahead_seconds() const { return look_ahead_seconds; }
	void set_handoff_blend_seconds(float p_sec) { handoff_blend_seconds = CLAMP(p_sec, 0.0f, 3.0f); }
	float get_handoff_blend_seconds() const { return handoff_blend_seconds; }
	Dictionary sample_camera_spline(float p_time_sec) const;

	void play();
	void set_paused(bool p_paused);
	bool is_paused() const { return paused; }
	bool is_playing() const { return playing; }
	void skip_cutscene();
	void step_cutscene(float p_delta);

	float get_current_time() const { return current_time; }
	float get_duration() const { return duration; }
	int get_cue_count() const { return timeline.size(); }

	HybridCutsceneDirector() = default;
};

#endif // _3D_DISABLED
