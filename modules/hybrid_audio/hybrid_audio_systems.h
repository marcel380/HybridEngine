/**************************************************************************/
/*  hybrid_audio_systems.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"
#endif

// #73: Surface Audio Resolver (Grass, Rock, Wood, Metal, Sand, Snow, Water) coupled to Terrain/Water/Collider meta.
class HybridSurfaceAudio : public Node {
	GDCLASS(HybridSurfaceAudio, Node);

private:
	HashMap<StringName, String> surface_sound_bank;
	HashMap<int, String> terrain_layer_banks;

protected:
	static void _bind_methods();

public:
	void register_surface_sound(const StringName &p_surface_tag, const String &p_sound_id);
	String get_surface_sound(const StringName &p_surface_tag) const;
	StringName resolve_surface_at(const Vector3 &p_world_pos, Node *p_collider = nullptr, Node *p_water = nullptr, Node *p_terrain = nullptr) const;
	// P052: Terrain layer to footstep sound bank mapping.
	void bind_terrain_layer_bank(int p_layer_index, const String &p_bank_id);
	String get_terrain_layer_bank(int p_layer_index) const;
	Dictionary get_terrain_layer_mappings() const;

	HybridSurfaceAudio();
};

// #74: Prioritized Voice Queue with Automatic Music Ducking & Structured Subtitles.
class HybridVoiceManager : public Node {
	GDCLASS(HybridVoiceManager, Node);

private:
	struct VoiceEntry {
		String speaker;
		String text;
		float duration_sec = 2.0f;
		int priority = 0;
	};

	LocalVector<VoiceEntry> queue;
	bool speaking = false;
	VoiceEntry current_voice;
	float remaining_sec = 0.0f;
	float duck_db = -10.0f;
	float current_duck_db = 0.0f;
	NodePath music_director_path;
	HashMap<StringName, Dictionary> imported_voice_bank;

	void _start_next_voice();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_duck_db(float p_db) { duck_db = CLAMP(p_db, -36.0f, 0.0f); }
	float get_duck_db() const { return duck_db; }

	void set_music_director_path(const NodePath &p_path) { music_director_path = p_path; }
	NodePath get_music_director_path() const { return music_director_path; }

	void enqueue_voice(const String &p_speaker, const String &p_text, float p_duration_sec = 2.5f, int p_priority = 0);
	void step_voices(float p_delta);
	bool is_speaking() const { return speaking; }
	float get_current_duck_db() const { return current_duck_db; }
	Dictionary get_current_subtitle() const;
	int get_queue_size() const { return int(queue.size()); }

	// T070: Accessible Closed Captions (CC) + directional audio event indicators.
	Dictionary emit_directional_cc_event(const String &p_description, const Vector3 &p_source_pos, const Vector3 &p_listener_pos, const Vector3 &p_listener_forward = Vector3(0, 0, -1), const Vector3 &p_listener_right = Vector3(1, 0, 0), int p_severity = 1);
	// P055: Bulk CSV importer linking dialogue IDs -> subtitle + .ogg/.wav clip path.
	int import_voices_csv(const String &p_csv_text);
	Dictionary get_imported_voice(const StringName &p_dialogue_id) const;
	// P060: Auto-timed readable subtitle duration when no voice clip exists yet.
	static float estimate_subtitle_duration(const String &p_text, float p_words_per_min = 150.0f);
	float enqueue_auto_timed_subtitle(const String &p_speaker, const String &p_text, int p_priority = 0);

	HybridVoiceManager() = default;
};

#ifndef _3D_DISABLED
// #75: Distance & Priority-Culled 3D Voice Pool enforcing strict max simultaneous voices.
class HybridSoundPool3D : public Node3D {
	GDCLASS(HybridSoundPool3D, Node3D);

private:
	struct ActiveVoice {
		int handle = 0;
		StringName sound_id;
		Vector3 position;
		int priority = 0;
		float duration_sec = 1.0f;
		float elapsed_sec = 0.0f;
		float remaining_sec = 1.0f;
		bool is_virtual = false;
	};

	int max_voices = 16;
	int next_handle = 1;
	Vector3 last_listener_pos;
	LocalVector<ActiveVoice> voices;

	void _rebalance_virtual_voices(const Vector3 &p_listener_pos);

protected:
	static void _bind_methods();

public:
	void set_max_voices(int p_max) { max_voices = CLAMP(p_max, 1, 128); }
	int get_max_voices() const { return max_voices; }

	int play_sound_3d(const StringName &p_sound_id, const Vector3 &p_world_pos, const Vector3 &p_listener_pos, int p_priority = 0, float p_duration_sec = 1.0f);
	void step_pool(float p_delta, const Vector3 &p_listener_pos = Vector3(1e9, 1e9, 1e9));
	bool update_voice_position(int p_handle, const Vector3 &p_new_pos);
	int get_active_voice_count() const;
	int get_virtual_voice_count() const;
	Dictionary get_voice_state(int p_handle) const;
	void clear_pool() { voices.clear(); }

	HybridSoundPool3D() = default;
};
#endif // _3D_DISABLED

// #76 + #77: Weather/Time Ambient Soundscape + Quick Mix Profiles (Headphones 3D, Speakers, Night Mode).
class HybridAmbientSoundscape : public Node {
	GDCLASS(HybridAmbientSoundscape, Node);

public:
	enum MixProfile {
		PROFILE_HEADPHONES_3D = 0,
		PROFILE_SPEAKERS = 1,
		PROFILE_NIGHT_MODE = 2,
	};

private:
	MixProfile mix_profile = PROFILE_HEADPHONES_3D;
	float wind_gain = 0.2f;
	float rain_gain = 0.0f;
	float thunder_gain = 0.0f;
	float day_birds_gain = 0.6f;
	float night_crickets_gain = 0.0f;
	HashMap<int, Dictionary> biome_soundscapes;

protected:
	static void _bind_methods();

public:
	void set_mix_profile(MixProfile p_profile);
	MixProfile get_mix_profile() const { return mix_profile; }
	Dictionary get_mix_profile_settings() const;

	Dictionary update_from_weather(float p_time_of_day, int p_weather_preset, float p_wind_strength = 0.3f);
	Dictionary sync_with_sky_weather(Node *p_sky_weather);
	// P058: Bind ambient layers directly to HybridWorldRuleSet biome IDs.
	void bind_biome_soundscape(int p_biome_id, float p_wind_gain, float p_rain_gain, const String &p_ambience_track);
	Dictionary apply_biome_soundscape(int p_biome_id);

	HybridAmbientSoundscape() = default;
};

VARIANT_ENUM_CAST(HybridAmbientSoundscape::MixProfile);
