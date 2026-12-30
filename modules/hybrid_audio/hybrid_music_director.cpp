/**************************************************************************/
/*  hybrid_music_director.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_music_director.h"

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

void HybridMusicDirector::register_stem(const StringName &p_state_name, const NodePath &p_audio_player_path) {
	ERR_FAIL_COND(p_state_name == StringName());
	StemLayer s;
	s.state_name = p_state_name;
	s.player_path = p_audio_player_path;
	s.current_gain = (p_state_name == active_state) ? 1.0f : 0.0f;
	s.target_gain = s.current_gain;
	stems[p_state_name] = s;
}

void HybridMusicDirector::_apply_target_state(const StringName &p_state, float p_fade_sec) {
	StringName prev = active_state;
	active_state = p_state;
	pending_state = StringName();
	pending_trigger_sec = -1.0;

	float rate = (p_fade_sec > 0.01f) ? (1.0f / p_fade_sec) : 100.0f;
	for (KeyValue<StringName, StemLayer> &E : stems) {
		E.value.target_gain = (E.key == active_state) ? 1.0f : 0.0f;
		E.value.fade_rate = rate;
	}
	if (prev != active_state) {
		emit_signal(SNAME("music_state_changed"), prev, active_state);
	}
}

void HybridMusicDirector::start_music(const StringName &p_initial_state) {
	if (!stems.has(p_initial_state)) {
		register_stem(p_initial_state);
	}
	playhead_sec = 0.0;
	playing = true;
	active_state = p_initial_state;
	pending_state = StringName();
	pending_trigger_sec = -1.0;
	for (KeyValue<StringName, StemLayer> &E : stems) {
		E.value.current_gain = (E.key == active_state) ? 1.0f : 0.0f;
		E.value.target_gain = E.value.current_gain;
	}
}

void HybridMusicDirector::stop_music() {
	playing = false;
	pending_state = StringName();
	pending_trigger_sec = -1.0;
}

double HybridMusicDirector::get_current_beat() const {
	return playhead_sec * (double(bpm) / 60.0);
}

int HybridMusicDirector::get_current_bar() const {
	return int(Math::floor(get_current_beat() / double(MAX(1, beats_per_bar))));
}

double HybridMusicDirector::get_time_to_next_bar() const {
	double bar_sec = (60.0 / double(bpm)) * double(MAX(1, beats_per_bar));
	double pos_in_bar = Math::fposmod(playhead_sec, bar_sec);
	double rem = bar_sec - pos_in_bar;
	return (rem < 0.001) ? bar_sec : rem;
}

void HybridMusicDirector::request_state(const StringName &p_state_name, bool p_quantize_to_bar, float p_fade_sec) {
	if (!stems.has(p_state_name)) {
		register_stem(p_state_name);
	}
	if (!playing || !p_quantize_to_bar) {
		_apply_target_state(p_state_name, p_fade_sec);
		return;
	}
	pending_state = p_state_name;
	pending_fade_sec = MAX(0.05f, p_fade_sec);
	pending_trigger_sec = playhead_sec + get_time_to_next_bar();
	emit_signal(SNAME("transition_scheduled"), p_state_name, pending_trigger_sec - playhead_sec);
}

void HybridMusicDirector::step_music(float p_delta) {
	if (!playing) {
		return;
	}
	double dt = MAX(0.0, double(p_delta));
	int old_bar = get_current_bar();
	playhead_sec += dt;
	int new_bar = get_current_bar();

	if (new_bar != old_bar) {
		emit_signal(SNAME("bar_reached"), new_bar);
	}

	if (pending_state != StringName() && pending_trigger_sec >= 0.0 && playhead_sec >= pending_trigger_sec - 0.0005) {
		_apply_target_state(pending_state, pending_fade_sec);
	}

	// Smooth click-free linear-gain crossfade + optional live AudioStreamPlayer volume update.
	float duck_lin = Math::db_to_linear(external_duck_db);
	for (KeyValue<StringName, StemLayer> &E : stems) {
		StemLayer &s = E.value;
		if (s.current_gain < s.target_gain) {
			s.current_gain = MIN(s.target_gain, s.current_gain + s.fade_rate * float(dt));
		} else if (s.current_gain > s.target_gain) {
			s.current_gain = MAX(s.target_gain, s.current_gain - s.fade_rate * float(dt));
		}
		if (!s.player_path.is_empty() && is_inside_tree()) {
			if (Node *p = get_node_or_null(s.player_path)) {
				float eff = MAX(0.0001f, s.current_gain * duck_lin);
				p->set(SNAME("volume_db"), Math::linear_to_db(eff));
			}
		}
	}
}

float HybridMusicDirector::get_stem_gain(const StringName &p_state_name) const {
	return stems.has(p_state_name) ? stems[p_state_name].current_gain : 0.0f;
}

void HybridMusicDirector::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && !Engine::get_singleton()->is_editor_hint()) {
		set_process(true);
	} else if (p_what == NOTIFICATION_PROCESS && !Engine::get_singleton()->is_editor_hint()) {
		if (playing) {
			step_music(float(get_process_delta_time()));
		}
	}
}

void HybridMusicDirector::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_bpm", "bpm"), &HybridMusicDirector::set_bpm);
	ClassDB::bind_method(D_METHOD("get_bpm"), &HybridMusicDirector::get_bpm);
	ClassDB::bind_method(D_METHOD("set_beats_per_bar", "beats"), &HybridMusicDirector::set_beats_per_bar);
	ClassDB::bind_method(D_METHOD("get_beats_per_bar"), &HybridMusicDirector::get_beats_per_bar);
	ClassDB::bind_method(D_METHOD("set_external_duck_db", "db"), &HybridMusicDirector::set_external_duck_db);
	ClassDB::bind_method(D_METHOD("get_external_duck_db"), &HybridMusicDirector::get_external_duck_db);
	ClassDB::bind_method(D_METHOD("register_stem", "state_name", "audio_player_path"), &HybridMusicDirector::register_stem, DEFVAL(NodePath()));
	ClassDB::bind_method(D_METHOD("start_music", "initial_state"), &HybridMusicDirector::start_music, DEFVAL(SNAME("Exploration")));
	ClassDB::bind_method(D_METHOD("stop_music"), &HybridMusicDirector::stop_music);
	ClassDB::bind_method(D_METHOD("request_state", "state_name", "quantize_to_bar", "fade_sec"), &HybridMusicDirector::request_state, DEFVAL(true), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("step_music", "delta"), &HybridMusicDirector::step_music);
	ClassDB::bind_method(D_METHOD("get_active_state"), &HybridMusicDirector::get_active_state);
	ClassDB::bind_method(D_METHOD("get_pending_state"), &HybridMusicDirector::get_pending_state);
	ClassDB::bind_method(D_METHOD("get_stem_gain", "state_name"), &HybridMusicDirector::get_stem_gain);
	ClassDB::bind_method(D_METHOD("get_current_beat"), &HybridMusicDirector::get_current_beat);
	ClassDB::bind_method(D_METHOD("get_current_bar"), &HybridMusicDirector::get_current_bar);
	ClassDB::bind_method(D_METHOD("get_time_to_next_bar"), &HybridMusicDirector::get_time_to_next_bar);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bpm", PROPERTY_HINT_RANGE, "30.0,300.0,1.0"), "set_bpm", "get_bpm");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "beats_per_bar", PROPERTY_HINT_RANGE, "1,16,1"), "set_beats_per_bar", "get_beats_per_bar");

	ADD_SIGNAL(MethodInfo("music_state_changed", PropertyInfo(Variant::STRING_NAME, "old_state"), PropertyInfo(Variant::STRING_NAME, "new_state")));
	ADD_SIGNAL(MethodInfo("transition_scheduled", PropertyInfo(Variant::STRING_NAME, "target_state"), PropertyInfo(Variant::FLOAT, "delay_sec")));
	ADD_SIGNAL(MethodInfo("bar_reached", PropertyInfo(Variant::INT, "bar_index")));
}
