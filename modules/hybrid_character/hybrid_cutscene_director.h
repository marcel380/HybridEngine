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

	Vector<CutsceneCue> timeline;
	bool playing = false;
	bool paused = false;
	float current_time = 0.0f;
	float duration = 0.0f;
	bool skippable = true;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void clear_timeline();
	void add_cue(float p_time_sec, const StringName &p_cue_type, const Dictionary &p_payload);
	void add_camera_cut(float p_time_sec, const NodePath &p_camera_path);
	void add_dialogue_cue(float p_time_sec, const String &p_speaker, const String &p_text);
	void add_ui_wipe_transition(float p_time_sec, const String &p_style = "persona_slash", float p_duration = 0.35f);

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
