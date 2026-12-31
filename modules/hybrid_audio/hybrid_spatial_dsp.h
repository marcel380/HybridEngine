/**************************************************************************/
/*  hybrid_spatial_dsp.h                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/io/resource.h"
#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/dictionary.h"
#include "scene/main/node.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"
#endif

// T062: Binaural HRTF processor (Woodworth ITD, head-shadow ILD & elevation/front-back pinna filter).
class HybridHRTFProcessor : public RefCounted {
	GDCLASS(HybridHRTFProcessor, RefCounted);

private:
	float head_radius_m = 0.0875f;
	float speed_of_sound = 343.0f;
	bool enabled = true;

protected:
	static void _bind_methods();

public:
	void set_enabled(bool p_en) { enabled = p_en; }
	bool is_enabled() const { return enabled; }
	Dictionary compute_binaural_params(const Vector3 &p_relative_dir) const;
	PackedVector2Array process_mono_to_stereo(const PackedFloat32Array &p_mono_samples, const Vector3 &p_relative_dir, float p_sample_rate = 48000.0f) const;

	HybridHRTFProcessor() = default;
};

#ifndef _3D_DISABLED
// T063: Acoustic Portal (door/window) channeling apparent direction, attenuation & low-pass by open_amount 0..1.
class HybridAcousticPortal3D : public Node3D {
	GDCLASS(HybridAcousticPortal3D, Node3D);

private:
	float open_amount = 1.0f;
	Vector2 portal_size = Vector2(1.2f, 2.2f);
	float closed_attenuation_db = -24.0f;
	float closed_lowpass_hz = 650.0f;
	float open_lowpass_hz = 19500.0f;

protected:
	static void _bind_methods();

public:
	void set_open_amount(float p_open) { open_amount = CLAMP(p_open, 0.0f, 1.0f); }
	float get_open_amount() const { return open_amount; }

	void set_portal_size(const Vector2 &p_size) { portal_size = Vector2(MAX(0.1f, p_size.x), MAX(0.1f, p_size.y)); }
	Vector2 get_portal_size() const { return portal_size; }

	void set_closed_attenuation_db(float p_db) { closed_attenuation_db = CLAMP(p_db, -60.0f, 0.0f); }
	float get_closed_attenuation_db() const { return closed_attenuation_db; }

	Dictionary evaluate_through_portal(const Vector3 &p_listener_pos, const Vector3 &p_source_pos) const;

	HybridAcousticPortal3D() = default;
};
#endif

// T064: Loop-free procedural DSP synthesis for Wind, Rain & River flow.
class HybridProceduralAudio : public RefCounted {
	GDCLASS(HybridProceduralAudio, RefCounted);

private:
	uint64_t rng_state = 0x9E3779B97F4A7C15ULL;
	float lp_state = 0.0f;
	float bp_state = 0.0f;
	float _next_white();

protected:
	static void _bind_methods();

public:
	void reset_seed(uint64_t p_seed = 1337);
	PackedFloat32Array synthesize_wind(int p_sample_count, float p_wind_speed_01 = 0.5f, float p_sample_rate = 48000.0f);
	PackedFloat32Array synthesize_rain(int p_sample_count, float p_rain_intensity_01 = 0.7f, float p_sample_rate = 48000.0f);
	PackedFloat32Array synthesize_river(int p_sample_count, float p_flow_rate_01 = 0.6f, float p_sample_rate = 48000.0f);

	HybridProceduralAudio() = default;
};

// T067: Opus/OGG stream header pre-buffer cache for zero-latency playback start.
class HybridAudioPrebufferCache : public RefCounted {
	GDCLASS(HybridAudioPrebufferCache, RefCounted);

private:
	HashMap<String, PackedByteArray> cache;
	int64_t total_bytes = 0;

protected:
	static void _bind_methods();

public:
	Error prebuffer_file(const String &p_path, int p_max_bytes = 65536);
	void prebuffer_bytes(const String &p_key, const PackedByteArray &p_bytes);
	bool has_prebuffer(const String &p_key) const { return cache.has(p_key); }
	PackedByteArray get_prebuffered_bytes(const String &p_key) const;
	void clear();
	Dictionary get_stats() const;

	HybridAudioPrebufferCache() = default;
};

// T068: Priority-stacked smooth Audio Mix Snapshots (Combat, Dialogue, Underwater, Pause, Critical).
class HybridAudioSnapshot : public Node {
	GDCLASS(HybridAudioSnapshot, Node);

private:
	struct SnapshotDef {
		StringName name;
		int priority = 0;
		Dictionary bus_gains_db;
	};

	struct ActiveLayer {
		StringName name;
		int priority = 0;
		float weight = 0.0f;
		float target_weight = 1.0f;
		float fade_rate = 2.0f;
	};

	HashMap<StringName, SnapshotDef> definitions;
	LocalVector<ActiveLayer> stack;
	HashMap<StringName, float> resolved_bus_db;

protected:
	static void _bind_methods();

public:
	void register_snapshot(const StringName &p_name, int p_priority, const Dictionary &p_bus_gains_db);
	bool push_snapshot(const StringName &p_name, float p_fade_sec = 0.5f);
	bool pop_snapshot(const StringName &p_name, float p_fade_sec = 0.5f);
	void step_mix(float p_delta);
	float get_bus_gain_db(const StringName &p_bus_name) const;
	StringName get_dominant_snapshot() const;
	int get_active_count() const { return int(stack.size()); }

	HybridAudioSnapshot();
};

// T069 + P056: Lightweight C++ Radix-2 FFT band analyzer, Beat Detector & RMS/LUFS loudness meter.
class HybridAudioFFT : public RefCounted {
	GDCLASS(HybridAudioFFT, RefCounted);

private:
	LocalVector<float> bass_history;
	int history_head = 0;
	int history_count = 0;

protected:
	static void _bind_methods();

public:
	void reset_beat_history();
	Dictionary analyze_pcm(const PackedFloat32Array &p_samples, float p_sample_rate = 48000.0f);
	Dictionary measure_bus_loudness(const PackedFloat32Array &p_samples) const;

	HybridAudioFFT();
};

// P053: 1-Click Random Audio Bank with anti-repetition history & pitch/volume randomization.
class HybridRandomAudioBank : public Resource {
	GDCLASS(HybridRandomAudioBank, Resource);

private:
	PackedStringArray clips;
	float pitch_min = 0.94f;
	float pitch_max = 1.06f;
	float volume_db_min = -1.5f;
	float volume_db_max = 0.5f;
	int no_repeat_history = 2;
	LocalVector<int> recent_indices;
	uint64_t rng_state = 0x123456789ABCDEFULL;

protected:
	static void _bind_methods();

public:
	void clear_clips();
	void add_clip(const String &p_clip_id);
	PackedStringArray get_clips() const { return clips; }
	int get_clip_count() const { return clips.size(); }

	void set_pitch_range(float p_min, float p_max);
	void set_volume_db_range(float p_min, float p_max);
	void set_no_repeat_history(int p_hist) { no_repeat_history = CLAMP(p_hist, 0, 16); }
	int get_no_repeat_history() const { return no_repeat_history; }

	Dictionary pick_next(uint64_t p_seed_override = 0);

	HybridRandomAudioBank() = default;
};
