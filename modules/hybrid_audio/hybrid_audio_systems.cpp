/**************************************************************************/
/*  hybrid_audio_systems.cpp                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#include "hybrid_audio_systems.h"

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

// ======================== HybridSurfaceAudio (#73) ========================

HybridSurfaceAudio::HybridSurfaceAudio() {
	surface_sound_bank[SNAME("grass")] = "sfx_step_grass";
	surface_sound_bank[SNAME("rock")] = "sfx_step_rock";
	surface_sound_bank[SNAME("wood")] = "sfx_step_wood";
	surface_sound_bank[SNAME("metal")] = "sfx_step_metal";
	surface_sound_bank[SNAME("sand")] = "sfx_step_sand";
	surface_sound_bank[SNAME("snow")] = "sfx_step_snow";
	surface_sound_bank[SNAME("water")] = "sfx_step_water_splash";
}

void HybridSurfaceAudio::register_surface_sound(const StringName &p_surface_tag, const String &p_sound_id) {
	surface_sound_bank[p_surface_tag] = p_sound_id;
}

String HybridSurfaceAudio::get_surface_sound(const StringName &p_surface_tag) const {
	return surface_sound_bank.has(p_surface_tag) ? surface_sound_bank[p_surface_tag] : String("sfx_step_default");
}

StringName HybridSurfaceAudio::resolve_surface_at(const Vector3 &p_world_pos, Node *p_collider, Node *p_water, Node *p_terrain) const {
	if (p_water && p_water->has_method(SNAME("get_water_height_at"))) {
		float wy = float(p_water->call(SNAME("get_water_height_at"), p_world_pos));
		if (float(p_world_pos.y) <= wy + 0.15f) {
			return SNAME("water");
		}
	}
	if (p_collider && p_collider->has_meta(SNAME("surface_type"))) {
		return StringName(String(p_collider->get_meta(SNAME("surface_type"))).to_lower());
	}
	if (p_terrain) {
		Variant snow = p_terrain->get(SNAME("snow_amount"));
		if ((snow.get_type() == Variant::FLOAT || snow.get_type() == Variant::INT) && float(snow) > 0.45f) {
			return SNAME("snow");
		}
		if (p_terrain->has_method(SNAME("get_normal_at"))) {
			Vector3 n = Vector3(p_terrain->call(SNAME("get_normal_at"), p_world_pos));
			if (float(n.y) < 0.72f) {
				return SNAME("rock");
			}
		}
		return SNAME("grass");
	}
	return SNAME("rock");
}

void HybridSurfaceAudio::bind_terrain_layer_bank(int p_layer_index, const String &p_bank_id) {
	terrain_layer_banks[p_layer_index] = p_bank_id;
}

String HybridSurfaceAudio::get_terrain_layer_bank(int p_layer_index) const {
	return terrain_layer_banks.has(p_layer_index) ? terrain_layer_banks[p_layer_index] : String("sfx_step_default");
}

Dictionary HybridSurfaceAudio::get_terrain_layer_mappings() const {
	Dictionary d;
	for (const KeyValue<int, String> &kv : terrain_layer_banks) {
		d[kv.key] = kv.value;
	}
	return d;
}

void HybridSurfaceAudio::_bind_methods() {
	ClassDB::bind_method(D_METHOD("register_surface_sound", "surface_tag", "sound_id"), &HybridSurfaceAudio::register_surface_sound);
	ClassDB::bind_method(D_METHOD("get_surface_sound", "surface_tag"), &HybridSurfaceAudio::get_surface_sound);
	ClassDB::bind_method(D_METHOD("resolve_surface_at", "world_pos", "collider", "water", "terrain"), &HybridSurfaceAudio::resolve_surface_at, DEFVAL(Variant()), DEFVAL(Variant()), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("bind_terrain_layer_bank", "layer_index", "bank_id"), &HybridSurfaceAudio::bind_terrain_layer_bank);
	ClassDB::bind_method(D_METHOD("get_terrain_layer_bank", "layer_index"), &HybridSurfaceAudio::get_terrain_layer_bank);
	ClassDB::bind_method(D_METHOD("get_terrain_layer_mappings"), &HybridSurfaceAudio::get_terrain_layer_mappings);
}

// ======================== HybridVoiceManager (#74) ========================

void HybridVoiceManager::_start_next_voice() {
	if (queue.is_empty()) {
		speaking = false;
		current_duck_db = 0.0f;
		if (!music_director_path.is_empty() && is_inside_tree()) {
			if (Node *md = get_node_or_null(music_director_path)) {
				md->call(SNAME("set_external_duck_db"), 0.0f);
			}
		}
		emit_signal(SNAME("ducking_changed"), 0.0f);
		emit_signal(SNAME("subtitle_hidden"));
		return;
	}
	// Pick highest priority entry in queue.
	uint32_t best = 0;
	for (uint32_t i = 1; i < queue.size(); i++) {
		if (queue[i].priority > queue[best].priority) {
			best = i;
		}
	}
	current_voice = queue[best];
	queue.remove_at(best);
	speaking = true;
	remaining_sec = MAX(0.1f, current_voice.duration_sec);
	current_duck_db = duck_db;
	if (!music_director_path.is_empty() && is_inside_tree()) {
		if (Node *md = get_node_or_null(music_director_path)) {
			md->call(SNAME("set_external_duck_db"), current_duck_db);
		}
	}
	emit_signal(SNAME("ducking_changed"), current_duck_db);
	emit_signal(SNAME("subtitle_shown"), current_voice.speaker, current_voice.text, current_voice.duration_sec);
}

void HybridVoiceManager::enqueue_voice(const String &p_speaker, const String &p_text, float p_duration_sec, int p_priority) {
	VoiceEntry e;
	e.speaker = p_speaker;
	e.text = p_text;
	e.duration_sec = MAX(0.1f, p_duration_sec);
	e.priority = p_priority;
	queue.push_back(e);
	if (!speaking) {
		_start_next_voice();
	}
}

void HybridVoiceManager::step_voices(float p_delta) {
	if (!speaking) {
		return;
	}
	remaining_sec -= MAX(0.0f, p_delta);
	if (remaining_sec <= 0.0f) {
		_start_next_voice();
	}
}

Dictionary HybridVoiceManager::get_current_subtitle() const {
	Dictionary d;
	d["active"] = speaking;
	if (speaking) {
		d["speaker"] = current_voice.speaker;
		d["text"] = current_voice.text;
		d["remaining_sec"] = remaining_sec;
	}
	return d;
}

void HybridVoiceManager::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && !Engine::get_singleton()->is_editor_hint()) {
		set_process(true);
	} else if (p_what == NOTIFICATION_PROCESS && !Engine::get_singleton()->is_editor_hint()) {
		if (speaking) {
			step_voices(float(get_process_delta_time()));
		}
	}
}

Dictionary HybridVoiceManager::emit_directional_cc_event(const String &p_description, const Vector3 &p_source_pos, const Vector3 &p_listener_pos, const Vector3 &p_listener_forward, const Vector3 &p_listener_right, int p_severity) {
	Vector3 delta = p_source_pos - p_listener_pos;
	const float dist = float(delta.length());
	delta.y = 0.0;
	Vector3 dir = delta.length_squared() > real_t(1e-4) ? delta.normalized() : p_listener_forward.normalized();
	const float fwd_dot = float(dir.dot(p_listener_forward.normalized()));
	const float right_dot = float(dir.dot(p_listener_right.normalized()));
	const float angle_deg = Math::rad_to_deg(Math::atan2(right_dot, fwd_dot));

	String sector = "Front";
	if (angle_deg >= -22.5f && angle_deg < 22.5f) {
		sector = "Front";
	} else if (angle_deg >= 22.5f && angle_deg < 67.5f) {
		sector = "Front-Right";
	} else if (angle_deg >= 67.5f && angle_deg < 112.5f) {
		sector = "Right";
	} else if (angle_deg >= 112.5f && angle_deg < 157.5f) {
		sector = "Back-Right";
	} else if (angle_deg <= -22.5f && angle_deg > -67.5f) {
		sector = "Front-Left";
	} else if (angle_deg <= -67.5f && angle_deg > -112.5f) {
		sector = "Left";
	} else if (angle_deg <= -112.5f && angle_deg > -157.5f) {
		sector = "Back-Left";
	} else {
		sector = "Back";
	}

	Dictionary ev;
	ev["description"] = p_description;
	ev["direction_label"] = sector;
	ev["angle_deg"] = angle_deg;
	ev["distance_m"] = dist;
	ev["severity"] = p_severity;
	emit_signal(SNAME("directional_cc_event"), ev);
	return ev;
}

int HybridVoiceManager::import_voices_csv(const String &p_csv_text) {
	PackedStringArray lines = p_csv_text.split("\n", false);
	int count = 0;
	for (int i = 0; i < lines.size(); i++) {
		String ln = lines[i].strip_edges();
		if (ln.is_empty() || ln.begins_with("#")) {
			continue;
		}
		PackedStringArray cols = ln.split(",");
		if (cols.size() < 3) {
			continue;
		}
		String id = cols[0].strip_edges();
		if (i == 0 && id.to_lower() == "dialogue_id") {
			continue;
		}
		Dictionary entry;
		entry["dialogue_id"] = id;
		entry["subtitle"] = cols[1].strip_edges();
		entry["audio_path"] = cols[2].strip_edges();
		entry["estimated_duration_sec"] = estimate_subtitle_duration(String(entry["subtitle"]));
		imported_voice_bank[StringName(id)] = entry;
		count++;
	}
	return count;
}

Dictionary HybridVoiceManager::get_imported_voice(const StringName &p_dialogue_id) const {
	return imported_voice_bank.has(p_dialogue_id) ? imported_voice_bank[p_dialogue_id] : Dictionary();
}

float HybridVoiceManager::estimate_subtitle_duration(const String &p_text, float p_words_per_min) {
	const PackedStringArray words = p_text.strip_edges().split(" ", false);
	const float wpm = MAX(60.0f, p_words_per_min);
	const float sec = (float(words.size()) / wpm) * 60.0f + 0.65f;
	return CLAMP(sec, 1.2f, 15.0f);
}

float HybridVoiceManager::enqueue_auto_timed_subtitle(const String &p_speaker, const String &p_text, int p_priority) {
	const float dur = estimate_subtitle_duration(p_text);
	enqueue_voice(p_speaker, p_text, dur, p_priority);
	return dur;
}

void HybridVoiceManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_duck_db", "db"), &HybridVoiceManager::set_duck_db);
	ClassDB::bind_method(D_METHOD("get_duck_db"), &HybridVoiceManager::get_duck_db);
	ClassDB::bind_method(D_METHOD("set_music_director_path", "path"), &HybridVoiceManager::set_music_director_path);
	ClassDB::bind_method(D_METHOD("get_music_director_path"), &HybridVoiceManager::get_music_director_path);
	ClassDB::bind_method(D_METHOD("enqueue_voice", "speaker", "text", "duration_sec", "priority"), &HybridVoiceManager::enqueue_voice, DEFVAL(2.5f), DEFVAL(0));
	ClassDB::bind_method(D_METHOD("step_voices", "delta"), &HybridVoiceManager::step_voices);
	ClassDB::bind_method(D_METHOD("is_speaking"), &HybridVoiceManager::is_speaking);
	ClassDB::bind_method(D_METHOD("get_current_duck_db"), &HybridVoiceManager::get_current_duck_db);
	ClassDB::bind_method(D_METHOD("get_current_subtitle"), &HybridVoiceManager::get_current_subtitle);
	ClassDB::bind_method(D_METHOD("get_queue_size"), &HybridVoiceManager::get_queue_size);
	ClassDB::bind_method(D_METHOD("emit_directional_cc_event", "description", "source_pos", "listener_pos", "listener_forward", "listener_right", "severity"), &HybridVoiceManager::emit_directional_cc_event, DEFVAL(Vector3(0, 0, -1)), DEFVAL(Vector3(1, 0, 0)), DEFVAL(1));
	ClassDB::bind_method(D_METHOD("import_voices_csv", "csv_text"), &HybridVoiceManager::import_voices_csv);
	ClassDB::bind_method(D_METHOD("get_imported_voice", "dialogue_id"), &HybridVoiceManager::get_imported_voice);
	ClassDB::bind_static_method("HybridVoiceManager", D_METHOD("estimate_subtitle_duration", "text", "words_per_min"), &HybridVoiceManager::estimate_subtitle_duration, DEFVAL(150.0f));
	ClassDB::bind_method(D_METHOD("enqueue_auto_timed_subtitle", "speaker", "text", "priority"), &HybridVoiceManager::enqueue_auto_timed_subtitle, DEFVAL(0));

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "duck_db", PROPERTY_HINT_RANGE, "-36.0,0.0,0.5,suffix:dB"), "set_duck_db", "get_duck_db");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "music_director_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HybridMusicDirector"), "set_music_director_path", "get_music_director_path");

	ADD_SIGNAL(MethodInfo("subtitle_shown", PropertyInfo(Variant::STRING, "speaker"), PropertyInfo(Variant::STRING, "text"), PropertyInfo(Variant::FLOAT, "duration")));
	ADD_SIGNAL(MethodInfo("subtitle_hidden"));
	ADD_SIGNAL(MethodInfo("ducking_changed", PropertyInfo(Variant::FLOAT, "duck_db")));
	ADD_SIGNAL(MethodInfo("directional_cc_event", PropertyInfo(Variant::DICTIONARY, "event")));
}

#ifndef _3D_DISABLED
// ======================== HybridSoundPool3D v2 (#75 + T066 Virtualization) ========================

void HybridSoundPool3D::_rebalance_virtual_voices(const Vector3 &p_listener_pos) {
	last_listener_pos = p_listener_pos;
	// Score every voice by priority & proximity; top max_voices become active, rest stay virtualized with synchronized clocks.
	LocalVector<int> order;
	order.resize(voices.size());
	for (uint32_t i = 0; i < voices.size(); i++) {
		order[i] = int(i);
	}
	auto score_of = [&](int idx) -> float {
		const ActiveVoice &v = voices[uint32_t(idx)];
		return float(v.priority) * 100.0f - float(v.position.distance_to(p_listener_pos));
	};
	// Simple descending selection/insertion sort (typical voice count <= 128).
	for (uint32_t i = 1; i < order.size(); i++) {
		int key = order[i];
		float ks = score_of(key);
		int j = int(i) - 1;
		while (j >= 0 && score_of(order[uint32_t(j)]) < ks) {
			order[uint32_t(j + 1)] = order[uint32_t(j)];
			j--;
		}
		order[uint32_t(j + 1)] = key;
	}
	for (uint32_t rank = 0; rank < order.size(); rank++) {
		voices[uint32_t(order[rank])].is_virtual = (int(rank) >= max_voices);
	}
}

int HybridSoundPool3D::play_sound_3d(const StringName &p_sound_id, const Vector3 &p_world_pos, const Vector3 &p_listener_pos, int p_priority, float p_duration_sec) {
	ActiveVoice v;
	v.handle = next_handle++;
	v.sound_id = p_sound_id;
	v.position = p_world_pos;
	v.priority = p_priority;
	v.duration_sec = MAX(0.05f, p_duration_sec);
	v.elapsed_sec = 0.0f;
	v.remaining_sec = v.duration_sec;
	v.is_virtual = false;
	voices.push_back(v);
	_rebalance_virtual_voices(p_listener_pos);
	return v.handle;
}

void HybridSoundPool3D::step_pool(float p_delta, const Vector3 &p_listener_pos) {
	const float dt = MAX(0.0f, p_delta);
	for (int i = int(voices.size()) - 1; i >= 0; i--) {
		voices[uint32_t(i)].elapsed_sec += dt;
		voices[uint32_t(i)].remaining_sec -= dt;
		if (voices[uint32_t(i)].remaining_sec <= 0.0f) {
			voices.remove_at(uint32_t(i));
		}
	}
	const bool has_custom_listener = Math::abs(p_listener_pos.x) < real_t(1e8);
	_rebalance_virtual_voices(has_custom_listener ? p_listener_pos : last_listener_pos);
}

bool HybridSoundPool3D::update_voice_position(int p_handle, const Vector3 &p_new_pos) {
	for (uint32_t i = 0; i < voices.size(); i++) {
		if (voices[i].handle == p_handle) {
			voices[i].position = p_new_pos;
			return true;
		}
	}
	return false;
}

int HybridSoundPool3D::get_active_voice_count() const {
	int cnt = 0;
	for (uint32_t i = 0; i < voices.size(); i++) {
		if (!voices[i].is_virtual) {
			cnt++;
		}
	}
	return cnt;
}

int HybridSoundPool3D::get_virtual_voice_count() const {
	int cnt = 0;
	for (uint32_t i = 0; i < voices.size(); i++) {
		if (voices[i].is_virtual) {
			cnt++;
		}
	}
	return cnt;
}

Dictionary HybridSoundPool3D::get_voice_state(int p_handle) const {
	Dictionary d;
	for (uint32_t i = 0; i < voices.size(); i++) {
		if (voices[i].handle == p_handle) {
			d["found"] = true;
			d["handle"] = voices[i].handle;
			d["sound_id"] = voices[i].sound_id;
			d["is_virtual"] = voices[i].is_virtual;
			d["elapsed_sec"] = voices[i].elapsed_sec;
			d["remaining_sec"] = voices[i].remaining_sec;
			return d;
		}
	}
	d["found"] = false;
	return d;
}

void HybridSoundPool3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_max_voices", "max_voices"), &HybridSoundPool3D::set_max_voices);
	ClassDB::bind_method(D_METHOD("get_max_voices"), &HybridSoundPool3D::get_max_voices);
	ClassDB::bind_method(D_METHOD("play_sound_3d", "sound_id", "world_pos", "listener_pos", "priority", "duration_sec"), &HybridSoundPool3D::play_sound_3d, DEFVAL(0), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("step_pool", "delta", "listener_pos"), &HybridSoundPool3D::step_pool, DEFVAL(Vector3(1e9, 1e9, 1e9)));
	ClassDB::bind_method(D_METHOD("update_voice_position", "handle", "new_pos"), &HybridSoundPool3D::update_voice_position);
	ClassDB::bind_method(D_METHOD("get_active_voice_count"), &HybridSoundPool3D::get_active_voice_count);
	ClassDB::bind_method(D_METHOD("get_virtual_voice_count"), &HybridSoundPool3D::get_virtual_voice_count);
	ClassDB::bind_method(D_METHOD("get_voice_state", "handle"), &HybridSoundPool3D::get_voice_state);
	ClassDB::bind_method(D_METHOD("clear_pool"), &HybridSoundPool3D::clear_pool);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_voices", PROPERTY_HINT_RANGE, "1,128,1"), "set_max_voices", "get_max_voices");
}
#endif // _3D_DISABLED

// ======================== HybridAmbientSoundscape (#76 + #77) ========================

void HybridAmbientSoundscape::set_mix_profile(MixProfile p_profile) {
	mix_profile = p_profile;
	emit_signal(SNAME("mix_profile_changed"), int(mix_profile));
}

Dictionary HybridAmbientSoundscape::get_mix_profile_settings() const {
	Dictionary d;
	d["profile"] = int(mix_profile);
	switch (mix_profile) {
		case PROFILE_NIGHT_MODE:
			d["dynamic_range_db"] = 18.0f;
			d["compressor_ratio"] = 6.0f;
			d["bass_trim_db"] = -4.5f;
			d["hrtf_width"] = 0.85f;
			break;
		case PROFILE_SPEAKERS:
			d["dynamic_range_db"] = 36.0f;
			d["compressor_ratio"] = 2.0f;
			d["bass_trim_db"] = 0.0f;
			d["hrtf_width"] = 0.65f;
			break;
		case PROFILE_HEADPHONES_3D:
		default:
			d["dynamic_range_db"] = 48.0f;
			d["compressor_ratio"] = 1.4f;
			d["bass_trim_db"] = 0.0f;
			d["hrtf_width"] = 1.0f;
			break;
	}
	return d;
}

Dictionary HybridAmbientSoundscape::update_from_weather(float p_time_of_day, int p_weather_preset, float p_wind_strength) {
	float h = Math::fposmod(p_time_of_day, 24.0f);
	bool is_day = (h >= 6.5f && h < 19.5f);
	// HybridSkyWeather3D presets: 0=CLEAR, 1=CLOUDY, 2=RAIN, 3=STORM, 4=SNOW, 5=DENSE_FOG.
	rain_gain = (p_weather_preset == 2) ? 0.75f : ((p_weather_preset == 3) ? 1.0f : 0.0f);
	thunder_gain = (p_weather_preset == 3) ? 0.90f : 0.0f;
	wind_gain = CLAMP(p_wind_strength, 0.05f, 1.0f);
	day_birds_gain = (is_day && rain_gain < 0.2f && p_weather_preset != 4) ? 0.65f : 0.05f;
	night_crickets_gain = (!is_day && rain_gain < 0.2f && p_weather_preset != 4) ? 0.60f : 0.0f;

	Dictionary out;
	out["wind"] = wind_gain;
	out["rain"] = rain_gain;
	out["thunder"] = thunder_gain;
	out["day_birds"] = day_birds_gain;
	out["night_crickets"] = night_crickets_gain;
	return out;
}

Dictionary HybridAmbientSoundscape::sync_with_sky_weather(Node *p_sky_weather) {
	float h = 12.0f;
	int wp = 0;
	float wind = 0.3f;
	if (p_sky_weather) {
		Variant vh = p_sky_weather->get(SNAME("time_of_day"));
		if (vh.get_type() == Variant::FLOAT || vh.get_type() == Variant::INT) {
			h = float(vh);
		}
		Variant vwp = p_sky_weather->get(SNAME("weather_preset"));
		if (vwp.get_type() == Variant::INT) {
			wp = int(vwp);
		}
	}
	return update_from_weather(h, wp, wind);
}

void HybridAmbientSoundscape::bind_biome_soundscape(int p_biome_id, float p_wind_gain, float p_rain_gain, const String &p_ambience_track) {
	Dictionary d;
	d["biome_id"] = p_biome_id;
	d["wind"] = CLAMP(p_wind_gain, 0.0f, 1.0f);
	d["rain"] = CLAMP(p_rain_gain, 0.0f, 1.0f);
	d["ambience_track"] = p_ambience_track;
	biome_soundscapes[p_biome_id] = d;
}

Dictionary HybridAmbientSoundscape::apply_biome_soundscape(int p_biome_id) {
	if (!biome_soundscapes.has(p_biome_id)) {
		return Dictionary();
	}
	Dictionary d = biome_soundscapes[p_biome_id];
	wind_gain = float(d.get("wind", wind_gain));
	rain_gain = float(d.get("rain", rain_gain));
	return d;
}

void HybridAmbientSoundscape::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_mix_profile", "profile"), &HybridAmbientSoundscape::set_mix_profile);
	ClassDB::bind_method(D_METHOD("get_mix_profile"), &HybridAmbientSoundscape::get_mix_profile);
	ClassDB::bind_method(D_METHOD("get_mix_profile_settings"), &HybridAmbientSoundscape::get_mix_profile_settings);
	ClassDB::bind_method(D_METHOD("update_from_weather", "time_of_day", "weather_preset", "wind_strength"), &HybridAmbientSoundscape::update_from_weather, DEFVAL(0.3f));
	ClassDB::bind_method(D_METHOD("sync_with_sky_weather", "sky_weather"), &HybridAmbientSoundscape::sync_with_sky_weather);
	ClassDB::bind_method(D_METHOD("bind_biome_soundscape", "biome_id", "wind_gain", "rain_gain", "ambience_track"), &HybridAmbientSoundscape::bind_biome_soundscape);
	ClassDB::bind_method(D_METHOD("apply_biome_soundscape", "biome_id"), &HybridAmbientSoundscape::apply_biome_soundscape);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "mix_profile", PROPERTY_HINT_ENUM, "Headphones 3D,Speakers,Night Mode"), "set_mix_profile", "get_mix_profile");

	BIND_ENUM_CONSTANT(PROFILE_HEADPHONES_3D);
	BIND_ENUM_CONSTANT(PROFILE_SPEAKERS);
	BIND_ENUM_CONSTANT(PROFILE_NIGHT_MODE);

	ADD_SIGNAL(MethodInfo("mix_profile_changed", PropertyInfo(Variant::INT, "profile")));
}
