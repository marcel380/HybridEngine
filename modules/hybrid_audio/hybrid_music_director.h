/**************************************************************************/
/*  hybrid_music_director.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/templates/hash_map.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

// #70: Interactive Multi-Stem Music Director with beat/bar quantized transitions & click-free crossfade.
class HybridMusicDirector : public Node {
	GDCLASS(HybridMusicDirector, Node);

private:
	struct StemLayer {
		StringName state_name;
		float current_gain = 0.0f;
		float target_gain = 0.0f;
		float fade_rate = 1.0f;
		NodePath player_path;
	};

	float bpm = 120.0f;
	int beats_per_bar = 4;
	double playhead_sec = 0.0;
	bool playing = false;
	StringName active_state = SNAME("Exploration");
	StringName pending_state;
	float pending_fade_sec = 1.0f;
	double pending_trigger_sec = -1.0;
	float external_duck_db = 0.0f;

	HashMap<StringName, StemLayer> stems;

	void _apply_target_state(const StringName &p_state, float p_fade_sec);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_bpm(float p_bpm) { bpm = CLAMP(p_bpm, 30.0f, 300.0f); }
	float get_bpm() const { return bpm; }

	void set_beats_per_bar(int p_beats) { beats_per_bar = CLAMP(p_beats, 1, 16); }
	int get_beats_per_bar() const { return beats_per_bar; }

	void set_external_duck_db(float p_db) { external_duck_db = CLAMP(p_db, -48.0f, 0.0f); }
	float get_external_duck_db() const { return external_duck_db; }

	void register_stem(const StringName &p_state_name, const NodePath &p_audio_player_path = NodePath());
	void start_music(const StringName &p_initial_state = SNAME("Exploration"));
	void stop_music();
	void request_state(const StringName &p_state_name, bool p_quantize_to_bar = true, float p_fade_sec = 1.0f);
	void step_music(float p_delta);

	StringName get_active_state() const { return active_state; }
	StringName get_pending_state() const { return pending_state; }
	float get_stem_gain(const StringName &p_state_name) const;
	double get_current_beat() const;
	int get_current_bar() const;
	double get_time_to_next_bar() const;

	HybridMusicDirector() = default;
};
