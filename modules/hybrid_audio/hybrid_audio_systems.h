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

protected:
	static void _bind_methods();

public:
	void register_surface_sound(const StringName &p_surface_tag, const String &p_sound_id);
	String get_surface_sound(const StringName &p_surface_tag) const;
	StringName resolve_surface_at(const Vector3 &p_world_pos, Node *p_collider = nullptr, Node *p_water = nullptr, Node *p_terrain = nullptr) const;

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
		float remaining_sec = 1.0f;
	};

	int max_voices = 16;
	int next_handle = 1;
	LocalVector<ActiveVoice> voices;

protected:
	static void _bind_methods();

public:
	void set_max_voices(int p_max) { max_voices = CLAMP(p_max, 1, 128); }
	int get_max_voices() const { return max_voices; }

	int play_sound_3d(const StringName &p_sound_id, const Vector3 &p_world_pos, const Vector3 &p_listener_pos, int p_priority = 0, float p_duration_sec = 1.0f);
	void step_pool(float p_delta);
	int get_active_voice_count() const { return int(voices.size()); }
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

protected:
	static void _bind_methods();

public:
	void set_mix_profile(MixProfile p_profile);
	MixProfile get_mix_profile() const { return mix_profile; }
	Dictionary get_mix_profile_settings() const;

	Dictionary update_from_weather(float p_time_of_day, int p_weather_preset, float p_wind_strength = 0.3f);
	Dictionary sync_with_sky_weather(Node *p_sky_weather);

	HybridAmbientSoundscape() = default;
};

VARIANT_ENUM_CAST(HybridAmbientSoundscape::MixProfile);
