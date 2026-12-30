/**************************************************************************/
/*  hybrid_physics_tools.h                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/templates/vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "scene/main/canvas_layer.h"

#ifndef _3D_DISABLED
#include "scene/3d/node_3d.h"
#include "scene/resources/mesh.h"

class ColorRect;
class Label;
class RigidBody3D;

// #43: Automatic Continuous Collision Detection (CCD) for high-speed bodies/projectiles.
class HybridSmartCCD : public Node {
	GDCLASS(HybridSmartCCD, Node);

private:
	float speed_threshold = 22.0f;
	bool auto_disable_below_threshold = true;
	Vector<ObjectID> tracked_bodies;
	int active_ccd_count = 0;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_speed_threshold(float p_speed) { speed_threshold = MAX(1.0f, p_speed); }
	float get_speed_threshold() const { return speed_threshold; }

	void register_body(RigidBody3D *p_body);
	void unregister_body(RigidBody3D *p_body);
	int update_ccd_states();
	int get_active_ccd_count() const { return active_ccd_count; }

	HybridSmartCCD() = default;
};

// #44: Local Directional / Reduced / Spherical Gravity Volumes.
class HybridGravityVolume3D : public Node3D {
	GDCLASS(HybridGravityVolume3D, Node3D);

public:
	enum GravityMode {
		GRAVITY_DIRECTIONAL = 0,
		GRAVITY_SPHERICAL_ATTRACT = 1,
		GRAVITY_ZERO_G = 2,
	};

private:
	static Vector<HybridGravityVolume3D *> active_volumes;

	GravityMode mode = GRAVITY_DIRECTIONAL;
	int priority = 0;
	Vector3 extents = Vector3(24.0f, 24.0f, 24.0f);
	float gravity_strength = 9.81f;
	Vector3 gravity_direction = Vector3(0.0f, -1.0f, 0.0f);
	bool enabled = true;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_mode(GravityMode p_mode) { mode = p_mode; }
	GravityMode get_mode() const { return mode; }

	void set_priority(int p_p) { priority = p_p; }
	int get_priority() const { return priority; }

	void set_extents(const Vector3 &p_ext) { extents = p_ext; }
	Vector3 get_extents() const { return extents; }

	void set_gravity_strength(float p_str) { gravity_strength = MAX(0.0f, p_str); }
	float get_gravity_strength() const { return gravity_strength; }

	void set_gravity_direction(const Vector3 &p_dir) { gravity_direction = p_dir.length_squared() > real_t(1e-5) ? p_dir.normalized() : Vector3(0, -1, 0); }
	Vector3 get_gravity_direction() const { return gravity_direction; }

	void set_enabled(bool p_en) { enabled = p_en; }
	bool is_enabled() const { return enabled; }

	bool contains_point(const Vector3 &p_world_pos) const;
	Vector3 compute_gravity_vector(const Vector3 &p_world_pos) const;
	static Vector3 evaluate_gravity_at(const Vector3 &p_world_pos, const Vector3 &p_default_gravity = Vector3(0.0f, -9.81f, 0.0f));

	HybridGravityVolume3D() = default;
	~HybridGravityVolume3D();
};

VARIANT_ENUM_CAST(HybridGravityVolume3D::GravityMode);

// #46: Optimal Convex Collision Presets (VHACD Low / Medium / High precision).
class HybridVHACDHelper : public RefCounted {
	GDCLASS(HybridVHACDHelper, RefCounted);

public:
	enum VHACDPreset {
		PRESET_LOW = 0,
		PRESET_MEDIUM = 1,
		PRESET_HIGH = 2,
	};

protected:
	static void _bind_methods();

public:
	static Ref<MeshConvexDecompositionSettings> create_settings_preset(int p_preset = PRESET_MEDIUM);
	static TypedArray<Shape3D> decompose_mesh(const Ref<Mesh> &p_mesh, int p_preset = PRESET_MEDIUM);

	HybridVHACDHelper() = default;
};

VARIANT_ENUM_CAST(HybridVHACDHelper::VHACDPreset);

// #47: One-key Physics Debugger Overlay (active/sleeping bodies, hitboxes, buoyancy, springbones, physics ms).
class HybridPhysicsDebugger : public CanvasLayer {
	GDCLASS(HybridPhysicsDebugger, CanvasLayer);

private:
	bool overlay_visible = false;
	ColorRect *panel = nullptr;
	Label *label = nullptr;
	double refresh_accum = 0.0;
	Dictionary last_snapshot;

	void _ensure_ui();
	void _scan_scene_physics(Node *p_root, int &r_active_rb, int &r_sleep_rb, int &r_hitboxes, int &r_springbones, int &r_buoy_bodies) const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_overlay_visible(bool p_vis);
	bool is_overlay_visible() const { return overlay_visible; }
	void toggle();
	Dictionary collect_snapshot();

	HybridPhysicsDebugger();
};

#endif // _3D_DISABLED
