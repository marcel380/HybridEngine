/**************************************************************************/
/*  hybrid_vfx_3d.h                                                       */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/local_vector.h"
#include "core/variant/binder_common.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"

class GPUParticles3D;
class MeshInstance3D;
class ParticleProcessMaterial;

class HybridVFX3D : public Node3D {
	GDCLASS(HybridVFX3D, Node3D);

public:
	enum VFXPreset {
		PRESET_FIRE = 0,
		PRESET_ICE = 1,
		PRESET_LIGHTNING = 2,
		PRESET_WIND = 3,
		PRESET_ANIME_SLASH = 4,
		PRESET_DUST = 5,
		PRESET_SHOCKWAVE = 6,
	};

private:
	struct TrailSample {
		Vector3 pos;
		Vector3 up;
		float age = 0.0f;
	};

	static Ref<Shader> trail_shader;
	static Ref<Shader> shockwave_shader;

	VFXPreset preset = PRESET_FIRE;
	bool emitting = true;
	int particle_amount = 160;
	float particle_lifetime = 1.2f;
	bool depth_collision_enabled = true;

	// Smooth Ribbon Trail (swords / projectiles).
	bool trail_enabled = false;
	float trail_width = 0.45f;
	float trail_lifetime = 0.35f;
	float trail_min_step = 0.08f;
	Color trail_color_start = Color(0.35f, 0.85f, 1.0f, 0.95f);
	Color trail_color_end = Color(0.10f, 0.35f, 1.0f, 0.0f);

	// Screen-Distortion Shockwave state.
	bool shockwave_active = false;
	float shockwave_age = 0.0f;
	float shockwave_duration = 0.5f;
	float shockwave_max_radius = 6.0f;
	float shockwave_distortion = 0.06f;

	GPUParticles3D *particles_node = nullptr;
	Ref<ParticleProcessMaterial> process_mat;
	Ref<StandardMaterial3D> particle_draw_mat;

	MeshInstance3D *trail_mesh_instance = nullptr;
	Ref<ArrayMesh> trail_mesh;
	Ref<ShaderMaterial> trail_material;
	LocalVector<TrailSample> trail_points;

	MeshInstance3D *shockwave_mesh_instance = nullptr;
	Ref<ShaderMaterial> shockwave_material;

	void _ensure_internal_nodes();
	void _apply_preset_config(VFXPreset p_preset);
	void _update_ribbon_trail(float p_delta);
	void _update_shockwave(float p_delta);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_preset(VFXPreset p_preset);
	VFXPreset get_preset() const { return preset; }
	void apply_preset(int p_preset);

	void set_emitting(bool p_emitting);
	bool is_emitting() const { return emitting; }

	void set_particle_amount(int p_amount);
	int get_particle_amount() const { return particle_amount; }

	void set_particle_lifetime(float p_life);
	float get_particle_lifetime() const { return particle_lifetime; }

	void set_depth_collision_enabled(bool p_enable);
	bool is_depth_collision_enabled() const { return depth_collision_enabled; }

	void set_trail_enabled(bool p_enable);
	bool is_trail_enabled() const { return trail_enabled; }

	void set_trail_width(float p_width);
	float get_trail_width() const { return trail_width; }

	void set_trail_lifetime(float p_life);
	float get_trail_lifetime() const { return trail_lifetime; }

	void set_trail_color_start(const Color &p_col);
	Color get_trail_color_start() const { return trail_color_start; }

	void set_trail_color_end(const Color &p_col);
	Color get_trail_color_end() const { return trail_color_end; }

	void add_trail_point(const Vector3 &p_world_pos, const Vector3 &p_up = Vector3(0, 1, 0));
	void clear_trail();
	int get_trail_point_count() const { return int(trail_points.size()); }

	void trigger_shockwave(float p_max_radius = 6.0f, float p_duration = 0.55f, float p_distortion = 0.06f);
	static void cleanup_shared_shaders();

	HybridVFX3D() = default;
};

VARIANT_ENUM_CAST(HybridVFX3D::VFXPreset);

#endif // _3D_DISABLED
