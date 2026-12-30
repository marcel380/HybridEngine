/**************************************************************************/
/*  hybrid_post_fx_volume_3d.h                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

#ifndef _3D_DISABLED

#include "core/templates/vector.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/camera_attributes.h"
#include "scene/resources/environment.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"
#include "scene/resources/texture.h"

class Camera3D;
class CanvasLayer;
class ColorRect;

class HybridPostFXVolume3D : public Node3D {
	GDCLASS(HybridPostFXVolume3D, Node3D);

private:
	static Vector<HybridPostFXVolume3D *> active_volumes;
	static Ref<Shader> post_fx_shader;

	int priority = 0;
	Vector3 extents = Vector3(32.0f, 16.0f, 32.0f);
	float blend_distance = 12.0f;
	bool is_global = false;
	bool enabled = true;

	// Color Grading & Selective Bloom.
	Ref<Texture> lut_texture;
	float brightness = 1.0f;
	float contrast = 1.02f;
	float saturation = 1.04f;
	bool bloom_enabled = true;
	float bloom_threshold = 1.05f;
	float bloom_intensity = 0.35f;

	// Fast Bokeh Depth of Field (Dialogues / Cinematics).
	bool dof_enabled = false;
	float dof_far_distance = 18.0f;
	float dof_far_transition = 8.0f;
	float dof_near_distance = 1.5f;
	float dof_blur_amount = 0.12f;

	// Screen-space Post-FX (Vignette, Chromatic Aberration, Motion Blur).
	float vignette_strength = 0.18f;
	float chromatic_aberration = 0.0015f;
	float motion_blur_strength = 0.0f;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_priority(int p_priority) { priority = p_priority; }
	int get_priority() const { return priority; }

	void set_extents(const Vector3 &p_ext) { extents = Vector3(MAX(real_t(1.0), p_ext.x), MAX(real_t(1.0), p_ext.y), MAX(real_t(1.0), p_ext.z)); }
	Vector3 get_extents() const { return extents; }

	void set_blend_distance(float p_dist) { blend_distance = MAX(0.0f, p_dist); }
	float get_blend_distance() const { return blend_distance; }

	void set_is_global(bool p_global) { is_global = p_global; }
	bool get_is_global() const { return is_global; }

	void set_enabled(bool p_enabled) { enabled = p_enabled; }
	bool is_enabled() const { return enabled; }

	void set_lut_texture(const Ref<Texture> &p_tex) { lut_texture = p_tex; }
	Ref<Texture> get_lut_texture() const { return lut_texture; }

	void set_brightness(float p_val) { brightness = CLAMP(p_val, 0.2f, 2.5f); }
	float get_brightness() const { return brightness; }

	void set_contrast(float p_val) { contrast = CLAMP(p_val, 0.2f, 2.5f); }
	float get_contrast() const { return contrast; }

	void set_saturation(float p_val) { saturation = CLAMP(p_val, 0.0f, 2.5f); }
	float get_saturation() const { return saturation; }

	void set_bloom_enabled(bool p_en) { bloom_enabled = p_en; }
	bool is_bloom_enabled() const { return bloom_enabled; }

	void set_bloom_threshold(float p_val) { bloom_threshold = CLAMP(p_val, 0.1f, 4.0f); }
	float get_bloom_threshold() const { return bloom_threshold; }

	void set_bloom_intensity(float p_val) { bloom_intensity = CLAMP(p_val, 0.0f, 2.0f); }
	float get_bloom_intensity() const { return bloom_intensity; }

	void set_dof_enabled(bool p_en) { dof_enabled = p_en; }
	bool is_dof_enabled() const { return dof_enabled; }

	void set_dof_far_distance(float p_val) { dof_far_distance = MAX(0.5f, p_val); }
	float get_dof_far_distance() const { return dof_far_distance; }

	void set_dof_far_transition(float p_val) { dof_far_transition = MAX(0.2f, p_val); }
	float get_dof_far_transition() const { return dof_far_transition; }

	void set_dof_near_distance(float p_val) { dof_near_distance = MAX(0.1f, p_val); }
	float get_dof_near_distance() const { return dof_near_distance; }

	void set_dof_blur_amount(float p_val) { dof_blur_amount = CLAMP(p_val, 0.0f, 1.0f); }
	float get_dof_blur_amount() const { return dof_blur_amount; }

	void set_vignette_strength(float p_val) { vignette_strength = CLAMP(p_val, 0.0f, 1.0f); }
	float get_vignette_strength() const { return vignette_strength; }

	void set_chromatic_aberration(float p_val) { chromatic_aberration = CLAMP(p_val, 0.0f, 0.02f); }
	float get_chromatic_aberration() const { return chromatic_aberration; }

	void set_motion_blur_strength(float p_val) { motion_blur_strength = CLAMP(p_val, 0.0f, 1.0f); }
	float get_motion_blur_strength() const { return motion_blur_strength; }

	float compute_weight_at(const Vector3 &p_world_pos) const;

	static Dictionary evaluate_blend_at(const Vector3 &p_world_pos);
	static Dictionary apply_to_camera_and_environment(const Vector3 &p_world_pos, Camera3D *p_camera, const Ref<Environment> &p_env, const Ref<ShaderMaterial> &p_screen_overlay_mat = Ref<ShaderMaterial>());
	static Ref<ShaderMaterial> create_screen_post_fx_material();
	static void cleanup_shared_shader();

	HybridPostFXVolume3D() = default;
	~HybridPostFXVolume3D();
};

#endif // _3D_DISABLED
