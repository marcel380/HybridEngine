/**************************************************************************/
/*  hybrid_playtest_tools.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/input/input_event.h"
#include "core/object/object.h"
#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "core/variant/typed_array.h"
#include "scene/main/canvas_layer.h"

class ColorRect;
class Control;
class Label;
class Node;
class Viewport;
class Window;

// P041 ("Play Here") + P042 (Live Tuning) + P046 (1-Click Resolution/Aspect Simulator) + P050 (Hardware Budget Simulator).
class HybridPlaytestSession : public Object {
	GDCLASS(HybridPlaytestSession, Object);

private:
	struct LiveOverride {
		String node_path;
		String scene_file_path;
		String resource_path;
		StringName property;
		Variant value;
	};

	static inline HybridPlaytestSession *singleton = nullptr;

	String play_here_file = "user://.hybrid_recovery/play_here.json";
	LocalVector<LiveOverride> live_overrides;

	// P050 Hardware Budget state.
	bool budget_sim_active = false;
	int simulated_max_fps = 0;
	float simulated_res_scale = 1.0f;
	double simulated_vram_warn_mb = 6144.0;
	int saved_orig_max_fps = 0;
	float saved_orig_res_scale = 1.0f;
	double saved_orig_vram_warn_mb = 6144.0;
	String active_resolution_preset = "native";

protected:
	static void _bind_methods();

public:
	static HybridPlaytestSession *get_singleton() { return singleton; }

	// P041: Play Here from 3D editor camera.
	Error save_play_here_transform(const Transform3D &p_transform, const String &p_scene_path = String());
	bool has_play_here_transform() const;
	Dictionary consume_play_here_transform();
	bool apply_play_here_to_player(Node *p_player);

	// P042: Live Tuning (modify runtime Hybrid* node properties and persist back to .tscn/.tres).
	bool record_live_override(Node *p_target, const StringName &p_property, const Variant &p_value);
	Array get_live_overrides() const;
	void clear_live_overrides();
	Dictionary save_live_overrides_to_disk(Node *p_scene_root = nullptr);

	// P046: 1-Click Resolution & Aspect Ratio Simulator (1080p / 720p / Steam Deck 1280x800 / Ultrawide 2560x1080).
	static Dictionary get_resolution_presets();
	Dictionary apply_resolution_preset(const String &p_preset_name, Window *p_window = nullptr);
	String get_active_resolution_preset() const { return active_resolution_preset; }

	// P050: Hardware Budget Simulator (FPS cap 30/45/60, resolution scale, strict VRAM warning 4GB/6GB).
	Dictionary apply_hardware_budget(int p_max_fps, float p_resolution_scale = 1.0f, double p_vram_warning_mb = 4096.0, Window *p_window = nullptr);
	void reset_hardware_budget(Window *p_window = nullptr);
	Dictionary get_hardware_budget_state() const;

	HybridPlaytestSession();
	~HybridPlaytestSession();
};

// P045: 1-Click Bug Reporter packaging PNG screenshot, player transform, last 200 logs, FPS/VRAM, and JSON state into a ZIP.
class HybridBugReporter : public RefCounted {
	GDCLASS(HybridBugReporter, RefCounted);

private:
	static constexpr int MAX_LOG_LINES = 200;
	static inline Vector<String> recent_logs;

protected:
	static void _bind_methods();

public:
	static void push_log_line(const String &p_line);
	static PackedStringArray get_recent_logs();
	static void clear_logs();

	static Dictionary create_bug_report(
			const String &p_summary = String(),
			Node *p_player = nullptr,
			Viewport *p_viewport = nullptr,
			const Dictionary &p_extra_state = Dictionary(),
			const String &p_output_dir = "user://bug_reports");

	HybridBugReporter() = default;
};

// P047: Live Chunk Debug Overlay visualizing loaded, prefetch/loading, unloading, and hibernated chunks.
class HybridChunkDebugOverlay : public CanvasLayer {
	GDCLASS(HybridChunkDebugOverlay, CanvasLayer);

public:
	enum VisualState {
		STATE_UNLOADED = 0,
		STATE_PREFETCH = 1,
		STATE_LOADED = 2,
		STATE_UNLOADING = 3,
		STATE_HIBERNATED = 4,
	};

private:
	bool overlay_enabled = false;
	ObjectID streamer_id;
	int grid_radius = 4;
	int cell_px = 18;
	double refresh_accum = 0.0;

	HashMap<Vector2i, int> manual_states;
	ColorRect *bg_panel = nullptr;
	Label *header_label = nullptr;
	Control *grid_container = nullptr;

	void _ensure_ui();
	void _rebuild_grid();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_world_streamer(Node *p_streamer);
	Node *get_world_streamer() const;

	void set_overlay_enabled(bool p_enabled);
	bool is_overlay_enabled() const { return overlay_enabled; }
	void toggle();

	void set_grid_radius(int p_radius);
	int get_grid_radius() const { return grid_radius; }

	void set_chunk_state_override(const Vector3i &p_coord, int p_state);
	void clear_chunk_state_overrides();
	Dictionary get_chunk_summary() const;
	void refresh();

	HybridChunkDebugOverlay();
};

VARIANT_ENUM_CAST(HybridChunkDebugOverlay::VisualState);

// P048: Input Macro Recorder & Replayer (AZERTY/QWERTY-safe using physical_keycode + JSON persistence).
class HybridInputMacro : public RefCounted {
	GDCLASS(HybridInputMacro, RefCounted);

private:
	struct MacroEntry {
		double time_sec = 0.0;
		String type; // "key", "mouse_button", "mouse_motion", "action"
		int physical_keycode = 0;
		int keycode = 0;
		int button_index = 0;
		bool pressed = false;
		bool echo = false;
		Vector2 position;
		Vector2 relative;
		String action_name;
		float strength = 1.0f;
	};

	LocalVector<MacroEntry> entries;
	bool recording = false;
	bool playing = false;
	uint64_t record_start_usec = 0;
	double playback_cursor_sec = 0.0;
	uint32_t playback_index = 0;

	static Ref<InputEvent> _entry_to_event(const MacroEntry &p_e);

protected:
	static void _bind_methods();

public:
	void start_recording();
	void stop_recording();
	bool is_recording() const { return recording; }

	bool record_event(const Ref<InputEvent> &p_event, double p_time_offset_sec = -1.0);
	void clear();
	int get_event_count() const { return int(entries.size()); }
	double get_duration_sec() const;

	Error save_to_json(const String &p_path) const;
	Error load_from_json(const String &p_path);

	void start_playback();
	void stop_playback();
	bool is_playing() const { return playing; }
	TypedArray<InputEvent> step_playback(double p_delta_sec, bool p_dispatch_to_input = true);

	HybridInputMacro() = default;
};
