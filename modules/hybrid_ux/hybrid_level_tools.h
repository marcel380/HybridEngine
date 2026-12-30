/**************************************************************************/
/*  hybrid_level_tools.h                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "core/variant/typed_array.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/packed_scene.h"
#include "scene/resources/shader.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"
class CollisionShape3D;
class MeshInstance3D;
class Path3D;
class StaticBody3D;

// P001 (Drop-to-Physics) + P002 (Surface Snapping) + P007 (Batch Replace) + P009 (Random Variation).
class HybridLevelTools : public RefCounted {
	GDCLASS(HybridLevelTools, RefCounted);

protected:
	static void _bind_methods();

public:
	static Dictionary drop_to_physics(const Array &p_nodes, Node *p_terrain = nullptr, float p_floor_y = 0.0f, float p_vertical_offset = 0.0f);
	static int revert_transform_snapshot(const Dictionary &p_snapshot);
	static Transform3D snap_to_surface(Node3D *p_node, const Vector3 &p_hit_pos, const Vector3 &p_hit_normal, float p_normal_offset = 0.0f, bool p_align_normal = true);
	static Dictionary batch_replace_nodes(const Array &p_nodes, const Ref<PackedScene> &p_scene = Ref<PackedScene>(), const Ref<Mesh> &p_mesh = Ref<Mesh>());
	static Dictionary apply_random_variation(const Array &p_nodes, float p_max_yaw_deg = 180.0f, float p_max_tilt_deg = 6.0f, const Vector2 &p_scale_range = Vector2(0.85f, 1.20f), int p_seed = 1337);

	HybridLevelTools() = default;
};

// P003: Universal Prop Spline Placer along Path3D or point arrays with spacing, lateral offset, and terrain snapping.
class HybridPropSpline3D : public Node3D {
	GDCLASS(HybridPropSpline3D, Node3D);

private:
	Ref<Mesh> prop_mesh;
	Ref<PackedScene> prop_scene;
	float spacing = 4.0f;
	float lateral_offset = 0.0f;
	bool align_to_tangent = true;
	PackedVector3Array control_points;
	int placed_count = 0;

protected:
	static void _bind_methods();

public:
	void set_prop_mesh(const Ref<Mesh> &p_mesh) { prop_mesh = p_mesh; }
	Ref<Mesh> get_prop_mesh() const { return prop_mesh; }

	void set_prop_scene(const Ref<PackedScene> &p_scene) { prop_scene = p_scene; }
	Ref<PackedScene> get_prop_scene() const { return prop_scene; }

	void set_spacing(float p_spacing) { spacing = MAX(0.25f, p_spacing); }
	float get_spacing() const { return spacing; }

	void set_lateral_offset(float p_offset) { lateral_offset = p_offset; }
	float get_lateral_offset() const { return lateral_offset; }

	void set_align_to_tangent(bool p_align) { align_to_tangent = p_align; }
	bool is_align_to_tangent() const { return align_to_tangent; }

	void set_control_points(const PackedVector3Array &p_points) { control_points = p_points; }
	PackedVector3Array get_control_points() const { return control_points; }

	int rebuild_props(Node *p_terrain = nullptr, Path3D *p_path = nullptr);
	int get_placed_count() const { return placed_count; }

	HybridPropSpline3D() = default;
};

// P004: Quick Editor Camera Bookmarks (Ctrl+1..9 / Ctrl+Shift+1..9) persisted per scene.
class HybridCameraBookmarks : public RefCounted {
	GDCLASS(HybridCameraBookmarks, RefCounted);

private:
	static constexpr int MAX_SLOTS = 9;
	String storage_path = "user://.hybrid_recovery/camera_bookmarks.json";
	HashMap<String, HashMap<int, Transform3D>> bookmarks;

protected:
	static void _bind_methods();

public:
	bool save_bookmark(const String &p_scene_key, int p_slot_1_to_9, const Transform3D &p_transform);
	bool has_bookmark(const String &p_scene_key, int p_slot_1_to_9) const;
	Transform3D get_bookmark(const String &p_scene_key, int p_slot_1_to_9) const;
	Dictionary list_scene_bookmarks(const String &p_scene_key) const;
	Error persist_to_disk() const;
	Error load_from_disk();

	HybridCameraBookmarks() = default;
};

// P005: 3D Metric Ruler & Slope Angle Gauge measuring distance, elevation delta, and slope degrees.
class HybridMeasureTool3D : public Node3D {
	GDCLASS(HybridMeasureTool3D, Node3D);

private:
	Vector3 point_a;
	Vector3 point_b = Vector3(1.0f, 0.0f, 0.0f);

protected:
	static void _bind_methods();

public:
	void set_points(const Vector3 &p_a, const Vector3 &p_b);
	static Dictionary measure(const Vector3 &p_a, const Vector3 &p_b);
	Dictionary get_measurement() const { return measure(point_a, point_b); }

	HybridMeasureTool3D() = default;
};

// P006: Parametric Greyboxing Blocks (Box, Ramp, Stairs, Arch) with world-space 1m metric grid shader & collision.
class HybridGreybox3D : public Node3D {
	GDCLASS(HybridGreybox3D, Node3D);

public:
	enum ShapeType {
		SHAPE_BOX = 0,
		SHAPE_RAMP = 1,
		SHAPE_STAIRS = 2,
		SHAPE_ARCH = 3,
	};

private:
	static Ref<Shader> grid_shader;

	ShapeType shape_type = SHAPE_BOX;
	Vector3 dimensions = Vector3(4.0f, 2.0f, 4.0f);
	int stair_steps = 8;
	Color grid_color = Color(0.56f, 0.60f, 0.66f, 1.0f);
	bool collision_enabled = true;

	MeshInstance3D *mesh_inst = nullptr;
	StaticBody3D *body = nullptr;
	CollisionShape3D *col_shape = nullptr;

	static void _ensure_grid_shader();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_shape_type(int p_type);
	int get_shape_type() const { return int(shape_type); }

	void set_dimensions(const Vector3 &p_dims);
	Vector3 get_dimensions() const { return dimensions; }

	void set_stair_steps(int p_steps);
	int get_stair_steps() const { return stair_steps; }

	void set_grid_color(const Color &p_col);
	Color get_grid_color() const { return grid_color; }

	void rebuild_geometry();
	static void cleanup_shared_shader();

	HybridGreybox3D() = default;
};

VARIANT_ENUM_CAST(HybridGreybox3D::ShapeType);

// P010: Editor-Only 3D Sticky Notes with priority, text, and jump-to listing.
class HybridStickyNote3D : public Node3D {
	GDCLASS(HybridStickyNote3D, Node3D);

public:
	enum Priority {
		PRIORITY_LOW = 0,
		PRIORITY_NORMAL = 1,
		PRIORITY_HIGH = 2,
	};

private:
	String note_text = "TODO: Level polish";
	String author = "Designer";
	Priority priority = PRIORITY_NORMAL;
	bool resolved = false;

protected:
	static void _bind_methods();

public:
	void set_note_text(const String &p_text) { note_text = p_text; }
	String get_note_text() const { return note_text; }

	void set_author(const String &p_author) { author = p_author; }
	String get_author() const { return author; }

	void set_priority(int p_prio) { priority = Priority(CLAMP(p_prio, int(PRIORITY_LOW), int(PRIORITY_HIGH))); }
	int get_priority() const { return int(priority); }

	void set_resolved(bool p_res) { resolved = p_res; }
	bool is_resolved() const { return resolved; }

	Dictionary to_summary() const;
	static Array collect_notes(Node *p_root);

	HybridStickyNote3D() = default;
};

VARIANT_ENUM_CAST(HybridStickyNote3D::Priority);
#endif // _3D_DISABLED

// P008: Local Prefab Library indexing res://prefabs/ with tag filtering & 1-click instantiation.
class HybridPrefabLibrary : public RefCounted {
	GDCLASS(HybridPrefabLibrary, RefCounted);

private:
	Array entries;

protected:
	static void _bind_methods();

public:
	int scan_directory(const String &p_dir = "res://prefabs");
	Array search_prefabs(const String &p_query = String()) const;
	Node *instantiate_prefab(const String &p_scene_path) const;
	int get_prefab_count() const { return entries.size(); }

	HybridPrefabLibrary() = default;
};
