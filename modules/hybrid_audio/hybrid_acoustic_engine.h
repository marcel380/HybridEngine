/**************************************************************************/
/*  hybrid_acoustic_engine.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/vector.h"
#include "core/variant/binder_common.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"

// #72: Smooth Reverb Zone volume (Cave, Interior, Cathedral, Forest) with priority & blend distance.
class HybridReverbZone3D : public Node3D {
	GDCLASS(HybridReverbZone3D, Node3D);

public:
	enum ReverbPreset {
		REVERB_FOREST = 0,
		REVERB_INTERIOR = 1,
		REVERB_CAVE = 2,
		REVERB_CATHEDRAL = 3,
	};

private:
	static Vector<HybridReverbZone3D *> active_zones;

	ReverbPreset preset = REVERB_CAVE;
	int priority = 0;
	Vector3 extents = Vector3(16.0f, 10.0f, 16.0f);
	float blend_distance = 4.0f;
	bool enabled = true;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_preset(ReverbPreset p_preset) { preset = p_preset; }
	ReverbPreset get_preset() const { return preset; }

	void set_priority(int p_p) { priority = p_p; }
	int get_priority() const { return priority; }

	void set_extents(const Vector3 &p_ext) { extents = p_ext; }
	Vector3 get_extents() const { return extents; }

	void set_blend_distance(float p_dist) { blend_distance = MAX(0.1f, p_dist); }
	float get_blend_distance() const { return blend_distance; }

	void set_enabled(bool p_en) { enabled = p_en; }
	bool is_enabled() const { return enabled; }

	float compute_blend_weight(const Vector3 &p_world_pos) const;
	Dictionary get_reverb_params() const;
	static Dictionary evaluate_reverb_at(const Vector3 &p_world_pos);

	HybridReverbZone3D() = default;
	~HybridReverbZone3D();
};

VARIANT_ENUM_CAST(HybridReverbZone3D::ReverbPreset);

// #71 + #72: Acoustic Raycast Occlusion, Auto Underwater Low-Pass (HybridWater3D) & Reverb blending.
class HybridAcousticEngine : public Node3D {
	GDCLASS(HybridAcousticEngine, Node3D);

private:
	uint32_t occlusion_mask = 1;
	float normal_cutoff_hz = 20000.0f;
	float occluded_cutoff_hz = 1100.0f;
	float underwater_cutoff_hz = 480.0f;
	float current_cutoff_hz = 20000.0f;
	bool underwater = false;
	NodePath water_path;

protected:
	static void _bind_methods();

public:
	void set_occlusion_mask(uint32_t p_mask) { occlusion_mask = p_mask; }
	uint32_t get_occlusion_mask() const { return occlusion_mask; }

	void set_water_path(const NodePath &p_path) { water_path = p_path; }
	NodePath get_water_path() const { return water_path; }

	Dictionary evaluate_occlusion(const Vector3 &p_listener_pos, const Vector3 &p_source_pos) const;
	bool update_underwater_state(const Vector3 &p_camera_pos, Node *p_water_override = nullptr);
	bool is_underwater() const { return underwater; }
	float get_active_lowpass_hz() const { return current_cutoff_hz; }

	HybridAcousticEngine() = default;
};

#endif // _3D_DISABLED
