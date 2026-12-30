/**************************************************************************/
/*  hybrid_world_tools.h                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/object.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/callable.h"
#include "core/variant/dictionary.h"
#include "scene/main/canvas_layer.h"
#include "scene/main/node.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"
#include "scene/3d/physics/area_3d.h"

class Camera3D;

// #93: Foliage/Rock/Prop Scatter Brush over HybridTerrain3D with normal alignment & water/road exclusion.
class HybridScatterTool : public Node3D {
	GDCLASS(HybridScatterTool, Node3D);

private:
	float min_scale = 0.8f;
	float max_scale = 1.35f;
	bool align_to_normal = true;
	float water_clearance = 0.25f;
	float road_exclusion_radius = 4.0f;
	uint64_t rng_state = 13374201ULL;

	float _randf();

protected:
	static void _bind_methods();

public:
	void set_scale_range(float p_min, float p_max);
	void set_align_to_normal(bool p_en) { align_to_normal = p_en; }
	bool is_align_to_normal() const { return align_to_normal; }

	TypedArray<Transform3D> paint_stroke(const Vector3 &p_center, float p_radius, int p_count, Node *p_terrain = nullptr, Node *p_water = nullptr, const PackedVector3Array &p_road_points = PackedVector3Array());

	HybridScatterTool() = default;
};

// #94: Photo Mode / Development FreeCam with pause & live time-of-day preview.
class HybridFreeCam : public Node3D {
	GDCLASS(HybridFreeCam, Node3D);

private:
	bool active = false;
	bool pause_tree_when_active = true;
	float fly_speed = 18.0f;
	Camera3D *cam = nullptr;

protected:
	static void _bind_methods();

public:
	void set_active(bool p_active);
	bool is_active() const { return active; }
	void toggle();

	void set_fly_speed(float p_spd) { fly_speed = MAX(1.0f, p_spd); }
	float get_fly_speed() const { return fly_speed; }

	void move_freecam(const Vector3 &p_local_input, float p_delta);
	void preview_time_of_day(Node *p_sky_weather, float p_hour_24);

	HybridFreeCam() = default;
};

// #99: No-Code Declarative Level Trigger (OnEnter / OnInteract / OnDefeat -> Action List).
class HybridFlowTrigger3D : public Area3D {
	GDCLASS(HybridFlowTrigger3D, Area3D);

public:
	enum TriggerMode {
		TRIGGER_ON_ENTER = 0,
		TRIGGER_ON_INTERACT = 1,
		TRIGGER_ON_DEFEAT = 2,
	};

private:
	struct ActionItem {
		StringName action_type;
		Dictionary params;
	};

	TriggerMode trigger_mode = TRIGGER_ON_ENTER;
	bool one_shot = true;
	bool fired = false;
	LocalVector<ActionItem> actions;

protected:
	static void _bind_methods();

public:
	void set_trigger_mode(TriggerMode p_mode) { trigger_mode = p_mode; }
	TriggerMode get_trigger_mode() const { return trigger_mode; }

	void set_one_shot(bool p_one) { one_shot = p_one; }
	bool is_one_shot() const { return one_shot; }

	void add_action(const StringName &p_action_type, const Dictionary &p_params = Dictionary());
	void clear_actions() { actions.clear(); }
	int get_action_count() const { return int(actions.size()); }

	int fire_trigger(Node *p_actor = nullptr);
	bool has_fired() const { return fired; }
	void reset_trigger() { fired = false; }

	HybridFlowTrigger3D() = default;
};

VARIANT_ENUM_CAST(HybridFlowTrigger3D::TriggerMode);
#endif // _3D_DISABLED

// #95: Assisted Hot-Reloader for HybridDataTable, shaders & scripts without restart.
class HybridHotReloader : public Object {
	GDCLASS(HybridHotReloader, Object);

private:
	static inline HybridHotReloader *singleton = nullptr;
	Vector<ObjectID> tracked_tables;
	int reload_count = 0;

protected:
	static void _bind_methods();

public:
	static HybridHotReloader *get_singleton() { return singleton; }

	void track_data_table(Object *p_table);
	int reload_all_tracked();
	int get_reload_count() const { return reload_count; }

	HybridHotReloader();
	~HybridHotReloader();
};

// #101 + P043 (Time Scale/Step) + P044 (Teleport Map) + P049 (Instant Zone Reset): Developer Debug Console.
class HybridDebugConsole : public CanvasLayer {
	GDCLASS(HybridDebugConsole, CanvasLayer);

private:
	struct TeleportMarker {
		Vector3 world_pos;
		String biome;
	};

	bool god_mode = false;
	double current_time_scale = 1.0;
	int frame_step_count = 0;
	Vector3 safe_checkpoint_pos;
	Vector3 safe_checkpoint_rot;
	bool has_safe_checkpoint = false;
	StringName active_zone_id = StringName("default");
	HashMap<StringName, TeleportMarker> teleport_markers;
	HashMap<StringName, Callable> zone_reset_callbacks;
	PackedStringArray command_log;

protected:
	static void _bind_methods();

public:
	bool is_god_mode() const { return god_mode; }

	// P043: Time scale presets (0.1x, 0.25x, 0.5x, 1x, 2x) and frame-by-frame stepping.
	void set_time_scale(double p_scale);
	double get_time_scale() const { return current_time_scale; }
	int step_single_frame();
	int get_frame_step_count() const { return frame_step_count; }

	// P044: Teleport Map coordinating HybridFloatingOrigin3D + HybridWorldStreamer3D.
	void register_teleport_marker(const StringName &p_id, const Vector3 &p_world_pos, const String &p_biome = String());
	void unregister_teleport_marker(const StringName &p_id);
	Dictionary get_teleport_markers() const;
	Dictionary teleport_to_world_pos(const Vector3 &p_world_pos, const Dictionary &p_context = Dictionary());
	Dictionary teleport_to_marker(const StringName &p_id, const Dictionary &p_context = Dictionary());

	// P049: Instant Zone / Encounter Reset without returning to main menu.
	void set_safe_checkpoint(const Vector3 &p_pos, const Vector3 &p_rot = Vector3());
	Dictionary get_safe_checkpoint() const;
	void register_resettable_zone(const StringName &p_zone_id, const Callable &p_reset_callback);
	void set_active_zone_id(const StringName &p_zone_id) { active_zone_id = p_zone_id; }
	StringName get_active_zone_id() const { return active_zone_id; }
	Dictionary reset_active_zone(const Dictionary &p_context = Dictionary());

	Dictionary execute_command(const String &p_command_line, const Dictionary &p_context = Dictionary());
	PackedStringArray get_command_log() const { return command_log; }

	HybridDebugConsole();
};
